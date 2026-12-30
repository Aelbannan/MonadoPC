#include "kyoshin/cf/ProceduralCave.hpp"
#include "kyoshin/cf/ProceduralCaveGen.hpp"
#include "monado/procedural_cave_bridge.hpp"

#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfPopManager.hpp"
#include "kyoshin/cf/CfCam.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/menu/CMenuLandTelop.hpp"
#include "libs/monolib/src/scn/SceneryLamps.hpp"
#include "monado/config.hpp"
#include "monolib/core/CView.hpp"
#include "monolib/lod/LODMemMan.hpp"
#include "monolib/math/CMat34.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/scn/CScnRootNw4r.hpp"

#include <nw4r/g3d/g3d_scnobj.h>
#include <nw4r/g3d/g3d_scnproc.h>
#include <nw4r/g3d/g3d_scnroot.h>
#include <nw4r/g3d/res/g3d_resfile.h>
#include <nw4r/g3d/res/g3d_respltt.h>
#include <nw4r/g3d/res/g3d_restex.h>
#include <revolution/GX.h>
#include <revolution/MTX.h>
#include <revolution/OS.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace procedural_cave {
namespace {

constexpr f32 kPi = 3.14159265358979323846f;

struct CaveSession {
    CaveData data;
    CScn* scene = nullptr;
    nw4r::g3d::ScnProc* proc = nullptr;
    nw4r::g3d::ResFileData* mapResData = nullptr;
    int floorTexIndex = -1;
    int wallTexIndex = -1;
    bool visible = true;
    bool spawnChecked = false;
    bool popPointsRelocated = false;
    bool warping = false;
    u32 framesInCave = 0;
    f32 animTime = 0.0f;
};

std::unique_ptr<CaveSession> sSession;
int sLastBaseSeed = 0;
u32 sFloorOffset = 0;
bool sHasPendingSeed = false;
u32 sPendingSeed = 0;
bool sPortalDescent = false;

static bool isUsableOpaqueRockTex(nw4r::g3d::ResFile& resFile, u32 idx, u16* outW, u16* outH) {
    nw4r::g3d::ResTex tex = resFile.GetResTex(idx);
    if (!tex.IsValid()) return false;

    u16 w = 0, h = 0;
    f32 minLod = 0.0f, maxLod = 0.0f;
    u8 mipmap = 0;
    if (tex.IsCIFmt()) {
        void* img = nullptr;
        GXCITexFmt ciFmt;
        if (!tex.GetTexObjCIParam(&img, &w, &h, &ciFmt, &minLod, &maxLod, &mipmap)) return false;
        nw4r::g3d::ResPltt pltt = tex.GetParent().GetResPltt(tex.GetName());
        if (!pltt.IsValid()) return false;
    } else {
        void* img = nullptr;
        GXTexFmt fmt;
        if (!tex.GetTexObjParam(&img, &w, &h, &fmt, &minLod, &maxLod, &mipmap)) return false;
        if (fmt == GX_TF_I4 || fmt == GX_TF_I8 || fmt == GX_TF_IA4 || fmt == GX_TF_IA8) {
            return false;
        }
    }
    if (w < 64 || h < 64) return false;

    const char* name = tex.GetName();
    if (name != nullptr) {
        if (std::strstr(name, "kusa") || std::strstr(name, "grass") ||
            std::strstr(name, "leaf") || std::strstr(name, "tree") ||
            std::strstr(name, "vine") || std::strstr(name, "mizu") ||
            std::strstr(name, "water") || std::strstr(name, "koke") ||
            std::strstr(name, "moss") || std::strstr(name, "ki_") ||
            std::strstr(name, "sky") || std::strstr(name, "sora") ||
            std::strstr(name, "alpha") || std::strstr(name, "shadow") ||
            std::strstr(name, "kage") || std::strstr(name, "wave")) {
            return false;
        }
    }
    if (outW) *outW = w;
    if (outH) *outH = h;
    return true;
}

// Picks distinct opaque ground/floor and wall/cliff rock textures from the loaded map's BRRES.
static void pickRockTextures(nw4r::g3d::ResFileData* mapResData, int* outFloor, int* outWall) {
    *outFloor = -1;
    *outWall = -1;
    if (mapResData == nullptr) return;

    nw4r::g3d::ResFile resFile(mapResData);
    u32 count = resFile.GetResTexNumEntries();
    int floorBest = -1;
    int wallBest = -1;
    u32 floorBestScore = 0;
    u32 wallBestScore = 0;
    int fallback1 = -1;
    int fallback2 = -1;

    for (u32 i = 0; i < count; i++) {
        u16 w = 0, h = 0;
        if (!isUsableOpaqueRockTex(resFile, i, &w, &h)) continue;
        nw4r::g3d::ResTex tex = resFile.GetResTex(i);
        const char* name = tex.GetName();
        u32 pixels = static_cast<u32>(w) * static_cast<u32>(h);

        if (name != nullptr) {
            // Exact Tephra Cave (ma0201) interior gravel & high-res craggy cave rock textures.
            if (std::strcmp(name, "zimenn_N") == 0) {
                floorBest = static_cast<int>(i);
                floorBestScore = 100000000u;
            } else if (std::strcmp(name, "zimenn_H") == 0 && floorBestScore < 90000000u) {
                floorBest = static_cast<int>(i);
                floorBestScore = 90000000u;
            } else if (std::strcmp(name, "ore_wall09") == 0) {
                wallBest = static_cast<int>(i);
                wallBestScore = 100000000u;
            } else if ((std::strcmp(name, "ore_wall10") == 0 || std::strcmp(name, "ore_wall11") == 0) &&
                       wallBestScore < 90000000u) {
                wallBest = static_cast<int>(i);
                wallBestScore = 90000000u;
            } else {
                bool isFloorName = std::strstr(name, "zimenn") || std::strstr(name, "jimen") ||
                                   std::strstr(name, "tuti") || std::strstr(name, "ground") ||
                                   std::strstr(name, "floor") || std::strstr(name, "yuka") ||
                                   std::strstr(name, "doro") || std::strstr(name, "suna");
                bool isWallName = std::strstr(name, "ore_wall") || std::strstr(name, "iwa") ||
                                  std::strstr(name, "rock") || std::strstr(name, "Rock") ||
                                  std::strstr(name, "kabe") || std::strstr(name, "wall") ||
                                  std::strstr(name, "gake") || std::strstr(name, "stone");
                if (isFloorName && pixels > floorBestScore) {
                    floorBest = static_cast<int>(i);
                    floorBestScore = pixels;
                } else if (isWallName && pixels > wallBestScore) {
                    wallBest = static_cast<int>(i);
                    wallBestScore = pixels;
                }
            }
        }
        if (w >= 128 && h >= 128) {
            if (fallback1 < 0) {
                fallback1 = static_cast<int>(i);
            } else if (fallback2 < 0 && static_cast<int>(i) != fallback1) {
                fallback2 = static_cast<int>(i);
            }
        }
    }

    if (wallBest < 0) wallBest = fallback1;
    if (floorBest < 0) {
        floorBest = (fallback2 >= 0 && fallback2 != wallBest) ? fallback2 : fallback1;
    }
    if (floorBest == wallBest && fallback2 >= 0 && fallback2 != wallBest) {
        floorBest = fallback2;
    }

    *outFloor = floorBest;
    *outWall = wallBest;

    // Log selected texture names so we can verify exact ma0201 gravel/rock picks.
    const char* floorName = (floorBest >= 0) ? resFile.GetResTex(static_cast<u32>(floorBest)).GetName() : "none";
    const char* wallName = (wallBest >= 0) ? resFile.GetResTex(static_cast<u32>(wallBest)).GetName() : "none";
    OSReport("[ProceduralCave] Selected textures: floor=%d (%s), wall=%d (%s) out of %u\n",
             floorBest, floorName ? floorName : "?", wallBest, wallName ? wallName : "?", count);
}

static bool bindTextureByIndex(nw4r::g3d::ResFileData* mapResData, int texIndex,
                               GXTexMapID mapId, u32 tlutSlot) {
    if (mapResData == nullptr || texIndex < 0) {
        return false;
    }
    nw4r::g3d::ResFile resFile(mapResData);
    nw4r::g3d::ResTex tex = resFile.GetResTex(static_cast<u32>(texIndex));
    if (!tex.IsValid()) {
        return false;
    }

    GXTexObj texObj;
    f32 minLod = 0.0f, maxLod = 0.0f;
    u8 mipmap = 0;
    if (tex.IsCIFmt()) {
        void* imgData = nullptr;
        GXCITexFmt ciFmt;
        u16 w = 0, h = 0;
        nw4r::g3d::ResPltt pltt = tex.GetParent().GetResPltt(tex.GetName());
        if (!pltt.IsValid()) return false;
        if (!tex.GetTexObjCIParam(&imgData, &w, &h, &ciFmt, &minLod, &maxLod, &mipmap)) return false;

        u32 tlutName = (ciFmt == GX_TF_C14X2) ? (0x10 + tlutSlot) : tlutSlot;
        GXTlutObj tlutObj;
        GXInitTlutObj(&tlutObj, pltt.GetPlttData(), pltt.GetFmt(), pltt.GetNumEntries());
        GXLoadTlut(&tlutObj, tlutName);
        GXInitTexObjCI(&texObj, imgData, w, h, static_cast<GXTexFmt>(ciFmt), GX_REPEAT, GX_REPEAT,
                       static_cast<GXBool>(mipmap), tlutName);
    } else {
        void* imgData = nullptr;
        GXTexFmt fmt;
        u16 w = 0, h = 0;
        if (!tex.GetTexObjParam(&imgData, &w, &h, &fmt, &minLod, &maxLod, &mipmap)) return false;
        GXInitTexObj(&texObj, imgData, w, h, fmt, GX_REPEAT, GX_REPEAT, static_cast<GXBool>(mipmap));
    }

    if (mipmap != 0) {
        GXInitTexObjLOD(&texObj, GX_LIN_MIP_LIN, GX_LINEAR, minLod, maxLod, 0.0f, GX_FALSE, GX_FALSE,
                        GX_ANISO_1);
    } else {
        GXInitTexObjLOD(&texObj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    }
    GXLoadTexObj(&texObj, mapId);
    return true;
}

// 3-stage GX TEV pipeline that seamlessly blends floor gravel (TEXMAP0) into craggy wall rock
// (TEXMAP1) using per-vertex alpha (RASA), then modulates by vertex lighting (RASC * 2).
static void setupBlendedCaveTev() {
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetNumTexGens(2);
    GXSetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    GXSetTexCoordGen2(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX1, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    GXSetNumTevStages(3);

    // Stage 0: PREV = floor gravel texture (TEXMAP0).
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

    // Stage 1: PREV = lerp(PREV, wall rock TEXMAP1, RASA).
    GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLOR0A0);
    GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_CPREV, GX_CC_TEXC, GX_CC_RASA, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

    // Stage 2: PREV = PREV * RASC (1x scale so vertex lighting stays moody & dark like Tephra Cave).
    GXSetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GXSetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_CPREV, GX_CC_RASC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GXSetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GXSetVtxDesc(GX_VA_TEX1, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX1, GX_TEX_ST, GX_F32, 0);
}

static void setupRockTev(bool textured) {
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetNumTevStages(1);

    if (textured) {
        GXSetNumTexGens(1);
        GXSetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
        GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
        GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
        GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
        GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

        GXClearVtxDesc();
        GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
        GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
        GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
        GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
        GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
        GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    } else {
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
}

static void submitTriangles(const std::vector<CaveVertex>& verts, const std::vector<u32>& idxs,
                            size_t startIdx, size_t endIdx, int texChannels) {
    constexpr size_t kChunk = 30000;
    for (size_t off = startIdx; off < endIdx; off += kChunk) {
        size_t count = std::min(kChunk, endIdx - off);
        count -= (count % 3);
        if (count == 0) break;
        GXBegin(GX_TRIANGLES, GX_VTXFMT0, static_cast<u16>(count));
        for (size_t i = 0; i < count; i++) {
            const CaveVertex& v = verts[idxs[off + i]];
            GXPosition3f32(v.x, v.y, v.z);
            GXColor4u8(v.r, v.g, v.b, v.a);
            if (texChannels >= 1) {
                GXTexCoord2f32(v.u, v.v);
            }
            if (texChannels >= 2) {
                GXTexCoord2f32(v.u2, v.v2);
            }
        }
        GXEnd();
    }
}

// Draws an animated glowing ether warp portal in the Exit Room.
static void drawExitPortal(const CaveSession& session) {
    const f32 ex = session.data.exitX;
    const f32 ey = session.data.exitY;
    const f32 ez = session.data.exitZ;
    const f32 t = session.animTime;

    GXSetCullMode(GX_CULL_NONE);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    setupRockTev(false);

    // 1. Glowing floor rune ring (16 segments).
    constexpr int kSegs = 16;
    const f32 pulse = 0.85f + 0.15f * std::sin(t * 3.5f);
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, kSegs * 6);
    for (int i = 0; i < kSegs; i++) {
        f32 a0 = (2.0f * kPi * i) / kSegs + t * 0.7f;
        f32 a1 = (2.0f * kPi * (i + 1)) / kSegs + t * 0.7f;
        f32 rIn = 1.15f;
        f32 rOut = 1.95f * pulse;
        f32 y = ey + 0.08f;

        f32 ix0 = ex + std::cos(a0) * rIn, iz0 = ez + std::sin(a0) * rIn;
        f32 ox0 = ex + std::cos(a0) * rOut, oz0 = ez + std::sin(a0) * rOut;
        f32 ix1 = ex + std::cos(a1) * rIn, iz1 = ez + std::sin(a1) * rIn;
        f32 ox1 = ex + std::cos(a1) * rOut, oz1 = ez + std::sin(a1) * rOut;

        GXPosition3f32(ix0, y, iz0); GXColor4u8(90, 235, 255, 210);
        GXPosition3f32(ox0, y, oz0); GXColor4u8(40, 180, 255, 40);
        GXPosition3f32(ox1, y, oz1); GXColor4u8(40, 180, 255, 40);

        GXPosition3f32(ix0, y, iz0); GXColor4u8(90, 235, 255, 210);
        GXPosition3f32(ox1, y, oz1); GXColor4u8(40, 180, 255, 40);
        GXPosition3f32(ix1, y, iz1); GXColor4u8(90, 235, 255, 210);
    }
    GXEnd();

    // 2. Vertical translucent cyan ether beam rising into the cavern ceiling.
    constexpr int kBeamSegs = 12;
    const f32 beamH = 6.5f;
    const f32 beamR = 1.1f;
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, kBeamSegs * 6);
    for (int i = 0; i < kBeamSegs; i++) {
        f32 a0 = (2.0f * kPi * i) / kBeamSegs - t * 1.1f;
        f32 a1 = (2.0f * kPi * (i + 1)) / kBeamSegs - t * 1.1f;
        f32 x0 = ex + std::cos(a0) * beamR, z0 = ez + std::sin(a0) * beamR;
        f32 x1 = ex + std::cos(a1) * beamR, z1 = ez + std::sin(a1) * beamR;

        GXPosition3f32(x0, ey + 0.05f, z0); GXColor4u8(80, 225, 255, 130);
        GXPosition3f32(x0, ey + beamH, z0); GXColor4u8(160, 245, 255, 0);
        GXPosition3f32(x1, ey + beamH, z1); GXColor4u8(160, 245, 255, 0);

        GXPosition3f32(x0, ey + 0.05f, z0); GXColor4u8(80, 225, 255, 130);
        GXPosition3f32(x1, ey + beamH, z1); GXColor4u8(160, 245, 255, 0);
        GXPosition3f32(x1, ey + 0.05f, z1); GXColor4u8(80, 225, 255, 130);
    }
    GXEnd();

    // 3. Hovering tilted golden-cyan energy halo ring.
    const f32 ringY = ey + 2.0f + 0.25f * std::sin(t * 2.4f);
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, kSegs * 6);
    for (int i = 0; i < kSegs; i++) {
        f32 a0 = (2.0f * kPi * i) / kSegs + t * 1.6f;
        f32 a1 = (2.0f * kPi * (i + 1)) / kSegs + t * 1.6f;
        f32 r = 1.45f;
        f32 h = 0.22f;
        f32 tilt0 = 0.35f * std::sin(a0 + t);
        f32 tilt1 = 0.35f * std::sin(a1 + t);
        f32 x0 = ex + std::cos(a0) * r, z0 = ez + std::sin(a0) * r;
        f32 x1 = ex + std::cos(a1) * r, z1 = ez + std::sin(a1) * r;

        GXPosition3f32(x0, ringY + tilt0 - h, z0); GXColor4u8(255, 225, 120, 175);
        GXPosition3f32(x0, ringY + tilt0 + h, z0); GXColor4u8(110, 240, 255, 175);
        GXPosition3f32(x1, ringY + tilt1 + h, z1); GXColor4u8(110, 240, 255, 175);

        GXPosition3f32(x0, ringY + tilt0 - h, z0); GXColor4u8(255, 225, 120, 175);
        GXPosition3f32(x1, ringY + tilt1 + h, z1); GXColor4u8(110, 240, 255, 175);
        GXPosition3f32(x1, ringY + tilt1 - h, z1); GXColor4u8(255, 225, 120, 175);
    }
    GXEnd();

