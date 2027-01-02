// Art cancelling rules, curated Art->Art pairs, gem chain limits, and timed cancel bonuses.

#include "kyoshin/cf/ArtCancelRules.hpp"
#include "test_support.hpp"

#include <cmath>

using namespace cf::art_cancel;

namespace {

bool isNear(float a, float b, float eps = 0.0001f) {
    return std::fabs(a - b) <= eps;
}

CancelQuery baseAutoCancelQuery() {
    CancelQuery q{};
    q.isEnhanced = true;
    q.isPlayerControlled = true;
    q.requestedActionNo = 0x10;
    q.isAutoAttack = true;
    q.hitResolved = true;
    q.framesSinceHit = 0;
    return q;
}

void testAutoToArtTimingWindow() {
    // Frames 0..5 after hit with fresh input -> timed cancel.
    for (int32_t f = 0; f <= kTimedCancelWindowFrames; ++f) {
        CancelQuery q = baseAutoCancelQuery();
        q.framesSinceHit = f;
        const CancelDecision d = evaluateCancel(q);
        CHECK_NOTE(d.allowed && d.timed && d.kind == CancelKind::AutoToArt, "frame " + std::to_string(f));
        CHECK_NOTE(d.nextConsecutiveCount == 0, "auto resets consecutive count");
    }

    // Frame 6 -> still allowed as recovery cancel, but NOT timed.
    {
        CancelQuery q = baseAutoCancelQuery();
        q.framesSinceHit = kTimedCancelWindowFrames + 1;
        const CancelDecision d = evaluateCancel(q);
        CHECK(d.allowed && !d.timed && d.kind == CancelKind::AutoToArt);
    }

    // Pre-buffered before hit -> recovery cancel, NOT timed.
    {
        CancelQuery q = baseAutoCancelQuery();
        q.inputPressedBeforeHit = true;
        q.framesSinceHit = 0;
        const CancelDecision d = evaluateCancel(q);
        CHECK(d.allowed && !d.timed && d.kind == CancelKind::AutoToArt);
    }

    // Before hit resolves -> never allowed.
    {
        CancelQuery q = baseAutoCancelQuery();
        q.hitResolved = false;
        const CancelDecision d = evaluateCancel(q);
        CHECK(!d.allowed);
    }
}

void testExclusions() {
    // Vanilla mode
    {
        CancelQuery q = baseAutoCancelQuery();
        q.isEnhanced = false;
        CHECK(!evaluateCancel(q).allowed);
    }
    // AI actor
    {
        CancelQuery q = baseAutoCancelQuery();
        q.isPlayerControlled = false;
        CHECK(!evaluateCancel(q).allowed);
    }
    // Chain Attack
    {
        CancelQuery q = baseAutoCancelQuery();
        q.inChainAttack = true;
        CHECK(!evaluateCancel(q).allowed);
    }
    // Vision
    {
        CancelQuery q = baseAutoCancelQuery();
        q.inVision = true;
        CHECK(!evaluateCancel(q).allowed);
    }
    // Casting
    {
        CancelQuery q = baseAutoCancelQuery();
        q.isCasting = true;
        CHECK(!evaluateCancel(q).allowed);
    }
    // Non-art actionNo
    {
        CancelQuery q = baseAutoCancelQuery();
        q.requestedActionNo = 6;
        CHECK(!evaluateCancel(q).allowed);
    }
    // Dunban Blossom Dance (actionNo 7..10) excluded for Dunban only
    for (int32_t act = 7; act <= 10; ++act) {
        CancelQuery q = baseAutoCancelQuery();
        q.isAutoAttack = false;
        q.isArt = true;
        q.isDunban = true;
        q.currentActionNo = act;
        q.prevArt.atkType = atk_type::kPhysical;
        q.maxPhysicalCancels = 4;
        CHECK_NOTE(!evaluateCancel(q).allowed, "blossom dance " + std::to_string(act));
        // Non-Dunban talent art with actionNo 7..10 is NOT excluded
        q.isDunban = false;
        CHECK_NOTE(evaluateCancel(q).allowed, "non-dunban talent art " + std::to_string(act));
    }
}

void testCuratedArtToArtPairs() {
    ArtSummary phys{};
    phys.atkType = atk_type::kPhysical;
    ArtSummary ether{};
    ether.atkType = atk_type::kEther;
    ArtSummary aura{};
    aura.atkType = atk_type::kAura;
    ArtSummary selfBuff{};
    selfBuff.atkType = atk_type::kEffect;
    selfBuff.targetType = target_type::kSelf;
    ArtSummary summonBolt{};
    summonBolt.atkType = atk_type::kAura;
    summonBolt.targetType = target_type::kSelf;
    ArtSummary comboStarter{};
    comboStarter.atkType = atk_type::kPhysical;
    comboStarter.spProc = sp_proc::kStartCombo;
    ArtSummary breakArt{};
    breakArt.atkType = atk_type::kPhysical;
    breakArt.stType = status_id::kBreak;
    ArtSummary toppleArt{};
    toppleArt.atkType = atk_type::kPhysical;
    toppleArt.spProc = sp_proc::kDown;
    ArtSummary dazeArt{};
    dazeArt.atkType = atk_type::kPhysical;
    dazeArt.spProc = sp_proc::kFaint;
    ArtSummary slitEdge{};
    slitEdge.atkType = atk_type::kPhysical;
    slitEdge.spProc = sp_proc::kStatus;
    slitEdge.spVal1 = status_id::kPhysResistDown;

    // Curated pairs succeed without gems
    CHECK(isCuratedCancelPair(aura, phys));
    CHECK(isCuratedCancelPair(selfBuff, ether));
    CHECK(isCuratedCancelPair(summonBolt, summonBolt)); // Melia Summon (kAura) -> Summon
    CHECK(isCuratedCancelPair(summonBolt, selfBuff));   // Melia Summon -> Summon Copy (kEffect)
    CHECK(isCuratedCancelPair(comboStarter, phys));
    CHECK(isCuratedCancelPair(comboStarter, aura));
    CHECK(isCuratedCancelPair(breakArt, toppleArt)); // Spear Break -> Starlight Kick
    CHECK(isCuratedCancelPair(toppleArt, dazeArt));  // Wild Down -> Shield Bash
    CHECK(isCuratedCancelPair(slitEdge, phys));      // Slit Edge (spProc=STATUS) -> Back Slash

    // Plain Physical -> Physical or Ether -> Ether is NOT curated
    CHECK(!isCuratedCancelPair(phys, phys));
    CHECK(!isCuratedCancelPair(ether, ether));

    // spVal1 matching a status id when spProc != ARTS_PROC_STATUS must NOT false-match
    ArtSummary bogusSpVal{};
    bogusSpVal.atkType = atk_type::kPhysical;
    bogusSpVal.spProc = sp_proc::kNone;
    bogusSpVal.spVal1 = status_id::kBreak;
    CHECK(!isCuratedCancelPair(bogusSpVal, toppleArt));
    bogusSpVal.spProc = sp_proc::kStatus;
    CHECK(isCuratedCancelPair(bogusSpVal, toppleArt));
}

void testPhysicalAndEtherCancelGems() {
    CancelQuery q{};
    q.isEnhanced = true;
    q.isPlayerControlled = true;
    q.currentActionNo = 0x10;
    q.requestedActionNo = 0x11;
    q.isArt = true;
    q.hitResolved = true;
    q.framesSinceHit = 2;
    q.prevArt.atkType = atk_type::kPhysical;
    q.nextArt.atkType = atk_type::kPhysical;

    // Without gem: denied
    CHECK(!evaluateCancel(q).allowed);

    // With Physical Cancel Rank III (max 2 consecutive):
    q.maxPhysicalCancels = 2;
    q.consecutiveArtCancels = 0;
    CancelDecision d1 = evaluateCancel(q);
    CHECK(d1.allowed && d1.timed && d1.kind == CancelKind::ArtToArtPhysicalGem && d1.nextConsecutiveCount == 1);

    q.consecutiveArtCancels = 1;
    CancelDecision d2 = evaluateCancel(q);
    CHECK(d2.allowed && d2.kind == CancelKind::ArtToArtPhysicalGem && d2.nextConsecutiveCount == 2);

    // Third consecutive cancel exceeds limit -> denied
    q.consecutiveArtCancels = 2;
    CHECK(!evaluateCancel(q).allowed);

    // Ether Cancel applies to Ether arts only
    q.consecutiveArtCancels = 0;
    q.maxPhysicalCancels = 0;
    q.maxEtherCancels = 3;
    CHECK(!evaluateCancel(q).allowed); // prevArt is Physical
    q.prevArt.atkType = atk_type::kEther;
    CancelDecision dEth = evaluateCancel(q);
    CHECK(dEth.allowed && dEth.kind == CancelKind::ArtToArtEtherGem && dEth.nextConsecutiveCount == 1);
}

void testBonusMath() {
    // Non-timed cancel gives 0 bonuses
    CHECK(isNear(computeDamageBonus(false), 0.0f));
    CHECK(isNear(computeHealBonus(false), 0.0f));
    CHECK(isNear(computeRecastMultiplier(false, 25), 1.0f));
    CHECK(isNear(computeTalentGaugeDelta(false, 15, false), 0.0f));
    CHECK(computePartyGaugeDelta(false, 15) == 0);

    // Base 10/10 timed cancel bonus with no gems
    CHECK(isNear(computeDamageBonus(true), 0.10f));
    CHECK(isNear(computeHealBonus(true), 0.10f));
    CHECK(isNear(computeRecastMultiplier(true, 0), 0.90f));

    // With gems & caps
    CHECK(isNear(computeRecastMultiplier(true, 25), 0.65f));
    CHECK(isNear(computeRecastMultiplier(true, 99), 0.55f)); // capped at 35% gem + 10% base = 0.55

    // Cancel Gauge gem: positive TP for normal PCs, negative (cooling) for Sharla
    CHECK(isNear(computeTalentGaugeDelta(true, 10, false), 10.0f));
    CHECK(isNear(computeTalentGaugeDelta(true, 10, true), -5.0f));
    CHECK(computePartyGaugeDelta(true, 10) == 20);
}

void testVfxCurves() {
    // HUD expanding ring + flash curve
    CHECK(!sampleHudVfx(-1).active);
    CHECK(!sampleHudVfx(kHudRingDurationFrames).active);
    float prevScale = 0.0f;
    float prevAlpha = 2.0f;
    for (int32_t f = 0; f < kHudRingDurationFrames; ++f) {
        const HudVfxSample s = sampleHudVfx(f);
        CHECK_NOTE(s.active, "hud frame " + std::to_string(f));
        CHECK_NOTE(s.ringScale > prevScale, "hud ring expands");
        CHECK_NOTE(s.ringAlpha > 0.0f && s.ringAlpha <= prevAlpha, "hud ring fades");
        if (f < kHudFlashDurationFrames) {
            CHECK_NOTE(s.flashAlpha > 0.0f, "hud flash active early");
        } else {
            CHECK_NOTE(s.flashAlpha == 0.0f, "hud flash finished");
        }
        prevScale = s.ringScale;
        prevAlpha = s.ringAlpha;
    }

    // World-space expanding cyan ring curve (~8-12 frames)
    CHECK(kWorldRingDurationFrames >= 8 && kWorldRingDurationFrames <= 12);
    CHECK(!sampleWorldRing(-1).active);
    CHECK(!sampleWorldRing(kWorldRingDurationFrames).active);
    float prevRadius = 0.0f;
    float prevWorldAlpha = 2.0f;
    for (int32_t f = 0; f < kWorldRingDurationFrames; ++f) {
        const WorldRingSample w = sampleWorldRing(f);
        CHECK_NOTE(w.active, "world frame " + std::to_string(f));
        CHECK_NOTE(w.radius > prevRadius, "world ring expands");
        CHECK_NOTE(w.alpha > 0.0f && w.alpha <= prevWorldAlpha, "world ring fades");
        CHECK_NOTE(w.coreHalfWidth > 0.0f && w.glowHalfWidth > w.coreHalfWidth, "world ring core/glow widths");
        CHECK_NOTE(w.innerRadius > 0.0f && w.innerRadius < w.radius, "world inner echo ring");
        prevRadius = w.radius;
        prevWorldAlpha = w.alpha;
    }
}

} // namespace

int main() {
    testAutoToArtTimingWindow();
    testExclusions();
    testCuratedArtToArtPairs();
    testPhysicalAndEtherCancelGems();
    testBonusMath();
    testVfxCurves();
    return test::finish("art_cancel");
}
