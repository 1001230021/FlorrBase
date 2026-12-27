#pragma once
#include "content_json.h"
#include <vector>

namespace pack_catalog
{
enum class Kind { Petals, Mobs, Drops };
using ModeFiles = std::vector<std::pair<std::filesystem::path, std::string>>;
bool Installed();
content_json::Json Input(const std::filesystem::path& path, Kind kind);
ModeFiles Modes(const std::filesystem::path& directory, bool unified);
}