    // Restore opaque state.
    GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

static void drawCallback(nw4r::g3d::ScnProc* proc, bool opa) {
    if (!opa) return;
    CaveSession* session = static_cast<CaveSession*>(proc->GetUserData());
    if (session == nullptr || !session->visible || session->scene == nullptr) return;
    if (getScnRootPtr(session->scene)->mInBloomPass != 0) return;

    CView* view = CView::getCurrentView();
    CScn* curScene = CScn::getCurrentScene();
    if (view == nullptr || curScene == nullptr) return;
    CScnItemCamera* cam = curScene->findViewCamera(view);
    if (cam == nullptr) return;

    ml::CMat34 viewMtx = cam->mTransform.mLocalMat;
    PSMTXInverse(viewMtx.m, viewMtx.m);

    GXSetCurrentMtx(GX_PNMTX0);
    GXLoadPosMtxImm(viewMtx.m, GX_PNMTX0);

    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    // Cave triangles are CCW when viewed from inside; GX front-face is CW, so culling
    // GX_CULL_FRONT keeps all interior faces visible while culling exterior backsides.
    GXSetCullMode(GX_CULL_FRONT);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GXSetColorUpdate(GX_TRUE);
    GXSetAlphaUpdate(GX_TRUE);
    GXSetZCompLoc(GX_TRUE);

    // Hazy steel-blue cavern mist matching vanilla Tephra Cave (ma0201) tunnel & cavern depth.
    GXColor fogColor = {48, 64, 84, 255};
    GXSetFog(GX_FOG_PERSP_LIN, fogColor, 18.0f, 115.0f, cam->mNearZ, cam->mFarZ);

    const auto& verts = session->data.vertices;
    const auto& idxs = session->data.indices;

    // Pass 1: Unified cave mesh with seamless per-vertex gravel-to-rock blending.
    if (!idxs.empty()) {
        const bool hasFloor = bindTextureByIndex(session->mapResData, session->floorTexIndex, GX_TEXMAP0, 0);
        const bool hasWall = bindTextureByIndex(session->mapResData, session->wallTexIndex, GX_TEXMAP1, 1);
        if (hasFloor && hasWall) {
            setupBlendedCaveTev();
            submitTriangles(verts, idxs, 0, idxs.size(), 2);
        } else {
            setupRockTev(hasFloor || hasWall);
            submitTriangles(verts, idxs, 0, idxs.size(), (hasFloor || hasWall) ? 1 : 0);
        }
    }

    // Pass 2: Tephra-style tripod work lanterns (dark iron tripods + glowing amber lamps).
    if (!session->data.crystalIndices.empty()) {
        setupRockTev(false);
        submitTriangles(session->data.crystalVertices, session->data.crystalIndices, 0,
                        session->data.crystalIndices.size(), 0);
    }

    // Pass 3: Animated exit warp portal in the farthest cavern room.
    drawExitPortal(*session);
}

// Helper for collecting LOD prop candidates and their containing box paths.
struct LodPropCandidate {
    u16 elemIdx;
    u16 typeIdx;
    bool inBlock;
    std::vector<u16> boxPath;
};

static void collectLodCandidatesRecursive(LODFileHeader* file, LODBoxElem* boxes, LODElemDesc* elems,
                                          LODTypeDesc* types, u16 boxIdx, std::vector<u16>& path,
                                          std::vector<u8>& visitedBoxes, std::vector<u8>& seenElems,
                                          std::vector<LodPropCandidate>& out) {
    if (boxIdx >= visitedBoxes.size() || visitedBoxes[boxIdx]) return;
    visitedBoxes[boxIdx] = 1;
    path.push_back(boxIdx);

    LODBoxElem& box = boxes[boxIdx];
    if (box.mElemListOffset != 0) {
        LODTypedElemList* list = file->getData<LODTypedElemList>(box.mElemListOffset);
        u16 count = list->mCount;
        for (u16 i = 0; i < count; i++) {
            u16 eIdx = list->mEntries[i].mElem;
            u16 tIdx = list->mEntries[i].mType;
            if (eIdx >= file->mElemCount || tIdx >= file->mTypeCount) continue;
            if (seenElems[eIdx]) continue;

            const LODElemDesc& ed = elems[eIdx];
            const LODTypeDesc& td = types[tIdx];
            // Select static, small-to-medium decorative props (mushrooms, crystals, cave flora, rocks).
            if (ed.mFrameCount != 0) continue;
            if ((ed.mFlags & (LODElemDesc::FLAG_MOVING | LODElemDesc::FLAG_HAS_GROUPS)) != 0) continue;
            if (ed.mRadius < 0.35f || ed.mRadius > 4.2f) continue;

            seenElems[eIdx] = 1;
            LodPropCandidate cand{};
            cand.elemIdx = eIdx;
            cand.typeIdx = tIdx;
            cand.inBlock = (td.mFlags & LODTypeDesc::FLAG_IN_BLOCK) != 0;
            cand.boxPath = path;
            out.push_back(std::move(cand));
        }
    }

    if (box.mBoxListOffset != 0) {
        LODIndexList* children = file->getData<LODIndexList>(box.mBoxListOffset);
        u16 childCount = children->mCount;
        for (u16 i = 0; i < childCount; i++) {
            collectLodCandidatesRecursive(file, boxes, elems, types, children->mEntries[i], path,
                                          visitedBoxes, seenElems, out);
        }
    }

    path.pop_back();
}

} // namespace

