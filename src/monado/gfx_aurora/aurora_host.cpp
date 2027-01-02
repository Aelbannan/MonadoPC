// See aurora_host.hpp. This file only sees Aurora's headers.

#include "aurora_host.hpp"
#include "../../../include/monado/maps.hpp"
#include "../../../include/monado/config.hpp"
#include "../../../include/monado/fast_loading.hpp"
#include "../../../include/monado/steady_frames.hpp"
#include "../../../include/monado/timings.hpp"
#include "ambient_occlusion.hpp"
#include "painted_distance.hpp"
#include "soft_picture.hpp"
#include "button_prompts.hpp"
#include "metal_reflections.hpp"
#include "energy_lines.hpp"
#include "character_shadows.hpp"
#include "fxaa.hpp"
#include "picture_finish.hpp"
#include "plant_marks.hpp"
#include "smaa.hpp"
#include "overlay_pipeline.hpp"
#include "lamp_tiles.hpp"
#include "scenery_lamps.hpp"
#include "scenery_shadows.hpp"
#include "water.hpp"
#include "aurora_abi.hpp"
#include "input_aurora.hpp"
#include "screenshot.hpp"
#include "video_capture.hpp"
#include "../recording/recorder.hpp"
#include "../ui/monado_ui.hpp"
#include "../update/update_checker.hpp"
#ifdef MONADO_HAS_TEST_RPC
#include "../test_rpc/test_rpc.hpp"
#endif

#include <aurora/aurora.h>
#include <aurora/event.h>
#include <aurora/gfx.h>
#include <aurora/dl.hpp>
#include <aurora/gfx.hpp>
#include <dolphin/gx.h>
#include <dolphin/gx/GXAurora.h>
#include <dolphin/vi.h>
#include <revolution/kpad.h>
#include <revolution/wpad.h>

// After dolphin/gx.h, whose types it uses
#include <aurora/texture.hpp>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_time.h>

#include <backends/imgui_impl_wgpu.h>
#include <imgui.h>

#include <algorithm>
#include <utility>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

MONADO_CHECK_SHARED_ABI();
static_assert(sizeof(GXTexObj) == 64 && sizeof(GXTlutObj) == 40 && sizeof(KPADStatus) == 132);

// Aurora has these, but does not declare them
extern "C" {
void GXGetLightAttnA(const GXLightObj* light, float* a0, float* a1, float* a2);
void GXGetLightAttnK(const GXLightObj* light, float* k0, float* k1, float* k2);
}

