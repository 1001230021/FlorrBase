#include "Server/Game/modes/game_mode.h"
#include "test_framework.h"
#include <array>
#include <initializer_list>
#include <stdexcept>
#include <type_traits>

using namespace fbs::mode;
using namespace std::chrono_literals;

namespace
{
constexpr SWorldHandle arena{7, 1};
constexpr std::string_view controllers[]{"world_controller.deathmatch", "fixture.arena"};

SModePack Timed()
{
    return {"example:timed_ffa", 1, "world_controller.deathmatch", {{"play", 60s, ETimeout::FinishRound}}};
}

CGameMode::Definition Compile(const SModePack& pack, std::chrono::milliseconds step = 50ms)
{
    CGameMode::Catalog catalog;
    std::string error;
    if (!CGameMode::Compile({&pack, 1}, controllers, step, catalog, error))
        throw std::logic_error(error);
    return catalog.front();
}

struct Queue final : IFinishQueue
{
    SWorldHandle live = arena;
    int attempts = 0;
    bool busy = false;
    std::optional<SFinishRequest> accepted;
    EDelivery TryEnqueue(const SFinishRequest& request) noexcept override
    {
        ++attempts;
        if (request.arena != live) return EDelivery::Invalidated;
        if (busy) return EDelivery::Retry;
        accepted = request;
        return EDelivery::Accepted;
    }
};
}

TEST(GameModeRejectsInvalidPacksWithoutReplacingCatalog)
{
    const auto original = Compile(Timed());
    CGameMode::Catalog catalog{original};
    std::string error;
    const auto reject = [&](SModePack pack, std::string_view field) {
        CHECK(!CGameMode::Compile({&pack, 1}, controllers, 50ms, catalog, error));
        CHECK(error.find(pack.id) != std::string::npos && error.find(field) != std::string::npos);
        CHECK(catalog.size() == 1 && catalog.front() == original);
    };
    auto pack = Timed();
    pack.id = "bad"; reject(pack, "id");
    pack = Timed(); pack.revision = 0; reject(pack, "revision");
    pack = Timed(); pack.format = 2; reject(pack, "format");
    pack = Timed(); pack.controller = "unknown"; reject(pack, "controller");
    pack = Timed(); pack.phases.clear(); reject(pack, "phases");
    pack = Timed(); pack.phases[0].duration = 0ms; reject(pack, "duration_ms");
    pack.phases[0].duration = -1ms; reject(pack, "duration_ms");
    pack = Timed(); pack.phases[0].on_timeout = ETimeout::Unspecified; reject(pack, "on_timeout");
    pack.phases[0].on_timeout = ETimeout::NextPhase; reject(pack, "on_timeout");
    pack.phases.push_back({"play", 1ms, ETimeout::FinishRound}); reject(pack, "phases[1].id");
    pack.phases[1].id = "end"; pack.phases[0].on_timeout = ETimeout::FinishRound;
    reject(pack, "phases[0].on_timeout");
    pack = Timed(); pack.phases[0].victory = static_cast<EVictory>(99); reject(pack, "victory");

    const std::array duplicate{Timed(), Timed()};
    CHECK(!CGameMode::Compile(duplicate, controllers, 50ms, catalog, error));
    CHECK(error.find("duplicate") != std::string::npos);
    CHECK(!CGameMode::Compile(duplicate, {}, 50ms, catalog, error));
    CHECK(error.find("controller") != std::string::npos);
    CHECK(!CGameMode::Compile(duplicate, controllers, 0ms, catalog, error));
    CHECK(!CGameMode::Compile({}, controllers, 50ms, catalog, error));
    CHECK(catalog.size() == 1 && catalog.front() == original);
}

TEST(GameModeDurationCeilingAndOverflow)
{
    auto pack = Timed();
    const auto max = std::chrono::milliseconds::max();
    pack.phases[0].duration = max;
    CGameSession session(Compile(pack, max - 1ms), arena);
    CHECK(session.RemainingSteps() == 2);
    pack.phases = {{"first", max, ETimeout::NextPhase}, {"second", max, ETimeout::NextPhase},
                   {"third", 2ms, ETimeout::FinishRound}};
    CGameMode::Catalog catalog;
    std::string error;
    CHECK(!CGameMode::Compile({&pack, 1}, controllers, 1ms, catalog, error));
    CHECK(error.find("overflows") != std::string::npos);
}

TEST(GameModeSessionsShareOnlyDefinitions)
{
    auto pack = Timed();
    CGameMode::Catalog catalog;
    std::string error;
    CHECK(CGameMode::Compile({&pack, 1}, controllers, 50ms, catalog, error));
    constexpr SWorldHandle second{8, 1};
    CGameSession first(catalog.at(0), arena), other(catalog.at(0), second);
    pack.revision = 2;
    pack.phases[0].duration = 180s;
    CHECK(CGameMode::Compile({&pack, 1}, controllers, 50ms, catalog, error));
    CGameSession revised(catalog.at(0), {9, 1});
    CHECK(first.Mode().Pack().revision == 1 && revised.Mode().Pack().revision == 2);
    CHECK(revised.RemainingSteps() == 3600);
    for (unsigned step = 1; step <= 1200; ++step)
    {
        if (step > 10) CHECK(other.CompleteStep(second, step - 10) == EAdvance::Advanced);
        if (step < 1200) CHECK(first.CompleteStep(arena, step) == EAdvance::Advanced);
    }
    CHECK(first.RemainingSteps() == 1 && !first.Decision());
    CHECK(first.CompleteStep(arena, 1200) == EAdvance::Decided);
    CHECK(first.Decision().value().outcome == EOutcome::TimeExpired);
    CHECK(other.RemainingSteps() == 10 && !other.Decision());
}

