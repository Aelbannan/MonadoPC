#include "test_support.hpp"

#include "kyoshin/menu/EnemyNameplateMath.hpp"

#include <cmath>
#include <string>

using namespace enemy_nameplate;

namespace {

void testVisionRowsFitTogether() {
    using Tiles = VisionTiles;
    // Without gaps, and with the left ends on one slanted line
    const f32 heights[] = {Tiles::kHeight, Tiles::kHeight, Tiles::kTimeHeight};
    CHECK(Tiles::getY(0) + heights[0] * 0.5f == Tiles::kTop);
    for (int row = 0; row < 2; row++) {
        const f32 distance = Tiles::getY(row) - Tiles::getY(row + 1);
        CHECK(std::fabs(distance - (heights[row] + heights[row + 1]) * 0.5f) < 1e-4f);
        // The left end of a plate goes on where the one below it ends. The picture of the low plate begins 1 further left
        const f32 inset = row == 1 ? 1.0f : 0.0f;
        CHECK(std::fabs(Tiles::getLeft(row) - Tiles::getLeft(row + 1) + inset - Tiles::kSlant * heights[row + 1]) < 0.5f);
    }
    CHECK(Tiles::getLeft(2) == Tiles::kRight - Tiles::kScreenWidth / (Tiles::kProportion * Tiles::kScale));
}

// The place of both on the screen, in the units of the layouts
void testVisionDoesNotCoverNameplate() {
    bool hasStayed = false, hasMoved = false;
    for (const bool isSplit : {false, true}) {
        for (int percent = 50; percent <= (isSplit ? 100 : 125); percent += 5) {
            const f32 scale = static_cast<f32>(percent) / 100.0f;
            const f32 plate = scale * (isSplit ? kSplitScale : 1.0f), vision = scale * (isSplit ? kVisionSplitScale : 1.0f);
            const f32 drop = getVisionDrop(scale, isSplit);
            const f32 left = (isSplit ? 160.0f : 320.0f) - VisionTiles::kScreenWidth * vision;
            const f32 top = (VisionTiles::kMargin + drop) * vision;
            CHECK_NOTE(0.75f * kPlateHalfWidth * plate <= left || top >= (224.0f + kPlateBottom + (isSplit ? kSplitDrop : 0.0f)) * plate, std::to_string(percent).c_str());
            // and not the prompts below it, which are 0.62 times as large in split screen
            CHECK_NOTE(top + VisionTiles::kScreenHeight * vision <= 146.0f * scale * (isSplit ? 0.62f : 1.0f), std::to_string(percent).c_str());
            (drop > 0.0f ? hasMoved : hasStayed) = true;
        }
    }
    CHECK(hasStayed && hasMoved);
    CHECK(getVisionDrop(1.0f, false) == 0.0f);
    CHECK(getVisionDrop(1.0f, true) == 0.0f);
}

void testPartyGaugeEndsBeforeNameplate() {
    CHECK(getPartyGaugeScale(1.0f, false) == 1.0f);
    CHECK(getPartyGaugeScale(0.5f, false) == 0.5f);
    for (const bool isSplit : {false, true}) {
        for (int percent = 50; percent <= (isSplit ? 100 : 125); percent += 5) {
            const f32 scale = static_cast<f32>(percent) / 100.0f;
            const f32 plate = kWide * kPlateHalfWidth * scale * (isSplit ? kSplitScale : 1.0f);
            CHECK_NOTE(getPartyGaugeScale(scale, isSplit) * 185.0f < (isSplit ? 160.0f : 320.0f) - plate, std::to_string(percent).c_str());
            CHECK_NOTE(getPartyGaugeScale(scale, isSplit) > 0.4f * (isSplit ? scale : 1.0f), std::to_string(percent).c_str());
        }
    }
}

void testStatusRowLayout() {
    constexpr f32 kTopEdge = -224.0f, kLockoutRadius = 20.0f;
    for (const bool isSplit : {false, true}) {
        const StatusRowLayout row = getStatusRowLayout(isSplit);
        const f32 drop = isSplit ? kSplitDrop : 0.0f;
        const f32 step = row.iconSize + 1.0f;
        const f32 markOuter = kLockoutRadius * row.markScale;
        // Full row (iconPlaces icons, or iconPlaces - 1 icons + "+N") stops clear of the Unstoppable ring
        const f32 buffsRight = -row.edge + static_cast<f32>(row.iconPlaces) * step - 1.0f;
        const f32 debuffsLeft = row.edge - static_cast<f32>(row.iconPlaces) * step + 1.0f;
        CHECK(row.iconPlaces >= 4);
        CHECK(buffsRight < -markOuter);
        CHECK(debuffsLeft > markOuter);
        CHECK(buffsRight < debuffsLeft);
        // Both icons and the Unstoppable ring stay below the top edge of the screen
        CHECK(row.y + drop > kTopEdge);
        CHECK(row.markY - markOuter + drop > kTopEdge);
    }
}

void testTimeAttackClockClearsNameplate() {
    constexpr f32 kClockHalfHeight = 18.0f; // page_drawing::kPlateHeight * 0.5f
    constexpr f32 kWaveBottomOffset = 28.0f + 10.5f; // WAVE n/m at y + 28, height 21
    constexpr f32 kAnnouncePopHalfHeight = 50.0f * 1.35f * 0.5f; // WAVE n pops in at 1.35x scale
    CHECK(getTimeAttackClockY(false) == kTimeAttackClockDefaultY);
    CHECK(getTimeAttackAnnouncementY(false) == kTimeAttackAnnouncementDefaultY);
    const f32 shiftedClockY = getTimeAttackClockY(true);
    const f32 shiftedTop = shiftedClockY - kClockHalfHeight;
    CHECK(shiftedTop > kPlateBottom);
    // In split screen TimeAttack uses drawHud(..., 0.7f) while the nameplate uses kSplitScale and kSplitDrop
    const f32 splitPlateBottomInClockUnits = -224.0f + (224.0f + kPlateBottom + kSplitDrop) * (kSplitScale / 0.7f);
    CHECK(shiftedTop > splitPlateBottomInClockUnits);
    // Wave announcement stays below the shifted WAVE n/m line even during its pop-in animation
    CHECK(getTimeAttackAnnouncementY(true) - kAnnouncePopHalfHeight > shiftedClockY + kWaveBottomOffset);
}

void testRatioAfter() {
    CHECK(std::fabs(getRatioAfter(300.0f, 400.0f, 100.0f) - 0.5f) < 1e-5f);
    CHECK(getRatioAfter(300.0f, 400.0f, 500.0f) == 0.0f);
    CHECK(getRatioAfter(500.0f, 400.0f, 0.0f) == 1.0f);
    CHECK(getRatioAfter(10.0f, 0.0f, 0.0f) == 0.0f);
}

} // namespace

int main() {
    testVisionRowsFitTogether();
    testVisionDoesNotCoverNameplate();
    testPartyGaugeEndsBeforeNameplate();
    testStatusRowLayout();
    testTimeAttackClockClearsNameplate();
    testRatioAfter();
    return test::finish("test_enemy_nameplate");
}
