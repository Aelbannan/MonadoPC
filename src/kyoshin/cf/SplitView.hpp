#pragma once

#include <types.h>
#include "monolib/math/CVec3.hpp"

class CScnItemCamera;
struct CPad;

namespace cf {

class CfCam;
class CfObject;

// PC version: with the setting split_screen each of the two players has half of the screen, and the second one a
// camera of their own. It is off while a menu, a conversation or an event takes the whole screen.
namespace split_view {

// Decides for this frame whether the screen is split, and moves the camera of the second player.
void update();
// The scene or the characters go away.
void release();
// The camera no longer follows this object.
void forget(const CfObject* object);

// The camera that this object's controller turns and that its stick refers to: that of the second player for their
// character while the screen is split, otherwise that of the leader.
CfCam* getCamera(const CfObject* object);
CScnItemCamera* getSceneCamera(const CfObject* object);
bool isOwnCamera(const CfObject* object);

// While the camera of the second player is being updated: their controller, otherwise null.
CPad* getUpdatingPad();

// Whether a place is in the field of view of one of the players (CheckViewAngle60).
bool isInAnyView(const ml::CVec3& pos);
// The camera, or the closer one of both.
CScnItemCamera* getNearestCamera(const ml::CVec3& pos);
f32 getCameraDistance(const ml::CVec3& pos);
// The distance to the player who is closer: the second one counts only while the screen is split.
f32 getNearestDistanceSq(const ml::CVec3& pos);

} // namespace split_view
} // namespace cf
