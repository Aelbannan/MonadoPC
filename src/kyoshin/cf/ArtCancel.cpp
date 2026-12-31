#include "kyoshin/cf/ArtCancel.hpp"

#include "kyoshin/action/CActInput.hpp"
#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/CArtsSet.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CfSoundMan.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "kyoshin/CTaskGameEff.hpp"
#include "kyoshin/plugin/BdatExtend.hpp"
#include "kyoshin/plugin/ocBdat.hpp"
#include "monado/profiles.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace cf::art_cancel {

// Keep ArtCancelRules.hpp mirrors synchronized with real game enums.
static_assert(atk_type::kPhysical == CAttackParam::ARTS_ATK_TYPE_PHYSICAL);
static_assert(atk_type::kEther == CAttackParam::ARTS_ATK_TYPE_ETHER);
static_assert(atk_type::kEffect == CAttackParam::ARTS_ATK_TYPE_EFFECT);
static_assert(atk_type::kAura == CAttackParam::ARTS_ATK_TYPE_AURA);
static_assert(atk_type::kAuraPhysical == CAttackParam::ARTS_ATK_TYPE_AURA_PHYSICAL);
static_assert(atk_type::kAuraEther == CAttackParam::ARTS_ATK_TYPE_AURA_ETHER);
static_assert(sp_proc::kStatus == CAttackParam::ARTS_PROC_STATUS);
static_assert(sp_proc::kStartCombo == CAttackParam::ARTS_PROC_START_COMBO);
static_assert(sp_proc::kDown == CAttackParam::ARTS_PROC_DOWN);
static_assert(sp_proc::kFaint == CAttackParam::ARTS_PROC_FAINT);
static_assert(status_id::kFaint == BATTLE_STATUS_FAINT);
static_assert(status_id::kDown == BATTLE_STATUS_DOWN);
static_assert(status_id::kBreak == BATTLE_STATUS_BREAK);
static_assert(status_id::kPhysResistDown == BATTLE_STATUS_PHYS_RESIST_DOWN);
static_assert(status_id::kEtherResistDown == BATTLE_STATUS_ETHER_RESIST_DOWN);

namespace {

struct ActorCancelState {
    u32 objectId = 0;
    bool hitResolved = false;
    bool inputPressedBeforeHit = false;
    bool activeMoveWasTimedCancel = false;
    bool pendingTimedCancel = false;
    s32 framesSinceHit = 0;
    s32 earlyRequestedActionNo = 0;
    u8 consecutiveArtCancels = 0;
};

constexpr size_t kMaxTrackedActors = 8;
std::array<ActorCancelState, kMaxTrackedActors> sActorStates{};

std::vector<u8> sExtendedSkillTable;
CustomSkillIds sSkillIds{};
u32 sTotalCancels = 0;
u32 sTimedCancels = 0;
u32 sArtToArtCancels = 0;

ActorCancelState* findState(u32 objectId) {
    if (objectId == 0) {
        return nullptr;
    }
    for (auto& st : sActorStates) {
        if (st.objectId == objectId) {
            return &st;
        }
    }
    return nullptr;
}

ActorCancelState* findOrAllocState(u32 objectId) {
    if (objectId == 0) {
        return nullptr;
    }
    if (ActorCancelState* existing = findState(objectId)) {
        return existing;
    }
    for (auto& st : sActorStates) {
        if (st.objectId == 0 || findObjectById(static_cast<int>(st.objectId)) == nullptr) {
            st = ActorCancelState{};
            st.objectId = objectId;
            return &st;
        }
    }
    // Overwrite slot 0 as a last resort if all slots are somehow full.
    sActorStates[0] = ActorCancelState{};
    sActorStates[0].objectId = objectId;
    return &sActorStates[0];
}

ArtSummary summarizeArt(const CAttackParam* arts) {
    ArtSummary s{};
    if (arts == nullptr) {
        return s;
    }
    s.atkType = arts->mAtkType;
    s.spProc = arts->mSpProc;
    s.targetType = arts->mTargetType;
    s.stType = arts->mStType;
    s.spVal1 = arts->mSpVal1;
    s.flags = arts->mFlags;
    return s;
}

void addGemRow(monado::bdat::TableExtender& ext,
               s32 templateRow,
               const char* name,
               const char* cylinderName,
               const char* caption,
               u8 element,
               u8 rvsType,
               u16 maxVal,
               const u8 lowers[6],
               const u8 uppers[6],
               u16& outSkillId) {
    auto row = ext.addRowFrom(templateRow);
    outSkillId = static_cast<u16>(row.rowId());
    row.setString("name", name)
        .setString("cylinder_name", cylinderName)
        .setString("rvs_caption", caption)
        .setU8("atr_type", element)
        .setU8("attach", 1) // SKILL_FITS_WEAPON
        .setU8("accum", 1)
        .setU8("val_type", 0)
        .setU8("rvs_type", rvsType)
        .setU16("rvs_status", 0) // Read directly from CBattleState::mGems to avoid mStatusBits overflow
        .setU16("max", maxVal)
        .setU16("money", 1500)
        .setU8("lower_E", lowers[0])
        .setU8("upper_E", uppers[0])
        .setU8("lower_D", lowers[1])
        .setU8("upper_D", uppers[1])
        .setU8("lower_C", lowers[2])
        .setU8("upper_C", uppers[2])
        .setU8("lower_B", lowers[3])
        .setU8("upper_B", uppers[3])
        .setU8("lower_A", lowers[4])
        .setU8("upper_A", uppers[4])
        .setU8("lower_S", lowers[5])
        .setU8("upper_S", uppers[5])
        .setU8("percent_E", 100)
        .setU8("percent_D", 100)
        .setU8("percent_C", 100)
        .setU8("percent_B", 100)
        .setU8("percent_A", 100)
        .setU8("percent_S", 100);
}

} // namespace

