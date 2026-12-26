#include "support/server_fixture.h"
#include "Server/Game/entities/petals/petal_slot.h"
#include "Server/Game/entities/petals/petals_behavior.h"
#include "Server/Game/controllers/melee_controller.h"
#include "Server/Game/controllers/player_controller.h"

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
    auto* flower = dynamic_cast<CFlower*>(body);
    CHECK(flower);
    if (!flower) return;
    const auto* magic = FindPetalPrototype(ToPetalType(EModPetalType::MagicMissile));
    CHECK(magic);
    if (!magic) return;
    auto projectile = magic->m_factory(flower, 0, ERarity::Common);
    auto* missile = dynamic_cast<CMissilePetal*>(world.InsertEntity(std::move(projectile)));
    CHECK(missile);
    if (!missile) return;
    missile->Pos() = missile->PrevPos() = body->Pos() + florrbt::Vector2f{80.f, 0.f};
    missile->BeginThrow({1.f,.2f}, 420.f, 0.f, false, true, false);
    missile->m_fired = missile->m_detach_from_slot = true;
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
        if (i == 3 || i == 4 || i == 6)
        {
            if (i == 6) world.ClearCombatFeedback();
            world.RecordCombatDamage(*distant_rock, 3.f, EDamageType::Normal, nullptr);
        }
        if (i == 7) world.Terrain().RecordGeometryRemoval({100.f, 100.f}, {102.f, 102.f});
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

TEST(MagicMissileFollowsScheduledCursorIndependentlyOfMovementAndEnemies)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    auto* flower = dynamic_cast<CFlower*>(fixture.Player(world)->GetEntity());
    CHECK(flower);
    if (!flower) return;
    flower->Pos() = {10752.f,10752.f};
    const auto type = ToPetalType(EModPetalType::MagicMissile);
    auto* target = Spawn(world, EMobType::Beetle, ERarity::Common, {10920.f,10920.f});
    auto* missile = dynamic_cast<CMissilePetal*>(world.InsertEntity(
        FindPetalPrototype(type)->m_factory(flower, 0, ERarity::Common)));
    CHECK(missile && target);
    if (!missile || !target) return;
    missile->Pos() = flower->Pos();
    missile->BeginThrow({1.f,0.f}, 400.f, 0.f, false, true, false);
    missile->m_fired = true;
    missile->OnTickMotion(.05f);
    CHECK(!missile->m_target_ref.IsValid());
    CHECK_NEAR(missile->m_vel.y, 0.f, .001f);
    auto* controller = dynamic_cast<CPlayerController*>(flower->GetController());
    CHECK(controller);
    if (!controller) return;
    ClientInputFrame frame;
    frame.move_y = 127; // horizontal movement
    frame.cursor = florrbt::Vector2f{10752.f, 10452.f};
    CHECK(controller->PushOperate(frame.ToOperate(), 1, 1));
    CHECK(!controller->Cursor());
    controller->OnTick(flower, .05f);
    CHECK(controller->Cursor() == frame.cursor);
    CHECK(flower->m_vel.x > 0.f);
    missile->OnTickMotion(.05f);
    CHECK_NEAR(missile->FacingAngle(), -.16f, .0001f);
    CHECK_NEAR(Length(missile->m_vel),400.f,.01f);
    frame.move_y = 0;
    frame.cursor = florrbt::Vector2f{10752.f, 11052.f};
    CHECK(controller->PushOperate(frame.ToOperate(), 1, 2));
    controller->OnTick(flower, .05f);
    missile->OnTickMotion(.05f);
    CHECK_NEAR(missile->FacingAngle(), 0.f, .0001f);
    frame.cursor.reset();
    CHECK(controller->PushOperate(frame.ToOperate(), 1, 3));
    controller->OnTick(flower, .05f);
    CHECK(!controller->Cursor());
    const auto velocity = missile->m_vel;
    missile->OnTickMotion(.05f);
    CHECK(!missile->m_target_ref.IsValid());
    CHECK(missile->m_vel == velocity);
}

TEST(BubbleImpulseConvergesWithoutChangingWalkVelocity)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    auto* flower = dynamic_cast<CFlower*>(fixture.Player(world)->GetEntity());
    CHECK(flower);
    if (!flower) return;
    flower->m_defending = true;
    const auto* proto = FindPetalPrototype(EPetalType::Bubble);
    auto* bubble = dynamic_cast<CPetal*>(world.InsertEntity(proto->m_factory(flower, 0, ERarity::Common)));
    CHECK(bubble);
    if (!bubble) return;
    const float boost = game_config::default_bubble_boost_speed;
    flower->m_vel = {5.f, 0.f};
    for (int i = 0; i < 100; ++i)
    {
        bubble->m_lifetime = 100.f;
        bubble->Health() = 1.f;
        bubble->Pos() = flower->Pos() - florrbt::Vector2f{100.f, 0.f};
        proto->m_p_behavior->OnTick(bubble, ERarity::Common, flower, .05f);
        CHECK_NEAR(flower->m_vel.x, 5.f, .001f);
        CHECK(Length(flower->m_external_impulse) < 3.1f * boost);
        flower->OnTickMotion(.05f);
    }
    CHECK(Length(flower->m_external_impulse) > boost);
    for (int i = 0; i < 40; ++i) flower->OnTickMotion(.05f);
    CHECK_NEAR(Length(flower->m_external_impulse), 0.f, .01f);
}