namespace monado {
namespace audio {
void updateOutputVolume(); // output_sdl3.cpp
}

namespace aurora_host {
namespace {

uint64_t hashBytes(const void* data, size_t size) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    uint64_t hash = 0xCBF29CE484222325ull ^ size;
    size_t i = 0;
    for (; i + 8 <= size; i += 8) {
        uint64_t word;
        std::memcpy(&word, bytes + i, sizeof(word));
        hash ^= word;
        hash *= 0x9E3779B185EBCA87ull;
        hash ^= hash >> 33;
    }
    for (; i < size; i++) {
        hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    }
    return hash ^ (hash >> 32);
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

// Direct-mapped: a collision only costs a new object, for which Aurora hashes the texture again but
// uploads nothing. A scene has some hundred textures.
TextureSlot s_textures[4096];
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
uint32_t s_screenshotFrame = 0;
uint32_t s_screenshotFrameLimit = 0;

bool s_black = false;
bool s_uiFrame = false; // ImGui has a frame that is not rendered yet
bool s_fastForward = false;
bool s_frameSkipped = false;
std::optional<bool> s_requestedFullscreen;
bool s_reloadTexturePacks = false;
bool s_drawsWait = false; // what updateDrawsBlocking last chose
aurora::texture::ReplacementGroup s_texturePacks;

// What applySettings last passed on
struct Applied {
    int resolutionScale;
    bool vsync;
    float volume;
    bool mute;
    bool texturePacks;
    config::AnisotropicFiltering anisotropicFiltering;
    int windowWidth;
    int windowHeight;
};
std::optional<Applied> s_applied;
bool s_samplersChanged = false; // since the last texture was loaded

// Of the picture's size to the window's.
double getPictureMultiple() {
    const int wanted = config::getResolutionScale(config::get().resolutionScale, static_cast<int>(s_window.width),
                                                  static_cast<int>(s_window.height));
    return std::min<double>(wanted, static_cast<double>(kMaxFrameBufferSize) /
                                        std::max<uint32_t>({s_window.width, s_window.height, 1}));
}

// Aurora's frame buffer has the size of the window unless it is given a scale, which is relative
// to the render mode. So the scale depends on both, and has to follow their changes.
void updateResolutionScale() {
    const double multiple = getPictureMultiple();
    // Averages all the pixels of a larger picture. The bilinear filter reads 2x2 of them at most:
    // enough for 2x, but only the middle one counts at 3x, and 4 of 16 at 4x.
    aurora_set_resampler(multiple > 1.0 ? SAMPLER_AREA : SAMPLER_BILINEAR);
    if (multiple == 1.0) {
        VISetFrameBufferScale(0.0f); // the size of the window
        return;
    }
    if (s_window.width == 0 || s_window.height == 0 || s_renderMode.width == 0 ||
        s_renderMode.height == 0) {
        return;
    }
    // Aurora scales the side that needs less, and derives the other from the window's aspect
    const double x = static_cast<double>(s_window.width) / s_renderMode.width;
    const double y = static_cast<double>(s_window.height) / s_renderMode.height;
    VISetFrameBufferScale(static_cast<float>(multiple * std::min(x, y)));
}

void updateTexturePacks(bool enabled) {
    aurora::texture::unregister_replacements(s_texturePacks);
    s_texturePacks = {};
    const std::string directory = getTexturePackDir();
    if (enabled && !directory.empty()) {
        // Creates the directory
        s_texturePacks = aurora::texture::load_replacement_directory(
            std::filesystem::path(reinterpret_cast<const char8_t*>(directory.c_str())));
    }
}

// Aurora compiles the pipeline of a draw with a new GX state in the background, and leaves such draws
// out until then, unless they are told to wait. With an empty pipeline cache that is most of a scene.
//
// Refcounted so scoped CBlockingDraws (movies, menus) never turn async_shaders on mid-frame
// or interfere with nested scopes.
int s_blockingDepth = 0;

void updateDrawsBlocking() {
    const bool wait = s_blockingDepth > 0 || !config::get().asyncShaders;
    if (wait != s_drawsWait) {
        AuroraSetDrawsBlocking(wait);
        s_drawsWait = wait;
    }
}

uint8_t getModelLightOptions() {
    return (config::getPixelLighting() ? AURORA_LIGHT_PER_PIXEL : 0) |
           (config::getSoftHighlights() ? AURORA_LIGHT_SOFT_HIGHLIGHTS : 0);
}

uint8_t getMetalModelLightOptions(bool hasEnergyLines) {
    return getModelLightOptions() | (config::getMetalShine() > 0 ? AURORA_LIGHT_POLISHED : 0) |
           (config::getEnergyLines() > 0 && hasEnergyLines ? AURORA_LIGHT_GLOWING_LINES : 0);
}

uint8_t getSceneryLightOptions(bool isOfMetal) {
    return (config::getSceneryPixelLighting() ? AURORA_LIGHT_PER_PIXEL : 0) |
           (config::getSoftHighlights() ? AURORA_LIGHT_SOFT_HIGHLIGHTS : 0) |
           (config::getSurfaceRelief() > 0 ? AURORA_LIGHT_RELIEF : 0) |
           (config::getMetalShine() > 0 && isOfMetal ? AURORA_LIGHT_METAL : 0);
}

std::atomic<uint32_t> s_players{1}; // that have a picture of their own

void updateDrawBuffers() {
    aurora_reserve_draw_buffers(static_cast<uint32_t>(
        config::getDrawBufferScale(config::get(), static_cast<int>(s_players.load(std::memory_order_relaxed)))));
}

// Passes the settings that have changed on to Aurora and SDL. Those that are not here are read
// where they matter.
void applySettings() {
    ui::applyChanges();
    const config::Config& config = config::get();
    updateDrawBuffers();
    const Applied wanted = {config.resolutionScale, config.vsync && !s_fastForward,
                            config.audioVolume, config.audioMute, config.texturePacks,
                            config.anisotropicFiltering,
                            config.windowWidth, config.windowHeight};

    if (s_window.height != 0) {
        config::setRuntimeAspect(static_cast<float>(s_window.width) /
                                 static_cast<float>(s_window.height));
    }
    if (s_applied && (s_applied->windowWidth != wanted.windowWidth ||
                      s_applied->windowHeight != wanted.windowHeight)) {
        VISetWindowSize(static_cast<uint32_t>(wanted.windowWidth),
                        static_cast<uint32_t>(wanted.windowHeight));
    }

    if (!s_applied || s_applied->resolutionScale != wanted.resolutionScale) {
        updateResolutionScale();
    }
    if (!s_applied || s_applied->vsync != wanted.vsync) {
        aurora_enable_vsync(wanted.vsync);
    }
    if (!s_applied || s_applied->volume != wanted.volume || s_applied->mute != wanted.mute) {
        audio::updateOutputVolume();
    }
    if ((s_applied && s_applied->texturePacks) != wanted.texturePacks || s_reloadTexturePacks) {
        s_reloadTexturePacks = false;
        updateTexturePacks(wanted.texturePacks);
    }
    if (s_applied && s_applied->anisotropicFiltering != wanted.anisotropicFiltering) {
        s_samplersChanged = true;
    }
    s_applied = wanted;

    if (s_requestedFullscreen) {
        if (*s_requestedFullscreen != VIGetWindowFullscreen()) {
            VISetWindowFullscreen(*s_requestedFullscreen);
        }
        s_requestedFullscreen.reset();
    }
}

// ---------------------------------------------------------------------------
// Drawing over the finished picture
// ---------------------------------------------------------------------------

namespace gfx = aurora::gfx;

// The depth buffer of what is drawn so far, for all effects that need it. Only until the picture is done.
gfx::ResolvedTargets s_sceneDepth;
bool s_isSceneStarted = false; // s_sceneDepth is already that of the scene when its ambient occlusion comes
bool s_hasPlantMarks = false; // for the next takeSceneDepth() or takeLampPicture()
bool s_lampPictureHasMarks = false;
gfx::ResolvedTargets s_lampPicture; // the scenery, without shadows and light of lamps

// Of the frame buffer, from 0 to 1
struct Rect {
    float x, y, width, height;
};
constexpr Rect kFullRect = {0.0f, 0.0f, 1.0f, 1.0f};

// The uniforms of the shader
struct BlitUniforms {
    Rect rect;
    float opaque; // 1: black around the rectangle, and no transparency in it
    float padding[3];
};

// Draws `source` into a rectangle. The render thread does it later, with what is in s_blits.
struct Blit {
    wgpu::TextureView source;
    gfx::Range uniforms;
};

// The user interface, for a texture of the size of the window
struct UiImage {
    ImDrawData data;
    std::vector<std::unique_ptr<ImDrawList>> lists;
    wgpu::Texture texture;
};

// Rings. The render thread is at most two frames behind, with up to three blits in each.
std::array<Blit, 16> s_blits;
uint32_t s_nextBlit = 0;
std::array<std::unique_ptr<UiImage>, 4> s_uiImages;
uint32_t s_nextUiImage = 0;

gfx::DrawTypeId s_blitType = gfx::InvalidDrawType;
gfx::EncoderTaskId s_uiImageTask = gfx::InvalidEncoderTask;

// Only for the render thread, until shutdown
struct BlitPipeline {
    uint64_t layoutKey = 0;
    wgpu::RenderPipeline pipeline;
    wgpu::Sampler sampler;
} s_blitPipeline;

constexpr const char* kBlitShader = R"(
struct Uniforms { rect: vec4f, opaque: f32 }
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var source: texture_2d<f32>;
@group(0) @binding(2) var linear: sampler;

struct Vertex { @builtin(position) position: vec4f, @location(0) uv: vec2f }

@vertex fn vs(@builtin(vertex_index) index: u32) -> Vertex {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return Vertex(vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0), uv);
}

@fragment fn fs(in: Vertex) -> @location(0) vec4f {
    let uv = (in.uv - u.rect.xy) / u.rect.zw;
    let color = textureSampleLevel(source, linear, uv, 0.0);
    let inside = all(uv >= vec2f(0.0)) && all(uv <= vec2f(1.0));
    return vec4f(select(vec3f(0.0), color.rgb, inside),
                 max(u.opaque, select(0.0, color.a, inside)));
}
)";

void createBlitPipeline(const gfx::DrawContext& context) {
    s_blitPipeline.pipeline =
        host::createOverlayPipeline(context, "Picture blit", kBlitShader, "fs");
    s_blitPipeline.layoutKey = context.layout.key;

    wgpu::SamplerDescriptor samplerDescriptor;
    samplerDescriptor.magFilter = wgpu::FilterMode::Linear;
    samplerDescriptor.minFilter = wgpu::FilterMode::Linear;
    s_blitPipeline.sampler = context.device.CreateSampler(&samplerDescriptor);
}

void drawBlit(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass,
              const void* payload, size_t, void*) {
    if (s_blitPipeline.pipeline == nullptr || s_blitPipeline.layoutKey != context.layout.key) {
        createBlitPipeline(context);
    }
    const Blit& blit = s_blits[*static_cast<const uint32_t*>(payload)];

    std::array<wgpu::BindGroupEntry, 3> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = blit.uniforms.offset;
    entries[0].size = sizeof(BlitUniforms);
    entries[1].binding = 1;
    entries[1].textureView = blit.source;
    entries[2].binding = 2;
    entries[2].sampler = s_blitPipeline.sampler;
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = s_blitPipeline.pipeline.GetBindGroupLayout(0);
    descriptor.entryCount = entries.size();
    descriptor.entries = entries.data();

    const auto& target = context.layout.colorAttachments[gfx::SceneColorAttachmentIndex];
    pass.SetViewport(0.0f, 0.0f, static_cast<float>(target.width),
                     static_cast<float>(target.height), 0.0f, 1.0f);
    pass.SetScissorRect(0, 0, target.width, target.height);
    pass.SetPipeline(s_blitPipeline.pipeline);
    pass.SetBindGroup(0, context.device.CreateBindGroup(&descriptor));
    pass.Draw(3);
}

void blit(const wgpu::TextureView& source, const Rect& rect, bool opaque) {
    const BlitUniforms uniforms = {rect, opaque ? 1.0f : 0.0f, {}};
    const uint32_t index = s_nextBlit++ % s_blits.size();
    s_blits[index] = {source, gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms),
                                                sizeof(uniforms))};
    if (s_blits[index].uniforms.size != 0) {
        gfx::push_custom_draw(s_blitType, &index, sizeof(index));
    }
}

