#pragma once

// Pure math/geometry for the top-center Wii-style enemy nameplate and compact top-right parallelogram vision.
// Kept free of game/nw4r headers so unit tests can compile directly against it.

#include <types.h>

#include <algorithm>

namespace enemy_nameplate {

// The nameplate at the top center, y downwards from the middle of the screen, whose top is -224. The statuses and the
// Break/Topple/Daze mark sit above the banner, between its two ornaments.
constexpr f32 kBannerHalfWidth = 154.0f;
constexpr f32 kBannerTop = -191.0f;
constexpr f32 kBannerHeight = 25.0f;
constexpr f32 kPlateHalfWidth = 172.0f; // with the ornaments
constexpr f32 kPlateBottom = -164.0f;
// In a half of the split screen: sized so the vision sits inline at the top-right beside the nameplate at 100% HUD scale
constexpr f32 kSplitScale = 0.59f;
constexpr f32 kSplitDrop = 6.0f;
constexpr f32 kVisionSplitScale = 0.43f;
constexpr f32 kWide = 0.75f; // of SetWideLocAdjust

// The vision at the top right: the tiles of the original (mf71_battle81_future_base.brlyt) in three rows instead of two. All in
// the units of its panes, in which those of a row lean to the left by a third of their height. `nul_proportion` makes pixels
// out of them that are as wide as high.
struct VisionTiles {
    static constexpr f32 kProportion = 0.79f; // of the width, in the original
    static constexpr f32 kScale = 0.76f;
    static constexpr f32 kRight = 320.0f / kProportion; // the edge of the screen
    static constexpr f32 kHeight = 36.0f, kTimeHeight = 24.0f;
    static constexpr f32 kSlant = 0.455f; // how far the ends of the plates lean to the right per unit of height, in the picture
    static constexpr f32 kTop = 196.0f; // of the first row, y upwards
    static constexpr f32 kMargin = 11.0f; // above it, in the units of the screen

    // The middle of a row, and the left end of its first tile
    static constexpr f32 getY(int row) { return row < 2 ? 178.0f - 36.0f * static_cast<f32>(row) : 112.0f; }
    static constexpr f32 getLeft(int row) { return row == 0 ? 98.0f + kSlant * kHeight : row == 1 ? 98.0f : 88.0f; }
    // Where the next tile begins: they overlap by their slant
    static constexpr f32 kPortraitWidth = 80.0f, kPortraitStep = 60.0f;
    static constexpr f32 kTimeLeft = 322.0f;

    // In the units of the screen without hud_scale
    static constexpr f32 kScreenWidth = (kRight - 88.0f) * kProportion * kScale;
    static constexpr f32 kScreenHeight = (kTop - 100.0f) * kScale;
};

// How far down the vision moves, in its own units, where it would otherwise cover the nameplate: both are larger with
// hud_scale, but they are fixed to the middle and the corner.
inline f32 getVisionDrop(f32 scale, bool isSplit) {
    constexpr f32 kGap = 3.0f;
    const f32 corner = isSplit ? 160.0f : 320.0f;
    const f32 plateScale = scale * (isSplit ? kSplitScale : 1.0f), visionScale = scale * (isSplit ? kVisionSplitScale : 1.0f);
    const f32 plateRight = kPlateHalfWidth * kWide * plateScale;
    const f32 visionLeft = corner - VisionTiles::kScreenWidth * visionScale;
    if (plateRight <= visionLeft) {
        return 0.0f;
    }
    const f32 plateBottom = (224.0f + kPlateBottom + (isSplit ? kSplitDrop : 0.0f)) * plateScale;
    const f32 visionTop = VisionTiles::kMargin * visionScale;
    return std::max((plateBottom - visionTop) / visionScale + kGap, 0.0f);
}

// The gauge of the party in the left corner ends before the nameplate
inline f32 getPartyGaugeScale(f32 scale, bool isSplit) {
    constexpr f32 kGaugeWidth = 185.0f, kGap = 3.0f, kGaugeSplitScale = 0.62f; // in the units of the screen, from its left edge
    const f32 middle = isSplit ? 160.0f : 320.0f;
    const f32 plateLeft = middle - kPlateHalfWidth * kWide * scale * (isSplit ? kSplitScale : 1.0f);
    return std::min(scale * (isSplit ? kGaugeSplitScale : 1.0f), (plateLeft - kGap) / kGaugeWidth);
}

// Buff/debuff rows and Break/Topple/Daze mark above the banner, sized so icons (or "+N") never collide with the Unstoppable ring.
struct StatusRowLayout {
    f32 iconSize;
    f32 y;
    f32 edge;
    f32 markScale;
    f32 markY;
    int iconPlaces; // total icon slots per side (all shown if count <= iconPlaces, else iconPlaces - 1 plus "+N")
};

inline StatusRowLayout getStatusRowLayout(bool isSplit) {
    constexpr f32 kGap = 1.0f, kMarkOuterRadius = 20.0f, kMarkMargin = 4.0f;
    const f32 iconSize = isSplit ? 28.0f : 21.0f;
    const f32 y = kBannerTop - iconSize - 3.0f;
    const f32 edge = kBannerHalfWidth - 18.0f;
    const f32 markScale = isSplit ? 0.85f : 0.70f;
    const f32 markY = isSplit ? kBannerTop - 20.0f : kBannerTop - 18.0f;
    const f32 available = edge - (kMarkOuterRadius * markScale + kMarkMargin);
    const int places = std::max(static_cast<int>((available + kGap) / (iconSize + kGap)), 2);
    return {iconSize, y, edge, markScale, markY, places};
}

// Where the Time Attack clock plate and wave announcement sit when the nameplate takes the top center (in TimeAttack's drawHud units).
constexpr f32 kTimeAttackClockDefaultY = -194.0f;
constexpr f32 kTimeAttackClockBelowNameplateY = -134.0f;
constexpr f32 kTimeAttackAnnouncementDefaultY = -84.0f;
constexpr f32 kTimeAttackAnnouncementBelowNameplateY = -24.0f;
inline f32 getTimeAttackClockY(bool hasNameplate) {
    return hasNameplate ? kTimeAttackClockBelowNameplateY : kTimeAttackClockDefaultY;
}
inline f32 getTimeAttackAnnouncementY(bool hasNameplate) {
    return hasNameplate ? kTimeAttackAnnouncementBelowNameplateY : kTimeAttackAnnouncementDefaultY;
}

// The part of the HP that is left after the damage of a vision
inline f32 getRatioAfter(f32 hp, f32 maxHp, f32 damage) {
    return maxHp > 0.0f ? std::clamp((hp - damage) / maxHp, 0.0f, 1.0f) : 0.0f;
}

} // namespace enemy_nameplate
