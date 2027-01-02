// The GX functions that the game cannot take from Aurora directly; GXHost.h lists
// them and why. The render modes, GXInitFogAdjTable and the texture objects are in
// src/monado/gfx_common.

#include "../gfx_common/gx_tex_obj.hpp"
#include "aurora_host.hpp"
#include "vi_aurora.hpp"

#include <kyoshin/cf/CfNandManager.hpp>
#include <monado/arena.hpp>
#include <monolib/device/BlockingDraws.hpp>
#include <monolib/device/CDeviceVI.hpp>
#include <monolib/scn/AmbientOcclusion.hpp>
#include <monolib/scn/PaintedDistance.hpp>
#include <monolib/scn/SoftPicture.hpp>
#include <monolib/lod/MapDistance.hpp>
#include <monolib/scn/CharacterShadows.hpp>
#include <monolib/scn/PlantMarks.hpp>
#include <monolib/scn/SceneryLampHost.hpp>
#include <monolib/scn/CurvedModelsHost.hpp>
#include <monolib/scn/ModelLighting.hpp>
#include <monolib/scn/AntiAliasing.hpp>
#include <monolib/scn/PictureFinish.hpp>
#include <monolib/scn/SmallPicture.hpp>
#include <monolib/scn/SplitScreen.hpp>
#include <monolib/scn/VertexArray.hpp>
#include <monolib/scn/Surroundings.hpp>
#include <monolib/scn/WaterHost.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace host = monado::aurora_host;

// Functions of dolphin/gx/GXAurora.h, declared again because it cannot be included beside the
// game's SDK: Aurora's readback of copied textures. GXBool is u8 in both.
extern "C" {
struct AuroraReadbackCopySrc {
    u64 key;
    const void* src;
};
struct AuroraReadbackDest {
    u64 key;
    void* dest;
    u32 size;
    GXBool found;
};
u64 AuroraReadbackCreateStream();
void AuroraReadbackDestroyStream(u64 stream);
GXBool AuroraReadbackCaptureCopies(u64 stream, const AuroraReadbackCopySrc* srcs, u32 count);
GXBool AuroraReadbackGet(u64 stream, AuroraReadbackDest* dests, u32 count);
}

namespace {

std::atomic<u16> s_drawSyncToken{0};
std::atomic<u16> s_pendingDrawSyncToken{0};
std::atomic<bool> s_breakPtEnabled{false};
std::atomic<bool> s_hasPendingDrawSync{false};
std::atomic<GXDrawSyncCallback> s_drawSyncCallback{nullptr};

// Aurora uploads a whole vertex array each time it is set, into 8 MB a frame.
constexpr u32 kMaxVertexArraySize = 256 * 1024;

// Memory that can be read from data on.
u32 getReadableSize(const void* data) {
    namespace arena = monado::arena;
    const uintptr_t address = reinterpret_cast<uintptr_t>(data);

    if (arena::contains(data)) {
        const uintptr_t offset = address - reinterpret_cast<uintptr_t>(arena::base());
        const uintptr_t end = offset < arena::MEM1_SIZE ? arena::MEM1_SIZE : arena::TOTAL_SIZE;
        return static_cast<u32>(end - offset);
    }

    // A static array of unknown size. The rest of its page is always mapped.
    constexpr uintptr_t kPageSize = 4096;
    return static_cast<u32>(kPageSize - address % kPageSize);
}

// ---------------------------------------------------------------------------
// The thumbnail of a save. On the Wii GXCopyTex writes to main memory. Aurora keeps the
// copy on the GPU, but CfNandManager::makeThumbnail reads the screen it copied with the
// CPU. So that one copy is fetched. It arrives some frames later, long before the player
// has got through the save menu, which starts the capture when it opens.
// ---------------------------------------------------------------------------

// Only for the thread that draws
u64 s_thumbnailStream = 0; // 0 when no result is awaited
bool s_thumbnailRequested = false;

// Once a frame, after the game's copies.
void updateThumbnailScreen() {
    // The state after CfNandManager::cbRenderBefore, until the thumbnail is made
    constexpr u16 kCaptureCopied = 2;

    // endCapture frees the buffer, so a late result must not be written.
    if (gpCfNandCaptureBuf == nullptr || gCfNandCaptureState != kCaptureCopied) {
        if (s_thumbnailStream != 0) {
            AuroraReadbackDestroyStream(s_thumbnailStream);
            s_thumbnailStream = 0;
        }
        s_thumbnailRequested = false;
        return;
    }

    const GXRenderModeObj* mode = CDeviceVI::getRenderModeObj();
    const u32 size =
        GXGetTexBufferSize(mode->fbWidth, mode->efbHeight, GX_TF_RGBA8, GX_FALSE, 0);

    if (!s_thumbnailRequested) {
        s_thumbnailRequested = true;
        // Black, not leftovers of the heap, for a save that comes before the result
        std::memset(gpCfNandCaptureScreen, 0, size);
        if (host::isFrameSkipped()) {
            return;
        }
        s_thumbnailStream = AuroraReadbackCreateStream();
        const AuroraReadbackCopySrc source = {0, gpCfNandCaptureScreen};
        if (AuroraReadbackCaptureCopies(s_thumbnailStream, &source, 1) == GX_FALSE) {
            AuroraReadbackDestroyStream(s_thumbnailStream);
            s_thumbnailStream = 0;
        }
    } else if (s_thumbnailStream != 0 && !host::isFrameSkipped()) {
        AuroraReadbackDest result = {0, gpCfNandCaptureScreen, size, GX_FALSE};
        AuroraReadbackGet(s_thumbnailStream, &result, 1);
        if (result.found != GX_FALSE) {
            AuroraReadbackDestroyStream(s_thumbnailStream);
            s_thumbnailStream = 0;
        }
    }
}

} // namespace

