#include "monolib/mpfsys/MPFDrawBillboard.hpp"
#include "monolib/mpfsys/MPFDrawCross.hpp"
#include "monolib/mpfsys/MPFDrawBillLayTex.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"
#include "monolib/mpfsys/MpfLayerDrawer.hpp"
#include "monolib/mpfsys/GrassShape.hpp"
#include "monolib/mpfsys/RootShade.hpp"
#include "monolib/coli/ColiQueryState.hpp"

#include <revolution/GX.h>
#include <revolution/MTX.h>
#include <nw4r/math/math_types.h>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

struct MPFDrawBillData {
    enum Flags {
        FLAG_TRANSLUCENT = 1 << 0,
        FLAG_SWAYS = 1 << 1, // with the chains of chainSet
        FLAG_FLIP = 1 << 2,  // upside down
        FLAG_SECOND_AMBIENT = 1 << 3
    };

    monado::be_f32 halfWidth;             // 0x00
    monado::be_f32 height;                // 0x04
    u8 gap08[4];               // 0x08
    monado::be_s16 texIndex;              // 0x0C
    u8 fogIndex;               // 0x0E see MpfDrawState::setFogIndex
    u8 chainSet;             // 0x0F
    u8 texCoords[4];           // 0x10 texture coordinate index of each corner
    monado::be_u32 flags;                 // 0x14
    monado::be_f32 lodBias;               // 0x18
    monado::be_f32 heightSpread;          // 0x1C how much the variants differ in height, as a fraction of it
};

struct MPFDrawBillIndexList {
    u32 entries[1];            // 0x00: number of entries (itself included), then the elements
};

struct MPFDrawBillPair {
    u32 index;
    f32 alpha;
};

struct MPFDrawBillPairList {
    u32 count;
    MPFDrawBillPair pairs[1];
};

bool mpfsys::isSolidBillboard(const void* billboard) {
    return !(static_cast<const MPFDrawBillData*>(billboard)->flags & MPFDrawBillData::FLAG_TRANSLUCENT);
}

// PC version. For the setting better_grass, before a list of billboards; null while it is off.
static mpfsys::GrassShape* setupPlantShape(const MPFDrawBillData* billboard) {
    mpfsys::GrassShape* shape = MpfLayerDrawer::getPlantShape();
    if (shape != nullptr) {
        const bool canLean = (billboard->flags & MPFDrawBillData::FLAG_SWAYS) && !(billboard->flags & MPFDrawBillData::FLAG_FLIP);
        shape->setPlants(billboard->height, canLean, MpfLayerDrawer::getPlantRange());
    }
    return shape;
}

// Two corners at the top, with those below them.
static void shapePlant(const mpfsys::GrassShape* shape, const ml::CVec3& pos, const nw4r::math::VEC3& root0,
                       const nw4r::math::VEC3& root1, nw4r::math::VEC3& tip0, nw4r::math::VEC3& tip1) {
    if (shape != nullptr) {
        const mpfsys::GrassShape::Lean lean = shape->getPlantLean(pos);
        const f32 growth = shape->getPlantGrowth(pos);
        shape->shapeTip(lean, growth, root0, tip0);
        shape->shapeTip(lean, growth, root1, tip1);
    }
}

// Texture coordinates of the corners; every second billboard is mirrored.
const u32 sBillCornerOrder[4] = {0, 1, 2, 3}; // name-guess
const u32 sBillCornerOrderFlipped[4] = {3, 2, 1, 0}; // name-guess

namespace {

inline void writeBeF32(u8* dst, f32 v) {
    u32 bits;
    std::memcpy(&bits, &v, sizeof(bits));
    dst[0] = static_cast<u8>(bits >> 24);
    dst[1] = static_cast<u8>(bits >> 16);
    dst[2] = static_cast<u8>(bits >> 8);
    dst[3] = static_cast<u8>(bits);
}

inline void writePlantVtx(u8*& dst, f32 x, f32 y, f32 z, const monado::be_u16* color, u8 tc) {
    writeBeF32(dst + 0, x);
    writeBeF32(dst + 4, y);
    writeBeF32(dst + 8, z);
    std::memcpy(dst + 12, color, 2);
    dst[14] = tc;
    dst += 15;
}

// Page-based arena so pointers passed to GXCallDisplayList never move on growth.
class PlantArena {
public:
    static constexpr u32 kPageSize = 256 * 1024;

    void reset() {
        mPage = 0;
        mOffset = 0;
    }

