// Pure C++ unit tests for Enhanced-mode battle bug fixes.

#include "kyoshin/cf/EnhancedBattleFixes.hpp"
#include "test_support.hpp"

#include <cmath>
#include <string>

namespace {

using namespace cf::enhanced_battle;

bool isNear(f32 a, f32 b, f32 eps = 0.001f) { return std::abs(a - b) <= eps; }

void testLastStandInVision() {
    // During a vision, Enhanced suppresses the +50 Party Gauge gain; Vanilla still grants it.
    CHECK(shouldGrantLastStandPartyGauge(/*inVision=*/true, /*enhanced=*/false));
    CHECK(!shouldGrantLastStandPartyGauge(/*inVision=*/true, /*enhanced=*/true));

    // Outside a vision, both modes grant it.
    CHECK(shouldGrantLastStandPartyGauge(/*inVision=*/false, /*enhanced=*/false));
    CHECK(shouldGrantLastStandPartyGauge(/*inVision=*/false, /*enhanced=*/true));
}

void testMonadoVsPeopleEther() {
    // Monado I ether attack against people (family 0xa): blocked in Enhanced even when target can't react.
    CHECK(!isMonadoEtherBlockedAgainstPeople(false, kFamilyPeople, true, false, /*enhanced=*/false));
    CHECK(isMonadoEtherBlockedAgainstPeople(false, kFamilyPeople, true, false, /*enhanced=*/true));

    // Monado II / True Monado (pierces all armour) can hurt people.
    CHECK(!isMonadoEtherBlockedAgainstPeople(false, kFamilyPeople, true, true, /*enhanced=*/true));

    // Non-Monado weapons (don't pierce armour) are unaffected.
    CHECK(!isMonadoEtherBlockedAgainstPeople(false, kFamilyPeople, false, false, /*enhanced=*/true));

    // Physical attacks are handled by the separate physical armour path.
    CHECK(!isMonadoEtherBlockedAgainstPeople(true, kFamilyPeople, true, false, /*enhanced=*/true));

    // Faced Mechon (family 2) and regular Mechon (family 1) must remain hittable by ether when toppled/dazed.
    CHECK(!isMonadoEtherBlockedAgainstPeople(false, 2, true, false, /*enhanced=*/true));
    CHECK(!isMonadoEtherBlockedAgainstPeople(false, 1, true, false, /*enhanced=*/true));
    CHECK(!isMonadoEtherBlockedAgainstPeople(false, 0, true, false, /*enhanced=*/true));

    // Companion dodge guard: toppled/dazed/sleeping targets must not play ACTION_DODGE on block in Enhanced.
    CHECK(canPlayDodgeOnEvadeOrBlock(/*targetIncapacitated=*/true, /*enhanced=*/false));
    CHECK(!canPlayDodgeOnEvadeOrBlock(/*targetIncapacitated=*/true, /*enhanced=*/true));
    CHECK(canPlayDodgeOnEvadeOrBlock(/*targetIncapacitated=*/false, /*enhanced=*/false));
    CHECK(canPlayDodgeOnEvadeOrBlock(/*targetIncapacitated=*/false, /*enhanced=*/true));
}

void testDemonSlayerSharedEvent() {
    struct MockEntry {
        u32 mGiverId;
        f32 mTimeLeft;
    };

    // Vanilla: mutating the shared entry compounds Topple Plus (100% -> 2x) exponentially per enemy.
    {
        MockEntry ev{42u, 3.0f};
        f32 appliedTimes[4] = {};
        u32 seenGivers[4] = {};
        for (int i = 0; i < 4; ++i) {
            dispatchSharedEvent(ev, /*enhanced=*/false, [&](MockEntry* entry) {
                seenGivers[i] = entry->mGiverId;
                entry->mTimeLeft *= 2.0f;
                appliedTimes[i] = entry->mTimeLeft;
                entry->mGiverId = 0;
            });
        }
        CHECK(isNear(appliedTimes[0], 6.0f));
        CHECK(isNear(appliedTimes[1], 12.0f));
        CHECK(isNear(appliedTimes[2], 24.0f));
        CHECK(isNear(appliedTimes[3], 48.0f));
        CHECK(seenGivers[0] == 42u);
        CHECK(seenGivers[1] == 0u);
    }

    // Enhanced: every enemy gets an independent copy, so Topple Plus applies once per enemy.
    {
        MockEntry ev{42u, 3.0f};
        f32 appliedTimes[4] = {};
        u32 seenGivers[4] = {};
        for (int i = 0; i < 4; ++i) {
            dispatchSharedEvent(ev, /*enhanced=*/true, [&](MockEntry* entry) {
                seenGivers[i] = entry->mGiverId;
                entry->mTimeLeft *= 2.0f;
                appliedTimes[i] = entry->mTimeLeft;
                entry->mGiverId = 0;
            });
        }
        for (int i = 0; i < 4; ++i) {
            const std::string note = "enemy " + std::to_string(i);
            CHECK_NOTE(isNear(appliedTimes[i], 6.0f), note);
            CHECK_NOTE(seenGivers[i] == 42u, note);
        }
        CHECK(isNear(ev.mTimeLeft, 3.0f));
        CHECK(ev.mGiverId == 42u);
    }
}

void testSustainedSpiritIndefiniteAura() {
    // Indefinite aura (mTimeLeft == 0.0f): Vanilla wrongly extends it to 10s; Enhanced leaves it at 0.0f.
    CHECK(shouldExtendHeldStatusDuration(0.0f, /*enhanced=*/false));
    CHECK(!shouldExtendHeldStatusDuration(0.0f, /*enhanced=*/true));

    // Finite aura (mTimeLeft > 0.0f): both modes extend it.
    CHECK(shouldExtendHeldStatusDuration(15.0f, /*enhanced=*/false));
    CHECK(shouldExtendHeldStatusDuration(15.0f, /*enhanced=*/true));
    CHECK(shouldExtendHeldStatusDuration(0.1f, /*enhanced=*/true));
}

void testWeaponDamageRange() {
    // Classic 300-500 weapon: Vanilla caps at 300 + 99 = 399; Enhanced spans full 300..500.
    CHECK(rollWeaponDamageOffset(300.0f, 500.0f, 0, /*enhanced=*/false) == 0);
    CHECK(rollWeaponDamageOffset(300.0f, 500.0f, 99, /*enhanced=*/false) == 99);
    CHECK(rollWeaponDamageOffset(300.0f, 500.0f, 0, /*enhanced=*/true) == 0);
    CHECK(rollWeaponDamageOffset(300.0f, 500.0f, 99, /*enhanced=*/true) == 200);
    CHECK(rollWeaponDamageOffset(300.0f, 500.0f, 50, /*enhanced=*/true) == 101);

    // 1-point span (300..301): Enhanced splits 0..49 -> 0 and 50..99 -> 1 evenly.
    int zeros = 0, ones = 0;
    for (u32 r = 0; r < 100; ++r) {
        s32 off = rollWeaponDamageOffset(300.0f, 301.0f, r, /*enhanced=*/true);
        CHECK(off == 0 || off == 1);
        if (off == 0) ++zeros;
        else ++ones;
    }
    CHECK(zeros == 50 && ones == 50);

    // 2-point span (300..302): Enhanced distributes nearly uniformly (34/33/33, not 25/50/25).
    int buckets3[3] = {0, 0, 0};
    for (u32 r = 0; r < 100; ++r) {
        s32 off = rollWeaponDamageOffset(300.0f, 302.0f, r, /*enhanced=*/true);
        CHECK(off >= 0 && off <= 2);
        ++buckets3[off];
    }
    CHECK(buckets3[0] == 34 && buckets3[1] == 33 && buckets3[2] == 33);

    // 10-point span (count=11): every outcome gets 9 or 10 rolls out of 100.
    int buckets11[11] = {};
    for (u32 r = 0; r < 100; ++r) {
        s32 off = rollWeaponDamageOffset(100.0f, 110.0f, r, /*enhanced=*/true);
        CHECK(off >= 0 && off <= 10);
        ++buckets11[off];
    }
    for (int i = 0; i < 11; ++i) {
        CHECK_NOTE(buckets11[i] == 9 || buckets11[i] == 10, "bucket " + std::to_string(i));
    }

    // Out-of-range roll (> 99) is clamped to max offset in Enhanced mode.
    CHECK(rollWeaponDamageOffset(300.0f, 500.0f, 150, /*enhanced=*/true) == 200);
    CHECK(rollWeaponDamageOffset(300.0f, 310.0f, 150, /*enhanced=*/true) == 10);

    // Degenerate ranges (dmgHi <= dmgLow) return 0 safely in both modes.
    CHECK(rollWeaponDamageOffset(300.0f, 250.0f, 50, /*enhanced=*/false) == 0);

    // Monotonicity and exact endpoints across various spans in Enhanced mode.
    const s32 spans[] = {0, 1, 10, 50, 99, 100, 200, 500};
    for (s32 span : spans) {
        const f32 lo = 100.0f;
        const f32 hi = lo + static_cast<f32>(span);
        const std::string note = "span " + std::to_string(span);
        CHECK_NOTE(rollWeaponDamageOffset(lo, hi, 0, true) == 0, note);
        CHECK_NOTE(rollWeaponDamageOffset(lo, hi, 99, true) == span, note);
        s32 prev = 0;
        for (u32 r = 0; r < 100; ++r) {
            s32 cur = rollWeaponDamageOffset(lo, hi, r, true);
            CHECK_NOTE(cur >= prev && cur <= span, note);
            prev = cur;
        }
    }

    // Degenerate ranges (dmgHi <= dmgLow) return 0 safely.
    CHECK(rollWeaponDamageOffset(300.0f, 300.0f, 50, false) == 0);
    CHECK(rollWeaponDamageOffset(300.0f, 300.0f, 50, true) == 0);
    CHECK(rollWeaponDamageOffset(300.0f, 250.0f, 50, true) == 0);
}

void testMechonBalancer() {
    // Target not doing an art: both modes repel the attacker.
    CHECK(shouldRepelOnArmour(false, false, /*enhanced=*/false));
    CHECK(shouldRepelOnArmour(false, false, /*enhanced=*/true));

    // Target performing an art or talent art: Vanilla skips repel; Enhanced still repels.
    CHECK(!shouldRepelOnArmour(true, false, /*enhanced=*/false));
    CHECK(!shouldRepelOnArmour(false, true, /*enhanced=*/false));
    CHECK(!shouldRepelOnArmour(true, true, /*enhanced=*/false));
    CHECK(shouldRepelOnArmour(true, false, /*enhanced=*/true));
    CHECK(shouldRepelOnArmour(false, true, /*enhanced=*/true));
    CHECK(shouldRepelOnArmour(true, true, /*enhanced=*/true));
}

void testFaceMechonSpreadReset() {
    constexpr u32 kMoveGuardDone = 0x20u;
    constexpr u32 kMoveRolled = 0x40u;
    constexpr u32 kMoveArts = 0x400u;
    constexpr u32 kMoveDefeated = 0x1000u;
    constexpr u32 kMoveSurviveUsed = 0x2000u;
    constexpr u32 kMoveHealUsed = 0x4000u;
    constexpr u32 kMoveBarrierUsed = 0x8000u;
    constexpr u32 kMoveSet = 0x40000000u;

    const u32 initialFlags = kMoveGuardDone | kMoveRolled | kMoveArts | kMoveDefeated |
                             kMoveSurviveUsed | kMoveHealUsed | kMoveBarrierUsed | kMoveSet;

    // Vanilla: leaves MOVE_DEFEATED and primary target HP/hit state intact.
    {
        u32 flags = initialFlags;
        f32 targetHp = -50.0f;
        s16 hitsLeft = 2;
        s16 absorbLeft = 100;
        resetSpreadMoveState(flags, targetHp, hitsLeft, absorbLeft, 5000.0f, /*enhanced=*/false);
        CHECK((flags & (kMoveGuardDone | kMoveRolled)) == 0);
        CHECK((flags & kMoveDefeated) != 0);
        CHECK(isNear(targetHp, -50.0f));
        CHECK(hitsLeft == 2 && absorbLeft == 100);
    }

    // Enhanced: clears MOVE_DEFEATED..MOVE_BARRIER_USED and resets per-target state while preserving move kind.
    {
        u32 flags = initialFlags;
        f32 targetHp = -50.0f;
        s16 hitsLeft = 2;
        s16 absorbLeft = 100;
        resetSpreadMoveState(flags, targetHp, hitsLeft, absorbLeft, 5000.0f, /*enhanced=*/true);
        CHECK((flags & (kMoveGuardDone | kMoveRolled)) == 0);
        CHECK((flags & (kMoveDefeated | kMoveSurviveUsed | kMoveHealUsed | kMoveBarrierUsed)) == 0);
        CHECK((flags & (kMoveArts | kMoveSet)) == (kMoveArts | kMoveSet));
        CHECK(isNear(targetHp, 5000.0f));
        CHECK(hitsLeft == 0 && absorbLeft == 0);
    }
}

void testMonadoEnchantOnArts() {
    // Auto-attacks get Enchant bonus damage in both Vanilla and Enhanced.
    CHECK(shouldApplyEnchantAddedDamage(/*isAutoAttack=*/true, /*isArtOrTalentArt=*/false, false, /*enhanced=*/false));
    CHECK(shouldApplyEnchantAddedDamage(/*isAutoAttack=*/true, /*isArtOrTalentArt=*/false, false, /*enhanced=*/true));

    // Arts / Talent Arts only get Enchant bonus damage in Enhanced.
    CHECK(!shouldApplyEnchantAddedDamage(/*isAutoAttack=*/false, /*isArtOrTalentArt=*/true, false, /*enhanced=*/false));
    CHECK(shouldApplyEnchantAddedDamage(/*isAutoAttack=*/false, /*isArtOrTalentArt=*/true, false, /*enhanced=*/true));

    // Guarded (ARTS_GUARD) or absorbed hits never get Enchant bonus damage in Enhanced.
    CHECK(!shouldApplyEnchantAddedDamage(/*isAutoAttack=*/false, /*isArtOrTalentArt=*/true, true, /*enhanced=*/true));
    CHECK(!shouldApplyEnchantAddedDamage(/*isAutoAttack=*/true, /*isArtOrTalentArt=*/false, true, /*enhanced=*/true));
    CHECK(shouldApplyEnchantAddedDamage(/*isAutoAttack=*/true, /*isArtOrTalentArt=*/false, true, /*enhanced=*/false));

    // Non-attack, non-art moves never trigger Enchant bonus damage.
    CHECK(!shouldApplyEnchantAddedDamage(/*isAutoAttack=*/false, /*isArtOrTalentArt=*/false, false, /*enhanced=*/false));
    CHECK(!shouldApplyEnchantAddedDamage(/*isAutoAttack=*/false, /*isArtOrTalentArt=*/false, false, /*enhanced=*/true));

    // ADDED_DAMAGE must not wake a target put to sleep by the same move (e.g. Shutdown) in Enhanced.
    CHECK(shouldAddedDamageClearSleep(/*sleepMoveSerial=*/42, /*addedDamageMoveSerial=*/42, /*enhanced=*/false));
    CHECK(!shouldAddedDamageClearSleep(/*sleepMoveSerial=*/42, /*addedDamageMoveSerial=*/42, /*enhanced=*/true));
    CHECK(shouldAddedDamageClearSleep(/*sleepMoveSerial=*/42, /*addedDamageMoveSerial=*/43, /*enhanced=*/true));
    CHECK(shouldAddedDamageClearSleep(/*sleepMoveSerial=*/0, /*addedDamageMoveSerial=*/0, /*enhanced=*/true));
}

void testElementalDischargeReleaseHit() {
    // Hit 0 (release phase) of Melia's Elemental Discharge: skipped in Enhanced, not in Vanilla.
    CHECK(!isElementalDischargeReleaseHit(/*isMeliaElementalDischarge=*/true, /*isTalentArts=*/true, /*moveIndex=*/0, /*enhanced=*/false));
    CHECK(isElementalDischargeReleaseHit(/*isMeliaElementalDischarge=*/true, /*isTalentArts=*/true, /*moveIndex=*/0, /*enhanced=*/true));

    // Hit 1 (damage/effect phase) of Melia's Elemental Discharge: runs on-hit effects in both modes.
    CHECK(!isElementalDischargeReleaseHit(/*isMeliaElementalDischarge=*/true, /*isTalentArts=*/true, /*moveIndex=*/1, /*enhanced=*/false));
    CHECK(!isElementalDischargeReleaseHit(/*isMeliaElementalDischarge=*/true, /*isTalentArts=*/true, /*moveIndex=*/1, /*enhanced=*/true));

    // Non-talent arts (e.g. Summon Bolt) or non-Elemental Discharge talent arts are never skipped.
    CHECK(!isElementalDischargeReleaseHit(/*isMeliaElementalDischarge=*/true, /*isTalentArts=*/false, /*moveIndex=*/0, /*enhanced=*/true));
    CHECK(!isElementalDischargeReleaseHit(/*isMeliaElementalDischarge=*/false, /*isTalentArts=*/true, /*moveIndex=*/0, /*enhanced=*/true));
}

void testDefenseMitigation() {
    // Level-scaled K_def = 100 + 9 * level.
    CHECK(isNear(calcDefenseConstant(1), 109.0f));
    CHECK(isNear(calcDefenseConstant(10), 190.0f));
    CHECK(isNear(calcDefenseConstant(50), 550.0f));
    CHECK(isNear(calcDefenseConstant(99), 991.0f));

    // Vanilla uses flat subtraction (atk - def).
    CHECK(isNear(calcDefenseMitigatedAttack(1800, 900, 99, /*enhanced=*/false), 900.0f));
    CHECK(isNear(calcDefenseMitigatedAttack(100, 60, 10, /*enhanced=*/false), 40.0f));

    // Enhanced uses atk * K_def / (K_def + def), giving linear EHP scaling.
    // At Lv 99 (K_def = 991), def == 991 halves incoming attack exactly.
    CHECK(isNear(calcDefenseMitigatedAttack(2000, 991, 99, /*enhanced=*/true), 1000.0f));
    // At Lv 10 (K_def = 190), def == 190 halves incoming attack.
    CHECK(isNear(calcDefenseMitigatedAttack(200, 190, 10, /*enhanced=*/true), 100.0f));
    // Enemies (def == 0) and NO_DEFENCE (def == 0) take full attack; negative def amplifies damage.
    CHECK(isNear(calcDefenseMitigatedAttack(1500, 0, 99, /*enhanced=*/true), 1500.0f));
    CHECK(isNear(calcDefenseMitigatedAttack(1500, -50, 99, /*enhanced=*/true), 1550.0f));
}

void testHyperbolicEvasionAndDecoupledAccuracy() {
    // Hyperbolic dodge curve: K_eva = 60, 5% floor.
    CHECK(isNear(calcHyperbolicDodgeChance(-50.0f), 5.0f));
    CHECK(isNear(calcHyperbolicDodgeChance(0.0f), 5.0f));
    CHECK(isNear(calcHyperbolicDodgeChance(2.0f), 5.0f)); // 2/62 = 3.2% -> floored at 5%
    CHECK(isNear(calcHyperbolicDodgeChance(60.0f), 50.0f));
    CHECK(isNear(calcHyperbolicDodgeChance(180.0f), 75.0f));

    // Enemy attacking PC: Net Evasion = targetAgi - targetWeight - attackerAgi.
    // Heavy armor tank with NetEva <= 0 gets the 5% floor.
    CHECK(isNear(
        calcPhysicalEvadeRate(
            /*targetIsPc=*/true, /*attackerIsPc=*/false, /*baseChance=*/0.0f,
            /*targetAgi=*/120, /*targetTableAgi=*/120, /*targetWeight=*/40,
            /*attackerAgi=*/130, /*attackerWeight=*/0, /*enhanced=*/true),
        5.0f));
    // Dodge tank with NetEva = 220 - 0 - 160 = 60 gets 50% dodge.
    CHECK(isNear(
        calcPhysicalEvadeRate(
            /*targetIsPc=*/true, /*attackerIsPc=*/false, /*baseChance=*/0.0f,
            /*targetAgi=*/220, /*targetTableAgi=*/150, /*targetWeight=*/0,
            /*attackerAgi=*/160, /*attackerWeight=*/0, /*enhanced=*/true),
        50.0f));
    // Active evasion buff (Monado Speed +200) still caps at 95%.
    CHECK(isNear(
        calcPhysicalEvadeRate(
            /*targetIsPc=*/true, /*attackerIsPc=*/false, /*baseChance=*/200.0f,
            /*targetAgi=*/120, /*targetTableAgi=*/120, /*targetWeight=*/40,
            /*attackerAgi=*/160, /*attackerWeight=*/0, /*enhanced=*/true),
        95.0f));
    // Serene Heart (+50 / +75) enters netEvasion inside the hyperbolic curve rather than snapping to 95%.
    // NetEva = 180 - 0 - 125 + 50 = 105 -> 105 / (105 + 60) = 63.636%.
    CHECK(isNear(
        calcPhysicalEvadeRate(
            /*targetIsPc=*/true, /*attackerIsPc=*/false, /*baseChance=*/0.0f,
            /*targetAgi=*/180, /*targetTableAgi=*/130, /*targetWeight=*/0,
            /*attackerAgi=*/125, /*attackerWeight=*/0, /*enhanced=*/true,
            /*targetEvasionBonus=*/50),
        100.0f * (105.0f / 165.0f)));
    // Low-HP Serene Heart (+75): NetEva = 180 - 0 - 125 + 75 = 130 -> 130 / 190 = 68.421%.
    CHECK(isNear(
        calcPhysicalEvadeRate(
            /*targetIsPc=*/true, /*attackerIsPc=*/false, /*baseChance=*/0.0f,
            /*targetAgi=*/180, /*targetTableAgi=*/130, /*targetWeight=*/0,
            /*attackerAgi=*/125, /*attackerWeight=*/0, /*enhanced=*/true,
            /*targetEvasionBonus=*/75),
        100.0f * (130.0f / 190.0f)));

    // PC attacking Enemy: decoupled from PC Agility and Armor Weight (base 95% accuracy -> 5% miss).
    const f32 heavyPcMiss = calcPhysicalEvadeRate(
        /*targetIsPc=*/false, /*attackerIsPc=*/true, /*baseChance=*/0.0f,
        /*targetAgi=*/150, /*targetTableAgi=*/150, /*targetWeight=*/0,
        /*attackerAgi=*/80, /*attackerWeight=*/40, /*enhanced=*/true);
    const f32 lightPcMiss = calcPhysicalEvadeRate(
        /*targetIsPc=*/false, /*attackerIsPc=*/true, /*baseChance=*/0.0f,
        /*targetAgi=*/150, /*targetTableAgi=*/150, /*targetWeight=*/0,
        /*attackerAgi=*/260, /*attackerWeight=*/0, /*enhanced=*/true);
    CHECK(isNear(heavyPcMiss, 5.0f));
    CHECK(isNear(lightPcMiss, 5.0f));

    // Enemy evasion stat (e.g. BATTLE_STATUS_EVASION_UP, stored as negative targetWeight) still applies.
    const f32 evasiveEnemyMiss = calcPhysicalEvadeRate(
        /*targetIsPc=*/false, /*attackerIsPc=*/true, /*baseChance=*/0.0f,
        /*targetAgi=*/150, /*targetTableAgi=*/150, /*targetWeight=*/-20,
        /*attackerAgi=*/150, /*attackerWeight=*/0, /*enhanced=*/true);
    CHECK(isNear(evasiveEnemyMiss, 25.0f));

    // Vanilla still applies targetAgi - attackerAgi + 0.25 * attackerWeight.
    const f32 vanillaHeavyMiss = calcPhysicalEvadeRate(
        /*targetIsPc=*/false, /*attackerIsPc=*/true, /*baseChance=*/0.0f,
        /*targetAgi=*/150, /*targetTableAgi=*/150, /*targetWeight=*/0,
        /*attackerAgi=*/80, /*attackerWeight=*/40, /*enhanced=*/false);
    CHECK(isNear(vanillaHeavyMiss, 80.0f)); // (150 - 80) + 0.25 * 40 = 80
}

void testDodgeEntropyAndVisionPreview() {
    // 75% dodge (25% hit): smooth exact 1-in-4 hit cadence, zero streaky back-to-back hits.
    DodgeEntropyState state;
    int hits = 0;
    int maxConsecutiveHits = 0;
    int curConsecutiveHits = 0;
    for (int i = 0; i < 12; ++i) {
        const bool evaded = resolvePhysicalEvadeWithEntropy(
            state, /*evadeRate=*/75, /*roll=*/10u, /*nowSeconds=*/static_cast<f32>(i),
            /*previewOnly=*/false, /*enhanced=*/true);
        if (!evaded) {
            ++hits;
            ++curConsecutiveHits;
            if (curConsecutiveHits > maxConsecutiveHits) maxConsecutiveHits = curConsecutiveHits;
        } else {
            curConsecutiveHits = 0;
        }
    }
    CHECK(hits == 3);
    CHECK(maxConsecutiveHits == 1);

    // Vision preview must NOT mutate entropy state and must match the real hit that follows.
    const DodgeEntropyState beforePreview = state;
    const bool previewEvaded = resolvePhysicalEvadeWithEntropy(
        state, /*evadeRate=*/75, /*roll=*/10u, /*nowSeconds=*/12.5f,
        /*previewOnly=*/true, /*enhanced=*/true);
    CHECK(state.entropy == beforePreview.entropy);
    CHECK(isNear(state.lastTime, beforePreview.lastTime));
    CHECK(state.initialized == beforePreview.initialized);
    const bool realEvaded = resolvePhysicalEvadeWithEntropy(
        state, /*evadeRate=*/75, /*roll=*/10u, /*nowSeconds=*/12.5f,
        /*previewOnly=*/false, /*enhanced=*/true);
    CHECK(previewEvaded == realEvaded);

    // Multi-hit preview batch: a scratch copy seeded from live state advances across hits
    // (alternating hit/dodge at 50% dodge rather than all-hit/all-dodge) without mutating live state.
    {
        DodgeEntropyState liveState{60, 12.5f, true};
        DodgeEntropyState scratch = liveState;
        int previewHits = 0;
        for (int h = 0; h < 4; ++h) {
            if (!resolvePhysicalEvadeWithEntropy(
                    scratch, /*evadeRate=*/50, /*roll=*/10u, /*nowSeconds=*/13.0f,
                    /*previewOnly=*/false, /*enhanced=*/true)) {
                ++previewHits;
            }
        }
        CHECK(previewHits == 2);
        CHECK(liveState.entropy == 60);
    }

    // After >= 6s idle, entropy re-seeds from the incoming roll.
    // With seed 90 and evadeRate 75 (hitChance 25): 90 + 25 = 115 >= 100 -> hit immediately.
    const bool afterIdleEvaded = resolvePhysicalEvadeWithEntropy(
        state, /*evadeRate=*/75, /*roll=*/90u, /*nowSeconds=*/20.0f,
        /*previewOnly=*/false, /*enhanced=*/true);
    CHECK(!afterIdleEvaded);
    CHECK(state.entropy == 15);

    // Vanilla ignores entropy and uses raw roll % 100 < evadeRate.
    DodgeEntropyState vanillaState;
    CHECK(resolvePhysicalEvadeWithEntropy(vanillaState, 50, 49u, 0.0f, false, /*enhanced=*/false));
    CHECK(!resolvePhysicalEvadeWithEntropy(vanillaState, 50, 50u, 1.0f, false, /*enhanced=*/false));
    CHECK(!vanillaState.initialized);
}

void testNightVisionRebalance() {
    // Rank VI Night Vision (50): +12% Crit in Enhanced, 0 in Vanilla.
    CHECK(calcNightVisionCritBonus(50, /*enhanced=*/true) == 12);
    CHECK(calcNightVisionCritBonus(50, /*enhanced=*/false) == 0);
    CHECK(calcNightVisionCritBonus(0, /*enhanced=*/true) == 0);

    // Defensive evasion bonus from Night Vision is removed in Enhanced, kept in Vanilla.
    CHECK(!shouldApplyNightVisionDefEvade(/*enhanced=*/true));
    CHECK(shouldApplyNightVisionDefEvade(/*enhanced=*/false));
}

void testLevelDiffRebalance() {
    // Physical evade level-diff: removed in Enhanced, preserved in Vanilla.
    CHECK(isNear(calcLevelDiffPhysicalEvadeMod(105, 99, /*enhanced=*/true), 0.0f));
    CHECK(isNear(calcLevelDiffPhysicalEvadeMod(99, 105, /*enhanced=*/true), 0.0f));
    CHECK(isNear(calcLevelDiffPhysicalEvadeMod(55, 50, /*enhanced=*/true), 0.0f));
    CHECK(isNear(calcLevelDiffPhysicalEvadeMod(105, 99, /*enhanced=*/false), 120.0f));
    CHECK(isNear(calcLevelDiffPhysicalEvadeMod(120, 99, /*enhanced=*/false), 200.0f)); // clamped at +10
    CHECK(isNear(calcLevelDiffPhysicalEvadeMod(99, 120, /*enhanced=*/false), -200.0f)); // clamped at -10
    CHECK(isNear(calcLevelDiffPhysicalEvadeMod(55, 50, /*enhanced=*/false), 40.0f));
    CHECK(isNear(calcLevelDiffPhysicalEvadeMod(52, 50, /*enhanced=*/false), 0.0f));

    // Ether block level-diff: removed in Enhanced, preserved in Vanilla.
    CHECK(isNear(calcLevelDiffEtherBlockMod(105, 99, /*enhanced=*/true), 0.0f));
    CHECK(isNear(calcLevelDiffEtherBlockMod(99, 120, /*enhanced=*/true), 0.0f));
    CHECK(isNear(calcLevelDiffEtherBlockMod(105, 99, /*enhanced=*/false), 66.0f));
    CHECK(isNear(calcLevelDiffEtherBlockMod(120, 99, /*enhanced=*/false), 110.0f));
    CHECK(isNear(calcLevelDiffEtherBlockMod(55, 50, /*enhanced=*/false), 30.0f));
    CHECK(isNear(calcLevelDiffEtherBlockMod(52, 50, /*enhanced=*/false), 0.0f));

    // Physical guard rate:
    // - Enhanced: raw guardRate clamped [0, 95] for both PC and enemy (no level-diff, no avoidChance).
    CHECK(calcPhysicalGuardRate(/*targetIsPc=*/true, 35, 0, 99, 105, /*enhanced=*/true) == 35);
    CHECK(calcPhysicalGuardRate(/*targetIsPc=*/true, 35, 0, 50, 40, /*enhanced=*/true) == 35);
    CHECK(calcPhysicalGuardRate(/*targetIsPc=*/false, 10, 50, 105, 99, /*enhanced=*/true) == 10);
    CHECK(calcPhysicalGuardRate(/*targetIsPc=*/false, 120, 50, 105, 99, /*enhanced=*/true) == 95);
    // - Vanilla: PC gets d * 5 for |d| > 2; enemy gets avoidChance + guardRate.
    CHECK(calcPhysicalGuardRate(/*targetIsPc=*/true, 35, 0, 99, 105, /*enhanced=*/false) == 5);
    CHECK(calcPhysicalGuardRate(/*targetIsPc=*/true, 35, 0, 99, 101, /*enhanced=*/false) == 35);
    CHECK(calcPhysicalGuardRate(/*targetIsPc=*/false, 10, 50, 105, 99, /*enhanced=*/false) == 60);

    // Extreme level-diff (> 10) disable on Topple-or-Bind and Steal: removed in Enhanced, kept in Vanilla.
    CHECK(!isBlockedByExtremeLevelDiff(120, 99, /*enhanced=*/true));
    CHECK(!isBlockedByExtremeLevelDiff(110, 99, /*enhanced=*/true));
    CHECK(isBlockedByExtremeLevelDiff(120, 99, /*enhanced=*/false));
    CHECK(isBlockedByExtremeLevelDiff(110, 99, /*enhanced=*/false));
    CHECK(!isBlockedByExtremeLevelDiff(109, 99, /*enhanced=*/false));

    // Physical & ether damage multipliers: clamped at Lv 99 in Enhanced, unchanged <= 99.
    CHECK(isNear(calcLevelDiffPhysicalDamageMult(56, 50, /*enhanced=*/true), 0.5f));
    CHECK(isNear(calcLevelDiffPhysicalDamageMult(50, 56, /*enhanced=*/true), 1.5f));
    CHECK(isNear(calcLevelDiffPhysicalDamageMult(50, 60, /*enhanced=*/true), 2.0f));
    CHECK(isNear(calcLevelDiffEtherDamageMult(57, 50, /*enhanced=*/true), 0.5f));
    CHECK(isNear(calcLevelDiffEtherDamageMult(56, 50, /*enhanced=*/true), 0.75f));
    CHECK(isNear(calcLevelDiffEtherDamageMult(50, 57, /*enhanced=*/true), 1.5f));

    // Lv 99 vs Lv 105..120 superbosses: neutral (1.0x) in Enhanced, penalized in Vanilla.
    CHECK(isNear(calcLevelDiffPhysicalDamageMult(120, 99, /*enhanced=*/true), 1.0f));
    CHECK(isNear(calcLevelDiffPhysicalDamageMult(99, 120, /*enhanced=*/true), 1.0f));
    CHECK(isNear(calcLevelDiffEtherDamageMult(120, 99, /*enhanced=*/true), 1.0f));
    CHECK(isNear(calcLevelDiffEtherDamageMult(99, 120, /*enhanced=*/true), 1.0f));

    CHECK(isNear(calcLevelDiffPhysicalDamageMult(120, 99, /*enhanced=*/false), 0.5f));
    CHECK(isNear(calcLevelDiffPhysicalDamageMult(99, 120, /*enhanced=*/false), 2.0f));
    CHECK(isNear(calcLevelDiffEtherDamageMult(120, 99, /*enhanced=*/false), 0.5f));
    CHECK(isNear(calcLevelDiffEtherDamageMult(99, 120, /*enhanced=*/false), 1.5f));

    // Below Lv 99 vs Lv 105: clamped to 99 - 93 = +6 in Enhanced.
    CHECK(isNear(calcLevelDiffPhysicalDamageMult(105, 93, /*enhanced=*/true), 0.5f));
    CHECK(isNear(calcLevelDiffEtherDamageMult(105, 93, /*enhanced=*/true), 0.75f));
}

void testOverCapEnemyStatScale() {
    // Lv <= 99 and Final Marcus (Lv 100): untouched.
    CHECK(!calcOverCapEnemyStatScale(99).hasChanges());
    CHECK(!calcOverCapEnemyStatScale(100).hasChanges());

    // Ancient Daedala (Lv 105, +6): 1.75x HP, 1.5x STR, 1.25x ETH, AGI max(120, 80) + 12 = 132.
    const auto daedala = calcOverCapEnemyStatScale(105);
    CHECK(daedala.hasChanges());
    CHECK(isNear(daedala.hpMult, 1.75f));
    CHECK(isNear(daedala.strMult, 1.5f));
    CHECK(isNear(daedala.ethMult, 1.25f));
    CHECK(scaleEnemyAgiS16(80, daedala.agiFloor, daedala.agiAdd) == 132);

    // Despotic Arsene (Lv 108, +9): 2.0x HP, 1.5x STR, 1.5x ETH, AGI max(120, 120) + 18 = 138.
    const auto arsene = calcOverCapEnemyStatScale(108);
    CHECK(isNear(arsene.hpMult, 2.0f));
    CHECK(isNear(arsene.strMult, 1.5f));
    CHECK(isNear(arsene.ethMult, 1.5f));
    CHECK(scaleEnemyAgiS16(120, arsene.agiFloor, arsene.agiAdd) == 138);

    // Blizzard Belgazas (Lv 114, +15): 2.0x HP, 2.0x STR, 1.5x ETH, AGI max(120, 50) + 30 = 150.
    const auto belgazas = calcOverCapEnemyStatScale(114);
    CHECK(isNear(belgazas.hpMult, 2.0f));
    CHECK(isNear(belgazas.strMult, 2.0f));
    CHECK(isNear(belgazas.ethMult, 1.5f));
    CHECK(scaleEnemyAgiS16(50, belgazas.agiFloor, belgazas.agiAdd) == 150);

    // Avalanche Abaasy (Lv 120, +21): 2.0x HP, 2.0x STR, 1.5x ETH, AGI max(120, 80) + 42 = 162.
    const auto abaasy = calcOverCapEnemyStatScale(120);
    CHECK(isNear(abaasy.hpMult, 2.0f));
    CHECK(isNear(abaasy.strMult, 2.0f));
    CHECK(isNear(abaasy.ethMult, 1.5f));
    CHECK(scaleEnemyAgiS16(80, abaasy.agiFloor, abaasy.agiAdd) == 162);

    // Scaling helpers round/clamp safely to s16 bounds.
    CHECK(scaleEnemyStatS16(1500, 1.5f) == 2250);
    CHECK(scaleEnemyStatS16(20000, 2.0f) == 32767);
    CHECK(scaleEnemyStatS16(0, 2.0f) == 0);
    CHECK(scaleEnemyAgiS16(126, 0, 0) == 126);
    CHECK(scaleEnemyAgiS16(150, 120, 12) == 162);
}

void testEnemyCounterRate() {
    // Standard 8-bit cnt_atk column returns the byte directly in both modes.
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/false, 15, /*enhanced=*/false) == 15);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/false, 15, /*enhanced=*/true) == 15);

    // 16-bit cnt_atk column (BTL_enelist1301): retail Wii reads the high byte (0 for values <= 255),
    // while Enhanced reads the full u16 clamped to 255.
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 15, /*enhanced=*/false) == 0);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 15, /*enhanced=*/true) == 15);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 100, /*enhanced=*/false) == 0);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 100, /*enhanced=*/true) == 100);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 255, /*enhanced=*/false) == 0);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 255, /*enhanced=*/true) == 255);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 256, /*enhanced=*/false) == 1);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 256, /*enhanced=*/true) == 255);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 300, /*enhanced=*/false) == 1);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 300, /*enhanced=*/true) == 255);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 0xFFFFu, /*enhanced=*/false) == 0xFFu);
    CHECK(resolveEnemyCounterRate(/*isU16Column=*/true, 0xFFFFu, /*enhanced=*/true) == 255);
}

