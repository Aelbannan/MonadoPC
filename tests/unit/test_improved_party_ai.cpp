#include "kyoshin/cf/ImprovedPartyAI.hpp"
#include "test_support.hpp"

using namespace cf::improved_ai;

namespace {

ArtSnapshot makeArt(int idx, bool isMonado = false, bool ready = true, bool inRange = true) {
    ArtSnapshot a;
    a.equipped = true;
    a.ready = ready;
    a.readyIfTp = ready;
    a.inRange = inRange;
    a.artIdx = idx;
    a.artLevel = 5;
    a.isMonado = isMonado;
    return a;
}

struct DiscArt {
    int idx, targetType, spCond, spProc, spVal1, stType;
    bool isMonado = false;
};

constexpr DiscArt kShulkArts[] = {
    {0, 1, 2, 1, 60, 0x0},           // Slit Edge
    {1, 1, 3, 3, 2, 0x0},            // Back Slash
    {2, 3, 0, 0, 0, 0xD5},           // Light Heal
    {3, 1, 0, 0, 0, 0xF},            // Shaker Edge
    {4, 1, 2, 1, 4, 0x12},           // Air Slash
    {5, 2, 0, 1, 147, 0xD4},         // Shadow Eye
    {6, 2, 0, 0, 0, 0x10D},          // Battle Soul
    {7, 1, 0, 2, 15, 0x12},          // Stream Edge
    {8, 1, 9, 3, 2, 0x0, true},      // Buster
    {9, 2, 0, 0, 0, 0xCF, true},     // Enchant
    {10, 2, 0, 0, 0, 0xCE, true},    // Shield
    {11, 3, 0, 0, 0, 0xD1, true},    // Speed
    {12, 1, 0, 1, 279, 0xD9, true},  // Purge
    {13, 1, 0, 1, 216, 0x66, true},  // Eater
    {14, 2, 0, 0, 0, 0xEC, true},    // Armour
    {15, 1, 0, 0, 0, 0x10, true},    // Cyclone
};
enum { SLIT_EDGE, BACK_SLASH, LIGHT_HEAL, SHAKER_EDGE, AIR_SLASH, SHADOW_EYE, BATTLE_SOUL, STREAM_EDGE,
       BUSTER, ENCHANT, SHIELD, SPEED, PURGE, EATER, ARMOUR, CYCLONE };

ArtSnapshot makeDiscArt(const DiscArt& art) {
    ArtSnapshot a = makeArt(art.idx, art.isMonado);
    a.targetType = art.targetType;
    a.spCond = art.spCond;
    a.spProc = art.spProc;
    a.spVal1 = art.spVal1;
    a.stType = art.stType;
    a.isAttack = (art.targetType == kTargetEnemy);
    return a;
}

GenericAIState makeShulkBase() {
    GenericAIState s;
    s.charId = 1;
    s.selfId = 100;
    s.targetId = 200;
    s.targetAlive = true;
    s.hpRatio = 0.9f;
    s.tp = 100.0f;
    s.lowestHpAllyId = 101;
    s.lowestHpAllyRatio = 0.9f;

    // The rows of Shulk's arts in pc_arts on the disc: tests/scenarios/gambits.py verifies them.
    for (const DiscArt& art : kShulkArts) s.arts[art.idx] = makeDiscArt(art);
    return s;
}

GenericAIState makeMeliaBase() {
    GenericAIState s;
    s.charId = 7;
    s.selfId = 107;
    s.targetId = 200;
    s.targetAlive = true;
    s.hpRatio = 0.9f;
    s.canUseTalentArt = true;
    s.canDischargeElemental = true;
    s.lowestHpAllyId = 101;
    s.lowestHpAllyRatio = 0.9f;
    s.lowestOtherAllyId = 101;
    s.lowestOtherAllyRatio = 0.9f;

    s.arts[0] = makeArt(0); // Summon Bolt
    s.arts[0].isAura = true;
    s.arts[0].element = kElemElectric;
    s.arts[0].targetType = kTargetSelf;

    s.arts[1] = makeArt(1); // Summon Earth
    s.arts[1].isAura = true;
    s.arts[1].element = kElemEarth;
    s.arts[1].targetType = kTargetSelf;

    s.arts[2] = makeArt(2); // Summon Ice
    s.arts[2].isAura = true;
    s.arts[2].element = kElemIce;
    s.arts[2].targetType = kTargetSelf;

    s.arts[3] = makeArt(3); // Summon Flare
    s.arts[3].isAura = true;
    s.arts[3].element = kElemFire;
    s.arts[3].targetType = kTargetSelf;

    s.arts[4] = makeArt(kMeliaIdxSummonCopy); // Summon Copy
    s.arts[4].targetType = kTargetSelf;

    s.arts[5] = makeArt(7); // Spear Break
    s.arts[5].spProc = kProcStartCombo;
    s.arts[5].targetType = kTargetEnemy;
    s.arts[5].isAttack = true;

    s.arts[6] = makeArt(8); // Starlight Kick
    s.arts[6].spCond = kCondCombo;
    s.arts[6].spProc = kProcDown3Seconds;
    s.arts[6].targetType = kTargetEnemy;
    s.arts[6].isAttack = true;

    s.arts[7] = makeArt(9); // Reflection
    s.arts[7].stType = kStReflect;
    s.arts[7].targetType = kTargetSelf;

    s.arts[8] = makeArt(kMeliaIdxMindBlast); // Mind Blast
    s.arts[8].stType = kStRemoveEnemyAuras;
    s.arts[8].targetType = kTargetEnemy;
    s.arts[8].isAttack = true;

    s.arts[9] = makeArt(kMeliaIdxBurstEnd); // Burst End
    s.arts[9].stType = kStEtherResistDown;
    s.arts[9].targetType = kTargetEnemy;
    s.arts[9].isAttack = true;

    s.arts[10] = makeArt(kMeliaIdxHealingGift); // Healing Gift
    s.arts[10].stType = kStGiveHp;
    s.arts[10].targetType = kTargetOtherAllies;

    return s;
}

AIDecision runDefault(const GenericAIState& s) {
    return decideFromGambits(s, monado::gambits::makeDefaultForChar(s.charId));
}

void testShulkVisions() {
    // White vision -> Monado Shield when Shield level >= vision art level.
    {
        GenericAIState s = makeShulkBase();
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = s.vision.isTalentArt = true;
        s.vision.targetId = 101;
        s.vision.artLevel = 5;
        s.vision.timeLeft = 6.0f;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == SHIELD);
    }