bool shouldReplaceMap(u32 mapId, u32 areaId) {
    return mapId == kMapId && areaId == kAreaId;
}

void setPendingSeed(u32 seed) {
    sHasPendingSeed = true;
    sPendingSeed = seed;
    sFloorOffset = 0;
    sPortalDescent = false;
}

void forgetFloor() {
    sHasPendingSeed = false;
    sPendingSeed = 0;
    sLastBaseSeed = 0;
    sFloorOffset = 0;
    sPortalDescent = false;
}

void* attachMap(CScn* scn, nw4r::g3d::ResFileData* mapResData, u32 mapId, u32 areaId) {
    release();
    if (!shouldReplaceMap(mapId, areaId) || scn == nullptr) {
        return nullptr;
    }

    u32 seed = 0;
    if (sHasPendingSeed) {
        sHasPendingSeed = false;
        sFloorOffset = 0;
        if (sPendingSeed == 0) {
            seed = static_cast<u32>(OSGetTime() ^ (OSGetTime() >> 17));
            if (seed == 0) seed = 1u;
        } else {
            seed = sPendingSeed;
        }
        sLastBaseSeed = static_cast<int>(seed);
    } else {
        int baseSeed = monado::config::getProceduralCaveSeed();
        if (!sPortalDescent) {
            sFloorOffset = 0;
        }
        sPortalDescent = false;
        if (baseSeed == 0) {
            seed = static_cast<u32>(OSGetTime() ^ (OSGetTime() >> 17)) + sFloorOffset * 997u;
            if (seed == 0) seed = 1u;
        } else {
            if (baseSeed != sLastBaseSeed) {
                sLastBaseSeed = baseSeed;
                sFloorOffset = 0;
            }
            seed = static_cast<u32>(baseSeed) + sFloorOffset;
        }
    }

    auto session = std::make_unique<CaveSession>();
    session->data = generateCave(seed);
    session->scene = scn;
    session->mapResData = mapResData;
    pickRockTextures(mapResData, &session->floorTexIndex, &session->wallTexIndex);
    session->visible = true;

    u32 size = 0;
    nw4r::g3d::ScnProc* proc = nw4r::g3d::ScnProc::Construct(
        getScnAllocP(scn), &size, &drawCallback, true, false, 0);
    if (proc != nullptr) {
        proc->SetUserData(session.get());
        proc->SetPriorityDrawOpa(scenery_lamps::PRIORITY_SCENERY);
        nw4r::g3d::ScnGroup* group = getScnGroupChild(scn, 8);
        group->PushBack(proc);
        session->proc = proc;
    }

    OSReport("[ProceduralCave] Floor %u (seed=%u): %zu rooms, %zu verts, %zu tris (floor=%u), "
             "%zu crystal tris, %zu propSpots, spawn=(%.2f, %.2f, %.2f), exit=(%.2f, %.2f, %.2f), "
             "tex=(floor:%d, wall:%d)\n",
             sFloorOffset + 1, seed, session->data.rooms.size(), session->data.vertices.size(),
             session->data.indices.size() / 3, session->data.floorIndexCount / 3,
             session->data.crystalIndices.size() / 3, session->data.propSpots.size(),
             session->data.spawnX, session->data.spawnY, session->data.spawnZ,
             session->data.exitX, session->data.exitY, session->data.exitZ,
             session->floorTexIndex, session->wallTexIndex);

    sSession = std::move(session);
    return sSession->data.wpoiBlob.data();
}

