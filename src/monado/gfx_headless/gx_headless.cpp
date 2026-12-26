// Headless GX: accepts every command and draws nothing.
//
// State that the engine reads back (texture and light objects, FIFO pointers,
// draw sync tokens, render modes, copy scale) behaves as on the Wii. Everything
// that would only end up in the graphics FIFO is dropped.

// First: the SDK headers would include it inside extern "C"
#include <types.h>

#include <revolution/GX.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace {

// Load and store the private layout of an opaque GX object
template <typename T, typename Obj>
T load(const Obj* obj) {
    static_assert(sizeof(T) <= sizeof(Obj), "layout does not fit the public object");
    T data;
    std::memcpy(&data, obj, sizeof(T));
    return data;
}

template <typename T, typename Obj>
void store(Obj* obj, const T& data) {
    static_assert(sizeof(T) <= sizeof(Obj), "layout does not fit the public object");
    std::memcpy(obj, &data, sizeof(T));
}

// The SDK's GXTexObjImpl has a pointer member and grows past the 32 bytes of
// GXTexObj on 64-bit hosts. This layout has no padding, because nw4r::g3d
// compares texture objects word by word.
struct TexObjData {
    u32 image[2]; // pointer, low half first
    u32 tlut;
    u16 width;
    u16 height;
    u8 format;
    u8 wrapS;
    u8 wrapT;
    u8 minFilter;
    u8 magFilter;
    u8 mipmap;
    u8 biasClamp;
    u8 edgeLod;
    u8 anisotropy;
    u8 minLod;  // 4.4 fixed point
    u8 maxLod;  // 4.4 fixed point
    s8 lodBias; // 2.5 fixed point
};
static_assert(sizeof(TexObjData) == 28);

struct TlutObjData {
    u32 lut[2]; // pointer, low half first
    u16 entries;
    u16 format;
};
static_assert(sizeof(TlutObjData) == 12);

void packPointer(u32 (&out)[2], const void* ptr) {
    const u64 bits = reinterpret_cast<uintptr_t>(ptr);
    out[0] = static_cast<u32>(bits);
    out[1] = static_cast<u32>(bits >> 32);
}

u32 log2Floor(u32 value) {
    u32 result = 0;
    while (value >>= 1) {
        result++;
    }
    return result;
}

GXTexFilter sanitizeMagFilter(GXTexFilter filter) {
    return filter == GX_LINEAR ? GX_LINEAR : GX_NEAR;
}

// --- FIFO ---

alignas(32) u8 s_dummyFifo[32];
GXFifoObj s_cpuFifo;
GXFifoObj s_initFifo;

// --- Draw sync ---

std::atomic<u16> s_drawSyncToken{0};
std::atomic<GXDrawSyncCallback> s_drawSyncCallback{nullptr};

// --- Copy ---

u16 s_dispCopyHeight = 1;

// XFB lines that a copy of efbHeight lines makes with a vertical step of
// step/256 EFB lines
u32 getNumXfbLines(u32 efbHeight, u32 step) {
    if (efbHeight == 0 || step == 0) {
        return 1024; // would divide by zero
    }

    u32 lines = ((efbHeight - 1) << 8) / step + 1;
    if (step >= 0x81 && step <= 0xFF) {
        while ((step & 1) == 0) {
            step >>= 1;
        }
        if (efbHeight % step == 0) {
            lines++;
        }
    }
    return std::min<u32>(lines, 1024);
}

u32 getCopyStep(f32 scaleY) {
    return scaleY > 0.0f ? static_cast<u32>(256.0f / scaleY) & 0x1FF : 0;
}

} // namespace

