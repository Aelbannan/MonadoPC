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

// Mirrors cf::BattleStatus values used to classify Shulk's and Melia's arts.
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
    UseTalentArt,    // Execute AI_ACTION_TALENT_ARTS_0 (Melia Elemental Discharge).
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

struct ShulkAIState {
    uint32_t selfId = 0;
    float hpRatio = 1.0f;
    float tp = 0.0f;
    bool hasAggro = false;
    bool hasShadowEyeBuff = false;
    bool hasEnchant = false;
    bool hasArmour = false;
    bool hasBind = false;
    bool isMovingToPosition = false;
    bool monadoLocked = false;

    uint32_t targetId = 0;
    bool targetAlive = false;
    bool isMechon = false;
    bool targetHasSpikes = false;
    bool targetHasEnemyAura = false;
    bool targetHasBuff = false; // that can be removed
    bool targetHasBreak = false;
    bool targetHasDown = false;
    bool targetHasFaint = false;
    bool targetHasPhysDefDown = false;
    float targetHpRatio = 1.0f;
    bool ownerBehindTarget = false;
    bool ownerBesideTarget = false;

    uint32_t lowestHpAllyId = 0;
    float lowestHpAllyRatio = 1.0f;

    VisionSnapshot vision;
    std::array<ArtSnapshot, 16> arts{};
};

struct MeliaAIState {
    uint32_t selfId = 0;
    float hpRatio = 1.0f;
    float tp = 0.0f;
    bool inElementalBurst = false;
    bool hasAggro = false;
    bool hasCombo = false;
    bool hasReflection = false;
    bool hasBind = false;

    int waitingCount = 0;
    std::array<int, 3> slotElement{kElemNone, kElemNone, kElemNone};
    int topWaitingElement = kElemNone;
    int lastSummonedElement = kElemNone;
    bool canDischarge = false;

    uint32_t targetId = 0;
    bool targetAlive = false;
    bool targetHasSpikes = false;
    bool targetHasEnemyAura = false;
    bool targetHasDown = false;
    bool targetHasFaint = false;
    bool targetHasPhysOrEtherDefDown = false;
    float targetHpRatio = 1.0f;
    uint32_t untargetedEnemyId = 0;

    uint32_t lowestOtherAllyId = 0;
    float lowestOtherAllyRatio = 1.0f;

    VisionSnapshot vision;
    std::array<ArtSnapshot, 16> arts{};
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

// The Monado arts by their columns in pc_arts. Eater and Purge do damage or remove auras first; what they are used for
// is their special effect.
inline bool givesSpecialStatus(const ArtSnapshot& a, int status) { return a.spProc == kProcStatus && a.spVal1 == status; }
inline bool isMonadoShield(const ArtSnapshot& a) { return a.isMonado && a.stType == kStArtsGuard; }
inline bool isMonadoSpeed(const ArtSnapshot& a) { return a.isMonado && a.stType == kStEvade; }
inline bool isMonadoEnchant(const ArtSnapshot& a) { return a.isMonado && a.stType == kStPierceArmour; }
inline bool isMonadoPurge(const ArtSnapshot& a) { return a.isMonado && givesSpecialStatus(a, kStAuraSeal); }
inline bool isMonadoEater(const ArtSnapshot& a) { return a.isMonado && givesSpecialStatus(a, kStRemoveBuffs); }
inline bool isMonadoArmour(const ArtSnapshot& a) { return a.isMonado && a.stType == kStAllResistUp; }
inline bool isMonadoCyclone(const ArtSnapshot& a) { return a.isMonado && a.stType == kStDown; }
inline bool isMonadoBuster(const ArtSnapshot& a) { return a.isMonado && a.stType == 0 && a.spProc == kProcPower; }

// The target to give with an art for an ally: none if it goes to the user and those around
inline uint32_t getAllyTarget(const ArtSnapshot* a, uint32_t ally) { return a->targetType == kTargetSelf ? 0 : ally; }

inline bool isDotElement(int elem) {
    return elem == kElemEarth || elem == kElemIce || elem == kElemFire;
}

inline bool isOffensiveElement(int elem) {
    return elem == kElemEarth || elem == kElemIce || elem == kElemFire || elem == kElemElectric;
}

} // namespace detail

