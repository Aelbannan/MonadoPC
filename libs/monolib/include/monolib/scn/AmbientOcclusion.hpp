#pragma once

#include "monolib/scn/DepthView.hpp"

// Darkens what is drawn so far where surfaces are close to each other: corners, creases and the ground under things.
// Only a host does that, from its depth buffer; the Wii version has nothing like it.
namespace ml {

typedef void (*DrawAmbientOcclusionFn)(const DepthView& view);

// Set by the host's GX. It decides by the settings whether there is anything to do.
inline DrawAmbientOcclusionFn gpHostDrawAmbientOcclusion = nullptr;

// The glow around the lines of energy on Mechon with a face, after all shadows and before anything transparent. The same as
// above.
typedef void (*DrawEnergyLinesFn)(const DepthView& view);
inline DrawEnergyLinesFn gpHostDrawEnergyLines = nullptr;

} // namespace ml
