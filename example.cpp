#include <cstddef>
#include "Engine/spatial_hash_grid.h"
#include "Server/Game/prototype_registry.h"
#include "Shared/circle_contact.h"
#include <array>
#include <cstdio>

using florrbt::Vector2f;
enum class Kind { None, Scout, Guard, Count };
struct Stats { float speed; };
struct Actor { int id; Kind type; Vector2f pos; };

int main()
{
    TPrototypeRegistry<Kind, Stats, static_cast<std::size_t>(Kind::Count)> types(
        "actor", [](Kind id) -> std::string_view { return id == Kind::Scout ? "Scout" : "Guard"; });
    types.Add(Kind::Scout, std::make_unique<Stats>(Stats{8.f}));
    types.Add(Kind::Guard, std::make_unique<Stats>(Stats{3.f}));
    std::string error;
    if (!types.Finalize(error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }

    std::array<Actor,3> actors{{{0,Kind::Scout,{0,0}}, {1,Kind::Guard,{16,0}}, {2,Kind::Guard,{10,0}}}};
    CSpatialHashGrid<Actor> grid(8,
        [](const Actor& actor){ return actor.pos; },
        [](const Actor& actor){ return actor.id; },
        [&](int id) -> Actor* { return id>=0 && id<3 ? &actors[id] : nullptr; },
        [](const Actor& actor){ return actor.type!=Kind::None; });
    for (auto& actor : actors) grid.InsertTracked(&actor);

    auto& scout=actors[0];
    Vector2f velocity{};
    constexpr float dt=.05f;
    for (int tick=0; tick<20; ++tick)
    {
        const auto* target=grid.FindClosest(scout.pos,20,[](const Actor* a){ return a->type==Kind::Guard; });
        if (!target || target->id!=2) return 2;
        const auto delta=target->pos-scout.pos;
        const auto length=std::hypot(delta.x,delta.y);
        const float speed=std::min(types.Find(scout.type)->speed,length/dt);
        const auto desired=length>0 ? delta*(speed/length) : Vector2f{};
        velocity=florrbt::StepVelocityTowards(velocity,desired,16.f,dt);
        scout.pos+=velocity*dt;
        grid.UpdateTracked(&scout);
    }
    std::printf("Scout after 20 ticks: (%.2f, %.2f)\n",scout.pos.x,scout.pos.y);
    return std::abs(scout.pos.x-6.2f)<.001f && scout.pos.y==0 ? 0 : 3;
}