void registerEnhancedTables() {
    CBdat::clearTableOverrides();
    sExtendedSkillTable.clear();
    sSkillIds = CustomSkillIds{};

    if (!monado::profiles::isEnhanced()) {
        return;
    }

    const BdatHeader* baseSkills = CBdat::getBaseFP("BTL_skilllist");
    if (baseSkills == nullptr) {
        return;
    }

    monado::bdat::TableExtender ext(baseSkills);
    if (!ext.isValid()) {
        return;
    }

    // Use row 1 (Fire weapon skill) as a safe template for any auxiliary columns menus expect.
    const s32 templateRow = static_cast<s32>(CBdat::getRowBase(baseSkills));

    // 1. Cancel Power (Fire, Weapon, %, 5->30%, cap 50%)
    {
        const u8 lo[6] = {5, 10, 15, 20, 25, 30};
        const u8 hi[6] = {8, 13, 18, 23, 28, 30};
        addGemRow(ext, templateRow, "Cancel Power", "Cancel Power",
                  "Boosts damage and healing of timed art cancels by $1.",
                  cf::ELEMENT_FIRE, 3 /* VALUE_PERCENT */, 50, lo, hi, sSkillIds.cancelPower);
    }
    // 2. Cancel Recast (Wind, Weapon, %, 5->25%, cap 35%)
    {
        const u8 lo[6] = {5, 8, 12, 16, 20, 25};
        const u8 hi[6] = {7, 11, 15, 19, 23, 25};
        addGemRow(ext, templateRow, "Cancel Recast", "Cancel Recast",
                  "Reduces art cooldown on timed art cancels by $1.",
                  cf::ELEMENT_WIND, 3 /* VALUE_PERCENT */, 35, lo, hi, sSkillIds.cancelRecast);
    }
    // 3. Cancel Gauge (Water, Weapon, number, 3->15, cap 25)
    {
        const u8 lo[6] = {3, 5, 7, 10, 12, 15};
        const u8 hi[6] = {4, 6, 9, 11, 14, 15};
        addGemRow(ext, templateRow, "Cancel Gauge", "Cancel Gauge",
                  "Increases Talent and Party Gauge on timed cancels by $1.",
                  cf::ELEMENT_WATER, 1 /* VALUE_NUMBER */, 25, lo, hi, sSkillIds.cancelGauge);
    }
    // 4. Physical Cancel (Earth, Weapon, number, 1->4 max consecutive cancels, cap 4)
    {
        const u8 lo[6] = {1, 1, 2, 2, 3, 4};
        const u8 hi[6] = {1, 1, 2, 2, 3, 4};
        addGemRow(ext, templateRow, "Physical Cancel", "Physical Cancel",
                  "Allows chaining up to $1 consecutive Physical art cancels.",
                  cf::ELEMENT_EARTH, 1 /* VALUE_NUMBER */, 4, lo, hi, sSkillIds.physicalCancel);
    }
    // 5. Ether Cancel (Electric, Weapon, number, 1->4 max consecutive cancels, cap 4)
    {
        const u8 lo[6] = {1, 1, 2, 2, 3, 4};
        const u8 hi[6] = {1, 1, 2, 2, 3, 4};
        addGemRow(ext, templateRow, "Ether Cancel", "Ether Cancel",
                  "Allows chaining up to $1 consecutive Ether art cancels.",
                  cf::ELEMENT_ELECTRIC, 1 /* VALUE_NUMBER */, 4, lo, hi, sSkillIds.etherCancel);
    }

    sExtendedSkillTable = ext.build();
    if (!sExtendedSkillTable.empty()) {
        CBdat::setTableOverride("BTL_skilllist", reinterpret_cast<BdatHeader*>(sExtendedSkillTable.data()));
    } else {
        sSkillIds = CustomSkillIds{};
    }
}

