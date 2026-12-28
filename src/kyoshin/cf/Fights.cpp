// See Fights.hpp.

#include <types.h>
#include <algorithm>
#include <iterator>

#include "kyoshin/cf/Fights.hpp"

#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"
#include "monado/config.hpp"

namespace cf {
namespace fights {
namespace {

// In meters
constexpr f32 kHelpRange = 40.0f;     // to a player who fights, for a member to begin to help
constexpr f32 kKeepHelpRange = 55.0f; // and to go on
constexpr f32 kNearEnemyRange = 20.0f; // an enemy this close to somebody who fights is one of theirs
constexpr f32 kReach = 40.0f;         // for heals and the like, and for enemies that look for somebody

constexpr int kNobody = -1;

constexpr int kHiddenFrames = 30; // after a talk, for the enemies to fade in
int s_hiddenFrames = 0;

constexpr int kShownFrames = 90; // the display stays so long after a fight, with what it has brought
// By the number of the player. What is left of the display when nobody fights any more stays where it was.
int s_shownFrames[players::kMaxCount] = {};
constexpr int kRestFrames = 420; // then it is gone, and what a fall or a quest shows later is for all halves
int s_restFrames = 0;
bool s_isShown[players::kMaxCount] = {true, true, true};

// By the place in the party
int s_helped[players::kMaxCount] = {kNobody, kNobody, kNobody}; // the place of the player that a member helps
bool s_isResetDue[players::kMaxCount] = {}; // left the battle, but its statuses are still those of the fight
bool s_hasStolen[players::kMaxCount] = {};  // by the place of the player whose side it was

CfObjectActor* getMember(int slot) { return static_cast<CfObjectActor*>(CfGameManager::getPlayer(slot)); }

int findSlot(const CfObjectActor* member) {
    for (int i = 0; i < players::kMaxCount; i++) {
        if (member != nullptr && getMember(i) == member) {
            return i;
        }
    }
    return kNobody;
}

bool isPlayer(const CfObjectActor* actor) { return players::isPlayer(actor); }

f32 getDistanceSq(const CfObjectActor* a, const CfObjectActor* b) {
    return (*const_cast<CfObjectActor*>(a)->getPosVector() - *const_cast<CfObjectActor*>(b)->getPosVector()).lenSq();
}

bool isWithin(const CfObjectActor* a, const CfObjectActor* b, f32 range) {
    return getDistanceSq(a, b) <= range * range;
}

// The chain attack that runs, while somebody goes on beside it
bool s_isApart = false;
u32 s_apartIds[players::kMaxCount] = {}; // members
u32 s_chainTargetId = 0;
ml::CVec3 s_chainPlaces[2]; // of the one who has begun it and of the target

u32 s_chainHalves = ~0u;

bool isIdApart(u32 id) {
    return id != 0 && std::find(std::begin(s_apartIds), std::end(s_apartIds), id) != std::end(s_apartIds);
}

// Whose fight a member takes part in: that of its leader, but one that helps nobody and is far from everybody is alone.
const CfObjectActor* getSide(const CfObjectActor* member) {
    const CfObjectActor* leader = getLeader(member);
    return leader == nullptr || canHelp(member) || isWithin(member, leader, kHelpRange) ? leader : member;
}

// Whether the enemy is after somebody of this side, or somebody of it who fights is after the enemy. The target of
// `ignored` does not count.
bool isInvolved(CfObjectActor* enemy, const CfObjectActor* side, const CfObjectActor* ignored = nullptr) {
    for (int i = 0; i < players::kMaxCount; i++) {
        CfObjectActor* member = getMember(i);
        if (member == nullptr || getSide(member) != side) {
            continue;
        }
        const u32 id = member->getObjectId();
        if (enemy->getTargetId() == id || enemy->findMostHated() == id ||
            (member != ignored && member->getTargetId() == enemy->getObjectId() &&
             CBattleManager::getInstance()->isBattleMember(member))) {
            return true;
        }
    }
    return false;
}

// `fightsAlready`: then the enemies nearby count too.
bool isOwnEnemy(CfObjectActor* enemy, const CfObjectActor* member, bool fightsAlready,
                const CfObjectActor* ignored = nullptr) {
    const CfObjectActor* side = getSide(member);
    return side == nullptr || isInvolved(enemy, side, ignored) ||
           (fightsAlready && (isWithin(enemy, member, kNearEnemyRange) || isWithin(enemy, side, kNearEnemyRange)));
}

bool hasEnemies(CfObjectActor* member, bool fightsAlready) {
    CBattleManager* battle = CBattleManager::getInstance();
    for (reslist<CfObjectActor*>::iterator it = battle->mEnemyActors.begin(); it != battle->mEnemyActors.end(); ++it) {
        if (!(*it)->isDead() && isOwnEnemy(*it, member, fightsAlready)) {
            return true;
        }
    }
    return false;
}

// Also one who is down while the enemies are still there: the others fight on, as with the leader on the Wii.
bool isFighting(CfObjectActor* player) {
    return player != nullptr && (CBattleManager::getInstance()->isBattleMember(player) ||
                                 (player->isDead() && hasEnemies(player, true)));
}

int findPlayerToHelp(const CfObjectActor* member, int present) {
    if (present != kNobody && isPlayer(getMember(present)) && isFighting(getMember(present)) &&
        isWithin(member, getMember(present), kKeepHelpRange)) {
        return present;
    }
    int nearest = kNobody;
    for (int i = 0; i < players::getCount(); i++) {
        const int slot = players::getSlot(i);
        CfObjectActor* player = getMember(slot);
        if (isFighting(player) && isWithin(member, player, kHelpRange) &&
            (nearest == kNobody || getDistanceSq(member, player) < getDistanceSq(member, getMember(nearest)))) {
            nearest = slot;
        }
    }
    return nearest;
}

void clearOrders(CfObjectActor* member) {
    member->mOrderTargetId = 0;
    member->ring.mFlags &= ~CAIActionRing::RING_ORDER_GIVEN;
}

// Whether the member would be stopped by a chain of `starter`. For those that the computer moves their player decides.
bool isStoppedByChain(const CfObjectActor* member, CfObjectActor* starter, CfObjectActor* target) {
    const CfObjectActor* side = getSide(member);
    for (int i = 0; i < players::kMaxCount; i++) {
        const CfObjectActor* other = getMember(i);
        if (other != nullptr && (other == starter || other == target) && getSide(other) == side) {
            return true;
        }
    }
    return side == nullptr || isWithin(side, starter, kReach) || (target != nullptr && isWithin(side, target, kReach));
}

CfObjectActor* findTarget(const CfObjectActor* actor) {
    return getObjectActor(findObjectById(static_cast<int>(const_cast<CfObjectActor*>(actor)->getTargetId())));
}

// A member that helps somebody else now lets go of the enemy it had, and takes one of the new side
// (CfObjectImplPc::updateTarget).
void dropForeignTarget(CfObjectActor* member) {
    CfObjectActor* target = getObjectActor(findObjectById(static_cast<int>(member->getTargetId())));
    if (target == nullptr || !target->isKind(CfObject::KIND_ENE) || isOwnEnemy(target, member, true, member)) {
        return;
    }
    member->mImpl->changeTarget(0); // not in the middle of an art, then later
    if (member->getTargetId() == 0) {
        member->setActorStatus(ACTOR_STATE_NO_TARGET);
    }
}

} // namespace

bool areSeparate() { return monado::config::isSplitScreen() && players::getCount() > 1; }

void update() {
    s_hiddenFrames = CfGameManager::getInstance()->testGameFlags(GAME_FLAG_TALK_EVENT) ? kHiddenFrames
                                                                                       : std::max(s_hiddenFrames - 1, 0);
    CBattleManager* battle = CBattleManager::getInstance();
    const bool isOver = !areSeparate() || battle->mEnemyActors.size() == 0; // the battle resets everybody at its end
    for (int i = 0; i < players::kMaxCount; i++) {
        CfObjectActor* member = getMember(i);
        const bool isHelper = areSeparate() && member != nullptr && !isPlayer(member);
        const int helped = isHelper ? findPlayerToHelp(member, s_helped[i]) : kNobody;
        if (isHelper && helped != s_helped[i]) {
            clearOrders(member);
        }
        s_helped[i] = helped;
    }
    for (int i = 0; i < players::kMaxCount; i++) {
        if (s_helped[i] != kNobody && !areEnemiesHidden() && battle->isBattleMember(getMember(i))) {
            dropForeignTarget(getMember(i));
        }
    }
    for (int i = 0; i < players::kMaxCount; i++) {
        CfObjectActor* player = i < players::getCount() ? players::get(i) : nullptr;
        // Only the first one picks a target, for the others the nearest enemy is it
        const CfObjectActor* target =
            i == 0 && player != nullptr ? getObjectActor(findObjectById(static_cast<int>(player->getTargetId()))) : nullptr;
        const bool isShown = player != nullptr && (isInBattle(player) || isFighting(player) ||
                                                   (target != nullptr && target->isKind(CfObject::KIND_ENE)));
        s_shownFrames[i] = isShown ? kShownFrames : std::max(s_shownFrames[i] - 1, 0);
    }
    if (std::count(std::begin(s_shownFrames), std::end(s_shownFrames), kShownFrames) != 0) {
        for (int i = 0; i < players::kMaxCount; i++) {
            s_isShown[i] = s_shownFrames[i] > 0;
        }
        s_restFrames = 0;
    } else if (s_restFrames < kRestFrames) {
        s_restFrames++;
    } else {
        std::fill(std::begin(s_isShown), std::end(s_isShown), true);
    }
    for (int i = 0; i < players::kMaxCount; i++) {
        CfObjectActor* member = getMember(i);
        if (isOver || member == nullptr || battle->isBattleMember(member)) {
            s_isResetDue[i] = false;
        } else if (s_isResetDue[i] && !hasEnemies(member, true)) {
            s_isResetDue[i] = false;
            battle->resetAfterFight(member);
            if (s_hasStolen[i]) {
                s_hasStolen[i] = false;
                // Not while somebody who has stolen something too goes on
                if (std::count(std::begin(s_hasStolen), std::end(s_hasStolen), true) == 0) {
                    battle->onEnemiesGone();
                }
            }
        }
        s_hasStolen[i] = s_hasStolen[i] && !isOver;
    }
}

CfObjectActor* getLeader(const CfObjectActor* member) {
    const int slot = findSlot(member);
    if (!areSeparate() || slot == kNobody) {
        return getMember(0);
    }
    return isPlayer(member) ? getMember(slot) : getFollowed(member);
}

CfObjectActor* getFollowed(const CfObjectActor* member) {
    const int slot = areSeparate() ? findSlot(member) : kNobody;
    const int helped = slot != kNobody ? s_helped[slot] : kNobody;
    return getMember(helped != kNobody ? helped : 0);
}

bool canHelp(const CfObjectActor* member) {
    const int slot = findSlot(member);
    return !areSeparate() || slot == kNobody || isPlayer(member) || s_helped[slot] != kNobody;
}

bool hasEnemies(CfObjectActor* member) {
    return areSeparate() ? hasEnemies(member, true) : CBattleManager::getInstance()->mEnemyActors.size() != 0;
}

bool isInBattle(CfObjectActor* member) {
    CBattleManager* battle = CBattleManager::getInstance();
    if (!areSeparate() || member == nullptr) {
        return battle->mActors.size() != 0;
    }
    return battle->isBattleMember(member) || hasEnemies(member, false);
}

bool isAnybodyElseInBattle() {
    return areSeparate() && CfGameManager::isInBattle();
}

bool isEverybodyInBattle() {
    for (int i = 0; areSeparate() && i < players::getCount(); i++) {
        if (players::get(i) != nullptr && !isInBattle(players::get(i))) {
            return false;
        }
    }
    return CfGameManager::isInBattle();
}

bool areEnemiesHidden() { return areSeparate() && s_hiddenFrames > 0; }

bool isShownInHalf(int half) {
    return !areSeparate() || players::get(half) == nullptr || s_isShown[half];
}

void filterInReach(CfObjEnumList* list, const CfObjectActor* member) {
    if (!areSeparate() || member == nullptr) {
        return;
    }
    const bool isOfParty = findSlot(member) != kNobody;
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        CfObjEnumList::sObjInfo* entry = list->getEntryAt(i);
        CfObjectActor* actor = getObjectActor(entry->object);
        if (actor == nullptr || actor == member) {
            continue;
        }
        bool isInReach;
        if (isOfParty && actor->isKind(CfObject::KIND_ENE)) {
            isInReach = isOwnEnemy(actor, member, true);
        } else {
            isInReach = isWithin(actor, member, kReach) ||
                        const_cast<CfObjectActor*>(member)->getTargetId() == actor->getObjectId();
        }
        if (!isInReach) {
            entry->mMarks |= CfObjEnumList::MARK_REJECTED;
        }
    }
    list->removeMarked();
}

void keepSide(CfObjEnumList* list, const CfObjectActor* leader) {
    if (!areSeparate()) {
        return;
    }
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        const CfObjectActor* member = getObjectActor(list->getObjectAt(i));
        if (!canHelp(member) || getLeader(member) != leader) {
            list->getEntryAt(i)->mMarks |= CfObjEnumList::MARK_REJECTED;
        }
    }
    list->removeMarked();
}