    // White vision too high level for Shield -> falls back to Monado Armour.
    {
        GenericAIState s = makeShulkBase();
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = s.vision.isTalentArt = true;
        s.vision.targetId = 101;
        s.vision.artLevel = 8;
        s.vision.hasDamage = true;
        s.vision.timeLeft = 6.0f;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == ARMOUR);
    }

    // Red (physical) vision -> Monado Speed on vision target.
    {
        GenericAIState s = makeShulkBase();
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = s.vision.isPhysical = true;
        s.vision.targetId = 102;
        s.vision.timeLeft = 5.0f;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == SPEED && d.targetId == 102);
    }

    // Low TP during vision -> Battle Soul to build gauge for the counter!
    {
        GenericAIState s = makeShulkBase();
        s.tp = 50.0f;
        for (int i = 8; i < 16; i++) {
            s.arts[i].ready = false;
            s.arts[i].readyIfTp = true;
        }
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = s.vision.isTalentArt = true;
        s.vision.targetId = 101;
        s.vision.artLevel = 4;
        s.vision.timeLeft = 7.0f;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == BATTLE_SOUL);
    }

    // Uncountered vision holds Monado gauge: Shulk must NOT spend gauge on Enchant/Purge/Buster.
    {
        GenericAIState s = makeShulkBase();
        s.isMechon = true;
        s.hasEnchant = false;
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = s.vision.isTalentArt = true;
        s.vision.targetId = 101;
        s.vision.artLevel = 8; // Shield too low level
        s.vision.hasDamage = false; // Armour doesn't help
        s.vision.timeLeft = 6.0f;
        s.arts[BATTLE_SOUL].ready = false;
        AIDecision d = runDefault(s);
        CHECK(d.artIdx != ENCHANT && d.artIdx != BUSTER && d.artIdx != PURGE);
    }

    // Enemy spikes with Purge on recast -> HoldMonado prevents Buster from spending gauge!
    {
        GenericAIState s = makeShulkBase();
        s.targetHasSpikes = true;
        s.targetHasDown = true;
        s.arts[PURGE].ready = false;
        s.arts[SHAKER_EDGE].ready = false;
        AIDecision d = runDefault(s);
        CHECK(d.artIdx != BUSTER);
    }
    // Enemy is Crushed (during Unstoppable Lockout): Shulk must NOT waste Monado gauge on Buster;
    // he uses Shaker Edge (Daze) to trigger Burst instead, and even with Shaker Edge on CD he skips Buster.
    {
        GenericAIState s = makeShulkBase();
        s.targetHasCrushed = true;
        s.targetHasUnstoppable = true;
        s.ownerBehindTarget = true;
        s.hasShadowEyeBuff = true;
        // Shaker Edge ready -> triggers Burst via RoleDaze, not Buster
        CHECK(runDefault(s).artIdx == SHAKER_EDGE);
        // Crushed Mechon (already Enchanted) with Shaker Edge ready -> still Dazes first for Burst
        s.isMechon = true;
        s.hasEnchant = true;
        CHECK(runDefault(s).artIdx == SHAKER_EDGE);
        // Non-Mechon Crushed enemy with Shaker Edge on cooldown -> must NOT waste gauge on Buster
        s.isMechon = false;
        s.arts[SHAKER_EDGE].ready = false;
        CHECK(runDefault(s).artIdx != BUSTER);
        // Normal Topple (Down) with Shaker Edge on cooldown -> Buster IS allowed when allies are healthy
        s.targetHasCrushed = false;
        s.targetHasUnstoppable = false;
        s.targetHasDown = true;
        CHECK(runDefault(s).artIdx == BUSTER);
    }

    // Explicit EnemyHasTopple -> MonadoBuster rule also requires actual Down, not Crushed.
    {
        monado::gambits::CharacterConfig cfg{};
        cfg.rules[0] = monado::gambits::Rule{true, monado::gambits::Condition::EnemyHasTopple,
                                             monado::gambits::Action::MonadoBuster};
        GenericAIState s = makeShulkBase();
        s.targetHasCrushed = true;
        CHECK(decideFromGambits(s, cfg).kind == DecisionKind::None);
        s.targetHasCrushed = false;
        s.targetHasDown = true;
        CHECK(decideFromGambits(s, cfg).artIdx == BUSTER);
    }
}

