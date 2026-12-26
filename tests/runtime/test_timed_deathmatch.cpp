#include "support/server_fixture.h"

using namespace runtime_test;

TEST(TimedDeathmatchReturnsOnceAndCanRestart)
{
    CServerTestAccess fixture;
    auto* rooms = fixture.server.GetWorldModule();
    auto* waiting = rooms->CreateRoomWorld("data/maps/test.tmj", world_controller_keys::deathmatch, 7816);
    CHECK(waiting); if (!waiting) return;
    auto* host = fixture.Player(*waiting, 45);
    auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
    CHECK(config); if (!config) return;
    std::string setting;
    CHECK(config->ResolveCommandKey("round_seconds", setting) && setting == "controller.round_seconds");
    CHECK(config->BuildConfigSchemaJson().find(setting) != std::string::npos);
    for (const auto* invalid : {"-1", "86401", "1.5", "5s", ""})
        CHECK(!config->ApplyConfigChanges(*host, {{"controller.round_seconds", invalid, false}}).ok);
    CHECK(config->ApplyConfigChanges(*host, {{"controller.round_seconds", "1", false}}).ok);
    for (int round = 0; round < 2; ++round)
    {
        config->RequestStart();
        rooms->Tick(.05f);
        auto* game = rooms->FindRoomWorld(7816);
        CHECK(game && game != waiting && host->GetWorld() == game);
        if (!game || game == waiting) return;
        const auto id = game->GetId();
        CHECK(!rooms->FinishRoomGame(*game));
        CHECK(!rooms->DestroyWorldById(waiting->GetId()));
        rooms->Tick(0.f);
        for (int i = 0; i < 19; ++i) rooms->Tick(.05f);
        CHECK(rooms->FindRoomWorld(7816) == game);
        CHECK(rooms->CaptureTopology().rooms.at(0).mode.value().completed == 19);
        rooms->Tick(.05f);
        CHECK(rooms->FindRoomWorld(7816) == waiting && host->GetWorld() == waiting);
        CHECK(!rooms->FindWorldById(id));
        CHECK(!rooms->CaptureTopology().rooms.at(0).mode);
        CHECK(config->GetConfig().destination_world_id == SWaitingControllerConfig::invalid_world_id);
    }
}

TEST(TimedDeathmatchOptInPreservesFreePlay)
{
    CServerTestAccess fixture;
    auto* rooms = fixture.server.GetWorldModule();
    auto* waiting = rooms->CreateRoomWorld("data/maps/test.tmj", world_controller_keys::deathmatch, 7817);
    CHECK(waiting); if (!waiting) return;
    auto* host = fixture.Player(*waiting, 45);
    auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
    CHECK(config); if (!config) return;
    CHECK(config->ApplyConfigChanges(*host, {{"controller.round_seconds", "0", false}}).ok);
    config->RequestStart();
    rooms->Tick(.05f);
    auto* game = rooms->FindRoomWorld(7817);
    CHECK(game && game != waiting);
    CHECK(!rooms->CaptureTopology().rooms.at(0).mode);
    for (int i = 0; i < 21; ++i) rooms->Tick(.05f);
    CHECK(rooms->FindRoomWorld(7817) == game && host->GetWorld() == game);
    const auto file = Session().directory / "legacy-deathmatch.json";
    std::string error;
    CHECK(CHotReloadSnapshotService::Capture(fixture.server, file, error));
    auto root = LoadJsonFile(file, error);
    CHECK(root); if (!root) return;
    auto* section = json_object_get(json_object_get(root.get(), "sections"), "world_topology");
    json_object_set_new(section, "version", json_integer(2));
    CHECK(WriteJsonAtomically(file, root.get(), error));
    CHECK(CHotReloadSnapshotService::Restore(fixture.server, file, error));
    CHECK(!rooms->CaptureTopology().rooms.at(0).mode);
}

