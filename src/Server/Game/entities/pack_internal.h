#pragma once
#include "pack_catalog.h"
#include <map>
#include <set>

namespace pack_catalog::detail
{
namespace fs = std::filesystem;
struct Pack
{
    fs::path dir;
    json_int_t revision{};
    int priority{};
    std::map<std::string, json_int_t> dependencies;
    std::set<std::string> content;

    std::string Id(std::string_view id, bool parent = false) const;
};

struct Native
{
    content_json::Json petals, mobs, drops;
};

std::vector<Pack> Discover(const fs::path& root);
std::vector<std::string> Conflicts(const std::vector<Pack>& packs);
Native Resolve(const std::vector<Pack>& packs, std::ostream* trace);
ModeFiles ReadModes(const fs::path& root, const std::vector<Pack>& packs, std::ostream* trace);
void ValidateModes(const ModeFiles& files);
}

namespace petal_content
{
void ValidatePack(json_t* root, json_t* defaults);
}
namespace mob_content
{
void ValidatePack(json_t* root, json_t* drops, json_t* defaults);
}
