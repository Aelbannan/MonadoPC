// See Talks.hpp.

#include <types.h>

#include "kyoshin/cf/Talks.hpp"
#include "kyoshin/cf/PlayerMenus.hpp" // PC version

#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/CfEnumListHolder.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/SplitView.hpp"
#include "kyoshin/cf/object/CfObjectPoint.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "monolib/vm/yvm2.h"

#include <algorithm>
#include <iterator>

namespace cf {
namespace talks {
namespace {

constexpr f32 kWeighInRange = 25.0f; // in meters
constexpr int kFramesAfter = 3;      // scripts see the end of the talk a little later
constexpr int kFramesInAir = 10;
constexpr int kMaxSpeakers = 8;
constexpr int kMaxThreads = 4;
static_assert(THREAD_PLAYERS == kMaxCount, "every talk needs a script thread of its own");

// In the place of an index
constexpr int kOutside = -1; // no scope
constexpr int kBeside = -2;  // in one that hides the talks

struct Talk {
    CfObjectImplWalker* host;
    u32 hostId;
    u32 id;
    u32 talkerId; // 0: no talk
    u32 speakerIds[kMaxSpeakers]; // the partner first
    u32 threadIds[kMaxThreads]; // the scripts that have noticed the talk
    int threadCount;
    int framesAfter;
    int framesInAir;
    u32 flags; // while it is not the current one
    bool hidesOthers;
    bool hasOwnThread; // the scripts of the residents go on without it
    // While another one is live
    bool isSaved;
    CfObjectImplWalker::TalkState state;
    u32 selectNum;
};

Talk s_talks[kMaxCount] = {};
u32 s_lastId = 0;
int s_current = kOutside;
int s_live = -1;  // whose state is in the host and the window manager
int s_shown = -1; // the only one that goes on while the screen is not divided
int s_taker = -1; // the one that has taken the whole screen last
bool s_isApart = false;

// Of the script thread that is executed
int s_beforeThread = kOutside;
bool s_isInThread = false;

bool isUsed(int index) { return s_talks[index].talkerId != 0; }

int countUsed() {
    return static_cast<int>(std::count_if(std::begin(s_talks), std::end(s_talks),
                                          [](const Talk& talk) { return talk.talkerId != 0; }));
}

u32 getFlags(int index) {
    if (index == s_current) {
        return gmGameFlags & GAME_MASK_TALK;
    }
    // Outside of the talks something else may have ended them
    return s_current == kOutside ? static_cast<u32>(s_talks[index].flags & gmGameFlags) : s_talks[index].flags;
}

bool runs(int index) { return isUsed(index) && (getFlags(index) & GAME_FLAG_TALK_EVENT) != 0; }

u32 getFlagsOfAll() {
    u32 flags = 0;
    for (int i = 0; i < kMaxCount; i++) {
        flags |= isUsed(i) ? s_talks[i].flags : 0;
    }
    return flags;
}

bool isTalkerOf(int index, const CfObject* object) {
    return isUsed(index) && object != nullptr && object->getObjectId() == s_talks[index].talkerId;
}

int getOwnerOf(int index) {
    for (int i = 0; i < players::getCount(); i++) {
        if (isTalkerOf(index, players::get(i))) {
            return i;
        }
    }
    return -1;
}

// The one that is meant when nothing says which
int getFirst() {
    for (int i = 0; i < kMaxCount; i++) {
        if (runs(i)) {
            return i;
        }
    }
    for (int i = 0; i < kMaxCount; i++) {
        if (isUsed(i)) {
            return i;
        }
    }
    return -1;
}

int getCurrent() { return s_current >= 0 && isUsed(s_current) ? s_current : getFirst(); }

int findId(u32 id) {
    for (int i = 0; id != 0 && i < kMaxCount; i++) {
        if (isUsed(i) && s_talks[i].id == id) {
            return i;
        }
    }
    return -1;
}

bool hasSpeaker(int index, const CfObject* object) {
    const Talk& talk = s_talks[index];
    return isUsed(index) && object != nullptr &&
           std::find(std::begin(talk.speakerIds), std::end(talk.speakerIds), object->getObjectId()) != std::end(talk.speakerIds);
}

// The talk the object takes part in, or -1.
int findPart(const CfObject* object) {
    if (object == nullptr) {
        return -1;
    }
    for (int i = 0; i < kMaxCount; i++) {
        if (isTalkerOf(i, object)) {
            return i;
        }
    }
    int found = -1;
    for (int i = 0; i < kMaxCount; i++) {
        if (hasSpeaker(i, object) && (found < 0 || !runs(found))) {
            found = i;
        }
    }
    if (found >= 0) {
        return found;
    }
    // Those that a script has called to it
    CfObject* other = const_cast<CfObject*>(object);
    if ((object->isKind(CfObject::KIND_NPC) || object->isKind(CfObject::KIND_POINT) || object->isKind(CfObject::KIND_ATTR)) &&
        (other->checkObjState(ACTOR_STATE_TALK) != 0 || other->checkObjFlags(ACTOR_WANTS_TALK) != 0 ||
         other->checkObjFlags(ACTOR_KEEPS_TALK) != 0)) {
        for (int i = 0; i < kMaxCount; i++) {
            if (isUsed(i) && other->getTargetId() == s_talks[i].talkerId) {
                return i;
            }
        }
        return getFirst();
    }
    return -1;
}

bool hasHost(const Talk& talk) { return findObjectById(static_cast<int>(talk.hostId)) != nullptr; }

// The game has the state of a talk once. With several, that of the one that is entered takes its place.
void makeLive(int index) {
    if (s_live == index) {
        return;
    }
    if (s_live >= 0 && isUsed(s_live) && hasHost(s_talks[s_live])) {
        Talk& last = s_talks[s_live];
        last.state = last.host->getTalkState();
        last.selectNum = CUIWindowManager::getSelectNum();
        last.isSaved = true;
    }
    Talk& talk = s_talks[index];
    if (talk.isSaved && hasHost(talk)) {
        talk.host->setTalkState(talk.state);
        CUIWindowManager::setSelectNum(talk.selectNum);
        talk.isSaved = false;
    }
    s_live = index;
}

void leave() {
    const u32 flags = gmGameFlags & GAME_MASK_TALK;
    if (s_current >= 0) {
        s_talks[s_current].flags = flags;
        if (countRunning() > 1 && s_taker < 0 && split_view::isTaken()) {
            s_taker = s_current;
        }
    } else if (s_current == kOutside) {
        for (Talk& talk : s_talks) {
            talk.flags &= flags;
        }
    }
}

void enter(int next) {
    s_current = next;
    if (next >= 0) {
        makeLive(next);
    }
    gmGameFlags = (gmGameFlags & ~GAME_MASK_TALK) |
                  (next >= 0 ? s_talks[next].flags : next == kOutside ? getFlagsOfAll() : 0u);
    player_two::usePadOf(getPadOwner());
}

void change(int next) {
    // Flags without a talk stay as they are
    if (next != s_current && (countUsed() != 0 || s_current != kOutside)) {
        leave();
        enter(next);
    }
}

// The rest goes on from now on: enemies that were after a talker have to look for somebody else, and whoever has faded
// out comes back, when the second person has joined in the middle of the talk.
void leaveOthers() {
    bool wereHidden = false;
    for (int i = 0; i < kMaxCount; i++) {
        wereHidden = wereHidden || (isUsed(i) && s_talks[i].hidesOthers);
        s_talks[i].hidesOthers = false;
        forget(getTalkerAt(i));
    }
    CfEnumListHolder holder;
    holder.get()->startEnumObjects(CfObjEnumList::ENUM_ENE | CfObjEnumList::ENUM_NPC, 0);
    for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
        CfObject* object = holder.get()->getObjectAt(i);
        CfObjectMove* other = getMoveObject(object);
        if (wereHidden && other != nullptr && (other->mObjectFlags & CfObject::OBJ_VISIBLE) != 0) {
            other->fadeIn(20.0f);
        }
    }
}

int findThread(const VMThread* thread) {
    for (int i = 0; i < kMaxCount; i++) {
        const u32* ids = s_talks[i].threadIds;
        if (isUsed(i) && std::find(ids, ids + s_talks[i].threadCount, thread->id) != ids + s_talks[i].threadCount) {
            return i;
        }
    }
    return -1;
}

bool isHeldAt(int index) { return s_shown >= 0 && index >= 0 && index != s_shown && runs(index); }

BOOL onThreadBegin(VMThread* thread) {
    const int index = findThread(thread);
    // A talk that waits for another one; its script may still see its own end
    if (isHeldAt(index)) {
        return FALSE;
    }
    s_beforeThread = s_current;
    s_isInThread = true;
    if (index >= 0) {
        change(index);
    }
    return TRUE;
}

// The talk goes on in a thread with a new id.
void onThreadSplit(u32 id, u32 talkId) {
    for (Talk& talk : s_talks) {
        std::replace(talk.threadIds, talk.threadIds + talk.threadCount, id, talkId);
    }
}

void onThreadEnd(VMThread* thread) {
    const int index = findThread(thread);
    if (index >= 0 && vmThreadIsSplit(thread)) {
        s_talks[index].hasOwnThread = true;
    }
    s_isInThread = false;
    change(s_beforeThread);
}

} // namespace

void begin(CfObjectImplWalker* host, CfObjectActor* talker, CfObject* partner, u32 flags) {
    int index = -1;
    for (int i = 0; i < kMaxCount; i++) {
        if (isTalkerOf(i, talker)) {
            index = i; // the last one is over, but scripts could still ask for it
            break;
        }
        if (index < 0 && !isUsed(i)) {
            index = i;
        }
    }
    if (index < 0) {
        return;
    }
    vmExecHookSet(&onThreadBegin, &onThreadEnd, &onThreadSplit);
    s_talks[index] = {};
    const bool isAlone = countUsed() == 0;
    if (isAlone) {
        s_live = index;
        s_shown = s_taker = -1;
        s_isApart = false; // until the next frame
    } else {
        if (s_live == index) {
            s_live = -1;
        }
        makeLive(index);
        host->setTalkState({});
        CUIWindowManager::clearSelectNum();
    }
    Talk& talk = s_talks[index];
    talk.host = host;
    talk.hostId = host->mActor->getObjectId();
    talk.id = ++s_lastId;
    talk.talkerId = talker->getObjectId();
    talk.flags = flags;
    talk.hidesOthers = !fights::areSeparate() || !CSplitScreen::isActive();
    if (s_current == kOutside) {
        gmGameFlags |= flags;
    } else {
        enter(index); // the rest of the scope
    }
    if (partner != nullptr) {
        talk.speakerIds[0] = partner->getObjectId();
    }
}

void clear() {
    for (Talk& talk : s_talks) {
        talk = {};
    }
    s_live = s_shown = s_taker = -1;
    s_isApart = false;
}

void chooseShown(bool isDivided) {
    if (isDivided || countRunning() < 2) {
        s_shown = s_taker = -1;
    } else {
        int shown = s_taker >= 0 && runs(s_taker) ? s_taker : -1;
        for (int i = 0; i < kMaxCount && shown < 0; i++) {
            const TalkScope scope(i);
            if (runs(i) && !CUIWindowManager::fitsHalf()) {
                shown = i;
            }
        }
        if (shown < 0 && s_shown >= 0 && runs(s_shown)) {
            shown = s_shown;
        }
        for (int owner = 0; owner < kMaxCount; owner++) {
            for (int i = 0; i < kMaxCount && shown < 0; i++) {
                shown = runs(i) && getOwnerOf(i) == owner ? i : -1;
            }
        }
        s_shown = shown >= 0 ? shown : getFirst();
    }
    player_two::usePadOf(getPadOwner());
}

void update() {
    for (int i = 0; i < kMaxCount; i++) {
        Talk& talk = s_talks[i];
        if (talk.talkerId != 0) {
            talk.framesAfter = runs(i) ? 0 : talk.framesAfter + 1;
            if (talk.framesAfter > kFramesAfter || findObjectById(static_cast<int>(talk.talkerId)) == nullptr) {
                talk = {};
                s_live = s_live == i ? -1 : s_live;
                if (countUsed() != 0) {
                    gmGameFlags = (gmGameFlags & ~GAME_MASK_TALK) | getFlagsOfAll();
                }
            }
        }
    }
    const bool wasApart = s_isApart;
    s_isApart = fights::areSeparate() && isRunning();
    for (int i = 0; i < kMaxCount && s_isApart; i++) {
        const TalkScope scope(i);
        s_isApart = !runs(i) || (getOwnerOf(i) >= 0 && split_view::getTalkHalf() >= 0);
    }
    if (s_isApart && !wasApart) {
        leaveOthers();
    }
}

int countRunning() {
    int count = 0;
    for (int i = 0; i < kMaxCount; i++) {
        count += runs(i) ? 1 : 0;
    }
    return count;
}

bool isRunning() { return countRunning() != 0 || (s_current == kOutside && (gmGameFlags & GAME_FLAG_TALK_EVENT) != 0); }

bool isRunningOf(int player) {
    for (int i = 0; i < kMaxCount; i++) {
        if (runs(i) && getOwnerOf(i) == player) {
            return true;
        }
    }
    return false;
}

CfObjectActor* getTalkerAt(int index) {
    return index >= 0 && isUsed(index) ? getObjectActor(findObjectById(static_cast<int>(s_talks[index].talkerId))) : nullptr;
}

int getOwnerAt(int index) { return index >= 0 && isUsed(index) ? getOwnerOf(index) : -1; }

int getOwnerOfId(u32 id) { return getOwnerAt(findId(id)); }

bool isWaitingAt(int index) {
    return isHeldAt(index) || (fights::areSeparate() && runs(index) && CUIWindowManager::isTalkCovered());
}

CfObjectActor* getTalker() { return getTalkerAt(getCurrent()); }

int getOwner() {
    const int index = getCurrent();
    return index >= 0 ? getOwnerOf(index) : -1;
}

int getPlace() { return std::max(getCurrent(), 0); }

CfObjectImplWalker* getHost() {
    const int index = getCurrent();
    if (index >= 0 && hasHost(s_talks[index])) {
        return s_talks[index].host;
    }
    // A chain attack puts others into the place of the leader
    for (int i = 0; i < players::kMaxCount; i++) {
        CfObjectMove* member = CfGameManager::getPlayer(i);
        CfObjectImplWalker* host = member != nullptr ? dynamic_cast<CfObjectImplWalker*>(member->mImpl) : nullptr;
        if (host != nullptr) {
            return host;
        }
    }
    return nullptr;
}

void addSpeaker(const CfObject* object) {
    const int index = getCurrent();
    if (index < 0 || object == nullptr || isTalkerOf(index, object)) {
        return;
    }
    for (u32& id : s_talks[index].speakerIds) {
        if (id == 0 || id == object->getObjectId()) {
            id = object->getObjectId();
            return;
        }
    }
}

bool hasLostGround(bool isInAir) {
    const int index = getCurrent();
    if (!fights::areSeparate() || index < 0) {
        return isInAir;
    }
    Talk& talk = s_talks[index];
    talk.framesInAir = isInAir ? talk.framesInAir + 1 : 0;
    return talk.framesInAir >= kFramesInAir;
}

bool hidesOthers() {
    const int index = getCurrent();
    return index < 0 || s_talks[index].hidesOthers;
}

bool canWeighIn(CfObjectActor* member) {
    if (!fights::areSeparate()) {
        return true;
    }
    CfObjectActor* talker = getTalker();
    if (talker == nullptr || member == nullptr) {
        return true;
    }
    const int part = findPart(member);
    return member == talker ||
           ((part < 0 || part == getCurrent() || !runs(part)) && !member->isDead() && !player_menus::isReading(member) &&
            !CBattleManager::getInstance()->isBattleMember(member) &&
            (*member->getPosVector() - *talker->getPosVector()).lenSq() <= kWeighInRange * kWeighInRange);
}

bool isHeld() { return isHeldAt(s_current); }

bool isCovered() { return fights::areSeparate() && s_current >= 0 && runs(s_current) && CUIWindowManager::isTalkCovered(); }

u32 getId() { return s_current >= 0 ? s_talks[s_current].id : 0; }

int getShownOwner() { return s_shown >= 0 && isUsed(s_shown) ? getOwnerOf(s_shown) : -1; }

int getPadOwner() {
    const int index = s_current >= 0 && isUsed(s_current) ? s_current : s_shown;
    return index >= 0 && isUsed(index) ? getOwnerOf(index) : -1;
}

bool isTalker(const CfObject* object) {
    for (int i = 0; i < kMaxCount; i++) {
        if (isTalkerOf(i, object)) {
            return true;
        }
    }
    return false;
}

bool isSpeaker(const CfObject* object) {
    for (int i = 0; i < kMaxCount; i++) {
        if (hasSpeaker(i, object)) {
            return true;
        }
    }
    return false;
}

bool isOfCurrent(const CfObject* object) {
    const int part = findPart(object);
    return part < 0 || !runs(part) || part == getCurrent();
}

u32 getFlagsOf(const CfObject* object) {
    const int index = findPart(object);
    return index >= 0 ? getFlags(index) : static_cast<u32>(gmGameFlags & GAME_MASK_TALK);
}

bool isApart() { return s_isApart; }

void releaseTime(bool& stopsTime) {
    if (stopsTime && s_isApart) {
        stopsTime = false;
        CfGameManager::setTimeStop(false);
    }
}

void forget(const CfObject* player) {
    if (player == nullptr) {
        return;
    }
    CfEnumListHolder holder;
    holder.get()->startEnumObjects(CfObjEnumList::ENUM_ENE, 0);
    for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
        if (CfObjectActor* enemy = getObjectActor(holder.get()->getObjectAt(i))) {
            enemy->removeHateEntry(player->getObjectId());
            if (enemy->getTargetId() == player->getObjectId()) {
                enemy->setTargetId(0);
            }
        }
    }
}

