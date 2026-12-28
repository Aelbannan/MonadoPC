// See Talks.hpp.

#include <types.h>

#include "kyoshin/cf/Talks.hpp"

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
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"
#include "monolib/scn/SplitScreen.hpp"

#include <algorithm>
#include <iterator>

namespace cf {
namespace talks {
namespace {

constexpr f32 kWeighInRange = 25.0f; // in meters
constexpr int kFramesAfter = 3;      // scripts see the end of the talk a little later
constexpr int kMaxSpeakers = 8;
constexpr int kMaxThreads = 4;

struct Talk {
    CfObjectImplWalker* host;
    u32 hostId;
    u32 talkerId; // 0: no talk
    u32 speakerIds[kMaxSpeakers]; // the partner first
    u32 threadIds[kMaxThreads]; // the scripts that have noticed the talk
    int threadCount;
    int framesAfter;
    bool hidesOthers;
};

Talk s_talk = {};
bool s_isApart = false;
bool s_isMasked = false;
u32 s_maskedFlags = 0;

void mask() {
    s_maskedFlags = gmGameFlags & GAME_MASK_TALK;
    gmGameFlags &= ~GAME_MASK_TALK;
    s_isMasked = true;
}

void unmask() {
    gmGameFlags |= s_maskedFlags;
    s_isMasked = false;
}

// Whether the object takes part in the talk.
bool isPart(const CfObject* object) {
    if (object == nullptr) {
        return false;
    }
    if (isTalker(object) || isSpeaker(object)) {
        return true;
    }
    // Those that a script has called to it
    CfObject* other = const_cast<CfObject*>(object);
    return (object->isKind(CfObject::KIND_NPC) || object->isKind(CfObject::KIND_POINT) ||
            object->isKind(CfObject::KIND_ATTR)) &&
           (other->checkObjState(ACTOR_STATE_TALK) != 0 || other->checkObjFlags(ACTOR_WANTS_TALK) != 0 ||
            other->checkObjFlags(ACTOR_KEEPS_TALK) != 0);
}

// The rest goes on from now on: enemies that were after the talker have to look for somebody else, and whoever has faded
// out comes back, when the second person has joined in the middle of the talk.
void leaveOthers() {
    CfEnumListHolder holder;
    holder.get()->startEnumObjects(CfObjEnumList::ENUM_ENE | CfObjEnumList::ENUM_NPC, 0);
    for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
        CfObject* object = holder.get()->getObjectAt(i);
        CfObjectActor* enemy = object->isKind(CfObject::KIND_ENE) ? getObjectActor(object) : nullptr;
        if (enemy != nullptr) {
            enemy->removeHateEntry(s_talk.talkerId);
            if (enemy->getTargetId() == s_talk.talkerId) {
                enemy->setTargetId(0);
            }
        }
        CfObjectMove* other = getMoveObject(object);
        if (s_talk.hidesOthers && other != nullptr && (other->mObjectFlags & CfObject::OBJ_VISIBLE) != 0) {
            other->fadeIn(20.0f);
        }
    }
    s_talk.hidesOthers = false;
}

} // namespace

void begin(CfObjectImplWalker* host, CfObjectActor* talker, CfObject* partner) {
    s_talk = {};
    s_talk.host = host;
    s_talk.hostId = host->mActor->getObjectId();
    s_talk.talkerId = talker->getObjectId();
    s_talk.hidesOthers = !fights::areSeparate() || !CSplitScreen::isActive();
    s_isApart = false; // until the next frame
    addSpeaker(partner);
}

void clear() {
    s_talk = {};
    s_isApart = false;
}

void update() {
    if (s_talk.talkerId != 0) {
        s_talk.framesAfter = isRunning() ? 0 : s_talk.framesAfter + 1;
        if (s_talk.framesAfter > kFramesAfter || findObjectById(static_cast<int>(s_talk.talkerId)) == nullptr) {
            s_talk = {};
        }
    }
    const bool wasApart = s_isApart;
    s_isApart = fights::areSeparate() && isRunning() && getOwner() >= 0 && split_view::getTalkHalf() >= 0;
    if (s_isApart && !wasApart) {
        leaveOthers();
    }
}

bool isRunning() {
    const u32 flags = s_isMasked ? s_maskedFlags : static_cast<u32>(gmGameFlags & GAME_MASK_TALK);
    return (flags & GAME_FLAG_TALK_EVENT) != 0;
}

CfObjectActor* getTalker() {
    return s_talk.talkerId != 0 ? getObjectActor(findObjectById(static_cast<int>(s_talk.talkerId))) : nullptr;
}

bool isTalker(const CfObject* object) {
    return s_talk.talkerId != 0 && object != nullptr && object->getObjectId() == s_talk.talkerId;
}

int getOwner() {
    for (int i = 0; i < players::getCount(); i++) {
        if (isTalker(players::get(i))) {
            return i;
        }
    }
    return -1;
}

CfObjectImplWalker* getHost() {
    if (s_talk.talkerId != 0 && findObjectById(static_cast<int>(s_talk.hostId)) != nullptr) {
        return s_talk.host;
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
    if (s_talk.talkerId == 0 || object == nullptr || isTalker(object)) {
        return;
    }
    for (u32& id : s_talk.speakerIds) {
        if (id == 0 || id == object->getObjectId()) {
            id = object->getObjectId();
            return;
        }
    }
}

bool hidesOthers() { return s_talk.talkerId == 0 || s_talk.hidesOthers; }

bool isSpeaker(const CfObject* object) {
    return object != nullptr && std::find(std::begin(s_talk.speakerIds), std::end(s_talk.speakerIds),
                                          object->getObjectId()) != std::end(s_talk.speakerIds);
}

bool isApart() { return s_isApart; }

bool isBusy(const CfObject* object) { return isRunning() && (!s_isApart || isPart(object)); }

bool isUntouchable(const CfObject* object) { return s_isApart && isTalker(object); }

bool canBegin(const CfObject* player) {
    if (!fights::areSeparate()) {
        return true;
    }
    if (s_talk.talkerId != 0 && !isTalker(player)) {
        return false;
    }
    // The window of a chest or the like of the other one
    const bool isOwn = player_two::hasControls() == (player == CfGameManager::getPlayer(1));
    return isOwn || !CUIWindowManager::isBlocking(1);
}

u32 getBusyFlags() {
    const u32 flags = gmGameFlags & GAME_MASK_BUSY;
    return s_isApart ? flags & ~GAME_MASK_TALK : flags;
}

bool canWeighIn(CfObjectActor* member) {
    if (!fights::areSeparate()) {
        return true;
    }
    CfObjectActor* talker = getTalker();
    if (talker == nullptr || member == nullptr) {
        return true;
    }
    return member == talker ||
           (!member->isDead() && !CBattleManager::getInstance()->isBattleMember(member) &&
            (*member->getPosVector() - *talker->getPosVector()).lenSq() <= kWeighInRange * kWeighInRange);
}

void noteThread(const VMThread* thread) {
    if (s_talk.talkerId != 0 && !isThread(thread) && s_talk.threadCount < kMaxThreads) {
        s_talk.threadIds[s_talk.threadCount++] = thread->id;
    }
}

bool isThread(const VMThread* thread) {
    const u32* begin = s_talk.threadIds;
    const u32* end = begin + s_talk.threadCount;
    return s_talk.talkerId != 0 && std::find(begin, end, thread->id) != end;
}

CfObjectActor* getScriptPlayer(const VMThread* thread) {
    CfObjectActor* talker = isThread(thread) ? getTalker() : nullptr;
    return talker != nullptr ? talker : static_cast<CfObjectActor*>(CfGameManager::getPlayer(0));
}

OthersScope::OthersScope(const CfObject* object) : mIsActive(s_isApart && !s_isMasked && !isPart(object)) {
    if (mIsActive) {
        mask();
    }
}

OthersScope::~OthersScope() {
    if (mIsActive) {
        unmask();
    }
}

bool OthersScope::isActive() { return s_isMasked; }

HostScope::HostScope() : mIsActive(s_isMasked) {
    if (mIsActive) {
        unmask();
    }
}

HostScope::~HostScope() {
    if (mIsActive) {
        mask(); // what is left: the talk may have ended
    }
}

} // namespace talks
} // namespace cf
