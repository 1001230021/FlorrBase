#pragma once
#include "pack_internal.h"
#include "pack_tools.h"

namespace pack_tools
{
content_json::Json Effective(const std::vector<pack_catalog::detail::Pack>& packs,
                             std::ostream* trace = nullptr, const std::string& kind = {},
                             const pack_catalog::LoadedModes* loaded = nullptr);
Result Profiles(const std::filesystem::path& root, const std::vector<std::string>& args,
                const pack_catalog::LoadedModes* loaded);
}