TEST(GameModePhasesConsumeSeparateSteps)
{
    auto pack = Timed();
    pack.phases = {{"warmup", 51ms, ETimeout::NextPhase}, {"play", 1ms, ETimeout::FinishRound}};
    CGameSession session(Compile(pack), arena);
    CHECK(session.CompleteStep(arena, 1) == EAdvance::Advanced);
    CHECK(session.Phase().id == "warmup");
    CHECK(session.CompleteStep(arena, 2) == EAdvance::PhaseChanged);
    CHECK(session.Phase().id == "play" && session.RemainingSteps() == 1);
    CHECK(session.CompleteStep(arena, 3) == EAdvance::Decided);
}

TEST(GameModeArbitratesWholeBatchBeforeTimeout)
{
    auto pack = Timed();
    pack.controller = "fixture.arena";
    pack.phases = {{"play", 50ms, ETimeout::FinishRound, EVictory::TwoObjectives}};
    const auto mode = Compile(pack);
    constexpr auto a = EFact::ObjectiveALost, b = EFact::ObjectiveBLost;
    const auto outcome = [&](std::initializer_list<EFact> facts) {
        CGameSession session(mode, arena);
        CHECK(session.CompleteStep(arena, 1, {facts.begin(), facts.size()}) == EAdvance::Decided);
        return session.Decision().value().outcome;
    };
    CHECK(outcome({a, b}) == EOutcome::Draw);
    CHECK(outcome({b, a, b}) == EOutcome::Draw);
    CHECK(outcome({a, a}) == EOutcome::SideB);
    CHECK(outcome({b}) == EOutcome::SideA);
    CHECK(outcome({}) == EOutcome::TimeExpired);
    pack.phases.front().victory = EVictory::TimerOnly;
    CGameSession timed(Compile(pack), arena);
    CHECK(timed.CompleteStep(arena, 1, std::array{a}) == EAdvance::Decided);
    CHECK(timed.Decision().value().outcome == EOutcome::TimeExpired);
}

TEST(GameModeBadStepsConsumeNothing)
{
    static_assert(!std::is_copy_constructible_v<CGameSession>);
    const auto mode = Compile(Timed());
    bool rejected = false;
    try { CGameSession invalid(mode, {7, 0}); }
    catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected);
    CGameSession session(mode, arena);
    CHECK(session.CompleteStep({7, 2}, 1) == EAdvance::WrongWorld);
    CHECK(session.CompleteStep(arena, 2) == EAdvance::WrongStep);
    CHECK(session.CompleteStep(arena, 1, std::array{static_cast<EFact>(99)}) == EAdvance::InvalidFact);
    CHECK(session.RemainingSteps() == 1200);
    CHECK(session.CompleteStep(arena, 1) == EAdvance::Advanced);
    CHECK(session.CompleteStep(arena, 1) == EAdvance::WrongStep);
    CHECK(session.RemainingSteps() == 1199);
}

TEST(GameModeRetriesOnlyAtLaterBoundaries)
{
    auto pack = Timed();
    pack.controller = "fixture.arena";
    pack.phases.front().victory = EVictory::TwoObjectives;
    CGameSession session(Compile(pack), arena);
    Queue queue;
    CHECK(session.SubmitFinish(1, queue) == EStatus::Running);
    CHECK(session.CompleteStep(arena, 1, std::array{EFact::ObjectiveALost}) == EAdvance::Decided);
    queue.busy = true;
    CHECK(session.SubmitFinish(2, queue) == EStatus::Pending);
    CHECK(session.CompleteStep(arena, 2) == EAdvance::Closed);
    queue.busy = false;
    CHECK(session.SubmitFinish(2, queue) == EStatus::Pending);
    CHECK(session.SubmitFinish(1, queue) == EStatus::Pending);
    CHECK(queue.attempts == 1);
    CHECK(session.SubmitFinish(3, queue) == EStatus::Accepted);
    CHECK(session.SubmitFinish(4, queue) == EStatus::Accepted);
    CHECK(queue.attempts == 2 && queue.accepted.value().step == 1);
    CHECK(queue.accepted.value().outcome == EOutcome::SideB);
}

TEST(GameModeCannotSettleReplacementWorld)
{
    CGameSession session(Compile(Timed(), 60s), arena);
    Queue queue;
    CHECK(session.CompleteStep(arena, 1) == EAdvance::Decided);
    queue.live.generation++;
    CHECK(session.SubmitFinish(1, queue) == EStatus::Invalidated);
    CHECK(session.SubmitFinish(2, queue) == EStatus::Invalidated);
    CHECK(!queue.accepted && queue.attempts == 1);
}

TEST(GameModeResumeOnlyUnfinishedSinglePhaseTimer)
{
    const auto mode = Compile(Timed());
    CGameSession resumed(mode, arena, 1199);
    CHECK(resumed.CompletedSteps() == 1199 && resumed.RemainingSteps() == 1);
    CHECK(resumed.CompleteStep(arena, 1200) == EAdvance::Decided);
    const auto rejects = [](const auto& definition, unsigned steps) {
        try { CGameSession invalid(definition, arena, steps); }
        catch (const std::invalid_argument&) { return true; }
        return false;
    };
    CHECK(rejects(mode, 1200));
    auto pack = Timed();
    pack.phases[0].victory = EVictory::TwoObjectives;
    CHECK(rejects(Compile(pack), 1));
    pack.phases.insert(pack.phases.begin(), {"warmup", 1s, ETimeout::NextPhase});
    CHECK(rejects(Compile(pack), 1));
}
