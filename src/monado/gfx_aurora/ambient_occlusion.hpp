#pragma once

// Screen-space ambient occlusion, from nothing but the depth buffer. Only for the files that see
// Aurora's headers, but for NormalizedView.

#include <cstdint>

namespace monado {
namespace ambient_occlusion {

// The view that the depth buffer was drawn with. Unlike in ml::DepthView, the viewport is in fractions.
struct NormalizedView {
    float scaleX, scaleY;          // [0][0] and [1][1] of its GX perspective projection
    float depthScale, depthOffset; // [2][2] and [2][3]
    float x, y, width, height;     // of the viewport, from 0 to 1 of the frame buffer
};

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// Darkens what the current pass has drawn so far. Nothing happens while the setting is 0.
void draw(const NormalizedView& view);

} // namespace ambient_occlusion
} // namespace monado
