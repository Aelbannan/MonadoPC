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
    return test::finish("enhanced_battle_fixes");
}