void testCriticalDrainHealGiver() {
    int dummyOwner = 0;
    int* owner = &dummyOwner;
    int* nullOwner = nullptr;

    // Vanilla preserves retail Wii behavior (passes owner as giver -> scales with chain multiplier).
    CHECK(criticalDrainHealGiver(owner, /*enhanced=*/false) == owner);
    // Enhanced matches all other passive heals (passes nullptr as giver -> no chain multiplier).
    CHECK(criticalDrainHealGiver(owner, /*enhanced=*/true) == nullptr);
    // Null owner stays null in both modes.
    CHECK(criticalDrainHealGiver(nullOwner, /*enhanced=*/false) == nullptr);
    CHECK(criticalDrainHealGiver(nullOwner, /*enhanced=*/true) == nullptr);
}

void testCriticalDrainMultiHitArtScaling() {
    // Auto-attacks (isArt=false) are never multi-hit arts.
    CHECK(!isMultiHitArt(/*isArt=*/false, /*dmgType=*/1, /*dmgTime=*/1));
    CHECK(!isMultiHitArt(/*isArt=*/false, /*dmgType=*/1, /*dmgTime=*/2));
    // Single-hit arts and non-dmgType-1 arts (including dmgType == 0 in pc_arts) are not multi-hit arts.
    CHECK(!isMultiHitArt(/*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/1));
    CHECK(!isMultiHitArt(/*isArt=*/true, /*dmgType=*/0, /*dmgTime=*/2));
    CHECK(!isMultiHitArt(/*isArt=*/true, /*dmgType=*/2, /*dmgTime=*/4));
    // Multi-hit arts have isArt=true, dmgType=1, dmgTime>1.
    CHECK(isMultiHitArt(/*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/2));
    CHECK(isMultiHitArt(/*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/5));

    // Vanilla always keeps the full skill percentage (2%) even on multi-hit arts.
    CHECK(criticalDrainHealPercent(2, /*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/4, /*enhanced=*/false) == 2);
    CHECK(criticalDrainHealPercent(2, /*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/1, /*enhanced=*/false) == 2);
    CHECK(criticalDrainHealPercent(2, /*isArt=*/false, /*dmgType=*/1, /*dmgTime=*/1, /*enhanced=*/false) == 2);

    // Enhanced reduces multi-hit art hits to 1%, while keeping single-hit arts and auto-attacks at 2%.
    CHECK(criticalDrainHealPercent(2, /*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/2, /*enhanced=*/true) == 1);
    CHECK(criticalDrainHealPercent(2, /*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/5, /*enhanced=*/true) == 1);
    CHECK(criticalDrainHealPercent(2, /*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/1, /*enhanced=*/true) == 2);
    CHECK(criticalDrainHealPercent(2, /*isArt=*/true, /*dmgType=*/0, /*dmgTime=*/2, /*enhanced=*/true) == 2);
    CHECK(criticalDrainHealPercent(2, /*isArt=*/true, /*dmgType=*/2, /*dmgTime=*/4, /*enhanced=*/true) == 2);
    CHECK(criticalDrainHealPercent(2, /*isArt=*/false, /*dmgType=*/1, /*dmgTime=*/1, /*enhanced=*/true) == 2);

    // Non-positive or already-1% values are never increased.
    CHECK(criticalDrainHealPercent(0, /*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/3, /*enhanced=*/true) == 0);
    CHECK(criticalDrainHealPercent(1, /*isArt=*/true, /*dmgType=*/1, /*dmgTime=*/3, /*enhanced=*/true) == 1);
}

} // namespace

int main() {
    testLastStandInVision();
    testMonadoVsPeopleEther();
    testDemonSlayerSharedEvent();
    testSustainedSpiritIndefiniteAura();
    testWeaponDamageRange();
    testMechonBalancer();
    testFaceMechonSpreadReset();
    testMonadoEnchantOnArts();
    testElementalDischargeReleaseHit();
    testDefenseMitigation();
    testHyperbolicEvasionAndDecoupledAccuracy();
    testDodgeEntropyAndVisionPreview();
    testNightVisionRebalance();
    testLevelDiffRebalance();
    testOverCapEnemyStatScale();
    testEnemyCounterRate();
    testCriticalDrainHealGiver();
    testCriticalDrainMultiHitArtScaling();
    return test::finish("enhanced_battle_fixes");
}
