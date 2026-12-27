#include "support/server_fixture.h"
#include "Server/Game/entities/petals/petal_slot.h"
#include "Server/Game/entities/petals/petal_helpers.h"
#include "Server/Game/entities/petals/petals_behavior.h"
#include "Server/Game/controllers/melee_controller.h"
#include "Server/Game/controllers/player_controller.h"

using namespace runtime_test;

void PrintWorldDemoTrace(const std::filesystem::path& path)
{
#ifdef _MSC_VER
    size_t length = 0;
    getenv_s(&length, nullptr, 0, "FBT_WORLD_TRACE");
    const bool trace = length > 1;
#else
    const bool trace = std::getenv("FBT_WORLD_TRACE") != nullptr;
#endif
    if (!trace) return;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) std::printf("FBT_WORLD %s\n", line.c_str());
}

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

    }
    PrintWorldDemoTrace(demo.Path());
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
    CHECK_NEAR(Length(missile->m_vel),460.f,.01f);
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
    CHECK_NEAR(Length(missile->m_vel), Length(velocity) + 30.f, .001f);
    CHECK_NEAR(missile->m_vel.y, 0.f, .001f);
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
    CHECK_NEAR(missile->m_vel.x, -180.f, .01f);
    CHECK_NEAR(flower->GetSlots()[0].m_reload_timers[0], 2.f, .001f);
    CHECK(flower->GetSlots()[0].m_reload_ignore_multiplier[0]);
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
        float value = proto->m_p_behavior->GetPetalStats(ERarity::Common).damage;
        proto->m_p_behavior->OnPetalHit(missile, ERarity::Common, target, value);
        return value;
    };
    CHECK_NEAR(damage(0.f), 210.f, .001f);
    CHECK_NEAR(damage(.575f), 735.f, .001f);
    CHECK_NEAR(damage(1.f), 1260.f, .001f);
    CHECK_NEAR(damage(3.65f), 1260.f, .001f);
    CHECK_NEAR(damage(3.825f), 735.f, .002f);
    CHECK_NEAR(damage(4.f), 210.f, .001f);
    flower->LoadPetalSlot(2, FindPetalPrototype(ToPetalType(EModPetalType::MagicCactus)), ERarity::Rare);
    flower->GetSlots()[2].SpawnCopy(0, flower);
    flower->RebuildFinalStats();
    CHECK_NEAR(damage(1.f), 2520.f, .001f);
    missile->m_fired_lifetime = 0.f;
    for (int step = 0; step < 79; ++step) missile->OnTickActions(.05f);
    CHECK(!missile->IsMarkedForDes());
    missile->OnTickActions(.05f);
    CHECK(missile->IsMarkedForDes());
}

TEST(MagicMissileContinuousFireDemo)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    world.SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    auto* player = fixture.Player(world);
    auto* flower = dynamic_cast<CFlower*>(player->GetEntity());
    CHECK(flower);
    if (!flower) return;
    flower->Pos() = flower->PrevPos() = {10752.f, 10752.f};
    flower->TickMode() = EEntityTickMode::Always;
    const auto magic = ToPetalType(EModPetalType::MagicMissile);
    flower->LoadPetalSlot(0, FindPetalPrototype(magic), ERarity::Common);
    flower->LoadPetalSlot(1, FindPetalPrototype(EPetalType::YinYang), ERarity::Common);
    flower->LoadPetalSlot(2, FindPetalPrototype(ToPetalType(EModPetalType::MagicLeaf)), ERarity::Common);
    for (int i = 0; i < 3; ++i) flower->GetSlots()[i].SpawnCopy(0, flower);
    flower->RestoreFlowerRuntime(0.f, 0.f, game_config::pi);
    flower->RebuildFinalStats();
    flower->RestoreMana(flower->GetMaxMana());
    auto* module = fixture.server.GetWorldModule();
    auto& demo = module->Demo();
    CHECK(demo.Start(world, Session().directory / "missile-demo"));
    if (!demo.Recording()) return;
    int peak = 0, launches = 0;
    for (int i = 0; i < 320; ++i)
    {
        ClientInputFrame input;
        input.is_attacking = i < 240;
        const float angle = i < 80 ? 0.f : (i - 80) * .047f;
        input.cursor = flower->Pos() + florrbt::Vector2f{400.f * std::cos(angle), 400.f * std::sin(angle)};
        CHECK(player->HandleScheduledOperate(input.ToOperate(), 1, i + 1));
        module->Tick(.05f);
        int live = 0;
        for (auto* entity : world.GetAllEntities())
        {
            const auto* missile = dynamic_cast<const CMissilePetal*>(entity);
            if (!missile || !missile->m_fired || missile->GetPetalType() != magic) continue;
            ++live;
            if (missile->m_fired_lifetime < .049f)
            {
                // Forty reload ticks, then the new copy can act on the next world tick.
                CHECK(i == launches * 41);
                ++launches;
            }
        }
        peak = std::max(peak, live);
        if (i == 79 || i == 239) CHECK(demo.Mark());
    }
    CHECK(demo.Stop());
    CHECK(peak == 2);
    CHECK(launches == 6);
    std::printf("Missile launches=%d peak=%d\n", launches, peak);
    PrintWorldDemoTrace(demo.Path());
}

