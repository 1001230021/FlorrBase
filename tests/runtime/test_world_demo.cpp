#include "support/server_fixture.h"
#include "Server/Game/controllers/melee_controller.h"

using namespace runtime_test;

TEST(WorldDemoRecordsWholeWorldWithoutChangingSimulation)
{
    CServerTestAccess fixture;
    auto* module = fixture.server.GetWorldModule();
    auto& world = fixture.World();
    world.SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    world.SimulationRng() = SWorldRng(991);
    auto* player = fixture.Player(world);
    auto* body = player->GetEntity();
    CHECK(body);
    if (!body) return;
    body->Pos() = body->PrevPos() = {10752.f, 10752.f};
    body->TickMode() = EEntityTickMode::Always;
    for (int i = 0; i < 12; ++i)
    {
        const float angle = i * .5235988f;
        auto* mob = Spawn(world, i % 2 ? EMobType::Bee : EMobType::Beetle, ERarity::Common,
              {10752.f + std::cos(angle) * 610.f, 10752.f + std::sin(angle) * 610.f});
        if (mob) mob->TickMode() = EEntityTickMode::Always;
    }
    auto* distant_rock = Spawn(world, EMobType::Rock, ERarity::Common, {8500.f, 8500.f});
    CHECK(distant_rock);
    if (!distant_rock) return;
    const int far_id = distant_rock->Id();
    const auto far_handle = distant_rock->GetHandle();
    auto& demo = module->Demo();
    const auto before = world.SimulationRng();
    CHECK(demo.Start(world, Session().directory / "demos"));
    if (!demo.Recording()) return;
    CHECK(!demo.Start(world, Session().directory));
    CHECK(!demo.Mark());
    module->Tick(0.f);
    CHECK(!demo.Mark());
    CHECK(before.ai == world.SimulationRng().ai && before.combat == world.SimulationRng().combat);
    for (int i = 0; i < 220; ++i)
    {
        if (i == 20)
        {
            if (auto* rock = world.ResolveEntity(far_handle)) rock->MarkForDestroy();
        }
        if (i == 25) Spawn(world, EMobType::Bee, ERarity::Common, {11100.f, 11000.f});
        // Scripted player motion drives contacts and AI in the real world tick.
        if (auto* current = player->GetEntity(); current && !current->IsDead())
            current->Pos() = {10752.f + 365.f * std::sin(i * .045f), 10752.f + 240.f * std::sin(i * .09f)};
        module->Tick(.05f);
        if (i == 39 || i == 149) { CHECK(demo.Mark()); CHECK(!demo.Mark()); }
    }
    CHECK(demo.Stop());
    CHECK(!demo.Recording() && !demo.Stop());
    std::ifstream file(demo.Path());
    CHECK(file.good());
#ifdef _MSC_VER
    size_t length = 0;
    getenv_s(&length, nullptr, 0, "FBT_WORLD_TRACE");
    const bool trace = length > 1;
#else
    const bool trace = std::getenv("FBT_WORLD_TRACE") != nullptr;
#endif
    int frames = 0, keys = 0, markers = 0;
    bool removed = false, complete = false;
    std::string line;
    while (std::getline(file, line))
    {
        CHECK(line.find("runtime-player") == std::string::npos);
        CHECK(line.find("simulation_rng") == std::string::npos);
        if (line.starts_with("[1,"))
        {
            if (frames == 0) CHECK(line.find(",[" + std::to_string(far_id) + ",\"") != std::string::npos);
            if (line.find(",[" + std::to_string(far_id) + "]") != std::string::npos) removed = true;
            ++frames;
            if (line.starts_with("[1,1,")) ++keys;
        }
        if (line.starts_with("[2,")) ++markers;
        if (line == "[3,220]") complete = true;
        if (trace) std::printf("FBT_WORLD %s\n", line.c_str());
    }
    CHECK(frames == 220 && keys == 3 && markers == 2 && removed && complete);
}

TEST(WorldRngRealWanderAndLightningStayIsolated)
{
    struct CProbe : CMeleeController { using CMeleeController::PickRandomTargetPosNear; };
    CServerTestAccess fixture;
    auto& world = fixture.World();
    auto* mob = Spawn(world, EMobType::Bee);
    CHECK(mob);
    if (!mob) return;
    world.SimulationRng() = SWorldRng(741);
    const auto global = GetRng();
    const auto before = world.SimulationRng();
    CProbe probe;
    probe.PickRandomTargetPosNear(mob, mob->Pos(), 32.f);
    const auto after_wander = world.SimulationRng();
    CHECK(after_wander.ai != before.ai && after_wander.combat == before.combat);
    world.ChainLightning(*mob, 1.f, 2, nullptr, [](const CMobBase&) { return false; });
    CHECK(world.SimulationRng().combat != before.combat && world.SimulationRng().ai == after_wander.ai);
    CHECK(GetRng() == global);
}

TEST(WorldDemoStopsAtWorldDestruction)
{
    CServerTestAccess fixture;
    auto* module = fixture.server.GetWorldModule();
    auto* world = module->CreateWorld("data/maps/test.tmj", world_controller_keys::open);
    CHECK(world);
    if (!world) return;
    auto& demo = module->Demo();
    CHECK(demo.Start(*world, Session().directory / "demos"));
    CHECK(!demo.Matches(fixture.World()));
    demo.Capture(fixture.World(), .05f);
    CHECK(!demo.Mark());
    world->SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    module->Tick(.05f);
    CHECK(demo.Mark());
    CHECK(module->DestroyWorldById(world->GetId()));
    CHECK(!demo.Recording());
    std::ifstream file(demo.Path());
    std::string line, last;
    while (std::getline(file, line)) last = line;
    CHECK(last == "[3,1]");
}

TEST(WorldRngSpawnAndStatQueriesAreIndependent)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    const auto global = GetRng();
    for (const auto type : {EMobType::Rock, EMobType::Bubble, EMobType::LeafPiece, EMobType::Centipede})
    {
        const auto* proto = FindMobPrototype(type);
        CHECK(proto);
        if (!proto) return;
        world.SimulationRng() = SWorldRng(312);
        const auto initial = world.SimulationRng();
        const auto preview = proto->BuildStats(ERarity::Common);
        CHECK(preview.radius == proto->BuildStats(ERarity::Common).radius);
        if (type == EMobType::Centipede) CHECK(proto->ResolveSegmentCount(ERarity::Common) == 9);
        CHECK(initial.zone == world.SimulationRng().zone);
        auto first = CreateMob(type, &world, {512.f, 512.f}, ERarity::Common);
        CHECK(world.SimulationRng().zone != initial.zone);
        world.SimulationRng() = initial;
        auto second = CreateMob(type, &world, {512.f, 512.f}, ERarity::Common);
        CHECK(first && second);
        if (!first || !second) return;
        CHECK(first->FacingAngle() == second->FacingAngle());
        CHECK(first->Radius() == second->Radius() && first->Health() == second->Health());
        CHECK(initial.ai == world.SimulationRng().ai && initial.combat == world.SimulationRng().combat);
        CHECK(GetRng() == global);
    }
}
