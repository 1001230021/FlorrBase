#pragma once

#include <optional>

// Empty fields follow the live game_config values, including startup cfg commands.
// Stored once per behavior in the prototype, never copied into individual petals.
struct SOrbitPetalParams
{
    std::optional<float> damage, health, reload, radius, mass;
};

struct SHeavyPetalParams
{
    SOrbitPetalParams stats;
    std::optional<float> mass_multiplier, rotation_speed;
};
