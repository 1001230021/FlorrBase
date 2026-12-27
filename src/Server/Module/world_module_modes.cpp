#include "../Game/entities/pack_catalog.h"
#include "world_module.h"
#include "../Game/controllers/deathmatch/deathmatch_controller.h"
#include "../Game/controllers/world_controller_factory.h"
#include "../../Engine/logger.h"
#include "../Game/gamecontext.h"
#include "../Game/player.h"
#include "../Game/entities/flower.h"
#include "../Game/extensions/extension_services.h"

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
    const auto step = std::chrono::milliseconds(CModeCatalog::StepMs());
    const bool unified = pack_catalog::Installed();
    if (validate_only)
    {
        auto candidate = m_catalog;
        return candidate.Load(unified ? "data/packs" : "data/modes", step, error, unified);
    }
    return m_catalog.Load(unified ? "data/packs" : "data/modes", step, error, unified);
}

// The v3-v5 topology is a compact wire representation of a single play phase.
fbs::mode::SModePack IWorldModule::SModeProgress::Pack() const
{
    using namespace fbs::mode;
    if (team_mode) return team_mode->Pack();
    return {id, revision, std::string(world_controller_keys::deathmatch),
            {{"play", std::chrono::seconds(seconds), ETimeout::FinishRound,
              score_limit ? EVictory::ScoreRace : EVictory::TimerOnly,
              static_cast<std::uint32_t>(score_limit), bonus}}, static_cast<std::uint32_t>(pack_format ? pack_format : 1)};
}

