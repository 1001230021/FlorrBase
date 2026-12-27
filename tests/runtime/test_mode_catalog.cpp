#include "support/server_fixture.h"
#include "Server/Game/modes/mode_catalog.h"
#include "Server/Game/entities/pack_tools.h"
#include "Engine/console.h"
#include <algorithm>
#include <fstream>

using namespace runtime_test;
using namespace std::chrono_literals;

namespace
{
std::string PackText()
{
    return R"({
        "format": 1, "id": "garden:score_race", "revision": 1,
        "worlds": {"arena": {"controller": "world_controller.deathmatch"}},
        "phases": [{"id": "play", "duration_ms": 60000,
                    "on_timeout": {"action": "finish_round"},
                    "victory": {"type": "score_race", "score_limit": 10}}]
    })";
}

std::string Replace(std::string text, std::string_view from, std::string_view to)
{
    const auto index = text.find(from);
    if (index == std::string::npos) throw std::logic_error("missing fixture field");
    text.replace(index, from.size(), to);
    return text;
}

void Save(const std::filesystem::path& path, const std::string& data)
{
    std::ofstream out(path, std::ios::binary);
    out << data;
    out.close();
    CHECK(out.good());
}
}

TEST(ModePackConsoleToolsReadFreshDiskAndLeaveRegistryAlone)
{
    CConsole console;
    console.InstallCommands();
    CHECK(console.CommandUsage("packs").has_value());
    console.ExecuteLine("packs list");
    console.ExecuteLine("packs tree garden");
    const auto root = Session().directory / "pack-tools";
    std::filesystem::create_directories(root / "base");
    Save(root / "base/pack.json", R"({"format":1,"namespace":"base","revision":1,
        "dependencies":{},"content":["mobs"]})");
    const auto file = root / "base/mobs.json";
    Save(file,R"({"format":1,"mobs":[]})");
    const auto result = pack_tools::Run(root,{"export"},false);
    CHECK(result.ok && result.text.find("Bee") != std::string::npos);
    const auto saved = pack_tools::Run(root,{"export"},true);
    constexpr std::string_view prefix = "disk configuration exported to ";
    CHECK(saved.ok && saved.text.starts_with(prefix));
    if (saved.ok && saved.text.starts_with(prefix))
    {
        const std::filesystem::path file_path(saved.text.substr(prefix.size()));
        CHECK(file_path.parent_path().parent_path() == std::filesystem::path("artifacts/pack-exports"));
        std::ifstream stream(file_path,std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(stream)),{});
        CHECK(bytes == result.text + "\n");
        stream.close();
        std::filesystem::remove(file_path);
        std::filesystem::remove(file_path.parent_path());
    }
    Save(file,R"({"format":1,"mobs":[{"id":"base:bee","controller":"melee","stats":{"damage":19},
        "growth":{"profile":"standard"}}]})");
    const auto changed = pack_tools::Run(root,{"inspect","mobs","base:bee"},true);
    CHECK(changed.ok && changed.text.find("damage\": 19") != std::string::npos);
    Save(file,R"({"format":1,"mobs":[{"id":"base:bee","controller":"invalid"}]})");
    CHECK(!pack_tools::Run(root,{"export"},false).ok);
    CHECK(!pack_tools::Run(root,{"conflicts"},true).ok);
    CHECK(pack_tools::Run(root,{"list"},true).ok);
}