inline AIDecision decideShulk(const ShulkAIState& s) {
    using namespace detail;

    if (!s.targetAlive || s.targetId == 0) {
        return AIDecision::none();
    }

    // Locate Shulk's equipped arts by their BDAT properties.
    const ArtSnapshot* lightHeal = findArt(s.arts, [](const ArtSnapshot& a) {
        return !a.isMonado && a.stType == kStHeal;
    });
    const ArtSnapshot* battleSoul = findArt(s.arts, [](const ArtSnapshot& a) {
        return !a.isMonado && a.stType == kStHpToTp;
    });
    const ArtSnapshot* shadowEye = findArt(s.arts, [](const ArtSnapshot& a) {
        return !a.isMonado && a.stType == kStHateCut;
    });
    const ArtSnapshot* backSlash = findArt(s.arts, [](const ArtSnapshot& a) {
        return !a.isMonado && a.spCond == kCondBack && a.spProc == kProcPower;
    });
    const ArtSnapshot* slitEdge = findArt(s.arts, [](const ArtSnapshot& a) {
        return !a.isMonado && a.spCond == kCondSide && a.spProc == kProcStatus && a.spVal1 == kStPhysResistDown;
    });
    const ArtSnapshot* airSlash = findArt(s.arts, [](const ArtSnapshot& a) {
        return !a.isMonado && a.spCond == kCondSide && a.stType == kStBreak;
    });
    const ArtSnapshot* streamEdge = findArt(s.arts, [](const ArtSnapshot& a) {
        return !a.isMonado && a.spCond != kCondSide && a.stType == kStBreak;
    });
    const ArtSnapshot* shakerEdge = findArt(s.arts, [](const ArtSnapshot& a) {
        return !a.isMonado && a.stType == kStFaint;
    });

    const ArtSnapshot* monadoShield = findArt(s.arts, isMonadoShield);
    const ArtSnapshot* monadoSpeed = findArt(s.arts, isMonadoSpeed);
    const ArtSnapshot* monadoEnchant = findArt(s.arts, isMonadoEnchant);
    const ArtSnapshot* monadoPurge = findArt(s.arts, isMonadoPurge);
    const ArtSnapshot* monadoEater = findArt(s.arts, isMonadoEater);
    const ArtSnapshot* monadoArmour = findArt(s.arts, isMonadoArmour);
    const ArtSnapshot* monadoCyclone = findArt(s.arts, isMonadoCyclone);
    const ArtSnapshot* monadoBuster = findArt(s.arts, isMonadoBuster);

    // 1. Vision counter: highest priority so Shulk stops wasting gauge before visions.
    const bool visionThreat = s.vision.active && s.vision.targetIsAlly && s.vision.targetAlive && s.vision.timeLeft > 0.3f;
    bool visionUncountered = false;
    if (visionThreat && !s.monadoLocked) {
        if (s.vision.isTalentArt) {
            if (!s.vision.targetHasArtsGuard) {
                visionUncountered = true;
                if (isUsableNow(monadoShield) && monadoShield->artLevel >= s.vision.artLevel) {
                    return AIDecision::useArt(monadoShield->artIdx, getAllyTarget(monadoShield, s.vision.targetId), false);
                }
                if (s.vision.armourHelps() && isUsableNow(monadoArmour)) {
                    return AIDecision::useArt(monadoArmour->artIdx, getAllyTarget(monadoArmour, s.vision.targetId), false);
                }
                if (s.tp < 100.0f && s.hpRatio >= 0.45f && isUsableNow(battleSoul)) {
                    bool shieldCouldWork = monadoShield && monadoShield->readyIfTp && monadoShield->artLevel >= s.vision.artLevel;
                    bool armourCouldWork = monadoArmour && monadoArmour->readyIfTp && s.vision.armourHelps();
                    if (shieldCouldWork || armourCouldWork) {
                        return AIDecision::useArt(battleSoul->artIdx);
                    }
                }
            }
        } else if (s.vision.isPhysical) {
            if (s.vision.alwaysHits ? s.vision.armourHelps() : !s.vision.targetHasEvade) {
                visionUncountered = true;
                if (s.vision.speedHelps() && isUsableNow(monadoSpeed) && s.vision.targetId != 0) {
                    return AIDecision::useArt(monadoSpeed->artIdx, s.vision.targetId, false);
                }
                if (s.vision.armourHelps() && isUsableNow(monadoArmour)) {
                    return AIDecision::useArt(monadoArmour->artIdx, getAllyTarget(monadoArmour, s.vision.targetId), false);
                }
                if (s.tp < 100.0f && s.hpRatio >= 0.45f && isUsableNow(battleSoul)) {
                    bool speedCouldWork = monadoSpeed && monadoSpeed->readyIfTp && s.vision.speedHelps();
                    bool armourCouldWork = monadoArmour && monadoArmour->readyIfTp && s.vision.armourHelps();
                    if (speedCouldWork || armourCouldWork) {
                        return AIDecision::useArt(battleSoul->artIdx);
                    }
                }
            }
        } else if (s.vision.isEther) {
            if (s.vision.armourHelps()) {
                visionUncountered = true;
                if (isUsableNow(monadoArmour)) {
                    return AIDecision::useArt(monadoArmour->artIdx, getAllyTarget(monadoArmour, s.vision.targetId), false);
                }
                if (s.tp < 100.0f && s.hpRatio >= 0.45f && isUsableNow(battleSoul)) {
                    if (monadoArmour && monadoArmour->readyIfTp) {
                        return AIDecision::useArt(battleSoul->artIdx);
                    }
                }
            }
        }
    }

    // 2. Emergency Light Heal on the lowest-HP ally (never changes battle target to an ally).
    if (s.lowestHpAllyId != 0 && s.lowestHpAllyRatio < 0.55f && isUsableNow(lightHeal)) {
        return AIDecision::useArt(lightHeal->artIdx, s.lowestHpAllyId, false);
    }

    // 3. Smart Monado utility (never dump gauge blindly while an uncountered vision is active).
    if (!s.monadoLocked && !visionUncountered) {
        if (s.isMechon && !s.hasEnchant && isUsableNow(monadoEnchant)) {
            return AIDecision::useArt(monadoEnchant->artIdx);
        }
        if ((s.targetHasSpikes || s.targetHasEnemyAura) && isUsableNow(monadoPurge)) {
            return AIDecision::useArt(monadoPurge->artIdx, s.targetId, true);
        }
        if (s.targetHasBuff && isUsableNow(monadoEater)) {
            return AIDecision::useArt(monadoEater->artIdx, s.targetId, true);
        }
        if (s.targetHasBreak && !s.targetHasDown && isUsableNow(monadoCyclone)) {
            return AIDecision::useArt(monadoCyclone->artIdx, s.targetId, true);
        }
        if (s.lowestHpAllyRatio < 0.45f && !s.hasArmour && isUsableNow(monadoArmour)) {
            return AIDecision::useArt(monadoArmour->artIdx, getAllyTarget(monadoArmour, s.lowestHpAllyId), false);
        }
        // Only spend gauge on Buster in high-value windows (Mechon, Toppled, or finisher) when safe.
        const bool goodBusterWindow = s.isMechon || s.targetHasDown || s.targetHpRatio < 0.25f;
        const bool safeToSpendGauge = s.lowestHpAllyRatio >= 0.60f && !s.targetHasSpikes && !s.targetHasEnemyAura;
        if (goodBusterWindow && safeToSpendGauge && isUsableNow(monadoBuster)) {
            return AIDecision::useArt(monadoBuster->artIdx, s.targetId, true);
        }
    }

    // 4. Shadow Eye: shed aggro if targeted, or buff before a big physical art.
    if (isUsableNow(shadowEye)) {
        const bool wantDamageBuff = !s.hasShadowEyeBuff &&
            ((isUsableNow(backSlash) && s.ownerBehindTarget) || (isUsableNow(slitEdge) && s.ownerBesideTarget));
        if (s.hasAggro || wantDamageBuff) {
            return AIDecision::useArt(shadowEye->artIdx);
        }
    }

    // 5. Daze a toppled enemy with Shaker Edge.
    if (s.targetHasDown && !s.targetHasFaint && isUsableNow(shakerEdge)) {
        return AIDecision::useArt(shakerEdge->artIdx, s.targetId, true);
    }

    // 6. Positional arts when already in the right position.
    if (s.ownerBesideTarget && !s.targetHasPhysDefDown && isUsableNow(slitEdge)) {
        return AIDecision::useArt(slitEdge->artIdx, s.targetId, true);
    }
    if (s.ownerBehindTarget && isUsableNow(backSlash)) {
        return AIDecision::useArt(backSlash->artIdx, s.targetId, true);
    }
    if (s.ownerBesideTarget && isUsableNow(airSlash)) {
        return AIDecision::useArt(airSlash->artIdx, s.targetId, true);
    }
    if (s.ownerBesideTarget && isUsableNow(slitEdge)) {
        return AIDecision::useArt(slitEdge->artIdx, s.targetId, true);
    }

    // 7. Reposition for Back Slash / Slit Edge / Air Slash ONLY when Shulk does not have aggro.
    if (!s.hasAggro && !s.hasBind && !s.isMovingToPosition) {
        if (isUsableNow(backSlash) && !s.ownerBehindTarget) {
            return AIDecision::moveBehind(s.targetId);
        }
        if ((isUsableNow(slitEdge) || isUsableNow(airSlash)) && !s.ownerBesideTarget) {
            return AIDecision::moveBeside(s.targetId);
        }
    }

    // 8. Break arts and non-positional fallbacks (also used when Shulk holds aggro so he doesn't stall).
    if (!s.targetHasBreak && !s.targetHasDown && isUsableNow(streamEdge)) {
        return AIDecision::useArt(streamEdge->artIdx, s.targetId, true);
    }
    if (!s.targetHasBreak && !s.targetHasDown && isUsableNow(airSlash)) {
        return AIDecision::useArt(airSlash->artIdx, s.targetId, true);
    }
    if (s.hasAggro || s.hasBind) {
        if (isUsableNow(slitEdge)) {
            return AIDecision::useArt(slitEdge->artIdx, s.targetId, true);
        }
        if (isUsableNow(backSlash)) {
            return AIDecision::useArt(backSlash->artIdx, s.targetId, true);
        }
        if (isUsableNow(airSlash)) {
            return AIDecision::useArt(airSlash->artIdx, s.targetId, true);
        }
    }

    // 9. Safe Battle Soul to build Monado gauge when healthy and not tanking.
    if (!s.monadoLocked && s.tp < 50.0f && s.hpRatio >= 0.75f && !s.hasAggro && isUsableNow(battleSoul)) {
        return AIDecision::useArt(battleSoul->artIdx);
    }

    return AIDecision::none();
}

