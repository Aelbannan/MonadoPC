// See Fights.hpp.

#include <types.h>
#include <algorithm>
#include <iterator>

#include "kyoshin/cf/Talks.hpp" // PC version
#include "kyoshin/cf/PlayerMenus.hpp" // PC version
#include "kyoshin/cf/Fights.hpp"

#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectEff.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"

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

// What stops the time now, while somebody goes on beside it
Interruption s_interruption = CHAIN;
bool s_isApart = false;
u32 s_apartIds[players::kMaxCount] = {}; // members
u32 s_concernedIds[2] = {};              // the one who has begun it and the target
ml::CVec3 s_places[3];                   // where they and the one who has the vision stood

u32 s_halves[INTERRUPTION_COUNT] = {~0u, ~0u, ~0u, ~0u};

// Of the last chain attack or warning: the members change their places in the party meanwhile
int s_turnSlot = 0;
int s_starter = 0;                         // the number of the player who has begun it
u32 s_playerIds[players::kMaxCount] = {}; // by the number of the player
u32 s_battleStartGroupId = 0;
constexpr size_t kClaimedGroupHistorySize = 8;
u32 s_battleStartClaimedGroupIds[kClaimedGroupHistorySize] = {};
size_t s_battleStartClaimedNext = 0;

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

// Whether the member would be stopped by a chain of `starter`, or by its attack on `target` that is foreseen. For those
// that the computer moves their player decides.
// With `seer` (findSeer) it is the place of that one that counts, not of the fight.
bool isStopped(const CfObjectActor* member, CfObjectActor* starter, CfObjectActor* target,
               const CfObjectActor* seer = nullptr) {
    if (talks::isTalker(member) || player_menus::isReading(member)) {
        return false; // never one who talks
    }
    const CfObjectActor* side = getSide(member);
    if (seer != nullptr && isPlayer(member)) {
        return member == target || isWithin(member, seer, kReach);
    }
    if (member == seer || (seer != nullptr && side == getSide(seer))) {
        return true;
    }
    for (int i = 0; i < players::kMaxCount; i++) {
        const CfObjectActor* other = getMember(i);
        if (other != nullptr && (other == starter || other == target) && getSide(other) == side) {
            return true;
        }
    }
    // One that the computer moves may be on its way from their player to that fight
    const u32 aim = const_cast<CfObjectActor*>(member)->getTargetId();
    if (!isPlayer(member) && (aim == starter->getObjectId() || (target != nullptr && aim == target->getObjectId()))) {
        return true;
    }
    if (side == nullptr) {
        return true;
    }
    if (seer != nullptr) {
        return isWithin(side, seer, kReach);
    }
    return isWithin(side, starter, kReach) || (target != nullptr && isWithin(side, target, kReach));
}

CfObjectActor* findShulk() {
    for (int i = 0; i < players::kMaxCount; i++) {
        CfObjectActor* member = getMember(i);
        if (member != nullptr && member->mDataIndex == CHARA_SHULK) {
            return member;
        }
    }
    return nullptr;
}

