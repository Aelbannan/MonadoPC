// See RootShade.hpp.
#include "monolib/mpfsys/RootShade.hpp"

#include "monado/config.hpp"
#include "monolib/mpfsys/GrassShape.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"
#include "monolib/mpfsys/MpfLayerDrawer.hpp"
#include "monolib/scn/PlantMarks.hpp"

#include <revolution/GX.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mpfsys {

namespace {

const f32 kNeutralHeight = 0.45f;
const GXTexMapID kTexMap = GX_TEXMAP2; // the layered billboards have two textures

const monado::be_f32* getTexCoord(u8 index) {
    return reinterpret_cast<const monado::be_f32*>(sMpfTexCoordArray + index * 8);
}

// A picture of a value for each height from the ground up, from 0 to 1.
class Ramp {
public:
    template <typename Function>
    explicit Ramp(Function getValue) {
        for (u32 y = 0; y < HEIGHT; y++) {
            std::memset(&mPixels[y * WIDTH], (u8)std::lround(getValue((y + 0.5f) / HEIGHT) * 255.0f), WIDTH);
        }
        // All pixels of a row are the same, so its 8x4 tiles look like rows
        GXInitTexObj(&mTexture, mPixels, WIDTH, HEIGHT, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
        GXInitTexObjLOD(&mTexture, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    }
    Ramp(const Ramp&) = delete;
    Ramp& operator=(const Ramp&) = delete;

    void load() { GXLoadTexObj(&mTexture, kTexMap); }

private:
    static constexpr u32 WIDTH = 8, HEIGHT = 32;
    u8 mPixels[WIDTH * HEIGHT] ALIGN(32);
    GXTexObj mTexture;
};

// Darkest at the ground, and a little lighter at the tips. The TEV doubles it.
f32 getShade(f32 height) {
    const f32 above = height - kNeutralHeight;
    const f32 depth = std::max(-above / kNeutralHeight, 0.0f);
    return (1.0f - 0.38f * depth * depth + 0.1f * std::max(above, 0.0f)) * 0.5f;
}

// The mark of a plant, for the light of the lamps: little of it gets down to the roots.
f32 getMark(f32 height) {
    const f32 above = height - kNeutralHeight;
    const f32 light = ml::PLANT_LIGHT + (above < 0.0f ? 0.3f * above / kNeutralHeight : 0.35f * above);
    return ml::getPlantMark(light);
}

} // namespace

RootShade::RootShade(bool isWanted)
    : mIsOn(isWanted && monado::config::getBetterGrass()), mIsMark(mIsOn && MpfLayerDrawer::isMarkingPlants()) {
    if (!mIsOn) {
        return;
    }
    static Ramp sShades(getShade), sMarks(getMark);
    (mIsMark ? sMarks : sShades).load();
    GXSetNumTexGens(2);
    GXSetTexCoordGen2(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, kTexMap, GX_COLOR_NULL);
    GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    if (mIsMark) {
        // The ramp where the picture passes the alpha test, which is for at least 0x80, else 0. All marks pass it too
        GXSetTevKColor(GX_KCOLOR3, GXColor{0, 0, 0, 0x7F});
        GXSetTevKAlphaSel(GX_TEVSTAGE1, GX_TEV_KASEL_K3_A);
        GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_APREV, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
        GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_COMP_A8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GXSetDstAlpha(GX_FALSE, 0);
    } else {
        GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
        GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    }
    GXSetNumTevStages(2);
}

RootShade::~RootShade() {
    if (mIsMark) {
        GXSetTevKAlphaSel(GX_TEVSTAGE1, GX_TEV_KASEL_K1_A);
        GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
        GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GXSetDstAlpha(GX_TRUE, ml::getPlantMarkAlpha());
    }
    if (mIsOn) {
        GXSetNumTevStages(1);
        GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
        GXSetNumTexGens(1);
    }
}

void RootShade::setTexCoords(const u8 (&texCoords)[4]) const {
    if (!mIsOn) {
        return;
    }
    const monado::be_f32* root = getTexCoord(texCoords[0]);
    const monado::be_f32* tip = getTexCoord(texCoords[1]);
    const f32 s = tip[0] - root[0], t = tip[1] - root[1];
    const f32 lengthSq = s * s + t * t;
    // Less of the ramp, around where it changes nothing
    const f32 share = 0.15f + 0.85f * getLevelView();
    const f32 scale = lengthSq > 0.0f ? share / lengthSq : 0.0f;
    f32 mtx[2][4] = {{0.0f, 0.0f, 0.0f, 0.5f},
                     {s * scale, t * scale, 0.0f, kNeutralHeight * (1.0f - share) - (root[0] * s + root[1] * t) * scale}};
    GXLoadTexMtxImm(mtx, GX_TEXMTX0, GX_MTX_2x4);
}

} // namespace mpfsys
