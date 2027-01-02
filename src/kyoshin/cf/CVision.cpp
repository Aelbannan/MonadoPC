#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "kyoshin/cf/object/CActorParam.hpp"
#include "kyoshin/cf/CVision.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/Award.hpp"
#include "kyoshin/cf/CPartyGauge.hpp"
#include "kyoshin/cf/CfCamBase.hpp"
#include "kyoshin/CTaskGameEff.hpp"
#include "kyoshin/cf/CfMapItemManager.hpp"
#include <types.h>
#include <algorithm>
#include <utility>
#include <iterator>
#include "monolib/scn/CScn.hpp"
#include <PowerPC_EABI_Support/Runtime/MWCPlusLib.h>
#include <new>
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/CEquipChange.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/cf/object/CActorParamSkillTable.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/cf/CArtsSet.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CAIAction.hpp"
#include "kyoshin/CMapSounds.hpp"
#include "kyoshin/CfEnumListHolder.hpp"
#include "kyoshin/cf/chain/CChainTimer.hpp"
#include "kyoshin/cf/voice/CCharVoiceMan.hpp"
#include "kyoshin/menu/CMenuZeal.hpp"
#include "kyoshin/cf/CfSoundMan.hpp"
#include "kyoshin/cf/object/CfObjectModel.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectEff.hpp"
#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/CTaskEnvironment.hpp"
#include "kyoshin/CQuestData.hpp"
#include "kyoshin/menu/CMenuGetItemMulti.hpp"
#include "kyoshin/menu/CMenuVision.hpp"
#include "kyoshin/menu/CMenuBattleDamage.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/SplitView.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/BattleSwap.hpp" // PC version
#include "kyoshin/cf/CtrlPc.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"

using namespace cf;

// PC version: whether the vision takes the colour out of the object. The map is there for both halves of the screen.
static bool isGreyed(const cf::CfObject* object) {
    return !fights::isAnybodyLeftAlone() ||
           (!object->isKind(cf::CfObject::KIND_MAP) && !fights::isLeftAlone(object));
}

// name-guess: CVisionClassTableEntry. [first, last] effect-id pair.
struct CVisionClassTableEntry { u32 mFirst; u32 mLast; };

// name-guess. Effects of the slots of CVision::mEffects; createEffect reads the first column.
static const CVisionClassTableEntry visionEffectClassTable[4] = {
    {0xa1, 0xa2}, {0xa3, 0xa4}, {0xb8, 0xb8}, {0xbd, 0xbd}};

// Functions of other files without a header.
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/cf/TimeAttack.hpp" // PC version

// name-guess: a time given in frames at 30 per second.
static inline f32 getFrameTime(f32 frames) { return frames * (1.0f / 30.0f); }












// name-guess. Dead-stripped from retail, only inlined. Evidence: its -2.0f opens the pool.
bool isHighAboveFloor(cf::CfObjectActor* actor) {
    cf::CActParamAnimGame* target;
    if (actor == nullptr || (target = actor->mTarget[0]) == nullptr) {
        return true;
    }
    return target->mFloorPos.y - actor->getPosVector()->y < -2.0f;
}

cf::CVision::CVision() {

    this->mTime = 0.0f;
    this->mPrevTime = 0.0f;
    this->mStateTime = 0.0f;
    this->mStateStart = 0.0f;
    this->mIsTellUsed = 0;
    memset(mEffects, 0, sizeof(mEffects));

    setState(nullptr);
}


cf::CVision::~CVision() {
    clearAllEffects();
}



void cf::CVision::reset() {
    this->mTime = 0.0f;
    this->mPrevTime = 0.0f;
    this->mStateTime = 0.0f;
    this->mStateStart = 0.0f;
    this->mIsTellUsed = 0;

    this->setState(nullptr);

    this->clearAllEffects();

    for (int i = 0; i < 4; i++) {
        this->sub[i].reset();
    }

    for (int i = 0; i < 8; i++) {
        this->mSlots[i].reset();
    }
    // PC version
    std::fill(std::begin(mKept), std::end(mKept), KeptHp());
    mKeptMoves.clear();
    std::fill(std::begin(mSavedIds), std::end(mSavedIds), 0u);
    mLateActorIds.clear();
    fights::onInterruptionEnd(fights::VISION);
    fights::onInterruptionEnd(fights::SLOWDOWN);
}

// name-guess: share of the cast time that is left. Inlined into start, the copy here is stripped. Evidence: its -1.0f
// stands in the pool in front of the 1/30 of update.
f32 getVisionCastRate(CAttackParam* ref) {
    return ref->mCast ? ref->mCastLeft / ref->mCast : -1.0f;
}

// Every frame: turns the tiles whose time is up, then runs the state function and the two clocks of the state. Without
// a vision it only cleans up.
void CVision::update() {
    tryLateStart(); // PC version
    CVisionSub* sub = getActiveSub();
    if (sub == nullptr) {
        if (!mTileTimers.empty()) {
            mTileTimers.clear();
        }
        if (mState) {
            endState();
        }
        mIsTellUsed = 0;
        return;
    }
    if (cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_EVENT_STARTED) ||
        cf::CfGameManager::getInstance()->isEventRunning()) {
        return;
    }
    // PC version: those left alone play on, and what they do can take an actor of the vision off the map
    if (mState && !isState(&CVision::watchChanges) &&
        (getObjectActor(findObjectById(sub->mActorId)) == nullptr ||
         getObjectActor(findObjectById(sub->mTargetId)) == nullptr)) {
        endWithoutActor();
        return;
    }
    for (u32 i = 0; i < mTileTimers.size(); i++) {
        CVisionTileTimer& el = mTileTimers[i];
        el.mTimeLeft -= (1.0f / 30.0f) * gmScene->getFrameDelta();
        if (el.mTimeLeft <= 0.0f) {
            switch (el.mTile) {
            case 1: CMenuVision::showPictures(CMenuVision::PICTURE_ATTACKER); sub->mFlags |= cf::CVisionSub::VISION_TILE_1_TURNED; break;
            case 2: CMenuVision::showPictures(CMenuVision::PICTURE_ARTS); sub->mFlags |= cf::CVisionSub::VISION_TILE_2_TURNED; break;
            case 3: CMenuVision::showPictures(CMenuVision::PICTURE_TARGET); sub->mFlags |= cf::CVisionSub::VISION_TILE_3_TURNED; break;
            case 4: CMenuVision::showPictures(CMenuVision::PICTURE_DAMAGE); sub->mFlags |= cf::CVisionSub::VISION_TILE_4_TURNED; break;
            case 5: CMenuVision::showPictures(CMenuVision::PICTURE_TIME); sub->mFlags |= cf::CVisionSub::VISION_TILE_5_TURNED; break;
            }
            mTileTimers.erase(i);
            i--;
        }
    }

    if (mState) {
        f32 step = (1.0f / 30.0f) * gmScene->getFrameDelta();
        step *= mClockRate; // PC version
        mPrevTime = mTime;
        mTime += step;
        (this->*mState)();

        // The clock ticks once a second while the vision can be changed.
        if (isState(&CVision::watchChanges)) {
            if ((int)mPrevTime != (int)mTime) {
                cf::CfSoundMan::playSound(cf::CfSoundMan::RECORD_COMMON, 0x1c1, 0, 0,
                                               0.6f);
            }
        }
        if (mStateStart != mTime) {
            mStateTime += step;
        }

        if (getActiveSub() == nullptr) {
            for (int pi = 0; pi < 3; pi++) {
                cf::CfObjectActor* p =
                    getObjectActor(
                        cf::CfGameManager::getPlayer(pi));
                if (p != nullptr) {
                    p->ring.mFlags &= ~cf::CAIActionRing::RING_MARKED;
                }
            }
            setState(nullptr);
        }
    }
}



// Shows the still picture of the vision: no colour, muffled sound, no voices.
inline void CVision::showStill() { // name-guess
    // PC version: the picture and the sound of whom the vision leaves alone stay as they are
    const bool isForAll = !fights::isAnybodyLeftAlone();
    if (isForAll && CTaskEnvironment::getInstance() != nullptr) {
        CTaskEnvironment* env = CTaskEnvironment::getInstance();
        env->mMonochrome = 1;
    }
    this->createEffect(1);
    if (isForAll) {
        cf::CfSoundMan::applyFxSendAll(0, FxSoundSlot::FX_DELAY, 0.5f);
        cf::CfSoundMan::applyFxSendAll(1, FxSoundSlot::FX_REVERB, 0.5f);
        cf::CCharVoiceMan::setVoicePause(1);
    }
    setState(&CVision::showAttacker);
}

void CVision::stopTime() {
    CVisionSub* sub = getActiveSub();
    CActorParam* actor = static_cast<CActorParam*>(getObjectActor(findObjectById(sub->mActorId)));
    CActorParam* target = static_cast<CActorParam*>(getObjectActor(findObjectById(sub->mTargetId)));
    if (actor == nullptr || target == nullptr) {
        this->end(1);
        return;
    }
    // Testing mStateTime directly, here and in the states below, changes the code.
    bool atBase = mStateTime == 0.0f;
    if (atBase) {
        if (const split_view::ShotScope shot; shot.isShown()) { // PC version
            cf::CfCamFollow::saveFollowState(nullptr);
        }
        CBattleManager::getInstance()->resetTimeScale();
    }
    if (isStateTimeReached(0.0f)) {
        CBattleManager::getInstance()->applyTimeScale(0.5f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
            cf::CBattleManager::TIME_SCALE_ACTORS);
    }
    if (isStateTimeReached(0.5f)) {
        CBattleManager::getInstance()->applyTimeScale(0.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
            cf::CBattleManager::TIME_SCALE_ACTORS);
    }
    if (isStateTimeReached(0.5f)) {
        this->createEffect(0);
        cf::CfSoundMan::playSound(cf::CfSoundMan::RECORD_COMMON, 0x1be, 0, 0, 0.6f);
    }
    if (isStateTimeReached(getFrameTime(25.0f))) {
        {
            CfEnumListHolder vdlist;
            vdlist.get()->startEnumObjects(cf::CfObjEnumList::ENUM_MAP | cf::CfObjEnumList::ENUM_PC |
                    cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, 0);
            u32 i = 0;
            while (i < vdlist.get()->mObjList.mCount) {
                cf::CfObjectModel* obj = dynamic_cast<cf::CfObjectModel*>(vdlist.get()->getObjectAt(i));
                if (obj == nullptr) {
                    this->end(1);
                    return;
                }
                u32 id = obj->mObjectId;
                if (sub->mActorId != id && sub->mTargetId != id && isGreyed(obj)) {
                    obj->setMono(1);
                }
                i++;
            }
        }
        showStill();
    }
    if (actor->isDead() ||
        target->isDead()) {
        this->endState();
    }
}