    u8* alloc(u32 size) {
        size = (size + 31u) & ~31u;
        if (mPage < mPages.size() && mOffset + size <= mPages[mPage].size) {
            u8* ptr = mPages[mPage].data.get() + mOffset;
            mOffset += size;
            return ptr;
        }
        if (mOffset > 0) {
            mPage++;
            mOffset = 0;
        }
        while (mPage < mPages.size() && mPages[mPage].size < size) {
            mPage++;
        }
        if (mPage >= mPages.size()) {
            const u32 allocSize = size > kPageSize ? size : kPageSize;
            mPages.push_back({std::unique_ptr<u8[]>(new u8[allocSize]), allocSize});
        }
        u8* ptr = mPages[mPage].data.get();
        mOffset = size;
        return ptr;
    }

private:
    struct Page {
        std::unique_ptr<u8[]> data;
        u32 size;
    };
    std::vector<Page> mPages;
    size_t mPage = 0;
    u32 mOffset = 0;
};

struct RecordedPlantDraw {
    MPFDrawBillData* billboard;
    bool isLayTex;
    const u8* dl;
    u32 dlSize;
};

struct PlantRecording {
    const u8* drawCfg = nullptr;
    std::vector<RecordedPlantDraw> preGrass;
    std::vector<RecordedPlantDraw> postGrass;
};

PlantArena sPlantArena;
std::vector<PlantRecording> sPlantRecordings;
PlantRecording* sActiveRecording = nullptr;
bool sRecordingPostGrass = false;

void recordPlantDraw(MPFDrawBillData* billboard, bool isLayTex, const u8* dl, u32 dlSize) {
    if (sActiveRecording == nullptr || dlSize == 0) {
        return;
    }
    auto& dst = sRecordingPostGrass ? sActiveRecording->postGrass : sActiveRecording->preGrass;
    dst.push_back({billboard, isLayTex, dl, dlSize});
}

} // namespace

namespace mpfsys {

MPFDrawBillLayTex* MPFDrawBillLayTex::getInstance() {
    static MPFDrawBillLayTex instance;
    return &instance;
}

} // namespace mpfsys

// Fog and ambient light of a billboard.
static inline void setupBillLight(const MPFDrawBillData* billboard) { // name-guess
    mpfsys::MpfDrawState::setFogIndex(billboard->fogIndex);
    if (billboard->flags & MPFDrawBillData::FLAG_SECOND_AMBIENT) {
        mpfsys::MpfDrawState::applyAmbient();
    } else {
        mpfsys::MpfDrawState::resetAmbient();
    }
}

// The billboard is drawn a second time, with texture map 1 and added to the first.
static inline void setupSecondPass() { // name-guess
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_NOOP);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR0A0);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ONE, GX_CC_TEXC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    mpfsys::MpfDrawState::setFogIndex(0);
}

// Corner offsets of a billboard facing the camera: the two at the ground, then the two at the top. When it sways or
// its height varies there is a pair at the top for every variant.
void calcBillCorners(MPFDrawBillData* billboard, ml::CVec3* positions) {
    f32 height = billboard->height;
    if (billboard->flags & MPFDrawBillData::FLAG_FLIP) {
        height = -height;
    }

    if (billboard->flags & MPFDrawBillData::FLAG_SWAYS) {
        ml::CVec3 topRight;
        ml::CVec3 topLeft;
        ml::CVec3 right;
        ml::CVec3 left;
        left.set(-billboard->halfWidth, 0.0f, 0.0f);
        right.set(billboard->halfWidth, 0.0f, 0.0f);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, left, positions[0]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, right, positions[1]);

        if (billboard->heightSpread) {
            MpfSwayChain* chains = sMpfsysDrawState->getChains(billboard->chainSet);
            f32 v = 1.0f;
            f32 step = billboard->heightSpread * getVariantInvCount();
            v = v - 0.5f * billboard->heightSpread + 0.5f * step;
            for (int i = 0; i < getVariantCount(); i++) {
                topLeft.set(-billboard->halfWidth, height * v, 0.0f);
                topRight.set(billboard->halfWidth, height * v, 0.0f);
                PSMTXMultVec(sMpfCameraRotMatrix.mtx, topLeft, topLeft);
                PSMTXMultVec(sMpfCameraRotMatrix.mtx, topRight, topRight);
                PSMTXMultVec(chains[i].mTipMtx.mtx, topLeft, positions[2 + i * 2]);
                PSMTXMultVec(chains[i].mTipMtx.mtx, topRight, positions[3 + i * 2]);
                v += step;
            }
        } else {
            topLeft.set(-billboard->halfWidth, height, 0.0f);
            topRight.set(billboard->halfWidth, height, 0.0f);
            PSMTXMultVec(sMpfCameraRotMatrix.mtx, topLeft, topLeft);
            PSMTXMultVec(sMpfCameraRotMatrix.mtx, topRight, topRight);
            MpfSwayChain* chains = sMpfsysDrawState->getChains(billboard->chainSet);
            for (int i = 0; i < getVariantCount(); i++) {
                PSMTXMultVec(chains[i].mTipMtx.mtx, topLeft, positions[2 + i * 2]);
                PSMTXMultVec(chains[i].mTipMtx.mtx, topRight, positions[3 + i * 2]);
            }
        }
    } else if (billboard->heightSpread) {
        ml::CVec3 topRight;
        ml::CVec3 topLeft;
        ml::CVec3 right;
        ml::CVec3 left;
        left.set(-billboard->halfWidth, 0.0f, 0.0f);
        right.set(billboard->halfWidth, 0.0f, 0.0f);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, left, positions[0]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, right, positions[1]);
        sMpfsysDrawState->getChains(billboard->chainSet);
        f32 v = 1.0f;
        f32 step = billboard->heightSpread * getVariantInvCount();
        v = v - 0.5f * billboard->heightSpread + 0.5f * step;
        for (int i = 0; i < getVariantCount(); i++) {
            topLeft.set(-billboard->halfWidth, height * v, 0.0f);
            topRight.set(billboard->halfWidth, height * v, 0.0f);
            PSMTXMultVec(sMpfCameraRotMatrix.mtx, topLeft, positions[2 + i * 2]);
            PSMTXMultVec(sMpfCameraRotMatrix.mtx, topRight, positions[3 + i * 2]);
            v += step;
        }
    } else {
        positions[0].x = -billboard->halfWidth;
        positions[0].y = 0.0f;
        positions[0].z = 0.0f;
        positions[1].x = billboard->halfWidth;
        positions[1].y = 0.0f;
        positions[1].z = 0.0f;
        positions[2].x = -billboard->halfWidth;
        positions[2].y = height;
        positions[2].z = 0.0f;
        positions[3].x = billboard->halfWidth;
        positions[3].y = height;
        positions[3].z = 0.0f;
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, positions[0], positions[0]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, positions[1], positions[1]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, positions[2], positions[2]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, positions[3], positions[3]);
    }
}

