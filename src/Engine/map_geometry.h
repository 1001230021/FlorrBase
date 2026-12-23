#pragma once
#include "map_types.h"
#include <algorithm>
#include <cmath>

inline void FinalizeWallBounds(FbsMap::Wall& wall)
{
    if (wall.vertices.empty()) return;

    wall.min_x = wall.max_x = wall.vertices.front().x;
    wall.min_y = wall.max_y = wall.vertices.front().y;
    for (const auto& point : wall.vertices)
    {
        wall.min_x = std::min(wall.min_x, point.x);
        wall.min_y = std::min(wall.min_y, point.y);
        wall.max_x = std::max(wall.max_x, point.x);
        wall.max_y = std::max(wall.max_y, point.y);
    }
    wall.center = { (wall.min_x + wall.max_x) * 0.5f, (wall.min_y + wall.max_y) * 0.5f };
    float max_dist_sq = 0.f;
    for (const auto& point : wall.vertices)
    {
        float dx = point.x - wall.center.x;
        float dy = point.y - wall.center.y;
        max_dist_sq = std::max(max_dist_sq, dx * dx + dy * dy);
    }
    wall.query_radius = std::sqrt(max_dist_sq);
}
