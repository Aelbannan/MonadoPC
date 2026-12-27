#pragma once

#include <types.h>

// PC version. How far away the objects of the maps are drawn, by the setting map_distance.
namespace ml {

// How much of the memory for drawing the last frame has used, from 0 to 1. Only of a host, null without a limit.
inline f32 (*gpHostGetDrawBufferShare)() = nullptr;

// The factor for the next frame, on the way from `scale` to `wanted`. Less when the memory runs low: the host cannot
// draw a frame that needs more.
inline f32 moveMapDistance(f32 scale, f32 wanted, f32 share) {
    if (share > 0.7f) {
        scale *= 0.9f;
    } else if (share < 0.5f) {
        scale += 0.05f;
    }
    return scale > wanted ? wanted : scale < 1.0f ? 1.0f : scale;
}

} // namespace ml
