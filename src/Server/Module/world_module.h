#pragma once
#include "../Game/gameworld.h"
#include "module.h"
#include "../DevTools/world_demo.h"
#include "../Game/modes/mode_catalog.h"
#include <optional>
#include <cstdint>
#include <memory>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class IWorldModule : public IModule
{
  public:
    struct SWorldRef
    {
        static constexpr std::uint32_t invalid_id = (std::numeric_limits<std::uint32_t>::max)();

        std::uint32_t id = invalid_id;
        std::uint64_t instance_generation = 0;

        bool IsValid() const { return id != invalid_id && instance_generation != 0; }
        bool operator==(const SWorldRef& other) const
        {
            return id == other.id && instance_generation == other.instance_generation;
        }
    };

    IWorldModule();
    CWorldDemo& Demo() { return m_demo; }
    bool Init() override;
    const CModeCatalog& ModeCatalog() const { return m_catalog; }
    bool ReloadModes(std::string& error, bool validate_only = false);
    void Tick(float dt) override;
    void Tick(const SFrameTime& frame);
    bool DeferWorldTransfer(const SDeferredWorldTransfer& request);
    bool FinishRoomGame(CGameWorld& world);
    bool EnterMountedWorld(CPlayer&, const SEntityHandle& entrance);
    bool RequestCloseMountedWorld(SWorldHandle child, bool completed = true);
    bool HasMountedWorldForEntrance(const SEntityHandle& entrance) const;
    CGameWorld* AffiliationWorld(CGameWorld& world) const;
    bool IsSimulationActive() const
    { return m_simulating_worlds || !m_deferred_transfers.empty() || !m_mount_entries.empty() || !m_mount_closes.empty() || !m_finished_games.empty(); }
    void ShutDown() override;
    const std::vector<std::unique_ptr<CGameWorld>>& GetWorlds() const { return m_worlds; }
    CGameWorld* GetMainWorld() const;
    bool SetMainWorld(std::uint32_t world_id);
    bool IsMainWorld(const CGameWorld& world) const;
    bool IsPersistentPublicWorld(const CGameWorld& world) const;
    CGameWorld* FindWorldById(std::uint32_t world_id) const;
    std::vector<CGameWorld*> FindWorldsByMapName(const std::string& map_name) const;
    CGameWorld* FindRandomWorldByMapName(const std::string& map_name) const;

    // 运行时创建并接入世界；初始控制器参数来自等待房间的 /setting。
    CGameWorld* CreateWorld(const std::string& map_path, std::string_view controller_key,
                            const CControllerParams& controller_params = {});

    // 房间码指向当前活动世界，开始前是等待世界，开始后是玩法世界。
    CGameWorld* CreateRoomWorld(const std::string& map_path, std::string_view controller_key, int room_code);
    // 按等待控制器保存的地图和参数创建玩法世界，并更新房间登记。
    CGameWorld* CreateRoomGameWorld(int room_code);
    CGameWorld* FindRoomWorld(int room_code) const;
    int NextRoomCode() const;

    std::size_t OpenWorldInstancesForMap(std::string_view map_path) const;
    // 销毁世界前迁移玩家；无替代世界时释放受控实体。
    // 销毁玩法世界时同时关闭保留的等待世界。
    bool DestroyWorldById(std::uint32_t world_id);

    struct SWorldBlueprint
    {
        std::uint32_t id = 0;
        std::uint64_t generation = 0;
        std::string map_path;
        bool persistent_public = false;
    };
    bool HasPendingEliminations() const;
    struct SModeProgress
    {
        std::string id;
        std::uint32_t revision = 0;
        std::uint64_t generation = 0;
        int seconds = 0;
        int step_ms = 0;
        int completed = 0;
        int score_limit = 0;
        fbs::mode::TScores scores{};
        int pack_format = 0;
        std::optional<fbs::mode::SEliminationBonus> bonus{};
        fbs::mode::CGameMode::Definition team_mode{};
        fbs::mode::STeamState teams{};
        fbs::mode::SModePack Pack() const;
    };
    struct SRoomBlueprint
    {
        int code = 0;
        std::uint32_t active_world = SWorldRef::invalid_id;
        std::uint32_t waiting_world = SWorldRef::invalid_id;
        float empty_seconds = 0.f;
        std::optional<SModeProgress> mode{};
    };
    struct STopologySnapshot
    {
        std::uint32_t main_world = SWorldRef::invalid_id;
        std::vector<SWorldBlueprint> worlds;
        std::vector<SRoomBlueprint> rooms;
        struct SMount
        {
            SWorldHandle parent, child;
            SEntityHandle entrance;
            florrbt::Vector2f return_position{};
            std::vector<SPlayerSessionRef> participants;
            float empty_seconds = 0.f;
        };
        std::vector<SMount> mounts;
    };
    STopologySnapshot CaptureTopology() const;
    bool ValidateTopology(const STopologySnapshot& snapshot, std::string& error) const;
    bool RestoreTopology(const STopologySnapshot& snapshot, std::string& error);

  private:
    SWorldRef MakeWorldRef(const CGameWorld* world) const;
    CGameWorld* ResolveWorld(const SWorldRef& reference) const;
    void UpdateRoomLifecycle(double real_elapsed_seconds);
    void ProcessFinishedGames();
    CModeCatalog m_catalog;
    struct SActiveMode
    {
        SWorldHandle arena;
        fbs::mode::CGameMode::Definition definition;
        fbs::mode::CGameSession session;
        SActiveMode(SWorldHandle handle, fbs::mode::CGameMode::Definition mode, int completed,
                    fbs::mode::TScores scores = {}, fbs::mode::STeamState teams = {})
            : arena(handle), definition(mode), session(std::move(mode), handle, completed, std::move(scores), std::move(teams)) {}
    };
    static constexpr auto timed_deathmatch = CModeCatalog::manual_id;
    static fbs::mode::CGameMode::Definition CompileTimer(const SModeProgress&, std::string& error);
    void PrepareTeamStep(CGameWorld&, fbs::mode::CGameSession&);
    void CompleteModeStep(CGameWorld& world);
    std::unordered_map<std::uint32_t, SActiveMode> m_modes;
    void DestroyRoom(int room_code);
    void DestroyRoomWaitingWorld(int room_code);
    void UpdateMountedWorlds(double real_elapsed_seconds);
    std::size_t AffiliatedPlayerCount(const CGameWorld&) const;

    std::vector<std::unique_ptr<CGameWorld>> m_worlds;
    CWorldDemo m_demo;
    std::vector<SWorldRef> m_persistent_public_worlds;
    bool m_simulating_worlds = false;
    std::vector<SDeferredWorldTransfer> m_deferred_transfers;
    std::vector<SWorldRef> m_finished_games;
    struct SMountEntryRequest { SPlayerSessionRef player; SEntityHandle entrance; };
    struct SMountCloseRequest { SWorldHandle child; bool completed; };
    std::vector<SMountEntryRequest> m_mount_entries;
    std::vector<SMountCloseRequest> m_mount_closes;
    std::unordered_map<std::uint32_t, STopologySnapshot::SMount> m_mounts;
    SWorldRef m_main_world_ref;
    std::unordered_map<int, SWorldRef> m_rooms;
    std::unordered_map<int, SWorldRef> m_room_waiting_worlds;
    std::unordered_map<int, float> m_room_empty_seconds;
};
