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

    // The rows of Shulk's arts in pc_arts on the disc, not what one would expect of them: tests/scenarios/gambits.py checks
    // them. The arts with the wrong status here once hid that the AI never found them.
    for (const DiscArt& art : kShulkArts) s.arts[art.idx] = makeDiscArt(art);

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
    s.arts[6].spProc = 13; // on the disc: topples for 3 seconds without Break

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
        s.vision.hasDamage = true;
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
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == BATTLE_SOUL);
    }
}

void testShulkMonadoAndPositioning() {
    // Does NOT blindly dump Buster on a healthy normal enemy!
    {
        ShulkAIState s = makeShulkBase();
        s.ownerBehindTarget = true;
        s.hasShadowEyeBuff = true;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == BACK_SLASH); // NOT Buster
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
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == SHADOW_EYE);
    }

    // Holding aggro with Shadow Eye on cooldown -> does NOT MoveBehind (no infinite spin), uses Break/fallback art.
    {
        ShulkAIState s = makeShulkBase();
        s.tp = 0.0f;
        for (int i = 8; i < 16; i++) s.arts[i].ready = false;
        s.arts[SHADOW_EYE].ready = false; // on CD
        s.hasAggro = true;
        s.ownerBehindTarget = false;
        AIDecision d = decideShulk(s);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == STREAM_EDGE);
    }
}

// Every art with a use of its own is found and chosen
void testShulkFindsHisArts() {
    const auto visionOn = [](ShulkAIState& s) {
        s.vision.active = s.vision.targetIsAlly = s.vision.targetAlive = s.vision.hasDamage = true;
        s.vision.targetId = 101;
        s.vision.timeLeft = 6.0f;
    };
    const auto check = [](const ShulkAIState& s, int art, uint32_t target) {
        const AIDecision d = decideShulk(s);
        CHECK_NOTE(d.kind == DecisionKind::UseArt && d.artIdx == art && d.targetId == target,
                   std::to_string(d.artIdx) + " on " + std::to_string(d.targetId) + ", not " + std::to_string(art));
    };
    ShulkAIState s = makeShulkBase();
    visionOn(s);
    s.vision.isEther = true;
    check(s, ARMOUR, 0); // for all around him
    s.vision.targetHasArmour = s.hasArmour = true;
    CHECK(decideShulk(s).artIdx != ARMOUR);
    s.vision.targetHasArmour = s.hasArmour = s.vision.hasDamage = false; // only a status
    CHECK(decideShulk(s).artIdx != ARMOUR);

    s = makeShulkBase();
    visionOn(s);
    s.vision.isPhysical = true;
    check(s, SPEED, 101);
    s.vision.alwaysHits = true; // nobody can evade it
    check(s, ARMOUR, 0);
    s.vision.hasDamage = false;
    CHECK(decideShulk(s).artIdx != ARMOUR && decideShulk(s).artIdx != SPEED);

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
    s.hasArmour = true; // not again while it lasts
    CHECK(decideShulk(s).artIdx != ARMOUR);

    s = makeShulkBase();
    s.targetHasBreak = s.targetHasDown = true;
    s.arts[BUSTER].ready = false;
    check(s, SHAKER_EDGE, s.targetId);
}

void testGambitsFindArts() {
    using namespace monado::gambits;
    const auto pick = [](GenericAIState g, Action action) {
        CharacterConfig cfg{};
        cfg.mode = Mode::Custom;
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

    const auto pickOne = [&](const DiscArt& art, Action action, auto change) {
        GenericAIState g;
        g.arts[0] = makeDiscArt(art);
        change(g);
        return pick(g, action) == art.idx;
    };
    const auto nothing = [](GenericAIState&) {};
    constexpr DiscArt kStarlightKick{12, 1, 4, 13, 3, 0x0}, kHeatHaze{10, 2, 0, 0, 0, 0x101}, kThunder{13, 1, 0, 0, 0, 0x103},
        kMagStorm{9, 1, 9, 8, 2, 0x0};
    CHECK(!pickOne(kStarlightKick, Action::RoleTopple, nothing));
    CHECK(pickOne(kStarlightKick, Action::RoleTopple, [](GenericAIState& g) { g.hasCombo = true; }));
    CHECK(pickOne(kHeatHaze, Action::RoleAggroDown, nothing));
    for (const bool hasAura : {false, true}) { // an aura is not used while another one lasts
        CHECK(pickOne(kHeatHaze, Action::RoleAggroDown, [&](GenericAIState& g) {
            g.arts[0].isHeldAura = true;
            g.hasHeldAura = hasAura;
        }) != hasAura);
    }
    CHECK(!pickOne(kThunder, Action::RoleDaze, nothing));
    CHECK(pickOne(kThunder, Action::RoleDaze, [](GenericAIState& g) { g.hasHeldAura = true; }));
    CHECK(!pickOne(kMagStorm, Action::RoleDaze, nothing));
    CHECK(pickOne(kMagStorm, Action::RoleDaze, [](GenericAIState& g) { g.isMechon = true; }));

    // A blue vision needs no answer once its target has Monado Armour or the barrier of Shield Bullet
    GenericAIState g;
    g.vision.active = g.vision.targetIsAlly = g.vision.targetAlive = g.vision.isEther = true;
    g.vision.timeLeft = 6.0f;
    CHECK(evaluateGambitCondition(g, Condition::VisionEther));
    g.vision.targetHasArmour = true;
    CHECK(!evaluateGambitCondition(g, Condition::VisionEther));
    g.vision.targetHasArmour = false;
    g.vision.targetHasBarrier = true;
    CHECK(!evaluateGambitCondition(g, Condition::VisionEther));

    // Against a vision it counts whether its target has Armour, not whether Shulk has
    const auto answer = [&](Condition condition, Action action, bool hasDamage, bool alwaysHits) {
        GenericAIState now = shulk; // has Armour
        now.selfId = 100;
        now.targetId = 200;
        now.targetAlive = true;
        now.vision.active = now.vision.targetIsAlly = now.vision.targetAlive = true;
        now.vision.targetId = 101;
        now.vision.timeLeft = 6.0f;
        now.vision.isEther = condition == Condition::VisionEther;
        now.vision.isPhysical = !now.vision.isEther;
        now.vision.hasDamage = hasDamage;
        now.vision.alwaysHits = alwaysHits;
        CharacterConfig cfg{};
        cfg.mode = Mode::Custom;
        cfg.rules[0] = Rule{true, condition, action};
        return decideFromGambits(now, cfg).artIdx;
    };
    CHECK(answer(Condition::VisionEther, Action::MonadoArmour, true, false) == ARMOUR);
    CHECK(answer(Condition::VisionEther, Action::MonadoArmour, false, false) == -1);
    CHECK(answer(Condition::VisionPhysical, Action::MonadoSpeed, true, false) == SPEED);
    CHECK(answer(Condition::VisionPhysical, Action::MonadoSpeed, true, true) == -1);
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
    testShulkFindsHisArts();
    testGambitsFindArts();
    testMeliaElementalLoop();
    testGambitEngineAndSerialization();
    return test::finish("improved_party_ai");
}