TEST(ModePackDiffUsesPublishedSourcesAndIgnoresRejectedReload)
{
    Session();
    CModeCatalog catalog;
    std::string error;
    const auto step = std::chrono::milliseconds(CModeCatalog::StepMs());
    CHECK(catalog.Load("data/packs",step,error,true));
    const auto* live = catalog.LoadedSources();
    CHECK(live); if (!live) return;
    const auto initial = pack_tools::Run("data/packs",{"fingerprint","--loaded"},true,live);
    CHECK(initial.ok && initial.text == pack_tools::Run("data/packs",{"fingerprint"},true).text);
    const auto same = pack_tools::Run("data/packs",{"diff"},true,live);
    CHECK(same.ok && same.text.find("no changes") != std::string::npos);
    const auto root = Session().directory / "mode-pack-diff";
    std::filesystem::create_directories(root / "garden/modes");
    Save(root / "garden/pack.json",R"({"format":1,"namespace":"garden","revision":1,
        "dependencies":{},"content":["modes"]})");
    const auto file = root / "garden/modes/race.json";
    Save(file,Replace(PackText(),R"("revision": 1)",R"("revision": 99)"));
    const auto diff = pack_tools::Run(root,{"diff"},true,live);
    CHECK(diff.ok && diff.text.find("modes/garden:score_race/revision: 1 -> 99") != std::string::npos);
    Save(file,"{}");
    CHECK(!catalog.Load(root,step,error,true));
    CHECK(catalog.LoadedSources() == live);
    Save(file,Replace(PackText(),R"("revision": 1)",R"("revision": 99)"));
    CHECK(catalog.Load(root,step,error,true));
    const auto updated = pack_tools::Run(root,{"fingerprint","--loaded"},true,catalog.LoadedSources());
    CHECK(updated.ok && updated.text != initial.text);
    const auto accepted = pack_tools::Run(root,{"diff"},true,catalog.LoadedSources());
    CHECK(accepted.ok && accepted.text.find("modes/garden:score_race/revision") == std::string::npos);
    CHECK(accepted.text.find("mobs/base:beetle") != std::string::npos);
}

TEST(ModePackDependencyFailurePreservesPublishedRules)
{
    const auto root = Session().directory / "mode-pack-graph";
    std::filesystem::create_directories(root / "garden/modes");
    std::filesystem::create_directories(root / "base");
    const auto manifest = root / "base/pack.json";
    Save(manifest, R"({"format":1,"namespace":"base","revision":2,"dependencies":{},"content":[]})");
    Save(root / "garden/pack.json", R"({"format":1,"namespace":"garden","revision":1,
        "dependencies":{"base":2},"content":["modes"]})");
    Save(root / "garden/modes/race.json", PackText());
    CModeCatalog catalog;
    std::string error;
    CHECK(catalog.Load(root, 50ms, error, true));
    const auto original = catalog.Find("garden:score_race");
    CHECK(original);
    Save(manifest, R"({"format":1,"namespace":"base","revision":1,"dependencies":{},"content":[]})");
    CHECK(!catalog.Load(root, 50ms, error, true));
    CHECK(error.find("requires base") != std::string::npos);
    CHECK(catalog.Find("garden:score_race") == original);
}

TEST(ModePackOverridesRespectRevisionAndPreserveLiveRules)
{
    const auto root = Session().directory / "mode-layers";
    std::filesystem::create_directories(root / "garden/modes");
    std::filesystem::create_directories(root / "balance");
    Save(root / "garden/pack.json", R"({"format":1,"namespace":"garden","revision":1,
        "dependencies":{},"content":["modes"]})");
    Save(root / "garden/modes/race.json", PackText());
    Save(root / "balance/pack.json", R"({"format":1,"namespace":"balance","revision":1,
        "dependencies":{"garden":1},"content":["overrides"],"priority":10})");
    const auto file = root / "balance/overrides.json";
    Save(file,R"({"format":1,"modes":{"garden:score_race":{"revision":2}}})");
    CModeCatalog catalog;
    std::string error;
    CHECK(catalog.Load(root, 50ms, error, true));
    const auto live = catalog.Find("garden:score_race");
    CHECK(live); if (!live) return;
    CHECK(live->Pack().revision == 2);
    Save(file,R"({"format":1,"modes":{"garden:score_race":{"revision":1}}})");
    CHECK(!catalog.Load(root, 50ms, error, true));
    CHECK(catalog.Find("garden:score_race") == live);
    Save(file,R"({"format":1,"modes":{"garden:score_race":{"revision":3}}})");
    CHECK(catalog.Load(root, 50ms, error, true));
    CHECK(catalog.Find("garden:score_race")->Pack().revision == 3);
    CHECK(live->Pack().revision == 2);
}

TEST(ModePackWindowRequiresActualStep)
{
    const auto directory = Session().directory / "short-window";
    std::filesystem::create_directories(directory);
    Save(directory / "window.json", Replace(PackText(), R"("victory":)", R"("rules": [{
        "when":"player_defeated", "if":{"remaining_ms_lte":20},
        "then":{"action":"add_score","target":"attacker","value":1}}], "victory":)"));
    CModeCatalog catalog;
    std::string error;
    CHECK(catalog.Load(directory, 20ms, error));
    CHECK(!catalog.Load(directory, 50ms, error));
    CHECK(catalog.Find("garden:score_race")->Step() == 20ms);
}