bool isBusy(const CfObject* object) {
    if (player_menus::isReading(object)) {
        return true;
    }
    if (!s_isApart) {
        return isRunning();
    }
    const int index = findPart(object);
    return index >= 0 && runs(index);
}

bool isUntouchable(const CfObject* object) {
    return (s_isApart && isTalker(object)) || player_menus::isReading(object);
}

bool canBegin(const CfObject* player) {
    if (!fights::areSeparate()) {
        return true;
    }
    if (!CfGameManager::isPlayerReadyForEvent(0, false)) {
        return false; // the first player has just taken another character, which loads and would run the talk
    }
    for (int i = 0; i < kMaxCount; i++) {
        if (isUsed(i) && !isTalkerOf(i, player)) {
            return false;
        }
    }
    // The window of a chest or the like of the other one
    const bool isOwn = player_two::hasControls() == (player == CfGameManager::getPlayer(1));
    return isOwn || !CUIWindowManager::isInWay();
}

// For somebody who does not talk. In the frames after a talk it is still the current one, but no longer counts.
static bool isWindowInWay() {
    if (s_isApart) {
        const ObjectScope beside(nullptr);
        return CUIWindowManager::isInWay();
    }
    const OutsideScope outside;
    return CUIWindowManager::isInWay();
}

bool canTouch(const CfObject* player) {
    if (!fights::areSeparate()) {
        return true;
    }
    if (countUsed() == 0) {
        return canBegin(player);
    }
    for (int i = 0; i < kMaxCount; i++) {
        if (runs(i) && (isTalkerOf(i, player) || !s_isApart)) {
            return false;
        }
    }
    return !isWindowInWay();
}