void CVision::waitZeal() {
    CVisionSub* sub = getActiveSub();
    if (sub->mFlags & cf::CVisionSub::VISION_ZEAL) {
        CActorParam* actor = static_cast<CActorParam*>(getObjectActor(findObjectById(sub->mActorId)));
        CActorParam* target = static_cast<CActorParam*>(getObjectActor(findObjectById(sub->mTargetId)));
        if (actor == nullptr || target == nullptr) {
            this->end(1);
            return;
        }
        bool atBase = mStateTime == 0.0f;
        if (atBase) {
            CBattleManager::getInstance()->applyTimeScale(0.01f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
                cf::CBattleManager::TIME_SCALE_ACTORS);
        }
        // PC version: the player has left, the button is the first one's
        if (mZealPlayer > 0 && players::get(mZealPlayer) == nullptr) {
            mZealPlayer = 0;
            CMenuZeal* menu = CMenuZeal::findByKind(CMenuZeal::KIND_VISION);
            if (menu != nullptr) {
                menu->reassignSlot(0);
            }
        }
        if (isStateTimeReached(1.0f)) {
            CUICfManager::createZealMenu(CMenuZeal::KIND_VISION, 1.0f, players::getSlot(mZealPlayer));
        }
        pressZeal();
        if (sub->mFlags & cf::CVisionSub::VISION_ZEAL_DONE) {
            setState(&CVision::stopTimeAfterZeal);
        }
        if (isStateTimeReached(2.0f)) {
            setState(&CVision::failZeal);
        }
        if (actor->isDead() ||
            target->isDead()) {
            this->endState();
        }
    }
}



// PC version: the button of another player than the first one, whose controller reads it itself (CtrlRemote),
// or player 0 while swapped in via battle_swap (when CtrlRemote is handed to AI).
void CVision::pressZeal() {
    const int zealSlot = players::getSlot(mZealPlayer);
    CMenuZeal* menu = zealSlot >= 0 ? CMenuZeal::getInstance(zealSlot) : CMenuZeal::getInstance();
    const bool handledHere = mZealPlayer > 0 || (mZealPlayer == 0 && battle_swap::isSwapped());
    if (!handledHere || menu == nullptr || menu->mKind != CMenuZeal::KIND_VISION ||
        (player_two::getPressesOf(mZealPlayer) & getPadConfigEntry(BUTTON_PROMPT)) == 0) {
        return;
    }
    const int result = menu->getZealResult();
    if (result == CMenuZeal::RESULT_GOOD || result == CMenuZeal::RESULT_BEST) {
        getActiveSub()->mFlags |= cf::CVisionSub::VISION_ZEAL_DONE;
    }
}

void CVision::stopTimeAfterZeal() {
    CActorParam* actor = nullptr;
    CActorParam* target = nullptr;
    CVisionSub* sub = getActiveSub();
    actor = static_cast<CActorParam*>(getObjectActor(findObjectById(sub->mActorId)));
    target = static_cast<CActorParam*>(getObjectActor(findObjectById(sub->mTargetId)));
    if (actor == nullptr || target == nullptr) {
        this->end(1);
        return;
    }
    bool atBase = mStateTime == 0.0f;
    if (atBase) {
        mtl::ALLOC_HANDLE mem = mtl::MemManager::getHandleMEM2();
        CTaskGame::playVoice(1, 0x12f, 0.9f, (u32)mem, 2, 1);
    }
    if (isStateTimeReached(0.0f)) {
        CBattleManager::getInstance()->applyTimeScale(0.5f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
            cf::CBattleManager::TIME_SCALE_ACTORS);
    }
    if (isStateTimeReached(0.5f)) {
        CBattleManager::getInstance()->applyTimeScale(0.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
            cf::CBattleManager::TIME_SCALE_ACTORS);
    }
    if (isStateTimeReached(0.5f)) {
        this->createEffect(0);
        cf::CfSoundMan::playSound(cf::CfSoundMan::RECORD_COMMON, 0x1be, 0, 0, 0.6f);
        if (const split_view::ShotScope shot; shot.isShown()) { // PC version
            cf::CfGameManager::createFollowCamera(0, 0, 0);
        }
    }
    if (isStateTimeReached(getFrameTime(25.0f))) {
        {
            CfEnumListHolder vdlist;
            vdlist.get()->startEnumObjects(cf::CfObjEnumList::ENUM_MAP | cf::CfObjEnumList::ENUM_PC |
                    cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, cf::CfObjEnumList::ENUM_OPT_NOT_READY);
            u32 i = 0;
            while (i < vdlist.get()->mObjList.mCount) {
                cf::CfObjectModel* obj = dynamic_cast<cf::CfObjectModel*>(vdlist.get()->getObjectAt(i));
                if (obj == nullptr) {
                    this->end(1);
                    return;
                }
                u32 id = obj->mObjectId;
                if (sub->mActorId != id && sub->mTargetId != id && isGreyed(obj)) {
                    obj->setMono(1);
                }
                i++;
            }
        }
        showStill();
    }
    if (actor->isDead() ||
        target->isDead()) {
        this->endState();
    }
}



void CVision::failZeal() {
    bool atBase = mStateTime == 0.0f;
    if (atBase) {
        this->createEffect(3);
        mtl::ALLOC_HANDLE mem = mtl::MemManager::getHandleMEM2();
        CTaskGame::playVoice(1, 0x130, 0.9f, (u32)mem, 2, 1);
    }
    if (const split_view::ShotScope shot; isStateTimeReached(0.5f) && shot.isShown()) { // PC version
        cf::CfGameManager::createFollowCamera(0, 0, 0);
        cf::CfCamFollow::restoreFollowState(nullptr);
    }
    if (isStateTimeReached(3.0f)) {
        this->end(0);
    }
}



void CVision::showAttacker() {
    CVisionSub* sub = getActiveSub();
    if (sub == nullptr) {
        this->end(1);
        return;
    }
    cf::CfObjectActor* actor = getObjectActor(findObjectById(sub->mActorId));
    cf::CfObjectActor* target = getObjectActor(findObjectById(sub->mTargetId));
    if (actor == nullptr || target == nullptr) {
        this->end(1);
        return;
    }
    bool atBase = mStateTime == 0.0f;
    if (atBase) {
        if (sub->mFlags & cf::CVisionSub::VISION_FATAL) {
            sub->mArts->mCastLeft = 4.0f;
        } else {
            sub->mArts->mCastLeft = 2.0f;
        }
        // PC version: not in a half of the screen
        if ((sub->mFlags & cf::CVisionSub::VISION_FATAL) && !fights::isAnybodyLeftAlone()) {
            cf::CfGameManager::createPlayerCamera(0x26, 0);
        }
        cf::CfSoundMan::playSound(cf::CfSoundMan::RECORD_COMMON, 0x1bf, 0, 0, 0.6f);
    }
    if (isStateTimeReached(0.0f)) {
        actor->setActSpeed(1.0f);
        if (sub->mFlags & cf::CVisionSub::VISION_FATAL) {
            actor->setActBranch(1);
            actor->startAct(cf::ACTION_CAST, 1, -1, 1);
        } else {
            actor->startAct(cf::ACTION_IDLE, 1, -1, 1);
        }
        actor->setActorStatus(cf::ACTOR_STATE_HELD);
        if (actor != target) {
            target->setActSpeed(1.0f);
            target->startAct(cf::ACTION_IDLE, 1, -1, 1);
            target->setActorStatus(cf::ACTOR_STATE_HELD);
            target->ring.mFlags |= cf::CAIActionRing::RING_STOPPED;
        }
        if (target->mKindFlags & cf::CfObject::KIND_PC) {
            if (isHighAboveFloor(target)) {
                this->end(1);
            }
        }
    }
    if (isStateTimeReached(getFrameTime(10.0f))) {
        CMenuVision::showPictures(CMenuVision::PICTURE_ATTACKER);
    }
    if (actor->readActionScale() == 0.0f) {
        setState(&CVision::showArts);
    }
}



void CVision::showArts() {
    CVisionSub* sub = getActiveSub();
    cf::CfObjectActor* target = getObjectActor(findObjectById(sub->mTargetId));
    if (target->mKindFlags & cf::CfObject::KIND_PC) {
        if (isHighAboveFloor(target)) {
            this->end(1);
        }
    }
    if (isStateTimeReached(getFrameTime(5.0f))) {
        CBattleManager::getInstance()->applyTimeScale(0.0f, cf::CBattleManager::TIME_SCALE_VISION |
            cf::CBattleManager::TIME_SCALE_VISION_EFFECTS);
    }
    if (isStateTimeReached(getFrameTime(5.0f))) {
        CMenuVision::showPictures(CMenuVision::PICTURE_ARTS);
    }
    if (isStateTimeReached(0.5f)) {
        setState(&CVision::showTarget);
    }
}



