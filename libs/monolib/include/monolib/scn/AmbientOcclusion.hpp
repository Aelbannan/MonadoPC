#pragma once

#include <types.h>

// Darkens what is drawn so far where surfaces are close to each other: corners, creases and the ground under things.
// Only a host does that, from its depth buffer; the Wii version has nothing like it.
namespace ml {

// The view that the depth buffer was drawn with.
struct DepthView {
    f32 scaleX, scaleY;           // [0][0] and [1][1] of its perspective projection
    f32 depthScale, depthOffset;  // [2][2] and [2][3]
    f32 x, y, width, height;      // of the viewport, in the frame buffer of the game
};

typedef void (*DrawAmbientOcclusionFn)(const DepthView& view);

// Set by the host's GX. It decides by the settings whether there is anything to do.
inline DrawAmbientOcclusionFn gpHostDrawAmbientOcclusion = nullptr;

} // namespace ml