// Shulk, when he is there and close enough to this attack to foresee it.
CfObjectActor* findSeer(const CfObjectActor* attacker, const CfObjectActor* target) {
    CfObjectActor* shulk = findShulk();
    const bool isNear = shulk != nullptr && !talks::isTalker(shulk) && !player_menus::isReading(shulk) &&
                        (shulk == target || isWithin(shulk, attacker, kReach) ||
                                             (target != nullptr && isWithin(shulk, target, kReach)));
    return isNear ? shulk : nullptr;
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

bool areSeparate() { return players::getCount() > 1; }

void update() {
    // Beside a talk that is apart the fights go on
    s_hiddenFrames = talks::isRunning() && !talks::isApart() ? (talks::hidesOthers() ? kHiddenFrames : 1)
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

bool isCharacterInBattle(int character) {
    if (!isAnybodyElseInBattle()) {
        return false;
    }
    for (int i = 0; i < 3; i++) {
        auto* member = static_cast<CfObjectActor*>(CfGameManager::getPlayer(i));
        if (member != nullptr && member->mDataIndex == character) {
            return isInBattle(member);
        }
    }
    return false;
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

bool canReachAlly(const CfObjectActor* user, const CfObjectActor* member) {
    return !areSeparate() || user == member || isWithin(user, member, kReach);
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
        } else if (!isOfParty && talks::isUntouchable(actor)) {
            isInReach = false;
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
        if (talks::isUntouchable(member)) {
            return false;
        }
        const CfObjectActor* side = getSide(member);
        return hasPrey ? side == getSide(prey) : isInvolved(enemy, side);
    };
    int count = 0;
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        count += isOpponent(getObjectActor(list->getObjectAt(i)));
    }
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        if (talks::isUntouchable(list->getObjectAt(i))) {
            list->getEntryAt(i)->mMarks |= CfObjEnumList::MARK_REJECTED;
        }
    }
    if (count == 0) {
        list->removeMarked();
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
    if (enemy->isKind(CfObject::KIND_ENE) && talks::isUntouchable(member)) {
        return true;
    }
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
    const CBattleManager* battle = CBattleManager::getInstance();
    return isInBattle(member) ||
           (areSeparate() && (battle->mChain.isRunning() || battle->mVision.isPlaying() || battle->mVisionTell.isRunning()));
}

bool canForesee(const CfObjectActor* attacker, const CfObjectActor* target) {
    return !areSeparate() || findShulk() == nullptr || findSeer(attacker, target) != nullptr;
}

void onInterruptionStart(Interruption kind, CfObjectActor* starter, CfObjectActor* target, bool isForAll) {
    if (s_isApart && s_interruption == SLOWDOWN && kind != SLOWDOWN) {
        CBattleManager::getInstance()->resetTimeScale(); // its time does not run on into this one
    }
    s_interruption = kind;
    s_isApart = false;
    s_halves[kind] = ~0u;
    s_turnSlot = 0;
    s_starter = 0;
    for (int i = 0; i < players::kMaxCount; i++) {
        const CfObjectActor* player = players::get(i);
        s_playerIds[i] = player != nullptr ? player->getObjectId() : 0;
        if (player != nullptr && player == starter) {
            s_starter = i;
        }
    }
    if (!areSeparate() || (isForAll && !talks::isRunning())) {
        return;
    }
    if (target == nullptr) {
        target = findTarget(starter);
    }
    const CfObjectActor* seer = kind == VISION || kind == SLOWDOWN ? findSeer(starter, target) : nullptr;
    for (int i = 0; i < players::kMaxCount; i++) {
        const CfObjectActor* member = getMember(i);
        s_apartIds[i] = member != nullptr && !isStopped(member, starter, target, seer) ? member->getObjectId() : 0;
        // A member that stands far from everybody is no reason
        s_isApart = s_isApart || (s_apartIds[i] != 0 && isPlayer(member));
    }
    for (int i = 0; s_isApart && i < players::getCount(); i++) {
        const CfObject* player = players::get(i);
        if (player != nullptr && isIdApart(player->getObjectId())) {
            s_halves[kind] &= ~(1u << i);
        }
    }
    if (starter->isKind(CfObject::KIND_PC) && (kind == CHAIN || kind == TELL)) {
        for (int i = players::getCount() - 1; i >= 0; i--) {
            if (s_halves[kind] >> i & 1) {
                s_turnSlot = players::getSlot(i);
            }
        }
    }
    s_concernedIds[0] = starter->getObjectId();
    s_concernedIds[1] = target != nullptr ? target->getObjectId() : 0;
    s_places[0] = *starter->getPosVector();
    s_places[1] = target != nullptr ? *target->getPosVector() : s_places[0];
    s_places[2] = seer != nullptr ? *const_cast<CfObjectActor*>(seer)->getPosVector() : s_places[0];
}

void reset() {
    s_hiddenFrames = 0;
    s_restFrames = 0;
    for (int i = 0; i < players::kMaxCount; i++) {
        s_shownFrames[i] = 0;
        s_isShown[i] = true;
        s_helped[i] = kNobody;
        s_isResetDue[i] = false;
        s_hasStolen[i] = false;
        s_apartIds[i] = 0;
        s_playerIds[i] = 0;
    }
    s_interruption = CHAIN;
    s_isApart = false;
    s_concernedIds[0] = s_concernedIds[1] = 0;
    std::fill(std::begin(s_halves), std::end(s_halves), ~0u);
    s_turnSlot = 0;
    s_starter = 0;
    s_battleStartGroupId = 0;
    std::fill(std::begin(s_battleStartClaimedGroupIds), std::end(s_battleStartClaimedGroupIds), 0u);
    s_battleStartClaimedNext = 0;
}

void onInterruptionEnd(Interruption kind) {
    if (s_interruption == kind) {
        s_isApart = false;
        s_turnSlot = 0;
    }
}

int getTurnSlot() { return s_turnSlot; }

int getPaletteSlot(const CfObject* member) { return s_turnSlot != 0 && !isLeftAlone(member) ? s_turnSlot : 0; }

int getPromptSlot(const CfObject* member) {
    const int slot = getPaletteSlot(member);
    if (member == static_cast<CfObject*>(CfGameManager::getPlayer(slot))) {
        return slot;
    }
    return slot == 0 && players::isOther(member) ? findSlot(static_cast<const CfObjectActor*>(member)) : -1;
}

int getPicker() {
    const CBattleManager* battle = CBattleManager::getInstance();
    if (!areSeparate() || battle == nullptr ||
        !((battle->mChain.isRunning() && battle->mChain.mHead.mIsPcChain) || battle->mVisionTell.isRunning())) {
        return 0;
    }
    const CfObjectActor* member = getMember(s_turnSlot);
    for (int i = 0; member != nullptr && i < players::getCount(); i++) {
        if (s_playerIds[i] == member->getObjectId()) {
            return i;
        }
    }
    return s_starter < players::getCount() ? s_starter : 0;
}

bool isPickerGone() { return s_turnSlot != 0 && !areSeparate(); }

bool isLeftAlone(const CfObject* object) {
    if (!s_isApart || object == nullptr) {
        return false;
    }
    const u32 id = object->getObjectId();
    if (object->isKind(CfObject::KIND_PC)) {
        return isIdApart(id);
    }
    if (talks::isApart() && talks::isBusy(object)) {
        return true; // whoever one of the players talks to
    }
    if (object->isKind(CfObject::KIND_EFFECT)) {
        const CfObjectEff* effect = static_cast<const CfObjectEff*>(object);
        if (effect->mCaster != nullptr) {
            return isLeftAlone(effect->mCaster);
        }
        // Those over the screen, in some of its halves, belong to what stops the time and have no place
        if (!effect->isInAllHalves()) {
            return false;
        }
    }
    if (object->isKind(CfObject::KIND_ENE)) {
        CfObjectActor* enemy = getObjectActor(const_cast<CfObject*>(object));
        if (id == s_concernedIds[0] || id == s_concernedIds[1] || CBattleManager::getInstance()->mChain.isMember(enemy)) {
            return false;
        }
        // Those after somebody go with them
        const CfObject* aim = enemy != nullptr ? findObjectById(static_cast<int>(enemy->getTargetId())) : nullptr;
        if (aim != nullptr && aim->isKind(CfObject::KIND_PC)) {
            return isIdApart(aim->getObjectId());
        }
    }
    const ml::CVec3 pos = *const_cast<CfObject*>(object)->getPosVector();
    return std::none_of(std::begin(s_places), std::end(s_places),
                        [&](const ml::CVec3& place) { return (pos - place).lenSq() <= kReach * kReach; });
}

bool isAnybodyLeftAlone() { return s_isApart; }

const CfObject* getUserBesideVision() {
    const CfObject* user = nullptr;
    for (int i = 0; s_isApart && i < players::kMaxCount; i++) {
        CfObjectActor* member = getMember(i);
        if (!isInVision(member)) {
            user = user == nullptr && isPlayer(member) && isLeftAlone(member) ? member : user;
        } else if (member != nullptr && member->mTarget[0] != nullptr && member->mTarget[0]->isOnVolume()) {
            return nullptr;
        }
    }
    return CBattleManager::getInstance()->mVision.isPlaying() ? user : nullptr;
}

int findViewer(CfObjectActor* attacker, CfObjectActor* target) {
    const CfObjectActor* seer = findSeer(attacker, target);
    for (int i = 0; i < players::getCount(); i++) {
        CfObjectActor* player = players::get(i);
        if (player != nullptr && !player->isDead() && (!areSeparate() || isStopped(player, attacker, target, seer))) {
            return i;
        }
    }
    return -1;
}

int findViewer() {
    for (int i = 0; i < players::getCount(); i++) {
        CfObjectActor* player = players::get(i);
        if (player != nullptr && !player->isDead() && !isLeftAlone(player)) {
            return i;
        }
    }
    return -1;
}

void removeLeftAlone(CfObjEnumList* list) {
    if (!s_isApart) {
        return;
    }
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        if (isLeftAlone(list->getObjectAt(i))) {
            list->getEntryAt(i)->mMarks |= CfObjEnumList::MARK_REJECTED;
        }
    }
    list->removeMarked();
}

