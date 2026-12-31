// See Portal.hpp.

#include "kyoshin/cf/Portal.hpp"

#include "kyoshin/menu/PageDrawing.hpp"
#include "monolib/math.hpp"

#include <nw4r/lyt.h>
#include <nw4r/math.h>

#include <algorithm>
#include <cmath>

namespace cf {
namespace portal {
namespace {

using Vec = nw4r::math::VEC3;

constexpr f32 kTwoPi = 6.28318530717958647692f;
constexpr int kSegments = 48;
constexpr f32 kOuterRing = 1.9f, kInnerRing = 1.2f; // on the ground, with the ornaments between them
constexpr f32 kBeamRadius = 1.05f, kBeamHeight = 4.2f;

f32 fraction(f32 value) { return value - std::floor(value); }

// From 0 to 1, always the same for a number
f32 getChance(int number) { return fraction(std::sin(static_cast<f32>(number) * 12.9898f + 4.1f) * 4375.5453f); }

// All parts of one portal in one frame
class Painter {
public:
    Painter(const Vec& place, f32 time, f32 strength, const Colors& colors, const ml::CMat34& camera)
        : mPlace(place), mTime(time), mStrength(strength), mColors(colors), mRight(camera.m[0][0], camera.m[1][0], camera.m[2][0]),
          mUp(camera.m[0][1], camera.m[1][1], camera.m[2][1]), mEye(camera.m[0][3], camera.m[1][3], camera.m[2][3]) {}

    void drawGround() {
        const f32 pulse = 0.85f + 0.15f * std::sin(mTime * 2.2f);
        drawDisc(0.0f, kOuterRing * 0.75f, 0.5f * pulse, 0.32f * pulse);
        drawDisc(kOuterRing * 0.75f, kOuterRing * 1.3f, 0.32f * pulse, 0.0f);
        drawRing(kOuterRing, 0.0f, 0.055f, 1.0f, 0.0f, kOnGround);
        drawRing(kOuterRing, 0.0f, 0.22f, 0.3f, 0.0f, kOnGround);
        drawRing(kInnerRing, 0.0f, 0.04f, 0.8f, 0.0f, kOnGround);
    }

    // The ornaments beside the target's name in a battle, around the middle
    void drawOrnaments() {
        TPLPalette* picture = page_drawing::getCommonPicture("mf80_info00_tgmk02.tpl");
        if (picture == nullptr) return;
        GXTexObj texture;
        nw4r::lyt::TexMap(picture, 0).Get(&texture);
        GXLoadTexObj(&texture, GX_TEXMAP0);
        GXSetNumTexGens(1);
        GXSetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
        GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
        GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
        GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
        GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

        constexpr int kCount = 6, kSteps = 6; // each bends with the ring
        constexpr f32 kLength = kTwoPi / kCount * 0.92f;
        GXBegin(GX_TRIANGLES, GX_VTXFMT0, kCount * kSteps * 6);
        for (int i = 0; i < kCount; i++) {
            const f32 begin = kTwoPi * static_cast<f32>(i) / kCount - mTime * 0.25f;
            for (int step = 0; step < kSteps; step++) {
                const f32 v0 = static_cast<f32>(step) / kSteps, v1 = static_cast<f32>(step + 1) / kSteps;
                const auto put = [&](f32 v, bool isOutside) {
                    const f32 radius = isOutside ? kOuterRing - 0.04f : kInnerRing + 0.04f;
                    putVertex(getGroundPoint(begin + kLength * v, radius), mColors.line, 0.85f);
                    GXTexCoord2f32(isOutside ? 0.0f : 1.0f, v);
                };
                put(v0, false), put(v0, true), put(v1, true);
                put(v0, false), put(v1, true), put(v1, false);
            }
        }
        GXEnd();
    }