inline AIDecision decideMelia(const MeliaAIState& s) {
    using namespace detail;

    if (!s.targetAlive || s.targetId == 0) {
        return AIDecision::none();
    }

    auto findSummon = [&](int elem) -> const ArtSnapshot* {
        return findArt(s.arts, [elem](const ArtSnapshot& a) {
            return a.isAura && a.element == elem;
        });
    };

    const ArtSnapshot* summonBolt = findSummon(kElemElectric);
    const ArtSnapshot* summonEarth = findSummon(kElemEarth);
    const ArtSnapshot* summonIce = findSummon(kElemIce);
    const ArtSnapshot* summonFlare = findSummon(kElemFire);
    const ArtSnapshot* summonWind = findSummon(kElemWind);
    const ArtSnapshot* summonAqua = findSummon(kElemWater);

    const ArtSnapshot* summonCopy = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.artIdx == kMeliaIdxSummonCopy;
    });
    const ArtSnapshot* healingGift = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.artIdx == kMeliaIdxHealingGift || a.stType == kStGiveHp;
    });
    const ArtSnapshot* mindBlast = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.artIdx == kMeliaIdxMindBlast || a.stType == kStArtsSeal || a.stType == kStRemoveEnemyAuras;
    });
    const ArtSnapshot* burstEnd = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.artIdx == kMeliaIdxBurstEnd || a.stType == kStPhysResistDown || a.stType == kStEtherResistDown;
    });
    const ArtSnapshot* spearBreak = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.spProc == kProcStartCombo;
    });
    const ArtSnapshot* starlightKick = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.spCond == kCondCombo && a.spProc == kProcDown3Seconds;
    });
    const ArtSnapshot* reflection = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.stType == kStReflect;
    });
    const ArtSnapshot* hypnotise = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.stType == kStSleep;
    });
    const ArtSnapshot* powerEffect = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.stType == kStElementAuraWide;
    });
    const ArtSnapshot* shadowStitch = findArt(s.arts, [](const ArtSnapshot& a) {
        return a.stType == kStBind;
    });

    // 1. Reflection when targeted by an imminent vision or taking aggro while hurt.
    const bool visionOnMelia = s.vision.active && s.vision.targetId == s.selfId && s.vision.timeLeft < 4.5f;
    if (!s.hasReflection && (visionOnMelia || (s.hasAggro && s.hpRatio < 0.75f)) && isUsableNow(reflection)) {
        return AIDecision::useArt(reflection->artIdx);
    }

    // 2. Complete Spear Break -> Starlight Kick forced Topple immediately while combo window is open.
    if (s.hasCombo && isUsableNow(starlightKick)) {
        return AIDecision::useArt(starlightKick->artIdx, s.targetId, true);
    }

    // 3. Emergency healing: discharge Aqua for self, or Healing Gift for a critically low ally.
    if (s.hpRatio < 0.45f && s.topWaitingElement == kElemWater && s.canDischarge) {
        return AIDecision::useTalentArt(s.targetId, true);
    }
    if (s.lowestOtherAllyId != 0 && s.lowestOtherAllyRatio < 0.45f && s.hpRatio >= 0.55f && isUsableNow(healingGift)) {
        return AIDecision::useArt(healingGift->artIdx, s.lowestOtherAllyId, false);
    }

    // 4. Elemental Burst optimization: strip auras with Mind Blast, discharge boosted DoTs, then Burst End.
    if (s.inElementalBurst) {
        if ((s.targetHasEnemyAura || s.targetHasSpikes) && isUsableNow(mindBlast)) {
            return AIDecision::useArt(mindBlast->artIdx, s.targetId, true);
        }
        // Discharge boosted DoT / high-damage element if it's on top of the stack.
        if (s.canDischarge && isDotElement(s.topWaitingElement)) {
            return AIDecision::useTalentArt(s.targetId, true);
        }
        // Summon a DoT element if we have a free slot so the next action discharges it boosted.
        if (s.waitingCount < 3) {
            if (isUsableNow(summonEarth)) return AIDecision::useArt(summonEarth->artIdx);
            if (isUsableNow(summonIce)) return AIDecision::useArt(summonIce->artIdx);
            if (isUsableNow(summonFlare)) return AIDecision::useArt(summonFlare->artIdx);
            if (isUsableNow(summonCopy) && isOffensiveElement(s.lastSummonedElement)) {
                return AIDecision::useArt(summonCopy->artIdx);
            }
        }
        // If all 3 slots are full during Burst, discharge the top one!
        if (s.waitingCount >= 3 && s.canDischarge) {
            return AIDecision::useTalentArt(s.targetId, true);
        }
        // Apply Burst End's huge AoE Phys+Ether Def Down when not already debuffed.
        if (!s.targetHasPhysOrEtherDefDown && isUsableNow(burstEnd)) {
            return AIDecision::useArt(burstEnd->artIdx, s.targetId, true);
        }
    }

    // 5. Core Elemental Loop: hold 2 buff elementals (slots 0 & 1) and cycle slot 2 for discharges!
    if (s.waitingCount >= 3) {
        if (s.canDischarge) {
            return AIDecision::useTalentArt(s.targetId, true);
        }
    } else if (s.waitingCount < 2) {
        // Fill the 2 passive buff slots first: prefer Bolt (Ether Up), then Wind/Flare/Aqua/Ice/Earth.
        if (isUsableNow(summonBolt)) return AIDecision::useArt(summonBolt->artIdx);
        if (isUsableNow(summonCopy) && s.lastSummonedElement == kElemElectric) {
            return AIDecision::useArt(summonCopy->artIdx);
        }
        if (s.hpRatio < 0.70f && isUsableNow(summonAqua)) return AIDecision::useArt(summonAqua->artIdx);
        if (isUsableNow(summonWind)) return AIDecision::useArt(summonWind->artIdx);
        if (isUsableNow(summonFlare)) return AIDecision::useArt(summonFlare->artIdx);
        if (isUsableNow(summonIce)) return AIDecision::useArt(summonIce->artIdx);
        if (isUsableNow(summonEarth)) return AIDecision::useArt(summonEarth->artIdx);
        if (isUsableNow(summonAqua)) return AIDecision::useArt(summonAqua->artIdx);
        if (isUsableNow(summonCopy) && s.lastSummonedElement != kElemNone) {
            return AIDecision::useArt(summonCopy->artIdx);
        }
    } else {
        // waitingCount == 2: summon a high-value discharge element into slot 2!
        if (isUsableNow(summonEarth)) return AIDecision::useArt(summonEarth->artIdx);
        if (isUsableNow(summonIce)) return AIDecision::useArt(summonIce->artIdx);
        if (isUsableNow(summonFlare)) return AIDecision::useArt(summonFlare->artIdx);
        if (isUsableNow(summonCopy) && isOffensiveElement(s.lastSummonedElement)) {
            return AIDecision::useArt(summonCopy->artIdx);
        }
        if (isUsableNow(summonBolt)) return AIDecision::useArt(summonBolt->artIdx);
        if (s.hpRatio < 0.70f && isUsableNow(summonAqua)) return AIDecision::useArt(summonAqua->artIdx);
        if (isUsableNow(summonWind)) return AIDecision::useArt(summonWind->artIdx);
        if (isUsableNow(summonAqua)) return AIDecision::useArt(summonAqua->artIdx);
        if (isUsableNow(summonCopy) && s.lastSummonedElement != kElemNone) {
            return AIDecision::useArt(summonCopy->artIdx);
        }
    }

    // 6. Forced Topple opener (only when Starlight Kick is also ready so the combo actually lands!).
    if (!s.targetHasDown && !s.targetHasFaint && isUsableNow(spearBreak) && starlightKick != nullptr && starlightKick->ready) {
        return AIDecision::useArt(spearBreak->artIdx, s.targetId, true);
    }

    // 7. Utility arts while summons are on cooldown.
    if (s.waitingCount >= 2 && isUsableNow(powerEffect)) {
        return AIDecision::useArt(powerEffect->artIdx);
    }
    if (s.untargetedEnemyId != 0 && isUsableNow(hypnotise)) {
        return AIDecision::useArt(hypnotise->artIdx, s.untargetedEnemyId, false);
    }
    if (s.hasAggro && isUsableNow(shadowStitch)) {
        return AIDecision::useArt(shadowStitch->artIdx, s.targetId, true);
    }

    return AIDecision::none();
}

