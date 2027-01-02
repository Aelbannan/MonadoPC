#pragma once

#include "monado/gambits.hpp"

#include <array>
#include <cstdint>

namespace cf {
namespace improved_ai {

// Mirrors cf::Element values so this header stays standalone for unit tests.
constexpr int kElemNone = 0;
constexpr int kElemFire = 4;
constexpr int kElemWater = 5;
constexpr int kElemElectric = 6;
constexpr int kElemIce = 7;
constexpr int kElemWind = 8;
constexpr int kElemEarth = 9;

// Mirrors cf::BattleStatus values used to classify arts.
constexpr int kStSleep = 0x9;
constexpr int kStBind = 0x6;
constexpr int kStArtsSeal = 0xC;
constexpr int kStFaint = 0xF;
constexpr int kStDown = 0x10;
constexpr int kStBreak = 0x12;
constexpr int kStBarrier = 0x33; // takes damage up to its value: Sharla's Shield Bullet, not Monado Armour
constexpr int kStPhysResistDown = 0x3C;
constexpr int kStEtherResistDown = 0x3D;
constexpr int kStStrDown = 0x52;
constexpr int kStAgiDown = 0x53;
constexpr int kStEthDown = 0x54;
constexpr int kStDot = 0x65;
constexpr int kStDotA = 0x66;
constexpr int kStDotD = 0x69;
constexpr int kStArtsGuard = 0xCE;
constexpr int kStPierceArmour = 0xCF;
constexpr int kStEvade = 0xD1;
constexpr int kStHateCut = 0xD4;
constexpr int kStHeal = 0xD5;
constexpr int kStCureDebuffs = 0xD7;
constexpr int kStRemoveBuffs = 0xD8;
constexpr int kStRemoveEnemyAuras = 0xD9;
constexpr int kStAddHate = 0xDA;
constexpr int kStTpToHate = 0xDB;
constexpr int kStGiveHp = 0xDD;
constexpr int kStAllResistUp = 0xEC; // of Monado Armour
constexpr int kStDuel = 0xEE;
constexpr int kStVanish = 0xF2;
constexpr int kStReflect = 0xF7;
constexpr int kStPlayDead = 0xF8;
constexpr int kStCureAndRegenerate = 0xFA;
constexpr int kStHateStance = 0xFE;
constexpr int kStMinHate = 0x101; // with kStHateCut
constexpr int kStHasteAndCure = 0x102;
constexpr int kStFaintByHeldStatus = 0x103; // only while the user has a held aura
constexpr int kStHealByDebuffs = 0x107;
constexpr int kStElementAuraWide = 0x109;
constexpr int kStHpToTp = 0x10D;
constexpr int kStAuraSeal = 0x117;

// Mirrors cf::CAttackParam::SpCond / SpProc values.
constexpr int kCondNone = 0;
constexpr int kCondSide = 2;
constexpr int kCondBack = 3;
constexpr int kCondCombo = 4;
constexpr int kCondTargetDown = 5;
constexpr int kCondTargetArmoured = 9;

constexpr int kProcStatus = 1;
constexpr int kProcPower = 3;
constexpr int kProcDown = 7;
constexpr int kProcFaint = 8;
constexpr int kProcStartCombo = 10;
constexpr int kProcDown3Seconds = 13; // needs no Break

// Mirrors cf::CAttackParam::ArtsTarget values.
constexpr int kTargetEnemy = 1;
constexpr int kTargetSelf = 2;
constexpr int kTargetAlly = 3;
constexpr int kTargetFallenAlly = 4;
constexpr int kTargetOtherAllies = 11;

// Mirrors cf::CAttackParam::AtkType values.
constexpr int kAtkTypeAura = 4;

// Mirrors Melia's special art mIdx values (verified against US BDAT & CArtsParam.cpp).
constexpr int kMeliaIdxSummonCopy = 6;
constexpr int kMeliaIdxHealingGift = 0xB;
constexpr int kMeliaIdxBurstEnd = 0xE;
constexpr int kMeliaIdxMindBlast = 0xF;

enum class DecisionKind {
    None = 0,        // Fall back to vanilla AI table.
    UseArt,          // Execute AI_ACTION_ARTS_0 + artIdx.
    UseTalentArt,    // Execute AI_ACTION_TALENT_ARTS_0 (e.g. Melia Discharge, Sharla Cool Off).
    MoveBehind,      // Execute AI_ACTION_GO_BEHIND.
    MoveBeside,      // Execute AI_ACTION_GO_BESIDE.
};

struct AIDecision {
    DecisionKind kind = DecisionKind::None;
    int artIdx = -1;         // mIdx (0..15) for UseArt.
    uint32_t targetId = 0;   // 0 = actor's default target.
    bool takesTarget = false;
    bool oneTry = true;

    static AIDecision none() { return AIDecision{}; }

    static AIDecision useArt(int idx, uint32_t target = 0, bool takes = false) {
        AIDecision d;
        d.kind = DecisionKind::UseArt;
        d.artIdx = idx;
        d.targetId = target;
        d.takesTarget = takes;
        d.oneTry = true;
        return d;
    }