TEST(MagicEyeImmediateDefenseAndCooldownRestore)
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
    step(false, .05f);
    CHECK_NEAR(flower->Mana(), 100.f, .001f);
    step(true, .05f);
    CHECK_NEAR(flower->Mana(), 50.f, .001f);
    step(true, .5f);
    CHECK_NEAR(flower->Mana(), 50.f, .001f);
    step(true, .5f);
    CHECK_NEAR(flower->Mana(), 25.f, .001f);
    step(false, .25f);
    CHECK_NEAR(flower->Mana(), 25.f, .001f);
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
    CHECK_NEAR(eye->m_trigger_cooldown, .75f, .001f);
    const float restored = flower->Mana();
    CHECK(restored > 0.f);
    step(true, .5f);
    CHECK_NEAR(flower->Mana(), restored, .001f);
    step(true, .25f);
    CHECK_NEAR(flower->Mana(), restored * .5f, .001f);
}

TEST(MagicEyeMovementDemo)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    world.SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    auto* player = fixture.Player(world);
    auto* flower = dynamic_cast<CFlower*>(player->GetEntity());
    CHECK(flower);
    if (!flower) return;
    flower->Pos() = flower->PrevPos() = {10752.f,10752.f};
    flower->TickMode() = EEntityTickMode::Always;
    flower->LoadPetalSlot(0, FindPetalPrototype(ToPetalType(EModPetalType::MagicEye)), ERarity::Common);
    flower->LoadPetalSlot(1, FindPetalPrototype(ToPetalType(EModPetalType::MagicCactus)), ERarity::Common);
    for (int i = 0; i < 2; ++i) flower->GetSlots()[i].SpawnCopy(0, flower);
    flower->RebuildFinalStats();
    flower->RestoreMana(flower->GetMaxMana());
    for (int i = 0; i < 4; ++i)
        Spawn(world, EMobType::Rock, ERarity::Epic, {10500.f + i * 280.f, 10990.f});
    auto* module = fixture.server.GetWorldModule();
    auto& demo = module->Demo();
    CHECK(demo.Start(world, Session().directory / "eye-demo"));
    if (!demo.Recording()) return;
    const float start = flower->Mana();
    for (int tick = 0; tick < 160; ++tick)
    {
        ClientInputFrame frame;
        frame.move_x = tick < 60 ? -90 : tick < 120 ? 90 : 0;
        frame.move_y = tick >= 10 && tick < 50 ? 90 : 0;
        frame.is_defending = tick >= 20 && tick < 100;
        CHECK(player->HandleScheduledOperate(frame.ToOperate(), 1, tick + 1));
        module->Tick(.05f);
        if (tick == 20 || tick == 100) CHECK(demo.Mark());
        if (tick == 20) CHECK_NEAR(flower->Mana(), start * .5f, .01f);
    }
    CHECK(start > 0.f);
    CHECK_NEAR(flower->Mana(), start / 16.f, .01f);
    CHECK(demo.Stop());
    PrintWorldDemoTrace(demo.Path());
}

