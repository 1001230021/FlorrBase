#include "support/server_fixture.h"
#include "Server/Game/entities/mob_behavior_internal.h"
#include "Server/Game/entities/mob_content.h"
#include "Server/Game/entities/petals/petal_content.h"
#include "Server/Game/entities/petals/petals_behavior.h"
#include <fstream>

using namespace runtime_test;
using namespace mob_behavior_detail;

namespace
{
template<class Behavior, class Petal>
void CheckNative(CFlower& flower, EPetalType id)
{
    const auto* active = FindPetalPrototype(id);
    CHECK(active && dynamic_cast<const Behavior*>(active->m_p_behavior.get()));
    if (!active) return;
    Behavior reference;
    for (int n = int(ERarity::Common); n <= int(ERarity::Primordial); ++n)
    {
        const auto rarity = ERarity(n);
        const auto a = active->m_p_behavior->GetPetalStats(rarity);
        const auto b = reference.GetPetalStats(rarity);
        CHECK(a.health == b.health && a.damage == b.damage && a.medicine == b.medicine);
        CHECK(a.copy == b.copy && a.reload == b.reload && a.preload == b.preload);
        CHECK(a.radius == b.radius && a.mass == b.mass);
    }
    auto instance = active->m_factory(&flower, 0, ERarity::Rare);
    CHECK(dynamic_cast<Petal*>(instance.get()) && instance->GetPetalType() == id);
}
}

TEST(NativeBuilderPetalFactoriesAndOverrides)
{
    CServerTestAccess fixture;
    auto* flower = dynamic_cast<CFlower*>(fixture.Player(fixture.World())->GetEntity());
    CHECK(flower); if (!flower) return;
    CheckNative<CMissileBehavior, CMissilePetal>(*flower, EPetalType::Missile);
    CheckNative<CCarrotBehavior, CMissilePetal>(*flower, EPetalType::Carrot);
    CheckNative<CDahliaBehavior, CDahliaPetal>(*flower, EPetalType::Dahlia);
    CheckNative<CYggdrasilBehavior, CYggdrasilPetal>(*flower, EPetalType::Yggdrasil);
    const auto file = Session().directory / "custom-petals.json";
    petal_content::Definitions staged;
    std::string error;
    auto compile = [&](const char* rows) {
        std::ofstream(file) << R"({"format":1,"petals":[)" << rows << "]}";
        return petal_content::Compile(&file, staged, error);
    };
    CHECK(compile(R"({"id":"base:missile","builder":"missile","params":{"damage_scale":2}},
                     {"id":"base:dahlia","builder":"dahlia","params":{"medicine_scale":1.5}})"));
    int changed = 0;
    for (const auto& d : staged)
    {
        const auto stats = d.prototype.m_p_behavior->GetPetalStats(ERarity::Rare);
        const auto original = FindPetalPrototype(d.id)->m_p_behavior->GetPetalStats(ERarity::Rare);
        if (d.id == EPetalType::Missile) CHECK(stats.damage == original.damage * 2);
        if (d.id == EPetalType::Dahlia) CHECK(stats.medicine == original.medicine * 1.5f);
        if (d.from_file) ++changed;
        else CHECK(stats.health == original.health && stats.damage == original.damage);
    }
    CHECK(changed == 2);
    const auto* prior = staged.data();
    for (auto bad : {
        R"({"id":"base:missile","builder":"carrot"})",
        R"({"id":"base:missile","builder":"missile","behavior":"light"})",
        R"({"id":"base:missile","builder":"missile","params":{"damage_scale":0}})",
        R"({"id":"base:carrot","builder":"carrot","params":null})",
        R"({"id":"base:basic","builder":"missile"})",
        R"({"id":"base:yggdrasil","builder":"yggdrasil","params":{"medicine_scale":2}})",
        R"({"id":"base:dahlia","builder":"dahlia"},{"id":"base:dahlia","builder":"dahlia"})"})
    {
        CHECK(!compile(bad) && !error.empty() && staged.data() == prior);
    }
}

TEST(NativeBuilderLarvaStructureAndValidation)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    const auto* head = FindMobPrototype(EMobType::FireflyLarva);
    CHECK(head && head->m_constrain_segment_chain && head->m_share_segment_health && !head->m_allow_skip_tick);
    if (!head) return;
    CHECK(head->m_segment_center_distance_radius_scale == game_config::mob_firefly_larva_segment_distance_radius_scale);
    CHECK(head->m_segment_max_turn_radians == game_config::mob_firefly_larva_max_turn_radians);
    for (auto rarity : {ERarity::Epic, ERarity::Legendary, ERarity::Super})
    {
        auto* root = Spawn(world, EMobType::FireflyLarva, rarity);
        auto* assembly = dynamic_cast<IMultiSegmentRootMob*>(root);
        CHECK(assembly && dynamic_cast<CFireflyLarvaController*>(root->GetController()));
        if (!assembly) return;
        const int count = rarity == ERarity::Epic ? 3 : rarity == ERarity::Legendary ? 4 : 5;
        CHECK(assembly->GetSegmentReferences().size() == size_t(count));
        CHECK(head->m_segment_visual_variant_factory(0, count) == 0);
        CHECK(head->m_segment_visual_variant_factory(count, count) == 7);
        for (const auto& part : assembly->GetSegmentReferences())
        {
            auto* body = world.ResolveEntity(part.entity_ref);
            CHECK(dynamic_cast<CFireflyLarvaBodyMob*>(body) && body->HasTag(EEntityTag::NoDefeatRewards));
        }
    }
    const auto file = Session().directory / "custom-mobs.json";
    std::string error;
    mob_content::Definitions defs;
    auto compile = [&](const char* row) {
        std::ofstream(file) << R"({"format":1,"mobs":[)" << row << "]}";
        return mob_content::Compile(&file, defs, error);
    };
    CHECK(compile(R"({"id":"base:firefly_larva","builder":"larva_head","params":{"spacing":0.8,"max_turn_radians":0.4}})"));
    int changed = 0;
    for (const auto& d : defs)
        if (d.from_file)
        {
            ++changed;
            CHECK(d.type == EMobType::FireflyLarva);
            CHECK(d.prototype.m_segment_center_distance_radius_scale == .8f && d.prototype.m_segment_max_turn_radians == .4f);
        }
    CHECK(changed == 1);
    const auto* prior = defs.data();
    for (auto bad : {
        R"({"id":"base:firefly_larva","builder":"larva_body"})",
        R"({"id":"base:firefly_larva","builder":"larva_head","params":{"spacing":0}})",
        R"({"id":"base:firefly_larva_body","builder":"larva_body","params":{"rewards":true}})"})
    {
        CHECK(!compile(bad) && !error.empty() && defs.data() == prior);
    }
}

