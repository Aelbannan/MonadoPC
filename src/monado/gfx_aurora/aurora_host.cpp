// See aurora_host.hpp. This file only sees Aurora's headers.

#include "aurora_host.hpp"
#include "aurora_abi.hpp"
#include "input_aurora.hpp"

#include <aurora/aurora.h>
#include <aurora/event.h>
#include <aurora/gfx.h>
#include <dolphin/gx.h>
#include <dolphin/vi.h>
#include <revolution/kpad.h>
#include <revolution/wpad.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

MONADO_CHECK_SHARED_ABI();
static_assert(sizeof(GXTexObj) == 64 && sizeof(GXTlutObj) == 40 && sizeof(KPADStatus) == 132);

namespace monado {
namespace aurora_host {
namespace {

uint64_t hashBytes(const void* data, size_t size) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    uint64_t hash = 0xCBF29CE484222325;
    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ bytes[i]) * 0x100000001B3;
    }
    return hash ^ hash >> 32;
}

struct TextureSlot {
    uint32_t generation;
    uint32_t key[7];
    GXTexObj obj;
};

struct TlutSlot {
    const void* data;
    uint64_t contentHash;
    uint32_t format;
    uint16_t entries;
    GXTlutObj obj;
};

// Direct-mapped: a collision only costs a new object
TextureSlot s_textures[1024];
TlutSlot s_tluts[256];
// Of the valid slots of s_textures; never 0
uint32_t s_generation = 1;

} // namespace

// ---------------------------------------------------------------------------
// Frames
// ---------------------------------------------------------------------------

bool pollEvents() {
    bool open = true;
    for (const AuroraEvent* event = aurora_update(); event != nullptr && event->type != AURORA_NONE;
         event++) {
        if (event->type == AURORA_EXIT) {
            open = false;
        }
    }
    return open;
}

bool beginFrame() { return aurora_begin_frame(); }

void endFrame() { aurora_end_frame(); }

void disableVsync() { aurora_enable_vsync(false); }

void shutdownAndExit(int code) {
    aurora_shutdown();
    std::fflush(stdout);
    std::fflush(stderr);
    // Without static destructors: other threads of the game still run
    std::_Exit(code);
}

void configureVideo(const void* renderMode) {
    VIConfigure(static_cast<const GXRenderModeObj*>(renderMode));
}

// ---------------------------------------------------------------------------
// Graphics FIFO
// ---------------------------------------------------------------------------

void write8(uint8_t value) { GXCmd1u8(value); }
void write16(uint16_t value) { GXCmd1u16(value); }
void write32(uint32_t value) { GXCmd1u32(value); }

// Like GXBegin, but without the bookkeeping for GXEnd, which the game rarely
// calls. The draw is published with the next display list, copy or GXDrawDone.
void beginDraw(uint8_t opcode, uint16_t vertexCount) {
    GXFlush();
    GXCmd1u8(opcode);
    GXCmd1u16(vertexCount);
}

void copyDisplay(void* xfb, bool clear) { GXCopyDisp(xfb, clear ? GX_TRUE : GX_FALSE); }

void setArray(uint32_t attr, const void* data, uint32_t size, uint8_t stride, bool littleEndian) {
    GXSetArray(static_cast<GXAttr>(attr), data, size, stride, littleEndian);
}

void setFog(uint32_t type, float startZ, float endZ, float nearZ, float farZ,
            const uint8_t (&rgba)[4]) {
    GXSetFog(static_cast<GXFogType>(type), startZ, endZ, nearZ, farZ,
             GXColor{rgba[0], rgba[1], rgba[2], rgba[3]});
}

// ---------------------------------------------------------------------------
// Textures
// ---------------------------------------------------------------------------

void loadTexture(const uint32_t (&key)[7], const Texture& texture, uint32_t map) {
    TextureSlot& slot = s_textures[hashBytes(key, sizeof(key)) % std::size(s_textures)];

    if (slot.generation != s_generation || std::memcmp(slot.key, key, sizeof(key)) != 0) {
        const auto wrapS = static_cast<GXTexWrapMode>(texture.wrapS);
        const auto wrapT = static_cast<GXTexWrapMode>(texture.wrapT);
        const GXBool mipmap = texture.mipmap ? GX_TRUE : GX_FALSE;

        if (texture.format >= GX_TF_C4 && texture.format <= GX_TF_C14X2) {
            GXInitTexObjCI(&slot.obj, texture.image, texture.width, texture.height,
                           static_cast<GXCITexFmt>(texture.format), wrapS, wrapT, mipmap,
                           texture.tlut);
        } else {
            GXInitTexObj(&slot.obj, texture.image, texture.width, texture.height,
                         static_cast<GXTexFmt>(texture.format), wrapS, wrapT, mipmap);
        }
        GXInitTexObjLOD(&slot.obj, static_cast<GXTexFilter>(texture.minFilter),
                        static_cast<GXTexFilter>(texture.magFilter), texture.minLod, texture.maxLod,
                        texture.lodBias, texture.biasClamp, texture.edgeLod,
                        static_cast<GXAnisotropy>(texture.anisotropy));

        std::memcpy(slot.key, key, sizeof(key));
        slot.generation = s_generation;
    }
    GXLoadTexObj(&slot.obj, static_cast<GXTexMapID>(map));
}

// GXLoadTlut reads the palette from memory each time, so a changed palette needs
// no invalidation.
void loadTlut(const void* data, uint32_t format, uint16_t entries, uint32_t index) {
    const uint64_t contentHash = hashBytes(data, entries * sizeof(uint16_t));
    TlutSlot& slot = s_tluts[(contentHash ^ hashBytes(&data, sizeof(data))) % std::size(s_tluts)];

    if (slot.data != data || slot.contentHash != contentHash || slot.format != format ||
        slot.entries != entries) {
        GXInitTlutObj(&slot.obj, data, static_cast<GXTlutFmt>(format), entries);
        slot.data = data;
        slot.contentHash = contentHash;
        slot.format = format;
        slot.entries = entries;
    }
    GXLoadTlut(&slot.obj, index);
}

void invalidateTextures() {
    if (++s_generation == 0) {
        std::memset(s_textures, 0, sizeof(s_textures));
        s_generation = 1;
    }
    GXInvalidateTexAll();
}

// ---------------------------------------------------------------------------
// Wii Remotes
// ---------------------------------------------------------------------------

void initPads() {
    KPADInit();
    input_aurora::init();
}

bool isPadConnected(int32_t chan) { return WPADProbe(chan, nullptr) == WPAD_ERR_NONE; }

int32_t readPad(int32_t chan, void* samples, size_t stride, int32_t count) {
    KPADStatus read[16];
    const int32_t wanted = std::min<int32_t>(count, std::size(read));
    const int32_t got = KPADRead(chan, read, wanted);

    for (int32_t i = 0; i < got; i++) {
        uint8_t* sample = static_cast<uint8_t*>(samples) + i * stride;
        std::memset(sample, 0, stride);
        std::memcpy(sample, &read[i], sizeof(read[i]));
    }
    return got;
}

} // namespace aurora_host
} // namespace monado