void filterOpponents(CfObjEnumList* list, CfObjectActor* enemy) {
    if (!areSeparate()) {
        return;
    }
    const CfObjectActor* prey = getObjectActor(findObjectById(static_cast<int>(enemy->getTargetId())));
    const bool hasPrey = findSlot(prey) != kNobody;
    const auto isOpponent = [&](const CfObjectActor* member) {
        const CfObjectActor* side = getSide(member);
        return hasPrey ? side == getSide(prey) : isInvolved(enemy, side);
    };
    int count = 0;
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        count += isOpponent(getObjectActor(list->getObjectAt(i)));
    }
    if (count == 0) {
        return;
    }
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        if (!isOpponent(getObjectActor(list->getObjectAt(i)))) {
            list->getEntryAt(i)->mMarks |= CfObjEnumList::MARK_REJECTED;
        }
    }
    list->removeMarked();
}

bool areApart(const CfObjectActor* a, const CfObjectActor* b) {
    if (!areSeparate() || a == nullptr || b == nullptr) {
        return false;
    }
    const CfObjectActor* member = findSlot(a) != kNobody ? a : b;
    const CfObjectActor* enemy = member == a ? b : a;
    return findSlot(member) != kNobody && enemy->isKind(CfObject::KIND_ENE) &&
           !isOwnEnemy(const_cast<CfObjectActor*>(enemy), member, true);
}