void testSevenDefaultToppleAndDaze() {
    GenericAIState s;
    s.charId = 8; // Seven
    s.selfId = 108;
    s.targetId = 200;
    s.targetAlive = true;
    s.hpRatio = 0.9f;
    s.hasHeldAura = true;
    s.lowestHpAllyId = 108;
    s.lowestHpAllyRatio = 0.9f;

    // Slot 0: Final Cross (forced AoE Topple, needs no Break)
    s.arts[0] = makeArt(0);
    s.arts[0].targetType = kTargetEnemy;
    s.arts[0].isAttack = true;
    s.arts[0].isAoe = true;
    s.arts[0].spProc = kProcDown3Seconds;

    // Slot 1: Air Fang (Break)
    s.arts[1] = makeArt(1);
    s.arts[1].targetType = kTargetEnemy;
    s.arts[1].isAttack = true;
    s.arts[1].stType = kStBreak;

    // Slot 2: Zero Gravity (AoE Daze)
    s.arts[2] = makeArt(2);
    s.arts[2].targetType = kTargetEnemy;
    s.arts[2].isAttack = true;
    s.arts[2].isAoe = true;
    s.arts[2].stType = kStFaint;

    // Slot 3: Hypothetical normal Topple art (requires Break)
    s.arts[3] = makeArt(3);
    s.arts[3].targetType = kTargetEnemy;
    s.arts[3].isAttack = true;
    s.arts[3].stType = kStDown;

    // Standing enemy without Break -> Seven uses Final Cross (forced Topple) instead of Break!
    CHECK(runDefault(s).artIdx == 0);

    // Final Cross on cooldown without Break -> normal Topple art is NOT fired; falls back to Air Fang (RoleBreak).
    s.arts[0].ready = false;
    CHECK(runDefault(s).artIdx == 1);

    // Enemy has Break and Final Cross is on cooldown -> normal Topple art IS fired.
    s.targetHasBreak = true;
    CHECK(runDefault(s).artIdx == 3);
    s.targetHasBreak = false;

    // Toppled or Crushed enemy -> Seven uses Zero Gravity (RoleDaze), not Final Cross.
    s.arts[0].ready = true;
    s.targetHasDown = true;
    CHECK(runDefault(s).artIdx == 2);
    s.targetHasDown = false;
    s.targetHasCrushed = true;
    CHECK(runDefault(s).artIdx == 2);
}

