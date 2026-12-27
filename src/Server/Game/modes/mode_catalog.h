#pragma once
#include "game_mode.h"
#include <filesystem>
#include <memory>

namespace pack_catalog { struct LoadedModes; }

class CSnapshotReader;
class CSnapshotWriter;
class CControllerParams;

// Server-side adapter for the deathmatch rules supported by room sessions.
// Published definitions are immutable. Running sessions retain their own references.
class CModeCatalog
{
  public:
    using Definition = fbs::mode::CGameMode::Definition;
    static constexpr std::string_view manual_id = "fbt:timed_deathmatch";
    static int StepMs();
    static Definition Compile(const fbs::mode::SModePack&, std::chrono::milliseconds, std::string& error);
    static void CaptureSelection(const fbs::mode::CGameMode&, CSnapshotWriter&);
    static Definition ReadTeamRound(const CSnapshotReader&, fbs::mode::STeamState&);
    static void WriteTeamRound(const fbs::mode::CGameMode&, const fbs::mode::STeamState&, CSnapshotWriter&);
    static bool ReadSelection(const CSnapshotReader&, std::uint32_t version, const CControllerParams&,
                              Definition& result, std::string& error);
    static bool Matches(const fbs::mode::CGameMode&, std::string_view controller, const CControllerParams&);
    bool Load(const std::filesystem::path& directory, std::chrono::milliseconds step, std::string& error, bool unified = false);
    Definition Find(std::string_view id) const;
    const pack_catalog::LoadedModes* LoadedSources() const { return m_loaded_sources.get(); }
    const auto& Entries() const { return m_entries; }

  private:
    std::shared_ptr<const pack_catalog::LoadedModes> m_loaded_sources;
    std::map<std::string, Definition, std::less<>> m_entries;
};
