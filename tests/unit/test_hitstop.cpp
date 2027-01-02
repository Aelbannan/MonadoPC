#include "test_support.hpp"

#include "kyoshin/cf/HitstopRules.hpp"

#include <cmath>

namespace {

using namespace cf::hitstop;

bool approxEq(float a, float b) {
    return std::fabs(a - b) < 1e-5f;
}

HitQuery baseMeleeAuto() {
    HitQuery q{};
    q.isEnhanced = true;
    q.isPlayerControlled = true;
    q.isCleanHit = true;
    q.isAutoAttack = true;
    q.isMeleeAuto = true;
    return q;
}

HitQuery baseNormalArt() {
    HitQuery q{};
    q.isEnhanced = true;
    q.isPlayerControlled = true;
    q.isCleanHit = true;
    q.isDamagingArt = true;
    return q;
}

void testGating() {
    // Vanilla profile disables hitstop.
    {
        HitQuery q = baseNormalArt();
        q.isEnhanced = false;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
    // AI / non-player-controlled hits do not trigger hitstop.
    {
        HitQuery q = baseNormalArt();
        q.isPlayerControlled = false;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
    // Vision / cutscene freeze disables hitstop.
    {
        HitQuery q = baseNormalArt();
        q.inVisionOrEvent = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
    // Chain attacks disable hitstop.
    {
        HitQuery q = baseNormalArt();
        q.inChainAttack = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
    // Missed / guarded / evaded hits do not trigger hitstop.
    {
        HitQuery q = baseNormalArt();
        q.isCleanHit = false;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
}

void testDurations() {
    // 1f melee auto-attack.
    {
        const auto d = evaluateHitstop(baseMeleeAuto());
        CHECK(approxEq(d.attackerFrames, kMeleeAutoFrames));
        CHECK(approxEq(d.targetFrames, kMeleeAutoFrames));
    }
    // Ranged / ether auto-attack: no hitstop (even on crit).
    {
        HitQuery q = baseMeleeAuto();
        q.isMeleeAuto = false;
        q.isCritical = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
    // 2f normal damaging Art.
    {
        const auto d = evaluateHitstop(baseNormalArt());
        CHECK(approxEq(d.attackerFrames, kNormalArtFrames));
        CHECK(approxEq(d.targetFrames, kNormalArtFrames));
    }
    // Non-damaging buff/aura Art: no hitstop.
    {
        HitQuery q{};
        q.isEnhanced = true;
        q.isPlayerControlled = true;
        q.isCleanHit = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
    // 3f crit on melee auto or Art.
    {
        HitQuery q = baseMeleeAuto();
        q.isCritical = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, kCritOrPositionalFrames));
        CHECK(approxEq(d.targetFrames, kCritOrPositionalFrames));
    }
    // 3f positional Art.
    {
        HitQuery q = baseNormalArt();
        q.isPositional = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, kCritOrPositionalFrames));
        CHECK(approxEq(d.targetFrames, kCritOrPositionalFrames));
    }
    // 4f reaction (Break / Topple / Daze / Crush / Burst) wins over crit/positional/normal art.
    {
        HitQuery q = baseNormalArt();
        q.isCritical = true;
        q.isPositional = true;
        q.inflictedReaction = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, kBreakToppleDazeFrames));
        CHECK(approxEq(d.targetFrames, kBreakToppleDazeFrames));
    }
    // 4f reaction also triggers on non-damaging effect arts (e.g. Burst).
    {
        HitQuery q{};
        q.isEnhanced = true;
        q.isPlayerControlled = true;
        q.isCleanHit = true;
        q.inflictedReaction = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, kBreakToppleDazeFrames));
        CHECK(approxEq(d.targetFrames, kBreakToppleDazeFrames));
    }
    // Reactions still respect Enhanced/Chain/Vision/CleanHit gating.
    {
        HitQuery q = baseNormalArt();
        q.inflictedReaction = true;
        q.inChainAttack = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
    {
        HitQuery q = baseNormalArt();
        q.inflictedReaction = true;
        q.isEnhanced = false;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, 0.0f));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
}

void testBossTargetFreeze() {
    // Boss / Unique Monster does NOT freeze on normal Art, crit, or positional.
    {
        HitQuery q = baseNormalArt();
        q.isCritical = true;
        q.isPositional = true;
        q.targetIsBossOrUnique = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, kCritOrPositionalFrames));
        CHECK(approxEq(d.targetFrames, 0.0f));
    }
    // Boss / Unique Monster DOES freeze on reactions (Break / Topple / Daze / Crush / Burst).
    {
        HitQuery q = baseNormalArt();
        q.targetIsBossOrUnique = true;
        q.inflictedReaction = true;
        const auto d = evaluateHitstop(q);
        CHECK(approxEq(d.attackerFrames, kBreakToppleDazeFrames));
        CHECK(approxEq(d.targetFrames, kBreakToppleDazeFrames));
    }
}

void testPositionalConditionsAndMerge() {
    CHECK(isPositionalCondition(arts_cond::kFront));
    CHECK(isPositionalCondition(arts_cond::kSide));
    CHECK(isPositionalCondition(arts_cond::kBack));
    CHECK(isPositionalCondition(arts_cond::kSideArmoured));
    CHECK(!isPositionalCondition(0));
    CHECK(!isPositionalCondition(6)); // combo, not positional

    // AoE overlap takes max rather than stacking additively.
    CHECK(approxEq(mergeDuration(kNormalArtFrames, kNormalArtFrames), kNormalArtFrames));
    CHECK(approxEq(mergeDuration(kNormalArtFrames, kCritOrPositionalFrames), kCritOrPositionalFrames));
    CHECK(approxEq(mergeDuration(kBreakToppleDazeFrames, kNormalArtFrames), kBreakToppleDazeFrames));
}

void testExactFrameCountdown() {
    // Exact 1, 2, 3, and 4 tick expiry at 30fps (frameDelta = 1.0f).
    for (int expectedTicks = 1; expectedTicks <= 4; ++expectedTicks) {
        float rem = static_cast<float>(expectedTicks);
        int ticks = 0;
        while (rem > 0.0f && ticks < 20) {
            rem = advanceRemainingFrames(rem, 1.0f);
            ticks++;
        }
        CHECK_NOTE(ticks == expectedTicks, "exact 30fps countdown");
        CHECK_NOTE(rem == 0.0f, "zero remainder after countdown");
    }

    // Fractional 60fps steps (0.5f) also expire on exact boundaries.
    float rem = kBreakToppleDazeFrames;
    int halfTicks = 0;
    while (rem > 0.0f && halfTicks < 20) {
        rem = advanceRemainingFrames(rem, 0.5f);
        halfTicks++;
    }
    CHECK(halfTicks == 8);
    CHECK(rem == 0.0f);
}

} // namespace

int main() {
    testGating();
    testDurations();
    testBossTargetFreeze();
    testPositionalConditionsAndMerge();
    testExactFrameCountdown();
    return test::finish("test_hitstop");
}