void CVision::showTarget() {
    if (isStateTimeReached(getFrameTime(10.0f))) {
        CMenuVision::showPictures(CMenuVision::PICTURE_TARGET);
    }
    if (isStateTimeReached(getFrameTime(40.0f))) {
        setState(&CVision::playAttack);
    }
}



void CVision::playAttack() {
    if (isStateTimeReached(0.0f)) {
        cf::CBattleManager::getInstance()->applyTimeScale(1.0f, cf::CBattleManager::TIME_SCALE_EFFECT_TASK);
        cf::CBattleManager::getInstance()->applyTimeScale(1.0f, cf::CBattleManager::TIME_SCALE_VISION |
            cf::CBattleManager::TIME_SCALE_VISION_EFFECTS);
    }
    if (isStateTimeReached(10.0f)) {
        this->endState();
    }
}



// name-guess
// Reports a hit of `obj` on `other`. While the vision plays the attack it adds the move to those of the vision; when
// the attack was already under way it ends the vision.
void CVision::onHit(cf::CfObjectActor* obj, cf::CfObjectActor* other) {
    StateFunc state = mState;
    if (!state) {
        return;
    }
    CVisionSub* sub = getActiveSub();
    cf::CfObjectActor* visionActor = getObjectActor(findObjectById(sub->mActorId));
    if (visionActor == nullptr) {
        this->end(1);
        return;
    }
    if (obj != visionActor) {
        return;
    }

    if (isState(&CVision::playAttack) || isState(&CVision::showDamage)) {
        cf::CActorMove* src = obj->getMove();
        int slot = obj->getMoveIndex();
        sub->mMoves[slot] = *src;
        if (obj->getMoveIndex() == 0) {
            sub->mMove = *obj->getMove();
            cf::CActorMove& base = sub->mMove;
            if (base.getRoundedDamage() <= 0) {
                base.mDamage = 0.0f;
            }
        } else {
            cf::CActorMove* d = obj->getMove();
            if (d->mFlags[0].flags & cf::CActorMove::RESULT_SET) {
                sub->mMove.mFlags[0].flags |= d->mFlags[0].flags;
            } else {
                sub->mMove.mFlags[1].flags |= d->mFlags[0].flags;
            }
        }
        if (obj->getMoveIndex() > 0 &&
            obj->getMove()->getRoundedDamage() > 0) {
            sub->mMove.mDamage += obj->getMove()->getRoundedDamage();
        }
        if (other->isDead() || (obj->getMove()->mFlags[1].flags & cf::CActorMove::MOVE_DEFEATED)) {
            sub->mFlags |= cf::CVisionSub::VISION_TARGET_DIES;
        }

        setState(&CVision::showDamage);
    } else if (isState(&CVision::watchChanges)) {
        sub->reset();
    } else if (isState(&CVision::carryOut)) {
    }
}



void CVision::showDamage() {
    CVisionSub* sub = getActiveSub();
    cf::CfObjectActor* visionActor = getObjectActor(findObjectById(sub->mActorId));
    if (visionActor == nullptr) {
        end(1);
        return;
    }
    bool atBase = mStateTime == 0.0f;
    if (atBase) {
        visionActor->ring.mFlags |= cf::CAIActionRing::RING_STOPPED;
    }
    cf::CActorMove* move = visionActor->getSelectedMove();
    cf::CAttackParam* arts = move->mArts;
    u8 hitCount = arts->mDmgTime;
    s32 hitIndex = visionActor->getMoveIndex();
    // Whether all hits of the art are done.
    int isLastHit = hitCount <= hitIndex;

    if (isStateTimeReached(0.0f)) {
        if (isLastHit && fights::isAnybodyLeftAlone()) {
            // PC version: only the two and the clock of this state, until it stops them
            mClockRate = 0.25f;
            CBattleManager::getInstance()->applyTimeScale(mClockRate, cf::CBattleManager::TIME_SCALE_VISION |
                cf::CBattleManager::TIME_SCALE_VISION_EFFECTS);
        } else if (isLastHit) {
            CBattleManager::getInstance()->setTimeScale(0.25f, 0.415f, CBattleManager::TIME_SCALE_SCENE);
        }
    }
    if (isStateTimeReached(0.0f)) {
        CMenuVision::showPictures(CMenuVision::PICTURE_DAMAGE);
    }
    if (isStateTimeReached(0.415f)) {
        if (isLastHit) {
            CBattleManager::getInstance()->applyTimeScale(0.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
                cf::CBattleManager::TIME_SCALE_ACTORS);
        }
    }
    if (isStateTimeReached(0.415f)) {
        // Wait for the other hits.
        if (!isLastHit) {
            if (!visionActor->isDead()) {
                return;
            }
        }
        setState(&CVision::showTime);
    }
}



// Sets how long the vision gives the party: 8 seconds, 12 for arts of type 1, more by SKILL_VISION_TIME_UP.
void CVision::showTime() {
    CVisionSub* sub = getActiveSub();
    if (isStateTimeReached(0.0f)) {
        f32 seconds = 8.0f;
        if (sub->getArts() != nullptr) {
            if (sub->getArts()->getArtsType() == 1) {
                seconds = 12.0f;
            }
        }
        for (int i = 0; i < 3; i++) {
            CActorParam* p = static_cast<CActorParam*>(getObjectActor(cf::CfGameManager::getPlayer(i)));
            if (p != nullptr && p->getSkillTable() != nullptr) {
                s32 out;
                if (p->getSkillTable()->GetSum(cf::SKILL_VISION_TIME_UP, &out)) {
                    seconds += out;
                }
            }
        }
        if (sub->mFlags & cf::CVisionSub::VISION_FATAL) {
            seconds = sub->mArts->mCast;
        }
        if (CBattleManager::getInstance()->checkFlag(cf::CBattleManager::BATTLE_FLAG_VISION_TIME_4) != 0) {
            seconds = 4.0f;
        }
        if (CBattleManager::getInstance()->checkFlag(cf::CBattleManager::BATTLE_FLAG_VISION_TIME_300) != 0) {
            seconds = 300.0f;
        }
        sub->mTimeMax = seconds;
        CMenuVision::showPictures(CMenuVision::PICTURE_TIME);
    }
    if (isStateTimeReached(getFrameTime(10.0f))) {
        setState(&CVision::restoreBattle);
    }
}




void CVision::restoreBattle() {
    if (isStateTimeReached(0.0f)) {
        this->createEffect(2);
        cf::CfSoundMan::stopSound(cf::CfSoundMan::RECORD_COMMON, 0x1bf, 0);
        cf::CfSoundMan::playSound(cf::CfSoundMan::RECORD_COMMON, 0x1c0, 0, 0, 0.6f);
    }
    if (isStateTimeReached(getFrameTime(10.0f))) {
        {
            CfEnumListHolder vdlist;
            vdlist.get()->startEnumObjects(cf::CfObjEnumList::ENUM_MAP | cf::CfObjEnumList::ENUM_PC |
                    cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, 0);
            u32 i = 0;
            while (i < vdlist.get()->mObjList.mCount) {
                cf::CfObjectModel* obj = dynamic_cast<cf::CfObjectModel*>(vdlist.get()->getObjectAt(i));
                if (obj == nullptr) {
                    this->end(1);
                    return;
                }
                obj->setMono(0);
                i++;
            }
        }
        if (CTaskEnvironment::getInstance() != nullptr) {
            CTaskEnvironment* env = CTaskEnvironment::getInstance();
            env->mMonochrome = 0;
        }
        this->restoreActors();
        this->clearEffect(1);
        if (const split_view::ShotScope shot; shot.isShown()) { // PC version
            cf::CfGameManager::createFollowCamera(0, 0, 0);
            cf::CfCamFollow::restoreFollowState(nullptr);
        }
    }
    if (isStateTimeReached(getFrameTime(20.0f))) {
        setState(&CVision::resumeBattle);
    }
}



// The vision has been shown: the battle goes on, and both actors are let go. name-guess
void CVision::resumeBattle() {
    CVisionSub* sub = getActiveSub();
    cf::CfObjectActor* visionActor = getObjectActor(findObjectById(sub->mActorId));
    cf::CfObjectActor* target = getObjectActor(findObjectById(sub->mTargetId));
    bool atBase = mStateTime == 0.0f;
    if (atBase) {
        visionActor->clearHoldFlags();
    }
    if (isStateTimeReached(0.0f)) {
        CBattleManager::getInstance()->applyTimeScale(0.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
            cf::CBattleManager::TIME_SCALE_ACTORS);
    }
    if (isStateTimeReached(0.0f)) {
        CBattleManager::getInstance()->applyTimeScale(1.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
            cf::CBattleManager::TIME_SCALE_ACTORS | cf::CBattleManager::TIME_SCALE_EFFECT_TASK);
        visionActor->ring.mFlags &= ~cf::CAIActionRing::RING_STOPPED;
        visionActor->mObjectState->clearObjState(cf::ACTOR_STATE_HELD);
        if (visionActor != target) {
            target->ring.mFlags &= ~cf::CAIActionRing::RING_STOPPED;
            target->mObjectState->clearObjState(cf::ACTOR_STATE_HELD);
        }
        sub->mArts->mCastLeft = sub->getTimeLeft();
        this->endState();
    }
}





// The time in which the player can change the vision.
void CVision::watchChanges() {
    if (CBattleManager::getInstance() &&
        &CBattleManager::getInstance()->mVision) {
        CBattleManager::getInstance()->mVision.checkChanges(nullptr, nullptr);
    }
}