const CustomSkillIds& getCustomSkillIds() {
    return sSkillIds;
}

u16 getCustomSkillIdForElement(u8 element) {
    if (!monado::profiles::isEnhanced()) {
        return 0;
    }
    switch (element) {
    case cf::ELEMENT_FIRE:
        return sSkillIds.cancelPower;
    case cf::ELEMENT_WIND:
        return sSkillIds.cancelRecast;
    case cf::ELEMENT_WATER:
        return sSkillIds.cancelGauge;
    case cf::ELEMENT_EARTH:
        return sSkillIds.physicalCancel;
    case cf::ELEMENT_ELECTRIC:
        return sSkillIds.etherCancel;
    default:
        return 0;
    }
}

s32 getGemValue(const CfObjectActor* actor, u16 skillId) {
    if (actor == nullptr || skillId == 0 || !monado::profiles::isEnhanced()) {
        return 0;
    }
    const CBattleStateGemTable* gems = const_cast<CfObjectActor*>(actor)->getGemTable();
    if (gems == nullptr) {
        return 0;
    }
    s32 total = 0;
    u16 cap = 0;
    for (int i = 0; i < 8; ++i) {
        const CBattleStateGem& entry = gems->entries[i];
        if (entry.mSkill == skillId) {
            total += entry.mValue;
            if (entry.mMax > cap) {
                cap = entry.mMax;
            }
        }
    }
    if (cap > 0 && total > static_cast<s32>(cap)) {
        total = static_cast<s32>(cap);
    }
    return total;
}

void onFrameTick(CfObjectActor* actor, bool hasActionInput, s32 requestedActionNo) {
    if (actor == nullptr || !monado::profiles::isEnhanced() || !cf::player_two::isSteeredByPerson(actor)) {
        return;
    }
    ActorCancelState* st = findOrAllocState(actor->mObjectId);
    if (st == nullptr) {
        return;
    }
    if (!st->hitResolved) {
        if (hasActionInput) {
            st->inputPressedBeforeHit = true;
            if (isArtActionNo(requestedActionNo)) {
                st->earlyRequestedActionNo = requestedActionNo;
            }
        }
    } else if (st->framesSinceHit < 1000) {
        st->framesSinceHit++;
    }
}

void onHit(CfObjectActor* actor, bool landed) {
    if (actor == nullptr || !landed || !monado::profiles::isEnhanced() || !cf::player_two::isSteeredByPerson(actor)) {
        return;
    }
    const CActorMove* move = actor->getMoveSnapshot();
    if (move == nullptr || move->mArts == nullptr) {
        move = actor->getMove();
    }
    if (move == nullptr || move->mArts == nullptr) {
        return;
    }
    const s32 requiredHits = std::max<s32>(1, static_cast<s32>(move->mArts->mDmgTime));
    if (actor->getMoveIndex() < requiredHits) {
        return;
    }
    ActorCancelState* st = findOrAllocState(actor->mObjectId);
    if (st != nullptr && !st->hitResolved) {
        st->hitResolved = true;
        st->framesSinceHit = 0;
    }
}