void drawUiImage(const gfx::EncoderTaskContext&, const wgpu::CommandEncoder& encoder,
                 const void* payload, size_t, void*) {
    UiImage& image = *s_uiImages[*static_cast<const uint32_t*>(payload)];

    wgpu::RenderPassColorAttachment attachment;
    attachment.view = image.texture.CreateView();
    attachment.loadOp = wgpu::LoadOp::Clear;
    attachment.storeOp = wgpu::StoreOp::Store;
    attachment.clearValue = {0.0, 0.0, 0.0, 0.0};
    wgpu::RenderPassDescriptor descriptor;
    descriptor.label = "User interface for a screenshot";
    descriptor.colorAttachmentCount = 1;
    descriptor.colorAttachments = &attachment;
    const wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
    ImGui_ImplWGPU_RenderDrawData(&image.data, pass.Get());
    pass.End();
}

// Aurora draws the user interface over the picture whenever it shows a frame, also in frames for which
// the game copies none. So the black goes behind the user interface, and leaves the picture alone.
void drawBlack() {
    if (s_black && s_uiFrame) {
        ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), ImGui::GetIO().DisplaySize,
                                                      IM_COL32_BLACK);
    }
    s_uiFrame = false;
}

// Aurora draws the user interface directly into the window, where nothing can read it back. For
// MONADO_SCREENSHOT_PATH this puts it into the frame buffer as well.
bool blitUi() {
    if (ImGui::GetIO().BackendRendererUserData == nullptr) {
        return false;
    }
    drawBlack();
    ImGui::Render(); // Aurora does it again at the end of the frame, which changes nothing
    const ImDrawData* data = ImGui::GetDrawData();
    if (data == nullptr || data->CmdListsCount == 0) {
        return false;
    }
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    if (!(data->DisplaySize.x > 0.0f && data->DisplaySize.y > 0.0f && scale.x > 0.0f &&
          scale.y > 0.0f)) {
        return false;
    }

    auto image = std::make_unique<UiImage>();
    image->data = *data;
    image->data.FramebufferScale = scale;
    for (ImDrawList*& list : image->data.CmdLists) {
        image->lists.emplace_back(list->CloneOutput());
        list = image->lists.back().get();
    }

    wgpu::TextureDescriptor descriptor;
    descriptor.label = "User interface for a screenshot";
    descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    descriptor.size = {static_cast<uint32_t>(data->DisplaySize.x * scale.x),
                       static_cast<uint32_t>(data->DisplaySize.y * scale.y), 1};
    descriptor.format = gfx::color_format();
    if (descriptor.size.width == 0 || descriptor.size.height == 0) {
        return false;
    }
    image->texture = gfx::device().CreateTexture(&descriptor);
    const wgpu::TextureView view = image->texture.CreateView();

    const uint32_t index = s_nextUiImage++ % s_uiImages.size();
    s_uiImages[index] = std::move(image);
    if (!gfx::push_encoder_task(s_uiImageTask, &index, sizeof(index))) {
        return false;
    }
    blit(view, kFullRect, false);
    return true;
}

// Where the picture belongs in the window. Nothing if it fills the window.
std::optional<Rect> getPictureRect() {
    double wanted = 0.0;
    switch (config::get().aspectMode) {
    case config::AspectMode::Vanilla:
        wanted = 16.0 / 9.0;
        break;
    case config::AspectMode::Ultrawide:
        wanted = 21.0 / 9.0;
        break;
    case config::AspectMode::Standard:
        wanted = 4.0 / 3.0;
        break;
    case config::AspectMode::Auto:
        return std::nullopt;
    }
    if (s_window.width == 0 || s_window.height == 0) {
        return std::nullopt;
    }
    // How much of the window's width the picture needs if it has the window's height
    const double share = wanted * s_window.height / s_window.width;
    if (std::abs(share - 1.0) < 0.005) {
        return std::nullopt; // no more than the rounding of the window's size
    }
    if (share < 1.0) {
        const float width = static_cast<float>(share);
        return Rect{(1.0f - width) / 2.0f, 0.0f, width, 1.0f};
    }
    const float height = static_cast<float>(1.0 / share);
    return Rect{0.0f, (1.0f - height) / 2.0f, 1.0f, height};
}