extern "C" {

// ---------------------------------------------------------------------------
// FIFO
// ---------------------------------------------------------------------------

void monadoGXWrite8(u8 value) { host::write8(value); }
void monadoGXWrite16(u16 value) { host::write16(value); }
void monadoGXWrite32(u32 value) { host::write32(value); }

void GXBegin(GXPrimitive prim, GXVtxFmt fmt, u16 verts) {
    host::beginDraw(static_cast<u8>(prim | fmt), verts);
}

// Aurora manages its FIFO itself. The game only measures how full it is, and
// GXGetFifoPtrs answers that with two null pointers: empty.
GXBool GXGetCPUFifo(GXFifoObj* fifo) {
    std::memset(fifo, 0, sizeof(*fifo));
    return GX_TRUE;
}

// ---------------------------------------------------------------------------
// Draw sync: honor FIFO breakpoints so mid-frame GXSetDrawSync(token1) does
// not overwrite the previous frame's completed token2 before GXCopyDisp.
// ---------------------------------------------------------------------------

void GXEnableBreakPt(void*) {
    s_breakPtEnabled = true;
}

void GXSetDrawSync(u16 token) {
    if (s_breakPtEnabled) {
        s_pendingDrawSyncToken = token;
        s_hasPendingDrawSync = true;
        return;
    }
    s_drawSyncToken = token;
    if (GXDrawSyncCallback callback = s_drawSyncCallback) {
        callback(token);
    }
}

u16 GXReadDrawSync(void) {
    return s_drawSyncToken;
}

GXDrawSyncCallback GXSetDrawSyncCallback(GXDrawSyncCallback callback) {
    return s_drawSyncCallback.exchange(callback);
}

// ---------------------------------------------------------------------------
// Vertex arrays, fog
// ---------------------------------------------------------------------------

// The Wii does not know the size of an array. Until the callers tell it, this is
// an upper bound: what an index can reach, but only readable memory.
void GXSetArray(GXAttr attr, const void* base, u8 stride) {
    // nw4r computes the matrices at run time. Vertex data comes from files, which
    // are big-endian.
    const bool isMatrixArray = attr >= GX_POS_MTX_ARRAY && attr <= GX_LIGHT_ARRAY;

    u32 size = std::min(0x10000u * stride, getReadableSize(base));
    if (!isMatrixArray) {
        size = std::min(size, kMaxVertexArraySize);
    }
    host::setArray(attr, base, size, stride, isMatrixArray);
}

// The callers that know the size of an array come here (monolib/scn/VertexArray.hpp).
static void setVertexArray(GXAttr attr, const void* base, u32 size, u8 stride, bool native) {
    // The end of the arena is known. Elsewhere getReadableSize only knows the page, and an array may cross it.
    if (monado::arena::contains(base)) {
        size = std::min(size, getReadableSize(base));
    }
    host::setArray(attr, base, size, stride, native);
}

static const ml::SetVertexArrayFn s_setVertexArray = ml::gpHostSetVertexArray = setVertexArray;

// For monolib/device/BlockingDraws.hpp
static const ml::SetDrawsBlockingFn s_setDrawsBlocking = ml::gpHostSetDrawsBlocking =
    host::setDrawsBlocking;

// For monolib/scn/ModelLighting.hpp
static const ml::SetModelLightingFn s_setModelLighting = ml::gpHostSetModelLighting = [](ml::LitDraws draws) {
    const bool hasLines = draws == ml::LitDraws::GLOWING_METAL_MODEL;
    const bool isMetalModel = draws == ml::LitDraws::METAL_MODEL || hasLines;
    host::setModelLighting(draws == ml::LitDraws::MODEL || isMetalModel,
                           isMetalModel || draws == ml::LitDraws::METAL_SCENERY,
                           draws == ml::LitDraws::SCENERY || draws == ml::LitDraws::METAL_SCENERY, hasLines);
};

// For monolib/scn/CurvedModelsHost.hpp
static const ml::CurvedModelsHost s_curvedModelsHost = {host::appendCurvedTriangles, host::setCurveBulge,
                                                         host::appendCurveSteps, host::findCurveSteps};
static const auto s_setCurvedModelsHost = ml::gpCurvedModelsHost = &s_curvedModelsHost;

static const auto s_setDullBall = ml::gpHostSetDullBall = host::setDullBall;

static const ml::SetViewUpFn s_setViewUp = ml::gpHostSetViewUp = host::setViewUp;

// For monolib/scn/AmbientOcclusion.hpp
static void drawAmbientOcclusion(const ml::DepthView& view) {
    const float projection[4] = {view.scaleX, view.scaleY, view.depthScale, view.depthOffset};
    host::drawAmbientOcclusion(projection, view.x, view.y, view.width, view.height);
}

static const ml::DrawAmbientOcclusionFn s_drawAmbientOcclusion = ml::gpHostDrawAmbientOcclusion =
    drawAmbientOcclusion;

static const ml::DrawEnergyLinesFn s_drawEnergyLines = ml::gpHostDrawEnergyLines = [](const ml::DepthView& view) {
    host::drawEnergyLines({view.scaleX, view.scaleY, view.depthScale, view.depthOffset}, view.x, view.y, view.width,
                          view.height);
};

// For monolib/scn/PaintedDistance.hpp
static const ml::DrawPaintedDistanceFn s_drawPaintedDistance = ml::gpHostDrawPaintedDistance =
    [](const ml::DepthView& view, const monado::DistanceFog& fog) {
        const float projection[4] = {view.scaleX, view.scaleY, view.depthScale, view.depthOffset};
        host::drawPaintedDistance(projection, view.x, view.y, view.width, view.height, fog);
    };

// For monolib/scn/CharacterShadows.hpp
static void endShadowMaps(const ml::DepthView& picture, const monado::ShadowView& view) {
    host::endShadowMaps({picture.scaleX, picture.scaleY, picture.depthScale, picture.depthOffset}, picture.x,
                        picture.y, picture.width, picture.height, view);
}

static const ml::ShadowMapHost s_shadowMapHost = {host::beginFarShadowMap, host::beginNearShadowMap, endShadowMaps};
static const ml::ShadowMapHost* const s_shadowMaps = ml::gpShadowMapHost = &s_shadowMapHost;

// For monolib/scn/PlantMarks.hpp
static const ml::PlantMarkHost s_plantMarkHost = {host::beginPlantMarks, host::endPlantMarks,
                                                    host::forgetPlantMarks};
static const ml::PlantMarkHost* const s_plantMarks = ml::gpPlantMarkHost = &s_plantMarkHost;

static bool areLampsInView(const ml::DepthView& picture, const monado::LampView& view) {
    return host::areLampsInView({picture.scaleX, picture.scaleY, picture.depthScale, picture.depthOffset}, picture.x,
                                picture.y, picture.width, picture.height, view);
}

static void drawSceneryLamps(const ml::DepthView& picture, const monado::LampView& view) {
    host::drawSceneryLamps({picture.scaleX, picture.scaleY, picture.depthScale, picture.depthOffset}, picture.x,
                           picture.y, picture.width, picture.height, view);
}

static const ml::SceneryLampHost s_sceneryLampHost = {host::getLampFactors, areLampsInView, host::takeLampPicture,
                                                     drawSceneryLamps, host::beginLampShadow, host::endLampShadow};
static const ml::SceneryLampHost* const s_sceneryLamps = ml::gpSceneryLampHost = &s_sceneryLampHost;

static bool endSceneryShadows(const ml::DepthView& picture, const monado::SceneryShadowView& view) {
    return host::endSceneryShadows({picture.scaleX, picture.scaleY, picture.depthScale, picture.depthOffset}, picture.x,
                            picture.y, picture.width, picture.height, view);
}

static const ml::SceneryShadowHost s_sceneryShadowHost = {host::startSceneryShadowScene, host::beginNearSceneryShadows,
                                                           host::beginFarSceneryShadows, endSceneryShadows};
static const ml::SceneryShadowHost* const s_sceneryShadows = ml::gpSceneryShadowHost = &s_sceneryShadowHost;

// For monolib/scn/AntiAliasing.hpp, monolib/scn/PictureFinish.hpp, monolib/scn/WaterHost.hpp and monolib/lod/MapDistance.hpp
static void antiAlias(const ml::DepthView& view) {
    host::antiAlias({view.scaleX, view.scaleY, view.depthScale, view.depthOffset}, view.x, view.y, view.width,
                      view.height);
}

static bool drawWater(const ml::DepthView& picture, const monado::WaterView* kinds, u32 kindCount,
                      const monado::WaterPoint* points, u32 count, u64 pointsRevision) {
    return host::drawWater({picture.scaleX, picture.scaleY, picture.depthScale, picture.depthOffset}, picture.x,
                           picture.y, picture.width, picture.height, kinds, kindCount, points, count, pointsRevision);
}

static const bool s_sceneHooks = [] {
    ml::gpHostDrawWater = drawWater;
    ml::gpHostBeginMirror = [](const ml::DepthView& picture, const monado::WaterMirror& mirror) {
        return host::beginWaterMirror(picture.width, picture.height, mirror);
    };
    ml::gpHostEndMirror = host::endWaterMirror;
    ml::gpHostForgetWaterPicture = host::forgetWaterPicture;
    ml::gpHostBeginSurroundings = host::beginSurroundings;
    ml::gpHostEndSurroundings = host::endSurroundings;
    ml::gpHostShowSurroundings = host::showSurroundings;
    ml::gpHostDrawMist = host::drawMist;
    ml::gpHostAntiAlias = antiAlias;
    ml::gpHostSoftenFarGrass = [](const ml::DepthView& view) {
        host::softenFarGrass({view.scaleX, view.scaleY, view.depthScale, view.depthOffset}, view.x, view.y, view.width,
                             view.height);
    };
    ml::gpHostBlurBackground = [](const ml::DepthView& view, f32 sharpEnd, f32 strength) {
        host::blurBackground({view.scaleX, view.scaleY, view.depthScale, view.depthOffset}, view.x, view.y, view.width,
                             view.height, sharpEnd, strength);
    };
    ml::gpHostFinishPicture = host::finishPicture;
    ml::gpHostBeginSmallPicture = host::beginSmallPicture;
    ml::gpHostEndSmallPicture = host::endSmallPicture;
    ml::gpHostGetDrawBufferShare = host::getDrawBufferShare;
    ml::gpHostReserveDrawBuffers = host::reserveDrawBuffers;
    ml::gpHostUseButtonsOf = host::useButtonsOf;
    return true;
}();

void GXSetFog(GXFogType type, GXColor color, f32 start, f32 end, f32 near, f32 far) {
    host::setFog(type, start, end, near, far, {color.r, color.g, color.b, color.a});
}

// ---------------------------------------------------------------------------
// Textures
// ---------------------------------------------------------------------------

void GXLoadTexObj(const GXTexObj* obj, GXTexMapID map) {
    const monado::gx::TexObjData data = monado::gx::readTexObj(obj);

    host::Texture texture = {};
    texture.image = monado::gx::unpackPointer(data.image);
    texture.tlut = data.tlut;
    texture.format = data.format;
    texture.width = data.width;
    texture.height = data.height;
    texture.wrapS = data.wrapS;
    texture.wrapT = data.wrapT;
    texture.minFilter = data.minFilter;
    texture.magFilter = data.magFilter;
    texture.minLod = data.minLod / 16.0f;
    texture.maxLod = data.maxLod / 16.0f;
    texture.lodBias = data.lodBias / 32.0f;
    texture.anisotropy = data.anisotropy;
    texture.mipmap = data.mipmap != 0;
    texture.biasClamp = data.biasClamp != 0;
    texture.edgeLod = data.edgeLod != 0;

    u32 key[7];
    static_assert(sizeof(key) == sizeof(data));
    std::memcpy(key, &data, sizeof(key));
    host::loadTexture(key, texture, map);
}

void GXLoadTlut(GXTlutObj* obj, u32 index) {
    const monado::gx::TlutObjData data = monado::gx::readTlutObj(obj);
    host::loadTlut(monado::gx::unpackPointer(data.lut), data.format, data.entries, index);
}

void GXInvalidateTexAll(void) {
    host::invalidateTextures();
}

// ---------------------------------------------------------------------------
// Frame buffer copy
// ---------------------------------------------------------------------------

void GXCopyDisp(void* xfb, GXBool clear) {
    monado::vi_aurora::beforeDisplayCopy();
    updateThumbnailScreen();
    host::copyDisplay(xfb, clear != GX_FALSE);
    if (s_breakPtEnabled.exchange(false) && s_hasPendingDrawSync.exchange(false)) {
        const u16 token = s_pendingDrawSyncToken;
        s_drawSyncToken = token;
        if (GXDrawSyncCallback callback = s_drawSyncCallback) {
            callback(token);
        }
    }
    monado::vi_aurora::noteDisplayCopy();
}

} // extern "C"