TEST(ModePackCatalogRejectsInvalidInputAtomically)
{
    const auto directory = Session().directory / "invalid-packs";
    std::filesystem::create_directories(directory);
    const auto file = directory / "a.json";
    const auto text = PackText();
    Save(file, text);
    CModeCatalog catalog;
    std::string error;
    CHECK(catalog.Load(directory, 50ms, error));
    const auto original = catalog.Find("garden:score_race");
    CHECK(original); if (!original) return;
    const auto reject = [&](const std::string& invalid) {
        Save(directory / "b.json", invalid);
        CHECK(!catalog.Load(directory, 50ms, error));
        CHECK(error.find("b.json") != std::string::npos);
        CHECK(catalog.Entries().size() == 1 && catalog.Find(original->Pack().id) == original);
    };
    reject(text);
    reject("{");
    reject(std::string(65537, ' '));
    reject(Replace(text, "{", R"({"typo":0,)"));
    reject(Replace(text, "{", R"({"format":1,)"));
    reject(Replace(text, "60000", "60001"));
    reject(Replace(text, "60000", "true"));
    reject(Replace(text, "60000", "0"));
    reject(Replace(text, "60000", "86401000"));
    reject(Replace(text, "world_controller.deathmatch", "world_controller.open"));
    reject(Replace(text, "garden:score_race", "fbt:timed_deathmatch"));
    reject(Replace(text, "garden:score_race", "no_namespace"));
    reject(Replace(text, "score_limit", "score_limt"));
    reject(Replace(text, "finish_round", "next_phase"));
    reject(Replace(text, R"("score_limit": 10)", R"("score_limit": 0)"));
    reject(Replace(text, R"("revision": 1)", R"("revision": 2147483648)"));
    CHECK(!catalog.Load(directory / "missing", 50ms, error));
    CHECK(catalog.Find(original->Pack().id) == original);
}

TEST(ModePackReloadKeepsLiveSessionAndRequiresNewRevision)
{
    const auto directory = Session().directory / "reload-packs";
    std::filesystem::create_directories(directory);
    const auto file = directory / "a.json";
    const auto text = PackText();
    Save(file, text);
    CModeCatalog catalog;
    std::string error;
    CHECK(catalog.Load(directory, 50ms, error));
    const auto initial = catalog.Find("garden:score_race");
    CHECK(initial); if (!initial) return;
    fbs::mode::CGameSession first(initial, {1, 1});
    CHECK(catalog.Load(directory, 50ms, error));
    CHECK(catalog.Find(initial->Pack().id) == initial);
    const auto changed = Replace(text, "60000", "120000");
    Save(file, changed);
    CHECK(!catalog.Load(directory, 50ms, error));
    CHECK(error.find("revision") != std::string::npos);
    Save(file, Replace(changed, R"("revision": 1)", R"("revision": 2)"));
    CHECK(catalog.Load(directory, 50ms, error));
    fbs::mode::CGameSession second(catalog.Find(initial->Pack().id), {2, 1});
    CHECK(first.RemainingSteps() == 1200 && second.RemainingSteps() == 2400);
    Save(file, text);
    CHECK(!catalog.Load(directory, 50ms, error));
    CHECK(catalog.Find(initial->Pack().id)->Pack().revision == 2);
}