// The enemy carries out the attack that was foreseen: on the first frame it starts the action again and queues the
// tiles, 2.5 seconds later the battle goes on.
void CVision::carryOut() {
    CVisionSub* sub = getActiveSub();
    if (sub == nullptr) {
        return;
    }
    cf::CfObjectActor* visionActor = getObjectActor(findObjectById(sub->mActorId));
    if (visionActor == nullptr) {
        this->end(1);
        return;
    }

    bool atBase = mStateTime == 0.0f;
    if (atBase) {
        // PC version
        fights::onInterruptionStart(fights::VISION, visionActor, nullptr, (sub->mFlags & cf::CVisionSub::VISION_FATAL) != 0);
        CBattleManager::getInstance()->applyTimeScale(0.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
            cf::CBattleManager::TIME_SCALE_ACTORS | cf::CBattleManager::TIME_SCALE_EFFECT_TASK);
        sub->mFlags |= cf::CVisionSub::VISION_CARRIED_OUT;
        visionActor->rebootAction();
        cf::CAIActionSlot p;
        cf::CAttackParam* src = sub->mArts;
        if (src != nullptr) {
            u8 id = src->mIdx;
            p.setAction(cf::CAIActionEntry::AI_ACTION_OTHER_ATTACK_ARTS, id, 0);
        } else {
            p.setAction(cf::CAIActionEntry::AI_ACTION_RANDOM_ATTACK_ARTS, -1, 0);
        }
        visionActor->pushActionFront(&p);
        visionActor->startAct(cf::ACTION_IDLE, 0, -1, 1);
        if (visionActor->fetchAction(&p) == 0) {
            visionActor->clearHoldFlags();
            CBattleManager::getInstance()->applyTimeScale(1.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
                cf::CBattleManager::TIME_SCALE_ACTORS | cf::CBattleManager::TIME_SCALE_EFFECT_TASK);
            fights::onInterruptionEnd(fights::VISION); // PC version
            setState(&CVision::watchChanges);
            return;
        }

        visionActor->getMove()->mTargetId = p.mTargetId;
        visionActor->getMove()->mArts = p.mArts;
        visionActor->getMove()->mFlags[1].flags &= ~(cf::CActorMove::MOVE_ARTS | cf::CActorMove::MOVE_TALENT_ARTS);
        if (p.mArts->mFlags & cf::CAttackParam::ARTS_FLAG_TALENT) {
            visionActor->getMove()->mFlags[1].flags |= cf::CActorMove::MOVE_TALENT_ARTS | cf::CActorMove::MOVE_SET;
        } else {
            visionActor->getMove()->mFlags[1].flags |= cf::CActorMove::MOVE_ARTS | cf::CActorMove::MOVE_SET;
        }
        sub->mTargetId = p.mTargetId;
        sub->mArts = p.mArts;

        visionActor->clearHoldFlags();
        f32 outC;
        s32 out8;
        CBattleManager::getInstance()->previewBattleDamage(sub, visionActor, &outC, &out8);
        sub->mTimeMax = 0.0f;

        // The tiles turn one after another; the first one only when it is not turning already.
        f32 t = 0.5f;
        if (!CMenuVision::isPictureShown(CMenuVision::PICTURE_ATTACKER)) {
            this->mTileTimers.push_back(CVisionTileTimer(1, t, 0));
            t += 0.5f;
        }
        this->mTileTimers.push_back(CVisionTileTimer(2, t, 0));
        t += 0.5f;
        this->mTileTimers.push_back(CVisionTileTimer(3, t, 0));
        t += 0.5f;
        this->mTileTimers.push_back(CVisionTileTimer(4, t, 0));
        t += 0.5f;
        this->mTileTimers.push_back(CVisionTileTimer(5, t, 0));
    }

    if (isStateTimeReached(2.5f)) {
        CBattleManager::getInstance()->applyTimeScale(1.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
            cf::CBattleManager::TIME_SCALE_ACTORS | cf::CBattleManager::TIME_SCALE_EFFECT_TASK);
        fights::onInterruptionEnd(fights::VISION); // PC version
        setState(&CVision::watchChanges);
    }
}



// Lets the enemy of the vision act at once when it has one of the statuses 0x113 to 0x115. Returns 1 when it does.
int CVision::tryCarryOut(cf::CfObjectActor* obj) {
    if (!mState) {
        return 0;
    }
    if ((obj->mKindFlags & cf::CfObject::KIND_ENE) == 0) {
        return 0;
    }
    CVisionSub* sub = getActiveSub();
    if (sub == nullptr) {
        return 0;
    }
    if (obj->mObjectId != sub->mActorId) {
        return 0;
    }
    if (!obj->isStatusActive(cf::BATTLE_STATUS_ENEMY_REGENERATION) &&
        !obj->isStatusActive(cf::BATTLE_STATUS_ENEMY_EVASION) &&
        !obj->isStatusActive(0x115)) {
        return 0;
    }
    if ((sub->mFlags & cf::CVisionSub::VISION_CHANGED) == 0) {
        return 0;
    }
    // PC version: not beside something else that stops the time for others
    if (fights::isAnybodyLeftAlone() && (CBattleManager::getInstance()->isChainActive() ||
                                         CBattleManager::getInstance()->mVisionTell.isRunning())) {
        return 0;
    }
    setState(&CVision::carryOut);
    return 1;
}



// Shows a vision of the move `move` that `obj` is about to make, when it is dangerous enough and nothing forbids one.
// Returns 1 unless it is forbidden or can't start: also for a move that is not dangerous.
int CVision::tryStart(cf::CfObjectActor* obj, cf::CActorMove* move) {
    if ((obj->mKindFlags & cf::CfObject::KIND_ENE) == 0) {
        return 0;
    }
    if (obj->isDead()) {
        return 0;
    }
    if (CActParamAnim::isVisionForbidden() != 0) {
        return 0;
    }
    // PC version: an enemy that goes on while something else stops the time. What it does cannot be foreseen now, but
    // of an art that ends the game the players must know.
    if (fights::isLeftAlone(obj) && move->mArts != nullptr &&
        (move->mArts->mFlags & cf::CAttackParam::ARTS_FLAG_FATAL_VISION)) {
        addLate(obj);
        return 0;
    }
    if (CBattleManager::getInstance()->isChainActive()) {
        return 0;
    }
    if (CBattleManager::getInstance()->mVisionTell.mState != cf::CVisionTell::STATE_IDLE) {
        return 0;
    }
    if (cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_EVENT_STARTED) ||
        cf::CfGameManager::getInstance()->isEventRunning()) {
        return 0;
    }
    if (cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_GAME_OVER)) {
        return 0;
    }
    if (CBattleManager::getInstance()->checkFlag(cf::CBattleManager::BATTLE_FLAG_NO_VISION) != 0) {
        return 0;
    }
    if (CMenuGetItemMulti::isForEverybody()) {
        return 0;
    }

    // Not while another vision is shown.
    StateFunc state = mState;
    if (state) {
        if (!isState(&CVision::watchChanges) && !isState(&CVision::carryOut)) {
            return 0;
        }
    }

    cf::CAttackParam* arts = move->mArts;
    cf::CfObjectActor* target = getObjectActor(findObjectById(move->mTargetId));
    if (target == nullptr || arts == nullptr) {
        return 0;
    }
    cf::CfObjectActor* player = getObjectActor(cf::CfGameManager::getPlayer(0));
    if (player == nullptr) {
        return 0;
    }
    // PC version: another player who stands can see it, a fatal one wherever they are
    if (player->isDead() && ((arts->mFlags & cf::CAttackParam::ARTS_FLAG_FATAL_VISION)
                                 ? players::findOther(player, false) == nullptr
                                 : fights::findViewer(obj, target) < 0)) {
        return 0;
    }

    int isDangerous = 0;
    if (CBattleManager::getInstance()->checkFlag(cf::CBattleManager::BATTLE_FLAG_VISION_ALWAYS) == 0) {
        // Only after the tutorial, with Shulk in the party and holding his own weapon type, and not in some
        // parts of the story.
        bool bitClear = getGameFlag(FLAG_TUTORIAL_VISION) == 0;
        if (bitClear) {
            return 0;
        }
        u32 scenario = getGameFlag(FLAG_SCENARIO);
        int type;
        int index;
        s32 ok = cf::CtrlObjectParamWork::getSlots()->findGroupIndex(1, &type, &index);
        if (ok == 0 && (int)scenario != 0x166) {
            return 0;
        }
        if (cf::CtrlObjectParamWork::getCharEntry(cf::CHARA_SHULK)->readWeaponType() != 0) {
            return 0;
        }
        if ((int)scenario <= 0x1f) {
            return 0;
        }
        if ((int)scenario > 0x16a && (int)scenario < 0x178) {
            return 0;
        }
    } else {
        if (!arts->mAtkType == true) {
            return 0;
        }
    }

    // Not for a member that is falling.
    if (target->mKindFlags & cf::CfObject::KIND_PC) {
        if (isHighAboveFloor(target)) {
            return 0;
        }
    }

    // Always for some arts, by the flag of the battle and for the enemy that is in the vision already.
    if ((arts->mFlags & cf::CAttackParam::ARTS_FLAG_ALWAYS_FORESEEN) ||
        CBattleManager::getInstance()->checkFlag(cf::CBattleManager::BATTLE_FLAG_VISION_ALWAYS) ||
        (getActiveSub() && getActiveSub()->isOwner(obj->mObjectId))) {
        isDangerous = 1;
    }

    // The damage kills the target or leaves it less than 15 % of its HP.
    if (obj != target) {
        f32 total = 0.0f;
        u32 hits = 0;
        cf::CBattleManager::getInstance()->preCalcTotalDamage(obj, &total, &hits);
        if (hits != 0 && total > 0.0f) {
            f32 hp = target->getHp();
            if (total >= hp) {
                isDangerous = 1;
            }
            f32 hpDen = target->getMaxHp();
            f32 hpCur = target->getHp();
            if ((hpCur - total) / hpDen <= 0.15f) {
                isDangerous = 1;
            }
        }
    }
    // PC version: a fatal art is for everybody
    if (!(arts->mFlags & cf::CAttackParam::ARTS_FLAG_FATAL_VISION) && !fights::canForesee(obj, target)) {
        return 0;
    }
    if (isDangerous != 0) {
        if (this->start(obj, target) == 0) {
            return 0;
        }
    }
    return 1;
}

