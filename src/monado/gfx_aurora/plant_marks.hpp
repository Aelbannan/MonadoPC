#pragma once

// The alpha of the frame buffer as marks of the plants, for ambient occlusion, shadows, and the light of the lamps.
// See monolib/scn/PlantMarks.hpp.

namespace monado {
namespace plant_marks {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// Sets the alpha of the whole frame buffer to 0.
void clear();

} // namespace plant_marks
} // namespace monado
