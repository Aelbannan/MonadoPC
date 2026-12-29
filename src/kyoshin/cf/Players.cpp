// See Players.hpp.

#include <types.h>

#include "kyoshin/cf/Players.hpp"

#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CtrlPartner.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"

namespace cf {
namespace players {
namespace {

bool isPlayerSlot(int slot) {
    return slot == 0 || player_two::isSteering(CfGameManager::getPlayer(slot));
}

// MOVE_FATAL is only there for one frame.
bool isFalling(CfObjectActor* actor) {
    const CtrlPartner* partner = dynamic_cast<CtrlPartner*>(actor->getController());
    return actor->mTarget[0]->isFatal() || (partner != nullptr && partner->hasFallen());
}

} // namespace

bool isPlayer(const CfObject* object) {
    for (int i = 0; i < kMaxCount; i++) {
        if (object != nullptr && object == static_cast<CfObject*>(CfGameManager::getPlayer(i))) {
            return isPlayerSlot(i);
        }
    }
    return false;
}

bool isOther(const CfObject* object) {
    return isPlayer(object) && object != static_cast<CfObject*>(CfGameManager::getPlayer(0));
}

int getCount() {
    int count = 0;
    for (int i = 0; i < kMaxCount; i++) {
        count += isPlayerSlot(i);
    }
    return count;
}

CfObjectActor* get(int index) {
    const int slot = getSlot(index);
    return slot >= 0 ? static_cast<CfObjectActor*>(CfGameManager::getPlayer(slot)) : nullptr;
}

int getSlot(int index) {
    for (int i = 0; i < kMaxCount; i++) {
        if (isPlayerSlot(i) && index-- == 0) {
            return i;
        }
    }
    return -1;
}

CfObjectActor* findOther(CfObjectActor* actor, bool mayFall) {
    CfObjectActor* nearest = nullptr;
    f32 nearestDistance = 0.0f;
    for (int i = 0; i < getCount(); i++) {
        CfObjectActor* other = get(i);
        if (other == nullptr || other == actor || other->isDead() || other->mTarget[0] == nullptr ||
            (!mayFall && isFalling(other))) {
            continue;
        }
        const f32 distance = (*other->getPosVector() - *actor->getPosVector()).lenSq();
        if (nearest == nullptr || distance < nearestDistance) {
            nearest = other;
            nearestDistance = distance;
        }
    }
    return nearest;
}

int getPlaces(ml::CVec3 (&places)[kMaxCount]) {
    if (CfGameManager::getPlayer(0) == nullptr) {
        return 0;
    }
    const int count = getCount();
    for (int i = 0; i < count; i++) {
        places[i] = *get(i)->getPosVector();
    }
    return count;
}

} // namespace players
} // namespace cf
