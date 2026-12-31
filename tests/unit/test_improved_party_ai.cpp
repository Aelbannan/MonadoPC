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

ShulkAIState makeShulkBase() {
    ShulkAIState s;
    s.selfId = 100;
    s.targetId = 200;
    s.targetAlive = true;
    s.hpRatio = 0.9f;
    s.tp = 100.0f;
    s.lowestHpAllyId = 101;
    s.lowestHpAllyRatio = 0.9f;

    // Normal arts (0..7)
    s.arts[0] = makeArt(0); // Back Slash
    s.arts[0].spCond = kCondBack;
    s.arts[0].spProc = kProcPower;

    s.arts[1] = makeArt(1); // Slit Edge
    s.arts[1].spCond = kCondSide;
    s.arts[1].spProc = kProcStatus;
    s.arts[1].spVal1 = kStPhysResistDown;

    s.arts[2] = makeArt(2); // Air Slash
    s.arts[2].spCond = kCondSide;
    s.arts[2].stType = kStBreak;

    s.arts[3] = makeArt(3); // Stream Edge
    s.arts[3].stType = kStBreak;

    s.arts[4] = makeArt(4); // Shaker Edge
    s.arts[4].spCond = kCondTargetDown;
    s.arts[4].spProc = kProcFaint;

    s.arts[5] = makeArt(5); // Light Heal
    s.arts[5].stType = kStHeal;
    s.arts[5].targetType = kTargetAlly;

    s.arts[6] = makeArt(6); // Shadow Eye
    s.arts[6].stType = kStHateCut;
    s.arts[6].targetType = kTargetSelf;

    s.arts[7] = makeArt(7); // Battle Soul
    s.arts[7].stType = kStHpToTp;
    s.arts[7].targetType = kTargetSelf;

    // Monado arts (8..15)
    s.arts[8] = makeArt(8, true); // Buster
    s.arts[9] = makeArt(9, true); // Enchant
    s.arts[9].stType = kStPierceArmour;
    s.arts[10] = makeArt(10, true); // Shield
    s.arts[10].stType = kStArtsGuard;
    s.arts[10].artLevel = 5;
    s.arts[11] = makeArt(11, true); // Speed
    s.arts[11].stType = kStEvade;
    s.arts[11].targetType = kTargetAlly;
    s.arts[12] = makeArt(12, true); // Purge
    s.arts[12].stType = kStAuraSeal;
    s.arts[13] = makeArt(13, true); // Eater
    s.arts[13].stType = kStRemoveBuffs;
    s.arts[14] = makeArt(14, true); // Armour
    s.arts[14].stType = kStBarrier;
    s.arts[15] = makeArt(15, true); // Cyclone
    s.arts[15].stType = kStDown;

    return s;
}

MeliaAIState makeMeliaBase() {
    MeliaAIState s;
    s.selfId = 107;
    s.targetId = 200;
    s.targetAlive = true;
    s.hpRatio = 0.9f;
    s.canDischarge = true;
    s.lowestOtherAllyId = 101;
    s.lowestOtherAllyRatio = 0.9f;

    s.arts[0] = makeArt(0); // Summon Bolt
    s.arts[0].isAura = true;
    s.arts[0].element = kElemElectric;

    s.arts[1] = makeArt(1); // Summon Earth
    s.arts[1].isAura = true;
    s.arts[1].element = kElemEarth;

    s.arts[2] = makeArt(2); // Summon Ice
    s.arts[2].isAura = true;
    s.arts[2].element = kElemIce;

    s.arts[3] = makeArt(3); // Summon Flare
    s.arts[3].isAura = true;
    s.arts[3].element = kElemFire;

    s.arts[4] = makeArt(kMeliaIdxSummonCopy); // Summon Copy
    s.arts[5] = makeArt(7); // Spear Break
    s.arts[5].spProc = kProcStartCombo;

    s.arts[6] = makeArt(8); // Starlight Kick
    s.arts[6].spCond = kCondCombo;
    s.arts[6].spProc = kProcDown;

    s.arts[7] = makeArt(9); // Reflection
    s.arts[7].stType = kStReflect;
    s.arts[7].targetType = kTargetSelf;

    s.arts[8] = makeArt(kMeliaIdxMindBlast); // Mind Blast
    s.arts[8].stType = kStRemoveEnemyAuras;

    s.arts[9] = makeArt(kMeliaIdxBurstEnd); // Burst End
    s.arts[9].stType = kStEtherResistDown;

    s.arts[10] = makeArt(kMeliaIdxHealingGift); // Healing Gift
    s.arts[10].stType = kStGiveHp;
    s.arts[10].targetType = kTargetAlly;

    return s;
}