// PC version
void CVision::addLate(const cf::CfObjectActor* enemy) {
    if (std::find(std::begin(mLateActorIds), std::end(mLateActorIds), enemy->mObjectId) != std::end(mLateActorIds)) {
        return;
    }
    mLateActorIds.push_back(enemy->mObjectId);
}

// PC version: whether something else runs now that keeps the late visions waiting
bool CVision::isLateBlocked() const {
    CBattleManager* battle = CBattleManager::getInstance();
    return fights::isAnybodyLeftAlone() || isPlaying() || battle->isChainActive() || battle->mVisionTell.isRunning() ||
           cf::CfGameManager::getInstance()->isEventRunning();
}

// PC version: whether this enemy stands still until its vision can start. Not in a chain for everybody, which sets the
// speed of its target itself.
bool CVision::isWaiting(const cf::CfObject* object) const {
    return std::find(std::begin(mLateActorIds), std::end(mLateActorIds), object->getObjectId()) != std::end(mLateActorIds) &&
           (fights::isLeftAlone(object) || isPlaying());
}

// PC version: the visions of fatal arts that had to wait, see tryStart. Until then the enemy stands still, as nobody could
// survive its art. One after the other: each of them stops the next one again.
void CVision::tryLateStart() {
    for (u32& id : mLateActorIds) {
        cf::CfObjectActor* actor = id != 0 ? getObjectActor(findObjectById(id)) : nullptr;
        // A hit interrupts the movements of the cast, but not the cast.
        const bool isCasting = actor != nullptr && !actor->isDead() &&
                               (actor->hasActorStatus(cf::ACTOR_STATE_ANY_CAST) ||
                                (actor->mCurrentAction.entry.flags & cf::CAIActionEntry::AI_ACTION_FLAG_CASTING));
        if (!isCasting) {
            if (actor != nullptr) {
                actor->setActSpeed(1.0f);
            }
            id = 0;
        } else if (isLateBlocked()) {
            if (isWaiting(actor)) {
                actor->setActSpeed(0.0f);
            }
        } else {
            actor->setActSpeed(1.0f);
            if (tryStart(actor, actor->getSelectedMove()) != 0) {
                id = 0;
            }
        }
    }
    mLateActorIds.erase(std::remove(mLateActorIds.begin(), mLateActorIds.end(), 0u), mLateActorIds.end());
}

int CVision::start(cf::CfObjectActor* visionActor, cf::CfObjectActor* target) {
    if (visionActor == nullptr) {
        this->end(1);
        return 0;
    }
    CAttackParam* arts = visionActor->mCurrentAction.mArts;
    if (arts == nullptr) {
        this->end(1);
        return 0;
    }
    // Only the actor of the vision that is shown already can start another, or an art with a fatal vision, which ends it.
    CVisionSub* sub = getActiveSub();
    if (sub != nullptr) {
        if (arts->mFlags & cf::CAttackParam::ARTS_FLAG_FATAL_VISION) {
            this->endState();
        } else if (!sub->isOwner(visionActor->mObjectId)) {
            return 0;
        }
    }
    if (sub == nullptr) {
        // A free record, unless the actor has one.
        u32 id = visionActor->getObjectId();
        CVisionSub* dup = id == 0 ? nullptr : findSub(id);
        if (dup != nullptr) {
            sub = nullptr;
        } else {
            sub = this->findSub(0);
        }
    }
    if (sub == nullptr) {
        return 0;
    }
    if (0.0f == getVisionCastRate(arts)) {
        return 0;
    }
    sub->reset();
    sub->mActorId = visionActor->mObjectId;
    sub->mTargetId = target->mObjectId;
    sub->mArts = arts;
    if (arts->mFlags & cf::CAttackParam::ARTS_FLAG_FATAL_VISION) {
        sub->mFlags |= cf::CVisionSub::VISION_FATAL;
        setGameFlag(0x30e3, 0);
        CQuestData::loadById(0x375)->forget();
    }
    if (visionActor->mKindFlags & cf::CfObject::KIND_ENE) {
        u16 dataIndex = visionActor->mDataIndex;
        if (dataIndex == 0x967 || dataIndex == 0x96b || dataIndex == 0x96c || dataIndex == 0x969) {
            sub->mFlags |= cf::CVisionSub::VISION_ZEAL;
        }
    }
    // PC version: what a fatal art does, it does to everybody, wherever they are
    fights::onInterruptionStart(fights::VISION, visionActor, target, (sub->mFlags & cf::CVisionSub::VISION_FATAL) != 0);
    arts->mCastLeft = arts->mCast;
    visionActor->saveToVision(&this->mSlots[0]);
    if (target != nullptr && visionActor != target) {
        target->saveToVision(&this->mSlots[1]);
    }
    std::fill(std::begin(mSavedIds), std::end(mSavedIds), 0u); // PC version
    // PC version
    mSavedIds[0] = visionActor->mObjectId;
    mSavedIds[1] = target != nullptr && visionActor != target ? target->mObjectId : 0;
    // Save the other party members too.
    {
        CfEnumListHolder vdlist;
        vdlist.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, 0);
        for (u32 i = 0; i < vdlist.get()->mObjList.mCount; i++) {
            cf::CfObjectActor* actor = dynamic_cast<cf::CfObjectActor*>(vdlist.get()->getObjectAt(i));
            if (actor != visionActor && actor != target && !fights::isLeftAlone(actor)) { // PC version
                actor->ring.mFlags &= ~cf::CAIActionRing::RING_MARKED;
                actor->saveToVision(&this->mSlots[i + 2]);
                mSavedIds[i + 2] = actor->mObjectId; // PC version
            }
        }
    }
    arts->mCastLeft = 10.0f;
    this->mTime = 0.0f;
    this->mPrevTime = 0.0f;
    gCfTPlayClockFlags |= PLAY_CLOCK_PAUSED;
    gmGameFlags |= GAME_FLAG_VISION_EVENT;
    cf::CCharVoiceMan::enqueueVisionStartVoice(visionActor, target);
    mZealPlayer = fights::findViewer(); // PC version
    if ((sub->mFlags & cf::CVisionSub::VISION_ZEAL) && mZealPlayer >= 0) {
        setState(&CVision::waitZeal);
    } else {
        setState(&CVision::stopTime);
    }
    return 1;
}



// Ends the state: after the last one the time to change the vision begins and TP are given by SKILL_VISION_TP,
// before that the vision is broken off.
void CVision::endState() {
    if (!isState(&CVision::resumeBattle)) {
        if (!isState(&CVision::watchChanges)) {
            this->end(1);
        } else {
            this->end(0);
        }
        return;
    }
    this->mTime = 0.0f;
    gCfTPlayClockFlags = gCfTPlayClockFlags & (u8)~PLAY_CLOCK_PAUSED;
    gmGameFlags = gmGameFlags & ~GAME_FLAG_VISION_EVENT;
    CVisionSub* sub = getActiveSub();
    if (sub->mFlags & cf::CVisionSub::VISION_FATAL) {
        setGameFlag(0x30e3, 1);
    }
    int i = 0;
    do {
        CActorParam* p = static_cast<CActorParam*>(getObjectActor(cf::CfGameManager::getPlayer(i)));
        if (p != nullptr && p->getSkillTable() != nullptr) {
            s32 out;
            if (p->getSkillTable()->GetSum(cf::SKILL_VISION_TP, &out)) {
                p->addTp(out);
            }
        }
        i++;
    } while (i < 3);
    setState(&CVision::watchChanges);
    // PC version
    fights::onInterruptionEnd(fights::VISION);
    landKept();
}



// Puts all actors back to the state that was recorded in mSlots, gives the foreseen moves to the attacker and removes
// the effects that the vision played.
void CVision::restoreActors() {
    CVisionSub* sub = getActiveSub();
    cf::CfObjectActor* visionActor = getObjectActor(findObjectById(sub->mActorId));
    cf::CfObjectActor* target = getObjectActor(findObjectById(sub->mTargetId));
    if (visionActor == nullptr) {
        this->end(1);
        return;
    }
    if (target == nullptr) {
        this->end(1);
        return;
    }
    visionActor->clearEntriesByMask(cf::CBattleStateEntry::FLAG_VISION);
    visionActor->restoreFromVision(&this->mSlots[0]);
    if (target != nullptr && visionActor != target) {
        target->clearEntriesByMask(cf::CBattleStateEntry::FLAG_VISION);
        target->restoreFromVision(&this->mSlots[1]);
        target->setActorSubStatus(cf::ACTOR_STATE_ORDER_NONE);
    }

    {
        CfEnumListHolder vdlist;
        vdlist.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, 0);
        for (u32 i = 0; i < vdlist.get()->mObjList.mCount; i++) {
            cf::CfObjectActor* obj = dynamic_cast<cf::CfObjectActor*>(vdlist.get()->getObjectAt(i));
            if (obj == visionActor || obj == target || fights::isLeftAlone(obj)) { // PC version
                continue;
            }
            // PC version: by id, as the list may have changed since
            CVisionSlot* slot = findSaved(obj);
            if (slot == nullptr) {
                continue;
            }
            obj->restoreFromVision(slot);
            obj->setActorSubStatus(cf::ACTOR_STATE_ORDER_NONE);
        }
    }
    std::fill(std::begin(mSavedIds), std::end(mSavedIds), 0u); // PC version
    CBattleManager::getInstance()->applyTimeScale(0.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
        cf::CBattleManager::TIME_SCALE_ACTORS);

    // The foreseen hits; the first one is also the selected move.
    cf::CActorMove* src = sub->mMoves;
    int n = 0;
    do {
        *visionActor->getMoveAt(n) = *src;
        n++;
        src++;
    } while (n < 5);
    *visionActor->getSelectedMove() = *visionActor->getMoveAt(0);
    if (visionActor != target) {
        visionActor->addHate(target, 0.0f, 2500.0f, 0.0f);
    }
    sub->mArts->mCastLeft = 3.0f;
    cf::CfSoundMan::clearFxEffect(0, 0);
    cf::CfSoundMan::clearFxEffect(1, 0);
    cf::CCharVoiceMan::setVoicePause(0);

    // The effects of the attack that was shown, not those of the vision itself (visionEffectClassTable).
    CfEnumListHolder vdlist2;
    vdlist2.get()->startEnumObjects(cf::CfObjEnumList::ENUM_EFFECT, 0);
    for (u32 i = 0; i < vdlist2.get()->mObjList.mCount; i++) {
        cf::CfObjectEff* obj = dynamic_cast<cf::CfObjectEff*>(vdlist2.get()->getObjectAt(i));
        if (obj == nullptr) {
            this->end(1);
            return;
        }
        if (obj->testEffectFlags(cf::CfObjectEff::EFFECT_FROM_VISION)) {
            int id = obj->mDataIndex;
            if ((id < 0xa1 || 0xa4 < id) && (id < 0xb8 || 0xb8 < id)) {
                obj->mObjectFlags |= cf::CfObject::OBJ_REMOVE;
            }
        }
    }
}