static std::pair<const u8*, u32> buildAndDrawBillIndexed(MPFDrawBillData* billboard, ml::CVec3* positions,
                                                         MPFDrawBillIndexList* list) {
    const s32 count = list->entries[0];
    if (count <= 1) {
        return {nullptr, 0};
    }
    const mpfsys::GrassShape* shape = setupPlantShape(billboard);
    s32 mask = -1;
    if (!(billboard->flags & MPFDrawBillData::FLAG_SWAYS)) {
        bool flat = !billboard->heightSpread;
        if (flat) {
            mask = 0;
        }
    }

    const u32 vtxCount = static_cast<u32>((count - 1) * 4);
    const u32 rawSize = 3 + vtxCount * 15;
    const u32 alignedSize = (rawSize + 31u) & ~31u;
    u8* dl = sPlantArena.alloc(alignedSize);
    dl[0] = static_cast<u8>(GX_QUADS | GX_VTXFMT0);
    dl[1] = static_cast<u8>(vtxCount >> 8);
    dl[2] = static_cast<u8>(vtxCount & 0xFF);
    u8* dst = dl + 3;

    const u8 tc0 = billboard->texCoords[0];
    const u8 tc1 = billboard->texCoords[1];
    const u8 tc2 = billboard->texCoords[2];
    const u8 tc3 = billboard->texCoords[3];
    const u32* entry = &list->entries[1];
    for (s32 i = 1; i < count; i++, entry++) {
        const u32 value = *entry;
        const monado::be_u16* color = &sMpfElementColors[value];
        const ml::CVec3 elementPosition = sMpfElementPositions[value];
        const u32 first = ((value & MpfVariantIndexMask) << 1 & mask) + 2;
        nw4r::math::VEC3 vertex0(elementPosition.x + positions[0].x, elementPosition.y + positions[0].y,
                                 elementPosition.z + positions[0].z);
        nw4r::math::VEC3 vertex1(elementPosition.x + positions[1].x, elementPosition.y + positions[1].y,
                                 elementPosition.z + positions[1].z);
        nw4r::math::VEC3 vertex2(elementPosition.x + positions[first].x, elementPosition.y + positions[first].y,
                                 elementPosition.z + positions[first].z);
        nw4r::math::VEC3 vertex3(elementPosition.x + positions[first + 1].x,
                                 elementPosition.y + positions[first + 1].y,
                                 elementPosition.z + positions[first + 1].z);
        shapePlant(shape, elementPosition, vertex0, vertex1, vertex2, vertex3);

        if (value & 1) {
            writePlantVtx(dst, vertex0.x, vertex0.y, vertex0.z, color, tc3);
            writePlantVtx(dst, vertex2.x, vertex2.y, vertex2.z, color, tc2);
            writePlantVtx(dst, vertex3.x, vertex3.y, vertex3.z, color, tc1);
            writePlantVtx(dst, vertex1.x, vertex1.y, vertex1.z, color, tc0);
        } else {
            writePlantVtx(dst, vertex0.x, vertex0.y, vertex0.z, color, tc0);
            writePlantVtx(dst, vertex2.x, vertex2.y, vertex2.z, color, tc1);
            writePlantVtx(dst, vertex3.x, vertex3.y, vertex3.z, color, tc2);
            writePlantVtx(dst, vertex1.x, vertex1.y, vertex1.z, color, tc3);
        }
    }
    if (alignedSize > rawSize) {
        std::memset(dst, 0, alignedSize - rawSize);
    }
    GXCallDisplayList(dl, alignedSize);
    return {dl, alignedSize};
}

