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

namespace
{
SModePack Race()
{
    auto pack = Timed();
    pack.id = "example:race";
    pack.phases = {{"play", 100ms, ETimeout::FinishRound, EVictory::ScoreRace, 2}};
    return pack;
}
}

TEST(GameModeScoresCommitOncePerVictimAndStep)
{
    CGameSession game(Compile(Race()), arena);
    const SElimination facts[]{{"a","b"}, {"a","b"}, {"a","a"}, {"","b"}};
    CHECK(game.CompleteStep(arena, 1, {}, facts) == EAdvance::Advanced);
    CHECK(game.Scores().size() == 1 && game.Scores().at("a") == 1);
    CHECK(game.CompleteStep(arena, 1, {}, facts) == EAdvance::WrongStep);
    CHECK(game.CompleteStep(arena, 2, {}, facts) == EAdvance::Decided);
    CHECK(game.Scores().at("a") == 2);
    Queue queue;
    CHECK(game.SubmitFinish(2, queue) == EStatus::Accepted);
    CHECK(queue.accepted && queue.accepted->winner == "a" && queue.accepted->outcome == EOutcome::Winner);
}

TEST(GameModeScoreLimitUsesAllFactsBeforeChoosingWinner)
{
    auto pack = Race();
    pack.phases[0].score_limit = 1;
    const SElimination ab{"a","b"}, ba{"b","a"}, ac{"a","c"};
    const auto decide = [&](std::initializer_list<SElimination> hits) {
        CGameSession game(Compile(pack), arena);
        CHECK(game.CompleteStep(arena, 1, {}, {hits.begin(), hits.size()}) == EAdvance::Decided);
        return game.Decision().value();
    };
    CHECK(decide({ab,ba}).outcome == EOutcome::Draw);
    CHECK(decide({ba,ab}).winner.empty());
    CHECK(decide({ba,ab,ac}).winner == "a");
    CHECK(decide({ac,ab,ba}).winner == "a");
}

TEST(GameModeScoreRaceTimeoutAndResume)
{
    const auto mode = Compile(Race());
    CGameSession original(mode, arena);
    const SElimination hits[]{{"a","b"}};
    CHECK(original.CompleteStep(arena, 1, {}, hits) == EAdvance::Advanced);
    CGameSession resumed(mode, arena, 1, original.Scores());
    CHECK(resumed.CompleteStep(arena, 2) == EAdvance::Decided);
    CHECK(resumed.Decision() && resumed.Decision()->winner == "a");
    const SElimination counter[]{{"b","a"}};
    CHECK(original.CompleteStep(arena, 2, {}, counter) == EAdvance::Decided);
    CHECK(original.Decision() && original.Decision()->outcome == EOutcome::Draw);
    CGameSession empty(mode, arena, 1);
    CHECK(empty.CompleteStep(arena, 2) == EAdvance::Decided);
    CHECK(empty.Decision() && empty.Decision()->outcome == EOutcome::Draw);
}

TEST(GameModeScoreRaceRejectsConflictsAndInvalidState)
{
    auto pack = Race();
    CGameSession game(Compile(pack), arena);
    const SElimination bad[]{{"a","c"}, {"b","c"}};
    CHECK(game.CompleteStep(arena, 1, {}, bad) == EAdvance::InvalidFact);
    CHECK(!game.CompletedSteps() && game.Scores().empty());
    for (const auto& scores : {TScores{{"a",2}}, TScores{{"a",0}}, TScores{{"",1}}})
    {
        bool rejected = false;
        try { CGameSession invalid(Compile(pack), arena, 1, scores); }
        catch (const std::invalid_argument&) { rejected = true; }
        CHECK(rejected);
    }
    CGameMode::Catalog catalog;
    std::string error;
    pack.phases[0].score_limit = 0;
    CHECK(!CGameMode::Compile({&pack,1}, controllers, 50ms, catalog, error));
    pack = Timed();
    pack.phases[0].score_limit = 1;
    CHECK(!CGameMode::Compile({&pack,1}, controllers, 50ms, catalog, error));
}

TEST(GameModeScoreRaceWarmupAndDeliveryAreIsolated)
{
    auto pack = Race();
    pack.phases[0].score_limit = 1;
    pack.phases.insert(pack.phases.begin(), SPhase{"warmup", 50ms, ETimeout::NextPhase});
    CGameSession game(Compile(pack), arena);
    std::string scorer = "alice";
    const SElimination hit[]{{scorer, "bob"}};
    CHECK(game.CompleteStep(arena, 1, {}, hit) == EAdvance::InvalidFact);
    CHECK(game.CompleteStep(arena, 1) == EAdvance::PhaseChanged);
    CHECK(game.CompleteStep({arena.id, arena.generation + 1}, 2, {}, hit) == EAdvance::WrongWorld);
    CHECK(game.Scores().empty() && game.RemainingSteps() == 2);
    CHECK(game.CompleteStep(arena, 2, {}, hit) == EAdvance::Decided);
    scorer.front() = 'x';
    Queue queue;
    queue.busy = true;
    CHECK(game.SubmitFinish(2, queue) == EStatus::Pending);
    CHECK(game.CompleteStep(arena, 3, {}, hit) == EAdvance::Closed);
    queue.busy = false;
    CHECK(game.SubmitFinish(2, queue) == EStatus::Pending);
    CHECK(game.SubmitFinish(3, queue) == EStatus::Accepted);
    CHECK(queue.attempts == 2 && queue.accepted && queue.accepted->winner == "alice");
    CHECK(game.Scores().contains("alice"));
}