void patchLodData(void* lodData) {
    if (sSession == nullptr || lodData == nullptr) return;
    LODFileHeader* file = static_cast<LODFileHeader*>(lodData);
    if (file->mMagic != LODFileHeader::MAGIC || file->mElemCount == 0 || file->mBoxOffset == 0) {
        return;
    }

    LODElemDesc* elems = file->getData<LODElemDesc>(file->mElemOffset);
    LODTypeDesc* types = file->getData<LODTypeDesc>(file->mTypeOffset);
    LODBoxElem* boxes = file->getData<LODBoxElem>(file->mBoxOffset);

    // Collect candidate prop elements by walking the LODBoxElem tree from box 0.
    std::vector<u8> visitedBoxes(4096, 0);
    std::vector<u8> seenElems(file->mElemCount, 0);
    std::vector<u16> path;
    std::vector<LodPropCandidate> allCandidates;
    collectLodCandidatesRecursive(file, boxes, elems, types, 0, path, visitedBoxes, seenElems, allCandidates);

    // Prefer non-block props (instant rendering, zero async streaming), falling back to all if few.
    std::vector<LodPropCandidate> candidates;
    for (const auto& c : allCandidates) {
        if (!c.inBlock) candidates.push_back(c);
    }
    if (candidates.size() < 20) {
        candidates = std::move(allCandidates);
    }

    // Move all vanilla LOD elements far underground and strip collision flags so none float in the void.
    for (u32 i = 0; i < file->mElemCount; i++) {
        elems[i].mPos.x = 0.0f;
        elems[i].mPos.y = -9999.0f;
        elems[i].mPos.z = 0.0f;
        elems[i].mFlags = static_cast<u16>(elems[i].mFlags & ~LODElemDesc::FLAG_HAS_COLI);
    }

    if (candidates.empty() || sSession->data.propSpots.empty()) {
        OSReport("[ProceduralCave] LOD patch: 0 props placed (candidates=%zu)\n", candidates.size());
        return;
    }

    // Place diverse Tephra Cave props (at most 3 of any single LOD type so no prop spams the cave).
    std::vector<u8> activeBoxes(visitedBoxes.size(), 0);
    std::vector<u32> typeCounts(file->mTypeCount, 0);
    std::vector<const LodPropCandidate*> chosen;
    chosen.reserve(sSession->data.propSpots.size());
    for (const auto& c : candidates) {
        if (chosen.size() >= sSession->data.propSpots.size()) break;
        if (c.typeIdx < typeCounts.size() && typeCounts[c.typeIdx] >= 3) continue;
        if (c.typeIdx < typeCounts.size()) typeCounts[c.typeIdx]++;
        chosen.push_back(&c);
    }

    const size_t placeCount = std::min(sSession->data.propSpots.size(), chosen.size());
    for (size_t i = 0; i < placeCount; i++) {
        const CavePropSpot& spot = sSession->data.propSpots[i];
        const LodPropCandidate& cand = *chosen[i];
        LODElemDesc& ed = elems[cand.elemIdx];

        // Estimate original scale from rotation matrix columns, clamped to a safe range.
        f32 c0 = std::sqrt(ed.mMtx[0] * ed.mMtx[0] + ed.mMtx[3] * ed.mMtx[3] + ed.mMtx[6] * ed.mMtx[6]);
        f32 c1 = std::sqrt(ed.mMtx[1] * ed.mMtx[1] + ed.mMtx[4] * ed.mMtx[4] + ed.mMtx[7] * ed.mMtx[7]);
        f32 origScale = std::clamp(0.5f * (c0 + c1), 0.55f, 1.5f);
        f32 s = origScale * spot.scale;
        f32 cs = std::cos(spot.yaw) * s;
        f32 sn = std::sin(spot.yaw) * s;

        ed.mPos.x = spot.x;
        ed.mPos.y = spot.y - 0.05f;
        ed.mPos.z = spot.z;

        ed.mMtx[0] = cs;   ed.mMtx[1] = 0.0f; ed.mMtx[2] = sn;
        ed.mMtx[3] = 0.0f; ed.mMtx[4] = s;    ed.mMtx[5] = 0.0f;
        ed.mMtx[6] = -sn;  ed.mMtx[7] = 0.0f; ed.mMtx[8] = cs;

        for (u16 bIdx : cand.boxPath) {
            if (bIdx < activeBoxes.size()) {
                activeBoxes[bIdx] = 1;
            }
        }
    }

    // Expand every LODBoxElem on the path to a placed prop so LODManager always visits them inside the cave.
    for (size_t b = 0; b < activeBoxes.size(); b++) {
        if (!activeBoxes[b]) continue;
        boxes[b].mMin.x = -96.0f;
        boxes[b].mMin.y = -32.0f;
        boxes[b].mMin.z = -96.0f;
        boxes[b].mMax.x = 96.0f;
        boxes[b].mMax.y = 48.0f;
        boxes[b].mMax.z = 96.0f;
    }

    OSReport("[ProceduralCave] Patched Tephra Cave .lod: placed %zu/%zu props (from %u total elems)\n",
             placeCount, sSession->data.propSpots.size(), static_cast<u32>(file->mElemCount));
}

