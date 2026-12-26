#pragma once

// The calls into Aurora that need its own headers, in plain types. Neither the
// game's SDK headers nor Aurora's are visible here: they declare the same names.

#include <cstddef>
#include <cstdint>

namespace monado {
namespace aurora_host {

// --- Frames. Only for the thread that runs the window. ---

// False once the user asked to close the window.
bool pollEvents();
// False while there is nothing to draw to.
bool beginFrame();
void endFrame();
void disableVsync();
[[noreturn]] void shutdownAndExit(int code);

// Takes a GXRenderModeObj.
void configureVideo(const void* renderMode);

// --- Graphics FIFO ---

void write8(uint8_t value);
void write16(uint16_t value);
void write32(uint32_t value);
void beginDraw(uint8_t opcode, uint16_t vertexCount);
void copyDisplay(void* xfb, bool clear);

void setArray(uint32_t attr, const void* data, uint32_t size, uint8_t stride, bool littleEndian);
void setFog(uint32_t type, float startZ, float endZ, float nearZ, float farZ,
            const uint8_t (&rgba)[4]);

// --- Textures ---

struct Texture {
    const void* image;
    uint32_t tlut;
    uint32_t format;
    uint16_t width, height;
    uint8_t wrapS, wrapT;
    uint8_t minFilter, magFilter;
    float minLod, maxLod, lodBias;
    uint8_t anisotropy;
    bool mipmap, biasClamp, edgeLod;
};

// An Aurora texture object is an identity: Aurora keeps what it uploaded for one
// until the object changes. `key` identifies the description (it is compared,
// not dereferenced later), so that equal descriptions share an object.
void loadTexture(const uint32_t (&key)[7], const Texture& texture, uint32_t map);
void loadTlut(const void* data, uint32_t format, uint16_t entries, uint32_t slot);
// Texture memory may have changed: the next loads get new objects.
void invalidateTextures();

// --- Wii Remotes ---

void initPads();
bool isPadConnected(int32_t chan);
// Writes up to `count` samples, `stride` bytes apart. Returns their number.
int32_t readPad(int32_t chan, void* samples, size_t stride, int32_t count);

} // namespace aurora_host
} // namespace monado
