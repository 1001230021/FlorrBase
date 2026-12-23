#pragma once
#include "game_mode.h"
#include <filesystem>

// Server-side adapter for the deathmatch rules supported by room sessions.
// Published definitions are immutable. Running sessions retain their own references.
class CModeCatalog
{
  public:
    using Definition = fbs::mode::CGameMode::Definition;
    bool Load(const std::filesystem::path& directory, std::chrono::milliseconds step, std::string& error);
    Definition Find(std::string_view id) const;
    const auto& Entries() const { return m_entries; }

  private:
    std::map<std::string, Definition, std::less<>> m_entries;
};
