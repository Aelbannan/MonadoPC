#pragma once

// PC version. Moves the camera and the models of a scene to where they are in a picture between two
// updates: on from the last update, or back towards the one before. The game must never see that, so it
// only lasts while the scene is drawn.

#include <types.h>
#include <nw4r/math.h>
#include "monolib/math/CVec3.hpp"
#include <vector>

class CScn;

// What a model looked like in the last two updates
struct ModelMotion {
    struct Bone {
        u32 matrix;
        s32 parent; // its matrix, or -1
    };
    std::vector<Bone> bones; // parents first
    std::vector<nw4r::math::MTX34> previous;
    std::vector<nw4r::math::MTX34> current;
    u32 update = 0;     // that `current` is from
    f32 speed = 0.0f;   // what it moved in the last update
    bool isValid = false; // `previous` is from the update before, and it did not jump since then
    bool isShifted = false;
    bool isEffect = false; // of an effect, which can grow
};

namespace display_motion {

// Whether something moved by `step` in one update after `lastStep` in the one before was put elsewhere
// instead of moving there. In the units of the game.
inline bool isJump(f32 step, f32 lastStep) { return step > 0.75f + 3.0f * lastStep; }

// How far apart the places of two matrices are.
f32 getStep(const nw4r::math::MTX34& a, const nw4r::math::MTX34& b);

// Moves and turns something on by gShift. shiftResized also goes on with a change of its size.
void shiftRigid(nw4r::math::MTX34& out, const nw4r::math::MTX34& current, const nw4r::math::MTX34& previous);
void shiftResized(nw4r::math::MTX34& out, const nw4r::math::MTX34& current, const nw4r::math::MTX34& previous);

// Both around everything that draws the scene. In a split screen the cameras are left alone.
void begin(CScn* scene, bool isSplit);
void end(CScn* scene);
// Around each half of a split screen, for the current camera.
void beginCamera(CScn* scene);
void endCamera();
// Whether something is moved on now: not across a cut, and never outside of the drawing.
bool isActive();

// While this lives the camera is where the game has it, for menus that place something for one half: that is moved on
// afterwards, see kyoshin/MarkerMotion.hpp.
class CameraAtUpdate {
public:
    CameraAtUpdate();
    ~CameraAtUpdate();
    CameraAtUpdate(const CameraAtUpdate&) = delete;
    CameraAtUpdate& operator=(const CameraAtUpdate&) = delete;
};

// How far something at `place`, which was at `previous` in the update before, is moved on the screen by all
// of this. False while nothing is, or it is not in view.
bool getScreenStep(ml::CVec3& step, const ml::CVec3& place, const ml::CVec3& previous);

} // namespace display_motion