// PC version: what was saved of this one, null when nothing was or it has been put back
cf::CVisionSlot* CVision::findSaved(const cf::CfObjectActor* actor) {
    const u32* id = std::find(std::begin(mSavedIds), std::end(mSavedIds), actor->mObjectId);
    return id != std::end(mSavedIds) ? &mSlots[id - std::begin(mSavedIds)] : nullptr;
}

// PC version: breaks off a vision that has lost its attacker or target. Those who are left get back what only the vision
// has taken from them.
void CVision::endWithoutActor() {
    for (const u32 id : mSavedIds) {
        cf::CfObjectActor* actor = id != 0 ? getObjectActor(findObjectById(id)) : nullptr;
        if (actor != nullptr) {
            actor->clearEntriesByMask(cf::CBattleStateEntry::FLAG_VISION);
            actor->restoreFromVision(findSaved(actor));
            actor->setActorSubStatus(cf::ACTOR_STATE_ORDER_NONE);
        }
    }
    std::fill(std::begin(mSavedIds), std::end(mSavedIds), 0u);
    end(1);
}

void CVision::end(int releaseFx) {
    CVisionSub* sub = getActiveSub();
    CfEnumListHolder vdlist;
    vdlist.get()->startEnumObjects(cf::CfObjEnumList::ENUM_MAP | cf::CfObjEnumList::ENUM_PC |
            cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, 0);
    for (u32 i = 0; i < vdlist.get()->mObjList.mCount; i++) {
        cf::CfObjectModel* obj = dynamic_cast<cf::CfObjectModel*>(vdlist.get()->getObjectAt(i));
        if (obj == nullptr) {
            this->end(1);
            return;
        }
        obj->setMono(0);
    }
    if (CTaskEnvironment::getInstance() != nullptr) {
        CTaskEnvironment* env = CTaskEnvironment::getInstance();
        env->mMonochrome = 0;
    }
    this->clearEffect(1);
    // PC version: with two fights a chain may have begun since the battle went on, and has the camera now. That of the
    // vision has been put back by then (restoreBattle).
    const bool hasCamera = isPlaying() || !fights::areSeparate();
    if (const split_view::ShotScope shot; releaseFx != 0 && hasCamera && shot.isShown()) {
        cf::CfGameManager::createFollowCamera(1, 0, 0);
        cf::CfCamFollow::restoreFollowState(nullptr);
    }
    CBattleManager::getInstance()->applyTimeScale(1.0f, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
        cf::CBattleManager::TIME_SCALE_ACTORS | cf::CBattleManager::TIME_SCALE_EFFECT_TASK);
    CMenuVision::brightOut(0);
    if (sub != nullptr) {
        cf::CfObjectActor* visionActor = getObjectActor(findObjectById(sub->mActorId));
        cf::CfObjectActor* target = getObjectActor(findObjectById(sub->mTargetId));
        if (visionActor != nullptr) {
            visionActor->ring.mFlags &= ~cf::CAIActionRing::RING_STOPPED;
            visionActor->mObjectState->clearObjState(cf::ACTOR_STATE_HELD);
        }
        if (target != nullptr) {
            target->ring.mFlags &= ~cf::CAIActionRing::RING_STOPPED;
            target->mObjectState->clearObjState(cf::ACTOR_STATE_HELD);
        }
        sub->reset();
    }
    vdlist.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, 0);
    for (u32 i = 0; i < vdlist.get()->mObjList.mCount; i++) {
        cf::CfObjectActor* actor = dynamic_cast<cf::CfObjectActor*>(vdlist.get()->getObjectAt(i));
        if (fights::isLeftAlone(actor)) { // PC version
            continue;
        }
        actor->ring.mFlags &= ~cf::CAIActionRing::RING_STOPPED;
        actor->mObjectState->clearObjState(cf::ACTOR_STATE_HELD);
    }
    this->mTime = 0.0f;
    cf::CfSoundMan::clearFxEffect(0, 0);
    cf::CfSoundMan::clearFxEffect(1, 0);
    cf::CCharVoiceMan::setVoicePause(0);
    gCfTPlayClockFlags &= ~PLAY_CLOCK_PAUSED;
    gmGameFlags &= ~GAME_FLAG_VISION_EVENT;
    setState(nullptr);
    // PC version
    fights::onInterruptionEnd(fights::VISION);
    landKept();
}

bool cf::CVision::isFromOutside(const cf::CfObject* target) const {
    return fights::LeftAloneScope::isActive() && isPlaying() && !fights::isLeftAlone(target) &&
           (target->isKind(cf::CfObject::KIND_PC) || sub[0].isOwner(target->mObjectId) ||
            sub[0].mTargetId == target->mObjectId);
}

bool cf::CVision::keepForLater(cf::CfObjectActor* target, float hp, DamageType type, int direction) {
    if (!isFromOutside(target)) {
        return false;
    }
    KeptHp* entry = std::find_if(std::begin(mKept), std::end(mKept),
                                 [&](const KeptHp& kept) { return kept.mHp != 0.0f && kept.mId == target->mObjectId; });
    if (entry == std::end(mKept)) {
        entry = std::find_if(std::begin(mKept), std::end(mKept), [](const KeptHp& kept) { return kept.mHp == 0.0f; });
    }
    if (entry != std::end(mKept)) {
        entry->mId = target->mObjectId;
        entry->mHp += hp;
        CMenuBattleDamage::setDamageType(type);
        CMenuBattleDamage::setDamageDir(direction);
        CMenuBattleDamage::showNumber(target->mObjectId, static_cast<u32>(std::abs(hp)));
    }
    return true;
}

void cf::CVision::keepForLater(const cf::CfObjectActor* attacker, const cf::CActorMove& move) {
    KeptMove kept = {attacker->mObjectId, const_cast<cf::CfObjectActor*>(attacker)->getMoveIndex(), move,
                     *const_cast<cf::CfObjectActor*>(attacker)->getMove(), {}, move.mParent != nullptr};
    if (kept.mHasParent) {
        kept.mParent = *move.mParent;
        kept.mParent.mParent = nullptr;
    }
    kept.mLive.mParent = nullptr;
    kept.mMove.mParent = nullptr; // set when it lands
    mKeptMoves.push_back(kept);
}

void cf::CVision::landKept() {
    mIsLandingMoves = true;
    for (KeptMove& kept : std::exchange(mKeptMoves, {})) {
        cf::CfObjectActor* attacker = getObjectActor(findObjectById(static_cast<int>(kept.mAttackerId)));
        cf::CfObjectActor* target = getObjectActor(findObjectById(static_cast<int>(kept.mMove.mTargetId)));
        // Not of an attacker who has died since: what comes back to them from a blow would stir them
        if (attacker != nullptr && !attacker->isDead() && target != nullptr && !target->isDead()) {
            const int index = std::exchange(attacker->mMoveIndex, kept.mMoveIndex); // which hit of the art it was
            const cf::CActorMove live = *attacker->getMove(); // some of what follows asks for it
            *attacker->getMove() = kept.mLive;
            kept.mMove.mParent = kept.mHasParent ? &kept.mParent : nullptr;
            CBattleManager::getInstance()->carryOutMove(attacker, target, &kept.mMove);
            *attacker->getMove() = live;
            attacker->mMoveIndex = index;
        }
    }
    mIsLandingMoves = false;
    mIsLandingKept = true;
    for (KeptHp& entry : mKept) {
        const KeptHp kept = entry;
        entry = KeptHp();
        cf::CfObjectActor* actor = kept.mHp != 0.0f ? getObjectActor(findObjectById(kept.mId)) : nullptr;
        if (actor != nullptr && !actor->isDead()) {
            actor->addHp(kept.mHp);
        }
    }
    mIsLandingKept = false;
}



cf::CVisionSub* cf::CVision::getActiveSub() {
    if (sub[0].mActorId == 0) {
        return nullptr;
    }
    return &sub[0];
}



// Creates the effect of a slot (0 to 3), unless it has one.
void CVision::createEffect(int index) {
    CfObjectEff** slot = &this->mEffects[index];
    if (*slot != nullptr) {
        return;
    }
    CfObjectEff* eff =
        CTaskGameEff::createCasterEffect(visionEffectClassTable[index].mFirst, nullptr);
    *slot = eff;
    if (eff != nullptr) {
        eff->mListener = this;
        // PC version: over the halves of the screen that show the vision
        if (fights::isAnybodyLeftAlone()) {
            eff->setHalves(fights::getHalves(fights::VISION));
        }
    }
}



void CVision::clearEffect(int index) {
    if (this->mEffects[index] != nullptr) {
        this->mEffects[index]->mListener = nullptr;
        this->mEffects[index]->mObjectFlags |= cf::CfObject::OBJ_REMOVE;
    }
    this->mEffects[index] = nullptr;
}