void relocatePopPoints() {
    if (sSession == nullptr || sSession->popPointsRelocated) return;
    cf::CfPopManager* pop = cf::CfPopManager::getInstance();
    if (pop == nullptr || pop->mPoints.size() == 0) return;

    // Collect regular non-named, non-boss, non-child-only Tephra Cave enemy spawn points.
    std::vector<CfPopPoint> regularPoints;
    for (u32 i = 0; i < pop->mPoints.size(); i++) {
        const CfPopPoint& pt = pop->mPoints[i];
        if ((pt.mFlags & (CfPopPoint::FLAG_NAMED_KIND | CfPopPoint::FLAG_LARGE_FILES)) != 0) continue;
        if ((pt.mEneType & CfPopPoint::ENE_BY_CHILD_ONLY) != 0) continue;
        regularPoints.push_back(pt);
    }

    pop->mPoints.clear();
    if (regularPoints.empty() || sSession->data.rooms.size() <= 1) {
        sSession->popPointsRelocated = true;
        return;
    }

    // Assign one Tephra Cave enemy pack to each cavern room (skipping Room 0 so spawn is safe).
    const size_t roomCount = sSession->data.rooms.size();
    u32 placed = 0;
    for (size_t rIdx = 1; rIdx < roomCount; rIdx++) {
        const CaveRoom& room = sSession->data.rooms[rIdx];
        size_t pick = ((rIdx - 1) * 3 + (sSession->data.seed % regularPoints.size())) % regularPoints.size();
        CfPopPoint pt = regularPoints[pick];
        // Slightly offset from the exit portal if this is the exit room.
        f32 ox = (static_cast<int>(rIdx) == sSession->data.exitRoomIndex) ? 3.0f : 0.0f;
        f32 oz = (static_cast<int>(rIdx) == sSession->data.exitRoomIndex) ? 2.5f : 0.0f;
        f32 wx = room.worldX + ox;
        f32 wz = room.worldZ + oz;
        f32 wy = sSession->data.sampleFloorY(wx, wz);

        pt.mPos = ml::CVec3(wx, wy + 0.25f, wz);
        pt.mRadius = 3.2f;
        pt.mEneType &= ~CfPopPoint::ENE_SAME_HEIGHT;
        pt.mPopType &= ~(CfPopPoint::POP_OWN_RANGE | CfPopPoint::POP_OWN_RANGE_DELAYED);
        pt.reset();
        pop->mPoints.push_back(pt);
        placed++;
    }

    cf::CfPopManager::requestScan(1);
    sSession->popPointsRelocated = true;
    OSReport("[ProceduralCave] Relocated %u Tephra Cave enemy packs into cavern rooms\n", placed);
}

