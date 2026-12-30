// See BattleSwap.hpp.

#include "kyoshin/cf/BattleSwap.hpp"

#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfCam.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfRes.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/CtrlPc.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "kyoshin/cf/object/CfObjectPc.hpp"
#include "kyoshin/cf/object/CfObjectSelectorObj.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"
#include "kyoshin/menu/CMenuArtsSelect.hpp"
#include "kyoshin/menu/CMenuBattleCommu.hpp"
#include "kyoshin/menu/CMenuZeal.hpp"
#include "kyoshin/cf/CfSoundMan.hpp"
#include "monado/config.hpp"
#include "monolib/core/CPadManager.hpp"

namespace cf {
namespace battle_swap {
namespace {

u16 sActiveCharId = 0;
u16 sPendingRevertCharId = 0;

CfObjectActor* findPartyActorByCharId(u16 charId) {
    if (charId == 0) {
        return nullptr;
    }
    for (int i = 0; i < 3; ++i) {
        CfObjectMove* move = CfGameManager::getPlayer(i);
        if (move != nullptr && move->getDataIndex() == charId) {
            return static_cast<CfObjectActor*>(move);
        }
    }
    return nullptr;
}

CfObjectActor* findOriginalLeader() {
    return findPartyActorByCharId(gmLeaderId);
}

u32 pickValidEnemyTarget(CfObjectActor* primary, CfObjectActor* fallback) {
    for (CfObjectActor* actor : {primary, fallback}) {
        if (actor == nullptr) {
            continue;
        }
        const u32 id = actor->getTargetId();
        if (id == 0) {
            continue;
        }
        CfObject* target = findObjectById(static_cast<int>(id));
        if (target != nullptr && (target->mKindFlags & CfObject::KIND_ENE) != 0) {
            CfObjectActor* enemy = static_cast<CfObjectActor*>(target);
            if (!enemy->isDead()) {
                return id;
            }
        }
    }
    return 0;
}

void syncSelectorOwner(CfObjectActor* owner, u32 targetId) {
    CfObjectSelectorData* sel = CfObjectSelectorData::getInstance();
    if (sel == nullptr || owner == nullptr) {
        return;
    }
    sel->setup(owner, CfRes_getGameScene());
    sel->setRange(80.0f);
    if (targetId != 0) {
        sel->issueRequest(CfObjEnumList::ENUM_TARGET_ENE, 0, targetId);
    }
}

void syncSelectorTarget(CfObjectActor* controlled) {
    CfObjectSelectorData* sel = CfObjectSelectorData::getInstance();
    if (sel == nullptr || controlled == nullptr) {
        return;
    }
    const u32 targetId = controlled->getTargetId();
    if (sel->getTargetId() != targetId && targetId != 0) {
        CfObject* obj = findObjectById(static_cast<int>(targetId));
        if (obj != nullptr && (obj->mKindFlags & CfObject::KIND_ENE) != 0) {
            sel->issueRequest(CfObjEnumList::ENUM_TARGET_ENE, 0, targetId);
        }
    }
}

void applyClimbPlayerFlag(CfObjectActor* actor, bool enabled) {
    if (actor == nullptr || actor->mTarget[0] == nullptr) {
        return;
    }
    if (enabled) {
        actor->mTarget[0]->mClimbFlags |= CActParamAnimGame::CLIMB_PLAYER;
    } else {
        actor->mTarget[0]->mClimbFlags &= ~CActParamAnimGame::CLIMB_PLAYER;
    }
}

void refreshActorForAi(CfObjectActor* oldActor, CfObjectActor* newLeader, bool clearQueue = true) {
    if (oldActor == nullptr) {
        return;
    }
    if (clearQueue) {
        oldActor->ring.queue.clear();
    }
    if (oldActor->mImpl != nullptr) {
        oldActor->mImpl->clearFlags(CfObjectImpl::FLAG_NO_CONTROL | CfObjectImpl::FLAG_FACE_TARGET);
    }
    applyClimbPlayerFlag(oldActor, false);
    if (CtrlPc* ctrl = dynamic_cast<CtrlPc*>(oldActor->getController())) {
        if (newLeader != nullptr) {
            ctrl->mMovePc.startAt(newLeader->getPosVector());
        }
    }
    if (CfObjectPc* pc = dynamic_cast<CfObjectPc*>(oldActor)) {
        pc->refreshActionTable();
    }
}

void refreshActorForPlayer(CfObjectActor* newActor, bool clearQueue = true) {
    if (newActor == nullptr) {
        return;
    }
    if (clearQueue) {
        newActor->ring.queue.clear();
    }
    applyClimbPlayerFlag(newActor, true);
    if (newActor->mTarget[0] != nullptr) {
        // Clear AI edge-holding flags left by CtrlMovePC::updateBattle so the player can walk off ledges normally.
        newActor->mTarget[0]->mMoveFlags &=
            ~(CActParamAnimGame::MOVE_STOP_AT_EDGE | CActParamAnimGame::MOVE_HOLD_AT_EDGE |
              CActParamAnimGame::MOVE_EDGE_GRACE);
    }
    if (CfObjectPc* pc = dynamic_cast<CfObjectPc*>(newActor)) {
        pc->refreshActionTable();
    }
}

// Returns +1 (next), -1 (previous), or 0 (not pressed).
int pollSwapDirection() {
    CPad* pad = player_two::getLeaderPad();
    if (pad == nullptr || pad->mConnected == 0) {
        return 0;
    }
    if (CfGameManager::isClassicController(-1)) {
        if (monado::config::getDiamondArts()) {
            // In Diamond Arts mode there is no horizontal arts bar: bare D-pad Left/Right swaps characters
            // (when no shoulder/trigger modifier is held for targeting, zoom, arts, or party commands).
            constexpr u32 kShoulderMask =
                PAD_INPUT_FLAG_CLASSIC_L | PAD_INPUT_FLAG_CLASSIC_R |
                PAD_INPUT_FLAG_CLASSIC_ZL | PAD_INPUT_FLAG_CLASSIC_ZR;
            if ((pad->mHeldButtonFlags & kShoulderMask) != 0) {
                return 0;
            }
            if ((pad->mPressedButtonFlags & PAD_INPUT_FLAG_RIGHT) != 0) {
                return 1;
            }
            if ((pad->mPressedButtonFlags & PAD_INPUT_FLAG_LEFT) != 0) {
                return -1;
            }
            return 0;
        }
        const u32 orderMask = getPadConfigEntry(BUTTON_ORDER);
        if ((pad->mHeldButtonFlags & orderMask) != 0 && (pad->mPressedButtonFlags & PAD_INPUT_FLAG_LEFT) != 0) {
            return 1;
        }
        return 0;
    }
    // Wii Remote + Nunchuk: Z (BUTTON_ORDER) + C.
    const u32 orderMask = getPadConfigEntry(BUTTON_ORDER);
    if ((pad->mHeldButtonFlags & orderMask) != 0 && (pad->mPressedButtonFlags & PAD_INPUT_FLAG_FS_C) != 0) {
        return 1;
    }
    return 0;
}

bool isGlobalEvent() {
    constexpr u32 kEventMask =
        GAME_FLAG_EVENT | GAME_FLAG_REALTIME_EVENT | GAME_FLAG_EVENT_SEQUENCE | GAME_FLAG_EVENT_SCRIPT |
        GAME_FLAG_GAME_OVER | GAME_FLAG_VOICE_EVENT;
    return (gmGameFlags & kEventMask) != 0;
}

SwapContext buildSwapContext() {
    SwapContext ctx{};
    ctx.enabled = monado::config::getBattleCharacterSwap();
    if (!ctx.enabled) {
        return ctx;
    }

    CBattleManager* bm = CBattleManager::getInstance();
    CfObjectActor* p1 = static_cast<CfObjectActor*>(CfGameManager::getPlayer(0));
    if (bm == nullptr || p1 == nullptr) {
        return ctx;
    }
    ctx.currentCharId = static_cast<u16>(p1->getDataIndex());

    const bool p1ActiveInBattle =
        bm->isBattleMember(p1) && p1->hasActorStatus(ACTOR_STATE_IN_BATTLE);
    const bool p1DownedInActiveBattle =
        p1->hasActorStatus(ACTOR_STATE_DEFEATED) && bm->mEnemyActors.size() != 0 &&
        (!fights::areSeparate() || fights::hasEnemies(p1));
    ctx.inBattle = p1ActiveInBattle || p1DownedInActiveBattle;

    const bool blockedByInterruption =
        bm->mChain.isRunningFor(p1) || bm->mVisionTell.isRunningFor(p1) || fights::isInVision(p1) ||
        bm->mSuddenCommu.isActive() || fights::getBusyFlags() != 0 || isGlobalEvent() ||
        CMenuZeal::getInstance() != nullptr || CMenuArtsSelect::isAvailable() ||
        player_menus::isOpenFor(p1) ||
        (p1->mImpl != nullptr && p1->mImpl->hasAnyFlags(CfObjectImpl::FLAG_PAD_TURNS_CAMERA));
    ctx.blockedByState = blockedByInterruption;

    const int* slotIds = CtrlObjectParamWork::getSlots()->getIds();
    const CfObjectActor* p1Side = fights::getLeader(p1);
    for (int i = 0; i < 3; ++i) {
        const u16 id = static_cast<u16>(slotIds[i]);
        CfObjectActor* actor = findPartyActorByCharId(id);
        if (actor != nullptr) {
            ctx.slots[i].charId = id;
            ctx.slots[i].alive = !actor->isDead();
            ctx.slots[i].ready = actor->isReady();
            ctx.slots[i].inBattle =
                actor->hasActorStatus(ACTOR_STATE_IN_BATTLE) &&
                (id == gmLeaderId || !fights::areSeparate() || fights::getLeader(actor) == p1Side);
            ctx.slots[i].steeredByOtherPlayer = player_two::isSteering(actor);
        }
    }
    return ctx;
}

bool isSafeGroundAlly(CfObjectActor* cand, CfObjectActor* falling) {
    if (cand == nullptr || cand == falling || cand->isDead() || cand->mTarget[0] == nullptr) {
        return false;
    }
    const CActParamAnimGame* anim = cand->mTarget[0];
    return !anim->isFatal() &&
           (anim->mFlags.test(CActParamAnim::ANIM_ON_GROUND) ||
            anim->mMoveFlags.test(CActParamAnimGame::MOVE_IN_WATER));
}

void handleFatalFall(CfObjectActor* controlled) {
    if (controlled == nullptr || controlled->mTarget[0] == nullptr) {
        return;
    }
    if ((controlled->mTarget[0]->mMoveFlags & CActParamAnimGame::MOVE_FATAL) == 0) {
        return;
    }
    // Revert to original leader and warp controlled actor beside a grounded living ally.
    CfObjectActor* safeAlly = findOriginalLeader();
    if (!isSafeGroundAlly(safeAlly, controlled)) {
        safeAlly = players::findOther(controlled, false);
    }
    if (!isSafeGroundAlly(safeAlly, controlled)) {
        safeAlly = nullptr;
        for (int i = 0; i < 3; ++i) {
            CfObjectActor* cand = static_cast<CfObjectActor*>(CfGameManager::getPlayer(i));
            if (isSafeGroundAlly(cand, controlled)) {
                safeAlly = cand;
                break;
            }
        }
    }
    revertToLeader();
    if (safeAlly != nullptr) {
        ml::CVec3 pos;
        CfGameManager::getFollowPos(safeAlly, 1, &pos);
        controlled->warpToGround(&pos, 10.0f);
    }
}

} // namespace

bool isSwapped() {
    return monado::config::getBattleCharacterSwap() && sActiveCharId != 0;
}

bool isControlling(const CfObject* obj) {
    return isSwapped() && obj != nullptr && obj->mDataIndex == sActiveCharId;
}

bool isSwappedOut(const CfObject* obj) {
    return isSwapped() && obj != nullptr && gmLeaderId != 0 && obj->mDataIndex == gmLeaderId;
}

u16 getActiveCharId() {
    return isSwapped() ? sActiveCharId : 0;
}

CfObjectActor* getControlledActor() {
    if (isSwapped()) {
        if (CfObjectActor* actor = findPartyActorByCharId(sActiveCharId)) {
            return actor;
        }
    }
    return static_cast<CfObjectActor*>(CfGameManager::getLeader());
}

bool swapTo(CfObjectActor* target) {
    if (target == nullptr || !monado::config::getBattleCharacterSwap()) {
        return false;
    }
    if (player_two::isSteering(target)) {
        return false;
    }
    CfObjectActor* oldActor = static_cast<CfObjectActor*>(CfGameManager::getPlayer(0));
    if (oldActor == target) {
        return false;
    }

    // Clear any in-flight palette selection before switching characters.
    CMenuArtsSelect::clearMainSelection();

    const u32 targetId = pickValidEnemyTarget(target, oldActor);

    // Restore canonical slot order before placing `target` at slot 0 so mPlayers[1..2] never stay permuted
    // when cycling back to the original leader (and slot 1 remains P2's character in co-op).
    CfGameManager::reorderPlayers();
    if (target->getDataIndex() != gmLeaderId) {
        CfGameManager::swapLeader(target, 0);
        sActiveCharId = static_cast<u16>(target->getDataIndex());
    } else {
        sActiveCharId = 0;
    }

    refreshActorForAi(oldActor, target);
    refreshActorForPlayer(target);

    if (targetId != 0) {
        target->setTargetId(targetId);
    }
    syncSelectorOwner(target, targetId);

    if (CfCam* cam = CfGameManager::getFollowCamera()) {
        cam->setTarget(target);
    }

    CMenuArtsSelect::disableMainInstance();
    CfSoundMan::playSound(CfSoundMan::RECORD_COMMON, 0x05, 0, 0, 1.0f);
    return true;
}

bool cycle(int direction) {
    const SwapContext ctx = buildSwapContext();
    const int nextIdx = pickNextSwapTarget(ctx, direction);
    if (nextIdx < 0) {
        return false;
    }
    CfObjectActor* nextActor = findPartyActorByCharId(ctx.slots[nextIdx].charId);
    return swapTo(nextActor);
}

bool cycleNext() {
    return cycle(1);
}

void reapplyAfterReorder() {
    if (!isSwapped()) {
        // Nothing was swapped and no mid-interruption revert is pending: keep vanilla completely untouched.
        if (sPendingRevertCharId == 0) {
            return;
        }
        CfObjectActor* prevControlled = findPartyActorByCharId(sPendingRevertCharId);
        sPendingRevertCharId = 0;
        CfObjectActor* leader = static_cast<CfObjectActor*>(CfGameManager::getPlayer(0));
        if (prevControlled != nullptr && prevControlled != leader) {
            refreshActorForAi(prevControlled, leader, /*clearQueue=*/false);
        }
        if (leader != nullptr) {
            refreshActorForPlayer(leader, /*clearQueue=*/false);
            const u32 targetId = pickValidEnemyTarget(leader, prevControlled);
            syncSelectorOwner(leader, targetId);
            if (CfCam* cam = CfGameManager::getFollowCamera()) {
                cam->setTarget(leader);
            }
        }
        return;
    }
    CfObjectActor* active = findPartyActorByCharId(sActiveCharId);
    if (active == nullptr || player_two::isSteering(active)) {
        revertToLeader();
        return;
    }
    CfObjectActor* leader = findOriginalLeader();
    CfGameManager::swapLeader(active, 0);
    // Preserve ring.queue so an art queued during a chain turn or vision warning is not dropped.
    refreshActorForAi(leader, active, /*clearQueue=*/false);
    refreshActorForPlayer(active, /*clearQueue=*/false);

    const u32 targetId = pickValidEnemyTarget(active, leader);
    syncSelectorOwner(active, targetId);
    if (CfCam* cam = CfGameManager::getFollowCamera()) {
        cam->setTarget(active);
    }
}

void revertToLeader() {
    if (sActiveCharId == 0) {
        return;
    }
    const u16 prevCharId = sActiveCharId;
    CfObjectActor* prevControlled = findPartyActorByCharId(prevCharId);
    sActiveCharId = 0;

    // Never reorder mPlayers mid-turn during a chain attack or vision warning; endChain/CVisionTell will reorder
    // and reapplyAfterReorder() will finish restoring selector owner, camera, and AI tables.
    CBattleManager* bm = CBattleManager::getInstance();
    if (bm != nullptr && (bm->mChain.isRunning() || bm->mVisionTell.isRunning())) {
        sPendingRevertCharId = prevCharId;
        return;
    }
    sPendingRevertCharId = 0;

    CMenuArtsSelect::clearMainSelection();
    CfGameManager::reorderPlayers();

    CfObjectActor* leader = static_cast<CfObjectActor*>(CfGameManager::getPlayer(0));
    if (prevControlled != nullptr && prevControlled != leader) {
        refreshActorForAi(prevControlled, leader);
    }
    if (leader != nullptr) {
        refreshActorForPlayer(leader);
        const u32 targetId = pickValidEnemyTarget(leader, prevControlled);
        syncSelectorOwner(leader, targetId);
        if (CfCam* cam = CfGameManager::getFollowCamera()) {
            cam->setTarget(leader);
        }
    }
    CMenuArtsSelect::disableMainInstance();
}

void reset() {
    sActiveCharId = 0;
    sPendingRevertCharId = 0;
}

void update() {
    // If the toggle was turned off mid-battle while swapped, revert immediately.
    if (sActiveCharId != 0 && !monado::config::getBattleCharacterSwap()) {
        revertToLeader();
        return;
    }
    if (!monado::config::getBattleCharacterSwap()) {
        return;
    }

    CBattleManager* bm = CBattleManager::getInstance();
    if (sActiveCharId != 0) {
        CfObjectActor* controlled = findPartyActorByCharId(sActiveCharId);
        const bool isInInterruption =
            bm != nullptr && controlled != nullptr &&
            (bm->mChain.isRunningFor(controlled) || bm->mVisionTell.isRunningFor(controlled) ||
             fights::isInVision(controlled));

        // Revert if P2 woke up on the swapped-out original leader (slot 1 is CtrlRemote and ignores P2).
        if (player_two::isSteering(findOriginalLeader())) {
            revertToLeader();
            return;
        }

        // Revert on global events/cutscenes/game over or if the controlled actor disappeared.
        if (controlled == nullptr || isGlobalEvent()) {
            revertToLeader();
            return;
        }

        // Handle fatal fall off a cliff while swapped.
        handleFatalFall(controlled);
        if (sActiveCharId == 0) {
            return;
        }

        // Revert if P1 fled/sheathed, or if P1 is downed and no enemies remain.
        // Normal battle end also calls revertToLeader() from CBattleManager's resetPartyAfterBattle().
        if (!isInInterruption) {
            const bool noEnemiesWhileDown =
                controlled->hasActorStatus(ACTOR_STATE_DEFEATED) &&
                (bm == nullptr || bm->mEnemyActors.size() == 0);
            const bool leftBattle =
                !controlled->hasActorStatus(ACTOR_STATE_IN_BATTLE) &&
                !controlled->hasActorStatus(ACTOR_STATE_DEFEATED) &&
                !controlled->hasActorStatus(ACTOR_STATE_REVIVE);
            const bool coopSideDone = fights::areSeparate() && !fights::isInBattle(controlled);
            if (noEnemiesWhileDown || leftBattle || coopSideDone) {
                CfObjectActor* leader = findOriginalLeader();
                // If P1 fled while the original leader is downed and enemies are still registered, keep the swap
                // until enemies disengage (reverting to a downed leader mid-fight would trigger immediate game over).
                if (leftBattle && leader != nullptr && leader->isDead() && bm != nullptr &&
                    bm->mEnemyActors.size() != 0) {
                    return;
                }
                revertToLeader();
                // Pass P1's flee/sheathe command on to the restored leader so the whole party leaves battle.
                if (leftBattle && leader != nullptr && leader->hasActorStatus(ACTOR_STATE_IN_BATTLE)) {
                    leader->setObjFlags(ACTOR_WANTS_BATTLE_END);
                }
                return;
            }
            // Keep CfObjectSelectorData synchronized with the swapped-in character's target.
            syncSelectorTarget(controlled);
        }
    }

    // Poll manual swap input (works both while alive in battle and while downed in an active battle).
    if (const int dir = pollSwapDirection(); dir != 0) {
        cycle(dir);
    }
}

} // namespace battle_swap
} // namespace cf
