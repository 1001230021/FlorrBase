#include "support/server_fixture.h"
#include "Server/Game/entities/petals/petal_content.h"
#include "Server/Game/entities/petals/behaviors/basic.h"
#include <fstream>

using namespace runtime_test;

TEST(PetalContentMatchesNativeStatsForAllRarities)
{
    using namespace petal_content;
    const std::filesystem::path file("data/packs");
    std::string error;
    Definitions data, defaults;
    CHECK(Compile(&file, data, error));
    CHECK(Compile(nullptr, defaults, error));
    CHECK(data.size() == 7 && data.size() == defaults.size());
    if (data.size() != 7 || defaults.size() != 7) return;
    CHECK(RegisterPetals(error));
    for (size_t i = 0; i < data.size(); ++i)
    {
        const auto type = data[i].id;
        CHECK(data[i].from_file && !defaults[i].from_file && defaults[i].id == type);
        if (type != EPetalType::Basic && type != EPetalType::Light && type != EPetalType::Heavy) continue;
        const auto* active = FindPetalPrototype(type);
        CHECK(active && active->m_type == type && active->m_factory);
        if (!active) return;
        for (int level = int(ERarity::Common); level <= int(ERarity::Primordial); ++level)
        {
            const auto rarity = static_cast<ERarity>(level);
            const float scale = GetPetalRarityScale(rarity);
            const bool basic = type == EPetalType::Basic, heavy = type == EPetalType::Heavy;
            const float value = GetPetalValueLevel(rarity);
            using namespace game_config;
            for (const auto* proto : {&std::as_const(data[i].prototype), &std::as_const(defaults[i].prototype), active})
            {
                const auto& behavior = *proto->m_p_behavior;
                const auto s = behavior.GetPetalStats(rarity);
                CHECK(s.damage == (basic ? default_basic_base_damage : heavy ? default_heavy_base_damage : default_light_base_damage) * scale);
                CHECK(s.health == (basic ? default_basic_base_health : heavy ? default_heavy_base_health : default_light_base_health) * scale);
                CHECK(s.reload == (basic ? default_basic_reload : heavy ? default_heavy_reload : default_light_reload));
                CHECK(s.preload == s.reload);
                CHECK(s.radius == (basic ? default_basic_base_radius : heavy ? default_heavy_base_radius : default_light_base_radius));
                CHECK(s.mass == (basic ? default_basic_mass : heavy ? value * value * default_heavy_mass_multiplier : default_light_mass));
                CHECK(s.copy == (basic ? int(default_basic_copy) : heavy ? int(default_heavy_copy) : LightCopy(rarity)));
                CHECK(behavior.GetStats(rarity).petal_rotation_speed == (heavy ? default_heavy_rotation_speed : 0.f));
            }
        }
    }
}

TEST(PetalContentOverridesAndRejectsInvalidBatchesAtomically)
{
    using namespace petal_content;
    const auto file = Session().directory / "petal-content.json";
    Definitions data;
    std::string error;
    const auto load = [&](const std::string& text) {
        std::ofstream(file, std::ios::binary) << text;
        return Compile(&file, data, error);
    };
    CHECK(load(R"({"format":1,"petals":[
        {"id":"base:heavy","behavior":"heavy","params":{"mass_multiplier":12,"rotation_speed":-0.5}},
        {"id":"base:basic","behavior":"basic","stats":{"damage":20,"health":5,"reload":2,"mass":7,"radius":4}}
    ]})"));
    if (data.size() != 7) return;
    CHECK(data[0].id == EPetalType::Basic && data[1].id == EPetalType::Heavy && data[2].id == EPetalType::Light);
    CHECK(data[0].from_file && data[1].from_file && !data[2].from_file);
    const auto* original = data[0].prototype.m_p_behavior.get();
    const auto stats = original->GetPetalStats(ERarity::Rare);
    CHECK(stats.damage == 20 * GetPetalRarityScale(ERarity::Rare));
    CHECK(stats.health == 5 * GetPetalRarityScale(ERarity::Rare));
    CHECK(stats.reload == 2 && stats.preload == 2 && stats.mass == 7 && stats.radius == 4);
    const auto& heavy = *data[1].prototype.m_p_behavior;
    CHECK(dynamic_cast<const CHeavyBehavior*>(&heavy));
    CHECK(heavy.GetStats(ERarity::Rare).petal_rotation_speed == -.5f);
    const auto level = GetPetalValueLevel(ERarity::Rare);
    CHECK(heavy.GetPetalStats(ERarity::Rare).mass == level * level * 12);
    const auto prior = game_config::default_basic_base_damage;
    game_config::default_basic_base_damage = 37;
    CBasicBehavior native;
    const auto live = native.GetPetalStats(ERarity::Rare);
    const auto fixed = original->GetPetalStats(ERarity::Rare);
    game_config::default_basic_base_damage = prior;
    CHECK(live.damage == 37 * GetPetalRarityScale(ERarity::Rare) && fixed.damage == stats.damage);

    for (const auto* bad : {
        R"({"format":1,"format":1,"petals":[]})",
        R"({"format":2,"petals":[]})",
        R"({"format":1,"petals":[{"id":"base:light","behavior":"heavy"}]})",
        R"({"format":1,"petals":[{"id":"base:heavy","behavior":"basic"}]})",
        R"({"format":1,"petals":[{"id":"base:basic","behavior":"basic"},{"id":"base:basic","behavior":"light"}]})",
        R"({"format":1,"petals":[{"id":"base:basic","behavior":"missile"}]})",
        R"({"format":1,"petals":[{"id":"base:unknown","behavior":"basic"}]})",
        R"({"format":1,"petals":[{"id":"base:basic","behavior":"basic","stats":{"damage":"5"}}]})",
        R"({"format":1,"petals":[{"id":"base:heavy","behavior":"heavy","stats":{"mass":5}}]})",
        R"({"format":1,"petals":[{"id":"base:light","behavior":"light","stats":{"reload":0}}]})",
        R"({"format":1,"petals":[{"id":"base:light","behavior":"light","stats":{"dammage":1}}]})",
        R"({"format":1,"petals":[{"id":"base:heavy","behavior":"heavy","params":{"rotation_speed":-500}}]})"})
    {
        CHECK(!load(bad) && !error.empty());
        CHECK(data.size() == 7 && data[0].prototype.m_p_behavior.get() == original);
    }
    CHECK(!load(std::string(65537, ' ')));
    CHECK(load(R"({"format":1,"petals":[{"id":"base:basic","behavior":"light"}]})"));
    CHECK(data[0].id == EPetalType::Basic && dynamic_cast<const CLightBehavior*>(data[0].prototype.m_p_behavior.get()));
    CHECK(load(R"({"format":1,"petals":[]})") && error.empty());
    for (const auto& def : data) CHECK(!def.from_file);
}