void drawBillIndexed(MPFDrawBillData* billboard, ml::CVec3* positions, MPFDrawBillIndexList* list) {
    buildAndDrawBillIndexed(billboard, positions, list);
}

void drawBillPaired(MPFDrawBillData* billboard, ml::CVec3* positions, MPFDrawBillPairList* list) {
    const mpfsys::GrassShape* shape = setupPlantShape(billboard);
    s32 mask = -1;
    if (!(billboard->flags & MPFDrawBillData::FLAG_SWAYS)) {
        bool flat = !billboard->heightSpread;
        if (flat) {
            mask = 0;
        }
    }

    s32 count = (s32)(list->count >> 1);
    MPFDrawBillPair* pair = list->pairs;
    for (s32 i = 0; i < count; i++, pair++) {
        mpfsys::MpfDrawState::setKeyAlpha(pair->alpha);

        u32 value = pair->index;
        const monado::be_u16* color = &sMpfElementColors[value];
        const ml::CVec3 elementPosition = sMpfElementPositions[value];
        const ml::CVec3* elementPos = &elementPosition;
        u32 first = ((value & MpfVariantIndexMask) << 1 & mask) + 2;
        const u32* order = value & 1 ? sBillCornerOrderFlipped : sBillCornerOrder;
        nw4r::math::VEC3 vertex1;
        nw4r::math::VEC3 vertex3;
        nw4r::math::VEC3 vertex2;
        nw4r::math::VEC3 vertex0;
        nw4r::math::VEC3Add(&vertex0, *elementPos, positions[0]);
        nw4r::math::VEC3Add(&vertex1, *elementPos, positions[1]);
        nw4r::math::VEC3Add(&vertex2, *elementPos, (const nw4r::math::VEC3*)&positions[first]);
        nw4r::math::VEC3Add(&vertex3, *elementPos, (const nw4r::math::VEC3*)&positions[first + 1]);
        shapePlant(shape, elementPosition, vertex0, vertex1, vertex2, vertex3);

        GXBegin(GX_QUADS, GX_VTXFMT0, 4);
        GXPosition3f32(vertex0.x, vertex0.y, vertex0.z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[order[0]]);
        GXPosition3f32(vertex2.x, vertex2.y, vertex2.z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[order[1]]);
        GXPosition3f32(vertex3.x, vertex3.y, vertex3.z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[order[2]]);
        GXPosition3f32(vertex1.x, vertex1.y, vertex1.z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[order[3]]);
    }
}

void mpfsys::MPFDrawBillboard::draw(void* billboardRaw, void* listRaw) {
    MPFDrawBillData* billboard = static_cast<MPFDrawBillData*>(billboardRaw);
    ml::CVec3* positions = (ml::CVec3*)Coli_GetWorkArea();
    MPFDrawBillIndexList* list = static_cast<MPFDrawBillIndexList*>(listRaw);
    if (sLastBillDrawData != billboardRaw) {
        mpfsys::MpfDrawState::setupGfxMode0();
        mpfsys::MpfDrawState::bindTexture(billboard->texIndex, billboard->lodBias);
        calcBillCorners(billboard, positions);
        sLastBillDrawData = billboardRaw;
    }
    if (billboard->flags & MPFDrawBillData::FLAG_TRANSLUCENT) {
        mpfsys::MpfDrawState::enableAlphaBlend();
    } else {
        mpfsys::MpfDrawState::disableAlphaBlend();
    }
    mpfsys::MpfDrawState::enableZWrite();
    setupBillLight(billboard);
    const mpfsys::RootShade rootShade(mpfsys::isSolidBillboard(billboard));
    rootShade.setTexCoords(billboard->texCoords);
    const auto [dl, dlSize] = buildAndDrawBillIndexed(billboard, positions, list);
    recordPlantDraw(billboard, false, dl, dlSize);
}

void mpfsys::MPFDrawBillboard::drawPaired(void* billboardRaw, void* listRaw) {
    MPFDrawBillData* billboard = static_cast<MPFDrawBillData*>(billboardRaw);
    ml::CVec3* positions = (ml::CVec3*)Coli_GetWorkArea();
    MPFDrawBillPairList* list = static_cast<MPFDrawBillPairList*>(listRaw);
    if (sLastBillDrawData != billboardRaw) {
        mpfsys::MpfDrawState::setupGfxMode0();
        mpfsys::MpfDrawState::bindTexture(billboard->texIndex, billboard->lodBias);
        calcBillCorners(billboard, positions);
        sLastBillDrawData = billboardRaw;
    }
    setupBillLight(billboard);
    mpfsys::MpfDrawState::disableZWrite();
    mpfsys::MpfDrawState::enableAlphaBlend();
    const mpfsys::RootShade rootShade(mpfsys::isSolidBillboard(billboard));
    rootShade.setTexCoords(billboard->texCoords);
    drawBillPaired(billboard, positions, list);
    mpfsys::MpfDrawState::resetKeyAlpha();
}

