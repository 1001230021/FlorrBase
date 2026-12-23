#include "world_module.h"
#include "../Game/controllers/deathmatch/deathmatch_controller.h"
#include "../Game/controllers/world_controller_factory.h"
#include "../../Engine/logger.h"
#include "../../Shared/game_config.h"
#include "../Game/gamecontext.h"
#include "../Game/player.h"
#include "../Game/extensions/extension_services.h"
#include <cmath>

namespace
{
using namespace fbs::mode;

class CRoomFinishQueue final : public IFinishQueue
{
  public:
    explicit CRoomFinishQueue(IWorldModule& host) : m_host(host) {}
    EDelivery TryEnqueue(const SFinishRequest& request) noexcept override
    {
        auto* world = m_host.FindWorldById(request.arena.id);
        if (!world || world->GetInstanceGeneration() != request.arena.generation)
            return EDelivery::Invalidated;
        // FinishRoomGame also checks room membership. It queues, never destroys inline.
        return m_host.FinishRoomGame(*world) ? EDelivery::Accepted : EDelivery::Invalidated;
    }

  private:
    IWorldModule& m_host;
};
}

bool IWorldModule::ReloadModes(std::string& error, bool validate_only)
{
    if (IsSimulationActive()) { error = "Cannot reload modes during simulation or transfers"; return false; }
    const auto step = std::chrono::milliseconds(TimerStepMs());
    if (validate_only)
    {
        auto candidate = m_catalog;
        return candidate.Load("data/modes", step, error);
    }
    return m_catalog.Load("data/modes", step, error);
}

int IWorldModule::TimerStepMs()
{
    const float dt = game_config::server_fixed_dt;
    if (!std::isfinite(dt) || dt <= 0.f || dt > 86400.f) return 0;
    const int ms = static_cast<int>(std::round(static_cast<double>(dt) * 1000.0));
    return static_cast<float>(ms / 1000.0) == dt ? ms : 0;
}

fbs::mode::CGameMode::Definition IWorldModule::CompileTimer(const SModeProgress& saved, std::string& error)
{
    using namespace fbs::mode;
    if (saved.id != timed_deathmatch || saved.revision != (saved.score_limit ? 2u : 1u) ||
        saved.score_limit < 0 || saved.score_limit > CDeathmatchController::max_score_limit ||
        saved.seconds <= 0 ||
        saved.seconds > CDeathmatchController::max_round_seconds || saved.step_ms <= 0 ||
        saved.step_ms != TimerStepMs() || saved.completed < 0 ||
        static_cast<std::int64_t>(saved.completed) * saved.step_ms >= saved.seconds * 1000)
    {
        error = "Invalid timed deathmatch definition, fixed step or progress";
        return {};
    }

    for (const auto& [id, points] : saved.scores)
        if (!saved.completed || id.empty() || id.size() > 256 || id.find('\0') != std::string::npos ||
            !points || points >= static_cast<std::uint32_t>(saved.score_limit))
        {
            error = "Invalid deathmatch score progress";
            return {};
        }

    constexpr std::string_view keys[]{world_controller_keys::deathmatch};
    const SModePack packs[]{{saved.id, saved.revision, std::string(keys[0]),
                             {{"play", std::chrono::seconds(saved.seconds), ETimeout::FinishRound,
                               saved.score_limit ? EVictory::ScoreRace : EVictory::TimerOnly,
                               static_cast<std::uint32_t>(saved.score_limit)}}}};
    CGameMode::Catalog catalog;
    if (!CGameMode::Compile(packs, keys, std::chrono::milliseconds(saved.step_ms), catalog, error)) return {};
    return catalog.front();
}

bool IWorldModule::HasPendingEliminations() const
{
    for (const auto& [id, mode] : m_modes)
    {
        if (!mode.session.Phase().score_limit) continue;
        const auto* world = FindWorldById(id);
        if (!world || world->GetInstanceGeneration() != mode.arena.generation) return true;
        const auto batch = world->GameplayEvents().ReadAfter(mode.cursor, 4096);
        if (batch.history_lost) return true;
        for (const auto& event : batch.events)
            if (std::holds_alternative<SPlayerDefeated>(event->payload)) return true;
    }
    return false;
}

void IWorldModule::CompleteModeStep(CGameWorld& world)
{
    using namespace fbs::mode;
    const auto it = m_modes.find(world.GetId());
    if (it == m_modes.end()) return;
    auto& session = it->second.session;
    if (session.Status() != EStatus::Running) return;
    const SWorldHandle source{world.GetId(), world.GetInstanceGeneration()};
    if (source != it->second.arena || !world.GetController() ||
        world.GetController()->SnapshotKey() != world_controller_keys::deathmatch)
    {
        LOG_WARN("world", "Discarded obsolete timed deathmatch binding");
        world.GameplayEvents().TrackPlayerDefeats(false);
        m_modes.erase(it);
        return;
    }
    // Entry transfers are committed after all worlds have simulated.
    if (!session.CompletedSteps() && !world.GetPlayerCount()) return;
    const auto step = session.CompletedSteps() + 1;
    SGameplayFactBatch batch;
    std::vector<SElimination> hits;
    auto& cursor = it->second.cursor;
    auto& events = world.GameplayEvents();
    if (session.Phase().score_limit && cursor != events.LastSequence())
    {
        batch = events.ReadAfter(cursor, 4096);
        for (const auto& event : batch.events)
            if (event->world == source)
                if (auto* hit = std::get_if<SPlayerDefeated>(&event->payload))
                    hits.push_back({hit->actor.character_id, hit->victim.character_id});
    }
    const auto result = batch.history_lost ? EAdvance::InvalidFact : session.CompleteStep(source, step, {}, hits);
    if (result == EAdvance::InvalidFact)
    {
        LOG_ERROR("world", "Incomplete or inconsistent deathmatch events, ending without a winner");
        events.TrackPlayerDefeats(false);
        m_modes.erase(it);
        if (!FinishRoomGame(world)) LOG_ERROR("world", "Cannot return invalid deathmatch to waiting room");
        return;
    }
    cursor = events.LastSequence();
    if (result != EAdvance::Decided) return;
    CRoomFinishQueue queue(*this);
    if (session.SubmitFinish(step, queue) != EStatus::Accepted)
    {
        LOG_ERROR("world", "Timed deathmatch lost room binding before settlement");
        return;
    }
    if (!session.Phase().score_limit || !world.GameContext()) return;
    auto* chat = world.GameContext()->Extensions().Globals().Find<IChatService>();
    if (!chat) return;
    const auto& winner = session.Decision()->winner;
    std::string message = "死亡竞赛结束，平局。";
    if (!winner.empty())
    {
        std::string name = "已离场玩家";
        for (auto* player : world.Players())
            if (player && player->CharacterId() == winner) name = player->GetName();
        message = "死亡竞赛结束，" + name + " 以 " + std::to_string(session.Scores().at(winner)) + " 次击杀获胜。";
    }
    for (auto* player : world.Players())
        if (player) chat->SendSystem(*player, message);
}
