#pragma once
#include <cstdint>
#include <random>

// Stable stream tags keep unrelated draws independent. Construction order and
// world IDs are not part of a seeded scenario's input.
struct SWorldRng
{
    SWorldRng() : SWorldRng(std::random_device{}()) {}
    explicit SWorldRng(std::uint32_t seed)
        : respawn(seed ^ 0x5253504eu), transfer(seed ^ 0x57415250u), zone(seed ^ 0x5a4f4e45u) {}

    std::mt19937 respawn;
    std::mt19937 transfer;
    std::mt19937 zone;
};
