#pragma once
#include "../Game/entities/mob.h"
#include "../Game/entities/petals/petal.h"
#include "../Game/entities/petals/petal_registry.h"
#include "../HotReload/snapshot_archive.h"
#include <iostream>

// Offline inspection of frozen C++ prototypes. Never instantiate a world or
// execute behavior callbacks just to discover an identity.
inline int PrintContentManifest()
{
    std::string error;
    if (!RegisterPetals(error) || !RegisterMobs(error))
    {
        std::cerr << error << '\n';
        return 1;
    }
    auto rows = MakeJsonArray();
    auto append = [&](const char* kind, int id, std::string_view name, int visual, const std::string* reserved) {
        return json_array_append_new(rows.get(), json_pack("{s:s,s:i,s:s,s:i,s:s}",
            "kind", kind, "id", id, "name", std::string(name).c_str(), "visual", visual,
            "reserved", reserved ? reserved->c_str() : "")) == 0;
    };
    for (int id = 1; id < kPetalIdCapacity; ++id)
    {
        const auto type = static_cast<EPetalType>(id);
        const auto* proto = FindPetalPrototype(type);
        const auto* reason = GetPetalRegistry().UnsupportedReason(type);
        if (!IsKnownPetalTypeId(id) && !proto && !reason) continue;
        if (!IsKnownPetalTypeId(id) || (!proto && !reason) ||
            (proto && (proto->m_type != type || !proto->m_factory || !proto->m_p_behavior ||
                       proto->m_name != GetPetalTypeName(type))) ||
            !append("petal", id, GetPetalTypeName(type), id, reason))
        {
            std::cerr << "Invalid petal registration " << id << '\n';
            return 1;
        }
    }
    for (int id = 1; id < kMobIdCapacity; ++id)
    {
        const auto type = static_cast<EMobType>(id);
        const auto* proto = FindMobPrototype(type);
        const auto* reason = GetMobRegistry().UnsupportedReason(type);
        if (!IsKnownMobTypeId(id) && !proto && !reason) continue;
        const bool proxy = IsModMobTypeId(id);
        const int visual = proxy && proto ? static_cast<int>(proto->m_visual_proxy_type) : id;
        if (!IsKnownMobTypeId(id) || (!proto && !reason) ||
            (proto && (!proto->m_factory || proto->m_type != type || proto->m_name != GetMobTypeName(type))) ||
            (proxy && (!FindMobPrototype(static_cast<EMobType>(visual)) || IsModMobTypeId(visual))) ||
            !append("mob", id, GetMobTypeName(type), visual, reason))
        {
            std::cerr << "Invalid mob registration " << id << '\n';
            return 1;
        }
    }
    if (json_dumpf(rows.get(), stdout, JSON_COMPACT) != 0) return 1;
    std::cout << '\n';
    return 0;
}