void testShulkMonadoAndPositioning() {
    // Does NOT blindly dump Buster on a healthy normal enemy!
    {
        GenericAIState s = makeShulkBase();
        s.ownerBehindTarget = true;
        s.hasShadowEyeBuff = true;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == BACK_SLASH);
    }

    // Behind target without Shadow Eye buff -> pre-buffs with Shadow Eye!
    {
        GenericAIState s = makeShulkBase();
        s.ownerBehindTarget = true;
        s.hasShadowEyeBuff = false;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == SHADOW_EYE);
    }

    // Mechon without Enchant -> casts Enchant first.
    {
        GenericAIState s = makeShulkBase();
        s.isMechon = true;
        s.hasEnchant = false;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == ENCHANT);
    }

    // Enemy spikes -> casts Monado Purge.
    {
        GenericAIState s = makeShulkBase();
        s.targetHasSpikes = true;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == PURGE);
    }

    // Not behind target & no aggro -> moves behind for Back Slash.
    {
        GenericAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.hasAggro = false;
        s.ownerBehindTarget = false;
        s.ownerBesideTarget = false;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::MoveBehind);
    }

    // MoveBehind skipped when Back Slash is on cooldown; moves beside if Slit Edge / Air Slash ready.
    {
        GenericAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.arts[BACK_SLASH].ready = false;
        s.hasAggro = false;
        s.ownerBehindTarget = false;
        s.ownerBesideTarget = false;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::MoveBeside);
    }

    // Holding aggro -> sheds aggro with Shadow Eye instead of spinning in circles.
    {
        GenericAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.hasAggro = true;
        s.ownerBehindTarget = false;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == SHADOW_EYE);
    }

    // Holding aggro with Shadow Eye on cooldown -> does NOT MoveBehind, uses Break art.
    {
        GenericAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.arts[SHADOW_EYE].ready = false;
        s.hasAggro = true;
        s.ownerBehindTarget = false;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && (d.artIdx == AIR_SLASH || d.artIdx == STREAM_EDGE));
    }

    // Beside target: prefers Slit Edge when no Phys Def Down, Air Slash when Phys Def Down is active.
    {
        GenericAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.hasShadowEyeBuff = true;
        s.ownerBesideTarget = true;
        s.targetHasPhysDefDown = false;
        CHECK(runDefault(s).artIdx == SLIT_EDGE);
        s.targetHasPhysDefDown = true;
        CHECK(runDefault(s).artIdx == AIR_SLASH);
    }
}

void testShulkFindsHisArts() {
    const auto visionOn = [](GenericAIState& s) {
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = s.vision.hasDamage = true;
        s.vision.targetId = 101;
        s.vision.timeLeft = 6.0f;
    };
    const auto check = [](const GenericAIState& s, int art, uint32_t target) {
        const AIDecision d = runDefault(s);
        CHECK_NOTE(d.kind == DecisionKind::UseArt && d.artIdx == art && d.targetId == target,
                   std::to_string(d.artIdx) + " on " + std::to_string(d.targetId) + ", not " + std::to_string(art));
    };
    GenericAIState s = makeShulkBase();
    visionOn(s);
    s.vision.isEther = true;
    check(s, ARMOUR, 0);
    s.vision.targetHasArmour = s.hasArmour = true;
    CHECK(runDefault(s).artIdx != ARMOUR);
    s.vision.targetHasArmour = s.hasArmour = s.vision.hasDamage = false;
    CHECK(runDefault(s).artIdx != ARMOUR);

    s = makeShulkBase();
    visionOn(s);
    s.vision.isPhysical = true;
    check(s, SPEED, 101);
    s.vision.alwaysHits = true;
    check(s, ARMOUR, 0);
    s.vision.hasDamage = false;
    CHECK(runDefault(s).artIdx != ARMOUR && runDefault(s).artIdx != SPEED);

    s = makeShulkBase();
    s.targetHasBuff = true;
    check(s, EATER, s.targetId);

    s = makeShulkBase();
    s.targetHasEnemyAura = true;
    check(s, PURGE, s.targetId);

    s = makeShulkBase();
    s.targetHasBreak = true;
    check(s, CYCLONE, s.targetId);

    s = makeShulkBase();
    s.lowestHpAllyRatio = 0.4f;
    s.arts[LIGHT_HEAL].ready = false;
    check(s, ARMOUR, 0);
    s.hasArmour = true;
    CHECK(runDefault(s).artIdx != ARMOUR);

    s = makeShulkBase();
    s.targetHasBreak = s.targetHasDown = true;
    s.arts[BUSTER].ready = false;
    check(s, SHAKER_EDGE, s.targetId);
}