TEST(TimedDeathmatchRestoresRemainingStepsAndRejectsCorruptProgress)
{
    const auto path = Session().directory / "timed-dm.json";
    const auto bad = Session().directory / "bad-timed-dm.json";
    std::string error;
    std::uint32_t waiting_id = 0;
    {
        CServerTestAccess fixture;
        auto* rooms = fixture.server.GetWorldModule();
        auto* waiting = rooms->CreateRoomWorld("data/maps/test.tmj", world_controller_keys::deathmatch, 7818);
        CHECK(waiting); if (!waiting) return;
        waiting_id = waiting->GetId();
        auto* host = fixture.Player(*waiting, 45);
        auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
        CHECK(config); if (!config) return;
        CHECK(config->ApplyConfigChanges(*host, {{"controller.round_seconds", "1", false}}).ok);
        config->RequestStart();
        rooms->Tick(.05f);
        for (int i = 0; i < 13; ++i) rooms->Tick(.05f);
        CHECK(CHotReloadSnapshotService::Capture(fixture.server, path, error));
        // A timer-only v3 snapshot has precisely the same room fields.
        auto legacy = LoadJsonFile(path, error);
        CHECK(legacy); if (!legacy) return;
        auto* topology = json_object_get(json_object_get(legacy.get(), "sections"), "world_topology");
        json_object_set_new(topology, "version", json_integer(3));
        CHECK(WriteJsonAtomically(path, legacy.get(), error));
        auto* game = rooms->FindRoomWorld(7818);
        for (const auto* field : {"revision", "seconds", "step_ms", "completed", "generation", "missing"})
        {
            auto root = LoadJsonFile(path, error);
            CHECK(root); if (!root) return;
            auto* section = json_object_get(json_object_get(root.get(), "sections"), "world_topology");
            auto* room = json_array_get(json_object_get(json_object_get(section, "data"), "rooms"), 0);
            if (std::string_view(field) == "missing") json_object_del(room, "mode");
            else json_object_set_new(json_object_get(room, "mode"), field, json_integer(9999));
            CHECK(WriteJsonAtomically(bad, root.get(), error));
            CHECK(!CHotReloadSnapshotService::Restore(fixture.server, bad, error));
            CHECK(!error.empty() && rooms->FindRoomWorld(7818) == game);
            CHECK(rooms->CaptureTopology().rooms.at(0).mode.value().completed == 13);
        }
    }
    CServerTestAccess restored;
    auto* rooms = restored.server.GetWorldModule();
    const bool ok = CHotReloadSnapshotService::Restore(restored.server, path, error);
    if (!ok) std::printf("timed deathmatch restore: %s\n", error.c_str());
    CHECK(ok); if (!ok) return;
    auto* waiting = rooms->FindWorldById(waiting_id);
    CHECK(waiting && rooms->FindRoomWorld(7818) != waiting);
    for (int i = 0; i < 6; ++i) rooms->Tick(.05f);
    CHECK(rooms->CaptureTopology().rooms.at(0).mode.value().completed == 19);
    rooms->Tick(.05f);
    CHECK(rooms->FindRoomWorld(7818) == waiting);
}

TEST(TimedDeathmatchChatStartAndCancelledEntry)
{
    CServerTestAccess fixture;
    auto* rooms = fixture.server.GetWorldModule();
    auto* waiting = rooms->CreateRoomWorld("data/maps/test.tmj", world_controller_keys::deathmatch, 7819);
    CHECK(waiting); if (!waiting) return;
    auto* host = fixture.Player(*waiting, 45);
    auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
    CHECK(config); if (!config) return;
    CHECK(config->HandlePlayerCommand(*waiting, *host, {"/setting", "round_seconds", "1"}));
    CHECK(config->HandlePlayerCommand(*waiting, *host, {"/start"}));
    auto* game = rooms->FindRoomWorld(7819);
    CHECK(game && game != waiting);
    CHECK(rooms->CaptureTopology().rooms.at(0).mode.value().completed == 0);
    rooms->Tick(.05f);
    CHECK(host->GetWorld() == game);
    const auto entered = rooms->CaptureTopology();
    CHECK(entered.rooms.at(0).mode && entered.rooms.at(0).mode->completed == 0);
    if (!entered.rooms.at(0).mode) return;
    for (int i = 0; i < 19; ++i) rooms->Tick(.05f);
    CHECK(rooms->FindRoomWorld(7819) == game);
    rooms->Tick(.05f);
    CHECK(rooms->FindRoomWorld(7819) == waiting && host->GetWorld() == waiting);
    // Simulate a candidate for which no player transfer commits.
    CHECK(rooms->CreateRoomGameWorld(7819));
    rooms->Tick(.05f);
    CHECK(rooms->FindRoomWorld(7819) == waiting);
    CHECK(!rooms->CaptureTopology().rooms.at(0).mode);
}