void appendLeader(CfObjEnumList* list, const CfObjectActor* member) {
    if (areSeparate()) {
        const CfObjectActor* prey =
            getObjectActor(findObjectById(static_cast<int>(const_cast<CfObjectActor*>(member)->getTargetId())));
        const CfObjectActor* ofSide = findSlot(member) != kNobody ? member : prey;
        const CfObjectActor* leader = findSlot(ofSide) != kNobody ? getLeader(ofSide) : nullptr;
        if (leader != nullptr) {
            list->appendObjectById(leader->getObjectId());
            return;
        }
    }
    list->startEnumObjects(CfObjEnumList::ENUM_LEADER, 0);
}

bool isOccupied(CfObjectActor* member) {
    return isInBattle(member) || (areSeparate() && CBattleManager::getInstance()->mChain.isRunning());
}

void onChainStart(CfObjectActor* starter) {
    onChainEnd();
    s_chainHalves = ~0u;
    if (!areSeparate()) {
        return;
    }
    CfObjectActor* target = findTarget(starter);
    for (int i = 0; i < players::kMaxCount; i++) {
        const CfObjectActor* member = getMember(i);
        s_apartIds[i] = member != nullptr && !isStoppedByChain(member, starter, target) ? member->getObjectId() : 0;
        // A member that stands far from everybody is no reason
        s_isApart = s_isApart || (s_apartIds[i] != 0 && isPlayer(member));
    }
    for (int i = 0; s_isApart && i < players::getCount(); i++) {
        const CfObject* player = players::get(i);
        if (player != nullptr && isIdApart(player->getObjectId())) {
            s_chainHalves &= ~(1u << i);
        }
    }
    s_chainTargetId = target != nullptr ? target->getObjectId() : 0;
    s_chainPlaces[0] = *starter->getPosVector();
    s_chainPlaces[1] = target != nullptr ? *target->getPosVector() : s_chainPlaces[0];
}