void handleKey(const SDL_KeyboardEvent& key) {
    if (key.repeat) {
        return;
    }
    if (key.scancode == SDL_SCANCODE_F1) {
        ui::toggle();
    } else if (key.scancode == SDL_SCANCODE_F9) {
        toggleRecording();
    } else if (key.scancode == SDL_SCANCODE_F11) {
        VISetWindowFullscreen(!VIGetWindowFullscreen());
    } else if (key.scancode == SDL_SCANCODE_F12) {
        s_screenshotRequested = true;
    }
}

// Named after the current time. Empty if there is no place for it.
std::string makePath(const char* subdirectory, const char* extension) {
    const std::string directory = s_userDir + subdirectory;
    SDL_Time now;
    SDL_DateTime date;
    if (s_userDir.empty() || !SDL_CreateDirectory(directory.c_str()) ||
        !SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &date, true)) {
        return "";
    }
    char name[80];
    std::snprintf(name, sizeof(name), "/monado_%04d-%02d-%02d_%02d-%02d-%02d-%03d.%s", date.year,
                  date.month, date.day, date.hour, date.minute, date.second,
                  date.nanosecond / 1000000, extension);
    return directory + name;
}

// Without the black around it, in pixels of the frame buffer: with resolution_scale more than in the window.
Size getShownPictureSize() {
    const Rect rect = getPictureRect().value_or(kFullRect);
    const double multiple = getPictureMultiple();
    return {static_cast<uint32_t>(std::lround(rect.width * s_window.width * multiple)),
            static_cast<uint32_t>(std::lround(rect.height * s_window.height * multiple))};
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

// Takes the picture if the user asked for one.
void captureScreenshot() {
    if (!s_screenshotRequested) {
        return;
    }
    s_screenshotRequested = false;

    Screenshot shot;
    shot.path = makePath("screenshots", "png");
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

} // namespace

// ---------------------------------------------------------------------------
// Frames
// ---------------------------------------------------------------------------

void start(uint32_t windowWidth, uint32_t windowHeight, const char* userDir) {
    s_window = {windowWidth, windowHeight};
    s_userDir = userDir != nullptr ? userDir : "";

    gfx::DrawTypeDescriptor blitDescriptor;
    blitDescriptor.label = "Picture blit";
    blitDescriptor.draw = &drawBlit;
    s_blitType = gfx::register_draw_type(blitDescriptor);
    gfx::EncoderTaskDescriptor uiDescriptor;
    uiDescriptor.label = "User interface for a screenshot";
    uiDescriptor.callback = &drawUiImage;
    s_uiImageTask = gfx::register_encoder_task_type(uiDescriptor);
    ambient_occlusion::start();
    painted_distance::start();
    soft_picture::start();
    character_shadows::start();
    scenery_shadows::start();
    water::start();
    scenery_lamps::start();
    metal_reflections::start();
    energy_lines::start();
    fxaa::start();
    smaa::start();
    picture_finish::start();
    plant_marks::start();
    video_capture::start();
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
        } else if (event->type == AURORA_SDL_EVENT) {
            button_prompts::noteEvent(event->sdl);
            input_aurora::noteEvent(event->sdl);
            if (event->sdl.type == SDL_EVENT_KEY_DOWN) {
                handleKey(event->sdl.key);
            }
        }
    }
    applySettings();
    input_aurora::updatePlayers();
    button_prompts::update();
    return open && !ui::wantsQuit();
}

void requestShaders() {
    const uint8_t curved = config::getSmoothModels() ? AURORA_LIGHT_CURVED : 0;
    const uint8_t models = getModelLightOptions() | curved;
    const bool hasShine = config::getMetalShine() > 0;
    AuroraPrecompileLightOptions(models, getSceneryLightOptions(false),
                                 hasShine || config::getEnergyLines() > 0 ? getMetalModelLightOptions(true) | curved : 0,
                                 hasShine && maps::hasMetal(maps::s_current) ? getSceneryLightOptions(true) : 0);
}

namespace {

// Of the last frames. The game draws only in every second one.
std::array<float, 4> s_drawBufferShares{};
size_t s_nextDrawBufferShare = 0;
float s_drawBufferPeak = 0.0f;

void noteDrawBufferShare() {
    const float share = aurora_get_stats()->drawBufferShare;
    s_drawBufferShares[s_nextDrawBufferShare++ % s_drawBufferShares.size()] = share;
    s_drawBufferPeak = std::max(s_drawBufferPeak, share);
}

} // namespace

float getDrawBufferShare() {
    return *std::max_element(s_drawBufferShares.begin(), s_drawBufferShares.end());
}

float takeDrawBufferPeak() { return std::exchange(s_drawBufferPeak, 0.0f); }

void reserveDrawBuffers(uint32_t players) {
    s_players.store(players, std::memory_order_relaxed); // for updateDrawBuffers
}

namespace {

void updateTimings() {
    static bool wasWanted = false;
    timings::setWanted(timings::Reader::Overlay, config::get().timingOverlay);
    const bool isWanted = timings::isWanted();
    if (isWanted != wasWanted) {
        wasWanted = isWanted;
        timings::setMainThread();
        timings::setHasGpu(gfx::can_time_gpu());
        gfx::set_timing(isWanted);
        gfx::take_timings(); // of the last time
    } else if (isWanted) {
        const gfx::Timings measured = gfx::take_timings();
        timings::addRenderThread(measured.encodeMs);
        timings::noteFrame();
        for (const gfx::FrameTime& frame : measured.frames) {
            timings::noteGpuFrame();
            for (const gfx::PassTime& pass : frame.passes) {
                timings::addGpu(pass.name, pass.ms);
            }
        }
    }
}

bool isSkipRenderEnabled() {
    static const bool enabled = [] {
        const char* env = std::getenv("MONADO_SKIP_RENDER");
        return env != nullptr && env[0] == '1';
    }();
    return enabled;
}

} // namespace