TEST(ModePackDeathmatchUsesWaitingRoomPermissionsAndExistingTimer)
{
    CServerTestAccess fixture;
    auto* rooms = fixture.server.GetWorldModule();
    std::string error;
    CHECK(rooms->ReloadModes(error, true));
    CHECK(rooms->ModeCatalog().Entries().empty());
    CHECK(rooms->Init());
    const auto preset = rooms->ModeCatalog().Find("garden:score_race");
    CHECK(preset); if (!preset) return;
    const auto& phase = preset->Pack().phases.front();
    const int limit = static_cast<int>(phase.score_limit);
    const int seconds = static_cast<int>(phase.duration.count() / 1000);
    CHECK(limit > 0); if (!limit) return;
    auto* waiting = rooms->CreateRoomWorld("data/maps/test.tmj", world_controller_keys::deathmatch, 7834);
    CHECK(waiting); if (!waiting) return;
    auto* host = fixture.Player(*waiting, 45);
    auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
    CHECK(config); if (!config) return;
    const auto apply = [&](const std::string& id) {
        CHECK(config->HandlePlayerCommand(*waiting, *host, {"/setting", "mode_pack", id}));
    };
    const auto& params = config->GetConfig().game_controller_params;
    CHECK(config->HandlePlayerCommand(*waiting, *host, {"/modes"}));
    CHECK(config->HandlePlayerCommand(*waiting, *host, {"/modes", "0"}));
    CHECK(config->HandlePlayerCommand(*waiting, *host, {"/modes", "99999999999999999"}));
    config->SetOwner("another-owner", 99);
    apply("garden:score_race");
    CHECK(!params.Contains("round_seconds") && !params.Contains("score_limit"));
    config->SetOwner(host->GetAccountName(), host->SessionGeneration());
    apply("garden:score_race");
    CHECK(params.GetInt("score_limit", -1) == limit && params.GetInt("round_seconds", -1) == seconds);
    apply("garden:missing");
    CHECK(params.GetInt("score_limit", -1) == limit);
    apply("garden:timed_ffa");
    CHECK(params.GetInt("score_limit", -1) == 0);
    apply("garden:score_race");
    config->RequestStart();
    rooms->Tick(.05f);
    auto* game = rooms->FindRoomWorld(7834);
    CHECK(game && game != waiting && game->GameplayEvents().TracksPlayerDefeats());
    apply("garden:timed_ffa");
    CHECK(params.GetInt("score_limit", -1) == limit);
    const auto progress = rooms->CaptureTopology().rooms.at(0).mode;
    CHECK(progress && progress->score_limit == limit && progress->seconds == seconds);
    CHECK(progress && progress->id == preset->Pack().id && progress->revision == preset->Pack().revision &&
          progress->pack_format == 1);
    if (!progress || !game) return;
    const auto file = Session().directory / "mode-preset.json";
    CHECK(CHotReloadSnapshotService::Capture(fixture.server, file, error));
    CHECK(CHotReloadSnapshotService::Restore(fixture.server, file, error));
    game = rooms->FindRoomWorld(7834);
    CHECK(game && game->GameplayEvents().TracksPlayerDefeats());
    if (!game) return;
    const auto waiting_id = rooms->CaptureTopology().rooms.at(0).waiting_world;
    // Keep the workload bounded even if the sample is tuned to a very high limit.
    const int hits = std::min(limit, 100);
    for (int i = 0; i < hits; ++i)
        game->GameplayEvents().Publish(SPlayerDefeated{{{}, "scorer", {}}, {{}, "target-" + std::to_string(i), {}}});
    auto& facts = game->GameplayEvents();
    for (int i = 0; i < 5000; ++i) facts.Publish(SAreaEntered{});
    CHECK(facts.ReadAfter(0).history_lost);
    CHECK(facts.PendingDefeats().size() == static_cast<std::size_t>(hits));
    CHECK(!CHotReloadSnapshotService::Capture(fixture.server, file, error));
    rooms->Tick(.05f);
    if (hits < limit)
    {
        const auto running = rooms->CaptureTopology().rooms.at(0).mode;
        CHECK(running && running->scores.at("scorer") == static_cast<std::uint32_t>(hits));
        return;
    }
    CHECK(rooms->FindRoomWorld(7834) == rooms->FindWorldById(waiting_id));
    CHECK(!rooms->CaptureTopology().rooms.at(0).mode);
}

