#include "../pack_internal.h"
#include "petal_content.h"
#include "behaviors/basic.h"
#include "behaviors/combat.h"
#include "behaviors/summon_and_healing.h"
#include "../content_builder.h"
#include <iostream>
#include "../content_json.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace petal_content
{
namespace
{
using namespace content_json;

SOrbitPetalParams Stats(json_t* item, bool heavy)
{
    if (!item) return {};
    auto* stats = json_object_get(item, "stats");
    if (!stats) return {};
    Fields(stats, {"damage", "health", "reload", "radius", "mass"});
    if (heavy && json_object_get(stats, "mass")) throw Error("heavy uses params.mass_multiplier");
    return {Number(stats, "damage", 0, 1000000), Number(stats, "health", .001, 1000000),
            Number(stats, "reload", .01, 3600), Number(stats, "radius", .01, 1024),
            Number(stats, "mass", .001, 1000000)};
}

template<class T>
std::unique_ptr<CPetalBehavior> Orbit(json_t* item)
{
    if (item && json_object_get(item, "params")) throw Error("unexpected params for orbit behavior");
    return std::make_unique<T>(Stats(item, false));
}

std::unique_ptr<CPetalBehavior> Heavy(json_t* item)
{
    SHeavyPetalParams params;
    params.stats = Stats(item, true);
    if (auto* values = item ? json_object_get(item, "params") : nullptr)
    {
        Fields(values, {"mass_multiplier", "rotation_speed"});
        params.mass_multiplier = Number(values, "mass_multiplier", .001, 1000000);
        params.rotation_speed = Number(values, "rotation_speed", -100, 100);
    }
    return std::make_unique<CHeavyBehavior>(params);
}

// Optional modifiers are evaluated only when stats are requested. Inherit all
// native hooks and preserve the exact original behavior for default builds.
template<class Native>
class CScaledBehavior final : public Native
{
    const float m_health;
    const float m_effect;
  public:
    CScaledBehavior(float health, float effect) : m_health(health), m_effect(effect) {}
    SPetalStats GetPetalStats(ERarity rarity) const override
    {
        auto stats = Native::GetPetalStats(rarity);
        stats.health *= m_health;
        if constexpr (std::is_base_of_v<CMissileBehavior, Native>) stats.damage *= m_effect;
        else stats.medicine *= m_effect;
        return stats;
    }
};

template<class Native>
CPetalPrototype BuildSpecial(json_t* params)
{
    CPetalPrototype prototype;
    if (!params)
    {
        prototype.m_p_behavior = std::make_unique<Native>();
        return prototype;
    }
    constexpr auto effect = std::is_base_of_v<CMissileBehavior, Native> ? "damage_scale" : "medicine_scale";
    if constexpr (std::is_same_v<Native, CYggdrasilBehavior>) Fields(params, {"health_scale"});
    else Fields(params, {"health_scale", effect});
    prototype.m_p_behavior = std::make_unique<CScaledBehavior<Native>>(
        Number(params, "health_scale", .01, 10).value_or(1.f),
        Number(params, effect, .01, 10).value_or(1.f));
    return prototype;
}

constexpr content_builder::Binding<EPetalType, CPetalPrototype> builders[] = {
    {"base:missile", EPetalType::Missile, "missile", BuildSpecial<CMissileBehavior>, RegisterPetalPrototype<CMissilePetal>},
    {"base:carrot", EPetalType::Carrot, "carrot", BuildSpecial<CCarrotBehavior>, RegisterPetalPrototype<CMissilePetal>},
    {"base:dahlia", EPetalType::Dahlia, "dahlia", BuildSpecial<CDahliaBehavior>, RegisterPetalPrototype<CDahliaPetal>},
    {"base:yggdrasil", EPetalType::Yggdrasil, "yggdrasil", BuildSpecial<CYggdrasilBehavior>, RegisterPetalPrototype<CYggdrasilPetal>}
};
static_assert(content_builder::Valid(builders));

// Simple CPetal slots allow compatible behavior selection.
struct SBehavior
{
    std::string_view name;
    std::unique_ptr<CPetalBehavior> (*build)(json_t*);
};
constexpr SBehavior behaviors[] = {
    {"basic", Orbit<CBasicBehavior>}, {"heavy", Heavy}, {"light", Orbit<CLightBehavior>}
};

struct SSlot
{
    std::string_view key;
    EPetalType id;
    std::string_view fallback;
};
constexpr SSlot slots[] = {
    {"base:basic", EPetalType::Basic, "basic"},
    {"base:heavy", EPetalType::Heavy, "heavy"},
    {"base:light", EPetalType::Light, "light"}
};
static_assert(content_builder::Disjoint(builders, slots, &SSlot::key, &SSlot::id));
}

static bool CompileInput(const std::filesystem::path* path, Definitions& output, std::string& error, json_t* document)
{
    error.clear();
    std::string context = path ? path->string() : "static petals";
    try
    {
        Json root(nullptr, json_decref);
        content_builder::Batch custom(builders);
        std::array<json_t*, std::size(slots)> rows{};
        if (path)
        {
            root = document ? Json(json_incref(document),json_decref) : pack_catalog::Input(*path, pack_catalog::Kind::Petals);
            Fields(root.get(), {"format", "petals"});
            if (json_integer_value(json_object_get(root.get(), "format")) != 1)
                throw Error("format: expected integer 1");
            auto* entries = json_object_get(root.get(), "petals");
            if (!json_is_array(entries) || json_array_size(entries) > rows.size() + std::size(builders))
                throw Error("petals: expected an array bounded by the native slot count");
            size_t index;
            json_t* row;
            json_array_foreach(entries, index, row)
            {
                context = path->string() + ": petals[" + std::to_string(index) + "]";
                const auto key = Text(row, "id");
                context += " " + std::string(key);
                if (custom.Accept(key, row)) continue;
                Fields(row, {"id", "behavior", "stats", "params"});
                const auto* slot = std::find_if(std::begin(slots), std::end(slots),
                    [key](const SSlot& entry) { return entry.key == key; });
                if (slot == std::end(slots)) throw Error("unknown or static-only petal");
                auto& target = rows[slot - slots];
                if (target) throw Error("duplicate id");
                target = row;
            }
        }

        Definitions staged;
        staged.reserve(rows.size() + std::size(builders));
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const auto& slot = slots[i];
            if (path) context = path->string() + ": " + std::string(slot.key);
            const auto name = rows[i] ? Text(rows[i], "behavior") : slot.fallback;
            const auto* behavior = std::find_if(std::begin(behaviors), std::end(behaviors),
                [name](const SBehavior& entry) { return entry.name == name; });
            if (behavior == std::end(behaviors)) throw Error("unknown behavior " + std::string(name));
            // Heavy reach and defense are still keyed by wire identity in orbit.cpp.
            if ((slot.id == EPetalType::Heavy) != (name == "heavy"))
                throw Error("heavy behavior requires the heavy slot and vice versa");
            CPetalPrototype prototype;
            prototype.m_p_behavior = behavior->build(rows[i]);
            staged.push_back({slot.id, std::move(prototype), rows[i] != nullptr});
        }
        custom.Stage(staged, context);
        output.swap(staged);
        return true;
    }
    catch (const Error& e)
    {
        if (path && !context.starts_with(path->string())) context = path->string() + ": " + context;
        error = context + ": " + e.what();
        return false;
    }
}