void onChainEnd() { s_isApart = false; }

bool isApartFromChain(const CfObject* object) {
    if (!s_isApart || object == nullptr) {
        return false;
    }
    const u32 id = object->getObjectId();
    if (object->isKind(CfObject::KIND_PC)) {
        return isIdApart(id);
    }
    if (object->isKind(CfObject::KIND_ENE)) {
        CfObjectActor* enemy = getObjectActor(const_cast<CfObject*>(object));
        if (id == s_chainTargetId || CBattleManager::getInstance()->mChain.isMember(enemy)) {
            return false;
        }
        if (enemy != nullptr && isIdApart(enemy->getTargetId())) {
            return true;
        }
    }
    const ml::CVec3 pos = *const_cast<CfObject*>(object)->getPosVector();
    return std::none_of(std::begin(s_chainPlaces), std::end(s_chainPlaces),
                        [&](const ml::CVec3& place) { return (pos - place).lenSq() <= kReach * kReach; });
}

bool isAnybodyApartFromChain() { return s_isApart; }

void keepInChain(CfObjEnumList* list) {
    if (!s_isApart) {
        return;
    }
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        if (isApartFromChain(list->getObjectAt(i))) {
            list->getEntryAt(i)->mMarks |= CfObjEnumList::MARK_REJECTED;
        }
    }
    list->removeMarked();
}

u32 getChainHalves() { return s_chainHalves; }

bool canChain(const CfObjectActor* member, const CfObjectActor* starter) {
    if (!areSeparate() || member == starter) {
        return true;
    }
    // An enemy goes on with the one it is after
    const CfObjectActor* concerned = findSlot(member) == kNobody ? findTarget(member) : member;
    return findSlot(concerned) == kNobody ||
           isStoppedByChain(concerned, const_cast<CfObjectActor*>(starter), findTarget(starter));
}

void onLeave(const CfObjectActor* member) {
    const int slot = findSlot(member);
    if (areSeparate() && slot != kNobody) {
        s_isResetDue[slot] = true;
    }
}

void onTheft(const CfObjectActor* member) {
    const int slot = findSlot(getSide(member));
    if (areSeparate() && slot != kNobody) {
        s_hasStolen[slot] = true;
    }
}

} // namespace fights
} // namespace cf
