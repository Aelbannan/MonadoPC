#pragma once

#include "monado/distance_fog.hpp"
#include "monolib/scn/DepthView.hpp"

// Haze over the scenery far away, in the color of the game's fog, for painted_distance. Only a host draws it, from its
// depth buffer; the Wii version has nothing like it.
namespace ml {

typedef void (*DrawPaintedDistanceFn)(const DepthView& view, const monado::DistanceFog& fog);

// Set by the host's GX.
inline DrawPaintedDistanceFn gpHostDrawPaintedDistance = nullptr;

} // namespace ml