TEST(MagicMissileRearLaunchAndChargeWindow)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    auto* flower = dynamic_cast<CFlower*>(fixture.Player(world)->GetEntity());
    CHECK(flower);
    if (!flower) return;
    flower->Pos() = {10752.f,10752.f};
    flower->m_attacking = true;
    auto* target = Spawn(world, EMobType::Beetle, ERarity::Common, {11152.f,10752.f});
    auto* controller = dynamic_cast<CPlayerController*>(flower->GetController());
    CHECK(controller && target);
    if (!controller || !target) return;
    ClientInputFrame frame;
    frame.cursor = target->Pos();
    frame.is_attacking = true;
    controller->PushOperate(frame.ToOperate());
    controller->OnTick(flower, .05f);
    const auto* proto = FindPetalPrototype(ToPetalType(EModPetalType::MagicMissile));
    flower->LoadPetalSlot(0, proto, ERarity::Common);
    flower->LoadPetalSlot(1, FindPetalPrototype(EPetalType::YinYang), ERarity::Common);
    for (int i=0; i<2; ++i) flower->GetSlots()[i].SpawnCopy(0, flower);
    flower->RestoreFlowerRuntime(0.f, 0.f, game_config::pi);
    flower->RebuildFinalStats();
    auto* missile = dynamic_cast<CMissilePetal*>(flower->GetSlots()[0].m_p_petals[0]);
    CHECK(missile && target);
    if (!missile || !target) return;
    CHECK(missile->Pos() == flower->Pos());
    flower->CFlower::OnTickActions(0.f);
    CHECK(flower->GetYinYangCount() > 0);
    CHECK(missile->m_fired);
    CHECK_NEAR(missile->m_vel.x, -4.f * game_config::default_max_velocity, .01f);
    missile->OnTickMotion(.05f);
    CHECK(!missile->m_target_ref.IsValid());
    CHECK(missile->m_vel.x < 0.f);
    for (int tick=1; tick<60 && Length(missile->Pos()-target->Pos()) > 42.f; ++tick)
    {
        missile->OnTickActions(.05f);
        missile->OnTickMotion(.05f);
    }
    CHECK(Length(missile->Pos()-target->Pos()) <= 42.f);
    CHECK_NEAR(missile->MagicCharge(), 1.f, .001f);
    const auto damage = [&](float age) {
        missile->m_fired_lifetime = age;
        float value = 35.f;
        proto->m_p_behavior->OnPetalHit(missile, ERarity::Common, target, value);
        return value;
    };
    CHECK_NEAR(damage(0.f), 35.f, .001f);
    CHECK_NEAR(damage(.875f), 122.5f, .001f);
    CHECK_NEAR(damage(1.5f), 210.f, .001f);
    CHECK_NEAR(damage(2.25f), 210.f, .001f);
    CHECK_NEAR(damage(2.875f), 122.5f, .001f);
    CHECK_NEAR(damage(4.f), 35.f, .001f);
}

TEST(MagicEyeReleaseAndReloadCancellation)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    auto* flower = dynamic_cast<CFlower*>(fixture.Player(world)->GetEntity());
    CHECK(flower);
    if (!flower) return;
    const auto* proto = FindPetalPrototype(ToPetalType(EModPetalType::MagicEye));
    flower->LoadPetalSlot(0, proto, ERarity::Common);
    flower->LoadPetalSlot(1, FindPetalPrototype(ToPetalType(EModPetalType::MagicCactus)), ERarity::Common);
    for (int i=0; i<2; ++i) flower->GetSlots()[i].SpawnCopy(0, flower);
    flower->RebuildFinalStats();
    auto* eye = dynamic_cast<CMagicEyePetal*>(flower->GetSlots()[0].m_p_petals[0]);
    CHECK(eye && flower->GetMaxMana() >= 100.f);
    if (!eye) return;
    auto step = [&](bool defending, float dt) {
        flower->SetDefending(defending);
        proto->m_p_behavior->OnTick(eye, ERarity::Common, flower, dt);
    };
    flower->Mana() = 100.f;
    step(true, .4f);
    CHECK_NEAR(eye->Power(), 1.5f, .001f);
    CHECK_NEAR(flower->Mana(), 100.f, .001f);
    step(false, .05f);
    CHECK_NEAR(flower->Mana(), 60.f, .001f);
    step(true, .2f);
    step(false, .8f);
    CHECK_NEAR(flower->Mana(), 60.f, .001f);
    for (int i=0; i<20; ++i) step(true, .05f);
    CHECK_NEAR(eye->Power(), 4.f, .001f);
    step(true, .4f);
    CHECK_NEAR(eye->Power(), 2.f, .001f);
    const auto id = eye->GetHandle();
    const auto path = Session().directory / "magic-eye.json";
    std::string error;
    CHECK(CHotReloadSnapshotService::Capture(fixture.server, path, error));
    CHECK(CHotReloadSnapshotService::Restore(fixture.server, path, error));
    eye = dynamic_cast<CMagicEyePetal*>(world.ResolveEntity(id));
    CHECK(eye);
    if (!eye) return;
    flower = dynamic_cast<CFlower*>(eye->GetOwner());
    CHECK(flower);
    if (!flower) return;
    CHECK_NEAR(eye->m_charge_seconds, 0.f, .001f);
    const float restored = flower->Mana();
    CHECK(restored > 0.f);
    step(true, .05f);
    step(false, .05f);
    CHECK_NEAR(flower->Mana(), restored, .001f);
    step(true, 1.f);
    step(false, .05f);
    CHECK_NEAR(flower->Mana(), 0.f, .001f);
}
