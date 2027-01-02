#pragma once

#include <algorithm>
#include <cstdint>

namespace cf::art_cancel {

constexpr int32_t kTimedCancelWindowFrames = 5;
constexpr float kBaseDamageBonus = 0.10f;
constexpr float kBaseHealBonus = 0.10f;
constexpr float kBaseRecastReduction = 0.10f;
constexpr float kMinRecastMultiplier = 0.25f;

// Mirror of relevant CAttackParam constants so rules can be unit-tested standalone.
// Verified by static_assert in ArtCancel.cpp against CAttackParam / CBattleState.
namespace atk_type {
constexpr uint8_t kNone = 0;
constexpr uint8_t kPhysical = 1;
constexpr uint8_t kEther = 2;
constexpr uint8_t kEffect = 3;
constexpr uint8_t kAura = 4;
constexpr uint8_t kAuraPhysical = 5;
constexpr uint8_t kAuraEther = 6;
} // namespace atk_type

namespace sp_proc {
constexpr uint8_t kNone = 0;
constexpr uint8_t kStatus = 1;
constexpr uint8_t kDown = 7;
constexpr uint8_t kFaint = 8;
constexpr uint8_t kStartCombo = 10;
constexpr uint8_t kDownOthers = 11;
constexpr uint8_t kDown3Seconds = 13;
} // namespace sp_proc

namespace status_id {
constexpr uint16_t kFaint = 0x0F;
constexpr uint16_t kDown = 0x10;
constexpr uint16_t kBreak = 0x12;
constexpr uint16_t kPhysResistDown = 0x3C;
constexpr uint16_t kEtherResistDown = 0x3D;
} // namespace status_id

namespace arts_flag {
constexpr uint32_t kIsArts = 0x40000000u;
constexpr uint32_t kTalent = 0x80000000u;
} // namespace arts_flag

namespace target_type {
constexpr uint8_t kSelf = 2;
} // namespace target_type

struct ArtSummary {
    uint8_t atkType = 0;
    uint8_t spProc = 0;
    uint8_t targetType = 0;
    uint16_t stType = 0;
    uint16_t spVal1 = 0;
    uint32_t flags = 0;
};

enum class CancelKind : uint8_t {
    None = 0,
    AutoToArt,
    ArtToArtCurated,
    ArtToArtPhysicalGem,
    ArtToArtEtherGem,
};

struct CancelQuery {
    bool isEnhanced = false;
    bool isPlayerControlled = false;
    bool inChainAttack = false;
    bool inVision = false;
    bool isCasting = false;
    bool isDunban = false;
    int32_t currentActionNo = 0;
    int32_t requestedActionNo = 0;
    bool isAutoAttack = false;
    bool isArt = false;
    bool hitResolved = false;
    bool inputPressedBeforeHit = false;
    int32_t framesSinceHit = 0;
    uint8_t consecutiveArtCancels = 0;
    uint8_t maxPhysicalCancels = 0;
    uint8_t maxEtherCancels = 0;
    ArtSummary prevArt{};
    ArtSummary nextArt{};
};

struct CancelDecision {
    bool allowed = false;
    bool timed = false;
    CancelKind kind = CancelKind::None;
    uint8_t nextConsecutiveCount = 0;
};

inline bool isPhysicalArt(const ArtSummary& a) {
    return a.atkType == atk_type::kPhysical || a.atkType == atk_type::kAuraPhysical;
}

inline bool isEtherArt(const ArtSummary& a) {
    return a.atkType == atk_type::kEther || a.atkType == atk_type::kAuraEther;
}

inline bool isOffensiveArt(const ArtSummary& a) {
    return isPhysicalArt(a) || isEtherArt(a) || (a.flags & arts_flag::kTalent) != 0;
}

inline bool isBuffOrAuraArt(const ArtSummary& a) {
    return a.atkType == atk_type::kEffect || a.atkType == atk_type::kAura;
}

inline bool inflictsBreak(const ArtSummary& a) {
    return a.stType == status_id::kBreak ||
           (a.spProc == sp_proc::kStatus && a.spVal1 == status_id::kBreak);
}

inline bool inflictsTopple(const ArtSummary& a) {
    return a.stType == status_id::kDown ||
           (a.spProc == sp_proc::kStatus && a.spVal1 == status_id::kDown) ||
           a.spProc == sp_proc::kDown || a.spProc == sp_proc::kDownOthers ||
           a.spProc == sp_proc::kDown3Seconds;
}

inline bool inflictsDaze(const ArtSummary& a) {
    return a.stType == status_id::kFaint ||
           (a.spProc == sp_proc::kStatus && a.spVal1 == status_id::kFaint) ||
           a.spProc == sp_proc::kFaint;
}

inline bool inflictsResistDebuff(const ArtSummary& a) {
    return a.stType == status_id::kPhysResistDown || a.stType == status_id::kEtherResistDown ||
           (a.spProc == sp_proc::kStatus &&
            (a.spVal1 == status_id::kPhysResistDown || a.spVal1 == status_id::kEtherResistDown));
}

// Curated Art -> Art baseline:
// 1. Buffs / Auras -> Offensive arts (or Talent arts), and self-target Buff/Aura -> self-target Buff/Aura (e.g. Melia Summons)
// 2. Combo starters (mSpProc == ARTS_PROC_START_COMBO, e.g. Gale Slash) -> any art
// 3. Self-contained reactions: Break -> Topple, Topple -> Daze, and Resist-Down debuff openers (e.g. Slit Edge) -> offensive art
inline bool isCuratedCancelPair(const ArtSummary& prev, const ArtSummary& next) {
    if (isBuffOrAuraArt(prev)) {
        if (isOffensiveArt(next)) {
            return true;
        }
        if (isBuffOrAuraArt(next) &&
            prev.targetType == target_type::kSelf && next.targetType == target_type::kSelf) {
            return true;
        }
    }
    if (prev.spProc == sp_proc::kStartCombo) {
        return true;
    }
    if (inflictsBreak(prev) && inflictsTopple(next)) {
        return true;
    }
    if (inflictsTopple(prev) && inflictsDaze(next)) {
        return true;
    }
    if (inflictsResistDebuff(prev) && isOffensiveArt(next)) {
        return true;
    }
    return false;
}

inline bool isBlossomDanceAction(int32_t actionNo) {
    return actionNo >= 7 && actionNo <= 10;
}

inline bool isArtActionNo(int32_t actionNo) {
    return actionNo >= 7 && actionNo <= 0x2F;
}

inline CancelDecision evaluateCancel(const CancelQuery& q) {
    CancelDecision out{};
    if (!q.isEnhanced || !q.isPlayerControlled) {
        return out;
    }
    if (q.inChainAttack || q.inVision || q.isCasting) {
        return out;
    }
    if (!q.hitResolved) {
        return out;
    }
    if (!isArtActionNo(q.requestedActionNo)) {
        return out;
    }
    if (q.isArt && q.isDunban && isBlossomDanceAction(q.currentActionNo)) {
        return out;
    }

    const bool timed = !q.inputPressedBeforeHit && q.framesSinceHit >= 0 &&
                       q.framesSinceHit <= kTimedCancelWindowFrames;

    if (q.isAutoAttack) {
        out.allowed = true;
        out.timed = timed;
        out.kind = CancelKind::AutoToArt;
        out.nextConsecutiveCount = 0;
        return out;
    }

    if (q.isArt) {
        if (isCuratedCancelPair(q.prevArt, q.nextArt)) {
            out.allowed = true;
            out.timed = timed;
            out.kind = CancelKind::ArtToArtCurated;
            out.nextConsecutiveCount = static_cast<uint8_t>(std::min<int>(255, q.consecutiveArtCancels + 1));
            return out;
        }
        if (isPhysicalArt(q.prevArt) && q.maxPhysicalCancels > 0 &&
            q.consecutiveArtCancels < q.maxPhysicalCancels) {
            out.allowed = true;
            out.timed = timed;
            out.kind = CancelKind::ArtToArtPhysicalGem;
            out.nextConsecutiveCount = static_cast<uint8_t>(std::min<int>(255, q.consecutiveArtCancels + 1));
            return out;
        }
        if (isEtherArt(q.prevArt) && q.maxEtherCancels > 0 &&
            q.consecutiveArtCancels < q.maxEtherCancels) {
            out.allowed = true;
            out.timed = timed;
            out.kind = CancelKind::ArtToArtEtherGem;
            out.nextConsecutiveCount = static_cast<uint8_t>(std::min<int>(255, q.consecutiveArtCancels + 1));
            return out;
        }
    }

    return out;
}

// Without those of gems (GemRegistry.hpp).
inline float computeDamageBonus(bool timed) { return timed ? kBaseDamageBonus : 0.0f; }
inline float computeHealBonus(bool timed) { return timed ? kBaseHealBonus : 0.0f; }

inline float computeRecastMultiplier(bool timed, int32_t cancelRecastGemPct) {
    if (!timed) {
        return 1.0f;
    }
    const int32_t clampedGem = std::clamp(cancelRecastGemPct, 0, 35);
    const float reduction = kBaseRecastReduction + 0.01f * static_cast<float>(clampedGem);
    return std::max(kMinRecastMultiplier, 1.0f - reduction);
}

// Cancel Gauge gem: adds Talent Gauge on timed cancel. For Sharla, cools her rifle instead of heating it.
inline float computeTalentGaugeDelta(bool timed, int32_t cancelGaugeGemVal, bool isSharla) {
    if (!timed || cancelGaugeGemVal <= 0) {
        return 0.0f;
    }
    const int32_t clamped = std::clamp(cancelGaugeGemVal, 0, 25);
    return isSharla ? -0.5f * static_cast<float>(clamped) : static_cast<float>(clamped);
}

inline int32_t computePartyGaugeDelta(bool timed, int32_t cancelGaugeGemVal) {
    if (!timed || cancelGaugeGemVal <= 0) {
        return 0;
    }
    const int32_t clamped = std::clamp(cancelGaugeGemVal, 0, 25);
    return clamped * 2;
}

// Timed-cancel visual feedback curves (30 Hz game ticks).
constexpr int32_t kHudRingDurationFrames = 11;
constexpr int32_t kHudFlashDurationFrames = 6;
constexpr int32_t kWorldRingDurationFrames = 10;

struct HudVfxSample {
    bool active = false;
    float ringScale = 0.0f;
    float ringAlpha = 0.0f;
    float flashScale = 0.0f;
    float flashAlpha = 0.0f;
};

inline HudVfxSample sampleHudVfx(int32_t frame) {
    HudVfxSample out{};
    if (frame < 0 || frame >= kHudRingDurationFrames) {
        return out;
    }
    out.active = true;
    const float t = static_cast<float>(frame) / static_cast<float>(kHudRingDurationFrames);
    const float inv = 1.0f - t;
    const float easeOut = 1.0f - inv * inv;
    out.ringScale = 0.82f + 1.08f * easeOut;
    out.ringAlpha = std::clamp(inv * (1.0f - 0.30f * t), 0.0f, 1.0f);
    if (frame < kHudFlashDurationFrames) {
        const float tf = static_cast<float>(frame) / static_cast<float>(kHudFlashDurationFrames);
        const float invF = 1.0f - tf;
        out.flashScale = 0.90f + 0.36f * tf;
        out.flashAlpha = 0.88f * invF * invF;
    }
    return out;
}

struct WorldRingSample {
    bool active = false;
    float radius = 0.0f;
    float coreHalfWidth = 0.0f;
    float glowHalfWidth = 0.0f;
    float alpha = 0.0f;
    float innerRadius = 0.0f;
    float innerAlpha = 0.0f;
};

inline WorldRingSample sampleWorldRing(int32_t frame) {
    WorldRingSample out{};
    if (frame < 0 || frame >= kWorldRingDurationFrames) {
        return out;
    }
    out.active = true;
    const float t = static_cast<float>(frame) / static_cast<float>(kWorldRingDurationFrames);
    const float inv = 1.0f - t;
    const float easeOut = 1.0f - inv * inv;
    out.radius = 0.38f + 1.42f * easeOut;
    out.coreHalfWidth = 0.048f * (1.0f - 0.35f * t);
    out.glowHalfWidth = 0.17f * (1.0f - 0.25f * t);
    out.alpha = std::clamp(inv * (1.0f - 0.20f * t), 0.0f, 1.0f);
    out.innerRadius = out.radius * 0.76f;
    out.innerAlpha = out.alpha * 0.42f;
    return out;
}

} // namespace cf::art_cancel