TEST(HealingGrowthDemo)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    world.SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    auto* player = fixture.Player(world);
    auto* flower = dynamic_cast<CFlower*>(player->GetEntity());
    CHECK(flower);
    if (!flower) return;
    flower->Pos() = flower->PrevPos() = {10752.f,10752.f};
    flower->TickMode() = EEntityTickMode::Always;
    const auto* leaf = FindPetalPrototype(EPetalType::Leaf);
    const auto* rose = FindPetalPrototype(EPetalType::Rose);
    for (const auto rarity : {ERarity::Mythic, ERarity::Ultra, ERarity::Super, ERarity::Eternal,
                              ERarity::Unique, ERarity::Primordial})
    {
        const float scale = GetPetalRarityScale(rarity);
        CHECK_NEAR(leaf->m_p_behavior->GetStats(rarity).health_regen, scale, .01f);
        CHECK_NEAR(rose->m_p_behavior->GetPetalStats(rarity).medicine, 7.5f * scale, .01f);
    }
    CHECK_NEAR(FindPetalPrototype(EPetalType::Broccoli)->m_p_behavior->GetPetalStats(ERarity::Primordial).health,
               75760.f, .01f);
    flower->LoadPetalSlot(0, leaf, ERarity::Primordial);
    flower->LoadPetalSlot(1, FindPetalPrototype(EPetalType::Cactus), ERarity::Super);
    for (int i = 0; i < 2; ++i) flower->GetSlots()[i].SpawnCopy(0, flower);
    flower->RebuildFinalStats();
    auto* module = fixture.server.GetWorldModule();
    // Spawn protection restores the original health ratio on every tick.
    if (auto* protection = flower->FindFirstState<CInvincibleState>()) flower->RemoveState(protection);
    CHECK_NEAR(flower->GetFinalStats()->max_health, 196885.f, .1f);
    flower->Health() = 5000.f;
    auto& demo = module->Demo();
    CHECK(demo.Start(world, Session().directory / "healing-demo"));
    if (!demo.Recording()) return;
    for (int tick = 0; tick < 220; ++tick)
    {
        module->Tick(.05f);
        if (tick == 19) CHECK_NEAR(flower->Health(), 24683.f, .1f);
        if (tick == 39 || tick == 149) CHECK(demo.Mark());
    }
    CHECK_NEAR(flower->Health(), flower->GetFinalStats()->max_health, 1.f);
    CHECK(demo.Stop());
    PrintWorldDemoTrace(demo.Path());
}

TEST(HealingFangUsesActualDamageAtEveryRank)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    auto* flower = dynamic_cast<CFlower*>(fixture.Player(world)->GetEntity());
    auto* rock = Spawn(world, EMobType::Rock, ERarity::Common, {11052.f,10752.f});
    const auto* fang = FindPetalPrototype(EPetalType::Fang);
    CHECK(flower && rock && fang);
    if (!flower || !rock || !fang) return;
    for (const auto rarity : {ERarity::Common, ERarity::Ultra, ERarity::Primordial})
    {
        flower->Health() = 5.f;
        fang->m_p_behavior->OnPetalDamageDealt(nullptr, rarity, flower, rock, 100.f, EDamageType::Normal);
        CHECK_NEAR(flower->Health(), 40.f, .001f);
    }
}