void testGambitsFindArtsAndCondition2() {
    using namespace monado::gambits;
    const auto pick = [](GenericAIState g, Action action) {
        CharacterConfig cfg{};
        cfg.rules[0] = Rule{true, Condition::Always, action};
        g.selfId = 100;
        g.targetId = 200;
        g.targetAlive = true;
        return decideFromGambits(g, cfg).artIdx;
    };
    GenericAIState shulk;
    for (const DiscArt& art : kShulkArts) shulk.arts[art.idx] = makeDiscArt(art);
    constexpr std::pair<Action, int> kExpected[] = {
        {Action::MonadoShield, SHIELD}, {Action::MonadoSpeed, SPEED}, {Action::MonadoEnchant, ENCHANT}, {Action::MonadoPurge, PURGE},
        {Action::MonadoEater, EATER}, {Action::MonadoArmour, ARMOUR}, {Action::MonadoCyclone, CYCLONE}, {Action::MonadoBuster, BUSTER},
        {Action::RoleHeal, LIGHT_HEAL}, {Action::RoleDaze, SHAKER_EDGE}, {Action::RoleBreak, AIR_SLASH},
        {Action::RoleAggroDown, SHADOW_EYE}, {Action::RoleBackArt, BACK_SLASH}, {Action::RoleSideArt, SLIT_EDGE},
        {Action::RoleDebuff, SLIT_EDGE}, {Action::RoleBattleSoul, BATTLE_SOUL}};
    for (const auto& [action, art] : kExpected) CHECK_NOTE(pick(shulk, action) == art, actionName(action));
    shulk.hasArmour = true;
    CHECK(pick(shulk, Action::MonadoArmour) == -1);

    // Vision in condition2 must still count as answersVision (checks target's Armour, not Shulk's).
    {
        GenericAIState now = shulk; // hasArmour == true
        now.selfId = 100;
        now.targetId = 200;
        now.targetAlive = true;
        now.hpRatio = 0.8f;
        now.vision.active = now.vision.targetIsAlly = now.vision.targetAlive = true;
        now.vision.isEther = true;
        now.vision.hasDamage = true;
        now.vision.targetId = 101;
        now.vision.timeLeft = 6.0f;
        CharacterConfig cfg{};
        cfg.rules[0] = Rule{true, Condition::SelfHpAbove50, Action::MonadoArmour, Condition::VisionEther};
        CHECK(decideFromGambits(now, cfg).artIdx == ARMOUR);
        now.hpRatio = 0.3f;
        CHECK(decideFromGambits(now, cfg).kind == DecisionKind::None);
    }

    // RoleAttackArt does not waste Topple without Break, Daze without Topple, or Back Slash from the front.
    {
        GenericAIState g = makeShulkBase();
        g.arts[STREAM_EDGE].ready = false;
        g.arts[AIR_SLASH].ready = false;
        g.arts[SLIT_EDGE].ready = false;
        g.ownerBehindTarget = false;
        g.hasAggro = false;
        g.targetHasDown = false;
        // Only Back Slash (needs behind) and Shaker Edge (needs topple) are ready attacks.
        CharacterConfig cfg{};
        cfg.rules[0] = Rule{true, Condition::Always, Action::RoleAttackArt};
        CHECK(decideFromGambits(g, cfg).kind == DecisionKind::None);
        // When holding aggro, Back Slash is allowed as fallback so Shulk doesn't stall.
        g.hasAggro = true;
        CHECK(decideFromGambits(g, cfg).artIdx == BACK_SLASH);
    }
}