void mpfsys::MPFDrawCross::setupBillDraw(MPFDrawBillData* billboard, ml::CVec3* positions) {
    mpfsys::MpfDrawState::bindTexture(billboard->texIndex, billboard->lodBias);
    mpfsys::MpfDrawState::setupGfxMode0();

    if (billboard->flags & MPFDrawBillData::FLAG_SWAYS) {
        ml::CVec3 vertex3;
        ml::CVec3 vertex2;
        ml::CVec3 vertex1;
        ml::CVec3 vertex0;
        ml::CVec3* out = positions;
        if (billboard->heightSpread) {
            MpfSwayChain* chains = sMpfsysDrawState->getChains(billboard->chainSet);
            f32 v = 1.0f;
            f32 step = billboard->heightSpread * getVariantInvCount();
            v = v - 0.5f * billboard->heightSpread + 0.5f * step;
            for (int i = 0; i < getVariantCount(); i++, out += 4) {
                vertex0.set(-billboard->halfWidth, billboard->height * v, 0.0f);
                vertex1.set(billboard->halfWidth, billboard->height * v, 0.0f);
                vertex2.set(0.0f, billboard->height * v, -billboard->halfWidth);
                vertex3.set(0.0f, billboard->height * v, billboard->halfWidth);
                PSMTXMultVec(chains[i].mTipMtx.mtx, vertex0, out[0]);
                PSMTXMultVec(chains[i].mTipMtx.mtx, vertex1, out[1]);
                PSMTXMultVec(chains[i].mTipMtx.mtx, vertex2, out[2]);
                PSMTXMultVec(chains[i].mTipMtx.mtx, vertex3, out[3]);
                v += step;
            }
        } else {
            vertex0.set(-billboard->halfWidth, billboard->height, 0.0f);
            vertex1.set(billboard->halfWidth, billboard->height, 0.0f);
            vertex2.set(0.0f, billboard->height, -billboard->halfWidth);
            vertex3.set(0.0f, billboard->height, billboard->halfWidth);
            MpfSwayChain* chains = sMpfsysDrawState->getChains(billboard->chainSet);
            for (int i = 0; i < getVariantCount(); i++) {
                PSMTXMultVec(chains[i].mTipMtx.mtx, vertex0, out[0]);
                PSMTXMultVec(chains[i].mTipMtx.mtx, vertex1, out[1]);
                PSMTXMultVec(chains[i].mTipMtx.mtx, vertex2, out[2]);
                PSMTXMultVec(chains[i].mTipMtx.mtx, vertex3, out[3]);
                out += 4;
            }
        }
        if (billboard->flags & MPFDrawBillData::FLAG_FLIP) {
            for (int i = 0; i < getVariantCount(); i++) {
                positions[0].y = -positions[0].y;
                positions[1].y = -positions[1].y;
                positions[2].y = -positions[2].y;
                positions[3].y = -positions[3].y;
                positions += 4;
            }
        }
    } else if (billboard->heightSpread) {
        ml::CVec3* out = positions;
        sMpfsysDrawState->getChains(billboard->chainSet);
        f32 v = 1.0f;
        f32 step = billboard->heightSpread * getVariantInvCount();
        v = v - 0.5f * billboard->heightSpread + 0.5f * step;
        for (int i = 0; i < getVariantCount(); i++) {
            out[0].set(-billboard->halfWidth, billboard->height * v, 0.0f);
            out[1].set(billboard->halfWidth, billboard->height * v, 0.0f);
            out[2].set(0.0f, billboard->height * v, -billboard->halfWidth);
            out[3].set(0.0f, billboard->height * v, billboard->halfWidth);
            v += step;
            out += 4;
        }
        if (billboard->flags & MPFDrawBillData::FLAG_FLIP) {
            for (int i = 0; i < getVariantCount(); i++) {
                positions[0].y = -positions[0].y;
                positions[1].y = -positions[1].y;
                positions[2].y = -positions[2].y;
                positions[3].y = -positions[3].y;
                positions += 4;
            }
        }
    } else {
        positions[0].set(-billboard->halfWidth, billboard->height, 0.0f);
        positions[1].set(billboard->halfWidth, billboard->height, 0.0f);
        positions[2].set(0.0f, billboard->height, -billboard->halfWidth);
        positions[3].set(0.0f, billboard->height, billboard->halfWidth);
        if (billboard->flags & MPFDrawBillData::FLAG_FLIP) {
            positions[0].y = -positions[0].y;
            positions[1].y = -positions[1].y;
            positions[2].y = -positions[2].y;
            positions[3].y = -positions[3].y;
        }
    }
}

