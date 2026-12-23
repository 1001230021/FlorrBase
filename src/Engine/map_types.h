#pragma once
#include "../Shared/terrain_rules.h"
#include <vector>

struct FbsMap
{
    struct Point
    {
        float x, y;
    };

    struct Wall
    {
        int id = -1;
        EWallQuery category = EWallQuery::Solid;
        std::vector<Point> vertices;
        bool closed = true;
        Point center = { 0.f, 0.f };
        float query_radius = 0.f;
        float min_x = 0.f;
        float min_y = 0.f;
        float max_x = 0.f;
        float max_y = 0.f;
    };
    std::vector<Wall> walls;
};
