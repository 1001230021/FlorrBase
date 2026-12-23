#include "Engine/spatial_hash_grid.h"
#include "Shared/swept_collision.h"
#include "Server/Game/prototype_registry.h"
#include "test_framework.h"

TEST(RegistryRejectsMissingRequiredType)
{
    TPrototypeRegistry<int,int,3> rows("demo", [](int)->std::string_view{return "example";});
    CHECK(rows.Add(1,std::make_unique<int>(1)));
    std::string error;
    CHECK(!rows.Finalize(error));
    CHECK(!error.empty());
}
TEST(GridUpdatesAndRetiresAcrossCellBoundaries)
{
    struct Object { int id; florrbt::Vector2f pos; } obj{1,{-17.f,2.f}};
    CSpatialHashGrid<Object> grid(8,[](const Object& o){return o.pos;},[](const Object& o){return o.id;},
        [&](int id){return id==1?&obj:nullptr;},[](const Object&){return true;});
    grid.InsertTracked(&obj);
    CHECK(grid.FindClosest({-16,2},2)==&obj);
    obj.pos.x=16;
    grid.UpdateTracked(&obj);
    CHECK(grid.FindClosest({-16,2},2)==nullptr);
    CHECK(grid.FindClosest({17,2},2)==&obj);
    grid.RemoveTracked(1);
    CHECK(grid.FindClosest({17,2},2)==nullptr);
}
TEST(SweptBoundsIncludeTravelAndRadius)
{
    const auto sweep=florrbt::MakeSweptCircleBounds({-20,0},{10,0},2);
    CHECK(florrbt::OverlapSweptBounds(sweep,florrbt::MakeSweptCircleBounds({0,3},{0,3},1)));
    CHECK(!florrbt::OverlapSweptBounds(sweep,florrbt::MakeSweptCircleBounds({0,4},{0,4},1)));
}
