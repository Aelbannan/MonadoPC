// Verifies that getWaterFallMistBounds() conservatively encloses the worst-case mist and spray puffs emitted by
// water_shaders.hpp (including Makna Forest's ~300 m tall waterfalls and rock-spray bursts).

#include "monado/water_view.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cmath>

namespace {

using monado::WaterFall;

float shaderFallSize(const WaterFall& fall) {
    const float tall = fall.height >= 1.0f ? 1.0f : 0.0f;
    const float size = std::clamp(0.35f + fall.height / 90.0f, 0.4f, 1.6f) +
                       std::max(fall.height - 185.0f, 0.0f) / 25.0f;
    return size * (0.65f + 0.35f * tall);
}

void verifyMistContained(const WaterFall& fall, const char* label) {
    float minPos[3], maxPos[3];
    monado::getWaterFallMistBounds(fall, minPos, maxPos);

    const float size = shaderFallSize(fall);
    const float lx = fall.line[2] - fall.line[0];
    const float lz = fall.line[3] - fall.line[1];
    const float len = std::max(std::hypot(lx, lz), 0.01f);
    const float wide = std::clamp(len / (8.0f * size), 1.0f, 2.2f);
    const float ux = lx / len, uz = lz / len;
    const float ox = -lz / len, oz = lx / len;

    // Sample extremes of vsMist: cloud vs veil, age=0..1, seed in {-1,1}, outward sign in {-1,1}.
    for (int isCloud = 0; isCloud <= 1; isCloud++) {
        for (float age : {0.0f, 0.5f, 1.0f}) {
            for (float seedX : {-1.0f, 0.0f, 1.0f}) {
                for (float seedY : {-1.0f, 1.0f}) {
                    for (float outSign : {-1.0f, 1.0f}) {
                        const float along = 0.5f + 0.60f * seedX;
                        const float far = 0.6f * seedY * fall.width + (isCloud ? 3.5f : 5.0f) * age * size;
                        const float sideways = isCloud ? 4.5f * seedX * age * size : 0.0f;
                        const float gx = fall.line[0] + along * lx + outSign * ox * far + sideways * ux;
                        const float gz = fall.line[1] + along * lz + outSign * oz * far + sideways * uz;
                        const float maxH = isCloud ? (0.2f + 5.4f * age) * size : (1.0f + 9.5f * age) * size;
                        const float radius =
                            (isCloud ? (1.3f + 2.1f * age + 0.5f * wide) * wide : (3.0f + 4.0f * age)) *
                            (0.75f + 0.5f * std::fabs(seedY)) * size;
                        CHECK_NOTE(gx - radius >= minPos[0] && gx + radius <= maxPos[0], label);
                        CHECK_NOTE(gz - radius >= minPos[2] && gz + radius <= maxPos[2], label);
                        CHECK_NOTE(fall.level - radius >= minPos[1] && fall.level + maxH + radius <= maxPos[1], label);
                    }
                }
            }
        }
    }
}

void testMaknaTallWaterfall() {
    // Makna Forest's great falls are ~295 m high and wide; fixed 25 m padding would clip mist by >100 m.
    WaterFall makna = {};
    makna.line[0] = 100.0f;
    makna.line[1] = -200.0f;
    makna.line[2] = 160.0f;
    makna.line[3] = -180.0f;
    makna.width = 18.0f;
    makna.level = 12.0f;
    makna.height = 295.0f;

    float minPos[3], maxPos[3];
    monado::getWaterFallMistBounds(makna, minPos, maxPos);
    const float padX = (maxPos[0] - 160.0f);
    CHECK_NOTE(padX > 100.0f, "Makna 295m waterfall mist padding must exceed 100m");
    verifyMistContained(makna, "Makna tall fall");
}

void testShortRapid() {
    WaterFall rapid = {};
    rapid.line[0] = -10.0f;
    rapid.line[1] = 20.0f;
    rapid.line[2] = 10.0f;
    rapid.line[3] = 25.0f;
    rapid.width = 4.0f;
    rapid.level = 5.0f;
    rapid.height = 0.5f;
    verifyMistContained(rapid, "Short rapid");
}

void testRockSpray() {
    WaterFall spray = {};
    spray.line[0] = 50.0f;
    spray.line[1] = -30.0f;
    spray.line[2] = 0.8f;  // direction x
    spray.line[3] = -0.6f; // direction z
    spray.width = 1.0f;
    spray.level = 2.0f;
    spray.height = -1.0f;

    float minPos[3], maxPos[3];
    monado::getWaterFallMistBounds(spray, minPos, maxPos);

    // Worst-case burst from getSpray(): age=1.05, strength=1.0, ways in {-1,1}.
    const float sideX = -spray.line[3], sideZ = spray.line[2];
    for (float sx : {-1.0f, 1.0f}) {
        const float gx = spray.line[0] + spray.line[2] * (0.15f + 1.15f * 1.05f) + sideX * sx * (0.55f + 0.9f * 1.05f);
        const float gz = spray.line[1] + spray.line[3] * (0.15f + 1.15f * 1.05f) + sideZ * sx * (0.55f + 0.9f * 1.05f);
        const float radius = (0.13f + 0.42f * 1.05f + 0.12f) * 1.2f;
        const float peakH = 0.12f + (1.9f + 2.9f + 0.9f) * 0.5f;
        CHECK(gx - radius >= minPos[0] && gx + radius <= maxPos[0]);
        CHECK(gz - radius >= minPos[2] && gz + radius <= maxPos[2]);
        CHECK(spray.level + peakH + radius <= maxPos[1]);
    }
}

} // namespace

int main() {
    testMaknaTallWaterfall();
    testShortRapid();
    testRockSpray();
    return test::finish("water_bounds");
}
