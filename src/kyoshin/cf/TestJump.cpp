// See TestJump.hpp.

#include "kyoshin/cf/TestJump.hpp"

#include "kyoshin/cf/CTaskREvent.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"

namespace cf {
namespace test_jump {
namespace {

// So long must nothing else have gone on, in frames of the game. Some of it only shows after a few.
const int kQuietFrames = 30;

State sState = State::None;
u32 sMapId;
u32 sAreaId;
ml::CVec3 sPos;
f32 sYaw;
int sStoryProgress;
int sQuietFrames = 0;

} // namespace

bool isMapReady() {
    const u32 ready = GAME_FLAG_FIELD_READY | GAME_FLAG_MAP_SET_UP | GAME_FLAG_MAP_OBJ_LOADED |
                      GAME_FLAG_INITIALIZED | GAME_FLAG_MAP_ENTERED;
    // The flags are there before all commands that load the map are done. A jump would take away files that these
    // still wait for, and they would hold up the jump forever
    return (gmGameFlags & GAME_FLAG_MAP_JUMP) == 0 && (gmGameFlags & ready) == ready && !CfGameManager::hasSceneCommands() &&
           CfGameManager::getPlayer(0) != nullptr;
}

const char* findObstacle() {
    const u32 flags = gmGameFlags;
    if ((flags & GAME_FLAG_MAP_JUMP) != 0) {
        return "a map change";
    }
    if (!isMapReady()) {
        return "the map to load";
    }
    if ((flags & (GAME_MASK_TALK | GAME_FLAG_VOICE_EVENT)) != 0) {
        return "a talk";
    }
    if ((flags & (GAME_MASK_BUSY | GAME_MASK_REALTIME_EVENT | GAME_MASK_EVENT_SCENE | GAME_FLAG_EVENT |
                  GAME_FLAG_EVENT_QUIT)) != 0 ||
        !CTaskREvent::isFullyIdle()) {
        return "an event";
    }
    if ((flags & GAME_FLAG_GAME_OVER) != 0 || CfGameManager::isInBattle()) {
        return "a battle";
    }
    if (CfGameManager::isSceneStopped()) {
        return "a menu";
    }
    return "";
}

void request(u32 mapId, u32 areaId, const ml::CVec3& pos, f32 yaw, int storyProgress) {
    sMapId = mapId;
    sAreaId = areaId;
    sPos = pos;
    sYaw = yaw;
    sStoryProgress = storyProgress;
    sQuietFrames = 0;
    sState = State::Waiting;
}

void cancel() {
    if (sState == State::Waiting) {
        sState = State::None;
    }
}

State getState() { return sState; }

const char* getObstacle() {
    const char* obstacle = findObstacle();
    if (obstacle[0] == '\0' && sState == State::Jumping && gmMapId != sMapId) {
        return "the map, as the game went to another one"; // a script of the new map can do that
    }
    return obstacle;
}

void update() {
    if (sState != State::Waiting && sState != State::Jumping) {
        return;
    }
    sQuietFrames = getObstacle()[0] == '\0' ? sQuietFrames + 1 : 0;
    if (sQuietFrames < kQuietFrames) {
        return;
    }
    sQuietFrames = 0;
    if (sState == State::Waiting) {
        sState = State::Jumping;
        if (sStoryProgress >= 0) {
            CfGameManager::setStoryProgress(sStoryProgress, true);
        }
        CfGameManager::jumpMapFromField(sMapId, sAreaId, &sPos, nullptr, sYaw);
    } else {
        sState = State::Arrived;
    }
}

} // namespace test_jump
} // namespace cf
