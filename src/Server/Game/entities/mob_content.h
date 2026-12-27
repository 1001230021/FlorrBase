#pragma once

#include "mob.h"
#include <filesystem>

namespace mob_content
{
inline constexpr char default_mobs[] = "data/content/mobs.json";
inline constexpr char default_drops[] = "data/content/mob_drops.json";

struct SDefinition
{
    EMobType type;
    CMobPrototype prototype;
    bool from_file;
};
using Definitions = std::vector<SDefinition>;

struct SDrop
{
    ERarity source;
    EPetalType petal;
    ERarity rarity;
    double probability;
};
struct STable
{
    EMobType type;
    std::vector<SDrop> entries;
};
using Tables = std::vector<STable>;

// Null paths select the native defaults. Validation never publishes partially read files.
bool Compile(const std::filesystem::path* file, Definitions& definitions, std::string& error);
bool CompileDrops(const std::filesystem::path* file, Tables& tables, std::string& error);
bool Register(std::string& error);
bool RegisterDrops(std::string& error);
}