bool canTalk(const CfObject* player, const CfObject* person) {
    if (person != nullptr && (person->mKindFlags & CfObject::KIND_POINT) != 0 && static_cast<const CfObjectPoint*>(person)->mIsGimmick != 0) {
        return canTouch(player);
    }
    if (!fights::areSeparate()) {
        return true;
    }
    if (countUsed() == 0) {
        return canBegin(player);
    }
    const int part = findPart(person);
    if (part >= 0 && runs(part)) {
        return false; // one at a time
    }
    for (int i = 0; i < kMaxCount; i++) {
        // Where the script of the residents waits for the end of a talk it does not see another one begin
        if (runs(i) && (isTalkerOf(i, player) || !s_isApart ||
                        !(s_talks[i].hasOwnThread || (getFlags(i) & GAME_FLAG_PARTY_TALK) != 0))) {
            return false;
        }
    }
    return !isWindowInWay();
}

u32 getBusyFlags() {
    const u32 flags = gmGameFlags & GAME_MASK_BUSY;
    return s_isApart ? flags & ~GAME_MASK_TALK : flags;
}

void noteThread(const VMThread* thread, const CfObject* object) {
    const int index = findPart(object);
    if (index < 0) {
        return;
    }
    const int last = findThread(thread);
    if (last != index) {
        if (last >= 0) {
            Talk& talk = s_talks[last];
            talk.threadCount = static_cast<int>(
                std::remove(talk.threadIds, talk.threadIds + talk.threadCount, thread->id) - talk.threadIds);
        }
        Talk& talk = s_talks[index];
        if (talk.threadCount < kMaxThreads) {
            talk.threadIds[talk.threadCount++] = thread->id;
        }
    }
    if (s_isInThread) {
        change(index); // from here on it is about the talk
    }
}