void testMeliaElementalLoop() {
    // 0 elementals -> summons Bolt first for Ether Up passive buff.
    {
        GenericAIState s = makeMeliaBase();
        s.waitingOrbs = 0;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 0);
    }

    // 2 elementals -> summons Earth into slot 3.
    {
        GenericAIState s = makeMeliaBase();
        s.waitingOrbs = 2;
        s.topWaitingElement = kElemElectric;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 1);
    }

    // 3 elementals -> discharges slot 3.
    {
        GenericAIState s = makeMeliaBase();
        s.waitingOrbs = 3;
        s.topWaitingElement = kElemEarth;
        CHECK(runDefault(s).kind == DecisionKind::UseTalentArt);
    }

    // In Elemental Burst with Earth on top -> discharges immediately for boosted Poison!
    {
        GenericAIState s = makeMeliaBase();
        s.inElementalBurst = true;
        s.waitingOrbs = 2;
        s.topWaitingElement = kElemEarth;
        CHECK(runDefault(s).kind == DecisionKind::UseTalentArt);
    }

    // In Elemental Burst against enemy aura -> strips aura with Mind Blast!
    {
        GenericAIState s = makeMeliaBase();
        s.inElementalBurst = true;
        s.targetHasEnemyAura = true;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == kMeliaIdxMindBlast);
    }

    // In Elemental Burst with all DoT summons on CD -> does NOT summon Bolt; casts Burst End!
    {
        GenericAIState s = makeMeliaBase();
        s.inElementalBurst = true;
        s.waitingOrbs = 1;
        s.topWaitingElement = kElemElectric;
        s.arts[1].ready = s.arts[2].ready = s.arts[3].ready = s.arts[4].ready = false;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == kMeliaIdxBurstEnd);
    }

    // Spear Break combo active -> immediately finishes with Starlight Kick!
    {
        GenericAIState s = makeMeliaBase();
        s.hasCombo = true;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 8);
    }

    // Imminent vision targeting Melia -> casts Reflection!
    {
        GenericAIState s = makeMeliaBase();
        s.vision.active = true;
        s.vision.targetId = s.selfId;
        s.vision.timeLeft = 3.0f;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 9);
    }

    // Healing Gift never fires when only Melia is hurt (other allies healthy).
    {
        GenericAIState s = makeMeliaBase();
        s.hpRatio = 0.60f;
        s.lowestHpAllyId = s.selfId;
        s.lowestHpAllyRatio = 0.40f; // simulated low self/ally
        s.lowestOtherAllyId = 101;
        s.lowestOtherAllyRatio = 0.90f;
        CHECK(runDefault(s).artIdx != kMeliaIdxHealingGift);
    }

    // Swappable talent art: orb rules do NOT fire TalentArt if Elemental Discharge isn't equipped.
    {
        GenericAIState s = makeMeliaBase();
        s.waitingOrbs = 3;
        s.canUseTalentArt = true;
        s.canDischargeElemental = false;
        CHECK(runDefault(s).kind != DecisionKind::UseTalentArt);
    }
}