void testShulkVisions() {
    // White vision -> Monado Shield when Shield level >= vision art level.
    {
        ShulkAIState s = makeShulkBase();
        s.vision.active = true;
        s.vision.targetIsAlly = true;
        s.vision.targetAlive = true;
        s.vision.targetId = 101;
        s.vision.isTalentArt = true;
        s.vision.artLevel = 5;
        s.vision.timeLeft = 6.0f;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 10);
    }

    // White vision too high level for Shield -> falls back to Monado Armour.
    {
        ShulkAIState s = makeShulkBase();
        s.vision.active = true;
        s.vision.targetIsAlly = true;
        s.vision.targetAlive = true;
        s.vision.targetId = 101;
        s.vision.isTalentArt = true;
        s.vision.artLevel = 8;
        s.vision.timeLeft = 6.0f;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 14);
    }

    // Red (physical) vision -> Monado Speed on vision target.
    {
        ShulkAIState s = makeShulkBase();
        s.vision.active = true;
        s.vision.targetIsAlly = true;
        s.vision.targetAlive = true;
        s.vision.targetId = 102;
        s.vision.isPhysical = true;
        s.vision.timeLeft = 5.0f;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 11 && d.targetId == 102);
    }

    // Low TP during vision -> Battle Soul to build gauge for the counter!
    {
        ShulkAIState s = makeShulkBase();
        s.tp = 50.0f;
        for (int i = 8; i < 16; i++) {
            s.arts[i].ready = false;
            s.arts[i].readyIfTp = true;
        }
        s.vision.active = true;
        s.vision.targetIsAlly = true;
        s.vision.targetAlive = true;
        s.vision.targetId = 101;
        s.vision.isTalentArt = true;
        s.vision.artLevel = 4;
        s.vision.timeLeft = 7.0f;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 7);
    }
}

void testShulkMonadoAndPositioning() {
    // Does NOT blindly dump Buster on a healthy normal enemy!
    {
        ShulkAIState s = makeShulkBase();
        s.ownerBehindTarget = true;
        s.hasShadowEyeBuff = true;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 0); // Back Slash, NOT Buster (8)
    }

    // Mechon without Enchant -> casts Enchant first.
    {
        ShulkAIState s = makeShulkBase();
        s.isMechon = true;
        s.hasEnchant = false;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 9);
    }

    // Enemy spikes -> casts Monado Purge.
    {
        ShulkAIState s = makeShulkBase();
        s.targetHasSpikes = true;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 12);
    }

    // Not behind target & no aggro -> moves behind for Back Slash.
    {
        ShulkAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.hasAggro = false;
        s.ownerBehindTarget = false;
        s.ownerBesideTarget = false;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::MoveBehind);
    }

    // Holding aggro -> sheds aggro with Shadow Eye instead of spinning in circles.
    {
        ShulkAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.hasAggro = true;
        s.ownerBehindTarget = false;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 6); // Shadow Eye
    }

    // Holding aggro with Shadow Eye on cooldown -> does NOT MoveBehind (no infinite spin), uses Break/fallback art.
    {
        ShulkAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.arts[6].ready = false; // Shadow Eye on CD
        s.hasAggro = true;
        s.ownerBehindTarget = false;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 3); // Stream Edge
    }
}

