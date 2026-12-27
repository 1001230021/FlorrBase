#pragma once
#include "pack_catalog.h"
#include <map>
#include <set>

namespace pack_catalog
{
struct LoadedModes
{
    ModeFiles files;
};
}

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

using Names = std::set<std::string>;
struct Selection
{
    Names installed;
    Names enabled;
    std::map<std::string,Names> presets;
};

void Name(std::string_view name);
Selection ReadSelection(const fs::path& root);
std::vector<Pack> Discover(const fs::path& root, const Names& enabled);
std::vector<Pack> Discover(const fs::path& root);
const std::vector<Pack>& StartupPacks();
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