void testSharlaAndAoeAndRoles() {
    using namespace monado::gambits;

    // Sharla: no debuffed ally -> does NOT spam Cure Bullet; high heat + healthy party -> proactive Cool Off.
    {
        GenericAIState s;
        s.charId = 5;
        s.selfId = 105;
        s.targetId = 200;
        s.targetAlive = true;
        s.hpRatio = 0.9f;
        s.lowestHpAllyId = 101;
        s.lowestHpAllyRatio = 0.85f;
        s.tp = 75.0f;
        s.canUseTalentArt = true;
        s.talentTargetType = kTargetSelf;
        s.arts[0] = makeArt(0); // Cure Bullet
        s.arts[0].stType = kStCureDebuffs;
        s.arts[0].targetType = kTargetAlly;
        s.arts[1] = makeArt(1); // Shield Bullet
        s.arts[1].stType = kStBarrier;
        s.arts[1].targetType = kTargetAlly;
        s.arts[2] = makeArt(2); // Heal Round (AoE)
        s.arts[2].stType = kStHeal;
        s.arts[2].isAoe = true;
        s.arts[2].targetType = kTargetSelf;

        // High heat + healthy party -> Cool Off (not Cure Bullet!)
        CHECK(runDefault(s).kind == DecisionKind::UseTalentArt);

        // Vision -> Shield Bullet on vision target!
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = true;
        s.vision.targetId = 102;
        s.vision.timeLeft = 5.0f;
        AIDecision d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 1 && d.targetId == 102);

        // Multiple allies low HP -> AoE Heal (Heal Round)
        s.vision.active = false;
        s.nearbyLowHpAllyCount = 2;
        s.lowestHpAllyRatio = 0.60f;
        CHECK(runDefault(s).artIdx == 2);

        // Debuffed ally -> Cure Bullet targets that ally
        s.nearbyLowHpAllyCount = 0;
        s.lowestHpAllyRatio = 0.90f;
        s.tp = 20.0f;
        s.debuffedAllyId = 103;
        d = runDefault(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 0 && d.targetId == 103);
    }

    // AoE Attack AND RoleAttackArt both skip AoE arts when a sleeping enemy is nearby (full Reyn default list!).
    {
        GenericAIState s;
        s.charId = 2;
        s.selfId = 102;
        s.targetId = 200;
        s.targetAlive = true;
        s.hasAggro = true;
        s.nearbyEnemyCount = 3;
        s.sleepingEnemyNearby = true;
        s.arts[0] = makeArt(0);
        s.arts[0].isAttack = true;
        s.arts[0].isAoe = true;
        s.arts[0].targetType = kTargetEnemy;
        CHECK(runDefault(s).kind == DecisionKind::None);
        s.sleepingEnemyNearby = false;
        CHECK(runDefault(s).artIdx == 0);
    }

    // Armour-countered Talent/Physical visions are no longer uncountered; HoldMonado also blocks ArtSlot Monado arts.
    {
        GenericAIState s = makeShulkBase();
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = s.vision.isTalentArt = true;
        s.vision.targetId = 101;
        s.vision.artLevel = 8;
        s.vision.timeLeft = 5.0f;
        s.vision.targetHasArmour = true;
        CHECK(!evaluateGambitCondition(s, Condition::VisionUncountered));

        CharacterConfig cfg{};
        cfg.rules[0] = Rule{true, Condition::Always, Action::HoldMonado};
        cfg.rules[1] = Rule{true, Condition::Always, Action::ArtSlot0};
        GenericAIState g = makeShulkBase();
        g.arts[0] = makeArt(9, true); // Monado art in slot 0
        g.arts[0].targetType = kTargetSelf;
        CHECK(decideFromGambits(g, cfg).kind == DecisionKind::None);
    }

    // Low-HP RoleAura skips aggro-shedding aura (Heat Haze kStMinHate).
    {
        GenericAIState s;
        s.charId = 4;
        s.selfId = 104;
        s.targetId = 200;
        s.targetAlive = true;
        s.hpRatio = 0.35f;
        s.arts[0] = makeArt(0);
        s.arts[0].isHeldAura = true;
        s.arts[0].stType = kStMinHate;
        s.arts[0].targetType = kTargetSelf;
        CharacterConfig cfg{};
        cfg.rules[0] = Rule{true, Condition::SelfHpBelow50, Action::RoleAura};
        CHECK(decideFromGambits(s, cfg).kind == DecisionKind::None);
    }
}