void CVision::clearAllEffects() {
    for (int i = 0; i < 4; i++) {
        if (this->mEffects[i] != nullptr) {
            this->mEffects[i]->mListener = nullptr;
            this->mEffects[i]->mObjectFlags |= cf::CfObject::OBJ_REMOVE;
        }
        this->mEffects[i] = nullptr;
    }
}



// Forgets an effect.
void CVision::detachEffect(CfObjectEff* value) {
    for (int i = 0; i < 4; i++) {
        if (this->mEffects[i] == value) {
            this->mEffects[i] = nullptr;
            return;
        }
    }
}



// Changes the vision by one of five degrees; each includes the lower ones (VisionChange). 0 does nothing
// but clear. Sets the flags of the tiles, queues their turning, raises the tension of the party and lets a character
// comment on it.
void CVision::applyChange(CVisionSub* slot, int mode, int voiceEnabled, cf::CfObjectActor* voiceActor) {
    cf::CfObjectActor* visionActor = getObjectActor(findObjectById(slot->mActorId));
    getObjectActor(findObjectById(slot->mTargetId));
    if (visionActor == nullptr) {
        end(1);
        return;
    }
    int isCounted = 0;
    int tiles = 0;
    // Not while a greater change is still shown.
    switch (mode) {
    case CHANGE_WENT_DOWN:
        if (slot->mFlags & cf::CVisionSub::VISION_NEW_DAMAGE) return;
        break;
    case CHANGE_DAMAGE:
        if (slot->mFlags & cf::CVisionSub::VISION_NEW_TARGET) return;
        break;
    case CHANGE_TARGET:
        if (slot->mFlags & cf::CVisionSub::VISION_TILE_2_TURNED) return;
        break;
    }
    if (mode != 0) {
        mTileTimers.clear();
    }
    if (mode != 0) {
        CfEnumListHolder vdlist;
        vdlist.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, 0);
        for (u32 i = 0; i < vdlist.get()->mObjList.mCount; i++) {
            cf::CfObjectActor* obj = getObjectActor(vdlist.get()->getObjectAt(i));
            if (obj->getTensionLevel() == TENSION_HIGH) {
                obj->setTensionLevel(TENSION_HIGHEST);
            } else if (obj->getTensionLevel() == TENSION_LOWEST) {
                obj->setTensionLevel(TENSION_NORMAL);
            }
        }
    }
    if (mode != 0) {
        if (voiceEnabled != 0) {
            cf::CCharVoiceMan::enqueueVisionBreakVoice(mode, voiceActor, visionActor);
        }
        countVisionChange(mode);
        time_attack::noteVisionTag(); // PC version
    }

    // Each degree includes the lower ones, so the cases fall through. The tension changes only once.
    switch (mode) {
    default:
        return;
    case CHANGE_DEAD:
        slot->mFlags |= cf::CVisionSub::VISION_ATTACKER_DEAD;
        CMenuVision::breakPictures(CMenuVision::PICTURE_ATTACKER);
        slot->reset();
        CBattleManager::getInstance()->mPartyGauge.addClamped(0);
        CBattleManager::getInstance()->applyTensionEvent(visionActor, nullptr, cf::CBattleManager::TENSION_EVENT_VISION_DEAD, 0);
        isCounted = 1;
    case CHANGE_STOPPED:
        slot->mFlags = (slot->mFlags | cf::CVisionSub::VISION_ATTACKER_STOPPED) & ~cf::CVisionSub::VISION_TILE_2_TURNED;
        CMenuVision::breakPictures(CMenuVision::PICTURE_ARTS);
        if (isCounted == 0) {
            CBattleManager::getInstance()->mPartyGauge.addClamped(0);
            CBattleManager::getInstance()->applyTensionEvent(visionActor, nullptr, cf::CBattleManager::TENSION_EVENT_VISION_STOPPED, 0);
            isCounted = 1;
        }
    case CHANGE_TARGET:
        slot->mFlags = (slot->mFlags | cf::CVisionSub::VISION_NEW_TARGET) & ~cf::CVisionSub::VISION_TILE_3_TURNED;
        CMenuVision::breakPictures(CMenuVision::PICTURE_TARGET);
        if (isCounted == 0) {
            CBattleManager::getInstance()->mPartyGauge.addClamped(0);
            CBattleManager::getInstance()->applyTensionEvent(visionActor, nullptr, cf::CBattleManager::TENSION_EVENT_VISION_TARGET, 0);
            isCounted = 1;
        }
        if (mode < CHANGE_STOPPED) {
            mTileTimers.push_back(CVisionTileTimer(3, 0.5f * tiles + 1.0f, 0));
            tiles++;
        }
    case CHANGE_DAMAGE:
        slot->mFlags = (slot->mFlags | cf::CVisionSub::VISION_NEW_DAMAGE) & ~cf::CVisionSub::VISION_TILE_4_TURNED;
        CMenuVision::breakPictures(CMenuVision::PICTURE_DAMAGE);
        if (slot->mMove.mFlags[1].flags & cf::CActorMove::MOVE_DEFEATED) {
            slot->mFlags |= cf::CVisionSub::VISION_TARGET_DIES;
        } else {
            slot->mFlags &= ~cf::CVisionSub::VISION_TARGET_DIES;
        }
        if (isCounted == 0) {
            CBattleManager::getInstance()->mPartyGauge.addClamped(0);
            CBattleManager::getInstance()->applyTensionEvent(visionActor, nullptr, cf::CBattleManager::TENSION_EVENT_VISION_DAMAGE, 0);
            isCounted = 1;
        }
        if (mode < CHANGE_STOPPED) {
            mTileTimers.push_back(CVisionTileTimer(4, 0.5f * tiles++ + 1.0f, 0));
        }
    case CHANGE_WENT_DOWN:
        slot->mFlags = ((slot->mFlags | cf::CVisionSub::VISION_WENT_DOWN) & ~cf::CVisionSub::VISION_TILE_5_TURNED) |
            cf::CVisionSub::VISION_CHANGED;
        CMenuVision::breakPictures(CMenuVision::PICTURE_TIME);
        if (isCounted == 0) {
            CBattleManager::getInstance()->mPartyGauge.addClamped(0);
            CBattleManager::getInstance()->applyTensionEvent(visionActor, nullptr, cf::CBattleManager::TENSION_EVENT_VISION_DOWN, 0);
        }
        {
            // PC version: not for who is far from it. In a chain or a warning that leaves somebody alone there is none, as
            // it could go on after that and would then be for everybody.
            const bool isOther = CBattleManager::getInstance()->mChain.isRunning() ||
                                 CBattleManager::getInstance()->mVisionTell.isRunning();
            if (!isOther) {
                fights::onInterruptionStart(fights::SLOWDOWN, visionActor);
            }
            if (!isOther || !fights::isAnybodyLeftAlone()) {
                CBattleManager::getInstance()->setTimeScale(0.1f, 0.5f * mode, cf::CBattleManager::TIME_SCALE_MAP_OBJECTS |
                    cf::CBattleManager::TIME_SCALE_ACTORS | cf::CBattleManager::TIME_SCALE_EFFECT_TASK);
            }
        }
        if (mode < CHANGE_STOPPED) {
            mTileTimers.push_back(CVisionTileTimer(5, 0.5f * tiles + 1.0f, 0));
        }
    }

    gmPauseFlags |= PAUSE_FLAG_VISION_BGM;
    if (mode != CHANGE_DEAD) {
        return;
    }
    // The enemy is dead: EXP for the members with the skill for it.
    {
        CVisionExpRates rates;
        CVisionExpRates data = {0.03f, 0.06f, 0.09f, 0.12f, 0.15f};
        for (int i = 0; i < 3; i++) {
            cf::CfObjectActor* pl = getObjectActor(cf::CfGameManager::getPlayer(i));
            if (pl == nullptr) continue;
            if (pl->getSkillTable() == nullptr) continue;
            if (pl->getSkillTable()->TestBit(cf::SKILL_VISION_EXP) == 0) continue;
            rates = data;
            s32 n = (s32)(*(rates.mRates + mode - 1) * visionActor->getExp());
            cf::CtrlObjectParamEntry* handle = cf::CtrlObjectParamWork::getCharEntry(pl->mDataIndex);
            handle->giveRewards(n, 0, visionActor->getLevel(), 0, 0, 1);
        }
    }
}



// Updates the vision after a change of a status of `actor`.
void updateVision(cf::CfObjectActor* actor, const cf::CBattleStateEntry* entry) {
    if (CBattleManager::getInstance() &&
        &CBattleManager::getInstance()->mVision) {
        CBattleManager::getInstance()->mVision.checkChanges(actor, entry);
    }
}



