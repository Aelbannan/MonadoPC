// See TownScripts.hpp.

#include <types.h>

#include "kyoshin/cf/TownScripts.hpp"

#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CfScript.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectColl.hpp"

extern u32 gmAreaScriptId;

namespace cf {
namespace town_scripts {
namespace {

// What the slots of CfScriptManager run for the others. town is 0 for a free one.
struct Entry {
    u32 town;
    bool isDay;
};
Entry sEntries[CfScriptManager::SLOT_COUNT];

int findSlot(u32 town) {
    for (int i = 0; i < CfScriptManager::SLOT_COUNT; i++) {
        if (town != 0 && sEntries[i].town == town) {
            return i;
        }
    }
    return -1;
}

int findFreeSlot() {
    for (int i = 0; i < CfScriptManager::SLOT_COUNT; i++) {
        if (CfScriptManager::isAreaSlot(i) && i != CfScriptManager::getAreaSlot() && sEntries[i].town == 0) {
            return i;
        }
    }
    return -1;
}

void stop(int slot) {
    const u32 town = sEntries[slot].town;
    CfScriptManager::clearSlot(slot);
    sEntries[slot].town = 0;
    ::getInstance()->removePeople(town);
}

CfObjectColl* findTownOf(CfObjectActor* player) {
    reslist<CfObject*>* areas = getAreaObjList();
    for (reslist<CfObject*>::iterator it = areas->begin(); player != nullptr && it != areas->end(); ++it) {
        CfObjectColl* area = static_cast<CfObjectColl*>(*it);
        if (!area->isPointKind() && area->mAreaType == CfObjectColl::AREA_TOWN && area->hitTest(player, nullptr, 0.0f)) {
            return area;
        }
    }
    return nullptr;
}

// The towns of the other players without that of the leader, each once.
int findTowns(CfObjectColl* (&towns)[players::kMaxCount]) {
    int count = 0;
    for (int i = 1; i < players::getPlaceCount(); i++) {
        CfObjectColl* town = findTownOf(players::get(i));
        bool isNew = town != nullptr && !(CfGameManager::isInTown() && town->mObjectId == gmAreaScriptId);
        for (int k = 0; k < count; k++) {
            isNew = isNew && towns[k] != town;
        }
        if (isNew) {
            towns[count++] = town;
        }
    }
    return count;
}

// Stops the scripts of towns that nobody else is in any more, or that are for the other half of the day.
void stopUnneeded(CfObjectColl* const* towns, int count) {
    for (int i = 0; i < CfScriptManager::SLOT_COUNT; i++) {
        bool isWanted = false;
        for (int k = 0; k < count; k++) {
            isWanted = isWanted || towns[k]->mObjectId == sEntries[i].town;
        }
        if (sEntries[i].town != 0 && (!isWanted || sEntries[i].isDay != CfGameManager::isDaytime())) {
            stop(i);
        }
    }
}

} // namespace

bool leave(u32 town, bool isDay) {
    CfObjectColl* towns[players::kMaxCount];
    stopUnneeded(towns, findTowns(towns)); // for a free slot
    const int freeSlot = findFreeSlot();
    if (isDay != CfGameManager::isDaytime() || freeSlot < 0) {
        return false;
    }
    for (int i = 1; i < players::getPlaceCount(); i++) {
        const CfObjectColl* other = findTownOf(players::get(i));
        if (other != nullptr && other->mObjectId == town) {
            sEntries[CfScriptManager::getAreaSlot()] = {town, isDay};
            CfScriptManager::setAreaSlot(freeSlot);
            return true;
        }
    }
    return false;
}

bool enter(u32 town, bool isDay) {
    const int slot = findSlot(town);
    if (slot < 0) {
        return false;
    }
    if (sEntries[slot].isDay != isDay) {
        stop(slot);
        return false;
    }
    // The leader's own one is free, as they are in no town at this moment
    sEntries[slot].town = 0;
    CfScriptManager::setAreaSlot(slot);
    return true;
}

bool isKept(u32 town) {
    return findSlot(town) >= 0;
}

void update() {
    CfObjectColl* towns[players::kMaxCount];
    const int count = findTowns(towns);
    const bool isDay = CfGameManager::isDaytime();

    stopUnneeded(towns, count);
    for (int k = 0; k < count; k++) {
        const int slot = isKept(towns[k]->mObjectId) ? -1 : findFreeSlot();
        if (slot >= 0) {
            sEntries[slot] = {towns[k]->mObjectId, isDay};
            CfScriptManager::startSlot(slot, towns[k]->mNames[isDay ? 0 : 1].c_str());
        }
    }
}

void clear() {
    for (int i = 0; i < CfScriptManager::SLOT_COUNT; i++) {
        if (sEntries[i].town != 0) {
            CfScriptManager::clearSlot(i);
            sEntries[i].town = 0;
        }
    }
}

u32 findTown(const void* script) {
    const int slot = CfScriptManager::findSlot(script);
    if (slot < 0) {
        return 0;
    }
    return slot == CfScriptManager::getAreaSlot() ? gmAreaScriptId : sEntries[slot].town;
}

} // namespace town_scripts
} // namespace cf
