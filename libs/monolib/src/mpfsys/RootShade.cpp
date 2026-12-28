// See RootShade.hpp.
#include "monolib/mpfsys/RootShade.hpp"

#include "monado/config.hpp"
#include "monolib/mpfsys/GrassShape.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"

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

GXTexObj* getRamp() {
    const u32 kWidth = 8, kHeight = 32;
    static u8 sPixels[kWidth * kHeight] ALIGN(32);
    static GXTexObj sTexture;
    static const bool sIsReady = [] {
        for (u32 y = 0; y < kHeight; y++) {
            // Darkest at the ground, and a little lighter at the tips
            const f32 height = (y + 0.5f) / kHeight - kNeutralHeight;
            const f32 depth = std::max(-height / kNeutralHeight, 0.0f);
            const f32 shade = 1.0f - 0.38f * depth * depth + 0.1f * std::max(height, 0.0f);
            std::memset(&sPixels[y * kWidth], (u8)std::lround(shade * 127.5f), kWidth);
        }
        // All pixels of a row are the same, so its 8x4 tiles look like rows
        GXInitTexObj(&sTexture, sPixels, kWidth, kHeight, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
        GXInitTexObjLOD(&sTexture, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
        return true;
    }();
    (void)sIsReady;
    return &sTexture;
}

} // namespace

RootShade::RootShade(bool isWanted) : mIsOn(isWanted && monado::config::getBetterGrass()) {
    if (!mIsOn) {
        return;
    }
    GXLoadTexObj(getRamp(), kTexMap);
    GXSetNumTexGens(2);
    GXSetTexCoordGen2(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, kTexMap, GX_COLOR_NULL);
    GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetNumTevStages(2);
}

RootShade::~RootShade() {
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