void testGambitEngineAndSerialization() {
    using namespace monado::gambits;

    // Every playable character (1..8) has a non-empty default gambit list.
    for (uint16_t ch = 1; ch <= 8; ++ch) {
        CharacterConfig def = makeDefaultForChar(ch);
        CHECK_NOTE(def.rules[0].enabled && def.rules[0].action != Action::None, std::to_string(ch));
    }

    // Permanent read-only Default slot (0) + 8 editable loadouts (1..8).
    reset();
    CHECK(getActiveLoadoutSlot(1) == kDefaultSlot);
    CHECK(isReadOnlySlot(kDefaultSlot));
    CHECK(!isReadOnlySlot(1));
    CHECK(!isReadOnlySlot(8));

    // Writes to read-only slot 0 are ignored!
    CharacterConfig blank{};
    setCharacter(1, blank);
    setLoadout(1, kDefaultSlot, blank);
    applyPreset(1, Preset::ClearAll);
    CHECK(getCharacter(1) == makeDefaultForChar(1));
    CHECK(getLoadout(1, kDefaultSlot) == makeDefaultForChar(1));

    // Editable slot 8 works and persists through JSON roundtrip (untouched slots serialize as null).
    setActiveLoadoutSlot(1, 8);
    CHECK(getActiveLoadoutSlot(1) == 8);
    applyPreset(1, Preset::TankAggro);
    CHECK(getCharacter(1) == makePreset(Preset::TankAggro, 1));
    resetCharacterToDefault(1);
    CHECK(getCharacter(1) == makeDefaultForChar(1));

    ActiveState orig = makeDefaultState();
    orig[1].activeSlot = 8;
    orig[1].slots[7] = makePreset(Preset::TankAggro, 1); // slot 8 -> index 7
    orig[7].activeSlot = 1;
    orig[7].slots[0] = makePreset(Preset::ClearAll, 7);  // slot 1 -> index 0
    CHECK(!isEmpty(orig));

    std::string json = writeGambitsJson(orig);
    CHECK(json.find("null") != std::string::npos); // untouched slots stay null
    ActiveState parsed{};
    CHECK(parseGambitsJson(json, parsed));
    CHECK(parsed[1] == orig[1]);
    CHECK(parsed[7] == orig[7]);
    CHECK(parsed[4] == makeDefaultState()[4]);

    // 3-element vs 4-element rule roundtrip (condition2 omitted when Always) + interior gaps.
    {
        CharacterConfig cfg{};
        cfg.rules[0] = Rule{true, Condition::Always, Action::RoleHeal};
        cfg.rules[1] = Rule{false, Condition::Always, Action::None};
        cfg.rules[2] = Rule{true, Condition::BehindTarget, Action::RoleBackArt, Condition::NotHoldingAggro};
        const std::string cfgJson = writeConfigJson(cfg);
        CharacterConfig decoded{};
        CHECK(parseConfigJson(cfgJson, decoded));
        CHECK(decoded == cfg);
        CHECK(decoded.rules[0].condition2 == Condition::Always);
        CHECK(decoded.rules[2].condition2 == Condition::NotHoldingAggro);
    }

    // Character filtering.
    CHECK(isActionValidForChar(1, Action::MonadoShield));
    CHECK(isActionValidForChar(1, Action::HoldMonado));
    CHECK(!isActionValidForChar(7, Action::MonadoShield));
    CHECK(isActionValidForChar(7, Action::RoleSummonDot));
    CHECK(!isActionValidForChar(1, Action::RoleSummonDot));
    CHECK(isConditionValidForChar(7, Condition::TopOrbIsDot));
    CHECK(!isConditionValidForChar(1, Condition::TopOrbIsDot));
    CHECK(isConditionValidForChar(1, Condition::VisionUncountered));
    CHECK(!isConditionValidForChar(7, Condition::VisionUncountered));

    // Negative parser tests: malformed/truncated JSON fails cleanly; out-of-range slots/enums don't crash.
    {
        ActiveState bad{};
        CHECK(!parseGambitsJson("{", bad));
        CHECK(!parseGambitsJson("{\"1\":{\"a\":", bad));
        CHECK(!parseGambitsJson("{\"1\":{\"s\":[[[1,0]]]}}", bad));
        CharacterConfig c{};
        CHECK(!parseConfigJson("[", c));
        CHECK(parseConfigJson("[[1,999,999]]", c));
        CHECK(!c.rules[0].enabled && c.rules[0].action == Action::None);
        ActiveState bounded{};
        CHECK(parseGambitsJson("{\"1\":{\"a\":99,\"s\":[null,null,null,null,null,null,null,null,null]}}", bounded));
        CHECK(bounded[1].activeSlot == kDefaultSlot);
    }
}

} // namespace

int main() {
    testShulkVisions();
    testSevenDefaultToppleAndDaze();
    testShulkMonadoAndPositioning();
    testShulkFindsHisArts();
    testGambitsFindArtsAndCondition2();
    testMeliaElementalLoop();
    testSharlaAndAoeAndRoles();
    testGambitEngineAndSerialization();
    return test::finish("improved_party_ai");
}