TEST(ModePackFrozenSnapshotSurvivesMissingCatalogAndRejectsConflicts)
{
    const auto path = Session().directory / "frozen-pack.json";
    const auto bad = Session().directory / "bad-frozen-pack.json";
    std::string error;
    std::uint32_t waiting_id = 0;
    {
        CServerTestAccess fixture;
        auto* rooms = fixture.server.GetWorldModule();
        CHECK(rooms->Init());
        auto* waiting = rooms->CreateRoomWorld("data/maps/test.tmj", world_controller_keys::deathmatch, 7835);
        CHECK(waiting); if (!waiting) return;
        waiting_id = waiting->GetId();
        auto* host = fixture.Player(*waiting, 45);
        auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
        CHECK(config); if (!config) return;
        const auto choose = [&] {
            CHECK(config->HandlePlayerCommand(*waiting, *host, {"/setting", "mode_pack", "garden:timed_ffa"}));
        };
        choose();
        const auto original = config->GetConfig().selected_mode;
        CHECK(original && original == rooms->ModeCatalog().Find("garden:timed_ffa"));
        if (!original) return;
        CHECK(!config->ApplyConfigChanges(*host, {{"controller.round_seconds", "bad", false}}).ok);
        CHECK(config->GetConfig().selected_mode == original);
        CHECK(config->ApplyConfigChanges(*host, {{"controller.round_seconds",
            config->GetConfig().game_controller_params.Get("round_seconds"), false}}).ok);
        CHECK(!config->GetConfig().selected_mode);
        choose();
        config->RequestStart();
        rooms->Tick(.05f);
        rooms->Tick(.05f);
        auto* game = rooms->FindRoomWorld(7835);
        CHECK(game && game != waiting);
        CHECK(CHotReloadSnapshotService::Capture(fixture.server, path, error));
        for (std::string_view fault : {"revision", "id", "duration", "missing", "format", "step", "legacy"})
        {
            auto root = LoadJsonFile(path, error);
            CHECK(root); if (!root) return;
            auto* sections = json_object_get(root.get(), "sections");
            auto* topology = json_object_get(sections, "world_topology");
            auto* room = json_array_get(json_object_get(json_object_get(topology, "data"), "rooms"), 0);
            auto* mode = json_object_get(room, "mode");
            auto* worlds = json_object_get(json_object_get(sections, "worlds"), "data");
            json_t* data = nullptr;
            for (size_t i = 0; i < json_array_size(worlds); ++i)
            {
                auto* world = json_array_get(worlds, i);
                if (json_integer_value(json_object_get(world, "world_id")) == waiting_id)
                    data = json_object_get(json_object_get(world, "controller"), "data");
            }
            auto* pack = json_object_get(data, "mode_pack");
            CHECK(pack && mode); if (!pack || !mode) return;
            if (fault == "revision") json_object_set_new(mode, "revision", json_integer(original->Pack().revision + 1));
            if (fault == "id") json_object_set_new(pack, "id", json_string("other:same_settings"));
            if (fault == "duration") json_object_set_new(json_array_get(json_object_get(pack, "phases"), 0),
                                                         "duration_ms", json_integer(1234));
            if (fault == "missing") json_object_del(data, "mode_pack");
            if (fault == "format") json_object_del(mode, "pack_format");
            if (fault == "step") json_object_set_new(data, "mode_step_ms", json_integer(0));
            if (fault == "legacy") json_object_set_new(topology, "version", json_integer(4));
            CHECK(WriteJsonAtomically(bad, root.get(), error));
            CHECK(!CHotReloadSnapshotService::Restore(fixture.server, bad, error));
            CHECK(!error.empty() && rooms->FindRoomWorld(7835) == game);
            if (rooms->FindRoomWorld(7835) != game) return;
        }
    }
    CServerTestAccess fresh;
    auto* rooms = fresh.server.GetWorldModule();
    CHECK(rooms->ModeCatalog().Entries().empty());
    const bool ok = CHotReloadSnapshotService::Restore(fresh.server, path, error);
    if (!ok) std::printf("Frozen mode restore: %s\n", error.c_str());
    CHECK(ok); if (!ok) return;
    const auto progress = rooms->CaptureTopology().rooms.at(0).mode;
    CHECK(progress && progress->id == "garden:timed_ffa" && progress->pack_format == 1 && progress->completed == 1);
    auto* waiting = rooms->FindWorldById(waiting_id);
    CHECK(waiting); if (!waiting) return;
    auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
    CHECK(config && config->GetConfig().selected_mode);
    rooms->Tick(.05f);
    const auto next = rooms->CaptureTopology().rooms.at(0).mode;
    CHECK(next && next->completed == 2);
}