void mpfsys::MPFDrawCross::draw(void* billboardRaw, void* listRaw) {
    MPFDrawBillData* billboard = static_cast<MPFDrawBillData*>(billboardRaw);
    ml::CVec3* positions = (ml::CVec3*)Coli_GetWorkArea();
    MPFDrawBillIndexList* list = static_cast<MPFDrawBillIndexList*>(listRaw);
    if (sLastBillDrawData != billboardRaw) {
        setupBillDraw(billboard, positions);
        sLastBillDrawData = billboardRaw;
    }

    const mpfsys::GrassShape* shape = setupPlantShape(billboard);
    const mpfsys::RootShade rootShade(mpfsys::isSolidBillboard(billboard));
    rootShade.setTexCoords(billboard->texCoords);
    s32 mask = -1;
    if (!(billboard->flags & MPFDrawBillData::FLAG_SWAYS)) {
        bool flat = !billboard->heightSpread;
        if (flat) {
            mask = 0;
        }
    }
    setupBillLight(billboard);
    mpfsys::MpfDrawState::enableZWrite();
    if (billboard->flags & MPFDrawBillData::FLAG_TRANSLUCENT) {
        mpfsys::MpfDrawState::enableAlphaBlend();
    } else {
        mpfsys::MpfDrawState::disableAlphaBlend();
    }

    const u32 count = list->entries[0];
    if (count <= 1) {
        return;
    }
    const u32 vtxCount = (count - 1) * 8;
    const u32 rawSize = 3 + vtxCount * 15;
    const u32 alignedSize = (rawSize + 31u) & ~31u;
    u8* dl = sPlantArena.alloc(alignedSize);
    dl[0] = static_cast<u8>(GX_QUADS | GX_VTXFMT0);
    dl[1] = static_cast<u8>(vtxCount >> 8);
    dl[2] = static_cast<u8>(vtxCount & 0xFF);
    u8* dst = dl + 3;

    const f32 halfWidth = billboard->halfWidth;
    const u8 tc0 = billboard->texCoords[0];
    const u8 tc1 = billboard->texCoords[1];
    const u8 tc2 = billboard->texCoords[2];
    const u8 tc3 = billboard->texCoords[3];
    for (u32 i = 1; i < count; i++) {
        const u32 value = list->entries[i];
        const monado::be_u16* color = &sMpfElementColors[value];
        const ml::CVec3 elementPosition = sMpfElementPositions[value];
        const u32 first = (value & MpfVariantIndexMask) << 2 & mask;
        nw4r::math::VEC3 vertex0(elementPosition.x + positions[first].x, elementPosition.y + positions[first].y,
                                 elementPosition.z + positions[first].z);
        nw4r::math::VEC3 vertex1(elementPosition.x + positions[first + 1].x,
                                 elementPosition.y + positions[first + 1].y,
                                 elementPosition.z + positions[first + 1].z);
        nw4r::math::VEC3 vertex2(elementPosition.x + positions[first + 2].x,
                                 elementPosition.y + positions[first + 2].y,
                                 elementPosition.z + positions[first + 2].z);
        nw4r::math::VEC3 vertex3(elementPosition.x + positions[first + 3].x,
                                 elementPosition.y + positions[first + 3].y,
                                 elementPosition.z + positions[first + 3].z);
        if (shape != nullptr) {
            const mpfsys::GrassShape::Lean lean = shape->getPlantLean(elementPosition);
            const f32 growth = shape->getPlantGrowth(elementPosition);
            shape->shapeTip(lean, growth, nw4r::math::VEC3(elementPosition.x - halfWidth, elementPosition.y, elementPosition.z), vertex0);
            shape->shapeTip(lean, growth, nw4r::math::VEC3(elementPosition.x + halfWidth, elementPosition.y, elementPosition.z), vertex1);
            shape->shapeTip(lean, growth, nw4r::math::VEC3(elementPosition.x, elementPosition.y, elementPosition.z - halfWidth), vertex2);
            shape->shapeTip(lean, growth, nw4r::math::VEC3(elementPosition.x, elementPosition.y, elementPosition.z + halfWidth), vertex3);
        }

        writePlantVtx(dst, elementPosition.x - halfWidth, elementPosition.y, elementPosition.z, color, tc0);
        writePlantVtx(dst, vertex0.x, vertex0.y, vertex0.z, color, tc1);
        writePlantVtx(dst, vertex1.x, vertex1.y, vertex1.z, color, tc2);
        writePlantVtx(dst, elementPosition.x + halfWidth, elementPosition.y, elementPosition.z, color, tc3);
        writePlantVtx(dst, elementPosition.x, elementPosition.y, elementPosition.z - halfWidth, color, tc0);
        writePlantVtx(dst, vertex2.x, vertex2.y, vertex2.z, color, tc1);
        writePlantVtx(dst, vertex3.x, vertex3.y, vertex3.z, color, tc2);
        writePlantVtx(dst, elementPosition.x, elementPosition.y, elementPosition.z + halfWidth, color, tc3);
    }
    if (alignedSize > rawSize) {
        std::memset(dst, 0, alignedSize - rawSize);
    }
    GXCallDisplayList(dl, alignedSize);
    recordPlantDraw(billboard, false, dl, alignedSize);
}

