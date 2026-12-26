#include "deathmatch_controller.h"
#include "../../../../Engine/logger.h"
#include "../../controller_params.h"
#include "../../player.h"
#include "../../entities/flower.h"
#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <filesystem>

namespace
{
bool DoesMapPathExist(std::string_view value)
{
    if (value.empty()) return false;
    std::string path(value);
    std::filesystem::path resolved_path = path;
    if (!std::filesystem::exists(resolved_path))
    {
        const std::filesystem::path candidates[] = {
            std::filesystem::path("..") / path,
            std::filesystem::path("..") / ".." / path,
        };
        for (const auto& candidate : candidates)
            if (std::filesystem::exists(candidate)) resolved_path = candidate;
    }
    return std::filesystem::exists(resolved_path);
}
}

void CDeathmatchController::OnPlayerArrivalCommitted(CGameWorld&, CPlayer& player)
{
    if (auto* entity = player.GetEntity()) entity->SetTeam(0);
}

void CDeathmatchController::OnPlayerEntityReady(CGameWorld&, CPlayer&, CPlayerFlower& flower, EPlayerSpawnReason)
{
    flower.SetTeam(0);
}

void CDeathmatchController::OnPlayerDepartureCommitted(CGameWorld&, CPlayer&, CEntity* departing)
{
    if (departing) departing->SetTeam(game_config::mob_player_flower_team);
}

bool CDeathmatchController::ValidateMapPath(const std::string& value)
{
    return DoesMapPathExist(value);
}

static bool ValidLimit(const std::string& value, int maximum)
{
    int seconds = 0;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, seconds);
    return parsed.ec == std::errc{} && parsed.ptr == end && seconds >= 0 && seconds <= maximum;
}

bool CDeathmatchController::ValidRoundSeconds(const std::string& value)
{
    return ValidLimit(value, max_round_seconds);
}

CDeathmatchController::CDeathmatchController(CControllerParams params)
{
    if (params.Contains("round_seconds") && !ValidRoundSeconds(params.Get("round_seconds")))
        throw std::invalid_argument("Invalid deathmatch round_seconds");
    if (params.Contains("score_limit") &&
        (!ValidLimit(params.Get("score_limit"), max_score_limit) ||
         (params.GetInt("score_limit", 0) && !params.GetInt("round_seconds", 0))))
        throw std::invalid_argument("Deathmatch score_limit requires a timed round");
    // 兼容旧快照：历史房间可能保存过 map 参数，仅记录，不再改变世界地图。
    if (params.Contains("map")) m_map_path = params.Get("map", "");
}

std::vector<SControllerParamInfo> CDeathmatchController::ParamSchema() const
{
    // 房间地图统一由等待房的 room.map 设置，控制器不再重复声明 map 参数。
    return {{"round_seconds", EControllerParamType::Int, "", "回合秒数（0 为不限时）",
             ValidRoundSeconds, true, 0, max_round_seconds, 1, "number"},
            {"score_limit", EControllerParamType::Int, "", "目标积分（需先设置回合时长，0 关闭）",
             [](const std::string& value) { return ValidLimit(value, max_score_limit); },
             true, 0, max_score_limit, 1, "number"}};
}