TEST(ModePackFinalSprintRestoresBonusWithoutFiles)
{
    const auto file = Session().directory / "final-sprint.json";
    std::string error;
    {
        CServerTestAccess fixture;
        auto* rooms = fixture.server.GetWorldModule();
        CHECK(rooms->Init());
        auto* waiting = rooms->CreateRoomWorld("data/maps/test.tmj", world_controller_keys::deathmatch, 7836);
        CHECK(waiting); if (!waiting) return;
        auto* host = fixture.Player(*waiting, 45);
        auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
        CHECK(config); if (!config) return;
        CHECK(config->HandlePlayerCommand(*waiting, *host, {"/setting", "mode_pack", "garden:final_sprint"}));
        config->RequestStart();
        rooms->Tick(.05f);
        auto* game = rooms->FindRoomWorld(7836);
        CHECK(game && game != waiting); if (!game || game == waiting) return;
        const auto initial = rooms->CaptureTopology().rooms.at(0).mode;
        CHECK(initial && initial->bonus && initial->pack_format == 1);
        if (!initial || !initial->bonus) return;
        // Advance to the exact edge using the normal world tick, with no clock edits.
        const auto window = initial->bonus->remaining_at_most.count() / initial->step_ms;
        const auto total = (initial->seconds * 1000 + initial->step_ms - 1) / initial->step_ms;
        // Keep this integration fixture bounded if an operator replaces the example.
        const bool suitable = total > window && total - window <= 2400 && initial->score_limit > 3 &&
                              initial->bonus->extra_points == 1;
        CHECK(suitable); if (!suitable) return;
        for (int i = 1; i < total - window; ++i) rooms->Tick(.05f);
        game->GameplayEvents().Publish(SPlayerDefeated{{{}, "a", {}}, {{}, "b", {}}});
        rooms->Tick(.05f);
        const auto edge = rooms->CaptureTopology().rooms.at(0).mode;
        CHECK(edge && edge->scores.at("a") == 1);
        CHECK(CHotReloadSnapshotService::Capture(fixture.server, file, error));
        auto root = LoadJsonFile(file, error);
        CHECK(root); if (!root) return;
        auto* section = json_object_get(json_object_get(root.get(), "sections"), "world_topology");
        auto* room = json_array_get(json_object_get(json_object_get(section, "data"), "rooms"), 0);
        json_object_set_new(json_object_get(room, "mode"), "bonus_points", json_integer(99));
        const auto bad = Session().directory / "bad-sprint.json";
        CHECK(WriteJsonAtomically(bad, root.get(), error));
        CHECK(!CHotReloadSnapshotService::Restore(fixture.server, bad, error));
        CHECK(rooms->FindRoomWorld(7836) == game);
    }
    CServerTestAccess fresh;
    auto* rooms = fresh.server.GetWorldModule();
    const bool ok = CHotReloadSnapshotService::Restore(fresh.server, file, error);
    CHECK(ok); if (!ok) return;
    auto* game = rooms->FindRoomWorld(7836);
    CHECK(game); if (!game) return;
    for (int i = 0; i < 2; ++i)
        game->GameplayEvents().Publish(SPlayerDefeated{{{}, "a", {}}, {{}, "b", {}}});
    rooms->Tick(.05f);
    const auto after = rooms->CaptureTopology().rooms.at(0).mode;
    CHECK(after && after->id == "garden:final_sprint" && after->bonus && after->scores.at("a") == 3);
}

void PrintWorldDemoTrace(const std::filesystem::path& path);