void mpfsys::MPFDrawCross::drawPaired(void* billboardRaw, void* listRaw) {
    MPFDrawBillData* billboard = static_cast<MPFDrawBillData*>(billboardRaw);
    ml::CVec3* positions = (ml::CVec3*)Coli_GetWorkArea();
    MPFDrawBillPairList* list = static_cast<MPFDrawBillPairList*>(listRaw);
    if (sLastBillDrawData != billboardRaw) {
        setupBillDraw(billboard, positions);
        sLastBillDrawData = billboardRaw;
    }

    const mpfsys::GrassShape* shape = setupPlantShape(billboard);
    const mpfsys::RootShade rootShade(mpfsys::isSolidBillboard(billboard));
    rootShade.setTexCoords(billboard->texCoords);
    s32 mask = -1;
    if (!(billboard->flags & MPFDrawBillData::FLAG_SWAYS)) {
        bool flat = !billboard->heightSpread;
        if (flat) {
            mask = 0;
        }
    }
    setupBillLight(billboard);
    mpfsys::MpfDrawState::disableZWrite();
    mpfsys::MpfDrawState::enableAlphaBlend();

    s32 count = (s32)(list->count >> 1);
    MPFDrawBillPair* pair = list->pairs;
    for (s32 i = 0; i < count; i++, pair++) {
        mpfsys::MpfDrawState::setKeyAlpha(pair->alpha);
        u32 value = pair->index;
        const monado::be_u16* color = &sMpfElementColors[value];
        const ml::CVec3 elementPosition = sMpfElementPositions[value];
        const ml::CVec3* elementPos = &elementPosition;
        u32 first = (value & MpfVariantIndexMask) << 2 & mask;
        nw4r::math::VEC3 vertex3;
        nw4r::math::VEC3 vertex2;
        nw4r::math::VEC3 vertex1;
        nw4r::math::VEC3 vertex0;
        nw4r::math::VEC3Add(&vertex0, *elementPos, (const nw4r::math::VEC3*)&positions[first]);
        nw4r::math::VEC3Add(&vertex1, *elementPos, (const nw4r::math::VEC3*)&positions[first + 1]);
        nw4r::math::VEC3Add(&vertex2, *elementPos, (const nw4r::math::VEC3*)&positions[first + 2]);
        nw4r::math::VEC3Add(&vertex3, *elementPos, (const nw4r::math::VEC3*)&positions[first + 3]);
        if (shape != nullptr) {
            const f32 halfWidth = billboard->halfWidth;
            const mpfsys::GrassShape::Lean lean = shape->getPlantLean(elementPosition);
            const f32 growth = shape->getPlantGrowth(elementPosition);
            shape->shapeTip(lean, growth, nw4r::math::VEC3(elementPos->x - halfWidth, elementPos->y, elementPos->z), vertex0);
            shape->shapeTip(lean, growth, nw4r::math::VEC3(elementPos->x + halfWidth, elementPos->y, elementPos->z), vertex1);
            shape->shapeTip(lean, growth, nw4r::math::VEC3(elementPos->x, elementPos->y, elementPos->z - halfWidth), vertex2);
            shape->shapeTip(lean, growth, nw4r::math::VEC3(elementPos->x, elementPos->y, elementPos->z + halfWidth), vertex3);
        }

        GXBegin(GX_QUADS, GX_VTXFMT0, 8);
        GXPosition3f32(elementPos->x - billboard->halfWidth, elementPos->y, elementPos->z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[0]);
        GXPosition3f32(vertex0.x, vertex0.y, vertex0.z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[1]);
        GXPosition3f32(vertex1.x, vertex1.y, vertex1.z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[2]);
        GXPosition3f32(elementPos->x + billboard->halfWidth, elementPos->y, elementPos->z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[3]);
        GXPosition3f32(elementPos->x, elementPos->y, elementPos->z - billboard->halfWidth);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[0]);
        GXPosition3f32(vertex2.x, vertex2.y, vertex2.z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[1]);
        GXPosition3f32(vertex3.x, vertex3.y, vertex3.z);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[2]);
        GXPosition3f32(elementPos->x, elementPos->y, elementPos->z + billboard->halfWidth);
        GXColor1u16(*color);
        GXTexCoord1x8(billboard->texCoords[3]);
    }
    mpfsys::MpfDrawState::resetKeyAlpha();
}