bool isFrameSkipped() { return s_frameSkipped; }

bool beginFrame() {
    const bool skip = isSkipRenderEnabled() && !s_screenshotRequested && s_screenshots.empty() &&
                      !screenshot::isPending() && !timings::isWanted() && !ui::isOpen() &&
                      recording::getStatus().state != recording::State::Recording
#ifdef MONADO_HAS_TEST_RPC
                      && !monado::test_rpc::wantsRender()
#endif
        ;
    s_frameSkipped = skip;
    aurora_skip_render(skip);
    if (skip) {
        updateTimings();
        if (config::hasUnsavedChanges()) {
            config::save();
        }
        if (!aurora_begin_frame()) {
            s_frameSkipped = false;
            return false;
        }
        return true;
    }

    requestShaders(); // before the frame, which is where Aurora looks at it
    updateTimings();
    {
        const timings::Scope scope("Waiting for the GPU");
        if (!aurora_begin_frame()) {
            return false;
        }
    }
    noteDrawBufferShare();
    updateDrawsBlocking();
    // Aurora has no frame for ImGui while there is nothing to present to
    static int lastUiFrame = 0;
    s_uiFrame = ImGui::GetCurrentContext() != nullptr && ImGui::GetFrameCount() != lastUiFrame;
    if (s_uiFrame) {
        lastUiFrame = ImGui::GetFrameCount();
    }
    ui::draw();
    return true;
}

namespace {

// While a test or a recording runs as fast as it can, waiting for the window would take most of the time, also without
// VSync. Everything is drawn and the video has every picture, but the window only shows that something happens.
bool isShownInWindow() {
    using Clock = std::chrono::steady_clock;
    static Clock::time_point last;
    const Clock::time_point now = Clock::now();
    if (s_fastForward && now - last < std::chrono::milliseconds(250)) {
        const recording::Status status = recording::getStatus();
        // To show a picture belongs to what timings measure
        if ((steady_frames::isOn() && !timings::isWanted()) ||
            (status.state == recording::State::Recording && status.timeSource == recording::TimeSource::Frames)) {
            return false;
        }
    }
    // Enough for the loading screen, and the others do not have to wait for the window
    if (fast_loading::isOn() && !ui::isOpen() && !timings::isWanted() && now - last < std::chrono::milliseconds(33)) {
        return false;
    }
    last = now;
    return true;
}

} // namespace

void endFrame() {
    if (s_frameSkipped) {
        aurora_end_frame();
        s_frameSkipped = false;
        return;
    }
    const timings::Scope scope("Handing over the picture");
    drawBlack();
    aurora_enable_present(isShownInWindow());
    aurora_end_frame();
}

void setBlack(bool black) { s_black = black; }

void setFastForward(bool fastForward) { s_fastForward = fastForward; }

void shutdown() {
    ui::shutdown();
    update::shutdown();

    gfx::synchronize();
    video_capture::shutdown();
    gfx::unregister_draw_type(s_blitType);
    gfx::unregister_encoder_task_type(s_uiImageTask);
    s_lampPicture = {};
    ambient_occlusion::shutdown();
    painted_distance::shutdown();
    soft_picture::shutdown();
    character_shadows::shutdown();
    scenery_shadows::shutdown();
    water::shutdown();
    scenery_lamps::shutdown();
    metal_reflections::shutdown();
    energy_lines::shutdown();
    fxaa::shutdown();
    smaa::shutdown();
    picture_finish::shutdown();
    plant_marks::shutdown();
    s_sceneDepth = {};
    s_blits = {};
    s_uiImages = {};
    s_blitPipeline = {};

    aurora_shutdown();
}

