#include "Server/Game/entities/mob_content.h"
#include "support/server_fixture.h"
#include "Shared/drop_rate.h"
#include "Server/Game/entities/mob_behavior_internal.h"
using namespace runtime_test;
using namespace mob_behavior_detail;

TEST(MobContentMatchesStaticControllersGrowthAndLoot)
{
    Session();
    std::string error;
    mob_content::Definitions defaults, data;
    const std::filesystem::path file("data/packs");
    CHECK(mob_content::Compile(nullptr, defaults, error));
    CHECK(mob_content::Compile(&file, data, error));
    CHECK(defaults.size() == 5 && data.size() == 5);
    if (defaults.size() != 5 || data.size() != 5) return;
    RegisterDropRates();
    const auto original = GetDropRateTable();
    CHECK(mob_content::RegisterDrops(error));
    CHECK(mob_content::RegisterDrops(error));
    for (size_t i = 0; i < data.size(); ++i)
    {
        const auto type = data[i].type;
        CHECK(defaults[i].type == type && !defaults[i].from_file && data[i].from_file);
        if (type == EMobType::FireflyLarva || type == ToMobType(EModMobType::FireflyLarvaBody)) continue;
        const auto* live = FindMobPrototype(type);
        CHECK(live); if (!live) return;
        for (int n = 1; n <= int(ERarity::Expensive); ++n)
        {
            const auto r = ERarity(n);
            auto controller = live->m_controller_factory(r);
            if (type == EMobType::Beetle) CHECK(dynamic_cast<CMeleeController*>(controller.get()));
            if (type == EMobType::Bee) CHECK(dynamic_cast<CNeutralMeleeController*>(controller.get()));
            if (type == EMobType::Hornet)
            {
                if (SupportsMobSkillAtLeast(r, ERarity::Super))
                { CHECK(dynamic_cast<CSpecialHornetController*>(controller.get())); }
                else { CHECK(dynamic_cast<CHornetRangedController*>(controller.get())); }
            }
            if (r == ERarity::Expensive) continue;
            const auto a = defaults[i].prototype.BuildStats(r);
            const auto b = live->BuildStats(r);
            CHECK(a.damage == b.damage && a.max_health == b.max_health && a.radius == b.radius);
            CHECK(a.mass == b.mass && a.armor == b.armor && a.horizon == b.horizon);
            CHECK(a.turn_speed == b.turn_speed && a.acceleration == b.acceleration &&
                  a.max_velocity == b.max_velocity && a.max_absorb_range == b.max_absorb_range);
            const auto before = original.find({type,r});
            const auto& now = QueryDropRates(type,r);
            if (before == original.end()) { CHECK(now.empty()); continue; }
            CHECK(now.size() == before->second.size());
            if (now.size() != before->second.size()) continue;
            for (size_t j = 0; j < now.size(); ++j)
            {
                const auto& old = before->second[j];
                CHECK(now[j].type == old.type && now[j].rarity == old.rarity && now[j].drop_rate == old.drop_rate);
            }
        }
    }
}

TEST(MobContentInheritedStatsAndRollback)
{
    const auto root = Session().directory / "inherited-mobs";
    std::filesystem::create_directories(root / "base");
    std::filesystem::create_directories(root / "traits");
    std::ofstream(root / "base/pack.json") << R"({"format":1,"namespace":"base","revision":1,
        "dependencies":{"traits":1},"content":["mobs"]})";
    std::ofstream(root / "traits/pack.json") << R"({"format":1,"namespace":"traits","revision":1,
        "dependencies":{},"content":["mobs"]})";
    std::ofstream(root / "traits/mobs.json") << R"({"format":1,"mobs":[
        {"abstract":true,"id":"worker","controller":"melee","stats":{"damage":8,"radius":12},
         "growth":{"profile":"standard","multipliers":{"Rare":{"damage":2}}}}]})";
    const auto file = root / "base/mobs.json";
    std::ofstream(file) << R"({"format":1,"mobs":[
        {"id":"bee","extends":"traits:worker","stats":{"damage":16}}]})";
    std::string error;
    mob_content::Definitions defs;
    CHECK(mob_content::Compile(&root, defs, error));
    if (defs.size() != 5) return;
    const auto& bee = defs[1].prototype;
    CHECK(bee.BuildStats(ERarity::Common).damage == 16);
    CHECK(bee.BuildStats(ERarity::Common).radius == 12);
    CHECK(bee.BuildStats(ERarity::Rare).damage == 2 * ScaleMobStats(bee.m_base_stats, ERarity::Rare).damage);
    CHECK(dynamic_cast<CMeleeController*>(bee.m_controller_factory(ERarity::Common).get()));
    const auto add = [&](const char* name, int priority, int damage) {
        const auto dir = root / name;
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "pack.json") << R"({"format":1,"namespace":")" << name
            << R"(","revision":1,"dependencies":{"base":1},"content":["overrides"],"priority":)" << priority << "}";
        std::ofstream(dir / "overrides.json") << R"({"format":1,"mobs":{"base:bee":{"stats":{"damage":)"
            << damage << "}}}}";
    };
    add("zlow",10,20);
    add("ahigh",20,25);
    CHECK(mob_content::Compile(&root,defs,error));
    CHECK(defs[1].prototype.BuildStats(ERarity::Common).damage == 25);
    CHECK(defs[1].prototype.BuildStats(ERarity::Common).radius == 12);
    add("ahigh",10,25);
    CHECK(!mob_content::Compile(&root,defs,error));
    CHECK(error.find("conflict") != std::string::npos);
    CHECK(defs[1].prototype.BuildStats(ERarity::Common).damage == 25);
    for (const auto* name : {"zlow","ahigh"})
        std::filesystem::rename(root / name, Session().directory / name);
    CHECK(mob_content::Compile(&root,defs,error));
    CHECK(defs[1].prototype.BuildStats(ERarity::Common).damage == 16);
    const auto* previous = defs.data();
    std::ofstream(file) << R"({"format":1,"mobs":[{"id":"bee","extends":"bee"}]})";
    CHECK(!mob_content::Compile(&root, defs, error));
    CHECK(error.find("cycle") != std::string::npos && defs.data() == previous);
}