static void MeasureMissileTickCost(int population, bool record = false)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    world.SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    world.SimulationRng() = SWorldRng(713);
    auto* player = fixture.Player(world);
    auto* flower = dynamic_cast<CFlower*>(player->GetEntity());
    CHECK(flower);
    if (!flower) return;
    flower->Pos() = flower->PrevPos() = {10752.f, 10752.f};
    flower->TickMode() = EEntityTickMode::Always;
    flower->SetPetalSlotCapacity(10);
    flower->SetPetalSlotCount(10);
    const auto* magic = FindPetalPrototype(ToPetalType(EModPetalType::MagicMissile));
    for (int i = 0; i < 10; ++i)
    {
        if (i == 9) flower->LoadPetalSlot(i, FindPetalPrototype(ToPetalType(EModPetalType::MagicLeaf)), ERarity::Epic);
        else flower->LoadPetalSlot(i, magic, ERarity::Common);
        flower->GetSlots()[i].SpawnCopy(0, flower);
    }
    flower->RebuildFinalStats();
    auto* module = fixture.server.GetWorldModule();
    struct ProfileScope
    {
        bool previous = game_config::world_tick_phase_profile_enabled;
        ~ProfileScope() { game_config::world_tick_phase_profile_enabled = previous; }
    } scope;
    game_config::world_tick_phase_profile_enabled = !record;
    int sequence = 0;
    auto& demo = module->Demo();
    if (record)
    {
        CHECK(demo.Start(world, Session().directory / "missile-load"));
        if (!demo.Recording()) return;
    }
    std::vector<CEntity*> entities;
    for (int i = 0; i < population; ++i)
    {
        auto* rock = Spawn(world, EMobType::Rock, ERarity::Epic,
                           {8827.f + (i % 16) * 220.f + (i % 16 >= 8 ? 550.f : 0.f), 9102.f + (i / 16) * 220.f});
        rock->TickMode() = EEntityTickMode::Always;
    }
    const auto before = world.GetTickPhaseTelemetry();
    int peak = 0, firing = 0;
    std::array<double, 400> costs{};
    for (auto& cost : costs)
    {
        flower->RestoreMana(flower->GetMaxMana());
        ClientInputFrame input;
        input.is_attacking = true;
        const float angle = sequence * .047f;
        input.cursor = flower->Pos() + florrbt::Vector2f{400.f * std::cos(angle), 400.f * std::sin(angle)};
        CHECK(player->HandleScheduledOperate(input.ToOperate(), 1, ++sequence));
        const auto start = std::chrono::steady_clock::now();
        module->Tick(.05f);
        cost = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
        int fired = 0;
        world.CollectEntities(entities);
        for (auto* entity : entities)
            if (auto* missile = dynamic_cast<CMissilePetal*>(entity); missile && missile->m_fired) ++fired;
        peak = std::max(peak, fired);
        firing += fired > 0;
        if (record && (sequence == 42 || sequence == 206)) CHECK(demo.Mark());
    }
    CHECK(peak == 18);
    CHECK(firing >= 300);
    if (record)
    {
        CHECK(demo.Stop());
        PrintWorldDemoTrace(demo.Path());
        return;
    }
    const auto& after = world.GetTickPhaseTelemetry();
    CHECK(after.samples - before.samples == costs.size());
    std::sort(costs.begin(), costs.end());
    std::printf("rocks=%d peak=%d cost=%.1f p95=%.1f us phases:", population, peak, costs[200], costs[379]);
    for (size_t i = 0; i < after.total_ms.size(); ++i)
        std::printf(" %.1f", (after.total_ms[i] - before.total_ms[i]) * 1000. / costs.size());
    std::puts("");
}

TEST(MissileTickCost)
{
    MeasureMissileTickCost(0);
    MeasureMissileTickCost(256);
}

TEST(MissileLoadDemo)
{
    MeasureMissileTickCost(0, true);
}

TEST(PetalContentOrbitDemo)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    world.SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    auto* player = fixture.Player(world);
    auto* flower = dynamic_cast<CFlower*>(player->GetEntity());
    CHECK(flower); if (!flower) return;
    flower->Pos() = flower->PrevPos() = {10752.f, 10752.f};
    flower->TickMode() = EEntityTickMode::Always;
    const EPetalType types[] = {EPetalType::Basic, EPetalType::Heavy, EPetalType::Light};
    for (int i = 0; i < 3; ++i)
    {
        flower->LoadPetalSlot(i, FindPetalPrototype(types[i]), ERarity::Legendary);
        auto& slot = flower->GetSlots()[i];
        const int copies = slot.GetCurrentCopyCount(flower);
        for (int k = 0; k < copies; ++k) slot.SpawnCopy(k, flower);
    }
    flower->RebuildFinalStats();
    auto* module = fixture.server.GetWorldModule();
    auto& demo = module->Demo();
    CHECK(demo.Start(world, Session().directory / "orbit-demo"));
    if (!demo.Recording()) return;
    for (int i = 0; i < 180; ++i)
    {
        ClientInputFrame input;
        input.is_attacking = i >= 60 && i < 120;
        input.is_defending = i >= 120;
        CHECK(player->HandleScheduledOperate(input.ToOperate(), 1, i + 1));
        module->Tick(.05f);
        if (i == 60 || i == 120) CHECK(demo.Mark());
    }
    CHECK(demo.Stop());
    PrintWorldDemoTrace(demo.Path());
}