void PrintWorldDemoTrace(const std::filesystem::path& path);

TEST(NativeBuilderGardenDemo)
{
    CServerTestAccess fixture;
    auto& world = fixture.World();
    world.SetTickPolicy(CGameWorld::ETickPolicy::FullSimulation);
    world.SimulationRng() = SWorldRng(422);
    auto* player = fixture.Player(world);
    auto* flower = dynamic_cast<CFlower*>(player->GetEntity());
    CHECK(flower); if (!flower) return;
    flower->Pos() = flower->PrevPos() = {10752.f,10752.f};
    flower->TickMode() = EEntityTickMode::Always;
    const EPetalType types[] = {EPetalType::Missile, EPetalType::Carrot, EPetalType::Dahlia, EPetalType::Yggdrasil};
    for (int i = 0; i < 4; ++i)
    {
        flower->LoadPetalSlot(i, FindPetalPrototype(types[i]), ERarity::Epic);
        auto& slot = flower->GetSlots()[i];
        const int copies = slot.GetCurrentCopyCount(flower);
        for (int j = 0; j < copies; ++j) slot.SpawnCopy(j, flower);
    }
    flower->RebuildFinalStats();
    auto* rooms = fixture.server.GetWorldModule();
    auto& demo = rooms->Demo();
    CHECK(demo.Start(world, Session().directory / "builder-demo"));
    if (!demo.Recording()) return;
    for (int i = 0; i < 160; ++i)
    {
        if (i == 0 || i == 80)
        {
            auto* larva = Spawn(world, EMobType::FireflyLarva, i ? ERarity::Legendary : ERarity::Epic,
                {i ? 10252.f : 11252.f, i ? 10592.f : 10912.f});
            if (larva) larva->TickMode() = EEntityTickMode::Always;
        }
        ClientInputFrame input;
        input.is_attacking = i >= 32 && i < 120;
        CHECK(player->HandleScheduledOperate(input.ToOperate(), 1, i + 1));
        rooms->Tick(.05f);
        if (i == 32 || i == 80) CHECK(demo.Mark());
    }
    CHECK(demo.Stop());
    PrintWorldDemoTrace(demo.Path());
}
