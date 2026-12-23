#include "support/server_fixture.h"
#include "Server/Game/modes/mode_catalog.h"
#include <fstream>

using namespace runtime_test;
using namespace std::chrono_literals;

namespace
{
std::string PackText()
{
    std::ifstream input("data/modes/score_race.json");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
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
    CHECK(params.GetInt("score_limit", -1) == 10 && params.GetInt("round_seconds", -1) == 60);
    apply("garden:missing");
    CHECK(params.GetInt("score_limit", -1) == 10);
    apply("garden:timed_ffa");
    CHECK(params.GetInt("score_limit", -1) == 0);
    apply("garden:score_race");
    config->RequestStart();
    rooms->Tick(.05f);
    auto* game = rooms->FindRoomWorld(7834);
    CHECK(game && game != waiting && game->GameplayEvents().TracksPlayerDefeats());
    apply("garden:timed_ffa");
    CHECK(params.GetInt("score_limit", -1) == 10);
    const auto progress = rooms->CaptureTopology().rooms.at(0).mode;
    CHECK(progress && progress->score_limit == 10 && progress->seconds == 60);
    if (!progress || !game) return;
    const auto file = Session().directory / "mode-preset.json";
    CHECK(CHotReloadSnapshotService::Capture(fixture.server, file, error));
    CHECK(CHotReloadSnapshotService::Restore(fixture.server, file, error));
    game = rooms->FindRoomWorld(7834);
    CHECK(game && game->GameplayEvents().TracksPlayerDefeats());
    if (!game) return;
    const auto waiting_id = rooms->CaptureTopology().rooms.at(0).waiting_world;
    for (int i = 0; i < 10; ++i)
        game->GameplayEvents().Publish(SPlayerDefeated{{{}, "scorer", {}}, {{}, "target-" + std::to_string(i), {}}});
    rooms->Tick(.05f);
    CHECK(rooms->FindRoomWorld(7834) == rooms->FindWorldById(waiting_id));
    CHECK(!rooms->CaptureTopology().rooms.at(0).mode);
}
