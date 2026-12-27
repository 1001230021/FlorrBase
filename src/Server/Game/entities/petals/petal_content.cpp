#include "petal_content.h"
#include "behaviors/basic.h"
#include <iostream>
#include <jansson.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace petal_content
{
namespace
{
using Error = std::invalid_argument;

void Fields(json_t* obj, std::initializer_list<std::string_view> allowed)
{
    if (!json_is_object(obj)) throw Error("expected an object");
    const char* key;
    json_t* value;
    json_object_foreach(obj, key, value)
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            throw Error("unknown field " + std::string(key));
}

std::string_view Text(json_t* obj, const char* key)
{
    const auto* value = json_object_get(obj, key);
    if (!json_is_string(value) || !json_string_length(value) || json_string_length(value) > 128)
        throw Error(std::string(key) + ": expected a non-empty string of at most 128 bytes");
    return {json_string_value(value), json_string_length(value)};
}

std::optional<float> Number(json_t* obj, const char* key, double low, double high)
{
    const auto* node = json_object_get(obj, key);
    if (!node) return {};
    const double value = json_number_value(node);
    if (!json_is_number(node) || !std::isfinite(value) || value < low || value > high)
        throw Error(std::string(key) + ": expected number in [" + std::to_string(low) +
                    ", " + std::to_string(high) + "]");
    return static_cast<float>(value);
}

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

// Only compatible CPetal behaviors are exposed. Other entity classes retain
// their own static builders and cannot be selected through this catalog.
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

using Json = std::unique_ptr<json_t, decltype(&json_decref)>;

Json Read(const std::filesystem::path& file)
{
    constexpr size_t limit = 64 * 1024;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(file, ec)))
        throw Error("expected a regular file");
    std::ifstream input(file, std::ios::binary);
    if (!input) throw Error("cannot open file");
    std::string data(limit+1, '\0');
    input.read(data.data(), data.size());
    if (input.bad() || !input.eof()) throw Error("read failure or exceeds 64 KiB");
    json_error_t error{};
    Json root(json_loadb(data.data(), input.gcount(), JSON_REJECT_DUPLICATES, &error), json_decref);
    if (!root) throw Error(std::to_string(error.line) + ":" + std::to_string(error.column) + ": " + error.text);
    return root;
}
}

bool Compile(const std::filesystem::path* path, Definitions& output, std::string& error)
{
    error.clear();
    std::string context = path ? path->string() : "static petals";
    try
    {
        Json root(nullptr, json_decref);
        std::array<json_t*, std::size(slots)> rows{};
        if (path)
        {
            root = Read(*path);
            Fields(root.get(), {"format", "petals"});
            if (json_integer_value(json_object_get(root.get(), "format")) != 1)
                throw Error("format: expected integer 1");
            auto* entries = json_object_get(root.get(), "petals");
            if (!json_is_array(entries) || json_array_size(entries) > rows.size())
                throw Error("petals: expected an array bounded by the native slot count");
            size_t index;
            json_t* row;
            json_array_foreach(entries, index, row)
            {
                context = path->string() + ": petals[" + std::to_string(index) + "]";
                Fields(row, {"id", "behavior", "stats", "params"});
                const auto key = Text(row, "id");
                context += " " + std::string(key);
                const auto* slot = std::find_if(std::begin(slots), std::end(slots),
                    [key](const SSlot& entry) { return entry.key == key; });
                if (slot == std::end(slots)) throw Error("unknown or static-only petal");
                auto& target = rows[slot - slots];
                if (target) throw Error("duplicate id");
                target = row;
            }
        }

        Definitions staged;
        staged.reserve(rows.size());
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
        output.swap(staged);
        return true;
    }
    catch (const Error& e) { error = context + ": " + e.what(); return false; }
}

bool Register(std::string& error)
{
    const std::filesystem::path path(default_path);
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    const bool missing = status.type() == std::filesystem::file_type::not_found;
    if (ec && !missing) { error = path.string() + ": " + ec.message(); return false; }
    // stdout is reserved for machine-readable --content-manifest output.
    if (missing) std::cerr << "[petals] No data/content/petals.json, using static defaults\n";
    Definitions staged;
    if (!Compile(missing ? nullptr : &path, staged, error)) return false;
    for (auto& entry : staged)
        if (!RegisterPetalPrototype<CPetal>(entry.id, std::move(entry.prototype)))
        {
            error = "Could not register " + std::string(GetPetalTypeName(entry.id));
            return false;
        }
    return true;
}
}