void testMeliaElementalLoop() {
    // 0 elementals -> summons Bolt first for Ether Up passive buff.
    {
        MeliaAIState s = makeMeliaBase();
        s.waitingCount = 0;
        AIDecision d = decideMelia(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 0); // Summon Bolt
    }

    // 2 elementals (buff slots filled) -> summons Earth (strongest DoT) into slot 3.
    {
        MeliaAIState s = makeMeliaBase();
        s.waitingCount = 2;
        s.slotElement = {kElemElectric, kElemElectric, kElemNone};
        s.topWaitingElement = kElemElectric;
        AIDecision d = decideMelia(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 1); // Summon Earth
    }

    // 3 elementals -> discharges slot 3 (keeps slots 0 & 1 buffs active!).
    {
        MeliaAIState s = makeMeliaBase();
        s.waitingCount = 3;
        s.slotElement = {kElemElectric, kElemElectric, kElemEarth};
        s.topWaitingElement = kElemEarth;
        AIDecision d = decideMelia(s);
        CHECK(d.kind == DecisionKind::UseTalentArt);
    }

    // In Elemental Burst with Earth on top -> discharges immediately for boosted Poison!
    {
        MeliaAIState s = makeMeliaBase();
        s.inElementalBurst = true;
        s.waitingCount = 2;
        s.topWaitingElement = kElemEarth;
        AIDecision d = decideMelia(s);
        CHECK(d.kind == DecisionKind::UseTalentArt);
    }

    // In Elemental Burst against enemy aura -> strips aura with Mind Blast!
    {
        MeliaAIState s = makeMeliaBase();
        s.inElementalBurst = true;
        s.targetHasEnemyAura = true;
        AIDecision d = decideMelia(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == kMeliaIdxMindBlast);
    }

    // Spear Break combo active -> immediately finishes with Starlight Kick!
    {
        MeliaAIState s = makeMeliaBase();
        s.hasCombo = true;
        AIDecision d = decideMelia(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 8); // Starlight Kick
    }

    // Imminent vision targeting Melia -> casts Reflection!
    {
        MeliaAIState s = makeMeliaBase();
        s.vision.active = true;
        s.vision.targetId = s.selfId;
        s.vision.timeLeft = 3.0f;
        AIDecision d = decideMelia(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 9); // Reflection
    }
}

