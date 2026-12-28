#pragma once

// The way of the sun and the moon over the sky, for the setting moving_sun. The Wii's light only changes its color. PC
// version.

#include "monolib/scn/CharacterShadowsMath.hpp"

namespace moving_sun {

using character_shadows::Vector;

constexpr f32 HALF_TURN = 3.14159265f; // in radians
constexpr f32 LOWEST = 18.0f * HALF_TURN / 180.0f; // over the horizon. Shadows are three times as long as things are high then
constexpr f32 SUNRISE = 5.0f, SUNSET = 19.5f; // o'clock. The moon has the time between them
constexpr f32 FADE = 1.0f / 3.0f;             // hours in which the light comes and goes
constexpr s32 STEP = 10;                      // seconds of the game, six of these in a real second

struct Position {
    Vector toLight; // normalized
    f32 share;      // of its light, next to nothing where the sun and the moon change places
};

// Where a light of the map is at that second of the day. `own` is its direction on the Wii, which it has in the middle of
// its way. It comes from the east (x) and goes to the west by the north (-z) for most maps. All that depends on the time
// is in here, so a stopped clock stops it too.
inline Position getPosition(const Vector& own, s32 second) {
    const f32 hour = (f32)(second / STEP * STEP) / 3600.0f;
    const bool isDay = hour >= SUNRISE && hour < SUNSET;
    const f32 length = isDay ? SUNSET - SUNRISE : 24.0f - (SUNSET - SUNRISE);
    const f32 since = isDay ? hour - SUNRISE : hour >= SUNSET ? hour - SUNSET : hour + 24.0f - SUNSET;
    const f32 turn = HALF_TURN * (0.5f - since / length); // half a circle

    const Vector middle = character_shadows::normalize(own);
    const f32 flat = std::sqrt(middle.x * middle.x + middle.z * middle.z);
    const f32 angle = (flat > 0.01f ? std::atan2(middle.z, middle.x) : -0.75f * HALF_TURN) + turn;
    const f32 highest = std::atan2(middle.y, flat);
    const f32 height = highest > LOWEST ? LOWEST + (highest - LOWEST) * std::cos(turn) : highest;

    const f32 t = std::clamp(std::min(since, length - since) / FADE, 0.0f, 1.0f);
    return {{std::cos(height) * std::cos(angle), std::sin(height), std::cos(height) * std::sin(angle)},
            std::max(t * t * (3.0f - 2.0f * t), 0.001f)}; // never 0, or there would be no light to cast a shadow
}

} // namespace moving_sun
