#pragma once

// Chance arts: arts whose special effect would take place right now. The arts palette marks them.
//
// Only the rules, without the game's headers, for tests/unit/test_chance_arts.cpp. ChanceArts.cpp fills these in and checks
// that the numbers are those of the game. They follow what CBattleManager does when an art hits.

namespace cf {
namespace chance_arts {

// cf::CAttackParam::SpCond
constexpr int kCondNone = 0;
constexpr int kCondFront = 1;
constexpr int kCondSide = 2;
constexpr int kCondBack = 3;
constexpr int kCondCombo = 4;
constexpr int kCondTargetDown = 5;
constexpr int kCondTargetFaint = 6;
constexpr int kCondTargetAimsAtUser = 7;
constexpr int kCondKills = 8;
constexpr int kCondTargetArmoured = 9;
constexpr int kCondTargetFamily3 = 10;
constexpr int kCondWeatherFirst = 11;
constexpr int kCondWeatherLast = 23;
constexpr int kCondTargetLowHp = 24;
constexpr int kCondSideArmoured = 25;

// cf::CAttackParam::SpProc
constexpr int kProcDown = 7;
constexpr int kProcFaint = 8;
constexpr int kProcDown3Seconds = 13; // without Break

// cf::BattleStatus
constexpr int kStatusFaint = 0xF;
constexpr int kStatusDown = 0x10;
constexpr int kStatusArtsGuard = 0xCE;
constexpr int kStatusEvade = 0xD1;
constexpr int kStatusAllResistUp = 0xEC; // of Monado Armour
constexpr int kStatusFaintByHeldStatus = 0x103; // dazes without Topple, but only while the user has an aura

// cf::CActorParam, of enemies
constexpr int kFamilyArmoured = 1;
constexpr int kFamily3 = 3;
constexpr int kFamilyFullyArmoured = 2;

enum class HitSide { Front, Side, Back };

struct Art {
    int condition = kCondNone;
    int proc = 0;
    int status = 0;             // what it gives without a condition
    int statusValue = 0;        // at its level
    int level = 0;
    bool isStatusOnSelf = false;
    bool isProcOnSelf = false;
    bool isForEnemy = false;
    bool isMonado = false;
    bool ignoresBreak = false;  // topples or dazes without the step before, so at any time: no chance to wait for
    bool ignoresGuard = false;  // topples or dazes enemies that otherwise fall only in a Chain Attack
};

struct Target {
    bool exists = false; // a living enemy
    HitSide side = HitSide::Front; // from which a blow would come
    bool isBroken = false;
    bool isDown = false;
    bool isFaint = false;
    bool isCrushed = false;
    bool isDazeSpent = false;
    bool isEnhancedLockout = false;
    bool isDownImmune = false;
    bool isFaintImmune = false;
    bool fallsOnlyInChain = false; // resists topple and daze outside a Chain Attack, unless the art ignores guards
    bool aimsAtUser = false;
    int family = 0;
    bool isFullArmourPierced = false; // by the user
    float hpRatio = 1.0f;
};

struct Vision {
    bool isOpen = false; // a foreseen attack on the party that can still be changed
    bool isTalentArt = false;
    bool isPhysical = false;
    bool alwaysHits = false;
    int artLevel = 0;
    int guardLevel = 0; // of the arts guard that its target has, 0: none
    bool hasEvade = false;
    bool hasArmour = false;
    bool hasDamage = false;
};

struct Situation {
    bool isUserInCombo = false;
    bool isUserInChain = false; // a Chain Attack
    bool hasUserHeldStatus = false; // an aura
    int weather = 0;
    Target target;
    Vision vision;
};

inline bool canTopple(const Target& target) {
    if (target.isEnhancedLockout) {
        return target.isBroken && !target.isDown && !target.isCrushed && !target.isDownImmune;
    }
    return (target.isBroken || target.isDown) && !target.isDownImmune;
}
inline bool canDaze(const Target& target) {
    if (target.isEnhancedLockout) {
        return (target.isDown || target.isCrushed) && !target.isFaint && !target.isDazeSpent && !target.isFaintImmune;
    }
    return target.isDown && !target.isFaintImmune;
}

inline bool isConditionMet(const Art& art, const Situation& now) {
    if (art.isForEnemy && !now.target.exists) return false;
    if (art.condition == kCondCombo) return now.isUserInCombo;
    if (art.condition >= kCondWeatherFirst && art.condition <= kCondWeatherLast) {
        return now.weather == art.condition - (kCondWeatherFirst - 1);
    }
    const Target& target = now.target;
    if (!art.isForEnemy) return false;
    switch (art.condition) {
    case kCondFront: return target.side == HitSide::Front;
    case kCondSide: return target.side == HitSide::Side;
    case kCondBack: return target.side == HitSide::Back;
    case kCondTargetDown: return target.isDown;
    case kCondTargetFaint: return target.isFaint;
    case kCondTargetAimsAtUser: return target.aimsAtUser;
    case kCondTargetArmoured:
        return target.family == kFamilyArmoured || (target.family == kFamilyFullyArmoured && target.isFullArmourPierced);
    case kCondTargetFamily3: return target.family == kFamily3;
    case kCondTargetLowHp: return target.hpRatio < 0.15f;
    case kCondSideArmoured:
        // As for a blow; its only art is one
        return target.side == HitSide::Side && (target.family == kFamilyArmoured || target.family == kFamilyFullyArmoured);
    // kCondKills depends on the dice of the blow
    default: return false;
    }
}

// Whether a Monado art would protect the target of the vision, who does not have that protection yet
inline bool isVisionAnswer(const Art& art, const Vision& vision) {
    if (!art.isMonado || !vision.isOpen) return false;
    switch (art.status) {
    case kStatusArtsGuard: {
        const int guardLevel = art.statusValue != 0 ? art.statusValue : art.level; // like CBattleManager
        return vision.isTalentArt && guardLevel >= vision.artLevel && vision.guardLevel < vision.artLevel;
    }
    case kStatusEvade: return !vision.isTalentArt && vision.isPhysical && !vision.alwaysHits && !vision.hasEvade;
    case kStatusAllResistUp:
        return vision.hasDamage && !vision.hasArmour && !(vision.isTalentArt && vision.guardLevel >= vision.artLevel);
    default: return false;
    }
}

inline bool isChance(const Art& art, const Situation& now) {
    if (isVisionAnswer(art, now.vision)) return true;

    // Topple needs Break, and Daze needs Topple
    const bool hitsEnemy = art.isForEnemy && now.target.exists;
    const bool canFall = !now.target.fallsOnlyInChain || now.isUserInChain;
    if (hitsEnemy && !art.isStatusOnSelf && !art.ignoresBreak && (canFall || art.ignoresGuard)) {
        if (art.status == kStatusDown && canTopple(now.target)) return true;
        if (art.status == kStatusFaint && canDaze(now.target)) return true;
    }
    if (!art.isProcOnSelf && (art.proc == kProcDown || art.proc == kProcFaint)) {
        const bool works = hitsEnemy && canFall && (art.proc == kProcDown ? canTopple(now.target) : canDaze(now.target));
        return works && (art.condition == kCondNone || isConditionMet(art, now));
    }
    if (art.status == kStatusFaintByHeldStatus && hitsEnemy && now.hasUserHeldStatus && !now.target.isFaintImmune) return true;
    if (art.proc == kProcDown3Seconds && now.target.isDownImmune) return false;
    return art.condition != kCondNone && isConditionMet(art, now);
}

} // namespace chance_arts
} // namespace cf
