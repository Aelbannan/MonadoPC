#pragma once

#include <types.h>

#include <revolution/GX.h>

namespace ml {
struct CMat34;
}

// PC version: a glowing portal, for the way to the next floor of the procedural cave and for Time Attack.
namespace cf {
namespace portal {

struct Colors {
    GXColor glow, line; // the light, and the brighter lines and sparks in it. Their alpha is how strong they are
};
constexpr Colors BLUE = {{40, 150, 255, 150}, {150, 235, 255, 230}};
constexpr Colors RED = {{255, 60, 30, 150}, {255, 175, 120, 230}};

// Vertices with a color each and no texture
void setupVertexColors();
// The matrix of the camera is loaded, and `camera` is its place in the world. `time` in seconds moves the portal, and
// `strength` from 0 to 1 lets it appear. Leaves the blending and the depth as for solid things.
void draw(f32 x, f32 y, f32 z, f32 time, f32 strength, const Colors& colors, const ml::CMat34& camera);

} // namespace portal
} // namespace cf