void update() {
    if (sSession == nullptr) return;
    if (sSession->scene != nullptr) {
        sSession->animTime += sSession->scene->getFrameDelta() / 30.0f;
    }
    sSession->framesInCave++;

    // Fallback in case CfPopManager::loadPoints() ran before attachMap().
    if (!sSession->popPointsRelocated) {
        relocatePopPoints();
    }

    cf::CfObjectMove* p0 = cf::CfGameManager::getPlayer(0);
    if (p0 == nullptr) return;

    // Ensure Player 0 and party land inside Room 0 on entry (even when a map script moves them
    // to Tephra Cave's vanilla entry point, or if they ever fall below the cave floor).
    if (sSession->framesInCave <= 90 || p0->mPos.y < -45.0f) {
        int gx = static_cast<int>(std::floor((p0->mPos.x - CaveData::kOriginX) / CaveData::kCellSize));
        int gz = static_cast<int>(std::floor((p0->mPos.z - CaveData::kOriginZ) / CaveData::kCellSize));
        if (!sSession->data.isOpen(gx, gz) || p0->mPos.y < -45.0f) {
            ml::CVec3 safePos(sSession->data.spawnX, sSession->data.spawnY + 0.25f, sSession->data.spawnZ);
            p0->warp(&safePos);
            for (int i = 1; i < 3; i++) {
                if (cf::CfObjectMove* ally = cf::CfGameManager::getPlayer(i)) {
                    ml::CVec3 allyPos(sSession->data.spawnX + (i == 1 ? 1.5f : -1.5f),
                                      sSession->data.spawnY + 0.25f,
                                      sSession->data.spawnZ - 1.5f);
                    ally->warp(&allyPos);
                }
            }
            if (cf::CfCam* cam = cf::CfGameManager::getCamera()) {
                cam->resetView(0);
            }
        }
    }

    // Check procedural room landmarks: show entry banner on arrival and discover new caverns
    // through CUIWindowManager so banners are tracked and closed cleanly on map transitions.
    if (!sSession->warping && !cf::CfGameManager::isInBattle() && sSession->scene != nullptr &&
        CUIWindowManager::spInstance != nullptr) {
        if (sSession->framesInCave == 45 && !sSession->data.landmarks.empty()) {
            CUIWindowManager::createLandTelop(kLandmarkIdBase, CMenuLandTelop::TELOP_MODE_SYSWIN);
        } else if (sSession->framesInCave > 60) {
            for (size_t i = 0; i < sSession->data.landmarks.size(); i++) {
                CaveLandmark& lm = sSession->data.landmarks[i];
                if (lm.discovered) continue;
                f32 ldx = p0->mPos.x - lm.x;
                f32 ldz = p0->mPos.z - lm.z;
                if (ldx * ldx + ldz * ldz <= lm.triggerRadius * lm.triggerRadius) {
                    lm.discovered = true;
                    CUIWindowManager::createLandTelop(static_cast<u32>(kLandmarkIdBase + i),
                                                      CMenuLandTelop::TELOP_MODE_SYSWIN);
                    OSReport("[ProceduralCave] Discovered landmark %zu: %s\n", i, lm.name.c_str());
                    break;
                }
            }
        }
    }

    // Check if Player 0 stepped into the Exit Warp Portal to descend to the next floor.
    if (!sSession->warping && sSession->framesInCave > 60 && !cf::CfGameManager::isInBattle()) {
        f32 dx = p0->mPos.x - sSession->data.exitX;
        f32 dy = p0->mPos.y - sSession->data.exitY;
        f32 dz = p0->mPos.z - sSession->data.exitZ;
        if (dx * dx + dz * dz < 2.2f * 2.2f && std::fabs(dy) < 2.5f) {
            sSession->warping = true;
            sFloorOffset++;
            sPortalDescent = true;
            OSReport("[ProceduralCave] Exit portal triggered! Descending to Floor %u (seed=%u)\n",
                     sFloorOffset + 1, static_cast<u32>(sLastBaseSeed) + sFloorOffset);
            ml::CVec3 nextSpawn(0.0f, 1.5f, 0.0f);
            cf::CfGameManager::jumpMapFromField(kMapId, kAreaId, &nextSpawn, nullptr, 0.0f);
        }
    }
}

