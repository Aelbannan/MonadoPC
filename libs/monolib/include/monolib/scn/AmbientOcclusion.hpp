#pragma once

#include "monolib/scn/DepthView.hpp"

// Darkens what is drawn so far where surfaces are close to each other: corners, creases and the ground under things.
// Only a host does that, from its depth buffer; the Wii version has nothing like it.
namespace ml {

typedef void (*DrawAmbientOcclusionFn)(const DepthView& view);

// Set by the host's GX. It decides by the settings whether there is anything to do.
inline DrawAmbientOcclusionFn gpHostDrawAmbientOcclusion = nullptr;

} // namespace ml
