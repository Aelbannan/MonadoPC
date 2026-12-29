#pragma once

#include <types.h>
#include "monolib/math/CVec3.hpp"

class CScnItemCamera;
struct CPad;

namespace cf {

class CfCam;
class CfObject;
class CfObjectMove;

// PC version: with a second player (PlayerTwo.hpp) each of the two has half of the screen, and the second one a
// camera of their own. It is off while a menu or an event takes the whole screen.
namespace split_view {

// Decides for this frame whether the screen is split, and moves the camera of the second player.
void update();
// The scene or the characters go away.
void release();
// The half of the player who talks to somebody or is in a shop, while the other half goes on showing the world. -1: nobody
// is, or it takes the whole screen.
int getTalkHalf();
// Something else than a talk fills the screen.
bool isTaken();
// The camera no longer follows this object.
void forget(const CfObject* object);

// The camera that this object's controller turns and that its stick refers to: that of the second player for their
// character while the screen is split, otherwise that of the leader.
CfCam* getCamera(const CfObject* object);
CScnItemCamera* getSceneCamera(const CfObject* object);
bool isOwnCamera(const CfObject* object);

// Around the calls that move the camera of a chain attack or a vision (createCamera and the like in CfGameManager). They
// go to the camera of the leader, or while that one is left alone (Fights.hpp) to that of the second player, if the
// second half shows it. isShown: whether there is such a camera, otherwise no call must be made.
class ShotScope {
public:
    ShotScope();
    ~ShotScope();
    ShotScope(const ShotScope&) = delete;
    ShotScope& operator=(const ShotScope&) = delete;

    bool isShown() const { return mIsShown; }

private:
    bool mIsSecond;
    bool mIsShown;
};

// The place in the party of the player whose camera the calls of CfGameManager move now: 1 in such a scope for the
// second player, otherwise 0.
int getCameraSlot();
// The scene camera that belongs to it.
CScnItemCamera* getShotCamera();
// Whether the shot in the second half is so close to this object that it has to become transparent.
bool isCloseToSecondShot(CfObjectMove* object);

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
