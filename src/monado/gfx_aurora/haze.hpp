#pragma once

// The haze of painted_distance, for the shaders of what is drawn with it: the scenery and the water.

#include "../../../include/monado/config.hpp"
#include "../../../include/monado/distance_fog.hpp"

#include <algorithm>

namespace monado {
namespace host {

// As in the shader. All 0 for no haze.
struct HazeUniforms {
    float color[3];
    float most; // how much of it there is at most, 0 to 1
    float nearness; // 1 at haze_distance = 100, 2 at 50
    float padding[3];
};
static_assert(sizeof(HazeUniforms) == 32);

inline HazeUniforms getHaze(const DistanceFog& fog) {
    constexpr float MOST = 0.5f; // so that the farthest cliffs keep their shape
    constexpr float GRAY = 0.4f; // how much of its color the fog loses: the game hardly shows any of it, so it is a strong one
    // Of the fog. At night there is little haze, which would only make the scenery murky
    constexpr float DARK = 0.05f, BRIGHT = 0.3f;

    const float brightness = 0.299f * fog.color[0] + 0.587f * fog.color[1] + 0.114f * fog.color[2];
    const float day = std::clamp((brightness - DARK) / (BRIGHT - DARK), 0.0f, 1.0f);
    HazeUniforms haze = {};
    for (int i = 0; i < 3; i++) {
        haze.color[i] = fog.color[i] + GRAY * (brightness - fog.color[i]);
    }
    haze.most = MOST * static_cast<float>(config::getPaintedDistance()) / 100.0f * day * day * (3.0f - 2.0f * day);
    haze.nearness = 100.0f / static_cast<float>(config::getHazeDistance());
    return haze;
}

// Goes before the shader that uses it.
inline constexpr const char* kHazeShader = R"(
struct Haze {
    color: vec3f,
    most: f32,
    nearness: f32,
}

fn getHaze(haze: Haze, distance: f32) -> f32 {
    // In the units of the game, about a meter each
    const START = 45.0;
    const LENGTH = 180.0; // from there to where 63% of the haze is reached
    return haze.most * (1.0 - exp(-max(distance * haze.nearness - START, 0.0) / LENGTH));
}

// How much to add for `wanted` where the picture already has `present`.
fn getMissing(wanted: f32, present: f32) -> f32 {
    return max(wanted - present, 0.0) / max(1.0 - present, 0.001);
}

// How much of the game's own fog there is, as GX computes it. `kind` is a GXFogType.
fn getFogBetween(distance: f32, start: f32, end: f32, kind: u32) -> f32 {
    let f = clamp((distance - start) / max(end - start, 1e-3), 0.0, 1.0);
    switch (kind & 7u) {
        case 2u: { return f; }
        case 4u: { return 1.0 - exp2(-8.0 * f); }
        case 5u: { return 1.0 - exp2(-8.0 * f * f); }
        case 6u: { return exp2(-8.0 * (1.0 - f)); }
        case 7u: { return exp2(-8.0 * (1.0 - f) * (1.0 - f)); }
        default: { return 0.0; }
    }
}
)";

} // namespace host
} // namespace monado