int tryCancel(CfObjectActor* actor, CActParamAnimGame* anim) {
    if (actor == nullptr || anim == nullptr || !monado::profiles::isEnhanced()) {
        return 0;
    }
    if (!cf::player_two::isSteeredByPerson(actor)) {
        return 0;
    }
    if (anim->mActionFrames < 1) {
        return 0;
    }

    ActorCancelState* st = findState(actor->mObjectId);
    if (st == nullptr || !st->hitResolved) {
        return 0;
    }

    // Accept fresh INPUT_ACTION, an engine-latched art, or a single early press remembered before onHit.
    const bool hasFreshInput = anim->mInput != nullptr && (anim->mInput->mInputFlags & CActInput::INPUT_ACTION) != 0;
    const bool hasLatched = anim->mIsActionLatched != 0 && isArtActionNo(static_cast<s32>(anim->mLatchedActionNo));
    const bool hasEarlyPress = st->inputPressedBeforeHit && isArtActionNo(st->earlyRequestedActionNo);
    if (!hasFreshInput && !hasLatched && !hasEarlyPress) {
        return 0;
    }

    const s32 requestedActionNo = hasFreshInput
                                      ? anim->mInput->mActionNo
                                      : (hasLatched ? static_cast<s32>(anim->mLatchedActionNo) : st->earlyRequestedActionNo);

    CBattleManager* bm = CBattleManager::getInstance();
    const bool inChain = bm != nullptr && bm->mChain.isRunningFor(actor);
    CfGameManager* gm = CfGameManager::getInstance();
    constexpr u32 kEventFreezeMask = GAME_FLAG_VISION_EVENT | GAME_FLAG_EVENT_STARTED |
                                     GAME_FLAG_REALTIME_EVENT | GAME_FLAG_EVENT_SEQUENCE |
                                     GAME_FLAG_EVENT_SCRIPT | GAME_FLAG_PC_CTRL_OFF;
    const bool inVisionOrEvent = gm != nullptr && gm->testGameFlags(kEventFreezeMask);

    const CActorMove* curMove = actor->getMoveSnapshot();
    if (curMove == nullptr || curMove->mArts == nullptr) {
        curMove = actor->getMove();
    }
    const CActorMove* nextMove = actor->getSelectedMove();
    if (curMove == nullptr || curMove->mArts == nullptr || nextMove == nullptr || nextMove->mArts == nullptr) {
        return 0;
    }

    // Ensure the requested art still matches the staged move and current input so a stale early press
    // cannot trigger an unrelated art (e.g. after toggling an aura off or taking a counter).
    if (requestedActionNo != nextMove->mActionNo ||
        (anim->mInput != nullptr && requestedActionNo != anim->mInput->mActionNo)) {
        st->earlyRequestedActionNo = 0;
        return 0;
    }

    CancelQuery q{};
    q.isEnhanced = true;
    q.isPlayerControlled = true;
    q.inChainAttack = inChain;
    q.inVision = inVisionOrEvent;
    q.isCasting = actor->hasActorStatus(cf::ACTOR_STATE_ANY_CAST);
    q.isDunban = (actor->mDataIndex == cf::CHARA_DUNBAN);
    q.currentActionNo = curMove->mActionNo;
    q.requestedActionNo = requestedActionNo;
    q.isAutoAttack = actor->hasActorStatus(cf::ACTOR_STATE_ATTACK);
    q.isArt = actor->hasActorStatus(cf::ACTOR_STATE_ARTS) || actor->hasActorStatus(cf::ACTOR_STATE_TALENT_ARTS);
    q.hitResolved = st->hitResolved;
    q.inputPressedBeforeHit = st->inputPressedBeforeHit;
    q.framesSinceHit = st->framesSinceHit;
    q.consecutiveArtCancels = st->consecutiveArtCancels;
    q.maxPhysicalCancels = static_cast<u8>(std::clamp<s32>(getGemValue(actor, sSkillIds.physicalCancel), 0, 255));
    q.maxEtherCancels = static_cast<u8>(std::clamp<s32>(getGemValue(actor, sSkillIds.etherCancel), 0, 255));
    q.prevArt = summarizeArt(curMove->mArts);
    q.nextArt = summarizeArt(nextMove->mArts);

    const CancelDecision decision = evaluateCancel(q);
    if (!decision.allowed) {
        return 0;
    }

    st->pendingTimedCancel = decision.timed;
    st->consecutiveArtCancels = decision.nextConsecutiveCount;
    st->hitResolved = false;
    st->framesSinceHit = 0;
    st->inputPressedBeforeHit = false;
    st->earlyRequestedActionNo = 0;

    sTotalCancels++;
    if (decision.timed) {
        sTimedCancels++;
    }
    if (decision.kind != CancelKind::AutoToArt) {
        sArtToArtCancels++;
    }

    anim->clearLatchedAction();
    anim->mData.clearActionWindow();
    if (anim->mInput != nullptr) {
        anim->mStartBranch = anim->mInput->mActBranch;
    }
    anim->startSlotAnim(cf::ACTION_ATTACK, !anim->mData.hasOverlay());
    anim->mStartBranch = -1;
    // onTransition consumes pendingTimedCancel synchronously inside startSlotAnim; clear it
    // here so a failed startSlotAnim can never leak a timed flag onto a future attack.
    st->pendingTimedCancel = false;
    return 1;
}

