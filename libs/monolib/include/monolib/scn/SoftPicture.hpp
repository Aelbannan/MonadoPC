#pragma once

#include "monolib/scn/DepthView.hpp"

// PC version. Parts of the picture get softer, for soft_far_grass and background_blur. Only a host does that.
namespace ml {

// Before all other effects of a scene, with the plants marked (see PlantMarks.hpp).
inline void (*gpHostSoftenFarGrass)(const DepthView& view) = nullptr;

// Of all that is drawn so far. What is closer than `sharpEnd` stays as it is. `strength` is from 0 to 1.
inline void (*gpHostBlurBackground)(const DepthView& view, f32 sharpEnd, f32 strength) = nullptr;

} // namespace ml
