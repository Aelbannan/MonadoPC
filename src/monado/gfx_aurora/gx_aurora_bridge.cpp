// The GX functions that the game cannot take from Aurora directly; GXHost.h lists
// them and why. The render modes, GXInitFogAdjTable and the texture objects are in
// src/monado/gfx_common.

#include "../gfx_common/gx_tex_obj.hpp"
#include "aurora_host.hpp"
#include "vi_aurora.hpp"

#include <monado/arena.hpp>
#include <monolib/scn/VertexArray.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace host = monado::aurora_host;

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
    host::setArray(attr, base, std::min(size, getReadableSize(base)), stride, native);
}

static const ml::SetVertexArrayFn s_setVertexArray = ml::gpHostSetVertexArray = setVertexArray;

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
