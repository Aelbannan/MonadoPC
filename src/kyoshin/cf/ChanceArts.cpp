#include "kyoshin/cf/ChanceArts.hpp"
#include "kyoshin/cf/ToppleLockout.hpp"
#include "monado/profiles.hpp"

#include "kyoshin/cf/CArtsSet.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CVision.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfWeather.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"

namespace cf {
namespace chance_arts {
namespace {

static_assert(kCondFront == CAttackParam::ARTS_COND_FRONT && kCondSide == CAttackParam::ARTS_COND_SIDE &&
              kCondBack == CAttackParam::ARTS_COND_BACK && kCondCombo == CAttackParam::ARTS_COND_COMBO);
static_assert(kCondTargetDown == CAttackParam::ARTS_COND_TARGET_DOWN && kCondTargetFaint == CAttackParam::ARTS_COND_TARGET_FAINT &&
              kCondTargetAimsAtUser == CAttackParam::ARTS_COND_TARGET_AIMS_AT_USER && kCondKills == CAttackParam::ARTS_COND_KILLS);
static_assert(kCondTargetArmoured == CAttackParam::ARTS_COND_TARGET_ARMOURED &&
              kCondTargetFamily3 == CAttackParam::ARTS_COND_TARGET_FAMILY_3 &&
              kCondWeatherFirst == CAttackParam::ARTS_COND_WEATHER_1 && kCondWeatherLast == CAttackParam::ARTS_COND_WEATHER_13 &&
              kCondTargetLowHp == CAttackParam::ARTS_COND_TARGET_LOW_HP &&
              kCondSideArmoured == CAttackParam::ARTS_COND_SIDE_ARMOURED);
static_assert(kProcDown == CAttackParam::ARTS_PROC_DOWN && kProcFaint == CAttackParam::ARTS_PROC_FAINT &&
              kProcDown3Seconds == CAttackParam::ARTS_PROC_DOWN_3_SECONDS);
static_assert(kStatusFaint == BATTLE_STATUS_FAINT && kStatusDown == BATTLE_STATUS_DOWN && kStatusAllResistUp == BATTLE_STATUS_ALL_RESIST_UP &&
              kStatusArtsGuard == BATTLE_STATUS_ARTS_GUARD && kStatusEvade == BATTLE_STATUS_EVADE &&
              kStatusFaintByHeldStatus == BATTLE_STATUS_FAINT_BY_HELD_STATUS);

static_assert(kFamilyArmoured == CActorParam::FAMILY_ARMOURED && kFamilyFullyArmoured == CActorParam::FAMILY_FULLY_ARMOURED);

Target describeTarget(CfObjectActor* user) {
    Target out;
    const u32 id = user->getTargetId();
    CfObjectActor* target = id != 0 ? getObjectActor(findObjectById(id)) : nullptr;
    if (target == nullptr || target->isDead() || (target->mKindFlags & CfObject::KIND_ENE) == 0) return out;

    out.exists = true;
    out.side = getHitSide(user, target);
    out.isBroken = target->isStatusActive(BATTLE_STATUS_BREAK);
    out.isDown = target->isStatusActive(BATTLE_STATUS_DOWN);
    out.isFaint = target->isStatusActive(BATTLE_STATUS_FAINT);
    out.isCrushed = cf::topple_lockout::isCrushed(target);
    out.isDazeSpent = target->mToppleDazeSpent;
    out.isEnhancedLockout = monado::profiles::isEnhanced();
    const bool hasNoReaction = target->isStatusActive(BATTLE_STATUS_NO_REACTION);
    out.isDownImmune = hasNoReaction || (*target->getDownGuard() & CActorParam::GUARD_IMMUNE) != 0 ||
                       target->isStatusActive(BATTLE_STATUS_NO_DOWN);
    out.isFaintImmune = hasNoReaction || (*target->getFaintGuard() & CActorParam::GUARD_IMMUNE) != 0 ||
                        target->isStatusActive(BATTLE_STATUS_NO_FAINT);
    out.fallsOnlyInChain = (target->mActorFlags & CActorParam::ACTOR_FLAG_ONLY_CHAIN_DOWN) != 0;
    out.aimsAtUser = static_cast<u32>(target->getTargetId()) == user->mObjectId;
    out.family = static_cast<int>(target->getFamily());
    out.isFullArmourPierced = (user->mActorFlags & CActorParam::ACTOR_FLAG_PIERCE_ALL_ARMOUR) != 0;
    out.hpRatio = target->getHpRatio();
    return out;
}

Vision describeVision(CfObjectActor* user) {
    Vision out;
    CVisionSub* vision = CBattleManager::getInstance()->getActiveVision();
    if (fights::isLeftAlone(user) || vision == nullptr || vision->mActorId == 0 || vision->mArts == nullptr ||
        (vision->mFlags & (CVisionSub::VISION_CARRIED_OUT | CVisionSub::VISION_TIME_OVER | CVisionSub::VISION_ATTACKER_DEAD |
                           CVisionSub::VISION_ATTACKER_STOPPED)) != 0) {
        return out;
    }
    // The art belongs to the attacker, who can be gone from the map before the vision ends
    CfObjectActor* attacker = getObjectActor(findObjectById(vision->mActorId));
    if (attacker == nullptr || fights::areApart(user, attacker)) return out;
    CfObjectActor* target = getObjectActor(findObjectById(vision->mTargetId));
    if (target == nullptr || target->isDead() || (target->mKindFlags & CfObject::KIND_PC) == 0) {
        return out;
    }
    out.isOpen = true;
    out.isTalentArt = vision->mArts->getArtsType() == 1;
    out.isPhysical = vision->mArts->mAtkType == CAttackParam::ARTS_ATK_TYPE_PHYSICAL ||
                     vision->mArts->mAtkType == CAttackParam::ARTS_ATK_TYPE_AURA_PHYSICAL;
    out.alwaysHits = (vision->mArts->mFlags & CAttackParam::ARTS_FLAG_ALWAYS_HITS) != 0;
    out.artLevel = vision->mArts->getArtsLevel();
    if (target->isStatusActive(BATTLE_STATUS_ARTS_GUARD)) {
        const CBattleStateEntry* guard = target->findTopStatusEntry(BATTLE_STATUS_ARTS_GUARD);
        out.guardLevel = guard != nullptr ? guard->mValue : 0;
    }
    out.hasEvade = target->isStatusActive(BATTLE_STATUS_EVADE);
    out.hasArmour = target->isStatusActive(BATTLE_STATUS_ALL_RESIST_UP);
    out.hasDamage = vision->getVisionDamage() > 0;
    return out;
}

Art describeArt(CArtsParam& param) {
    Art out;
    out.condition = param.mSpCond;
    out.proc = param.mSpProc;
    out.status = param.mStType;
    out.statusValue = param.getStatusValue();
    out.level = param.getArtsLevel();
    out.isStatusOnSelf = param.testFlag(CAttackParam::ARTS_FLAG_STATUS_ON_SELF) != 0;
    out.isProcOnSelf = param.testFlag(CAttackParam::ARTS_FLAG_PROC_ON_SELF) != 0;
    out.isForEnemy = param.mTargetType == CAttackParam::ARTS_TARGET_ENEMY;
    out.isMonado = param.testFlag(CAttackParam::ARTS_FLAG_MONADO) != 0;
    out.ignoresBreak = (out.status == kStatusDown || out.status == kStatusFaint) &&
                       (out.statusValue & (CBattleStateEntry::DOWN_NEEDS_NO_BREAK | CBattleStateEntry::DOWN_CERTAIN)) != 0;
    out.ignoresGuard = (out.status == kStatusDown || out.status == kStatusFaint) &&
                       (out.statusValue & (CBattleStateEntry::DOWN_IGNORES_GUARD | CBattleStateEntry::DOWN_CERTAIN)) != 0;
    return out;
}

} // namespace

Vision getVision(CfObjectActor* user) { return describeVision(user); }

u32 getChances(CfObjectActor* user) {
    if (user == nullptr || CBattleManager::getInstance() == nullptr || !user->hasActorStatus(ACTOR_STATE_IN_BATTLE) ||
        user->isDead()) {
        return 0;
    }
    Situation now;
    now.isUserInCombo = user->isStatusActive(BATTLE_STATUS_COMBO);
    now.isUserInChain = CBattleManager::getInstance()->mChain.isMember(user);
    now.hasUserHeldStatus = user->mHeldStatusId != 0;
    now.weather = getWeather();
    now.target = describeTarget(user);
    now.vision = describeVision(user);

    u32 chances = 0;
    CArtsSet* arts = user->getArtsSet2();
    for (int i = 0; i < 8; i++) {
        CArtsParam* param = arts->getParamAt(i);
        if (param->mIconBase != 0 && isChance(describeArt(*param), now)) chances |= 1u << i;
    }
    return chances;
}

} // namespace chance_arts
} // namespace cf
