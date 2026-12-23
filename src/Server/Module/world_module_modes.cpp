#include "world_module.h"
#include "../Game/controllers/deathmatch/deathmatch_controller.h"
#include "../Game/controllers/world_controller_factory.h"
#include "../../Engine/logger.h"
#include "../../Shared/game_config.h"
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
    if (saved.id != timed_deathmatch || saved.revision != 1 || saved.seconds <= 0 ||
        saved.seconds > CDeathmatchController::max_round_seconds || saved.step_ms <= 0 ||
        saved.step_ms != TimerStepMs() || saved.completed < 0 ||
        static_cast<std::int64_t>(saved.completed) * saved.step_ms >= saved.seconds * 1000)
    {
        error = "Invalid timed deathmatch definition, fixed step or progress";
        return {};
    }

    constexpr std::string_view keys[]{world_controller_keys::deathmatch};
    const SModePack packs[]{{saved.id, saved.revision, std::string(keys[0]),
                             {{"play", std::chrono::seconds(saved.seconds), ETimeout::FinishRound}}}};
    CGameMode::Catalog catalog;
    if (!CGameMode::Compile(packs, keys, std::chrono::milliseconds(saved.step_ms), catalog, error)) return {};
    return catalog.front();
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
        m_modes.erase(it);
        return;
    }
    // Entry transfers are committed after all worlds have simulated.
    if (!session.CompletedSteps() && !world.GetPlayerCount()) return;
    const auto step = session.CompletedSteps() + 1;
    if (session.CompleteStep(source, step) != EAdvance::Decided) return;
    CRoomFinishQueue queue(*this);
    if (session.SubmitFinish(step, queue) != EStatus::Accepted)
        LOG_ERROR("world", "Timed deathmatch lost room binding before settlement");
}