    static AIDecision useTalentArt(uint32_t target = 0, bool takes = false) {
        AIDecision d;
        d.kind = DecisionKind::UseTalentArt;
        d.targetId = target;
        d.takesTarget = takes;
        d.oneTry = true;
        return d;
    }

    static AIDecision moveBehind(uint32_t target = 0) {
        AIDecision d;
        d.kind = DecisionKind::MoveBehind;
        d.targetId = target;
        d.takesTarget = (target != 0);
        d.oneTry = true;
        return d;
    }

    static AIDecision moveBeside(uint32_t target = 0) {
        AIDecision d;
        d.kind = DecisionKind::MoveBeside;
        d.targetId = target;
        d.takesTarget = (target != 0);
        d.oneTry = true;
        return d;
    }
};

struct ArtSnapshot {
    bool equipped = false;
    bool ready = false;      // Off recast, not sealed, passes special rules, enough TP.
    bool readyIfTp = false;  // Ready if TP were 100 (for deciding whether to Battle Soul).
    bool inRange = false;    // Valid target in range (always true for self-target arts).
    int artIdx = -1;         // BDAT mIdx (0..15).
    int artLevel = 1;
    bool isMonado = false;
    bool isAura = false;     // Melia summon (ARTS_ATK_TYPE_AURA).
    bool isHeldAura = false; // Character battle aura (isHeldStatus(mStType)).
    bool isAttack = false;   // Physical or ether attack art.
    bool isAoe = false;      // mRangeType != ARTS_RANGE_TYPE_NORMAL.
    int element = kElemNone;
    int stType = 0;
    int spCond = 0;
    int spProc = 0;
    int spVal1 = 0;
    int targetType = 0;
    int tpCost = 0;
};

struct VisionSnapshot {
    bool active = false;
    uint32_t attackerId = 0;
    uint32_t targetId = 0;
    bool targetIsAlly = false;
    bool targetAlive = false;
    bool isTalentArt = false;  // White vision -> Monado Shield.
    bool isPhysical = false;   // Red vision -> Monado Speed / Armour / Reflection.
    bool isEther = false;      // Blue/ether vision -> Monado Armour / Reflection.
    int artLevel = 1;
    float timeLeft = 0.0f;
    bool targetHasArtsGuard = false;
    bool targetHasEvade = false;
    bool targetHasArmour = false;  // Monado Armour
    bool targetHasBarrier = false; // Shield Bullet
    bool alwaysHits = false;       // Monado Speed does not help
    bool hasDamage = false;        // without it Monado Armour does not help

    bool speedHelps() const { return !alwaysHits && !targetHasEvade; }
    bool armourHelps() const { return hasDamage && !targetHasArmour; }
};

namespace detail {

template <typename Pred>
inline const ArtSnapshot* findArt(const std::array<ArtSnapshot, 16>& arts, Pred pred) {
    for (const ArtSnapshot& a : arts) {
        if (a.equipped && pred(a)) {
            return &a;
        }
    }
    return nullptr;
}

inline bool isUsableNow(const ArtSnapshot* a) {
    return a != nullptr && a->ready && a->inRange;
}

inline bool givesSpecialStatus(const ArtSnapshot& a, int status) { return a.spProc == kProcStatus && a.spVal1 == status; }
inline bool isMonadoShield(const ArtSnapshot& a) { return a.isMonado && a.stType == kStArtsGuard; }
inline bool isMonadoSpeed(const ArtSnapshot& a) { return a.isMonado && a.stType == kStEvade; }
inline bool isMonadoEnchant(const ArtSnapshot& a) { return a.isMonado && a.stType == kStPierceArmour; }
inline bool isMonadoPurge(const ArtSnapshot& a) { return a.isMonado && givesSpecialStatus(a, kStAuraSeal); }
inline bool isMonadoEater(const ArtSnapshot& a) { return a.isMonado && givesSpecialStatus(a, kStRemoveBuffs); }
inline bool isMonadoArmour(const ArtSnapshot& a) { return a.isMonado && a.stType == kStAllResistUp; }
inline bool isMonadoCyclone(const ArtSnapshot& a) { return a.isMonado && a.stType == kStDown; }
inline bool isMonadoBuster(const ArtSnapshot& a) { return a.isMonado && a.stType == 0 && a.spProc == kProcPower; }

inline bool isDotElement(int elem) {
    return elem == kElemEarth || elem == kElemIce || elem == kElemFire;
}

inline bool isOffensiveElement(int elem) {
    return elem == kElemEarth || elem == kElemIce || elem == kElemFire || elem == kElemElectric;
}

} // namespace detail

// Unified snapshot for evaluating Gambits for any party member (1..8).
struct GenericAIState {
    uint16_t charId = 0;
    uint32_t selfId = 0;
    float hpRatio = 1.0f;
    float tp = 0.0f;
    bool hasAggro = false;
    bool hasBind = false;
    bool hasHeldAura = false;
    bool hasShadowEyeBuff = false;
    bool hasReflection = false;
    bool hasEnchant = false;
    bool hasArmour = false;
    bool isMovingToPosition = false;
    bool hasCombo = false;
    bool inElementalBurst = false;
    bool monadoLocked = false;
    int waitingOrbs = 0;
    int topWaitingElement = kElemNone;
    int lastSummonedElement = kElemNone;
    bool canUseTalentArt = false;
    bool canDischargeElemental = false;
    int talentTargetType = kTargetEnemy;

