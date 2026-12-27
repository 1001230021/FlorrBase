#pragma once
#include "content_json.h"
#include <vector>

namespace pack_catalog
{
enum class Kind { Petals, Mobs, Drops };
struct ModeFile
{
    std::filesystem::path file;
    std::string ns;
    content_json::Json root{nullptr,json_decref};
};
using ModeFiles = std::vector<ModeFile>;
void Trace(const std::filesystem::path& directory, std::ostream& output);
bool Installed();
content_json::Json Input(const std::filesystem::path& path, Kind kind);
ModeFiles Modes(const std::filesystem::path& directory, bool unified, std::ostream* trace = nullptr);
}
