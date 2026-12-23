#include "Engine/map_geometry.h"
#include "Engine/number_parse.h"
#include "test_framework.h"

TEST(SingleVertexWallHasZeroRadius)
{
    FbsMap::Wall wall;
    wall.vertices = { { 4.f, -2.f } };
    FinalizeWallBounds(wall);
    CHECK(wall.center.x == 4.f && wall.center.y == -2.f);
    CHECK(wall.query_radius == 0.f);
}

TEST(WallBoundsEncloseEveryVertex)
{
    FbsMap::Wall wall;
    FinalizeWallBounds(wall);
    CHECK(wall.query_radius == 0.f);
    wall.vertices = { { -5.f, -2.f }, { 1.f, 6.f }, { 0.f, 0.f } };
    FinalizeWallBounds(wall);
    CHECK(wall.min_x == -5.f && wall.max_x == 1.f);
    CHECK(wall.min_y == -2.f && wall.max_y == 6.f);
    CHECK(wall.center.x == -2.f && wall.center.y == 2.f);
    CHECK_NEAR(wall.query_radius, 5.f, 0.0001f);
}

TEST(MapNumbersRejectPartialAndNonFiniteValues)
{
    float weight = 0.f;
    CHECK(ParseFiniteFloatText("1.25", weight));
    CHECK(!ParseFiniteFloatText("nan", weight));
    CHECK(!ParseFiniteFloatText("inf", weight));
    CHECK(!ParseFiniteFloatText("2.5px", weight));
    CHECK(weight == 1.25f);
    int count = 0;
    CHECK(ParseStrictIntText("-4", count));
    CHECK(!ParseStrictIntText("", count));
    CHECK(!ParseStrictIntText("42.1", count));
    CHECK(!ParseStrictIntText("9999999999999999999999", count));
    CHECK(count == -4);
}
