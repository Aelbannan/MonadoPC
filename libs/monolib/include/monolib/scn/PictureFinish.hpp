#pragma once

#include <types.h>

namespace ml {

// Glow, colors and sharpening of what is drawn so far, in a rectangle of the frame buffer of the game. Only of a host,
// null without one. It decides by the settings whether there is anything to do.
inline void (*gpHostFinishPicture)(f32 x, f32 y, f32 width, f32 height) = nullptr;

} // namespace ml