// Generic snapshot for evaluating user-defined Gambits for any party member (1..8).
struct GenericAIState {
    uint16_t charId = 0;
    uint32_t selfId = 0;
    float hpRatio = 1.0f;
    float tp = 0.0f;
    bool hasAggro = false;
    bool hasBind = false;
    bool hasHeldAura = false;
    bool hasEnchant = false;
    bool hasArmour = false;
    bool isMovingToPosition = false;
    bool hasCombo = false;
    bool inElementalBurst = false;
    bool monadoLocked = false;
    int waitingOrbs = 0;
    int lastSummonedElement = kElemNone;
    bool canUseTalentArt = false;
    int talentTargetType = kTargetEnemy;

    uint32_t targetId = 0;
    bool targetAlive = false;
    bool isMechon = false;
    bool targetHasSpikes = false;
    bool targetHasEnemyAura = false;
    bool targetHasBuff = false; // that can be removed
    bool targetHasBreak = false;
    bool targetHasDown = false;
    float targetHpRatio = 1.0f;
    bool ownerBehindTarget = false;
    bool ownerBesideTarget = false;

    uint32_t lowestHpAllyId = 0;
    float lowestHpAllyRatio = 1.0f;
    uint32_t lowestOtherAllyId = 0;
    float lowestOtherAllyRatio = 1.0f;

