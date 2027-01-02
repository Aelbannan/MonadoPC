#include "kyoshin/cf/ArtCancelVfx.hpp"

#include "kyoshin/cf/ArtCancelRules.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "monado/profiles.hpp"
#include "monolib/math.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/IScnRender.hpp"

#include <nw4r/math.h>
#include <revolution/GX.h>
#include <revolution/MTX.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace cf::art_cancel_vfx {
namespace {

using Vec = nw4r::math::VEC3;

constexpr f32 kTwoPi = 6.28318530717958647692f;
constexpr int kSegments = 48;
constexpr f32 kTowardCameraBias = 0.55f;

constexpr GXColor kCoreColor = {215, 253, 255, 255};
constexpr GXColor kGlowColor = {24, 215, 255, 255};
constexpr GXColor kInnerColor = {70, 238, 255, 255};

struct ActiveRing {
    bool active = false;
    bool justSpawned = false;
    u32 actorId = 0;
    f32 heightOffset = 1.0f;
    s32 frame = 0;
    Vec pos{0.0f, 0.0f, 0.0f};
};

constexpr size_t kMaxRings = 4;
std::array<ActiveRing, kMaxRings> sRings{};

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

void putVertex(const Vec& p, const GXColor& c, f32 alpha) {
    GXPosition3f32(p.x, p.y, p.z);
    GXColor4u8(c.r, c.g, c.b, static_cast<u8>(static_cast<f32>(c.a) * std::clamp(alpha, 0.0f, 1.0f)));
}

void drawBillboardRingBand(const Vec& center, const Vec& right, const Vec& up,
                           f32 radius, f32 halfWidth, const GXColor& color, f32 alpha) {
    if (alpha <= 0.001f || halfWidth <= 0.0001f) {
        return;
    }
    const auto pointOn = [&](int segment, f32 r) {
        const f32 angle = kTwoPi * static_cast<f32>(segment) / static_cast<f32>(kSegments);
        const f32 ca = std::cos(angle) * r;
        const f32 sa = std::sin(angle) * r;
        return Vec(center.x + right.x * ca + up.x * sa,
                   center.y + right.y * ca + up.y * sa,
                   center.z + right.z * ca + up.z * sa);
    };

    const f32 innerR = std::max(0.01f, radius - halfWidth);
    const f32 outerR = radius + halfWidth;

    GXBegin(GX_TRIANGLES, GX_VTXFMT0, kSegments * 12);
    for (int i = 0; i < kSegments; ++i) {
        const Vec m0 = pointOn(i, radius);
        const Vec m1 = pointOn(i + 1, radius);
        const Vec in0 = pointOn(i, innerR);
        const Vec in1 = pointOn(i + 1, innerR);
        const Vec out0 = pointOn(i, outerR);
        const Vec out1 = pointOn(i + 1, outerR);

        // Inner half (center bright -> inner edge transparent)
        putVertex(m0, color, alpha);
        putVertex(in0, color, 0.0f);
        putVertex(in1, color, 0.0f);
        putVertex(m0, color, alpha);
        putVertex(in1, color, 0.0f);
        putVertex(m1, color, alpha);

        // Outer half (center bright -> outer edge transparent)
        putVertex(m0, color, alpha);
        putVertex(out0, color, 0.0f);
        putVertex(out1, color, 0.0f);
        putVertex(m0, color, alpha);
        putVertex(out1, color, 0.0f);
        putVertex(m1, color, alpha);
    }
    GXEnd();
}

Vec shiftTowardCamera(const Vec& point, const Vec& eye, f32 bias) {
    const Vec d(eye.x - point.x, eye.y - point.y, eye.z - point.z);
    const f32 dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (dist <= 0.001f) {
        return point;
    }
    const f32 step = std::min(bias, dist * 0.45f) / dist;
    return Vec(point.x + d.x * step, point.y + d.y * step, point.z + d.z * step);
}

class WorldRingRenderer : public IScnRender {
public:
    virtual void cbRenderBefore(CScn* scene) override;
    virtual bool isInWorld() const override { return true; }