    uint32_t targetId = 0;
    bool targetAlive = false;
    bool isMechon = false;
    bool targetHasSpikes = false;
    bool targetHasEnemyAura = false;
    bool targetHasBuff = false; // that can be removed
    bool targetHasBreak = false;
    bool targetHasDown = false;
    bool targetHasFaint = false;
    bool targetHasCrushed = false;
    bool targetHasUnstoppable = false;
    bool targetDazeSpent = false;
    bool targetHasPhysDefDown = false;
    bool targetHasEtherDefDown = false;
    bool targetHasStrDown = false;
    bool targetHasAgiDown = false;
    bool targetHasEthDown = false;
    bool targetHasDot = false;
    float targetHpRatio = 1.0f;
    bool ownerBehindTarget = false;
    bool ownerBesideTarget = false;

    uint32_t untargetedEnemyId = 0;
    int nearbyEnemyCount = 0;
    bool sleepingEnemyNearby = false;

    uint32_t lowestHpAllyId = 0;
    float lowestHpAllyRatio = 1.0f;
    uint32_t lowestOtherAllyId = 0;
    float lowestOtherAllyRatio = 1.0f;
    uint32_t debuffedAllyId = 0;
    int nearbyLowHpAllyCount = 0;

    VisionSnapshot vision;
    std::array<ArtSnapshot, 16> arts{};
};

inline bool isVisionCondition(monado::gambits::Condition cond) {
    using monado::gambits::Condition;
    return cond == Condition::VisionAny || cond == Condition::VisionTalent || cond == Condition::VisionPhysical ||
           cond == Condition::VisionEther || cond == Condition::VisionOnSelf || cond == Condition::VisionUncountered;
}

inline bool isOrbCondition(monado::gambits::Condition cond) {
    using monado::gambits::Condition;
    return cond == Condition::OrbsZeroOrOne || cond == Condition::OrbsTwo || cond == Condition::OrbsTwoOrMore ||
           cond == Condition::OrbsThree || cond == Condition::TopOrbIsDot || cond == Condition::TopOrbIsAqua;
}

inline bool isVisionUncountered(const GenericAIState& s) {
    if (s.monadoLocked) return false;
    const bool visionActive = s.vision.active && s.vision.targetIsAlly && s.vision.targetAlive && s.vision.timeLeft > 0.3f;
    if (!visionActive) return false;
    if (s.vision.isTalentArt) return !s.vision.targetHasArtsGuard && !s.vision.targetHasArmour;
    if (s.vision.isPhysical) {
        return s.vision.alwaysHits ? s.vision.armourHelps() : (!s.vision.targetHasEvade && !s.vision.targetHasArmour);
    }
    if (s.vision.isEther) return s.vision.armourHelps();
    return false;
}

inline bool evaluateGambitCondition(const GenericAIState& s, monado::gambits::Condition cond) {
    using monado::gambits::Condition;
    const bool visionActive = s.vision.active && s.vision.targetIsAlly && s.vision.targetAlive && s.vision.timeLeft > 0.3f;

    switch (cond) {
    case Condition::Always:              return true;
    case Condition::VisionAny:           return visionActive;
    case Condition::VisionTalent:        return visionActive && s.vision.isTalentArt && !s.vision.targetHasArtsGuard;
    case Condition::VisionPhysical:      return visionActive && s.vision.isPhysical &&
                                                (s.vision.alwaysHits ? s.vision.armourHelps() : !s.vision.targetHasEvade);
    case Condition::VisionEther:         return visionActive && s.vision.isEther && s.vision.armourHelps();
    case Condition::VisionOnSelf:        return s.vision.active && s.vision.targetId == s.selfId && s.vision.timeLeft < 4.5f;
    case Condition::VisionUncountered:   return isVisionUncountered(s);
    case Condition::AllyHpBelow50:       return s.lowestHpAllyId != 0 && s.lowestHpAllyRatio < 0.50f;
    case Condition::AllyHpBelow75:       return s.lowestHpAllyId != 0 && s.lowestHpAllyRatio < 0.75f;
    case Condition::AllyHpAbove60:       return s.lowestHpAllyRatio >= 0.60f;
    case Condition::SelfHpBelow50:       return s.hpRatio < 0.50f;
    case Condition::SelfHpBelow75:       return s.hpRatio < 0.75f;
    case Condition::SelfHpAbove50:       return s.hpRatio >= 0.50f;
    case Condition::SelfHpAbove75:       return s.hpRatio >= 0.75f;
    case Condition::MultipleAlliesLowHp: return s.nearbyLowHpAllyCount >= 2;
    case Condition::EnemyIsMechon:       return s.isMechon;
    case Condition::EnemyHasSpikeOrAura: return s.targetHasSpikes || s.targetHasEnemyAura;
    case Condition::EnemyHasBuff:        return s.targetHasBuff;
    case Condition::EnemyHasBreak:       return s.targetHasBreak && !s.targetHasDown && !s.targetHasCrushed;
    case Condition::EnemyHasTopple:      return s.targetHasDown || s.targetHasCrushed;
    case Condition::EnemyNotToppled:     return !s.targetHasDown && !s.targetHasCrushed;
    case Condition::EnemyHpBelow25:      return s.targetHpRatio < 0.25f;
    case Condition::HasUntargetedEnemy:  return s.untargetedEnemyId != 0;
    case Condition::MultipleEnemies:     return s.nearbyEnemyCount >= 2;
    case Condition::EnemyHasUnstoppable: return s.targetHasUnstoppable;
    case Condition::EnemyNotUnstoppable: return !s.targetHasUnstoppable;
    case Condition::HoldingAggro:        return s.hasAggro;
    case Condition::NotHoldingAggro:     return !s.hasAggro;
    case Condition::BehindTarget:        return s.ownerBehindTarget;
    case Condition::BesideTarget:        return s.ownerBesideTarget;
    case Condition::TpFull:              return s.tp >= 100.0f;
    case Condition::TpAbove70:           return s.tp >= 70.0f;
    case Condition::TpBelow50:           return s.tp < 50.0f;
    case Condition::ComboActive:         return s.hasCombo;
    case Condition::OrbsZeroOrOne:       return s.waitingOrbs < 2;
    case Condition::OrbsTwo:             return s.waitingOrbs == 2;
    case Condition::OrbsTwoOrMore:       return s.waitingOrbs >= 2;
    case Condition::OrbsThree:           return s.waitingOrbs >= 3;
    case Condition::TopOrbIsDot:         return detail::isDotElement(s.topWaitingElement);
    case Condition::TopOrbIsAqua:        return s.topWaitingElement == kElemWater;
    case Condition::InElementalBurst:    return s.inElementalBurst;
    default:                             return false;
    }
}

template <typename AcceptFn>
inline AIDecision decideFromGambits(const GenericAIState& s, const monado::gambits::CharacterConfig& cfg,
                                    AcceptFn accept) {
    using namespace detail;
    using monado::gambits::Action;
    using monado::gambits::Condition;

    if (!s.targetAlive || s.targetId == 0) {
        return AIDecision::none();
    }

    auto resolveTarget = [&](const ArtSnapshot& a, uint32_t& outTarget, bool& outTakes) -> bool {
        if (a.targetType == kTargetSelf) {
            outTarget = 0;
            outTakes = false;
            return true;
        }
        if (a.targetType == kTargetFallenAlly) {
            return false;
        }
        if (a.targetType == kTargetOtherAllies) {
            if (s.lowestOtherAllyId == 0) return false;
            outTarget = s.lowestOtherAllyId;
            outTakes = false;
            return true;
        }
        if (a.targetType == kTargetAlly) {
            if ((a.stType == kStEvade || a.stType == kStArtsGuard || a.stType == kStBarrier ||
                 a.stType == kStAllResistUp) &&
                s.vision.active && s.vision.targetIsAlly && s.vision.targetId != 0) {
                outTarget = s.vision.targetId;
                outTakes = false;
                return true;
            }
            if ((a.stType == kStCureDebuffs || a.stType == kStHasteAndCure) && s.debuffedAllyId != 0) {
                outTarget = s.debuffedAllyId;
                outTakes = false;
                return true;
            }
            outTarget = (s.lowestHpAllyId != 0) ? s.lowestHpAllyId : s.selfId;
            outTakes = false;
            return true;
        }
        outTarget = s.targetId;
        outTakes = true;
        return true;
    };

    auto tryReturn = [&](const AIDecision& candidate) -> bool {
        return candidate.kind != DecisionKind::None && accept(candidate);
    };

    auto spCondSatisfied = [&](int spCond) -> bool {
        if (spCond == kCondNone) return true;
        if (spCond == kCondCombo) return s.hasCombo;
        if (spCond == kCondTargetDown) return s.targetHasDown;
        if (spCond == kCondTargetArmoured) return s.isMechon;
        return true;
    };

    auto pickNormal = [&](auto pred) -> const ArtSnapshot* {
        for (int i = 0; i < 16; ++i) {
            const ArtSnapshot& a = s.arts[i];
            if (a.equipped && a.ready && a.inRange && !a.isMonado && pred(a)) {
                return &a;
            }
        }
        return nullptr;
    };

    auto pickSummon = [&](int elem) -> const ArtSnapshot* {
        return pickNormal([elem](const ArtSnapshot& a) { return a.isAura && a.element == elem; });
    };

    auto isDebuffAlreadyOnTarget = [&](const ArtSnapshot& a) -> bool {
        if (a.stType == kStPhysResistDown || (a.spProc == kProcStatus && a.spVal1 == kStPhysResistDown)) {
            return s.targetHasPhysDefDown;
        }
        if (a.stType == kStEtherResistDown) return s.targetHasEtherDefDown;
        if (a.stType == kStStrDown) return s.targetHasStrDown;
        if (a.stType == kStAgiDown) return s.targetHasAgiDown;
        if (a.stType == kStEthDown) return s.targetHasEthDown;
        if (a.stType >= kStDot && a.stType <= kStDotD) return s.targetHasDot;
        return false;
    };

    auto isGoodAttackArt = [&](const ArtSnapshot& a, bool allowWrongPosition) -> bool {
        if (!a.isAttack || a.isAura) return false;
        if (a.isAoe && s.sleepingEnemyNearby) return false;
        // Do not waste Topple without Break or on an already-Toppled/Crushed target,
        // and do not waste Daze without Topple/Crushed or when Daze is already active/spent.
        const bool isToppleArt = a.stType == kStDown || a.spProc == kProcDown || a.spProc == kProcDown3Seconds;
        const bool isDazeArt = a.stType == kStFaint || a.stType == kStFaintByHeldStatus || a.spProc == kProcFaint;
        if (a.stType == kStDown && !s.targetHasBreak) return false;
        if (isToppleArt && (s.targetHasDown || s.targetHasCrushed)) return false;
        if (isDazeArt && ((!s.targetHasDown && !s.targetHasCrushed) || s.targetHasFaint || s.targetDazeSpent)) return false;
        if (a.spCond == kCondCombo && !s.hasCombo) return false;
        if (a.spCond == kCondTargetDown && !s.targetHasDown) return false;
        if (!allowWrongPosition) {
            if (a.spCond == kCondBack && !s.ownerBehindTarget) return false;
            if (a.spCond == kCondSide && !s.ownerBesideTarget) return false;
        }
        return true;
    };

    bool holdMonado = false;

    for (const monado::gambits::Rule& rule : cfg.rules) {
        if (!rule.enabled || rule.action == Action::None) continue;
        if (!evaluateGambitCondition(s, rule.condition)) continue;
        if (!evaluateGambitCondition(s, rule.condition2)) continue;

        if (rule.action == Action::HoldMonado) {
            holdMonado = true;
            continue;
        }

        const bool answersVision = isVisionCondition(rule.condition) || isVisionCondition(rule.condition2);
        const bool usesOrbCond = isOrbCondition(rule.condition) || isOrbCondition(rule.condition2);
        const bool isLowHpRule = (rule.condition == Condition::SelfHpBelow50 || rule.condition2 == Condition::SelfHpBelow50);

        const int act = static_cast<int>(rule.action);
        if (act >= static_cast<int>(Action::ArtSlot0) && act <= static_cast<int>(Action::ArtSlot7)) {
            const int slot = act - static_cast<int>(Action::ArtSlot0);
            const ArtSnapshot& a = s.arts[slot];
            if (a.equipped && a.ready && a.inRange && !(a.isHeldAura && s.hasHeldAura) &&
                !(a.isMonado && (s.monadoLocked || holdMonado)) &&
                !(a.isAoe && a.isAttack && s.sleepingEnemyNearby)) {
                uint32_t tgt = 0;
                bool takes = false;
                if (resolveTarget(a, tgt, takes)) {
                    AIDecision d = AIDecision::useArt(a.artIdx, tgt, takes);
                    if (tryReturn(d)) return d;
                }
            }
            continue;
        }

        // Palette-independent smart role resolution.
        if (rule.action >= Action::RoleHeal && rule.action <= Action::RoleAttackArt) {
            const ArtSnapshot* picked = nullptr;

            switch (rule.action) {
            case Action::RoleHeal:
                picked = pickNormal([&](const ArtSnapshot& a) {
                    if (a.stType == kStGiveHp) {
                        // Melia's Healing Gift only heals OTHER allies and requires safe self HP.
                        return s.lowestOtherAllyId != 0 && s.lowestOtherAllyRatio < 0.50f && s.hpRatio >= 0.55f;
                    }
                    return a.stType == kStHeal || a.stType == kStCureAndRegenerate || a.stType == kStHealByDebuffs;
                });
                break;
            case Action::RoleAoeHeal:
                picked = pickNormal([](const ArtSnapshot& a) {
                    if (!(a.stType == kStHeal || a.stType == kStCureAndRegenerate || a.stType == kStHealByDebuffs)) {
                        return false;
                    }
                    return a.isAoe || a.targetType == kTargetSelf;
                });
                break;
            case Action::RoleCureDebuff:
                if (s.debuffedAllyId != 0) {
                    picked = pickNormal([](const ArtSnapshot& a) {
                        return a.stType == kStCureDebuffs || a.stType == kStHasteAndCure;
                    });
                }
                break;
            case Action::RoleBarrier:
                if (!answersVision || !s.vision.targetHasBarrier) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStBarrier; });
                }
                break;
            case Action::RoleBreak:
                if (!s.targetHasBreak && !s.targetHasDown && !s.targetHasCrushed) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStBreak; });
                }
                break;
            case Action::RoleTopple:
                if (!s.targetHasDown && !s.targetHasCrushed) {
                    picked = pickNormal([&](const ArtSnapshot& a) {
                        if (a.spProc == kProcDown3Seconds && spCondSatisfied(a.spCond)) {
                            return true;
                        }
                        if (!s.targetHasBreak) {
                            return false;
                        }
                        return a.stType == kStDown || (a.spProc == kProcDown && spCondSatisfied(a.spCond));
                    });
                }
                break;
            case Action::RoleDaze:
                if (!s.targetHasFaint && !s.targetDazeSpent) {
                    picked = pickNormal([&](const ArtSnapshot& a) {
                        return a.stType == kStFaint || (a.stType == kStFaintByHeldStatus && s.hasHeldAura) ||
                               (a.spProc == kProcFaint && spCondSatisfied(a.spCond));
                    });
                }
                break;
            case Action::RoleAggroUp:
                picked = pickNormal([&](const ArtSnapshot& a) {
                    if (a.isHeldAura && s.hasHeldAura) return false;
                    return a.stType == kStAddHate || a.stType == kStTpToHate ||
                           a.stType == kStHateStance || a.stType == kStDuel;
                });
                break;
            case Action::RoleAggroDown:
                picked = pickNormal([&](const ArtSnapshot& a) {
                    if (a.isHeldAura && s.hasHeldAura) return false;
                    return a.stType == kStHateCut || a.stType == kStVanish || a.stType == kStPlayDead ||
                           a.stType == kStMinHate;
                });
                break;
            case Action::RoleDamageBuff:
                if (!s.hasShadowEyeBuff) {
                    const bool wantBack = s.ownerBehindTarget &&
                                          pickNormal([](const ArtSnapshot& a) { return a.spCond == kCondBack; }) != nullptr;
                    const bool wantSide = s.ownerBesideTarget &&
                                          pickNormal([](const ArtSnapshot& a) {
                                              return a.spCond == kCondSide && a.spProc == kProcStatus &&
                                                     a.spVal1 == kStPhysResistDown;
                                          }) != nullptr;
                    if (wantBack || wantSide) {
                        picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStHateCut; });
                    }
                }
                break;
            case Action::RoleAura:
                if (!s.hasHeldAura) {
                    picked = pickNormal([&](const ArtSnapshot& a) {
                        if (!a.isHeldAura) return false;
                        // At low HP, avoid aggro-shedding auras like Heat Haze on tanks.
                        if (isLowHpRule && (a.stType == kStMinHate || a.stType == kStHateCut)) return false;
                        return true;
                    });
                }
                break;
            case Action::RoleDebuff:
                picked = pickNormal([&](const ArtSnapshot& a) {
                    const bool isDebuff = a.stType == kStPhysResistDown || a.stType == kStEtherResistDown ||
                                          a.stType == kStStrDown || a.stType == kStAgiDown || a.stType == kStEthDown ||
                                          (a.stType >= kStDot && a.stType <= kStDotD) ||
                                          (a.spProc == kProcStatus && a.spVal1 == kStPhysResistDown);
                    return isDebuff && !isDebuffAlreadyOnTarget(a);
                });
                break;
            case Action::RoleBackArt:
                picked = pickNormal([](const ArtSnapshot& a) { return a.spCond == kCondBack; });
                break;
            case Action::RoleSideArt:
                if (!s.targetHasPhysDefDown) {
                    picked = pickNormal([](const ArtSnapshot& a) {
                        return a.spCond == kCondSide && a.spProc == kProcStatus && a.spVal1 == kStPhysResistDown;
                    });
                }
                if (!picked) {
                    picked = pickNormal([](const ArtSnapshot& a) {
                        return a.spCond == kCondSide && a.stType == kStBreak;
                    });
                }
                if (!picked) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.spCond == kCondSide; });
                }
                break;
            case Action::RoleComboStarter:
                if (s.charId == 7) {
                    // Melia's Spear Break only starts the forced-Topple combo when Starlight Kick is ready.
                    if (!s.targetHasDown && !s.targetHasFaint && !s.targetHasCrushed) {
                        const ArtSnapshot* finisher = findArt(s.arts, [](const ArtSnapshot& a) {
                            return !a.isMonado && a.spCond == kCondCombo && a.spProc == kProcDown3Seconds;
                        });
                        if (finisher != nullptr && finisher->ready) {
                            picked = pickNormal([](const ArtSnapshot& a) { return a.spProc == kProcStartCombo; });
                        }
                    }
                } else {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.spProc == kProcStartCombo; });
                }
                break;
            case Action::RoleComboFinisher:
                picked = pickNormal([&](const ArtSnapshot& a) {
                    if (a.spCond != kCondCombo) return false;
                    const bool isTopple = a.stType == kStDown || a.spProc == kProcDown || a.spProc == kProcDown3Seconds;
                    const bool isDaze = a.stType == kStFaint || a.stType == kStFaintByHeldStatus || a.spProc == kProcFaint;
                    if (isTopple && (s.targetHasDown || s.targetHasCrushed)) return false;
                    if (isDaze && ((!s.targetHasDown && !s.targetHasCrushed) || s.targetHasFaint || s.targetDazeSpent)) return false;
                    return true;
                });
                break;
            case Action::RoleBattleSoul:
                if (!s.monadoLocked) {
                    if (answersVision) {
                        if (s.tp < 100.0f && s.hpRatio >= 0.45f) {
                            const ArtSnapshot* mShield = findArt(s.arts, isMonadoShield);
                            const ArtSnapshot* mSpeed = findArt(s.arts, isMonadoSpeed);
                            const ArtSnapshot* mArmour = findArt(s.arts, isMonadoArmour);
                            bool counterCouldWork = false;
                            if (s.vision.isTalentArt) {
                                counterCouldWork = (mShield && mShield->readyIfTp && mShield->artLevel >= s.vision.artLevel) ||
                                                   (mArmour && mArmour->readyIfTp && s.vision.armourHelps());
                            } else if (s.vision.isPhysical) {
                                counterCouldWork = (mSpeed && mSpeed->readyIfTp && s.vision.speedHelps()) ||
                                                   (mArmour && mArmour->readyIfTp && s.vision.armourHelps());
                            } else if (s.vision.isEther) {
                                counterCouldWork = (mArmour && mArmour->readyIfTp && s.vision.armourHelps());
                            }
                            if (counterCouldWork) {
                                picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStHpToTp; });
                            }
                        }
                    } else if (s.hpRatio >= 0.65f && !s.hasAggro) {
                        picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStHpToTp; });
                    }
                }
                break;
            case Action::RoleReflection:
                if (!s.hasReflection) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStReflect; });
                }
                break;
            case Action::RoleSummonBuff:
                if (s.waitingOrbs < 3) {
                    picked = pickSummon(kElemElectric);
                    if (!picked && s.lastSummonedElement == kElemElectric) {
                        picked = pickNormal([](const ArtSnapshot& a) { return a.artIdx == kMeliaIdxSummonCopy; });
                    }
                    if (!picked && s.hpRatio < 0.70f) picked = pickSummon(kElemWater);
                    if (!picked) picked = pickSummon(kElemWind);
                    if (!picked) picked = pickSummon(kElemFire);
                    if (!picked) picked = pickSummon(kElemIce);
                    if (!picked) picked = pickSummon(kElemEarth);
                    if (!picked) picked = pickSummon(kElemWater);
                    if (!picked && s.lastSummonedElement != kElemNone) {
                        picked = pickNormal([](const ArtSnapshot& a) { return a.artIdx == kMeliaIdxSummonCopy; });
                    }
                }
                break;
            case Action::RoleSummonDot:
                if (s.waitingOrbs < 3) {
                    picked = pickSummon(kElemEarth);
                    if (!picked) picked = pickSummon(kElemIce);
                    if (!picked) picked = pickSummon(kElemFire);
                    if (!picked && isOffensiveElement(s.lastSummonedElement)) {
                        picked = pickNormal([](const ArtSnapshot& a) { return a.artIdx == kMeliaIdxSummonCopy; });
                    }
                    // During Elemental Burst, do not fill slots with non-DoTs so Burst End fires promptly.
                    if (!s.inElementalBurst) {
                        if (!picked) picked = pickSummon(kElemElectric);
                        if (!picked && s.hpRatio < 0.70f) picked = pickSummon(kElemWater);
                        if (!picked) picked = pickSummon(kElemWind);
                        if (!picked) picked = pickSummon(kElemWater);
                        if (!picked && s.lastSummonedElement != kElemNone) {
                            picked = pickNormal([](const ArtSnapshot& a) { return a.artIdx == kMeliaIdxSummonCopy; });
                        }
                    }
                }
                break;
            case Action::RoleMindBlast:
                picked = pickNormal([](const ArtSnapshot& a) {
                    return a.artIdx == kMeliaIdxMindBlast || a.stType == kStRemoveEnemyAuras || a.stType == kStArtsSeal;
                });
                break;
            case Action::RoleBurstArt:
                if (!(s.targetHasPhysDefDown || s.targetHasEtherDefDown)) {
                    picked = pickNormal([](const ArtSnapshot& a) {
                        return a.artIdx == kMeliaIdxBurstEnd || a.stType == kStPhysResistDown || a.stType == kStEtherResistDown;
                    });
                }
                break;
            case Action::RolePowerEffect:
                picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStElementAuraWide; });
                break;
            case Action::RoleSleepUntargeted:
                if (s.untargetedEnemyId != 0) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStSleep; });
                    if (picked != nullptr) {
                        AIDecision d = AIDecision::useArt(picked->artIdx, s.untargetedEnemyId, false);
                        if (tryReturn(d)) return d;
                        picked = nullptr;
                    }
                }
                break;
            case Action::RoleBind:
                picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStBind; });
                break;
            case Action::RoleAoeAttack:
                if (!s.sleepingEnemyNearby) {
                    picked = pickNormal([&](const ArtSnapshot& a) { return a.isAoe && isGoodAttackArt(a, false); });
                }
                break;
            case Action::RoleAttackArt:
                picked = pickNormal([&](const ArtSnapshot& a) { return isGoodAttackArt(a, false); });
                if (!picked && (s.hasAggro || s.hasBind)) {
                    picked = pickNormal([&](const ArtSnapshot& a) { return isGoodAttackArt(a, true); });
                }
                break;
            default:
                break;
            }

            if (picked != nullptr) {
                uint32_t tgt = 0;
                bool takes = false;
                if (resolveTarget(*picked, tgt, takes)) {
                    AIDecision d = AIDecision::useArt(picked->artIdx, tgt, takes);
                    if (tryReturn(d)) return d;
                }
            }
            continue;
        }

        if (rule.action == Action::TalentArt) {
            const bool talentAllowed = usesOrbCond ? s.canDischargeElemental : s.canUseTalentArt;
            if (talentAllowed) {
                AIDecision d;
                if (s.talentTargetType == kTargetSelf || s.talentTargetType == kTargetOtherAllies) {
                    d = AIDecision::useTalentArt(0, false);
                } else if (s.talentTargetType == kTargetAlly) {
                    d = AIDecision::useTalentArt(s.lowestHpAllyId != 0 ? s.lowestHpAllyId : s.selfId, false);
                } else {
                    d = AIDecision::useTalentArt(s.targetId, true);
                }
                if (tryReturn(d)) return d;
            }
            continue;
        }

        if (rule.action == Action::MoveBehind) {
            if (!s.hasAggro && !s.hasBind && !s.isMovingToPosition && !s.ownerBehindTarget &&
                pickNormal([](const ArtSnapshot& a) { return a.spCond == kCondBack; }) != nullptr) {
                AIDecision d = AIDecision::moveBehind(s.targetId);
                d.takesTarget = true;
                if (tryReturn(d)) return d;
            }
            continue;
        }

        if (rule.action == Action::MoveBeside) {
            if (!s.hasAggro && !s.hasBind && !s.isMovingToPosition && !s.ownerBesideTarget &&
                pickNormal([](const ArtSnapshot& a) { return a.spCond == kCondSide; }) != nullptr) {
                AIDecision d = AIDecision::moveBeside(s.targetId);
                d.takesTarget = true;
                if (tryReturn(d)) return d;
            }
            continue;
        }

        // Monado Arts (for Shulk).
        if (!s.monadoLocked && !holdMonado &&
            rule.action >= Action::MonadoShield && rule.action <= Action::MonadoBuster) {
            const ArtSnapshot* m = nullptr;
            switch (rule.action) {
            case Action::MonadoShield:
                m = findArt(s.arts, isMonadoShield);
                if (m != nullptr && s.vision.active && s.vision.isTalentArt && m->artLevel < s.vision.artLevel) {
                    m = nullptr;
                }
                break;
            case Action::MonadoSpeed:
                if (!answersVision || s.vision.speedHelps()) {
                    m = findArt(s.arts, isMonadoSpeed);
                }
                break;
            case Action::MonadoEnchant:
                if (!s.hasEnchant) {
                    m = findArt(s.arts, isMonadoEnchant);
                }
                break;
            case Action::MonadoPurge:
                m = findArt(s.arts, isMonadoPurge);
                break;
            case Action::MonadoEater:
                m = findArt(s.arts, isMonadoEater);
                break;
            case Action::MonadoArmour:
                if (answersVision ? s.vision.armourHelps() : !s.hasArmour) {
                    m = findArt(s.arts, isMonadoArmour);
                }
                break;
            case Action::MonadoCyclone:
                m = findArt(s.arts, isMonadoCyclone);
                break;
            case Action::MonadoBuster:
                // When gated on EnemyHasTopple, require actual Topple (Down) rather than Crushed
                // so AI Shulk does not waste Monado gauge on Crushed enemies instead of letting Daze trigger Burst.
                if ((rule.condition == Condition::EnemyHasTopple || rule.condition2 == Condition::EnemyHasTopple) &&
                    !s.targetHasDown) {
                    break;
                }
                m = findArt(s.arts, isMonadoBuster);
                break;
            default:
                break;
            }
            if (isUsableNow(m)) {
                uint32_t tgt = 0;
                bool takes = false;
                if (resolveTarget(*m, tgt, takes)) {
                    AIDecision d = AIDecision::useArt(m->artIdx, tgt, takes);
                    if (tryReturn(d)) return d;
                }
            }
        }
    }

    return AIDecision::none();
}

inline AIDecision decideFromGambits(const GenericAIState& s, const monado::gambits::CharacterConfig& cfg) {
    return decideFromGambits(s, cfg, [](const AIDecision&) { return true; });
}

uint32_t getDecisionCount();
void resetTelemetry();

} // namespace improved_ai
} // namespace cf