    VisionSnapshot vision;
    std::array<ArtSnapshot, 16> arts{};
};

inline bool isVisionCondition(monado::gambits::Condition cond) {
    using monado::gambits::Condition;
    return cond == Condition::VisionAny || cond == Condition::VisionTalent || cond == Condition::VisionPhysical ||
           cond == Condition::VisionEther || cond == Condition::VisionOnSelf;
}

inline bool evaluateGambitCondition(const GenericAIState& s, monado::gambits::Condition cond) {
    using monado::gambits::Condition;
    const bool visionActive = s.vision.active && s.vision.targetIsAlly && s.vision.targetAlive && s.vision.timeLeft > 0.3f;

    switch (cond) {
    case Condition::Always:              return true;
    case Condition::VisionAny:           return visionActive;
    case Condition::VisionTalent:        return visionActive && s.vision.isTalentArt && !s.vision.targetHasArtsGuard;
    case Condition::VisionPhysical:      return visionActive && s.vision.isPhysical && (s.vision.alwaysHits || !s.vision.targetHasEvade);
    case Condition::VisionEther:         return visionActive && s.vision.isEther && !s.vision.targetHasArmour && !s.vision.targetHasBarrier;
    case Condition::VisionOnSelf:        return s.vision.active && s.vision.targetId == s.selfId && s.vision.timeLeft < 4.5f;
    case Condition::AllyHpBelow50:       return s.lowestHpAllyId != 0 && s.lowestHpAllyRatio < 0.50f;
    case Condition::AllyHpBelow75:       return s.lowestHpAllyId != 0 && s.lowestHpAllyRatio < 0.75f;
    case Condition::SelfHpBelow50:       return s.hpRatio < 0.50f;
    case Condition::SelfHpAbove75:       return s.hpRatio >= 0.75f;
    case Condition::EnemyIsMechon:       return s.isMechon;
    case Condition::EnemyHasSpikeOrAura: return s.targetHasSpikes || s.targetHasEnemyAura;
    case Condition::EnemyHasBuff:        return s.targetHasBuff;
    case Condition::EnemyHasBreak:       return s.targetHasBreak && !s.targetHasDown;
    case Condition::EnemyHasTopple:      return s.targetHasDown;
    case Condition::EnemyNotToppled:     return !s.targetHasDown;
    case Condition::EnemyHpBelow25:      return s.targetHpRatio < 0.25f;
    case Condition::HoldingAggro:        return s.hasAggro;
    case Condition::NotHoldingAggro:     return !s.hasAggro;
    case Condition::BehindTarget:        return s.ownerBehindTarget;
    case Condition::BesideTarget:        return s.ownerBesideTarget;
    case Condition::TpFull:              return s.tp >= 100.0f;
    case Condition::TpBelow50:           return s.tp < 50.0f;
    case Condition::ComboActive:         return s.hasCombo;
    case Condition::OrbsZeroOrOne:       return s.waitingOrbs < 2;
    case Condition::OrbsTwo:             return s.waitingOrbs == 2;
    case Condition::OrbsThree:           return s.waitingOrbs >= 3;
    case Condition::InElementalBurst:    return s.inElementalBurst;
    default:                             return false;
    }
}

