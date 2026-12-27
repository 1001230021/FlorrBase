#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace pack_catalog { struct LoadedModes; }

namespace pack_tools
{
struct Result
{
    bool ok;
    std::string text;
};

Result Run(const std::filesystem::path& root, const std::vector<std::string>& args, bool console,
           const pack_catalog::LoadedModes* loaded = nullptr);
}