TEST(ScoredDeathmatchCreditsFatalDamageAndResumes)
{
    const auto path = Session().directory / "scored-dm.json";
    const auto bad = Session().directory / "bad-scored-dm.json";
    std::string error, scorer, victim;
    std::uint32_t waiting_id = 0;
    {
        CServerTestAccess fixture;
        CHECK(CAccountDataStore::CommitRegistration("score-guest", "offline-fixture-hash", "", "127.0.0.1", &error));
        auto* rooms = fixture.server.GetWorldModule();
        auto* waiting = rooms->CreateRoomWorld("data/maps/test.tmj", world_controller_keys::deathmatch, 7831);
        CHECK(waiting); if (!waiting) return;
        waiting_id = waiting->GetId();
        auto* host = fixture.Player(*waiting, 45);
        auto* other = fixture.Player(*waiting, 46, "score-guest");
        auto* config = dynamic_cast<CWaitingController*>(waiting->GetController());
        CHECK(config); if (!config) return;
        CHECK(!config->ApplyConfigChanges(*host, {{"controller.score_limit", "2", false}}).ok);
        CHECK(config->ApplyConfigChanges(*host, {{"controller.round_seconds", "60", false},
                                                {"controller.score_limit", "2", false}}).ok);
        CHECK(!config->ApplyConfigChanges(*host, {{"controller.round_seconds", "0", false}}).ok);
        config->RequestStart();
        rooms->Tick(.05f);
        rooms->Tick(.05f);
        auto* game = rooms->FindRoomWorld(7831);
        CHECK(game && game != waiting && game->GameplayEvents().TracksPlayerDefeats());
        scorer = host->CharacterId();
        victim = other->CharacterId();
        CHECK(!scorer.empty() && !victim.empty() && scorer != victim);
        CHECK(host->GetEntity() && other->GetEntity());
        if (!game || !host->GetEntity() || !other->GetEntity()) return;
        other->GetEntity()->TakeDamage(1.e9f, host->GetEntity(), EDamageType::Normal);
        // Spawn protection must suppress both death and credit.
        CHECK(!rooms->HasPendingEliminations());
        auto* flower = dynamic_cast<CPlayerFlower*>(other->GetEntity());
        CHECK(flower); if (!flower) return;
        for (auto* state : flower->FindStates<CInvincibleState>()) flower->RemoveState(state);
        other->GetEntity()->TakeDamage(1.e9f, host->GetEntity(), EDamageType::Normal);
        CHECK(rooms->HasPendingEliminations());
        CHECK(!CHotReloadSnapshotService::Capture(fixture.server, bad, error));
        rooms->Tick(.05f);
        CHECK(!rooms->HasPendingEliminations());
        auto progress = rooms->CaptureTopology().rooms.at(0).mode;
        CHECK(progress && progress->scores == (fbs::mode::TScores{{scorer, 1}}));
        if (!progress || progress->scores.empty()) return;
        error.clear();
        CHECK(CHotReloadSnapshotService::Capture(fixture.server, path, error));
        auto legacy = LoadJsonFile(path, error);
        CHECK(legacy); if (!legacy) return;
        auto* topology = json_object_get(json_object_get(legacy.get(), "sections"), "world_topology");
        json_object_set_new(topology, "version", json_integer(4));
        CHECK(WriteJsonAtomically(path, legacy.get(), error));
        for (const auto* field : {"limit", "missing", "duplicate", "finished"})
        {
            auto root = LoadJsonFile(path, error);
            CHECK(root); if (!root) return;
            auto* section = json_object_get(json_object_get(root.get(), "sections"), "world_topology");
            auto* room = json_array_get(json_object_get(json_object_get(section, "data"), "rooms"), 0);
            auto* mode = json_object_get(room, "mode");
            auto* scores = json_object_get(mode, "scores");
            if (std::string_view(field) == "limit") json_object_set_new(mode, "score_limit", json_integer(3));
            else if (std::string_view(field) == "missing") json_object_del(mode, "scores");
            else if (std::string_view(field) == "duplicate") json_array_append(scores, json_array_get(scores, 0));
            else json_object_set_new(json_array_get(scores, 0), "points", json_integer(2));
            CHECK(WriteJsonAtomically(bad, root.get(), error));
            CHECK(!CHotReloadSnapshotService::Restore(fixture.server, bad, error));
            CHECK(rooms->FindRoomWorld(7831) == game);
        }
    }
    CServerTestAccess restored;
    auto* rooms = restored.server.GetWorldModule();
    error.clear();
    const bool ok = CHotReloadSnapshotService::Restore(restored.server, path, error);
    if (!ok) std::printf("scored deathmatch restore: %s\n", error.c_str());
    CHECK(ok); if (!ok) return;
    auto* game = rooms->FindRoomWorld(7831);
    CHECK(game && game->GameplayEvents().TracksPlayerDefeats());
    if (!game) return;
    const auto saved = rooms->CaptureTopology().rooms.at(0).mode;
    CHECK(saved && saved->scores == (fbs::mode::TScores{{scorer, 1}}));
    game->GameplayEvents().Publish(SPlayerDefeated{{{}, scorer, {}}, {{}, victim, {}}});
    rooms->Tick(.05f);
    CHECK(rooms->FindRoomWorld(7831) == rooms->FindWorldById(waiting_id));
    CHECK(!rooms->CaptureTopology().rooms.at(0).mode);
}