bool isActive() {
    return sSession != nullptr;
}

TPLPalette* getMiniMapTpl() {
    if (sSession == nullptr || sSession->data.miniMapTpl.empty()) {
        return nullptr;
    }
    return reinterpret_cast<TPLPalette*>(sSession->data.miniMapTpl.data());
}

f32 getMiniMapScale() {
    return CaveData::kMiniMapScale;
}

f32 getMiniMapWorldSpan() {
    return CaveData::kMiniMapWorldSpan;
}

size_t getLandmarkCount() {
    return sSession != nullptr ? sSession->data.landmarks.size() : 0;
}

bool getLandmarkInfo(size_t index, f32* outX, f32* outY, f32* outZ,
                     u8* outCategory, bool* outDiscovered, const char** outName) {
    if (sSession == nullptr || index >= sSession->data.landmarks.size()) {
        return false;
    }
    const CaveLandmark& lm = sSession->data.landmarks[index];
    if (outX) *outX = lm.x;
    if (outY) *outY = lm.y;
    if (outZ) *outZ = lm.z;
    if (outCategory) *outCategory = lm.category;
    if (outDiscovered) *outDiscovered = lm.discovered;
    if (outName) *outName = lm.name.c_str();
    return true;
}

void setVisible(bool visible) {
    if (sSession != nullptr) {
        sSession->visible = visible;
    }
}

void release() {
    if (sSession == nullptr) {
        return;
    }
    if (sSession->proc != nullptr) {
        if (sSession->scene != nullptr) {
            nw4r::g3d::ScnGroup* group = getScnGroupChild(sSession->scene, 8);
            if (group != nullptr && group->Size() != 0) {
                group->Remove(sSession->proc);
            }
        }
        sSession->proc->Destroy();
        sSession->proc = nullptr;
    }
    sSession.reset();
}

} // namespace procedural_cave

namespace monado {
namespace procedural_cave_bridge {
namespace {
std::atomic<bool> sTeleportPending{false};
std::atomic<uint32_t> sTeleportSeed{1337};
} // namespace

void requestTeleport(uint32_t seed) {
    sTeleportSeed.store(seed, std::memory_order_relaxed);
    sTeleportPending.store(true, std::memory_order_release);
}

bool consumeTeleport(uint32_t* outSeed) {
    if (!sTeleportPending.exchange(false, std::memory_order_acq_rel)) {
        return false;
    }
    if (outSeed != nullptr) {
        *outSeed = sTeleportSeed.load(std::memory_order_relaxed);
    }
    return true;
}

} // namespace procedural_cave_bridge
} // namespace monado