void shutdownAndExit(int code) {
    shutdown();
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

void setScreenshotFrame(uint32_t frame, uint32_t frameLimit) {
    s_screenshotFrame = frame;
    s_screenshotFrameLimit = frameLimit;
}

void requestScreenshot() { s_screenshotRequested = true; }

namespace {

std::string startRecording(const video_capture::Request& request) {
    const Size size = getShownPictureSize();
    return video_capture::startRecording(request, size.width, size.height);
}

} // namespace

void toggleRecording() {
    const recording::State state = recording::getStatus().state;
    if (state == recording::State::Recording) {
        video_capture::stopRecording();
        return;
    }
    if (!recording::isSupported() || state == recording::State::Saving) {
        return;
    }
    video_capture::Request request;
    request.path = makePath("recordings", "mp4");
    request.height = config::get().recordingHeight;
    request.quality = config::get().recordingQuality;
    const std::string error = request.path.empty() ? std::string("no directory to save to: ") + SDL_GetError()
                                                   : startRecording(request);
    if (!error.empty()) {
        std::fprintf(stderr, "[recording] %s\n", error.c_str());
    }
}

std::string startRecording(const std::string& path, int height, const bool* highQuality, bool sound) {
    video_capture::Request request;
    request.path = path;
    request.height = height != 0 ? height : config::get().recordingHeight;
    request.quality = highQuality == nullptr ? config::get().recordingQuality
                      : *highQuality         ? config::RecordingQuality::High
                                             : config::RecordingQuality::Normal;
    request.sound = sound;
    request.timeSource = sound ? recording::TimeSource::Clock : recording::TimeSource::Frames;
    return startRecording(request);
}

void holdRecording() { video_capture::holdRecording(); }

bool finishRecording() {
    if (!video_capture::isDrained()) {
        return false;
    }
    video_capture::stopRecording();
    recording::awaitEnd();
    return true;
}

void stopRecording() { video_capture::stopRecording(); }

std::string getRecordingDir() { return s_userDir.empty() ? "" : s_userDir + "recordings"; }

PictureSize getPictureSize() {
    const double multiple = getPictureMultiple();
    return {s_window.width, s_window.height, static_cast<uint32_t>(std::lround(s_window.width * multiple)),
            static_cast<uint32_t>(std::lround(s_window.height * multiple))};
}

bool isFullscreen() { return VIGetWindowFullscreen(); }

void requestFullscreen(bool fullscreen) { s_requestedFullscreen = fullscreen; }

bool isHostHotkey(int scancode) {
    return scancode == SDL_SCANCODE_F1 || scancode == SDL_SCANCODE_F9 ||
           scancode == SDL_SCANCODE_F11 || scancode == SDL_SCANCODE_F12;
}

std::string getTexturePackDir() {
    const std::string& directory = config::get().texturePackDir;
    if (!directory.empty()) {
        return directory;
    }
    return s_userDir.empty() ? "" : s_userDir + "texture_packs";
}

size_t getTexturePackSize() { return s_texturePacks.registrations.size(); }

void requestTexturePackReload() { s_reloadTexturePacks = true; }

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

void copyDisplay(void* xfb, bool clear) {
    if (s_frameSkipped) {
        return;
    }
    const std::optional<Rect> rect = getPictureRect();
    const bool withUi =
        screenshot::willCapture(s_screenshotFrame, s_screenshotFrameLimit) && (ui::isVisible() || s_black);

    // Everything from here on is drawn over a copy of the game's own picture
    gfx::ResolvedTargets picture;
    const bool withVideo = video_capture::wantsPicture();
    if (rect || withUi || withVideo) {
        GXFlush();
        if (!gfx::resolve_pass({}, picture)) {
            picture = {};
        }
    }
    if (withVideo) {
        // Without the black around it, which `rect` adds
        const Size size = getShownPictureSize();
        video_capture::capture(picture.color, size.width, size.height, s_black);
    }
    if (rect && picture.color != nullptr) {
        blit(picture.color, *rect, true);
    }
    s_sceneDepth = {};
    captureScreenshot();
#ifdef MONADO_HAS_TEST_RPC
    monado::test_rpc::beforeDisplayCopy();
#endif
    if (withUi) {
        blitUi();
    }
    screenshot::capture(s_screenshotFrame, s_screenshotFrameLimit);

    GXCopyDisp(xfb, clear ? GX_TRUE : GX_FALSE);

    if (!clear && picture.color != nullptr) {
        blit(picture.color, kFullRect, true); // the game goes on drawing on it
    }
}

namespace {

// The viewport is in the frame buffer of the game.
host::NormalizedView normalizeView(const float (&projection)[4], float x, float y, float width, float height) {
    const float fbWidth = static_cast<float>(s_renderMode.width);
    const float fbHeight = static_cast<float>(s_renderMode.height);
    return {projection[0], projection[1], projection[2], projection[3],
            x / fbWidth,   y / fbHeight,  width / fbWidth, height / fbHeight};
}

// Into s_sceneDepth, with the picture if its alpha has marks of the plants. Not in an offscreen pass, which this would close.
bool takeSceneDepth() {
    s_sceneDepth = {};
    if (s_frameSkipped || gfx::is_offscreen()) {
        return false;
    }
    GXFlush();
    const bool hasMarks = std::exchange(s_hasPlantMarks, false);
    return gfx::resolve_pass({.color = hasMarks, .depth = true}, s_sceneDepth) && s_sceneDepth.depth != nullptr;
}

} // namespace

void getLampFactors(const void* light, Lamp& lamp) {
    const GXLightObj* object = static_cast<const GXLightObj*>(light);
    GXGetLightAttnK(object, &lamp.distance[0], &lamp.distance[1], &lamp.distance[2]);
    GXGetLightAttnA(object, &lamp.angle[0], &lamp.angle[1], &lamp.angle[2]);
}

bool areLampsInView(const float (&projection)[4], float x, float y, float width, float height, const LampView& view) {
    s_sceneDepth = {}; // of an earlier scene, such as the other half of a split screen. Shadows may be next
    return !s_frameSkipped && !gfx::is_offscreen() &&
           scenery_lamps::isAnyInView(normalizeView(projection, x, y, width, height), view);
}

// In the middle of the scene: more is drawn after it, so nothing else can use its copy of the depth buffer.
bool takeLampPicture() {
    s_lampPicture = {};
    s_sceneDepth = {};
    if (s_frameSkipped || gfx::is_offscreen()) {
        return false;
    }
    GXFlush();
    const bool withNormals = config::getMetalShine() > 0;
    if (!gfx::resolve_pass({.color = true, .depth = true, .normal = withNormals}, s_lampPicture)) {
        return false;
    }
    if (s_lampPicture.color == nullptr || s_lampPicture.depth == nullptr) {
        config::disableSceneryLamps();
        s_lampPicture = {};
        return false;
    }
    s_lampPictureHasMarks = s_hasPlantMarks; // which the shadows of the scenery may need too
    return true;
}

void drawSceneryLamps(const float (&projection)[4], float x, float y, float width, float height,
                      const LampView& view) {
    const gfx::ResolvedTargets picture = std::exchange(s_lampPicture, {});
    const bool hasMarks = std::exchange(s_lampPictureHasMarks, false);
    if (picture.color != nullptr) {
        GXFlush();
        scenery_lamps::draw(normalizeView(projection, x, y, width, height), picture, view, hasMarks);
    }
}

bool beginLampShadow() { return !s_frameSkipped && scenery_lamps::beginShadow(); }

void endLampShadow(uint32_t layer) {
    if (!s_frameSkipped) {
        scenery_lamps::endShadow(layer);
    }
}

// The first effect of a scene, so what an earlier one has left is not of use any more.
void softenFarGrass(const float (&projection)[4], float x, float y, float width, float height) {
    if (s_frameSkipped) {
        return;
    }
    s_sceneDepth = {};
    if (s_hasPlantMarks && takeSceneDepth()) {
        s_isSceneStarted = true;
        soft_picture::drawFarGrass(normalizeView(projection, x, y, width, height), s_sceneDepth);
    }
}

void blurBackground(const float (&projection)[4], float x, float y, float width, float height, float sharpEnd,
                    float strength) {
    if (s_frameSkipped || gfx::is_offscreen()) {
        return;
    }
    GXFlush();
    gfx::ResolvedTargets scene;
    if (gfx::resolve_pass({.color = true, .depth = true}, scene)) {
        soft_picture::drawBackgroundBlur(normalizeView(projection, x, y, width, height), scene, sharpEnd, strength);
    }
}

// The first effect of a scene, unless the grass has been one.
void drawAmbientOcclusion(const float (&projection)[4], float x, float y, float width, float height) {
    if (s_frameSkipped) {
        return;
    }
    if (!std::exchange(s_isSceneStarted, false)) {
        s_sceneDepth = {};
    }
    const bool hasMetal = maps::hasMetal(maps::s_current);
    if (config::getMetalShine() > 0 && (hasMetal || metal_reflections::hasSurroundings()) && !gfx::is_offscreen()) {
        GXFlush();
        gfx::ResolvedTargets scene;
        if (gfx::resolve_pass({.color = true, .depth = true, .normal = true}, scene)) {
            metal_reflections::draw(normalizeView(projection, x, y, width, height), scene, hasMetal);
        }
    }
    if (config::getAmbientOcclusion() > 0 && (s_sceneDepth.depth != nullptr || takeSceneDepth())) {
        ambient_occlusion::draw(normalizeView(projection, x, y, width, height), s_sceneDepth);
    }
}

// Before the shadows of the characters, which can use the same copy of the depth buffer.
void drawPaintedDistance(const float (&projection)[4], float x, float y, float width, float height,
                         const DistanceFog& fog) {
    if (s_sceneDepth.depth != nullptr || takeSceneDepth()) {
        painted_distance::draw(normalizeView(projection, x, y, width, height), s_sceneDepth, fog);
    }
}

bool beginSmallPicture(uint16_t width, uint16_t height) {
    if (s_frameSkipped) {
        return false;
    }
    uint32_t pictureWidth = 0, pictureHeight = 0;
    AuroraGetRenderSize(&pictureWidth, &pictureHeight);
    if (gfx::is_offscreen() || pictureWidth == 0 || pictureHeight == 0 || s_renderMode.width == 0 ||
        s_renderMode.height == 0) {
        return false;
    }
    GXFlush();
    // As many as a copy out of the picture gets
    const auto toPixels = [](uint32_t size, uint32_t picture, uint32_t game) {
        return (size * picture + game - 1) / game;
    };
    if (!gfx::create_pass(toPixels(width, pictureWidth, s_renderMode.width),
                          toPixels(height, pictureHeight, s_renderMode.height), width, height)) {
        return false;
    }
    gfx::name_pass("Glow of the game");
    return true;
}

void endSmallPicture() {
    GXFlush();
    gfx::ResolvedTargets nothing;
    gfx::resolve_pass({.color = false}, nothing);
}

bool beginPlantMarks() {
    s_hasPlantMarks = false;
    if (s_frameSkipped || gfx::is_offscreen()) {
        return false;
    }
    GXFlush();
    plant_marks::clear();
    return true;
}

void endPlantMarks() {
    GXFlush();
    s_hasPlantMarks = true;
}

void forgetPlantMarks() {
    s_hasPlantMarks = false;
    s_lampPictureHasMarks = false;
}

void startSceneryShadowScene() { scenery_shadows::startScene(); }

// Before the shadows of the characters, which can use the same copy of the depth buffer.
bool beginNearSceneryShadows() {
    return (s_sceneDepth.depth != nullptr || takeSceneDepth()) && scenery_shadows::beginNear(s_sceneDepth);
}

bool beginFarSceneryShadows() { return scenery_shadows::beginFar(); }

bool endSceneryShadows(const float (&projection)[4], float x, float y, float width, float height,
                       const SceneryShadowView& view) {
    return scenery_shadows::end(normalizeView(projection, x, y, width, height), view);
}

bool drawWater(const float (&projection)[4], float x, float y, float width, float height,
               const WaterView* kinds, uint32_t kindCount, const WaterPoint* points, uint32_t count,
               uint64_t pointsRevision) {
    if (s_frameSkipped || gfx::is_offscreen()) {
        return false;
    }
    GXFlush();
    return water::draw(normalizeView(projection, x, y, width, height), {kinds, kindCount}, {points, count},
                       pointsRevision);
}

namespace {
bool s_isFogOff = false;
}

bool beginWaterMirror(float width, float height, const WaterMirror& mirror) {
    if (s_frameSkipped || gfx::is_offscreen()) {
        return false;
    }
    GXFlush();
    if (!water::beginMirror(width / static_cast<float>(s_renderMode.width),
                            height / static_cast<float>(s_renderMode.height), mirror)) {
        return false;
    }
    // Its depth is not the distance, which fog needs
    GXSetFog(GX_FOG_NONE, 0.0f, 1.0f, 0.1f, 1.0f, GXColor{0, 0, 0, 0});
    s_isFogOff = true;
    return true;
}

void endWaterMirror() {
    s_isFogOff = false;
    GXFlush();
    water::endMirror();
}

void drawMist() {
    if (s_frameSkipped) {
        return;
    }
    GXFlush(); // the waterfalls come first
    water::drawMist();
}

void forgetWaterPicture() { water::forgetPicture(); }

bool beginFarShadowMap() {
    return (s_sceneDepth.depth != nullptr || takeSceneDepth()) &&
           character_shadows::beginFar(std::exchange(s_sceneDepth, {}));
}

bool beginNearShadowMap() { return character_shadows::beginNear(); }

void endShadowMaps(const float (&projection)[4], float x, float y, float width, float height,
                   const ShadowView& view) {
    character_shadows::end(normalizeView(projection, x, y, width, height), view);
}

void antiAlias(const float (&projection)[4], float x, float y, float width, float height) {
    if (s_frameSkipped) {
        return;
    }
    switch (config::getAntiAliasing()) {
    case config::AntiAliasing::Off:
        break;
    case config::AntiAliasing::Fxaa:
        fxaa::draw(normalizeView(projection, x, y, width, height));
        break;
    case config::AntiAliasing::Smaa:
        smaa::draw(normalizeView(projection, x, y, width, height));
        break;
    }
}

void finishPicture(float x, float y, float width, float height) {
    if (s_frameSkipped) {
        return;
    }
    picture_finish::draw(normalizeView({0.0f, 0.0f, 0.0f, 0.0f}, x, y, width, height));
}

void setArray(uint32_t attr, const void* data, uint32_t size, uint8_t stride, bool littleEndian) {
    GXSetArray(static_cast<GXAttr>(attr), data, size, stride, littleEndian);
}

void setDrawsBlocking(bool blocking) {
    if (blocking) {
        s_blockingDepth++;
    } else if (s_blockingDepth > 0) {
        s_blockingDepth--;
    }
    updateDrawsBlocking();
}

void useButtonsOf(int player) { button_prompts::useOf(player); }

namespace {

std::array<float, 3> s_viewUp{};
bool s_isSurfaceOfMetal = false;
bool s_hasEnergyLines = false; // drawn since the last glow

void setSurface(bool isOfMetal) {
    const float relief = 0.01f * static_cast<float>(config::getSurfaceRelief());
    const float shine = 0.01f * static_cast<float>(config::getMetalShine());
    const float lines = 0.01f * static_cast<float>(config::getEnergyLines());
    if (relief <= 0.0f && shine <= 0.0f && lines <= 0.0f) {
        return;
    }
    AuroraSetSurface(AuroraSurface{
        .up = {s_viewUp[0], s_viewUp[1], s_viewUp[2]},
        .depth = relief * maps::getReliefDepth(maps::s_current, isOfMetal),
        .shade = relief,
        .shine = shine,
        .lines = lines,
    });
    s_isSurfaceOfMetal = isOfMetal;
}

} // namespace

// Before the scene is drawn. The strengths are set here too: they are for all of it.
void setViewUp(float x, float y, float z) {
    s_viewUp = {x, y, z};
    s_hasEnergyLines = false; // of see-through things in the scene before
    setSurface(false);
}

void setDullBall(float x, float y, float z, float radius) { AuroraSetDullBall(x, y, z, radius); }

void setModelLighting(bool isModel, bool isOfMetal, bool isScenery, bool hasEnergyLines) {
    static u8 s_applied = 0;
    u8 options = 0;
    if (isModel) {
        options = isOfMetal ? getMetalModelLightOptions(hasEnergyLines) : getModelLightOptions();
        s_hasEnergyLines |= (options & AURORA_LIGHT_GLOWING_LINES) != 0 && !gfx::is_offscreen();
    } else if (isScenery) {
        options = getSceneryLightOptions(isOfMetal);
        if (isOfMetal != s_isSurfaceOfMetal) {
            setSurface(isOfMetal);
        }
    }
    if (options != s_applied) {
        AuroraSetLightOptions(options);
        s_applied = options;
    }
}

void appendCurvedTriangles(std::vector<uint8_t>& list, uint32_t format, const std::vector<uint8_t>& vertices,
                           const std::vector<uint32_t>& curves, const std::vector<uint32_t>& moves, uint32_t count) {
    static_assert(sizeof(AuroraCurve) == 10 * sizeof(uint32_t) && sizeof(AuroraCurveMove) == 2 * sizeof(uint32_t));
    aurora::gx::dl::append_curved(list, static_cast<GXVtxFmt>(format), vertices.data(),
                                  static_cast<u32>(vertices.size()),
                                  reinterpret_cast<const AuroraCurve*>(curves.data()), count,
                                  reinterpret_cast<const AuroraCurveMove*>(moves.data()),
                                  static_cast<u32>(moves.size() / 2));
}

// So many parts that none is further than a third of a pixel from the curve: with twice as many it is a quarter as far.
uint8_t findCurveSteps(float share) {
    const float pixels = share * static_cast<float>(getPictureSize().height);
    const float steps = pixels > 0.0f ? std::ceil(std::sqrt(pixels * 3.0f)) : 1.0f; // also if it is no number
    return static_cast<u8>(std::clamp(steps, 1.0f, static_cast<float>(AURORA_MAX_CURVE_STEPS)));
}

bool setCurveBulge(float share) {
    const u8 steps = findCurveSteps(share);
    AuroraSetCurveSteps(steps); // each time, as lists set it too
    return steps > 1;
}

void appendCurveSteps(std::vector<uint8_t>& list) {
    list.insert(list.end(), {GX_AURORA, GX_AURORA_SET_CURVE_STEPS >> 8, GX_AURORA_SET_CURVE_STEPS & 0xFF, 1});
}

void drawEnergyLines(const float (&projection)[4], float x, float y, float width, float height) {
    if (s_frameSkipped) {
        s_hasEnergyLines = false;
        return;
    }
    if (std::exchange(s_hasEnergyLines, false)) {
        energy_lines::draw(normalizeView(projection, x, y, width, height));
    }
}

bool beginSurroundings(int side, bool isNew) {
    if (s_frameSkipped || gfx::is_offscreen()) {
        return false;
    }
    GXFlush();
    if (!metal_reflections::beginSurroundings(side, isNew)) {
        return false;
    }
    GXSetFog(GX_FOG_NONE, 0.0f, 1.0f, 0.1f, 1.0f, GXColor{0, 0, 0, 0});
    s_isFogOff = true;
    return true;
}

bool endSurroundings() {
    s_isFogOff = false;
    GXFlush();
    return metal_reflections::endSurroundings();
}

void showSurroundings(const float (*toWorld)[3]) { metal_reflections::showSurroundings(toWorld); }

void setFog(uint32_t type, float startZ, float endZ, float nearZ, float farZ,
            const uint8_t (&rgba)[4]) {
    if (s_isFogOff) {
        type = GX_FOG_NONE;
    }
    GXSetFog(static_cast<GXFogType>(type), startZ, endZ, nearZ, farZ,
             GXColor{rgba[0], rgba[1], rgba[2], rgba[3]});
}

// ---------------------------------------------------------------------------
// Textures
// ---------------------------------------------------------------------------

namespace {

// Aurora takes 8 samples for GX_ANISO_2 and 16 for GX_ANISO_4, and has no use for them without mipmaps.
GXAnisotropy getAnisotropy(const Texture& texture) {
    const auto own = static_cast<GXAnisotropy>(texture.anisotropy);
    switch (config::get().anisotropicFiltering) {
    case config::AnisotropicFiltering::Off:
        break;
    case config::AnisotropicFiltering::X8:
        return std::max(own, GX_ANISO_2);
    case config::AnisotropicFiltering::X16:
        return GX_ANISO_4;
    }
    return own;
}

} // namespace

void loadTexture(const uint32_t (&key)[7], const Texture& texture, uint32_t map) {
    if (std::exchange(s_samplersChanged, false)) {
        invalidateTextures();
    }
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
                        getAnisotropy(texture));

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
    return input_aurora::applyOverrideToKpad(chan, samples, stride, got, wanted);
}

bool isPhysicalR3Held(int32_t chan) { return input_aurora::isPhysicalR3Held(chan); }
bool isPhysicalL3Held(int32_t chan) { return input_aurora::isPhysicalL3Held(chan); }

} // namespace aurora_host
} // namespace monado
