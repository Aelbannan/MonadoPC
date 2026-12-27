#pragma once

#include <types.h>

namespace ml {

// The view that the depth buffer was drawn with.
struct DepthView {
    f32 scaleX, scaleY;           // [0][0] and [1][1] of its perspective projection
    f32 depthScale, depthOffset;  // [2][2] and [2][3]
    f32 x, y, width, height;      // of the viewport, in the frame buffer of the game
};

} // namespace ml
