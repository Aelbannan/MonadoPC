#include "kyoshin/cf/ImprovedPartyAIBridge.hpp"
#include "kyoshin/cf/ImprovedPartyAI.hpp"
#include "kyoshin/cf/ToppleLockout.hpp"

#include "monado/gambits.hpp"
#include "monado/profiles.hpp"

#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CArtsSet.hpp"
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/CPcEffect07.hpp"
#include "kyoshin/cf/CVision.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/EnhancedArts.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/CfEnumListHolder.hpp"
#include "kyoshin/cf/object/CAIAction.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectEne.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"

namespace cf {
namespace {

// Compile-time checks keeping ImprovedPartyAI.hpp's standalone mirrors locked to engine enums.
static_assert(improved_ai::kElemNone == ELEMENT_NONE, "kElemNone mismatch");
static_assert(improved_ai::kElemFire == ELEMENT_FIRE, "kElemFire mismatch");
static_assert(improved_ai::kElemWater == ELEMENT_WATER, "kElemWater mismatch");
static_assert(improved_ai::kElemElectric == ELEMENT_ELECTRIC, "kElemElectric mismatch");
static_assert(improved_ai::kElemIce == ELEMENT_ICE, "kElemIce mismatch");
static_assert(improved_ai::kElemWind == ELEMENT_WIND, "kElemWind mismatch");
static_assert(improved_ai::kElemEarth == ELEMENT_EARTH, "kElemEarth mismatch");

static_assert(improved_ai::kStBind == BATTLE_STATUS_BIND, "kStBind mismatch");
static_assert(improved_ai::kStSleep == BATTLE_STATUS_SLEEP, "kStSleep mismatch");
static_assert(improved_ai::kStArtsSeal == BATTLE_STATUS_ARTS_SEAL, "kStArtsSeal mismatch");
static_assert(improved_ai::kStFaint == BATTLE_STATUS_FAINT, "kStFaint mismatch");
static_assert(improved_ai::kStDown == BATTLE_STATUS_DOWN, "kStDown mismatch");
static_assert(improved_ai::kStBreak == BATTLE_STATUS_BREAK, "kStBreak mismatch");
static_assert(improved_ai::kStBarrier == BATTLE_STATUS_BARRIER, "kStBarrier mismatch");
static_assert(improved_ai::kStPhysResistDown == BATTLE_STATUS_PHYS_RESIST_DOWN, "kStPhysResistDown mismatch");
static_assert(improved_ai::kStEtherResistDown == BATTLE_STATUS_ETHER_RESIST_DOWN, "kStEtherResistDown mismatch");
static_assert(improved_ai::kStStrDown == BATTLE_STATUS_STR_DOWN, "kStStrDown mismatch");
static_assert(improved_ai::kStAgiDown == BATTLE_STATUS_AGI_DOWN, "kStAgiDown mismatch");
static_assert(improved_ai::kStEthDown == BATTLE_STATUS_ETH_DOWN, "kStEthDown mismatch");
static_assert(improved_ai::kStDot == BATTLE_STATUS_DOT, "kStDot mismatch");
static_assert(improved_ai::kStDotA == BATTLE_STATUS_DOT_A, "kStDotA mismatch");
static_assert(improved_ai::kStDotD == BATTLE_STATUS_DOT_D, "kStDotD mismatch");
static_assert(improved_ai::kStArtsGuard == BATTLE_STATUS_ARTS_GUARD, "kStArtsGuard mismatch");
static_assert(improved_ai::kStPierceArmour == BATTLE_STATUS_PIERCE_ARMOUR, "kStPierceArmour mismatch");
static_assert(improved_ai::kStEvade == BATTLE_STATUS_EVADE, "kStEvade mismatch");
static_assert(improved_ai::kStHateCut == BATTLE_STATUS_HATE_CUT, "kStHateCut mismatch");
static_assert(improved_ai::kStHeal == BATTLE_STATUS_HEAL, "kStHeal mismatch");
static_assert(improved_ai::kStCureDebuffs == BATTLE_STATUS_CURE_DEBUFFS, "kStCureDebuffs mismatch");
static_assert(improved_ai::kStRemoveBuffs == BATTLE_STATUS_REMOVE_BUFFS, "kStRemoveBuffs mismatch");
static_assert(improved_ai::kStRemoveEnemyAuras == BATTLE_STATUS_REMOVE_ENEMY_AURAS, "kStRemoveEnemyAuras mismatch");
static_assert(improved_ai::kStAddHate == BATTLE_STATUS_ADD_HATE, "kStAddHate mismatch");
static_assert(improved_ai::kStTpToHate == BATTLE_STATUS_TP_TO_HATE, "kStTpToHate mismatch");
static_assert(improved_ai::kStGiveHp == BATTLE_STATUS_GIVE_HP, "kStGiveHp mismatch");
static_assert(improved_ai::kStAllResistUp == BATTLE_STATUS_ALL_RESIST_UP, "kStAllResistUp mismatch");
static_assert(improved_ai::kStDuel == BATTLE_STATUS_DUEL, "kStDuel mismatch");
static_assert(improved_ai::kStVanish == BATTLE_STATUS_VANISH, "kStVanish mismatch");
static_assert(improved_ai::kStReflect == BATTLE_STATUS_REFLECT, "kStReflect mismatch");
static_assert(improved_ai::kStPlayDead == BATTLE_STATUS_PLAY_DEAD, "kStPlayDead mismatch");
static_assert(improved_ai::kStCureAndRegenerate == BATTLE_STATUS_CURE_AND_REGENERATE, "kStCureAndRegenerate mismatch");
static_assert(improved_ai::kStHateStance == BATTLE_STATUS_HATE_STANCE, "kStHateStance mismatch");
static_assert(improved_ai::kStMinHate == BATTLE_STATUS_MIN_HATE, "kStMinHate mismatch");
static_assert(improved_ai::kStHasteAndCure == BATTLE_STATUS_HASTE_AND_CURE, "kStHasteAndCure mismatch");
static_assert(improved_ai::kStFaintByHeldStatus == BATTLE_STATUS_FAINT_BY_HELD_STATUS, "kStFaintByHeldStatus mismatch");
static_assert(improved_ai::kStHealByDebuffs == BATTLE_STATUS_HEAL_BY_DEBUFFS, "kStHealByDebuffs mismatch");
static_assert(improved_ai::kStElementAuraWide == BATTLE_STATUS_ELEMENT_AURA_WIDE, "kStElementAuraWide mismatch");
static_assert(improved_ai::kStHpToTp == BATTLE_STATUS_HP_TO_TP, "kStHpToTp mismatch");
static_assert(improved_ai::kStAuraSeal == BATTLE_STATUS_AURA_SEAL, "kStAuraSeal mismatch");

static_assert(improved_ai::kCondNone == CAttackParam::ARTS_COND_NONE, "kCondNone mismatch");
static_assert(improved_ai::kCondSide == CAttackParam::ARTS_COND_SIDE, "kCondSide mismatch");
static_assert(improved_ai::kCondBack == CAttackParam::ARTS_COND_BACK, "kCondBack mismatch");
static_assert(improved_ai::kCondCombo == CAttackParam::ARTS_COND_COMBO, "kCondCombo mismatch");
static_assert(improved_ai::kCondTargetDown == CAttackParam::ARTS_COND_TARGET_DOWN, "kCondTargetDown mismatch");
static_assert(improved_ai::kCondTargetArmoured == CAttackParam::ARTS_COND_TARGET_ARMOURED, "kCondTargetArmoured mismatch");

static_assert(improved_ai::kProcStatus == CAttackParam::ARTS_PROC_STATUS, "kProcStatus mismatch");
static_assert(improved_ai::kProcPower == CAttackParam::ARTS_PROC_POWER, "kProcPower mismatch");
static_assert(improved_ai::kProcDown == CAttackParam::ARTS_PROC_DOWN, "kProcDown mismatch");
static_assert(improved_ai::kProcFaint == CAttackParam::ARTS_PROC_FAINT, "kProcFaint mismatch");
static_assert(improved_ai::kProcStartCombo == CAttackParam::ARTS_PROC_START_COMBO, "kProcStartCombo mismatch");
static_assert(improved_ai::kProcDown3Seconds == CAttackParam::ARTS_PROC_DOWN_3_SECONDS, "kProcDown3Seconds mismatch");

static_assert(improved_ai::kTargetEnemy == CAttackParam::ARTS_TARGET_ENEMY, "kTargetEnemy mismatch");
static_assert(improved_ai::kTargetSelf == CAttackParam::ARTS_TARGET_SELF, "kTargetSelf mismatch");
static_assert(improved_ai::kTargetAlly == CAttackParam::ARTS_TARGET_ALLY, "kTargetAlly mismatch");
static_assert(improved_ai::kTargetFallenAlly == CAttackParam::ARTS_TARGET_FALLEN_ALLY, "kTargetFallenAlly mismatch");
static_assert(improved_ai::kTargetOtherAllies == CAttackParam::ARTS_TARGET_OTHER_ALLIES, "kTargetOtherAllies mismatch");
static_assert(improved_ai::kAtkTypeAura == CAttackParam::ARTS_ATK_TYPE_AURA, "kAtkTypeAura mismatch");

constexpr float kAoeEnemyRadiusSq = 12.0f * 12.0f;
constexpr float kAoeHealRadiusSq = 18.0f * 18.0f;

float distSq(const CfObjectActor* a, const CfObjectActor* b) {
    const float dx = a->mPos.x - b->mPos.x;
    const float dy = a->mPos.y - b->mPos.y;
    const float dz = a->mPos.z - b->mPos.z;
    return dx * dx + dy * dy + dz * dz;
}

bool isMapWithoutMonado() {
    return ((1 << (gmMapId - 1)) & 0xFE000) != 0;
}

bool isMonadoStoryLocked() {
    int scenario = getGameFlag(FLAG_SCENARIO);
    return 0x108 < scenario && scenario < 0x116 && isMapWithoutMonado();
}

bool isMechonTarget(CfObjectActor* owner, CfObjectActor* target) {
    if (target == nullptr) return false;
    const u32 family = target->getFamily();
    if (family == CActorParam::FAMILY_ARMOURED) return true;
    if (family == CActorParam::FAMILY_FULLY_ARMOURED &&
        (owner->mActorFlags & CActorParam::ACTOR_FLAG_PIERCE_ALL_ARMOUR) != 0) {
        return true;
    }
    return false;
}

bool hasCurableDebuff(CfObjectActor* actor) {
    if (actor == nullptr || actor->isDead()) return false;
    constexpr u32 kKept = CBattleStateEntry::SOURCE_SELF_EVENT | CBattleStateEntry::SOURCE_GEM |
                          CBattleStateEntry::SOURCE_GEM_ATTACK;
    for (int i = 0; i < 32; i++) {
        const CBattleStateEntry* e = actor->getDebuffEntry(i);
        if (e->mId != 0 && ((e->mSource & kKept) == 0 || e->mTimeLeft != 0)) {
            return true;
        }
    }
    return false;
}

// Let vanilla AI handle urgent party commands (Revive, Wake, Help Up) before combat arts.
bool anyAllyNeedsPartyCommand(CfObjectActor* owner) {
    if (!getGameFlag(FLAG_TUTORIAL_SUDDEN_COMMU)) {
        return false;
    }
    const bool canRevive = CBattleManager::getInstance()->mPartyGauge.gaugeValue >= 100;
    CfEnumListHolder allies;
    allies.get()->startEnumObjects(CfObjEnumList::ENUM_PC, 0);
    fights::filterInReach(allies.get(), owner);
    for (u32 i = 0; i < allies.get()->mObjList.mCount; i++) {
        CfObjectActor* ally = getObjectActor(allies.get()->getObjectAt(i));
        if (ally == nullptr || ally == owner) continue;
        if (ally->isDead()) {
            if (canRevive && ally->hasActorStatus(ACTOR_STATE_DEFEATED)) {
                return true;
            }
            continue;
        }
        if (ally->hasActorStatus(ACTOR_STATE_BLOWN_AWAY)) continue;
        if (ally->isStatusActive(BATTLE_STATUS_SLEEP) || ally->isStatusActive(BATTLE_STATUS_FAINT) ||
            ally->isStatusActive(BATTLE_STATUS_DOWN)) {
            return true;
        }
    }
    return false;
}

// Those that REMOVE_ENEMY_AURAS removes, so not EVADES_ALL
bool hasEnemyAura(CfObjectActor* target) {
    if (target == nullptr || target->isStatusActive(BATTLE_STATUS_AURA_SEAL)) {
        return false;
    }
    return target->isStatusActive(BATTLE_STATUS_LEVEL_UP) ||
           target->isStatusActive(BATTLE_STATUS_AIM_AT_ONE) ||
           target->isStatusActive(BATTLE_STATUS_ENEMY_REGENERATION) ||
           target->isStatusActive(BATTLE_STATUS_ENEMY_EVASION) ||
           target->mHeldStatusId != 0;
}

bool hasActiveSpikes(CfObjectActor* target) {
    if (target == nullptr || cf::topple_lockout::isSpikeSuppressed(target)) {
        return false;
    }
    return (target->mActorFlags & CActorParam::ACTOR_FLAG_SPIKES) != 0;
}

// Whether REMOVE_BUFFS finds a buff to remove (CBattleManager::applyBattleEvent)
bool hasRemovableBuff(CfObjectActor* target) {
    constexpr u32 kKept = CBattleStateEntry::SOURCE_SELF_EVENT | CBattleStateEntry::SOURCE_GEM |
                          CBattleStateEntry::SOURCE_GEM_ATTACK;
    for (int i = 0; i < 32; i++) {
        const CBattleStateEntry* entry = target->getBuffEntry(i);
        if (entry->mId != 0 && (entry->mGroup == 0 || !isHeldStatus(entry->mGroup)) &&
            (entry->mSource & kKept) == 0) {
            return true;
        }
    }
    return false;
}

bool isValidEnemyTarget(CfObjectActor* owner, CfObjectActor* target) {
    return target != nullptr && target != owner && !target->isDead() &&
           (target->mKindFlags & CfObject::KIND_ENE) != 0 &&
           !fights::areApart(owner, target);
}

CfObjectActor* resolveCombatTarget(CAIAction* ai, CfObjectActor* owner) {
    // 1. Honor Lock-On (BATTLE_STATUS_TARGET_LOCK) ahead of orders and own target, matching vanilla AI.
    if (owner->isStatusActive(BATTLE_STATUS_TARGET_LOCK)) {
        CBattleStateEntry* lock = owner->findStatusEntry(BATTLE_STATUS_TARGET_LOCK);
        if (lock != nullptr && lock->mValue != 0) {
            CfObjectActor* locked = getObjectActor(findObjectById((int)lock->mValue));
            if (isValidEnemyTarget(owner, locked)) {
                return locked;
            }
        }
    }

    // 2. Focus Attacks order, then own target.
    u32 targetId = ai->mOrderTargetId;
    if (targetId == 0) {
        targetId = owner->getTargetId();
    }
    CfObjectActor* target = getObjectActor(findObjectById((int)targetId));
    if (isValidEnemyTarget(owner, target)) {
        return target;
    }

    // 3. Fall back to this fight's leader (respecting split-screen separate fights).
    CfObjectActor* leader = fights::getLeader(owner);
    if (leader != nullptr && leader != owner) {
        CfObjectActor* leaderTarget = getObjectActor(findObjectById((int)leader->getTargetId()));
        if (isValidEnemyTarget(owner, leaderTarget)) {
            return leaderTarget;
        }
    }
    return nullptr;
}

void fillVisionSnapshot(improved_ai::VisionSnapshot& out, CfObjectActor* owner) {
    if (fights::isLeftAlone(owner)) {
        return;
    }
    CVisionSub* vision = CBattleManager::getInstance()->getActiveVision();
    if (vision == nullptr || vision->mActorId == 0 || vision->mArts == nullptr) {
        return;
    }
    if ((vision->mFlags & CVisionSub::VISION_CARRIED_OUT) || (vision->mFlags & CVisionSub::VISION_TIME_OVER)) {
        return;
    }
    CfObjectActor* target = getObjectActor(findObjectById((int)vision->mTargetId));
    CfObjectActor* attacker = getObjectActor(findObjectById((int)vision->mActorId));
    if (target == nullptr || attacker == nullptr || fights::areApart(owner, attacker)) {
        return;
    }
    out.active = true;
    out.attackerId = vision->mActorId;
    out.targetId = vision->mTargetId;
    out.targetIsAlly = (target == owner) || owner->isSameSide(target);
    out.targetAlive = !target->isDead();
    out.timeLeft = vision->getTimeLeft();
    out.artLevel = vision->mArts->getArtsLevel();
    out.isTalentArt = (vision->mArts->getArtsType() == 1);
    out.isPhysical = !out.isTalentArt && (vision->mArts->mAtkType == CAttackParam::ARTS_ATK_TYPE_PHYSICAL ||
                                          vision->mArts->mAtkType == CAttackParam::ARTS_ATK_TYPE_AURA_PHYSICAL);
    out.isEther = !out.isTalentArt && (vision->mArts->mAtkType == CAttackParam::ARTS_ATK_TYPE_ETHER ||
                                       vision->mArts->mAtkType == CAttackParam::ARTS_ATK_TYPE_AURA_ETHER);
    out.alwaysHits = (vision->mArts->mFlags & CAttackParam::ARTS_FLAG_ALWAYS_HITS) != 0;
    out.hasDamage = vision->getVisionDamage() > 0;
    CBattleStateEntry* guard = target->findTopStatusEntry(BATTLE_STATUS_ARTS_GUARD);
    out.targetHasArtsGuard = (guard != nullptr && guard->mValue >= out.artLevel);
    out.targetHasEvade = target->isStatusActive(BATTLE_STATUS_EVADE);
    out.targetHasArmour = target->isStatusActive(BATTLE_STATUS_ALL_RESIST_UP);
    out.targetHasBarrier = target->isStatusActive(BATTLE_STATUS_BARRIER);
}

void fillArtsSnapshots(std::array<improved_ai::ArtSnapshot, 16>& out, CfObjectActor* owner) {
    CArtsSet* artsSet = owner->getArtsSet();
    if (artsSet == nullptr) return;

    for (int i = 0; i < 16; i++) {
        if (!artsSet->getSlotByFlatIdx((s16)i)) continue;
        CArtsParam* p = artsSet->getArtsParamByIdx(i);
        if (p == nullptr || p->mName.empty()) continue;

        improved_ai::ArtSnapshot& snap = out[i];
        snap.equipped = true;
        snap.artIdx = p->mIdx;
        snap.artLevel = p->getArtsLevel();
        snap.isMonado = (p->mFlags & CAttackParam::ARTS_FLAG_MONADO) != 0;
        snap.isAura = (p->mAtkType == CAttackParam::ARTS_ATK_TYPE_AURA);
        snap.isHeldAura = isHeldStatus(p->mStType);
        snap.isAttack = (p->mAtkType == CAttackParam::ARTS_ATK_TYPE_PHYSICAL ||
                         p->mAtkType == CAttackParam::ARTS_ATK_TYPE_ETHER ||
                         p->mAtkType == CAttackParam::ARTS_ATK_TYPE_AURA_PHYSICAL ||
                         p->mAtkType == CAttackParam::ARTS_ATK_TYPE_AURA_ETHER);
        snap.isAoe = (p->mRangeType != CAttackParam::ARTS_RANGE_TYPE_NORMAL);
        snap.element = p->mElem;
        snap.stType = p->mStType;
        snap.spCond = p->mSpCond;
        snap.spProc = p->mSpProc;
        snap.spVal1 = p->mSpVal1;
        snap.targetType = p->mTargetType;
        snap.tpCost = p->getTpCost();

        const int useNoRange = p->checkUse(owner, CAttackParam::USE_NO_TARGET);
        snap.ready = (useNoRange == 0);
        const int useNoRangeNoTp = p->checkUse(owner, CAttackParam::USE_NO_TARGET | CAttackParam::USE_NO_TP);
        snap.readyIfTp = (useNoRangeNoTp == 0);

        if (p->mTargetType == CAttackParam::ARTS_TARGET_SELF) {
            snap.inRange = true;
        } else {
            snap.inRange = p->isUsable(owner, CAttackParam::USE_NO_TARGET);
        }
    }
}

void scanAllies(CfObjectActor* owner, bool needDebuffScan, improved_ai::GenericAIState& g) {
    CfEnumListHolder allies;
    allies.get()->startEnumObjects(CfObjEnumList::ENUM_PC, CfObjEnumList::ENUM_OPT_ALIVE);
    fights::filterInReach(allies.get(), owner);
    for (u32 i = 0; i < allies.get()->mObjList.mCount; i++) {
        CfObjectActor* ally = getObjectActor(allies.get()->getObjectAt(i));
        if (ally == nullptr || ally->isDead()) continue;
        const float ratio = ally->getHpRatio();
        if (g.lowestHpAllyId == 0 || ratio < g.lowestHpAllyRatio) {
            g.lowestHpAllyId = ally->getObjectId();
            g.lowestHpAllyRatio = ratio;
        }
        if (ally != owner && (g.lowestOtherAllyId == 0 || ratio < g.lowestOtherAllyRatio)) {
            g.lowestOtherAllyId = ally->getObjectId();
            g.lowestOtherAllyRatio = ratio;
        }
        if (ratio < 0.75f && distSq(owner, ally) <= kAoeHealRadiusSq) {
            ++g.nearbyLowHpAllyCount;
        }
        if (needDebuffScan && g.debuffedAllyId == 0 && hasCurableDebuff(ally)) {
            g.debuffedAllyId = ally->getObjectId();
        }
    }
}

void scanEnemies(CfObjectActor* owner, CfObjectActor* primaryTarget, bool needUntargeted, bool needAoeCount,
                 improved_ai::GenericAIState& g) {
    if (!needUntargeted && !needAoeCount) return;

    if (needAoeCount) {
        CfEnumListHolder enemies;
        enemies.get()->startEnumObjects(CfObjEnumList::ENUM_BATTLE_ENE, CfObjEnumList::ENUM_OPT_ALIVE);
        fights::filterInReach(enemies.get(), owner);
        for (u32 i = 0; i < enemies.get()->mObjList.mCount; i++) {
            CfObjectActor* enemy = getObjectActor(enemies.get()->getObjectAt(i));
            if (enemy == nullptr || enemy->isDead()) continue;
            const bool nearOwner = distSq(owner, enemy) <= kAoeEnemyRadiusSq;
            const bool nearTarget = distSq(primaryTarget, enemy) <= kAoeEnemyRadiusSq;
            if (nearOwner || nearTarget) {
                ++g.nearbyEnemyCount;
                if (enemy->isStatusActive(BATTLE_STATUS_SLEEP)) {
                    g.sleepingEnemyNearby = true;
                }
            }
        }
    }

    if (needUntargeted) {
        CfEnumListHolder enemies;
        enemies.get()->startEnumObjects(CfObjEnumList::ENUM_BATTLE_ENE, CfObjEnumList::ENUM_OPT_ALIVE);
        fights::filterInReach(enemies.get(), owner);
        enemies.get()->filterUntargeted(owner->getObjectId(), 0);
        for (u32 i = 0; i < enemies.get()->mObjList.mCount; i++) {
            CfObjectActor* enemy = getObjectActor(enemies.get()->getObjectAt(i));
            if (enemy == nullptr || enemy == primaryTarget || enemy->isDead()) continue;
            if (enemy->isStatusActive(BATTLE_STATUS_SLEEP)) continue;
            g.untargetedEnemyId = enemy->getObjectId();
            break;
        }
    }
}

bool checkTalentArtReady(CfObjectActor* owner, int& outTargetType) {
    outTargetType = improved_ai::kTargetEnemy;
    if (owner->getArtsSet() == nullptr || !owner->getArtsSet()->getArtsSlotRC(2, 0)) {
        return false;
    }
    CArtsParam* talent = owner->getArtsSet()->getArtsParamRC2(2, 0);
    if (talent == nullptr || owner->isStatusActive(BATTLE_STATUS_NO_TALENT_ARTS)) {
        return false;
    }
    outTargetType = talent->mTargetType;
    const bool enhanced = monado::profiles::isEnhanced();
    if (enhanced_arts::isMeliaElementalDischarge(owner->mDataIndex, talent->mArtsId, enhanced) &&
        gpPcEffectData != nullptr && gpPcEffectData->mStartCooldown > 0.0f) {
        return false;
    }
    // For Sharla's Cool Off, omit USE_SPECIAL_RULES (which blocks all arts at TP >= 100) so Cool Off can fire at full heat.
    const int skipFlags = enhanced_arts::isSharlaCoolOff(owner->mDataIndex, talent->mArtsId, enhanced)
        ? CAttackParam::USE_SPECIAL_RULES
        : 0;
    return talent->checkUse(owner, skipFlags) == 0;
}

bool enqueueDecision(CAIAction* ai, CfObjectActor* owner, const improved_ai::AIDecision& d) {
    if (d.kind == improved_ai::DecisionKind::None) {
        return false;
    }

    CAIActionSlot slot;
    slot.mDelay = 0.0f;

    switch (d.kind) {
    case improved_ai::DecisionKind::UseArt:
        if (d.artIdx < 0 || d.artIdx >= 16) return false;
        slot.entry.mType = static_cast<u8>(CAIActionEntry::AI_ACTION_ARTS_0 + d.artIdx);
        break;
    case improved_ai::DecisionKind::UseTalentArt:
        slot.entry.mType = CAIActionEntry::AI_ACTION_TALENT_ARTS_0;
        break;
    case improved_ai::DecisionKind::MoveBehind:
        slot.entry.mType = CAIActionEntry::AI_ACTION_GO_BEHIND;
        break;
    case improved_ai::DecisionKind::MoveBeside:
        slot.entry.mType = CAIActionEntry::AI_ACTION_GO_BESIDE;
        break;
    default:
        return false;
    }

    if (d.targetId != 0) {
        slot.entry.mTarget = CAIActionEntry::AI_ACTION_TARGET_GIVEN;
        slot.mTargetId = d.targetId;
    } else {
        slot.entry.mTarget = CAIActionEntry::AI_ACTION_TARGET_DEFAULT;
        slot.mTargetId = 0;
    }
    if (d.takesTarget) {
        slot.entry.flags |= CAIActionEntry::AI_ACTION_FLAG_TAKES_TARGET;
    }
    if (d.oneTry) {
        slot.entry.flags |= CAIActionEntry::AI_ACTION_FLAG_ONE_TRY;
    }

    // Validate on a copy: checkAction mutates AI_ACTION_FLAG_CASTING on cast-time arts,
    // which would make fetchAction/CtrlAct skip the cast if the mutated slot were queued.
    CAIActionSlot probe = slot;
    if (!ai->checkAction(&probe)) {
        return false;
    }

    // Only change battle target when targeting a valid enemy (never self or an ally).
    if (slot.mTargetId != 0 && slot.mTargetId != owner->getTargetId() && d.takesTarget) {
        CfObjectActor* newTarget = getObjectActor(findObjectById((int)slot.mTargetId));
        if (isValidEnemyTarget(owner, newTarget)) {
            owner->mImpl->changeTarget(slot.mTargetId);
        }
    }

    ai->pushActionBack(&slot);
    return true;
}

uint32_t sImprovedAIDecisions = 0;

} // namespace

bool tryImprovedPartyAI(CAIAction* ai) {
    if (!monado::profiles::isEnhanced()) {
        return false;
    }
    if (ai == nullptr || ai->mOwner == nullptr) {
        return false;
    }

    CfObjectActor* owner = ai->mOwner;
    if (!(owner->mKindFlags & CfObject::KIND_PC)) {
        return false;
    }
    if (players::isPlayer(owner)) {
        return false;
    }
    if (owner->mDataIndex < 1 || owner->mDataIndex > 8) {
        return false;
    }

    // Respect "Come to Me!" (RING_ORDER_GIVEN), party commands, Chain Attacks, and Vision Tell.
    if (ai->ring.testFlag(CAIActionRing::RING_ORDER_GIVEN) ||
        owner->hasActorStatus(ACTOR_STATE_COMMAND) || owner->checkObjFlags(ACTOR_WANTS_COMMAND) ||
        CBattleManager::getInstance()->mChain.isRunningFor(owner) ||
        CBattleManager::isVisionTellRunningFor(owner)) {
        return false;
    }
    if (anyAllyNeedsPartyCommand(owner)) {
        return false;
    }

    CfObjectActor* target = resolveCombatTarget(ai, owner);
    if (target == nullptr) {
        return false;
    }

    const monado::gambits::CharacterConfig cfg = monado::gambits::getCharacter(owner->mDataIndex);

    // Quick scan to see whether we need optional enemy/debuff scans this frame.
    bool hasAnyRule = false;
    bool needDebuffScan = false;
    bool needUntargetedScan = false;
    bool needAoeEnemyScan = false;
    for (const monado::gambits::Rule& r : cfg.rules) {
        if (!r.enabled || r.action == monado::gambits::Action::None) continue;
        hasAnyRule = true;
        if (r.action == monado::gambits::Action::RoleCureDebuff) needDebuffScan = true;
        if (r.action == monado::gambits::Action::RoleSleepUntargeted ||
            r.condition == monado::gambits::Condition::HasUntargetedEnemy ||
            r.condition2 == monado::gambits::Condition::HasUntargetedEnemy) {
            needUntargetedScan = true;
        }
        if (r.action == monado::gambits::Action::RoleAoeAttack ||
            r.action == monado::gambits::Action::RoleAttackArt ||
            (r.action >= monado::gambits::Action::ArtSlot0 && r.action <= monado::gambits::Action::ArtSlot7) ||
            r.condition == monado::gambits::Condition::MultipleEnemies ||
            r.condition2 == monado::gambits::Condition::MultipleEnemies) {
            needAoeEnemyScan = true;
        }
    }
    if (!hasAnyRule) {
        return false;
    }

    improved_ai::GenericAIState g;
    g.charId = owner->mDataIndex;
    g.selfId = owner->getObjectId();
    g.hpRatio = owner->getHpRatio();
    g.tp = owner->getTp();
    g.hasAggro = (target->getTargetId() == owner->getObjectId());
    g.hasBind = owner->isStatusActive(BATTLE_STATUS_BIND);
    g.hasHeldAura = (owner->mHeldStatusId != 0);
    g.hasShadowEyeBuff = owner->isStatusActive(BATTLE_STATUS_PHYS_ARTS_UP);
    g.hasReflection = owner->isStatusActive(BATTLE_STATUS_REFLECT);
    g.hasEnchant = owner->isStatusActive(BATTLE_STATUS_PIERCE_ARMOUR) ||
                   owner->isStatusActive(BATTLE_STATUS_PIERCE_ALL_ARMOUR);
    g.hasArmour = owner->isStatusActive(BATTLE_STATUS_ALL_RESIST_UP);
    g.isMovingToPosition = owner->hasActorStatus(ACTOR_STATE_ORDER_GO_BEHIND) ||
                           owner->hasActorStatus(ACTOR_STATE_ORDER_GO_BESIDE);
    g.hasCombo = owner->isStatusActive(BATTLE_STATUS_COMBO);
    g.inElementalBurst = owner->isStatusActive(BATTLE_STATUS_FULL_TP);
    g.monadoLocked = isMonadoStoryLocked();

    g.canUseTalentArt = checkTalentArtReady(owner, g.talentTargetType);
    if (owner->mDataIndex == CHARA_MELIA) {
        g.waitingOrbs = CPcEffect07::countWaiting();
        const int topElem = CPcEffect07::getWaitingElement(-1);
        g.topWaitingElement = (topElem > 0) ? topElem : improved_ai::kElemNone;
        const int lastElem = CPcEffect07::getLastElement();
        g.lastSummonedElement = (lastElem > 0) ? lastElem : improved_ai::kElemNone;
        const u16 activeTalent = owner->getArtsSet() != nullptr
            ? static_cast<u16>(owner->getArtsSet()->getArtsSlotRC(2, 0))
            : 0;
        g.canDischargeElemental = g.canUseTalentArt &&
                                  enhanced_arts::isMeliaElementalDischarge(
                                      owner->mDataIndex, activeTalent, monado::profiles::isEnhanced());
    }

    g.targetId = target->getObjectId();
    g.targetAlive = !target->isDead();
    g.isMechon = isMechonTarget(owner, target);
    g.targetHasSpikes = hasActiveSpikes(target);
    g.targetHasEnemyAura = hasEnemyAura(target);
    g.targetHasBuff = hasRemovableBuff(target);
    g.targetHasBreak = target->isStatusActive(BATTLE_STATUS_BREAK);
    g.targetHasDown = target->isStatusActive(BATTLE_STATUS_DOWN);
    g.targetHasFaint = target->isStatusActive(BATTLE_STATUS_FAINT);
    g.targetHasCrushed = cf::topple_lockout::isCrushed(target);
    g.targetHasUnstoppable = cf::topple_lockout::isUnstoppable(target);
    g.targetDazeSpent = target->mToppleDazeSpent;
    g.targetHasPhysDefDown = target->isStatusActive(BATTLE_STATUS_PHYS_RESIST_DOWN);
    g.targetHasEtherDefDown = target->isStatusActive(BATTLE_STATUS_ETHER_RESIST_DOWN);
    g.targetHasStrDown = target->isStatusActive(BATTLE_STATUS_STR_DOWN);
    g.targetHasAgiDown = target->isStatusActive(BATTLE_STATUS_AGI_DOWN);
    g.targetHasEthDown = target->isStatusActive(BATTLE_STATUS_ETH_DOWN);
    g.targetHasDot = target->isStatusActive(BATTLE_STATUS_DOT) ||
                     target->isStatusActive(BATTLE_STATUS_DOT_A) ||
                     target->isStatusActive(BATTLE_STATUS_DOT_B) ||
                     target->isStatusActive(BATTLE_STATUS_DOT_C) ||
                     target->isStatusActive(BATTLE_STATUS_DOT_D);
    g.targetHpRatio = target->getHpRatio();

    const u8 angleState = (u8)target->getAngleState(owner);
    g.ownerBehindTarget = (angleState == CfObject::ANGLE_BACK);
    g.ownerBesideTarget = (angleState == CfObject::ANGLE_SIDE);

    scanAllies(owner, needDebuffScan, g);
    scanEnemies(owner, target, needUntargetedScan, needAoeEnemyScan, g);
    fillVisionSnapshot(g.vision, owner);
    fillArtsSnapshots(g.arts, owner);

    const improved_ai::AIDecision picked = improved_ai::decideFromGambits(
        g, cfg, [&](const improved_ai::AIDecision& d) { return enqueueDecision(ai, owner, d); });
    if (picked.kind != improved_ai::DecisionKind::None) {
        ++sImprovedAIDecisions;
        return true;
    }
    return false;
}

namespace improved_ai {
uint32_t getDecisionCount() { return sImprovedAIDecisions; }
void resetTelemetry() { sImprovedAIDecisions = 0; }
} // namespace improved_ai

} // namespace cf
