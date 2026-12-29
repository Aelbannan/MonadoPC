#pragma once

// What metal surfaces reflect of the picture. Only for the files that see Aurora's headers.

#include <aurora/gfx.hpp>

#include "normalized_view.hpp"

namespace monado {
namespace metal_reflections {

void start();
void shutdown();

// `scene` needs the colors, the depth and the normals, where the shaders of the scenery have marked what is of metal.
// `withScenery` is for the scenery. Models reflect their surroundings, see monolib/scn/Surroundings.hpp.
void draw(const host::NormalizedView& picture, const aurora::gfx::ResolvedTargets& scene, bool withScenery);

bool beginSurroundings(int side, bool isNew);
void endSurroundings();
void showSurroundings(const float (*toWorld)[3]);
bool hasSurroundings();

} // namespace metal_reflections
} // namespace monado