// With an actor: works out the foreseen damage again and shows what changed. Without: checks each vision for what has
// changed since (attacker dead, stopped, other target).
void CVision::checkChanges(cf::CfObjectActor* actor, const cf::CBattleStateEntry* entry) {
    if (actor != nullptr) {
        if (cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_VISION_EVENT) ||
            cf::CBattleManager::getInstance()->mVision.isPlaying()) { // PC version: the flag hides from those left alone
            return;
        }
        CVisionSub* sub = cf::CBattleManager::getInstance()->getActiveVision();
        if (sub == nullptr) {
            return;
        }
        if (sub->mFlags & cf::CVisionSub::VISION_TIME_OVER) {
            return;
        }
        if (sub->getChange() > CHANGE_DAMAGE) {
            return;
        }
        u32 x = actor->mObjectId;
        if (sub->mActorId != x && sub->mTargetId != x) {
            return;
        }
        cf::CfObjectActor* visionActor = getObjectActor(findObjectById(sub->mActorId));
        if (visionActor == nullptr) {
            return;
        }
        if (visionActor->getMove()->mTargetId != 0) {
            u32 statusId0 = sub->mStatusIds[0];
            u32 statusId1 = sub->mStatusIds[1];
            int summed = sub->getVisionDamage();
            f32 outF;
            s32 outI;
            CBattleManager::getInstance()->previewBattleDamage(sub, visionActor, &outF, &outI);
            if (sub->hasOtherTarget(visionActor)) {
                return;
            }
            f32 dmg = outF;
            f64 adj = (dmg > 0.0f) ? 0.5 : -0.5;
            int r = (int)(dmg + adj);
            if (summed != r || ((sub->mFlags & cf::CVisionSub::VISION_TARGET_DIES) != 0) !=
                    ((sub->mMove.mFlags[1].flags & cf::CActorMove::MOVE_DEFEATED) != 0) ||
                statusId0 != sub->mStatusIds[0] || statusId1 != sub->mStatusIds[1]) {
                bool dropped = (int)outF < summed;
                CBattleManager::getInstance()->mVision.applyChange(sub, CVision::CHANGE_DAMAGE, dropped, nullptr);
                return;
            }
            if (visionActor != actor) {
                return;
            }
            if (entry == nullptr) {
                return;
            }
            if (entry->mId == cf::BATTLE_STATUS_DOWN) {
                if (actor->isStatusActive(cf::BATTLE_STATUS_DOWN)) {
                    CBattleManager::getInstance()->mVision.applyChange(sub, CVision::CHANGE_WENT_DOWN, 1, nullptr);
                    return;
                }
                if (entry->mTimeLeft > 0.0f) {
                    CBattleManager::getInstance()->mVision.applyChange(sub, CVision::CHANGE_WENT_DOWN, 1, nullptr);
                    return;
                }
            }
        } else if (visionActor == actor && entry != nullptr &&
                   entry->mId == cf::BATTLE_STATUS_SLEEP &&
                   actor->isStatusActive(cf::BATTLE_STATUS_SLEEP)) {
            CBattleManager::getInstance()->mVision.applyChange(sub, CVision::CHANGE_STOPPED, 1, nullptr);
            return;
        }
    } else {
        f32 outF2;
        s32 outI2;
        CVisionSub* p = &this->sub[0];
        for (int i = 0; i < 4; i++, p++) {
            if (p->mActorId == 0) {
                continue;
            }
            cf::CfObjectActor* obj = getObjectActor(findObjectById(p->mActorId));
            // The result is not used.
            getObjectActor(findObjectById(p->mTargetId));
            if (obj == nullptr ||
                (obj != nullptr &&
                 obj->hasActorStatus(cf::ACTOR_STATE_OUT_OF_BATTLE))) {
                this->end(1);
                continue;
            }
            if (p->mFlags & cf::CVisionSub::VISION_TIME_OVER) {
                // The attack is over: so is the vision.
                if (!obj->hasActorStatus(cf::ACTOR_STATE_ANY_ACTION)) {
                    if (!obj->hasActorStatus(cf::ACTOR_STATE_GUARD)) {
                        if (!obj->hasActorStatus(cf::ACTOR_STATE_DODGE)) {
                            if (!obj->hasActorStatus(cf::ACTOR_STATE_ANY_HURT)) {
                                if (!obj->hasActorStatus(cf::ACTOR_STATE_BATTLE)) {
                                    this->end(1);
                                    continue;
                                }
                            }
                        }
                    }
                }
            }
            if (!p->getRatio()) {
                // The time is over: wait for the tiles that still turn, then close the display.
                u32 flags = p->mFlags;
                if ((((flags & cf::CVisionSub::VISION_ATTACKER_DEAD) &&
                    !(flags & cf::CVisionSub::VISION_TILE_1_TURNED)) ||
                    ((flags & cf::CVisionSub::VISION_ATTACKER_STOPPED) &&
                    !(flags & cf::CVisionSub::VISION_TILE_2_TURNED)) ||
                     ((flags & cf::CVisionSub::VISION_NEW_TARGET) &&
                         !(flags & cf::CVisionSub::VISION_TILE_3_TURNED)) ||
                         ((flags & cf::CVisionSub::VISION_NEW_DAMAGE) &&
                         !(flags & cf::CVisionSub::VISION_TILE_4_TURNED)) ||
                     ((flags & cf::CVisionSub::VISION_WENT_DOWN) && !(flags & cf::CVisionSub::VISION_TILE_5_TURNED)))) {
                    // a tile still turns
                } else {
                    if (!(flags & cf::CVisionSub::VISION_TIME_OVER)) {
                        CMenuVision::brightOut(0);
                        p->mFlags |= cf::CVisionSub::VISION_TIME_OVER;
                        if (p->mFlags & cf::CVisionSub::VISION_FATAL) {
                            setGameFlag(0x30e3, 0);
                            CQuestData::loadById(0x375)->forget();
                        }
                    }
                    continue;
                }
            }
            u32 kind = CHANGE_NONE;
            if (!(p->mFlags & cf::CVisionSub::VISION_ATTACKER_DEAD) && obj->isDead()) {
                kind = CHANGE_DEAD;
            }
            // For each degree: whether it has changed now, or whether its tile has turned over and a new change can come.
            if (!(p->mFlags & cf::CVisionSub::VISION_ATTACKER_STOPPED) && kind == CHANGE_NONE) {
                // None of these nine states: stopped.
                if (!obj->hasActorStatus(cf::ACTOR_STATE_ANY_CAST)) {
                    if (!obj->hasActorStatus(cf::ACTOR_STATE_ANY_HURT)) {
                        if (!obj->hasActorStatus(cf::ACTOR_STATE_ANY_DOWN)) {
                            if (!obj->hasActorStatus(cf::ACTOR_STATE_GET_UP)) {
                                if (!obj->hasActorStatus(cf::ACTOR_STATE_BATTLE)) {
                                    if (!obj->hasActorStatus(cf::ACTOR_STATE_ANY_ACTION)) {
                                        if (!obj->hasActorStatus(cf::ACTOR_STATE_GUARD)) {
                                            if (!obj->hasActorStatus(cf::ACTOR_STATE_DODGE)) {
                                                if (!obj->hasActorStatus(cf::ACTOR_STATE_KNOCK_BACK)) {
                                                    kind = CHANGE_STOPPED;
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                if (obj->isStatusActive(cf::BATTLE_STATUS_FAINT) ||
                    obj->isStatusActive(cf::BATTLE_STATUS_SLEEP) ||
                    obj->isStatusActive(cf::BATTLE_STATUS_SWAY)) {
                    kind = CHANGE_STOPPED;
                }
                if (obj->isStatusActive(cf::BATTLE_STATUS_ARTS_SEAL) &&
                    (p->getArts() == nullptr ||
                     !(p->getArts()->mFlags & cf::CAttackParam::ARTS_FLAG_TALENT))) {
                    kind = CHANGE_STOPPED;
                }
            } else if ((p->mFlags & cf::CVisionSub::VISION_ATTACKER_STOPPED) &&
                (p->mFlags & cf::CVisionSub::VISION_TILE_2_TURNED)) {
                p->mFlags &= ~cf::CVisionSub::VISION_ATTACKER_STOPPED;
                p->mFlags &= ~cf::CVisionSub::VISION_TILE_2_TURNED;
            }
            if (!(p->mFlags & cf::CVisionSub::VISION_NEW_TARGET) && kind == CHANGE_NONE) {
                if (p->hasOtherTarget(obj) && !(p->mFlags & cf::CVisionSub::VISION_FATAL)) {
                    kind = CHANGE_TARGET;
                    p->mTargetId = obj->getTargetId();
                    CBattleManager::getInstance()->previewBattleDamage(p, obj, &outF2, &outI2);
                }
            } else if ((p->mFlags & cf::CVisionSub::VISION_NEW_TARGET) &&
                (p->mFlags & cf::CVisionSub::VISION_TILE_3_TURNED)) {
                p->mFlags &= ~cf::CVisionSub::VISION_NEW_TARGET;
                p->mFlags &= ~cf::CVisionSub::VISION_TILE_3_TURNED;
            }
            if (!(p->mFlags & cf::CVisionSub::VISION_NEW_DAMAGE) && kind == CHANGE_NONE) {
            } else if ((p->mFlags & cf::CVisionSub::VISION_NEW_DAMAGE) &&
                (p->mFlags & cf::CVisionSub::VISION_TILE_4_TURNED)) {
                p->mFlags &= ~cf::CVisionSub::VISION_NEW_DAMAGE;
                p->mFlags &= ~cf::CVisionSub::VISION_TILE_4_TURNED;
            }
            if (!(p->mFlags & cf::CVisionSub::VISION_WENT_DOWN) && kind == CHANGE_NONE) {
            } else if ((p->mFlags & cf::CVisionSub::VISION_WENT_DOWN) &&
                (p->mFlags & cf::CVisionSub::VISION_TILE_5_TURNED)) {
                p->mFlags &= ~cf::CVisionSub::VISION_WENT_DOWN;
                p->mFlags &= ~cf::CVisionSub::VISION_TILE_5_TURNED;
            }
            if (kind != CHANGE_NONE) {
                applyChange(p, kind, 1, nullptr);
            }
        }
    }
}



// Forgets an effect that is being deleted.
void CVision::releaseEffect(CfObjectEff* eff) {
    for (int i = 0; i < 4; i++) {
        if (this->mEffects[i] == eff) {
            CfObjectEff* e = this->mEffects[i];
            e->mListener = nullptr;
            this->mEffects[i] = nullptr;
            return;
        }
    }
}



void cf::CVision::setEffectsPaused(u32 paused) {
    f32 speed = (paused != 0) ? 0.0f : 1.0f;
    for (int i = 0; i < 4; i++) {
        if (mEffects[i] != nullptr) {
            mEffects[i]->setPlaySpeed(speed);
            if (mEffects[i]->mSchedule != nullptr) {
                (mEffects[i]->mSchedule)->Update(1.0f);
            }
        }
    }
}