    // Light that rises from the ring. It ends softly at its sides, which a tube of one color does not
    void drawBeam() {
        constexpr int kSteps = 8;
        Vec toEye(mEye.x - mPlace.x, 0.0f, mEye.z - mPlace.z);
        const f32 distance = std::max(0.001f, std::sqrt(toEye.x * toEye.x + toEye.z * toEye.z));
        const f32 middle = std::atan2(toEye.z / distance, toEye.x / distance);
        GXBegin(GX_TRIANGLES, GX_VTXFMT0, kSegments / 2 * kSteps * 6);
        for (int i = 0; i < kSegments / 2; i++) { // the half towards the camera
            const f32 a0 = kTwoPi * (static_cast<f32>(i) / kSegments - 0.25f), a1 = a0 + kTwoPi / kSegments;
            for (int step = 0; step < kSteps; step++) {
                const f32 h0 = static_cast<f32>(step) / kSteps, h1 = static_cast<f32>(step + 1) / kSteps;
                const auto put = [&](f32 angle, f32 h) {
                    // Slow streaks go around in it
                    const f32 streaks = 0.8f + 0.2f * std::sin((angle + middle) * 9.0f + mTime * 1.3f) * std::sin((angle + middle) * 5.0f - mTime * 0.9f);
                    const f32 side = std::max(0.0f, std::cos(angle));
                    const Vec point(mPlace.x + std::cos(angle + middle) * kBeamRadius, mPlace.y + h * kBeamHeight,
                                    mPlace.z + std::sin(angle + middle) * kBeamRadius);
                    putVertex(point, mColors.glow, 0.9f * side * side * streaks * (1.0f - h) * (1.0f - h));
                };
                put(a0, h0), put(a0, h1), put(a1, h1);
                put(a0, h0), put(a1, h1), put(a1, h0);
            }
        }
        GXEnd();
    }

    void drawRisingRings() {
        constexpr int kCount = 3;
        for (int i = 0; i < kCount; i++) {
            const f32 way = fraction(mTime * 0.22f + static_cast<f32>(i) / kCount);
            const f32 shown = std::sin(way * kTwoPi * 0.5f);
            const f32 radius = kInnerRing + 0.15f - 0.35f * way, height = 0.15f + 2.6f * way;
            const f32 tilt = 0.12f * std::sin(mTime * 0.8f + static_cast<f32>(i) * 2.0f);
            drawRing(radius, height, 0.03f, 0.9f * shown, tilt, 0.0f);
            drawRing(radius, height, 0.16f, 0.25f * shown, tilt, 0.0f);
        }
    }

    void drawSparks() {
        constexpr int kCount = 22;
        GXBegin(GX_TRIANGLES, GX_VTXFMT0, kCount * 12);
        for (int i = 0; i < kCount; i++) {
            const f32 chance = getChance(i * 3), other = getChance(i * 3 + 1);
            const f32 way = fraction(mTime * (0.16f + 0.16f * chance) + getChance(i * 3 + 2));
            const f32 angle = kTwoPi * other + mTime * (0.3f + 0.4f * chance), radius = 0.45f + 1.2f * chance;
            const Vec middle(mPlace.x + std::cos(angle) * radius, mPlace.y + 0.1f + 3.4f * way, mPlace.z + std::sin(angle) * radius);
            const f32 shown = std::sin(way * kTwoPi * 0.5f), size = 0.035f + 0.035f * other;
            const Vec corners[] = {getBeside(middle, 0.0f, size * 1.8f), getBeside(middle, size, 0.0f),
                                   getBeside(middle, 0.0f, -size * 1.8f), getBeside(middle, -size, 0.0f)};
            for (int corner = 0; corner < 4; corner++) {
                putVertex(middle, mColors.line, shown);
                putVertex(corners[corner], mColors.line, 0.0f);
                putVertex(corners[(corner + 1) % 4], mColors.line, 0.0f);
            }
        }
        GXEnd();
    }

private:
    // So much nearer to the camera, at the same place of the picture: uneven ground and grass hide less of it
    static constexpr f32 kOnGround = 0.5f;

    Vec getBeside(const Vec& point, f32 right, f32 up) const {
        return Vec(point.x + mRight.x * right + mUp.x * up, point.y + mRight.y * right + mUp.y * up,
                   point.z + mRight.z * right + mUp.z * up);
    }

    Vec getNearer(const Vec& point, f32 way) const {
        const Vec d(mEye.x - point.x, mEye.y - point.y, mEye.z - point.z);
        const f32 distance = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        const f32 part = way / std::max(distance, way * 2.0f);
        return Vec(point.x + d.x * part, point.y + d.y * part, point.z + d.z * part);
    }

    Vec getGroundPoint(f32 angle, f32 radius) const {
        return getNearer(Vec(mPlace.x + std::cos(angle) * radius, mPlace.y + 0.08f, mPlace.z + std::sin(angle) * radius), kOnGround);
    }