TEST(ModePackTeamControlDemo)
{
    const auto file = Session().directory / "control.json";
    std::string error;
    {
        CServerTestAccess fixture;
        auto* rooms = fixture.server.GetWorldModule();
        CHECK(rooms->Init());
        auto* waiting = rooms->CreateRoomWorld("data/maps/control.tmj", world_controller_keys::deathmatch, 7837);
        CHECK(waiting); if (!waiting) return;
        auto* host = fixture.Player(*waiting,45,"ctrl-a");
        auto* other = fixture.Player(*waiting,46,"ctrl-b");
        auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
        CHECK(config); if (!config) return;
        CHECK(config->HandlePlayerCommand(*waiting,*host,{"/setting","mode_pack","garden:control"}));
        config->RequestStart();
        rooms->Tick(.05f);
        auto* game = rooms->FindRoomWorld(7837);
        CHECK(game && game != waiting); if (!game || game == waiting) return;
        auto& demo = rooms->Demo();
        CHECK(demo.Start(*game,Session().directory / "control-demo"));
        auto* a = host->GetEntity();
        auto* b = other->GetEntity();
        CHECK(a && b); if (!a || !b) return;
        const auto initial = rooms->CaptureTopology().rooms.at(0).mode;
        CHECK(initial && initial->pack_format == 2); if (!initial) return;
        const int hz = 1000 / initial->step_ms;
        auto advance = [&](int ticks, float from, float to) {
            for (int i=1; i<=ticks; ++i)
            {
                a->Pos() = a->PrevPos() = {3940.f,4096.f};
                b->Pos() = b->PrevPos() = {from + (to-from)*i/ticks,4096.f};
                rooms->Tick(.05f);
            }
        };
        advance(10*hz-initial->completed,5632,4252);
        CHECK(demo.Mark());
        advance(hz,4252,4252);
        const auto contested = rooms->CaptureTopology().rooms.at(0).mode;
        CHECK(contested && contested->teams.players.size()==2 && contested->teams.round.at("points")==0);
        advance(hz,4252,4900);
        const auto held = rooms->CaptureTopology().rooms.at(0).mode;
        CHECK(held && held->teams.round.at("points")==1 && held->teams.round.at("seconds")==2);
        CHECK(demo.Mark());
        advance(hz,4900,5632);
        CHECK(demo.Stop());
        PrintWorldDemoTrace(demo.Path());
        auto* flower = dynamic_cast<CPlayerFlower*>(b);
        CHECK(flower); if (!flower) return;
        flower->EnterDeathState();
        rooms->Tick(.05f);
        CHECK(flower->IsDead());
        CHECK(CHotReloadSnapshotService::Capture(fixture.server,file,error));
        auto root = LoadJsonFile(file,error);
        CHECK(root); if (!root) return;
        auto* section=json_object_get(json_object_get(root.get(),"sections"),"world_topology");
        auto* room=json_array_get(json_object_get(json_object_get(section,"data"),"rooms"),0);
        auto* row=json_array_get(json_object_get(json_object_get(room,"mode"),"roster"),0);
        CHECK(row); if (!row) return;
        json_object_set_new(row,"side",json_integer(3));
        const auto bad=Session().directory / "bad-control.json";
        CHECK(WriteJsonAtomically(bad,root.get(),error));
        CHECK(!CHotReloadSnapshotService::Restore(fixture.server,bad,error));
        CHECK(rooms->FindRoomWorld(7837)==game);
    }
    CServerTestAccess fresh;
    const bool ok=CHotReloadSnapshotService::Restore(fresh.server,file,error);
    CHECK(ok); if (!ok) return;
    auto* rooms=fresh.server.GetWorldModule();
    rooms->Tick(.05f);
    const auto restored=rooms->CaptureTopology().rooms.at(0).mode;
    CHECK(restored && restored->teams.players.size()==2 && restored->teams.round.at("points")==3);
    if (!restored) return;
    auto* game = rooms->FindRoomWorld(7837);
    CHECK(game); if (!game) return;
    const auto dead = [&] {
        int count = 0;
        for (auto* player : game->Players())
            if (player && player->GetEntity() && player->GetEntity()->IsDead()) ++count;
        return count;
    };
    CHECK(dead()==1);
    for (int i=1; i<5000/restored->step_ms-1; ++i) rooms->Tick(.05f);
    CHECK(dead()==1);
    rooms->Tick(.05f);
    CHECK(dead()==0);
    const auto players=game->Players();
    CHECK(players.size()==2);
    if (players.size()!=2) return;
    const auto waiting_id=rooms->CaptureTopology().rooms.at(0).waiting_world;
    // Hold opposite zones. The leader retains its advantage after the respawn.
    const int limit=60*1000/restored->step_ms;
    for (int i=0; i<limit && rooms->FindRoomWorld(7837)==game; ++i)
    {
        for (size_t j=0; j<players.size(); ++j)
        {
            auto* body=players[j]->GetEntity();
            CHECK(body); if (!body) return;
            body->Pos()=body->PrevPos()={j ? 5632.f : 2560.f,4096.f};
        }
        rooms->Tick(.05f);
    }
    CHECK(rooms->FindRoomWorld(7837)==rooms->FindWorldById(waiting_id));
    CHECK(!rooms->CaptureTopology().rooms.at(0).mode);
}
