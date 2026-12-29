#pragma once

#include "monado/distance_fog.hpp"
#include "monolib/scn/DepthView.hpp"

// Haze over the scenery far away, in the color of the game's fog, for painted_distance. Only a host draws it, from its
// depth buffer; the Wii version has nothing like it.
class CScn;

namespace ml {

typedef void (*DrawPaintedDistanceFn)(const DepthView& view, const monado::DistanceFog& fog);

// Set by the host's GX.
inline DrawPaintedDistanceFn gpHostDrawPaintedDistance = nullptr;

// The fog that the haze of the scene being drawn is made of: that outdoors, which follows the map, the weather and the
// time of day. Null where there is no haze.
const monado::DistanceFog* getHazeFog(CScn* scene);

} // namespace ml
