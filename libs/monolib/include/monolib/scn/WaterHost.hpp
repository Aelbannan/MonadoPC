#pragma once

#include "monado/water_view.hpp"
#include "monolib/scn/DepthView.hpp"

// The surface of lakes and seas. Only a host has it: it needs a copy of the picture.
namespace ml {

// Draws triangles, three points for each, over what is drawn so far, each kind of water after the ones before it.
// Changes nothing of GX. False if it cannot. Null for a host without it.
inline bool (*gpHostDrawWater)(const DepthView& picture, const monado::WaterView* kinds, u32 kindCount,
                               const monado::WaterPoint* points, u32 count, u64 pointsRevision) = nullptr;

// What is drawn between these goes into the mirrored picture for the next gpHostDrawWater, instead of what is only in the
// picture itself. Without fog. If the first returns false the second must not be called. The caller sets everything of
// GX afterwards that it needs. Null for a host without it.
inline bool (*gpHostBeginMirror)(const DepthView& picture, const monado::WaterMirror& mirror) = nullptr;
inline void (*gpHostEndMirror)() = nullptr;

// Draws the mist where the waterfalls of the last gpHostDrawWater land. Only once the falls are drawn: they are
// transparent and would cover it.
inline void (*gpHostDrawMist)() = nullptr;

// Drops the mirrored picture if no gpHostDrawWater has taken it. It is only good for the view it was drawn for.
inline void (*gpHostForgetWaterPicture)() = nullptr;

} // namespace ml