fbs::mode::CGameMode::Definition IWorldModule::CompileTimer(const SModeProgress& saved, std::string& error)
{
    using namespace fbs::mode;
    if (saved.pack_format == 2)
    {
        const auto& def = saved.team_mode;
        if (!def || def->Pack().format != 2 || def->Pack().id != saved.id || def->Pack().revision != saved.revision ||
            def->Pack().Seconds() != saved.seconds || saved.score_limit != int(def->Pack().phases.back().score_limit) ||
            saved.step_ms != CModeCatalog::StepMs() || saved.step_ms != def->Step().count() || saved.bonus ||
            saved.completed < 0 || !CGameSession::ValidTeamState(def->Pack(), saved.teams, saved.step_ms))
        { error = "Team definition and room progress disagree"; return {}; }
        try { CGameSession check(def, {0,1}, saved.completed, saved.scores, saved.teams); }
        catch (const std::invalid_argument& e) { error = e.what(); return {}; }
        return def;
    }
    if ((saved.pack_format == 0
            ? saved.bonus || saved.id != timed_deathmatch || saved.revision != (saved.score_limit ? 2u : 1u)
            : saved.pack_format != 1 || saved.id == timed_deathmatch || saved.id.size() > 128 ||
              !saved.revision || saved.revision > 2147483647u) ||
        saved.score_limit < 0 || saved.score_limit > CDeathmatchController::max_score_limit ||
        saved.seconds <= 0 ||
        saved.seconds > CDeathmatchController::max_round_seconds || saved.step_ms <= 0 ||
        saved.step_ms != CModeCatalog::StepMs() || saved.completed < 0 ||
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

    return CModeCatalog::Compile(saved.Pack(), std::chrono::milliseconds(saved.step_ms), error);
}

bool IWorldModule::HasPendingEliminations() const
{
    for (const auto& [id, mode] : m_modes)
    {
        if (!mode.session.Mode().Pack().phases.back().score_limit) continue;
        const auto* world = FindWorldById(id);
        if (!world || world->GetInstanceGeneration() != mode.arena.generation) return true;
        const auto& events = world->GameplayEvents();
        if (events.DefeatsOverflowed() || !events.PendingDefeats().empty()) return true;
    }
    return false;
}

namespace
{
std::string_view ParticipantId(const CPlayer& player)
{
    return player.CharacterId().empty() ? player.GetAccountName() : player.CharacterId();
}

void TeamMessage(CGameWorld& world, CPlayer& player, const std::string& message)
{
    if (auto* context = world.GameContext())
        if (auto* chat = context->Extensions().Globals().Find<IChatService>()) chat->SendSystem(player,message);
}

int ZoneOf(const SModePack& pack, CEntity& body)
{
    if (body.IsDead()) return -2;
    if (body.Plane() != EWorldPlane::Material || body.IsMarkedForDes()) return -1;
    for (size_t i = 0; i < pack.zones.size(); ++i)
    {
        const auto& z = pack.zones[i];
        const float dx = body.Pos().x - z.x, dy = body.Pos().y - z.y;
        if (dx*dx + dy*dy <= float(z.radius*z.radius)) return static_cast<int>(i);
    }
    return -1;
}
}

void IWorldModule::PrepareTeamStep(CGameWorld& world, fbs::mode::CGameSession& session)
{
    auto* controller = dynamic_cast<CDeathmatchController*>(world.GetController());
    if (!controller || session.Status() != EStatus::Running) return;
    controller->EnableTeamRound();
    for (auto* player : world.Players())
    {
        if (!player || !player->GetEntity()) continue;
        const int side = session.Join(ParticipantId(*player));
        if (!side) continue;
        auto* body = player->GetEntity();
        if (body->Team() == 100 + side) continue;
        body->SetTeam(100 + side);
        TeamMessage(world,*player,side == 1 ? "你在 A 队" : "你在 B 队");
    }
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
    auto& events = world.GameplayEvents();
    std::vector<SElimination> hits;
    bool invalid = events.DefeatsOverflowed();
    for (const auto& event : events.PendingDefeats())
    {
        if (event->world != source) { invalid = true; break; }
        const auto& hit = std::get<SPlayerDefeated>(event->payload);
        hits.push_back({hit.actor.character_id, hit.victim.character_id});
    }
    const auto& pack = session.Mode().Pack();
    std::vector<SPresence> present;
    std::vector<CPlayer*> members;
    if (pack.format == 2)
    {
        members = world.Players();
        present.reserve(members.size());
        for (auto* player : members)
            if (player && player->GetEntity())
                present.push_back({ParticipantId(*player),ZoneOf(pack,*player->GetEntity())});
    }
    const auto result = invalid ? EAdvance::InvalidFact : session.CompleteStep(source, step, {}, hits, present);
    events.AcknowledgeDefeats();
    if (result == EAdvance::InvalidFact)
    {
        LOG_ERROR("world", "Incomplete or inconsistent deathmatch events, ending without a winner");
        events.TrackPlayerDefeats(false);
        m_modes.erase(it);
        if (!FinishRoomGame(world)) LOG_ERROR("world", "Cannot return invalid deathmatch to waiting room");
        return;
    }
    if (pack.format == 2 && result != EAdvance::Decided)
    {
        const bool announce = result == EAdvance::PhaseChanged || step == 1 ||
                              step % (5000 / session.Mode().Step().count()) == 0;
        for (auto* player : members)
        {
            if (!player || !player->GetEntity()) continue;
            const auto& member = session.Teams().players.find(ParticipantId(*player))->second;
            if (auto* flower = dynamic_cast<CPlayerFlower*>(player->GetEntity());
                flower && flower->m_is_dead && !member.respawn_steps)
            {
                if (flower->ReviveFromYggdrasil(1.f) && world.GameContext())
                    world.GameContext()->Scenes().NotifyPlayerWorldChanged(*player);
            }
            if (announce)
            {
                const auto score = [&](const char* side) {
                    const auto it = session.Scores().find(side);
                    return std::to_string(it == session.Scores().end() ? 0u : it->second);
                };
                TeamMessage(world,*player,session.Phase().id + "  A " + score("A") + " : " + score("B") +
                    " B  " + std::to_string((session.RemainingSteps()*session.Mode().Step().count()+999)/1000) + "s");
            }
        }
    }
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
    if (pack.format == 2)
    {
        const auto outcome = session.Decision()->outcome;
        message = outcome == EOutcome::Draw ? "双方平局" : outcome == EOutcome::SideA ? "A 队获胜" : "B 队获胜";
        message += "  " + std::to_string(session.Scores().at("A")) + " : " + std::to_string(session.Scores().at("B"));
    }
    else if (!winner.empty())
    {
        std::string name = "已离场玩家";
        for (auto* player : world.Players())
            if (player && player->CharacterId() == winner) name = player->GetName();
        message = "死亡竞赛结束，" + name + " 以 " + std::to_string(session.Scores().at(winner)) + " 分获胜。";
    }
    for (auto* player : world.Players())
        if (player) chat->SendSystem(*player, message);
}
