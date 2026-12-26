#pragma once
#include "math_types.h"
#include <algorithm>
#include <cmath>

namespace florrbt
{
// Velocities are in world units/second. The Motion phase consumes the average
// velocity of a fixed step, so the previous average decays by exactly q.
inline float ImpulseRetention(float dt)
{
    return dt == .05f ? .66924265f : std::pow(.992f, dt * 1000.f);
}

inline Vector2f OrbitStepVelocity(Vector2f delta, Vector2f previous, float dt, float gain = 1.f)
{
    if (!(dt > 0.f)) return previous;
    const float q = ImpulseRetention(dt);
    const float d2 = delta.x * delta.x + delta.y * delta.y;
    if (d2 <= 1.e-8f) return previous * q;
    const float distance = std::sqrt(d2);
    const float force = 7000.f * std::clamp(d2 / 900.f, .01f, 5.f) * std::max(0.f, gain);
    // Limit the driven component for slow servers without deleting inertia.
    const float speed = std::min(force * .125f * (1.f - q), distance / dt);
    return previous * q + delta * (speed / distance);
}

inline float OrbitCaptureRange(float radius, float bonus)
{
    return std::max(0.f, 27.f * std::sqrt(std::max(0.f, radius) / 40.f) + bonus);
}

inline Vector2f ConsumeImpulse(Vector2f& velocity, float dt)
{
    if (dt <= 0.f) return {};
    const float q = ImpulseRetention(dt);
    const auto displacement = velocity * (.125f * (1.f - q));
    velocity *= q;
    if (std::abs(velocity.x) < .01f && std::abs(velocity.y) < .01f) velocity = {};
    return displacement;
}
}
