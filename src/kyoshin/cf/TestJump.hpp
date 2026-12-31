#pragma once

#include <types.h>

#include "monolib/math/CVec3.hpp"

// PC version. Changes the map for tests (monado/test_rpc), the way the exits of the maps do. The game cannot do that
// at any time: scripts, events and talks go on for some frames with the objects of the old map.
namespace cf {
namespace test_jump {

enum class State {
    None,
    Waiting, // until nothing else goes on
    Jumping,
    Arrived
};

// The map is there with all its objects and the party, whatever goes on there.
bool isMapReady();
// What keeps the game from changing the map right now, for messages. Empty if nothing. Time Attack asks this, too.
const char* findObstacle();

// Takes the place of an earlier one that is still waiting. `yaw` is in degrees. `storyProgress` is the step of the
// story there, or -1 to keep it: it changes only when the map does, as the scripts of the old map do not know it.
void request(u32 mapId, u32 areaId, const ml::CVec3& pos, f32 yaw, int storyProgress);
// Only one that is still waiting: a change of the map that has begun goes on.
void cancel();
State getState();
// What the jump or the arrival waits for, for messages. Empty if nothing.
const char* getObstacle();

// Once a frame of the field, after its scripts.
void update();

} // namespace test_jump
} // namespace cf