void testGambitEngineAndSerialization() {
    using namespace monado::gambits;

    // Every playable character (1..8) has a non-empty default gambit list.
    for (uint16_t ch = 1; ch <= 8; ++ch) {
        CharacterConfig def = makeDefaultForChar(ch);
        CHECK_NOTE(def.rules[0].enabled && def.rules[0].action != Action::None, std::to_string(ch));
    }

    // SmartShulk preset counters White Vision with Monado Shield.
    {
        CharacterConfig cfg = makePreset(Preset::SmartShulk, 1);
        CHECK(cfg.mode == Mode::Custom);
        GenericAIState g;
        g.charId = 1;
        g.selfId = 100;
        g.targetId = 200;
        g.targetAlive = true;
        g.tp = 100.0f;
        g.vision.active = true;
        g.vision.targetIsAlly = true;
        g.vision.targetAlive = true;
        g.vision.targetId = 101;
        g.vision.isTalentArt = true;
        g.vision.timeLeft = 6.0f;
        g.arts[10] = makeArt(10, true);
        g.arts[10].stType = kStArtsGuard;

        AIDecision d = decideFromGambits(g, cfg);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 10);
    }

    // Smart Role actions work regardless of which palette slot the art is equipped in!
    {
        CharacterConfig cfg = makeDefaultForChar(2); // Reyn: EnemyHasBreak -> RoleTopple
        cfg.mode = Mode::Custom;
        GenericAIState g;
        g.charId = 2;
        g.selfId = 102;
        g.targetId = 200;
        g.targetAlive = true;
        g.hasAggro = true;
        g.targetHasBreak = true;
        // Put Wild Down (Topple) in slot 6 (not slot 0 or 1!)
        g.arts[6] = makeArt(4);
        g.arts[6].stType = kStDown;

        AIDecision d = decideFromGambits(g, cfg);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 4);
    }

    // Melia default gambit: Orbs == 3 -> TalentArt (Discharge); Orbs == 2 -> RoleSummonDot (Earth).
    {
        CharacterConfig cfg = makeDefaultForChar(7);
        cfg.mode = Mode::Custom;
        GenericAIState g;
        g.charId = 7;
        g.selfId = 107;
        g.targetId = 200;
        g.targetAlive = true;
        g.waitingOrbs = 3;
        g.canUseTalentArt = true;
        CHECK(decideFromGambits(g, cfg).kind == DecisionKind::UseTalentArt);

        g.waitingOrbs = 2;
        g.arts[5] = makeArt(1); // Summon Earth in slot 5
        g.arts[5].isAura = true;
        g.arts[5].element = kElemEarth;
        AIDecision d = decideFromGambits(g, cfg);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 1);
    }

    // Character filtering: Monado arts only valid for Shulk (1); orb conditions/summons only for Melia (7).
    CHECK(isActionValidForChar(1, Action::MonadoShield));
    CHECK(!isActionValidForChar(7, Action::MonadoShield));
    CHECK(isActionValidForChar(7, Action::RoleSummonDot));
    CHECK(!isActionValidForChar(1, Action::RoleSummonDot));
    CHECK(isConditionValidForChar(7, Condition::OrbsThree));
    CHECK(!isConditionValidForChar(1, Condition::OrbsThree));

    // 8 loadout slots + resetCharacterToDefault + JSON round-trip.
    reset();
    CHECK(getActiveLoadoutSlot(1) == 0);
    setActiveLoadoutSlot(1, 7);
    CHECK(getActiveLoadoutSlot(1) == 7);
    applyPreset(1, Preset::TankAggro);
    CHECK(getCharacter(1).mode == Mode::Custom);
    resetCharacterToDefault(1);
    CHECK(getCharacter(1) == makeDefaultForChar(1));

    ActiveState orig = makeDefaultState();
    orig[1].activeSlot = 1;
    orig[1].slots[1] = makePreset(Preset::SmartShulk, 1);
    orig[7].slots[0] = makePreset(Preset::DotMelia, 7);
    orig[2].slots[0].mode = Mode::Vanilla;
    CHECK(!isEmpty(orig));

    std::string json = writeGambitsJson(orig);
    ActiveState parsed{};
    CHECK(parseGambitsJson(json, parsed));
    CHECK(parsed[1] == orig[1]);
    CHECK(parsed[7] == orig[7]);
    CHECK(parsed[2] == orig[2]);
    CHECK(parsed[4] == makeDefaultState()[4]);

    // Council regressions:
    // 1. Pinned persisted enum ordinals.
    CHECK(static_cast<int>(Condition::Always) == 0);
    CHECK(static_cast<int>(Condition::VisionTalent) == 11);
    CHECK(static_cast<int>(Action::RoleHeal) == 10);
    CHECK(static_cast<int>(Action::ArtSlot0) == 40);
    CHECK(static_cast<int>(Action::MonadoShield) == 60);
    CHECK(!isValidCondition(static_cast<Condition>(5)));
    CHECK(!isValidAction(static_cast<Action>(5)));

    // 2. Interior blank rule slots survive JSON round-trip without shifting later rules.
    {
        CharacterConfig gapped{};
        gapped.mode = Mode::Custom;
        gapped.rules[0] = Rule{true, Condition::Always, Action::RoleHeal};
        gapped.rules[1] = Rule{false, Condition::Always, Action::None}; // interior gap
        gapped.rules[2] = Rule{true, Condition::BehindTarget, Action::RoleBackArt};
        CharacterConfig decoded{};
        CHECK(parseConfigJson(writeConfigJson(gapped), decoded));
        CHECK(decoded == gapped);
        CHECK(decoded.rules[2].action == Action::RoleBackArt);
    }

    // 3. ARTS_TARGET_OTHER_ALLIES (11) targets lowestOtherAllyId (never enemy) with takesTarget=false.
    {
        CharacterConfig cfg{};
        cfg.mode = Mode::Custom;
        cfg.rules[0] = Rule{true, Condition::AllyHpBelow50, Action::RoleHeal};
        GenericAIState g;
        g.charId = 7;
        g.selfId = 107;
        g.targetId = 200;
        g.targetAlive = true;
        g.lowestHpAllyId = 101;
        g.lowestHpAllyRatio = 0.30f;
        g.lowestOtherAllyId = 101;
        g.lowestOtherAllyRatio = 0.30f;
        g.arts[0] = makeArt(kMeliaIdxHealingGift);
        g.arts[0].stType = kStGiveHp;
        g.arts[0].targetType = kTargetOtherAllies;
        AIDecision d = decideFromGambits(g, cfg);
        CHECK(d.kind == DecisionKind::UseArt && d.targetId == 101 && !d.takesTarget);
    }

    // 4. RoleAura skipped when hasHeldAura is true; MonadoEnchant skipped when hasEnchant is true.
    {
        CharacterConfig cfg{};
        cfg.mode = Mode::Custom;
        cfg.rules[0] = Rule{true, Condition::Always, Action::RoleAura};
        cfg.rules[1] = Rule{true, Condition::EnemyIsMechon, Action::MonadoEnchant};
        cfg.rules[2] = Rule{true, Condition::Always, Action::RoleAttackArt};
        GenericAIState g;
        g.charId = 1;
        g.selfId = 100;
        g.targetId = 200;
        g.targetAlive = true;
        g.hasHeldAura = true;
        g.hasEnchant = true;
        g.isMechon = true;
        g.arts[0] = makeArt(0);
        g.arts[0].isHeldAura = true;
        g.arts[1] = makeArt(1);
        g.arts[1].isAttack = true;
        g.arts[9] = makeArt(9, true);
        g.arts[9].stType = kStPierceArmour;
        AIDecision d = decideFromGambits(g, cfg);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 1);
    }

    // 5. RoleTopple skips Starlight Kick when hasCombo is false; RoleBattleSoul respects HP/aggro;
    //    self-target TalentArt passes targetId=0 & takesTarget=false; rejected rule falls through.
    {
        CharacterConfig cfg{};
        cfg.mode = Mode::Custom;
        cfg.rules[0] = Rule{true, Condition::EnemyHasBreak, Action::RoleTopple};
        cfg.rules[1] = Rule{true, Condition::TpBelow50, Action::RoleBattleSoul};
        cfg.rules[2] = Rule{true, Condition::Always, Action::TalentArt};
        GenericAIState g;
        g.charId = 5;
        g.selfId = 105;
        g.targetId = 200;
        g.targetAlive = true;
        g.targetHasBreak = true;
        g.hasCombo = false;
        g.hpRatio = 0.40f; // too low for Battle Soul
        g.tp = 20.0f;
        g.canUseTalentArt = true;
        g.talentTargetType = kTargetSelf;
        g.arts[0] = makeArt(8); // Starlight Kick (needs combo)
        g.arts[0].spCond = kCondCombo;
        g.arts[0].spProc = kProcDown;
        g.arts[1] = makeArt(7); // Battle Soul
        g.arts[1].stType = kStHpToTp;
        AIDecision d = decideFromGambits(g, cfg);
        CHECK(d.kind == DecisionKind::UseTalentArt && d.targetId == 0 && !d.takesTarget);
    }
}

} // namespace

int main() {
    testShulkVisions();
    testShulkMonadoAndPositioning();
    testMeliaElementalLoop();
    testGambitEngineAndSerialization();
    return test::finish("improved_party_ai");
}
