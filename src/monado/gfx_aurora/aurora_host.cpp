// See aurora_host.hpp. This file only sees Aurora's headers.

#include "aurora_host.hpp"
#include "../../../include/monado/config.hpp"
#include "aurora_abi.hpp"
#include "input_aurora.hpp"

#include <aurora/aurora.h>
#include <aurora/event.h>
#include <aurora/gfx.h>
#include <dolphin/gx.h>
#include <dolphin/gx/GXAurora.h>
#include <dolphin/vi.h>
#include <revolution/kpad.h>
#include <revolution/wpad.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_time.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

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

struct Size {
    uint32_t width, height;
};

// What Metal, Direct3D and nearly all Vulkan devices can draw to
constexpr uint32_t kMaxFrameBufferSize = 16384;

Size s_window = {0, 0}; // in pixels
// Aurora's own until VIConfigure
Size s_renderMode = {640, 480};

struct Screenshot {
    AuroraReadbackStream stream = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::string path;
};

std::string s_userDir;
bool s_screenshotRequested = false;
std::vector<Screenshot> s_screenshots;

// Aurora's frame buffer has the size of the window unless it is given a scale, which is relative
// to the render mode. So the scale depends on both, and has to follow their changes.
void updateResolutionScale() {
    const uint32_t wanted = static_cast<uint32_t>(config::get().resolutionScale);
    if (wanted <= 1 || s_window.width == 0 || s_window.height == 0 || s_renderMode.width == 0 ||
        s_renderMode.height == 0) {
        return;
    }
    const double limit =
        static_cast<double>(kMaxFrameBufferSize) / std::max(s_window.width, s_window.height);
    const double multiple = std::min<double>(wanted, limit);
    // Aurora scales the side that needs less, and derives the other from the window's aspect
    const double x = static_cast<double>(s_window.width) / s_renderMode.width;
    const double y = static_cast<double>(s_window.height) / s_renderMode.height;
    VISetFrameBufferScale(static_cast<float>(multiple * std::min(x, y)));
}

void handleKey(const SDL_KeyboardEvent& key) {
    if (key.repeat) {
        return;
    }
    if (key.scancode == SDL_SCANCODE_F11) {
        VISetWindowFullscreen(!VIGetWindowFullscreen());
    } else if (key.scancode == SDL_SCANCODE_F12) {
        s_screenshotRequested = true;
    }
}

// Named after the current time. Empty if there is no place for it.
std::string makeScreenshotPath() {
    const std::string directory = s_userDir + "screenshots";
    SDL_Time now;
    SDL_DateTime date;
    if (s_userDir.empty() || !SDL_CreateDirectory(directory.c_str()) ||
        !SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &date, true)) {
        return "";
    }
    char name[80];
    std::snprintf(name, sizeof(name), "/monado_%04d-%02d-%02d_%02d-%02d-%02d-%03d.png", date.year,
                  date.month, date.day, date.hour, date.minute, date.second,
                  date.nanosecond / 1000000);
    return directory + name;
}

bool savePng(const std::string& path, uint32_t width, uint32_t height, std::vector<uint8_t>& rgba) {
    // The alpha of the frame buffer is not shown
    SDL_Surface* source =
        SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height),
                              SDL_PIXELFORMAT_RGBX32, rgba.data(), static_cast<int>(width * 4));
    SDL_Surface* rgb = source != nullptr ? SDL_ConvertSurface(source, SDL_PIXELFORMAT_RGB24) : nullptr;
    const bool saved = rgb != nullptr && SDL_SavePNG(rgb, path.c_str());
    SDL_DestroySurface(rgb);
    SDL_DestroySurface(source);
    return saved;
}

} // namespace

// ---------------------------------------------------------------------------
// Frames
// ---------------------------------------------------------------------------

void start(uint32_t windowWidth, uint32_t windowHeight, const char* userDir) {
    s_window = {windowWidth, windowHeight};
    s_userDir = userDir != nullptr ? userDir : "";
    updateResolutionScale();
}

bool pollEvents() {
    bool open = true;
    for (const AuroraEvent* event = aurora_update(); event != nullptr && event->type != AURORA_NONE;
         event++) {
        if (event->type == AURORA_EXIT) {
            open = false;
        } else if (event->type == AURORA_WINDOW_RESIZED) {
            s_window = {event->windowSize.native_fb_width, event->windowSize.native_fb_height};
            updateResolutionScale();
        } else if (event->type == AURORA_SDL_EVENT && event->sdl.type == SDL_EVENT_KEY_DOWN) {
            handleKey(event->sdl.key);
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
    const auto* mode = static_cast<const GXRenderModeObj*>(renderMode);
    VIConfigure(mode);
    s_renderMode = {mode->fbWidth, mode->efbHeight};
    updateResolutionScale();
}

void captureScreenshot() {
    if (!s_screenshotRequested) {
        return;
    }
    s_screenshotRequested = false;

    Screenshot shot;
    shot.path = makeScreenshotPath();
    if (shot.path.empty()) {
        std::fprintf(stderr, "[screenshot] no directory to save to: %s\n", SDL_GetError());
        return;
    }
    shot.stream = AuroraReadbackCreateStream();
    if (AuroraReadbackCaptureColor(shot.stream, 0, &shot.width, &shot.height) != GX_TRUE) {
        std::fprintf(stderr, "[screenshot] cannot capture the picture\n");
        AuroraReadbackDestroyStream(shot.stream);
        return;
    }
    s_screenshots.push_back(std::move(shot));
}

void saveScreenshots() {
    for (auto shot = s_screenshots.begin(); shot != s_screenshots.end();) {
        std::vector<uint8_t> rgba(size_t{shot->width} * shot->height * 4);
        AuroraReadbackDest dest = {0, rgba.data(), static_cast<u32>(rgba.size()), GX_FALSE};
        AuroraReadbackGet(shot->stream, &dest, 1);
        if (dest.found != GX_TRUE) {
            ++shot;
            continue;
        }
        if (savePng(shot->path, shot->width, shot->height, rgba)) {
            std::printf("[screenshot] %s, %ux%u\n", shot->path.c_str(), shot->width, shot->height);
        } else {
            std::fprintf(stderr, "[screenshot] cannot write %s: %s\n", shot->path.c_str(),
                         SDL_GetError());
        }
        AuroraReadbackDestroyStream(shot->stream);
        shot = s_screenshots.erase(shot);
    }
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