bool Compile(const std::filesystem::path* path, Definitions& output, std::string& error)
{
    return CompileInput(path, output, error, nullptr);
}

bool Register(std::string& error)
{
    const std::filesystem::path path(pack_catalog::Installed() ? "data/packs" : default_path);
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    const bool missing = status.type() == std::filesystem::file_type::not_found;
    if (ec && !missing) { error = path.string() + ": " + ec.message(); return false; }
    // stdout is reserved for machine-readable --content-manifest output.
    if (missing) std::cerr << "[petals] No data/content/petals.json, using static defaults\n";
    Definitions staged;
    if (!Compile(missing ? nullptr : &path, staged, error)) return false;
    for (auto& entry : staged)
    {
        const auto* custom = std::find_if(std::begin(builders), std::end(builders),
            [&](const auto& binding) { return binding.id == entry.id; });
        const auto publish = custom == std::end(builders) ? &RegisterPetalPrototype<CPetal> : custom->publish;
        if (!publish(entry.id, std::move(entry.prototype)))
        {
            error = "Could not register " + std::string(GetPetalTypeName(entry.id));
            return false;
        }
    }
    return true;
}

void ValidatePack(json_t* root, json_t* defaults)
{
    Definitions defs;
    std::string error;
    const std::filesystem::path source("petals");
    if (!CompileInput(&source,defs,error,root)) throw Error(error);
    for (const auto& entry : defs)
        if (!entry.from_file && json_array_append_new(defaults,json_string(std::string(GetPetalTypeName(entry.id)).c_str())))
            throw std::bad_alloc();
}
}