void onTransition(CfObjectActor* actor, u32 prevKind, u32 nextKind) {
    if (actor == nullptr) {
        return;
    }
    ActorCancelState* st = findState(actor->mObjectId);
    if (st == nullptr) {
        return;
    }
    if (nextKind == cf::ACTION_ATTACK && prevKind == cf::ACTION_ATTACK) {
        st->activeMoveWasTimedCancel = st->pendingTimedCancel;
        st->pendingTimedCancel = false;
        st->hitResolved = false;
        st->framesSinceHit = 0;
        st->inputPressedBeforeHit = false;
        st->earlyRequestedActionNo = 0;
    } else if (nextKind == cf::ACTION_ATTACK) {
        st->activeMoveWasTimedCancel = false;
        st->pendingTimedCancel = false;
        st->hitResolved = false;
        st->framesSinceHit = 0;
        st->inputPressedBeforeHit = false;
        st->earlyRequestedActionNo = 0;
    } else {
        st->activeMoveWasTimedCancel = false;
        st->pendingTimedCancel = false;
        st->hitResolved = false;
        st->framesSinceHit = 0;
        st->inputPressedBeforeHit = false;
        st->earlyRequestedActionNo = 0;
        st->consecutiveArtCancels = 0;
    }
}

void onStartMove(CfObjectActor* actor, CAttackParam* subObj) {
    if (actor == nullptr || subObj == nullptr || !monado::profiles::isEnhanced()) {
        return;
    }
    ActorCancelState* st = findState(actor->mObjectId);
    if (st == nullptr || !st->activeMoveWasTimedCancel) {
        return;
    }

    // Recast reduction (10% base + Cancel Recast gem, floored at 0.25x).
    const s32 recastGem = getGemValue(actor, sSkillIds.cancelRecast);
    const f32 recastMul = computeRecastMultiplier(true, recastGem);
    subObj->mRecastLeft *= recastMul;

    // Cancel Gauge gem: Talent Gauge (or rifle cooling for Sharla) + Party Gauge.
    const s32 gaugeGem = getGemValue(actor, sSkillIds.cancelGauge);
    if (gaugeGem > 0) {
        const bool isSharla = (actor->mDataIndex == cf::CHARA_SHARLA);
        const f32 tpDelta = computeTalentGaugeDelta(true, gaugeGem, isSharla);
        if (tpDelta != 0.0f) {
            actor->addTp(tpDelta);
        }
        const s32 partyDelta = computePartyGaugeDelta(true, gaugeGem);
        if (partyDelta > 0 && CBattleManager::getInstance() != nullptr) {
            CBattleManager::getInstance()->mPartyGauge.addClamped(partyDelta);
        }
    }

    // Subtle cue shimmer + softer chime SFX on timed cancel.
    CTaskGameEff::createCasterEffect(0xC0, static_cast<CfObjectMove*>(actor));
    CfSoundMan::playSound(CfSoundMan::RECORD_COMMON, 0x1B6, 0, 0, 0.5f);
}

f32 getActiveDamageBonus(const CfObjectActor* actor) {
    if (actor == nullptr || !monado::profiles::isEnhanced()) {
        return 0.0f;
    }
    const ActorCancelState* st = findState(actor->mObjectId);
    if (st == nullptr || !st->activeMoveWasTimedCancel) {
        return 0.0f;
    }
    return computeDamageBonus(true, getGemValue(actor, sSkillIds.cancelPower));
}

f32 getActiveHealBonus(const CfObjectActor* actor) {
    if (actor == nullptr || !monado::profiles::isEnhanced()) {
        return 0.0f;
    }
    const ActorCancelState* st = findState(actor->mObjectId);
    if (st == nullptr || !st->activeMoveWasTimedCancel) {
        return 0.0f;
    }
    return computeHealBonus(true, getGemValue(actor, sSkillIds.cancelPower));
}

void resetActor(const CfObjectActor* actor) {
    if (actor == nullptr) {
        return;
    }
    if (ActorCancelState* st = findState(actor->mObjectId)) {
        *st = ActorCancelState{};
    }
}

void resetAll() {
    for (auto& st : sActorStates) {
        st = ActorCancelState{};
    }
    sTotalCancels = 0;
    sTimedCancels = 0;
    sArtToArtCancels = 0;
}

Telemetry getTelemetry(const CfObjectActor* leader) {
    Telemetry t{};
    t.totalCancels = sTotalCancels;
    t.timedCancels = sTimedCancels;
    t.artToArtCancels = sArtToArtCancels;
    if (leader != nullptr) {
        if (const ActorCancelState* st = findState(leader->mObjectId)) {
            t.leaderHitResolved = st->hitResolved;
            t.leaderFramesSinceHit = st->hitResolved ? st->framesSinceHit : -1;
        }
    }
    return t;
}

} // namespace cf::art_cancel