u32 getHalves(Interruption kind) { return s_halves[kind]; }

u32 getHalves() { return s_halves[s_interruption]; }

bool isInVision(const CfObject* object) {
    return CBattleManager::getInstance()->mVision.isPlaying() && !isLeftAlone(object);
}

bool isHalfBusy(int half) {
    if ((talks::isApart() && talks::isRunningOf(half)) || player_menus::isReading(getMember(half))) {
        return true;
    }
    return s_isApart && CBattleManager::getInstance()->mVision.isPlaying() && (s_halves[VISION] >> half & 1) != 0;
}

bool isVisionOf(const CfObjectActor* player) {
    for (int i = 0; areSeparate() && i < players::getCount(); i++) {
        if (players::get(i) == player) {
            return (s_halves[VISION] >> i & 1) != 0;
        }
    }
    return true;
}

u32 getBusyFlags() {
    const u32 flags = talks::getBusyFlags();
    return s_isApart ? flags & ~GAME_FLAG_VISION_EVENT : flags;
}

LeftAloneScope::LeftAloneScope(const CfObject* object)
    : mIsActive(s_isApart && !sIsActive && CBattleManager::getInstance()->mVision.isPlaying() && isLeftAlone(object)) {
    if (mIsActive) {
        sIsActive = true;
        gmGameFlags &= ~GAME_FLAG_VISION_EVENT;
    }
}