void mpfsys::MPFDrawBillLayTex::draw(void* billboardRaw, void* listRaw) {
    MPFDrawBillData* billboard = static_cast<MPFDrawBillData*>(billboardRaw);
    ml::CVec3* positions = (ml::CVec3*)Coli_GetWorkArea();
    MPFDrawBillIndexList* list = static_cast<MPFDrawBillIndexList*>(listRaw);
    if (sLastBillDrawData != billboardRaw) {
        mpfsys::MpfDrawState::bindTextureList(billboard->texIndex, billboard->lodBias);
        calcBillCorners(billboard, positions);
        sLastBillDrawData = billboardRaw;
    }
    if (billboard->flags & MPFDrawBillData::FLAG_TRANSLUCENT) {
        mpfsys::MpfDrawState::enableAlphaBlend();
    } else {
        mpfsys::MpfDrawState::disableAlphaBlend();
    }
    mpfsys::MpfDrawState::enableZWrite();
    setupBillLight(billboard);
    const u8* dl = nullptr;
    u32 dlSize = 0;
    {
        const mpfsys::RootShade rootShade(mpfsys::isSolidBillboard(billboard));
        rootShade.setTexCoords(billboard->texCoords);
        const auto built = buildAndDrawBillIndexed(billboard, positions, list);
        dl = built.first;
        dlSize = built.second;
    }
    recordPlantDraw(billboard, true, dl, dlSize);
    if (MpfLayerDrawer::isMarkingPlants() || dlSize == 0) { // PC version: the second pass is not limited to what the first has drawn
        return;
    }
    mpfsys::MpfDrawState::disableZWrite();
    mpfsys::MpfDrawState::enableAlphaBlend();
    setupSecondPass();
    GXCallDisplayList(dl, dlSize);
    mpfsys::MpfDrawState::disableAlphaBlend();
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_4, GX_TRUE, GX_TEVPREV);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
}

void mpfsys::MPFDrawBillLayTex::drawPaired(void* billboardRaw, void* listRaw) {
    MPFDrawBillData* billboard = static_cast<MPFDrawBillData*>(billboardRaw);
    ml::CVec3* positions = (ml::CVec3*)Coli_GetWorkArea();
    MPFDrawBillPairList* list = static_cast<MPFDrawBillPairList*>(listRaw);
    if (sLastBillDrawData != billboardRaw) {
        mpfsys::MpfDrawState::bindTextureList(billboard->texIndex, billboard->lodBias);
        calcBillCorners(billboard, positions);
        sLastBillDrawData = billboardRaw;
    }
    setupBillLight(billboard);
    mpfsys::MpfDrawState::disableZWrite();
    mpfsys::MpfDrawState::enableAlphaBlend();
    {
        const mpfsys::RootShade rootShade(mpfsys::isSolidBillboard(billboard));
        rootShade.setTexCoords(billboard->texCoords);
        drawBillPaired(billboard, positions, list);
    }
    setupSecondPass();
    drawBillPaired(billboard, positions, list);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_4, GX_TRUE, GX_TEVPREV);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    mpfsys::MpfDrawState::resetKeyAlpha();
}

namespace mpfsys {
namespace plant_cache {

void beginRecording(u8* drawCfg) {
    sRecordingPostGrass = false;
    for (PlantRecording& rec : sPlantRecordings) {
        if (rec.drawCfg == drawCfg) {
            rec.preGrass.clear();
            rec.postGrass.clear();
            sActiveRecording = &rec;
            return;
        }
    }
    sPlantRecordings.push_back({drawCfg, {}, {}});
    sActiveRecording = &sPlantRecordings.back();
}

void setRecordingPostGrass(bool postGrass) { sRecordingPostGrass = postGrass; }

void endRecording() { sActiveRecording = nullptr; }

bool hasRecording(const u8* drawCfg) {
    for (const PlantRecording& rec : sPlantRecordings) {
        if (rec.drawCfg == drawCfg) {
            return true;
        }
    }
    return false;
}

void replay(const u8* drawCfg, bool postGrass) {
    const PlantRecording* found = nullptr;
    for (const PlantRecording& rec : sPlantRecordings) {
        if (rec.drawCfg == drawCfg) {
            found = &rec;
            break;
        }
    }
    if (found == nullptr) {
        return;
    }
    const auto& draws = postGrass ? found->postGrass : found->preGrass;
    if (draws.empty()) {
        return;
    }
    const MPFDrawBillData* prevBill = nullptr;
    std::optional<mpfsys::RootShade> rootShade;
    for (const RecordedPlantDraw& item : draws) {
        MPFDrawBillData* billboard = item.billboard;
        if (billboard != prevBill) {
            rootShade.reset();
            if (item.isLayTex) {
                mpfsys::MpfDrawState::bindTextureList(billboard->texIndex, billboard->lodBias);
            } else {
                mpfsys::MpfDrawState::setupGfxMode0();
                mpfsys::MpfDrawState::bindTexture(billboard->texIndex, billboard->lodBias);
            }
            if (billboard->flags & MPFDrawBillData::FLAG_TRANSLUCENT) {
                mpfsys::MpfDrawState::enableAlphaBlend();
            } else {
                mpfsys::MpfDrawState::disableAlphaBlend();
            }
            mpfsys::MpfDrawState::enableZWrite();
            setupBillLight(billboard);
            rootShade.emplace(mpfsys::isSolidBillboard(billboard));
            rootShade->setTexCoords(billboard->texCoords);
            prevBill = billboard;
        }
        GXCallDisplayList(item.dl, item.dlSize);
    }
}

void clearAll() {
    sActiveRecording = nullptr;
    sPlantRecordings.clear();
    sPlantArena.reset();
}

} // namespace plant_cache
} // namespace mpfsys
