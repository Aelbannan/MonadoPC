#pragma once

// The friendly slime of the arachnophobia mode, which is drawn in place of Arachnos and Antols: a drop of jelly on two
// short legs. Its model is assets/arachnophobia/friendly_slime.brres; SlimeMotion.hpp in monolib has how it moves.

#include <nw4r/g3d/res/g3d_resmdl.h>
#include <nw4r/math/math_types.h>

namespace monado {
namespace friendly_slime {

// The visibility and light at the model that it stands for, see getSlimeSurroundings() in CScnItemModelNw4r.hpp.
struct Surroundings {
    bool visible = true;     // false when hidden, culled or faded out
    bool monochrome = false; // true when the replaced model has SCN_MODEL_MONOCHROME
    float opacity = 1.0f;    // below 1 while the enemy fades in or out
    float ambient[3] = {0.3f, 0.3f, 0.3f};
    float light[3] = {0.5f, 0.5f, 0.5f}; // the color of the brightest light
};

enum class Pass {
    COLOR,
    DEPTH, // for shadow maps, and below something half transparent: without what is only painted on
};

// `owner` tells the enemies apart. `world` is the matrix of the model, `bones` those of its nodes, also in the world.
// `view` is the camera, or what a shadow map or a mirror looks through: the slime moves only once in each picture. The
// lights and the fog are those that are loaded. False if there is nothing to draw.
bool draw(const void* owner, nw4r::g3d::ResMdl mdl, const nw4r::math::MTX34& world, const nw4r::math::MTX34* bones,
          u32 boneCount, const nw4r::math::MTX34& view, const Surroundings& surroundings, Pass pass);

// Releases per-enemy animation state when the owning model is destroyed.
void forget(const void* owner);

} // namespace friendly_slime
} // namespace monado