TEST(GameModeScoreRaceBatchLimitsAreAtomic)
{
    CGameSession game(Compile(Race()), arena);
    const std::string long_id(257, 'x');
    const SElimination invalid[]{{"a", "b"}, {long_id, "c"}};
    CHECK(game.CompleteStep(arena, 1, {}, invalid) == EAdvance::InvalidFact);
    std::vector<SElimination> batch(4097, {"a", "b"});
    CHECK(game.CompleteStep(arena, 1, {}, batch) == EAdvance::InvalidFact);
    CHECK(game.Scores().empty() && !game.CompletedSteps());
    batch.pop_back();
    CHECK(game.CompleteStep(arena, 1, {}, batch) == EAdvance::Advanced);
    CHECK(game.Scores() == (TScores{{"a", 1}}));
}

TEST(GameModeEliminationBonusUsesStepStartAndSurvivesResume)
{
    auto pack = Race();
    auto& play = pack.phases.front();
    play.duration = 200ms;
    play.score_limit = 6;
    play.bonus = SEliminationBonus{100ms, 1};
    const auto mode = Compile(pack);
    CGameSession game(mode, arena);
    const SElimination hits[]{{"a", "b"}, {"a", "b"}};
    CHECK(game.CompleteStep(arena, 1, {}, hits) == EAdvance::Advanced);
    CHECK(game.CompleteStep(arena, 2, {}, hits) == EAdvance::Advanced);
    CHECK(game.Scores().at("a") == 2);
    CGameSession resumed(mode, arena, game.CompletedSteps(), game.Scores());
    CHECK(resumed.CompleteStep(arena, 3, {}, hits) == EAdvance::Advanced);
    CHECK(resumed.Scores().at("a") == 4);
    CHECK(resumed.CompleteStep(arena, 4, {}, hits) == EAdvance::Decided);
    CHECK(resumed.Scores().at("a") == 6 && resumed.Decision() && resumed.Decision()->winner == "a");
}

TEST(GameModeEliminationBonusRejectsInvalidRules)
{
    auto pack = Race();
    CGameMode::Catalog catalog;
    std::string error;
    for (const auto& rule : {SEliminationBonus{49ms, 1}, {101ms, 1}, {50ms, 0}, {50ms, 101}})
    {
        pack.phases.front().bonus = rule;
        CHECK(!CGameMode::Compile({&pack, 1}, controllers, 50ms, catalog, error));
    }
    pack = Timed();
    pack.phases.front().bonus = SEliminationBonus{50ms, 1};
    CHECK(!CGameMode::Compile({&pack, 1}, controllers, 50ms, catalog, error));
}

TEST(GameModeTeamControlPhasesVariablesAndDraw)
{
    auto pack = Timed();
    pack.format = 2;
    pack.respawn_ms = 5000;
    pack.zones = {{"a", 100,100,30}, {"b",200,100,30}};
    pack.round = {{"seconds",0}};
    pack.player = {{"kills",0}};
    pack.phases = {{"ready",1s,ETimeout::NextPhase}, {"play",2s,ETimeout::FinishRound,EVictory::TeamScore,2}};
    pack.phases.back().rules = {
        {ETrigger::Second,{},0,{},{},0,0,EAction::AddRound,"seconds",1},
        {ETrigger::PlayerDefeated,{},0,{},{},0,0,EAction::AddPlayer,"kills",1},
        {ETrigger::ZoneHeld,{},0,"seconds",{},1,0,EAction::AddTeamScore,{},1}};
    const auto mode = Compile(pack, 1s);
    CGameSession match(mode, arena);
    CHECK(match.Join("one")==1 && match.Join("two")==2 && match.Join("one")==1);
    const SPresence tied[]{{"one",0},{"two",0}}, split[]{{"one",0},{"two",1}};
    CHECK(match.CompleteStep(arena,1,{},{},split) == EAdvance::PhaseChanged);
    CHECK(match.Scores().empty());
    const SElimination kills[]{{"one","two"},{"one","two"}};
    CHECK(match.CompleteStep(arena,2,{},kills,tied) == EAdvance::Advanced);
    CHECK(match.Scores().empty() && match.Teams().players.at("one").variables.at("kills")==1);
    CGameSession resumed(mode, arena, 2, match.Scores(), match.Teams());
    CHECK(resumed.CompleteStep(arena,3,{},{},split)==EAdvance::Decided);
    CHECK(resumed.Decision()->outcome==EOutcome::Draw && resumed.Scores().at("A")==1);
    CHECK(resumed.Teams().round.at("seconds")==2);
}