bool isThread(const VMThread* thread) { return findThread(thread) >= 0; }

CfObjectActor* getScriptPlayer(const VMThread* thread) {
    CfObjectActor* talker = getTalkerAt(findThread(thread));
    return talker != nullptr ? talker : static_cast<CfObjectActor*>(CfGameManager::getPlayer(0));
}

Scope::Scope(int next) : mPrevious(s_current) { change(next); }

Scope::~Scope() { change(mPrevious); }

TalkScope::TalkScope(int index) : Scope(isUsed(index) ? index : kOutside) {}

WindowScope::WindowScope(u32 id) : Scope(findId(id) >= 0 ? findId(id) : s_current) {}

ObjectScope::ObjectScope(const CfObject* object)
    : Scope(findPart(object) >= 0 ? findPart(object) : s_isApart ? kBeside : s_current) {}

bool ObjectScope::isBeside() { return s_current == kBeside || (s_current >= 0 && !runs(s_current) && isRunning()); }

OutsideScope::OutsideScope() : Scope(kOutside) {}

bool isOpen(u32 id) { return findId(id) >= 0; }

bool isRunningWith(u32 id) {
    const int index = findId(id);
    return index >= 0 && runs(index);
}

bool isCurrent(u32 id) {
    const int index = findId(id);
    // A window that is still closing after its talk is not one of another talk
    return s_current < 0 ? s_current == kOutside || index < 0 || !runs(index) : id == 0 || index == s_current;
}

bool isSameTalk(u32 id, u32 other) {
    if (!fights::areSeparate()) {
        return true;
    }
    // One may just have ended, whose windows still close
    return id != 0 && other != 0 ? id == other : countRunning() < 2 || id == other;
}

} // namespace talks
} // namespace cf
