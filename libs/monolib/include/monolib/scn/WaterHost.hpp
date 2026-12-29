#pragma once

#include "monado/water_view.hpp"
#include "monolib/scn/DepthView.hpp"

// The surface of lakes and seas. Only a host has it: it needs a copy of the picture.
namespace ml {

// Draws triangles, three points for each, over what is drawn so far, each kind of water after the ones before it.
// Changes nothing of GX. False if it cannot. Null for a host without it.
inline bool (*gpHostDrawWater)(const DepthView& picture, const monado::WaterView* kinds, u32 kindCount,
                               const monado::WaterPoint* points, u32 count) = nullptr;

// What is drawn between these goes into the mirrored picture for the next gpHostDrawWater, instead of what is only in the
// picture itself. Without fog. If the first returns false the second must not be called. The caller sets everything of
// GX afterwards that it needs. Null for a host without it.
inline bool (*gpHostBeginMirror)(const DepthView& picture, const monado::WaterMirror& mirror) = nullptr;
inline void (*gpHostEndMirror)() = nullptr;

// The same for the water of the game itself, on black: the next gpHostDrawWater takes the sparkle from it.
inline bool (*gpHostBeginOriginalWater)(const DepthView& picture) = nullptr;
inline void (*gpHostEndOriginalWater)() = nullptr;

// Draws the mist where the waterfalls of the last gpHostDrawWater land. Only once the falls are drawn: they are
// transparent and would cover it.
inline void (*gpHostDrawMist)() = nullptr;

// Drops the pictures above that no gpHostDrawWater has taken. They are only good for the view they were drawn for.
inline void (*gpHostForgetWaterPictures)() = nullptr;

} // namespace ml