extern "C" {

// The write-gather pipe is plain memory here: writes to it have no effect.
decltype(WGPIPE) WGPIPE = {};

// ---------------------------------------------------------------------------
// Init, FIFO
// ---------------------------------------------------------------------------

GXFifoObj* GXInit(void* base, u32 size) {
    GXInitFifoBase(&s_initFifo, base, size);
    GXSetCPUFifo(&s_initFifo);
    return &s_initFifo;
}

void GXInitFifoBase(GXFifoObj* fifo, void* base, u32 size) {
    if (base == nullptr || size == 0) {
        base = s_dummyFifo;
        size = sizeof(s_dummyFifo);
    }

    GXFifoObjImpl impl = {};
    impl.base = static_cast<u8*>(base);
    impl.end = impl.base + size;
    impl.size = size;
    impl.hiWatermark = impl.end;
    impl.loWatermark = impl.base;
    impl.readPtr = impl.base;
    impl.writePtr = impl.base;
    store(fifo, impl);
}

void GXSetCPUFifo(const GXFifoObj* fifo) {
    if (fifo != nullptr) {
        s_cpuFifo = *fifo;
    }
}

void GXSetGPFifo(const GXFifoObj*) {}

GXBool GXGetCPUFifo(GXFifoObj* fifo) {
    if (load<GXFifoObjImpl>(&s_cpuFifo).base == nullptr) {
        GXInitFifoBase(&s_cpuFifo, nullptr, 0);
    }
    *fifo = s_cpuFifo;
    return GX_TRUE;
}

// Nothing is ever queued: both pointers stay at the base, and are never null.
void GXGetFifoPtrs(const GXFifoObj* fifo, void** readPtr, void** writePtr) {
    const GXFifoObjImpl impl = load<GXFifoObjImpl>(fifo);
    *readPtr = impl.readPtr != nullptr ? impl.readPtr : s_dummyFifo;
    *writePtr = impl.writePtr != nullptr ? impl.writePtr : s_dummyFifo;
}

void GXEnableBreakPt(void*) {}
void GXFlush(void) {}
void GXPixModeSync(void) {}

// ---------------------------------------------------------------------------
// Synchronization: the GPU is always done
// ---------------------------------------------------------------------------

void GXDrawDone(void) {}
void GXSetDrawDone(void) {}

void GXSetDrawSync(u16 token) {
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
// Vertex data, geometry
// ---------------------------------------------------------------------------

void GXBegin(GXPrimitive, GXVtxFmt, u16) {}
void GXCallDisplayList(const void*, u32) {}
void GXClearVtxDesc(void) {}
void GXSetVtxDesc(GXAttr, GXAttrType) {}
void GXSetVtxAttrFmt(GXVtxFmt, GXAttr, GXCompCnt, GXCompType, u8) {}
void GXSetArray(GXAttr, const void*, u8) {}
void GXInvalidateVtxCache(void) {}
void GXSetTexCoordGen2(GXTexCoordID, GXTexGenType, GXTexGenSrc, u32, GXBool, u32) {}
void GXSetNumTexGens(u8) {}
void GXSetLineWidth(u8, u32) {}
void GXEnableTexOffsets(GXTexCoordID, GXBool, GXBool) {}
void GXSetCullMode(GXCullMode) {}
void GXSetCoPlanar(GXBool) {}

// ---------------------------------------------------------------------------
// Transform
// ---------------------------------------------------------------------------

void GXSetProjection(const Mtx44, GXProjectionType) {}
void GXLoadPosMtxImm(const Mtx, u32) {}
void GXLoadPosMtxIndx(u16, u32) {}
void GXLoadNrmMtxImm(const Mtx, u32) {}
void GXLoadNrmMtxIndx3x3(u16, u32) {}
void GXLoadTexMtxImm(const Mtx, u32, GXMtxType) {}
void GXSetCurrentMtx(u32) {}
void GXSetViewport(f32, f32, f32, f32, f32, f32) {}
void GXSetViewportJitter(f32, f32, f32, f32, f32, f32, u32) {}
void GXSetScissor(u32, u32, u32, u32) {}
void GXSetScissorBoxOffset(u32, u32) {}
void GXSetClipMode(GXClipMode) {}

// ---------------------------------------------------------------------------
// Lighting
// ---------------------------------------------------------------------------

void GXInitLightAttn(GXLightObj* light, f32 aa, f32 ab, f32 ac, f32 ka, f32 kb, f32 kc) {
    GXInitLightAttnA(light, aa, ab, ac);
    GXInitLightAttnK(light, ka, kb, kc);
}

void GXInitLightAttnA(GXLightObj* light, f32 a, f32 b, f32 c) {
    GXLightObjImpl impl = load<GXLightObjImpl>(light);
    impl.aa = a;
    impl.ab = b;
    impl.ac = c;
    store(light, impl);
}

void GXInitLightAttnK(GXLightObj* light, f32 a, f32 b, f32 c) {
    GXLightObjImpl impl = load<GXLightObjImpl>(light);
    impl.ka = a;
    impl.kb = b;
    impl.kc = c;
    store(light, impl);
}

void GXInitLightSpot(GXLightObj* light, f32 angle, GXSpotFn fn) {
    if (angle <= 0.0f || angle > 90.0f) {
        fn = GX_SP_OFF;
    }

    const f32 cr = std::cos(angle * 3.14159265f / 180.0f);
    const f32 d = 1.0f / ((1.0f - cr) * (1.0f - cr));
    f32 a = 1.0f, b = 0.0f, c = 0.0f;

    switch (fn) {
    case GX_SP_FLAT:
        a = -1000.0f * cr;
        b = 1000.0f;
        break;
    case GX_SP_COS:
        b = 1.0f / (1.0f - cr);
        a = -cr * b;
        break;
    case GX_SP_COS2:
        a = 0.0f;
        c = 1.0f / (1.0f - cr);
        b = -cr * c;
        break;
    case GX_SP_SHARP:
        a = cr * (cr - 2.0f) * d;
        b = 2.0f * d;
        c = -d;
        break;
    case GX_SP_RING1:
        c = -4.0f * d;
        a = c * cr;
        b = 4.0f * (1.0f + cr) * d;
        break;
    case GX_SP_RING2:
        a = 1.0f - 2.0f * cr * cr * d;
        b = 4.0f * cr * d;
        c = -2.0f * d;
        break;
    default:
        break;
    }
    GXInitLightAttnA(light, a, b, c);
}

void GXInitLightDistAttn(GXLightObj* light, f32 distance, f32 brightness, GXDistAttnFn fn) {
    if (distance < 0.0f || brightness <= 0.0f || brightness >= 1.0f) {
        fn = GX_DA_OFF;
    }

    f32 b = 0.0f, c = 0.0f;
    switch (fn) {
    case GX_DA_GENTLE:
        b = (1.0f - brightness) / (brightness * distance);
        break;
    case GX_DA_MEDIUM:
        b = 0.5f * (1.0f - brightness) / (brightness * distance);
        c = 0.5f * (1.0f - brightness) / (brightness * distance * distance);
        break;
    case GX_DA_STEEP:
        c = (1.0f - brightness) / (brightness * distance * distance);
        break;
    default:
        break;
    }
    GXInitLightAttnK(light, 1.0f, b, c);
}

void GXInitLightPos(GXLightObj* light, f32 x, f32 y, f32 z) {
    GXLightObjImpl impl = load<GXLightObjImpl>(light);
    impl.posX = x;
    impl.posY = y;
    impl.posZ = z;
    store(light, impl);
}

void GXGetLightPos(const GXLightObj* light, f32* x, f32* y, f32* z) {
    const GXLightObjImpl impl = load<GXLightObjImpl>(light);
    *x = impl.posX;
    *y = impl.posY;
    *z = impl.posZ;
}

// The hardware wants the direction negated
void GXInitLightDir(GXLightObj* light, f32 x, f32 y, f32 z) {
    GXLightObjImpl impl = load<GXLightObjImpl>(light);
    impl.dirX = -x;
    impl.dirY = -y;
    impl.dirZ = -z;
    store(light, impl);
}

void GXGetLightDir(const GXLightObj* light, f32* x, f32* y, f32* z) {
    const GXLightObjImpl impl = load<GXLightObjImpl>(light);
    *x = -impl.dirX;
    *y = -impl.dirY;
    *z = -impl.dirZ;
}

// Stores the half angle as direction and a very distant position
void GXInitSpecularDir(GXLightObj* light, f32 x, f32 y, f32 z) {
    constexpr f32 kFar = -999999999999999999.0f;
    const f32 hx = -x;
    const f32 hy = -y;
    const f32 hz = 1.0f - z;
    f32 mag = hx * hx + hy * hy + hz * hz;
    if (mag != 0.0f) {
        mag = 1.0f / std::sqrt(mag);
    }

    GXLightObjImpl impl = load<GXLightObjImpl>(light);
    impl.dirX = hx * mag;
    impl.dirY = hy * mag;
    impl.dirZ = hz * mag;
    impl.posX = kFar * x;
    impl.posY = kFar * y;
    impl.posZ = kFar * z;
    store(light, impl);
}

void GXInitLightColor(GXLightObj* light, GXColor color) {
    GXLightObjImpl impl = load<GXLightObjImpl>(light);
    impl.color = color;
    store(light, impl);
}

void GXLoadLightObjImm(const GXLightObj*, GXLightID) {}
void GXSetChanAmbColor(GXChannelID, GXColor) {}
void GXSetChanMatColor(GXChannelID, GXColor) {}
void GXSetNumChans(u8) {}
void GXSetChanCtrl(GXChannelID, GXBool, GXColorSrc, GXColorSrc, GXLightID, GXDiffuseFn,
                   GXAttnFn) {}

// ---------------------------------------------------------------------------
// Textures
// ---------------------------------------------------------------------------

u32 GXGetTexBufferSize(u16 width, u16 height, u32 format, GXBool mipmap, u8 maxLod) {
    u32 shiftX = 0, shiftY = 0; // log2 of the tile size

    switch (format) {
    case GX_TF_I4:
    case GX_TF_C4:
    case GX_TF_CMPR:
    case GX_CTF_R4:
    case GX_CTF_Z4:
        shiftX = 3;
        shiftY = 3;
        break;
    case GX_TF_I8:
    case GX_TF_IA4:
    case GX_TF_C8:
    case GX_TF_Z8:
    case GX_CTF_RA4:
    case GX_CTF_A8:
    case GX_CTF_R8:
    case GX_CTF_G8:
    case GX_CTF_B8:
    case GX_CTF_Z8M:
    case GX_CTF_Z8L:
        shiftX = 3;
        shiftY = 2;
        break;
    case GX_TF_IA8:
    case GX_TF_RGB565:
    case GX_TF_RGB5A3:
    case GX_TF_RGBA8:
    case GX_TF_C14X2:
    case GX_TF_Z16:
    case GX_TF_Z24X8:
    case GX_CTF_RA8:
    case GX_CTF_RG8:
    case GX_CTF_GB8:
    case GX_CTF_Z16L:
        shiftX = 2;
        shiftY = 2;
        break;
    default:
        break;
    }

    const u32 tileBytes = format == GX_TF_RGBA8 || format == GX_TF_Z24X8 ? 64 : 32;
    const u32 levels = mipmap == GX_TRUE ? maxLod : 1;
    u32 w = width, h = height, size = 0;

    for (u32 level = 0; level < levels; level++) {
        const u32 tilesX = (w + (1u << shiftX) - 1) >> shiftX;
        const u32 tilesY = (h + (1u << shiftY) - 1) >> shiftY;
        size += tilesX * tilesY * tileBytes;

        if (w == 1 && h == 1) {
            break;
        }
        w = std::max(w >> 1, 1u);
        h = std::max(h >> 1, 1u);
    }
    return size;
}

void GXInitTexObj(GXTexObj* obj, void* image, u16 width, u16 height, GXTexFmt format,
                  GXTexWrapMode wrapS, GXTexWrapMode wrapT, GXBool mipmap) {
    TexObjData tex = {};
    packPointer(tex.image, image);
    tex.width = width;
    tex.height = height;
    tex.format = static_cast<u8>(format);
    tex.wrapS = static_cast<u8>(wrapS);
    tex.wrapT = static_cast<u8>(wrapT);
    tex.magFilter = GX_LINEAR;
    tex.minFilter = GX_LINEAR;
    tex.edgeLod = GX_TRUE;

    if (mipmap) {
        const u32 fmt = static_cast<u32>(format);
        const bool indexed = fmt >= GX_TF_C4 && fmt <= GX_TF_C14X2;
        tex.mipmap = GX_TRUE;
        tex.minFilter = indexed ? GX_LIN_MIP_NEAR : GX_LIN_MIP_LIN;
        tex.maxLod = static_cast<u8>(log2Floor(std::max(width, height)) * 16);
    }

    std::memset(obj, 0, sizeof(*obj));
    store(obj, tex);
}

void GXInitTexObjCI(GXTexObj* obj, void* image, u16 width, u16 height, GXTexFmt format,
                    GXTexWrapMode wrapS, GXTexWrapMode wrapT, GXBool mipmap, u32 tlut) {
    GXInitTexObj(obj, image, width, height, format, wrapS, wrapT, mipmap);
    GXInitTexObjTlut(obj, tlut);
}

void GXInitTexObjLOD(GXTexObj* obj, GXTexFilter minFilter, GXTexFilter magFilter, f32 minLod,
                     f32 maxLod, f32 lodBias, GXBool biasClamp, GXBool edgeLod,
                     GXAnisotropy anisotropy) {
    if (lodBias < -4.0f) {
        lodBias = -4.0f;
    } else if (lodBias >= 4.0f) {
        lodBias = 3.99f;
    }

    TexObjData tex = load<TexObjData>(obj);
    tex.minFilter = static_cast<u8>(minFilter);
    tex.magFilter = static_cast<u8>(sanitizeMagFilter(magFilter));
    tex.minLod = static_cast<u8>(16.0f * std::clamp(minLod, 0.0f, 10.0f));
    tex.maxLod = static_cast<u8>(16.0f * std::clamp(maxLod, 0.0f, 10.0f));
    tex.lodBias = static_cast<s8>(32.0f * lodBias);
    tex.biasClamp = biasClamp != GX_FALSE;
    tex.edgeLod = edgeLod != GX_FALSE;
    tex.anisotropy = static_cast<u8>(anisotropy);
    store(obj, tex);
}

void GXInitTexObjFilter(GXTexObj* obj, GXTexFilter minFilter, GXTexFilter magFilter) {
    TexObjData tex = load<TexObjData>(obj);
    tex.minFilter = static_cast<u8>(minFilter);
    tex.magFilter = static_cast<u8>(sanitizeMagFilter(magFilter));
    store(obj, tex);
}

void GXInitTexObjTlut(GXTexObj* obj, u32 tlut) {
    TexObjData tex = load<TexObjData>(obj);
    tex.tlut = tlut;
    store(obj, tex);
}

void GXGetTexObjLODAll(const GXTexObj* obj, GXTexFilter* minFilter, GXTexFilter* magFilter,
                       f32* minLod, f32* maxLod, f32* lodBias, GXBool* biasClamp,
                       GXBool* edgeLod, GXAnisotropy* anisotropy) {
    const TexObjData tex = load<TexObjData>(obj);
    *minFilter = static_cast<GXTexFilter>(tex.minFilter);
    *magFilter = static_cast<GXTexFilter>(tex.magFilter);
    *minLod = tex.minLod / 16.0f;
    *maxLod = tex.maxLod / 16.0f;
    *lodBias = tex.lodBias / 32.0f;
    *biasClamp = tex.biasClamp;
    *edgeLod = tex.edgeLod;
    *anisotropy = static_cast<GXAnisotropy>(tex.anisotropy);
}

u16 GXGetTexObjWidth(const GXTexObj* obj) {
    return load<TexObjData>(obj).width;
}

u16 GXGetTexObjHeight(const GXTexObj* obj) {
    return load<TexObjData>(obj).height;
}

GXTexFmt GXGetTexObjFmt(const GXTexObj* obj) {
    return static_cast<GXTexFmt>(load<TexObjData>(obj).format);
}

GXTexWrapMode GXGetTexObjWrapS(GXTexObj* obj) {
    return static_cast<GXTexWrapMode>(load<TexObjData>(obj).wrapS);
}

GXTexWrapMode GXGetTexObjWrapT(GXTexObj* obj) {
    return static_cast<GXTexWrapMode>(load<TexObjData>(obj).wrapT);
}

u32 GXGetTexObjTlut(GXTexObj* obj) {
    return load<TexObjData>(obj).tlut;
}

void GXInitTlutObj(GXTlutObj* obj, const void* lut, GXTlutFmt format, u16 entries) {
    TlutObjData tlut = {};
    packPointer(tlut.lut, lut);
    tlut.entries = entries;
    tlut.format = static_cast<u16>(format);
    store(obj, tlut);
}

void GXLoadTexObj(const GXTexObj*, GXTexMapID) {}
void GXLoadTlut(GXTlutObj*, u32) {}
void GXInvalidateTexAll(void) {}

// ---------------------------------------------------------------------------
// TEV, indirect textures
// ---------------------------------------------------------------------------

void GXSetNumTevStages(u8) {}
void GXSetTevOp(GXTevStageID, GXTevMode) {}
void GXSetTevColorIn(GXTevStageID, GXTevColorArg, GXTevColorArg, GXTevColorArg, GXTevColorArg) {}
void GXSetTevAlphaIn(GXTevStageID, GXTevAlphaArg, GXTevAlphaArg, GXTevAlphaArg, GXTevAlphaArg) {}
void GXSetTevColorOp(GXTevStageID, GXTevOp, GXTevBias, GXTevScale, GXBool, GXTevRegID) {}
void GXSetTevAlphaOp(GXTevStageID, GXTevOp, GXTevBias, GXTevScale, GXBool, GXTevRegID) {}
void GXSetTevColor(GXTevRegID, GXColor) {}
void GXSetTevColorS10(GXTevRegID, GXColorS10) {}
void GXSetTevKColor(GXTevKColorID, GXColor) {}
void GXSetTevKColorSel(GXTevStageID, GXTevKColorSel) {}
void GXSetTevKAlphaSel(GXTevStageID, GXTevKAlphaSel) {}
void GXSetTevSwapMode(GXTevStageID, GXTevSwapSel, GXTevSwapSel) {}
void GXSetTevSwapModeTable(GXTevSwapSel, GXTevColorChan, GXTevColorChan, GXTevColorChan,
                           GXTevColorChan) {}
void GXSetTevOrder(GXTevStageID, GXTexCoordID, GXTexMapID, GXChannelID) {}
void GXSetTevDirect(GXTevStageID) {}
void GXSetTevIndirect(GXTevStageID, GXIndTexStageID, GXIndTexFormat, GXIndTexBiasSel,
                      GXIndTexMtxID, GXIndTexWrap, GXIndTexWrap, GXBool, GXBool,
                      GXIndTexAlphaSel) {}
void GXSetTevIndWarp(GXTevStageID, GXIndTexStageID, GXBool, GXBool, GXIndTexMtxID) {}
void GXSetNumIndStages(u8) {}
void GXSetIndTexMtx(GXIndTexMtxID, const f32[2][3], s8) {}
void GXSetIndTexCoordScale(GXIndTexStageID, GXIndTexScale, GXIndTexScale) {}
void GXSetIndTexOrder(GXIndTexStageID, GXTexCoordID, GXTexMapID) {}

// ---------------------------------------------------------------------------
// Pixel processing
// ---------------------------------------------------------------------------

void GXSetAlphaCompare(GXCompare, u8, GXAlphaOp, GXCompare, u8) {}
void GXSetZTexture(GXZTexOp, GXTexFmt, u32) {}
void GXSetBlendMode(GXBlendMode, GXBlendFactor, GXBlendFactor, GXLogicOp) {}
void GXSetColorUpdate(GXBool) {}
void GXSetAlphaUpdate(GXBool) {}
void GXSetZMode(GXBool, GXCompare, GXBool) {}
void GXSetZCompLoc(GXBool) {}
void GXSetPixelFmt(GXPixelFmt, GXZFmt16) {}
void GXSetDither(GXBool) {}
void GXSetFieldMode(GXBool, GXBool) {}
void GXSetFog(GXFogType, GXColor, f32, f32, f32, f32) {}
void GXSetFogRangeAdj(GXBool, u16, const GXFogAdjTable*) {}

void GXInitFogAdjTable(GXFogAdjTable* table, u16 width, const Mtx44 proj) {
    f32 nearZ, sideX;
    if (proj[3][3] == 0.0f) {
        nearZ = proj[2][3] / (proj[2][2] - 1.0f);
        sideX = nearZ / proj[0][0];
    } else {
        sideX = 1.0f / proj[0][0];
        nearZ = 1.7320508f * sideX;
    }

    for (u32 i = 0; i < GX_FOG_ADJ_TABLE_SZ; i++) {
        const f32 x = static_cast<f32>((i + 1) * 32) * (2.0f / width) * sideX;
        const f32 k = std::sqrt(1.0f + (x * x) / (nearZ * nearZ));
        table->r[i] = static_cast<u16>(static_cast<u32>(k * 256.0f) & 0xFFF);
    }
}

// ---------------------------------------------------------------------------
// Frame buffer copy
// ---------------------------------------------------------------------------

void GXSetDispCopySrc(u16, u16, u16, u16 height) {
    s_dispCopyHeight = height;
}

void GXSetTexCopySrc(u16, u16, u16, u16) {}
void GXSetDispCopyDst(u16, u16) {}
void GXSetTexCopyDst(u16, u16, GXTexFmt, GXBool) {}
void GXSetDispCopyGamma(u32) {}
void GXSetCopyClear(GXColor, u32) {}
void GXSetCopyFilter(GXBool, const u8[12][2], GXBool, const u8[GX_VFILTER_SZ]) {}
void GXCopyDisp(void*, GXBool) {}
void GXCopyTex(void*, GXBool) {}

f32 GXGetYScaleFactor(u16 efbHeight, u16 xfbHeight) {
    if (efbHeight == 0 || xfbHeight == 0) {
        return 1.0f;
    }

    u32 height = xfbHeight;
    f32 scale = static_cast<f32>(height) / efbHeight;
    u32 lines = getNumXfbLines(efbHeight, getCopyStep(scale));

    while (lines > xfbHeight && height > 1) {
        height--;
        scale = static_cast<f32>(height) / efbHeight;
        lines = getNumXfbLines(efbHeight, getCopyStep(scale));
    }

    f32 best = scale;
    while (lines < xfbHeight) {
        height++;
        best = scale;
        scale = static_cast<f32>(height) / efbHeight;
        lines = getNumXfbLines(efbHeight, getCopyStep(scale));
    }
    return best;
}

u32 GXSetDispCopyYScale(f32 scaleY) {
    return getNumXfbLines(s_dispCopyHeight, getCopyStep(scaleY));
}

void GXAdjustForOverscan(const GXRenderModeObj* in, GXRenderModeObj* out, u16 hor, u16 ver) {
    const GXRenderModeObj mode = *in; // may be the same object
    const u32 hor2 = hor * 2;
    const u32 ver2 = ver * 2;
    const u32 scan = VI_TVMODE_SCANMODE(mode.viTVmode);
    const u32 efbCut = mode.xfbHeight != 0 ? ver2 * mode.efbHeight / mode.xfbHeight : 0;
    const bool halfXfb = mode.xFBmode == VI_XFBMODE_SF && scan == VI_SCANMODE_INT;

    *out = mode;
    out->fbWidth = static_cast<u16>(mode.fbWidth - hor2);
    out->efbHeight = static_cast<u16>(mode.efbHeight - efbCut);
    out->xfbHeight = static_cast<u16>(mode.xfbHeight - (halfXfb ? ver : ver2));
    out->viWidth = static_cast<u16>(mode.viWidth - hor2);
    out->viHeight = static_cast<u16>(mode.viHeight - (scan == VI_SCANMODE_DS ? ver2 * 2 : ver2));
    out->viXOrigin = static_cast<u16>(mode.viXOrigin + hor);
    out->viYOrigin = static_cast<u16>(mode.viYOrigin + ver);
}

// ---------------------------------------------------------------------------
// Render modes
// ---------------------------------------------------------------------------

GXRenderModeObj GXNtsc240Ds = {
    VI_TVMODE_NTSC_DS, 640, 240, 240, 40, 0, 640, 480, VI_XFBMODE_SF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXNtsc480IntDf = {
    VI_TVMODE_NTSC_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {8, 8, 10, 12, 10, 8, 8}};

GXRenderModeObj GXNtsc480Int = {
    VI_TVMODE_NTSC_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXNtsc480Prog = {
    VI_TVMODE_NTSC_PROG, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_SF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXNtsc480ProgSoft = {
    VI_TVMODE_NTSC_PROG, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_SF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {8, 8, 10, 12, 10, 8, 8}};

GXRenderModeObj GXMpal240Ds = {
    VI_TVMODE_MPAL_DS, 640, 240, 240, 40, 0, 640, 480, VI_XFBMODE_SF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXMpal480IntDf = {
    VI_TVMODE_MPAL_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {8, 8, 10, 12, 10, 8, 8}};

GXRenderModeObj GXMpal480Int = {
    VI_TVMODE_MPAL_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXMpal480Prog = {
    VI_TVMODE_MPAL_PROG, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_SF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXMpal480ProgSoft = {
    VI_TVMODE_MPAL_PROG, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_SF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {8, 8, 10, 12, 10, 8, 8}};

GXRenderModeObj GXPal264Ds = {
    VI_TVMODE_PAL_DS, 640, 264, 264, 40, 11, 640, 528, VI_XFBMODE_SF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXPal528IntDf = {
    VI_TVMODE_PAL_INT, 640, 528, 528, 40, 23, 640, 528, VI_XFBMODE_DF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {8, 8, 10, 12, 10, 8, 8}};

GXRenderModeObj GXPal528Int = {
    VI_TVMODE_PAL_INT, 640, 528, 528, 40, 23, 640, 528, VI_XFBMODE_DF, GX_FALSE,
    GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXEurgb60Hz240Ds = {
    VI_TVMODE_EURGB60_DS, 640, 240, 240, 40, 0, 640, 480, VI_XFBMODE_SF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXEurgb60Hz480IntDf = {
    VI_TVMODE_EURGB60_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {8, 8, 10, 12, 10, 8, 8}};

GXRenderModeObj GXEurgb60Hz480Int = {
    VI_TVMODE_EURGB60_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXEurgb60Hz480Prog = {
    VI_TVMODE_EURGB60_PROG, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_SF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {0, 0, 21, 22, 21, 0, 0}};

GXRenderModeObj GXEurgb60Hz480ProgSoft = {
    VI_TVMODE_EURGB60_PROG, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_SF,
    GX_FALSE, GX_FALSE,
    {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
    {8, 8, 10, 12, 10, 8, 8}};

} // extern "C"
