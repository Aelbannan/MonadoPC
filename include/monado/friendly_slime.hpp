#pragma once

// The friendly slime of the arachnophobia mode, which is drawn in place of Arachnos and Antols: a drop of jelly on two
// short legs. SlimeMotion.hpp in monolib has how it moves.

#include <nw4r/g3d/res/g3d_resmdl.h>
#include <nw4r/math/math_types.h>

namespace monado {
namespace friendly_slime {

// The visibility and light at the model being drawn, computed from its CScnItemModelNw4r.
struct Surroundings {
    bool visible = true;    // false when hidden, culled, faded out, or in a bloom-only pass
    bool monochrome = false; // true when the replaced model has SCN_MODEL_MONOCHROME
    float opacity = 1.0f;   // below 1 while the enemy fades in or out
    float ambient[3] = {0.3f, 0.3f, 0.3f};
    float toLight[3] = {0.3f, 0.9f, 0.3f}; // in the world, towards the brightest light
    float light[3] = {0.5f, 0.5f, 0.5f};   // its color
};

// Short-lived handoff between CScnItemModelNw4r::ExecCallback_DRAW_OPA (TIMING_A) and the immediately
// following ScnMdl_G3DPROC_DRAW_OPA call. Secondary passes (shadows, mirrors, lamps) pass Surroundings directly.
void setPendingSurroundings(const Surroundings& surroundings);
Surroundings takePendingSurroundings();

// `owner` tells the enemies apart. `world` is the matrix of the model, `bones` those of its nodes, also in the world.
// `view` is the camera, or what a shadow map or a mirror looks through: the slime moves only once in each picture.
void draw(const void* owner, nw4r::g3d::ResMdl mdl, const nw4r::math::MTX34& world, const nw4r::math::MTX34* bones,
          u32 boneCount, const nw4r::math::MTX34& view, const Surroundings& surroundings);

// Releases per-enemy animation state when the owning model is destroyed.
void forget(const void* owner);

} // namespace friendly_slime
} // namespace monado