LeftAloneScope::~LeftAloneScope() {
    if (mIsActive) {
        sIsActive = false;
        // It may have ended meanwhile
        if (CBattleManager::getInstance()->mVision.isPlaying()) {
            gmGameFlags |= GAME_FLAG_VISION_EVENT;
        }
    }
}

bool canChain(const CfObjectActor* member, const CfObjectActor* starter) {
    if (!areSeparate() || member == starter) {
        return true;
    }
    // An enemy goes on with the one it is after
    const CfObjectActor* concerned = findSlot(member) == kNobody ? findTarget(member) : member;
    return findSlot(concerned) == kNobody ||
           isStopped(concerned, const_cast<CfObjectActor*>(starter), findTarget(starter));
}

bool canWarn(const CfObjectActor* member, CfObjectActor* caller, CfObjectActor* attacker) {
    return !areSeparate() || attacker == nullptr || isStopped(member, caller, attacker);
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

u32 nextBattleStartGroupId() {
    ++s_battleStartGroupId;
    if (s_battleStartGroupId == 0) {
        ++s_battleStartGroupId;
    }
    return s_battleStartGroupId;
}

bool claimBattleStartSideEffects(u32 groupId) {
    if (groupId == 0) {
        return true;
    }
    for (u32 claimed : s_battleStartClaimedGroupIds) {
        if (claimed == groupId) {
            return false;
        }
    }
    s_battleStartClaimedGroupIds[s_battleStartClaimedNext] = groupId;
    s_battleStartClaimedNext = (s_battleStartClaimedNext + 1) % kClaimedGroupHistorySize;
    return true;
}

} // namespace fights
} // namespace cf
