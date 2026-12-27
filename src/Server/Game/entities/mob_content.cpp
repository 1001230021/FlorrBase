#include "pack_internal.h"
#include "mob_content.h"
#include "content_builder.h"
#include "mob_behavior_internal.h"
#include "Shared/drop_rate.h"
#include <iostream>

namespace mob_content
{
namespace
{
using namespace content_json;
using namespace mob_behavior_detail;

CMobPrototype BeetleDefaults()
{
    CMobPrototype proto;
    proto.m_team = game_config::mob_beetle_team;
    proto.m_base_stats.max_health = game_config::mob_beetle_max_health;
    proto.m_base_stats.armor = game_config::mob_beetle_armor;
    proto.m_base_stats.damage = game_config::mob_beetle_damage;
    proto.m_base_stats.radius = game_config::mob_beetle_radius;
    proto.m_base_stats.mass = game_config::mob_beetle_mass;
    proto.m_base_stats.horizon = game_config::default_horizon;
    proto.m_base_stats.max_absorb_range = game_config::default_absorb_range;
    proto.m_base_stats.max_velocity = game_config::default_max_velocity;
    proto.m_base_stats.acceleration = game_config::default_acceleration;
    proto.m_base_stats.turn_speed = game_config::mob_beetle_turn_speed;
    return proto;
}

CMobPrototype BeeDefaults()
{
    CMobPrototype proto;
    proto.m_team = game_config::mob_bee_team;
    proto.m_base_stats.max_health = game_config::mob_bee_max_health;
    proto.m_base_stats.armor = game_config::mob_bee_armor;
    proto.m_base_stats.damage = game_config::mob_bee_damage;
    proto.m_base_stats.radius = game_config::mob_bee_radius;
    proto.m_base_stats.mass = game_config::mob_bee_mass;
    proto.m_base_stats.horizon = game_config::default_horizon;
    proto.m_base_stats.max_absorb_range = game_config::default_absorb_range;
    proto.m_base_stats.max_velocity = game_config::mob_bee_max_velocity;
    proto.m_base_stats.acceleration = game_config::mob_bee_acceleration;
    return proto;
}

CMobPrototype HornetDefaults()
{
    CMobPrototype proto;
    proto.m_team = game_config::mob_hornet_team;
    proto.m_base_stats.max_health = game_config::mob_hornet_max_health;
    proto.m_base_stats.armor = game_config::mob_hornet_armor;
    proto.m_base_stats.damage = game_config::mob_hornet_damage;
    proto.m_base_stats.radius = game_config::mob_hornet_radius;
    proto.m_base_stats.mass = game_config::mob_hornet_mass;
    proto.m_base_stats.horizon = game_config::mob_hornet_missile_speed * game_config::default_missile_lifetime *
                                 game_config::mob_hornet_horizon_lifetime_multiplier;
    proto.m_base_stats.max_absorb_range = game_config::default_absorb_range;
    proto.m_base_stats.max_velocity = game_config::mob_hornet_max_velocity;
    proto.m_base_stats.acceleration = game_config::mob_hornet_acceleration;
    return proto;
}

CMobPrototype LarvaBase()
{
    CMobPrototype proto;
    proto.m_team = game_config::mob_firefly_team;
    proto.m_base_stats.max_health = game_config::mob_firefly_larva_max_health;
    proto.m_base_stats.armor = game_config::mob_firefly_larva_armor;
    proto.m_base_stats.damage = game_config::mob_firefly_larva_damage;
    proto.m_base_stats.radius = game_config::mob_firefly_larva_radius;
    proto.m_base_stats.mass = game_config::mob_firefly_larva_mass;
    proto.m_base_stats.horizon = game_config::default_horizon;
    proto.m_base_stats.max_absorb_range = game_config::default_absorb_range;
    proto.m_base_stats.max_velocity = game_config::mob_firefly_larva_max_velocity;
    proto.m_base_stats.acceleration = game_config::mob_firefly_larva_acceleration;
    proto.m_base_stats.turn_speed = game_config::mob_firefly_larva_turn_speed;
    proto.m_stats_factory = [base_stats = proto.m_base_stats](ERarity rarity) {
        return ScaleMobStats(base_stats, rarity);
    };
    proto.m_allow_skip_tick = false;
    return proto;
}

CMobPrototype LarvaHead(json_t* params)
{
    auto proto = LarvaBase();
    proto.m_controller_factory = [](ERarity) { return std::make_unique<CFireflyLarvaController>(); };
    proto.m_segment_count_factory = [](ERarity rarity) {
        const float rank = GetRaritySortRank(rarity);
        if (rank <= GetRaritySortRank(ERarity::Epic)) return 3; // 含头部共四节。
        if (rank < GetRaritySortRank(ERarity::Super)) return 4; // 含头部共五节。
        return 5; // 含头部共六节。
    };
    proto.m_segment_type_factory = [](int) { return ToMobType(EModMobType::FireflyLarvaBody); };
    proto.m_segment_visual_variant_factory = [](int index, int body_count) -> std::uint8_t {
        if (index <= 0) return static_cast<std::uint8_t>(EFireflyLarvaVisualVariant::Head);
        if (index >= body_count) return static_cast<std::uint8_t>(EFireflyLarvaVisualVariant::Tail);
        // 体节变体保留实际顺序，客户端据此选择交替贴图并从尾到头绘制。
        return static_cast<std::uint8_t>(std::clamp(
            index, static_cast<int>(EFireflyLarvaVisualVariant::Thorax),
            static_cast<int>(EFireflyLarvaVisualVariant::Tail) - 1));
    };
    proto.m_constrain_segment_chain = true;
    proto.m_share_segment_health = true;
    proto.m_segment_center_distance_radius_scale =
        game_config::mob_firefly_larva_segment_distance_radius_scale;
    proto.m_segment_max_turn_radians = game_config::mob_firefly_larva_max_turn_radians;
    if (params)
    {
        Fields(params, {"spacing", "max_turn_radians"});
        proto.m_segment_center_distance_radius_scale =
            Number(params, "spacing", .25, 1.5).value_or(proto.m_segment_center_distance_radius_scale);
        proto.m_segment_max_turn_radians =
            Number(params, "max_turn_radians", .01, 3.14159265).value_or(proto.m_segment_max_turn_radians);
    }
    return proto;
}

CMobPrototype LarvaBody(json_t* params)
{
    if (params) Fields(params, {});
    auto proto = LarvaBase();
    proto.m_after_create = [](CMobBase& mob, ERarity) { mob.AddTag(EEntityTag::NoDefeatRewards); };
    return proto;
}

constexpr content_builder::Binding<EMobType, CMobPrototype> builders[] = {
    {"base:firefly_larva", EMobType::FireflyLarva, "larva_head", LarvaHead,
        [](EMobType, CMobPrototype proto) {
            return RegisterMobPrototype<EMobType::FireflyLarva, CFireflyLarvaHeadMob>(std::move(proto));
        }},
    {"base:firefly_larva_body", ToMobType(EModMobType::FireflyLarvaBody), "larva_body", LarvaBody,
        [](EMobType, CMobPrototype proto) {
            return RegisterModMob<EModMobType::FireflyLarvaBody, CFireflyLarvaBodyMob>(
                std::move(proto), EMobType::FireflyLarva);
        }}
};
static_assert(content_builder::Valid(builders));

struct SNative
{
    std::string_view id;
    EMobType type;
    std::string_view controller;
    std::string_view profile;
    CMobPrototype (*defaults)();
    bool (*publish)(CMobPrototype);
};
constexpr SNative natives[] = {
    {"base:beetle", EMobType::Beetle, "melee", "soldier_mass", BeetleDefaults,
        RegisterMobPrototype<EMobType::Beetle, CBasicMob>},
    {"base:bee", EMobType::Bee, "neutral_melee", "standard", BeeDefaults,
        RegisterMobPrototype<EMobType::Bee, CBeeMob>},
    {"base:hornet", EMobType::Hornet, "hornet", "hornet", HornetDefaults,
        RegisterMobPrototype<EMobType::Hornet, CHornetMob>}
};

static_assert(content_builder::Disjoint(builders, natives, &SNative::id, &SNative::type));

const SNative& Native(std::string_view id)
{
    for (const auto& native : natives) if (id == native.id) return native;
    throw Error("unknown or static-only mob " + std::string(id));
}

ERarity Rarity(std::string_view name)
{
    for (int i = int(ERarity::Common); i <= int(ERarity::Primordial); ++i)
        if (GetRarityName(ERarity(i)) == name) return ERarity(i);
    throw Error("invalid rarity " + std::string(name));
}

void ConfigureController(CMobPrototype& proto, const SNative& slot, json_t* row)
{
    const auto name = row ? Text(row, "controller") : slot.controller;
    auto special = ERarity::Super;
    if (slot.type == EMobType::Hornet)
    {
        if (name != "hornet") throw Error("Hornet requires its ranged controller");
        if (row && json_object_get(row, "special_from")) special = Rarity(Text(row, "special_from"));
        proto.m_controller_factory = [special](ERarity rarity) -> std::unique_ptr<IController> {
            if (SupportsMobSkillAtLeast(rarity, special)) return std::make_unique<CSpecialHornetController>();
            return std::make_unique<CHornetRangedController>();
        };
        return;
    }
    if (row && json_object_get(row, "special_from")) throw Error("special_from requires hornet");
    if (name == "melee") proto.m_controller_factory = [](ERarity) { return std::make_unique<CMeleeController>(); };
    else if (name == "neutral_melee")
        proto.m_controller_factory = [](ERarity) { return std::make_unique<CNeutralMeleeController>(); };
    else throw Error("expected melee or neutral_melee");
}

void ConfigureStats(CMobPrototype& proto, const SNative& slot, json_t* row)
{
    auto* growth = row ? json_object_get(row, "growth") : nullptr;
    auto profile = slot.profile;
    if (row)
    {
        Fields(growth, {"profile", "mass_factor", "multipliers"});
        profile = Text(growth, "profile");
        if (profile != slot.profile && !(slot.type == EMobType::Beetle && profile == "standard"))
            throw Error("incompatible growth profile");
        if (profile != "soldier_mass" && json_object_get(growth, "mass_factor"))
            throw Error("mass_factor requires soldier_mass");
    }
    auto& base = proto.m_base_stats;
    if (auto* values = row ? json_object_get(row, "stats") : nullptr)
    {
        Fields(values, {"health","damage","armor","radius","mass","velocity","acceleration"});
        base.max_health = Number(values,"health",.001,1e7).value_or(base.max_health);
        base.damage = Number(values,"damage",0,1e6).value_or(base.damage);
        base.armor = Number(values,"armor",0,1e6).value_or(base.armor);
        base.radius = Number(values,"radius",.01,1024).value_or(base.radius);
        base.max_velocity = Number(values,"velocity",0,1e5).value_or(base.max_velocity);
        base.acceleration = Number(values,"acceleration",0,1e5).value_or(base.acceleration);
        if (profile == "soldier_mass" && json_object_get(values,"mass"))
            throw Error("Beetle derives mass from soldier_mass, use mass_factor");
        base.mass = Number(values,"mass",.001,1e6).value_or(base.mass);
    }

    if (profile == "soldier_mass")
    {
        const float factor = growth ? Number(growth,"mass_factor",.001,1000).value_or(10.f) : 10.f;
        proto.m_stats_factory = [base, factor](ERarity rarity) {
            auto stats = ScaleMobStats(base, rarity);
            SMobStats soldier;
            soldier.mass = game_config::mob_soldier_ant_mass;
            stats.mass = ScaleMobStats(soldier, rarity).mass * factor;
            return stats;
        };
    }
    else if (profile == "hornet")
        proto.m_stats_factory = [base](ERarity r) { return ScaleHornetStats(base, r); };
    else proto.m_stats_factory = [base](ERarity r) { return ScaleMobStats(base, r); };

    // Preserve the exact native fast path when no per-rarity adjustments are requested.
    auto* curve = growth ? json_object_get(growth, "multipliers") : nullptr;
    if (!curve) return;
    if (!json_is_object(curve)) throw Error("multipliers: expected rarity map");
    struct SFactor { float health = 1, damage = 1, radius = 1, mass = 1, horizon = 1; };
    std::array<SFactor, rarity_names.size()> factors{};
    const char* key;
    json_t* values;
    json_object_foreach(curve, key, values)
    {
        auto& factor = factors[static_cast<size_t>(Rarity(key))];
        Fields(values, {"health","damage","radius","mass","horizon"});
        factor.health = Number(values,"health",.001,100).value_or(1);
        factor.damage = Number(values,"damage",0,100).value_or(1);
        factor.radius = Number(values,"radius",.01,10).value_or(1);
        factor.mass = Number(values,"mass",.001,100).value_or(1);
        factor.horizon = Number(values,"horizon",.01,10).value_or(1);
    }
    proto.m_stats_factory = [build = std::move(proto.m_stats_factory), factors](ERarity r) {
        auto stats = build(r);
        const auto index = static_cast<size_t>(r);
        if (index >= factors.size()) return stats;
        const auto& scale = factors[index];
        stats.max_health *= scale.health;
        stats.damage *= scale.damage;
        stats.radius *= scale.radius;
        stats.mass *= scale.mass;
        stats.horizon *= scale.horizon;
        return stats;
    };
}

const std::filesystem::path* OptionalFile(const std::filesystem::path& file)
{
    std::error_code ec;
    if (std::filesystem::symlink_status(file, ec).type() != std::filesystem::file_type::not_found)
        return &file;
    std::cerr << "[mobs] Missing " << file << ", using static defaults\n";
    return nullptr;
}
}

static bool CompileInput(const std::filesystem::path* file, Definitions& definitions, std::string& error, json_t* document)
{
    error.clear();
    std::string context;
    try
    {
        Json root(nullptr, json_decref);
        content_builder::Batch custom(builders);
        std::array<json_t*, std::size(natives)> rows{};
        if (file)
        {
            root = document ? Json(json_incref(document),json_decref) : pack_catalog::Input(*file, pack_catalog::Kind::Mobs);
            Fields(root.get(), {"format", "mobs"});
            auto* mobs = json_object_get(root.get(),"mobs");
            if (json_integer_value(json_object_get(root.get(),"format")) != 1 ||
                !json_is_array(mobs) || json_array_size(mobs) > rows.size() + std::size(builders))
                throw Error("expected format 1 and bounded mobs array");
            size_t i;
            json_t* row;
            json_array_foreach(mobs, i, row)
            {
                context = "mobs[" + std::to_string(i) + "]";
                if (custom.Accept(Text(row, "id"), row)) continue;
                Fields(row, {"id","stats","controller","special_from","growth"});
                auto& dest = rows[&Native(Text(row,"id")) - natives];
                if (dest) throw Error("duplicate mob");
                dest = row;
            }
        }
        Definitions staged;
        for (size_t i=0; i<rows.size(); ++i)
        {
            const auto& slot = natives[i];
            context = slot.id;
            auto proto = slot.defaults();
            ConfigureController(proto, slot, rows[i]);
            ConfigureStats(proto, slot, rows[i]);
            staged.push_back({slot.type, std::move(proto), rows[i] != nullptr});
        }
        custom.Stage(staged, context);
        definitions.swap(staged);
        return true;
    }
    catch (const Error& e)
    {
        error = (file ? file->string() : "static mobs") + ": " + context + ": " + e.what();
        return false;
    }
}

bool Compile(const std::filesystem::path* file, Definitions& definitions, std::string& error)
{
    return CompileInput(file, definitions, error, nullptr);
}

bool Register(std::string& error)
{
    const std::filesystem::path path(pack_catalog::Installed() ? "data/packs" : default_mobs);
    Definitions definitions;
    if (!Compile(OptionalFile(path), definitions, error)) return false;
    for (auto& def : definitions)
    {
        const auto* custom = std::find_if(std::begin(builders), std::end(builders),
            [&](const auto& binding) { return binding.id == def.type; });
        if (custom != std::end(builders))
        {
            if (!custom->publish(def.type, std::move(def.prototype)))
            { error = "failed to register " + std::string(custom->key); return false; }
            continue;
        }
        const auto* native = std::find_if(std::begin(natives), std::end(natives),
            [&](const auto& entry) { return entry.type == def.type; });
        if (native == std::end(natives) || !native->publish(std::move(def.prototype)))
        { error = "failed to register " + std::string(GetMobTypeName(def.type)); return false; }
    }
    return true;
}

static bool CompileDropsInput(const std::filesystem::path* file, Tables& tables, std::string& error, json_t* document)
{
    error.clear();
    if (!file) { tables.clear(); return true; }
    std::string context;
    try
    {
        auto root = document ? Json(json_incref(document),json_decref) : pack_catalog::Input(*file, pack_catalog::Kind::Drops);
        Fields(root.get(), {"format","drops"});
        auto* mobs = json_object_get(root.get(),"drops");
        if (json_integer_value(json_object_get(root.get(),"format")) != 1 || !json_is_object(mobs))
            throw Error("expected format 1 and drops object");
        Tables staged;
        const char *id, *source, *petal, *tier;
        json_t *rarities, *items, *weights, *node;
        json_object_foreach(mobs,id,rarities)
        {
            context = id;
            STable table{Native(id).type, {}};
            if (!json_is_object(rarities)) throw Error("expected source rarity map");
            json_object_foreach(rarities,source,items)
            {
                context = std::string(id) + "." + source;
                const auto level = Rarity(source);
                if (!json_is_object(items)) throw Error("expected petal map");
                json_object_foreach(items,petal,weights)
                {
                    context = std::string(id) + "." + source + "." + petal;
                    EPetalType type = EPetalType::None;
                    for (int i=1; i<kPetalIdCapacity; ++i)
                        if (IsKnownPetalTypeId(i) && GetPetalTypeName(EPetalType(i)) == petal)
                        { type = EPetalType(i); break; }
                    if (type == EPetalType::None || type == EPetalType::Disc || !json_object_size(weights))
                        throw Error("expected supported petal and nonempty drop rarity map");
                    double sum = 0;
                    json_object_foreach(weights,tier,node)
                    {
                        const double probability = json_number_value(node);
                        if (!json_is_number(node) || !std::isfinite(probability) ||
                            probability <= 0 || probability > 1 || (sum += probability) > 1.0 + 1e-12)
                            throw Error("invalid probability or group sum above 1");
                        if (table.entries.size() >= 1024) throw Error("too many drop entries");
                        table.entries.push_back({level,type,Rarity(tier),probability});
                    }
                }
            }
            staged.push_back(std::move(table));
        }
        tables.swap(staged);
        return true;
    }
    catch (const Error& e) { error = file->string() + ": " + context + ": " + e.what(); return false; }
}

bool CompileDrops(const std::filesystem::path* file, Tables& tables, std::string& error)
{
    return CompileDropsInput(file, tables, error, nullptr);
}

bool RegisterDrops(std::string& error)
{
    Tables tables;
    const std::filesystem::path path(pack_catalog::Installed() ? "data/packs" : default_drops);
    if (!CompileDrops(OptionalFile(path), tables, error)) return false;
    // File tables are final probabilities, including the native derived tiers
    // and expansion drops. Do not derive Super/Eternal a second time.
    RegisterDropRates();
    for (const auto& table : tables)
    {
        // The legacy replacement helper stops at Super. Clear derived tiers too.
        for (int i = int(ERarity::Common); i <= int(ERarity::Primordial); ++i)
            GetDropRateTable().erase(SDropRateKey{table.type, ERarity(i)});
        for (const auto& drop : table.entries)
            if (!RegisterDropRate(table.type, drop.source, drop.petal, drop.rarity, drop.probability))
            { error = "failed to register validated drop"; return false; }
    }
    return true;
}

void ValidatePack(json_t* root, json_t* drops, json_t* defaults)
{
    Definitions defs;
    std::string error;
    const std::filesystem::path source("mobs");
    if (!CompileInput(&source,defs,error,root)) throw Error(error);
    Tables tables;
    const std::filesystem::path loot("mob_drops");
    if (!CompileDropsInput(&loot,tables,error,drops)) throw Error(error);
    for (const auto& entry : defs)
        if (!entry.from_file && json_array_append_new(defaults,json_string(std::string(GetMobTypeName(entry.type)).c_str())))
            throw std::bad_alloc();
}
}