    void putVertex(const Vec& point, const GXColor& color, f32 alpha) const {
        GXPosition3f32(point.x, point.y, point.z);
        GXColor4u8(color.r, color.g, color.b, static_cast<u8>(static_cast<f32>(color.a) * std::clamp(alpha * mStrength, 0.0f, 1.0f)));
    }

    void drawDisc(f32 inside, f32 outside, f32 alphaInside, f32 alphaOutside) const {
        GXBegin(GX_TRIANGLES, GX_VTXFMT0, kSegments * 6);
        for (int i = 0; i < kSegments; i++) {
            const f32 a0 = kTwoPi * static_cast<f32>(i) / kSegments, a1 = kTwoPi * static_cast<f32>(i + 1) / kSegments;
            const Vec in0 = getGroundPoint(a0, inside), in1 = getGroundPoint(a1, inside);
            const Vec out0 = getGroundPoint(a0, outside), out1 = getGroundPoint(a1, outside);
            putVertex(in0, mColors.glow, alphaInside), putVertex(out0, mColors.glow, alphaOutside), putVertex(out1, mColors.glow, alphaOutside);
            putVertex(in0, mColors.glow, alphaInside), putVertex(out1, mColors.glow, alphaOutside), putVertex(in1, mColors.glow, alphaInside);
        }
        GXEnd();
    }

    // A line that is brightest in its middle. Lies on the ground, or stands upright when it floats
    void drawRing(f32 radius, f32 height, f32 halfWidth, f32 alpha, f32 tilt, f32 nearer) const {
        const bool isFlat = height == 0.0f;
        const auto getPoint = [&](int segment, f32 across) {
            const f32 angle = kTwoPi * static_cast<f32>(segment) / kSegments;
            const f32 r = isFlat ? radius + across : radius;
            const f32 y = isFlat ? 0.08f : height + across + tilt * std::cos(angle + mTime * 0.6f);
            const Vec point(mPlace.x + std::cos(angle) * r, mPlace.y + y, mPlace.z + std::sin(angle) * r);
            return nearer > 0.0f ? getNearer(point, nearer) : point;
        };
        // Where a floating ring turns away from the camera its glow would end in an edge
        const f32 middle = std::atan2(mEye.z - mPlace.z, mEye.x - mPlace.x);
        const auto getAlpha = [&](int segment) {
            if (isFlat || halfWidth < 0.1f) return alpha;
            const f32 facing = std::cos(kTwoPi * static_cast<f32>(segment) / kSegments - middle);
            return alpha * std::min(1.0f, 2.0f * facing * facing);
        };
        GXBegin(GX_TRIANGLES, GX_VTXFMT0, kSegments * 12);
        for (int i = 0; i < kSegments; i++) {
            const Vec m0 = getPoint(i, 0.0f), m1 = getPoint(i + 1, 0.0f);
            for (const f32 side : {-halfWidth, halfWidth}) {
                const Vec e0 = getPoint(i, side), e1 = getPoint(i + 1, side);
                putVertex(m0, mColors.line, getAlpha(i)), putVertex(e0, mColors.line, 0.0f), putVertex(e1, mColors.line, 0.0f);
                putVertex(m0, mColors.line, getAlpha(i)), putVertex(e1, mColors.line, 0.0f), putVertex(m1, mColors.line, getAlpha(i + 1));
            }
        }
        GXEnd();
    }

    Vec mPlace;
    f32 mTime, mStrength;
    const Colors& mColors;
    Vec mRight, mUp, mEye; // of the camera
};

} // namespace

void setupVertexColors() {
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetNumTevStages(1);
    GXSetNumTexGens(0);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ONE, GX_CC_RASC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
}

void draw(f32 x, f32 y, f32 z, f32 time, f32 strength, const Colors& colors, const ml::CMat34& camera) {
    GXSetCullMode(GX_CULL_NONE);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    setupVertexColors();

    Painter painter(Vec(x, y, z), time, strength, colors, camera);
    painter.drawGround();
    painter.drawBeam();
    painter.drawRisingRings();
    painter.drawSparks();
    painter.drawOrnaments();

    // Restore opaque state.
    GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

} // namespace portal
} // namespace cf