    void setRegistered(bool wanted) {
        if (mRegistered == wanted) {
            return;
        }
        if (gmScene == nullptr) {
            mRegistered = false;
            return;
        }
        mRegistered = wanted;
        if (wanted) {
            gmScene->addRenderCB(this, 1, 0);
        } else {
            gmScene->removeRenderCB(this);
        }
    }

private:
    bool mRegistered = false;
};

WorldRingRenderer& getRenderer() {
    static WorldRingRenderer renderer;
    return renderer;
}

void WorldRingRenderer::cbRenderBefore(CScn*) {
    if ((gmPauseFlags & PAUSE_FLAG_EXITING) != 0 ||
        (gmGameFlags & GAME_MASK_REALTIME_EVENT) != 0 ||
        !monado::profiles::isEnhanced()) {
        return;
    }
    if (gmScene == nullptr) {
        return;
    }

    bool anyActive = false;
    for (const auto& ring : sRings) {
        if (ring.active) {
            anyActive = true;
            break;
        }
    }
    if (!anyActive) {
        return;
    }

    const CScnItemCamera* camera = gmScene->findViewCamera(gmCurrentView);
    if (camera == nullptr) {
        return;
    }

    const ml::CMat34& camWorld = camera->mTransform.mLocalMat;
    ml::CMat34 view = camWorld;
    PSMTXInverse(view.mtx, view.mtx);

    const Vec right(camWorld.m[0][0], camWorld.m[1][0], camWorld.m[2][0]);
    const Vec up(camWorld.m[0][1], camWorld.m[1][1], camWorld.m[2][1]);
    const Vec eye(camWorld.m[0][3], camWorld.m[1][3], camWorld.m[2][3]);

    GXSetProjection(camera->mProjMtx2.mtx, GX_PERSPECTIVE);
    GXLoadPosMtxImm(view.mtx, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetNumIndStages(0);
    GXSetCullMode(GX_CULL_NONE);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    setupVertexColors();

    for (const auto& ring : sRings) {
        if (!ring.active) {
            continue;
        }
        const auto sample = cf::art_cancel::sampleWorldRing(ring.frame);
        if (!sample.active) {
            continue;
        }
        const Vec center = shiftTowardCamera(ring.pos, eye, kTowardCameraBias);
        drawBillboardRingBand(center, right, up, sample.radius, sample.glowHalfWidth, kGlowColor, sample.alpha * 0.55f);
        drawBillboardRingBand(center, right, up, sample.radius, sample.coreHalfWidth, kCoreColor, sample.alpha);
        drawBillboardRingBand(center, right, up, sample.innerRadius, sample.coreHalfWidth * 0.70f, kInnerColor, sample.innerAlpha);
    }

    GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

} // namespace

void trigger(CfObjectActor* actor) {
    if (actor == nullptr || !monado::profiles::isEnhanced()) {
        return;
    }

    ActiveRing* slot = nullptr;
    for (auto& ring : sRings) {
        if (!ring.active) {
            slot = &ring;
            break;
        }
    }
    if (slot == nullptr) {
        // Reuse the oldest ring if all slots are active simultaneously.
        slot = &sRings[0];
        for (auto& ring : sRings) {
            if (ring.frame > slot->frame) {
                slot = &ring;
            }
        }
    }

    const ml::CVec3* actorPos = actor->getPosVector();
    const f32 heightOffset = (actor->mDataIndex == cf::CHARA_RIKI) ? 0.65f : 1.0f;

    slot->active = true;
    slot->justSpawned = true;
    slot->actorId = actor->mObjectId;
    slot->heightOffset = heightOffset;
    slot->frame = 0;
    if (actorPos != nullptr) {
        slot->pos = Vec(actorPos->x, actorPos->y + heightOffset, actorPos->z);
    }

    getRenderer().setRegistered(true);
}

void update() {
    bool anyActive = false;
    for (auto& ring : sRings) {
        if (!ring.active) {
            continue;
        }
        if (ring.justSpawned) {
            ring.justSpawned = false;
        } else {
            ring.frame++;
        }
        if (ring.frame >= cf::art_cancel::kWorldRingDurationFrames) {
            ring.active = false;
            continue;
        }
        if (ring.actorId != 0) {
            if (CfObject* obj = findObjectById(static_cast<int>(ring.actorId))) {
                if (const ml::CVec3* actorPos = obj->getPosVector()) {
                    ring.pos = Vec(actorPos->x, actorPos->y + ring.heightOffset, actorPos->z);
                }
            }
        }
        anyActive = true;
    }
    getRenderer().setRegistered(anyActive);
}

void reset() {
    for (auto& ring : sRings) {
        ring = ActiveRing{};
    }
    getRenderer().setRegistered(false);
}

} // namespace cf::art_cancel_vfx