template <typename AcceptFn>
inline AIDecision decideFromGambits(const GenericAIState& s, const monado::gambits::CharacterConfig& cfg,
                                    AcceptFn accept) {
    using namespace detail;
    using monado::gambits::Action;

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
            if ((a.stType == kStEvade || a.stType == kStArtsGuard || a.stType == kStBarrier) &&
                s.vision.active && s.vision.targetIsAlly && s.vision.targetId != 0) {
                outTarget = s.vision.targetId;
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

    for (const monado::gambits::Rule& rule : cfg.rules) {
        if (!rule.enabled || rule.action == Action::None) continue;
        if (!evaluateGambitCondition(s, rule.condition)) continue;

        const int act = static_cast<int>(rule.action);
        if (act >= static_cast<int>(Action::ArtSlot0) && act <= static_cast<int>(Action::ArtSlot7)) {
            const int slot = act - static_cast<int>(Action::ArtSlot0);
            const ArtSnapshot& a = s.arts[slot];
            if (a.equipped && a.ready && a.inRange && !(a.isHeldAura && s.hasHeldAura)) {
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
            auto pickNormal = [&](auto pred) -> const ArtSnapshot* {
                for (int i = 0; i < 8; ++i) {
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

            switch (rule.action) {
            case Action::RoleHeal:
                picked = pickNormal([](const ArtSnapshot& a) {
                    return a.stType == kStHeal || a.stType == kStGiveHp ||
                           a.stType == kStCureAndRegenerate || a.stType == kStHealByDebuffs;
                });
                break;
            case Action::RoleCureDebuff:
                picked = pickNormal([](const ArtSnapshot& a) {
                    return a.stType == kStCureDebuffs || a.stType == kStHasteAndCure;
                });
                break;
            case Action::RoleBreak:
                picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStBreak; });
                break;
            case Action::RoleTopple:
                picked = pickNormal([&](const ArtSnapshot& a) {
                    return a.stType == kStDown ||
                           ((a.spProc == kProcDown || a.spProc == kProcDown3Seconds) && spCondSatisfied(a.spCond));
                });
                break;
            case Action::RoleDaze:
                picked = pickNormal([&](const ArtSnapshot& a) {
                    return a.stType == kStFaint || (a.stType == kStFaintByHeldStatus && s.hasHeldAura) ||
                           (a.spProc == kProcFaint && spCondSatisfied(a.spCond));
                });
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
            case Action::RoleAura:
                if (!s.hasHeldAura) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.isHeldAura; });
                }
                break;
            case Action::RoleDebuff:
                picked = pickNormal([](const ArtSnapshot& a) {
                    return a.stType == kStPhysResistDown || a.stType == kStEtherResistDown ||
                           a.stType == kStStrDown || a.stType == kStAgiDown || a.stType == kStEthDown ||
                           (a.stType >= kStDot && a.stType <= kStDotD) ||
                           (a.spProc == kProcStatus && a.spVal1 == kStPhysResistDown);
                });
                break;
            case Action::RoleBackArt:
                picked = pickNormal([](const ArtSnapshot& a) { return a.spCond == kCondBack; });
                break;
            case Action::RoleSideArt:
                picked = pickNormal([](const ArtSnapshot& a) { return a.spCond == kCondSide; });
                break;
            case Action::RoleComboStarter:
                picked = pickNormal([](const ArtSnapshot& a) { return a.spProc == kProcStartCombo; });
                break;
            case Action::RoleComboFinisher:
                picked = pickNormal([](const ArtSnapshot& a) { return a.spCond == kCondCombo; });
                break;
            case Action::RoleBattleSoul:
                if (s.hpRatio >= 0.65f && !s.hasAggro) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStHpToTp; });
                }
                break;
            case Action::RoleReflection:
                picked = pickNormal([](const ArtSnapshot& a) { return a.stType == kStReflect; });
                break;
            case Action::RoleSummonBuff:
                picked = pickSummon(kElemElectric);
                if (!picked && s.lastSummonedElement == kElemElectric) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.artIdx == kMeliaIdxSummonCopy; });
                }
                if (!picked) picked = pickSummon(kElemWind);
                if (!picked) picked = pickSummon(kElemFire);
                if (!picked) picked = pickSummon(kElemWater);
                if (!picked) picked = pickSummon(kElemIce);
                if (!picked) picked = pickSummon(kElemEarth);
                break;
            case Action::RoleSummonDot:
                picked = pickSummon(kElemEarth);
                if (!picked) picked = pickSummon(kElemIce);
                if (!picked) picked = pickSummon(kElemFire);
                if (!picked && isOffensiveElement(s.lastSummonedElement)) {
                    picked = pickNormal([](const ArtSnapshot& a) { return a.artIdx == kMeliaIdxSummonCopy; });
                }
                if (!picked) picked = pickSummon(kElemElectric);
                if (!picked) picked = pickSummon(kElemWind);
                if (!picked) picked = pickSummon(kElemWater);
                break;
            case Action::RoleBurstArt:
                if (s.targetHasEnemyAura || s.targetHasSpikes) {
                    picked = pickNormal([](const ArtSnapshot& a) {
                        return a.artIdx == kMeliaIdxMindBlast || a.stType == kStRemoveEnemyAuras || a.stType == kStArtsSeal;
                    });
                }
                if (!picked) {
                    picked = pickNormal([](const ArtSnapshot& a) {
                        return a.artIdx == kMeliaIdxBurstEnd || a.artIdx == kMeliaIdxMindBlast;
                    });
                }
                break;
            case Action::RoleAttackArt:
                picked = pickNormal([](const ArtSnapshot& a) { return a.isAttack && !a.isAura; });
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
            if (s.canUseTalentArt) {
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
            if (!s.hasAggro && !s.hasBind && !s.isMovingToPosition && !s.ownerBehindTarget) {
                AIDecision d = AIDecision::moveBehind(s.targetId);
                d.takesTarget = true;
                if (tryReturn(d)) return d;
            }
            continue;
        }

        if (rule.action == Action::MoveBeside) {
            if (!s.hasAggro && !s.hasBind && !s.isMovingToPosition && !s.ownerBesideTarget) {
                AIDecision d = AIDecision::moveBeside(s.targetId);
                d.takesTarget = true;
                if (tryReturn(d)) return d;
            }
            continue;
        }

        // Monado Arts (for Shulk).
        if (!s.monadoLocked && rule.action >= Action::MonadoShield && rule.action <= Action::MonadoBuster) {
            const bool answersVision = isVisionCondition(rule.condition);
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
                // Its target can lack the Armour that Shulk still has
                if (answersVision ? s.vision.armourHelps() : !s.hasArmour) {
                    m = findArt(s.arts, isMonadoArmour);
                }
                break;
            case Action::MonadoCyclone:
                m = findArt(s.arts, isMonadoCyclone);
                break;
            case Action::MonadoBuster:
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

} // namespace improved_ai
} // namespace cf
