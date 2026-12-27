#pragma once

#include "petal.h"
#include <filesystem>
#include <vector>

namespace petal_content
{
inline constexpr char default_path[] = "data/content/petals.json";

struct SDefinition
{
    EPetalType id;
    CPetalPrototype prototype;
    bool from_file;
};
using Definitions = std::vector<SDefinition>;

// Stage a complete batch without touching the global registry. A null path
// explicitly selects the same native factories with their default arguments.
bool Compile(const std::filesystem::path* path, Definitions& output, std::string& error);
bool Register(std::string& error);
}