TEST(MobContentMixedRegistrationAndValidation)
{
    const auto file = Session().directory / "mob-content-test.json";
    std::string error;
    mob_content::Definitions defs;
    mob_content::Tables tables;
    auto write = [&](const char* json) { std::ofstream(file, std::ios::binary) << json; };
    write(R"({"format":1,"mobs":[{"id":"base:bee","controller":"melee","stats":{"damage":16},
      "growth":{"profile":"standard","multipliers":{"Rare":{"damage":2}}}},
      {"id":"base:hornet","controller":"hornet","special_from":"Rare","growth":{"profile":"hornet"}}]})");
    CHECK(mob_content::Compile(&file, defs, error));
    if (defs.size() != 5) return;
    CHECK(!defs[0].from_file && defs[1].from_file && defs[2].from_file);
    const auto& bee = defs[1].prototype;
    CHECK(bee.BuildStats(ERarity::Common).damage == 16);
    CHECK(bee.BuildStats(ERarity::Rare).damage == 2 * ScaleMobStats(bee.m_base_stats, ERarity::Rare).damage);
    CHECK(dynamic_cast<CMeleeController*>(bee.m_controller_factory(ERarity::Common).get()));
    CHECK(dynamic_cast<CSpecialHornetController*>(defs[2].prototype.m_controller_factory(ERarity::Rare).get()));
    const auto* old = defs.data();
    for (auto bad : {
        R"({"format":1,"mobs":[{"id":"base:bee"},{"id":"base:bee"}]})",
        R"({"format":1,"mobs":[{"id":"base:hornet","controller":"melee","growth":{"profile":"hornet"}}]})",
        R"({"format":1,"mobs":[{"id":"base:bee","controller":"melee","growth":{"profile":"standard","multipliers":{"Rare":{"damage":-2}}}}]})",
        R"({"format":1,"mobs":[{"id":"base:bee","controller":"melee","growth":{"profile":"standard"},"stats":{"radius":0}}]})"})
    {
        write(bad);
        CHECK(!mob_content::Compile(&file, defs, error) && !error.empty() && old == defs.data());
    }
    write(R"({"format":1,"drops":{"base:bee":{"Rare":{"Basic":{"Common":0.5},"Light":{"Rare":0.7}}}}})");
    CHECK(mob_content::CompileDrops(&file, tables, error));
    CHECK(tables.size()==1 && tables.front().entries.size()==2);
    for (auto bad : {
        R"({"format":1,"drops":{"base:bee":{"Rare":{"Basic":{"Common":0.5,"Rare":0.7}}}}})",
        R"({"format":1,"drops":{"base:bee":{"Rare":{"Basic":{"Common":0}}}}})",
        R"({"format":1,"drops":{"base:bee":{"Expensive":{"Basic":{"Common":1}}}}})",
        R"({"format":1,"drops":{"base:bee":{"Rare":{"Unknown":{"Ultra":1}}}}})",
        R"({"format":1,"drops":{"base:bee":{"Rare":{"Basic":{"Ultra":1,"Ultra":0.5}}}}})"})
    {
        write(bad);
        CHECK(!mob_content::CompileDrops(&file, tables, error) && !error.empty());
        CHECK(tables.size()==1 && tables.front().entries.size()==2);
    }
}

void PrintWorldDemoTrace(const std::filesystem::path& path);

TEST(MobContentGardenDemo)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    world.SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    world.SimulationRng() = SWorldRng(232);
    auto* player = fixture.Player(world);
    auto* body = player->GetEntity();
    CHECK(body); if (!body) return;
    body->Pos() = body->PrevPos() = {10752.f, 10752.f};
    body->TickMode() = EEntityTickMode::Always;
    auto* rooms = fixture.server.GetWorldModule();
    auto& demo = rooms->Demo();
    CHECK(demo.Start(world, Session().directory / "native-mob-demo"));
    if (!demo.Recording()) return;
    const auto spawn = [&](EMobType type, ERarity rarity, float x, float y) {
        auto* mob = Spawn(world, type, rarity, {10752.f + x, 10752.f + y});
        if (mob) mob->TickMode() = EEntityTickMode::Always;
    };
    for (int i = 0; i < 180; ++i)
    {
        if (i == 0)
        {
            spawn(EMobType::Beetle, ERarity::Common, -420, 0);
            spawn(EMobType::Bee, ERarity::Rare, 420, -160);
        }
        if (i == 50) spawn(EMobType::Hornet, ERarity::Common, 340, 260);
        if (i == 110) spawn(EMobType::Hornet, ERarity::Super, -440, -280);
        rooms->Tick(.05f);
        if (i == 50 || i == 110) CHECK(demo.Mark());
    }
    CHECK(demo.Stop());
    PrintWorldDemoTrace(demo.Path());
}
