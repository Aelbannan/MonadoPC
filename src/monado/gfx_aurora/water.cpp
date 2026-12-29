// See water.hpp.

#include "water.hpp"
#include "haze.hpp"
#include "overlay_pipeline.hpp"
#include "water_shaders.hpp"

#include <aurora/gfx.hpp>
#include <dolphin/gx.h>
#include <dolphin/gx/GXAurora.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace monado {
namespace water {
namespace {

namespace gfx = aurora::gfx;

// One of the many waves that run with the wind, for the shader. They are the same for all pixels of a picture.
struct Wave {
    float number[2]; // 2 pi / length, along its way
    float phase;     // at the middle of the world
    float share;     // of the height of all
    float slope[2];  // along its way
    float push[2];   // of the smaller waves, along its way
};
constexpr int SMALL_WAVES = 26;
constexpr int SWELL_WAVES = 7;

// The uniforms of the shader
struct Uniforms {
    host::ViewUniforms view;
    float toView[3][4];
    float eye[3];
    float time;
    float light[3];
    float fogStart;
    float shallow[3];
    float fogEnd;
    float deep[3];
    uint32_t fogType;
    float fogColor[3];
    float murk;
    host::HazeUniforms haze;
    float pictureSize[2];
    float skyTint;
    float glints;
    float toSun[3];
    float swell;
    float sunLight[3];
    float level;
    float toMirror[3][4];
    float heightScale; // 0 without a mirrored picture
    uint32_t rippleCount;
    uint32_t swimmerCount;
    float hasSurface; // 1 or 0
    float skyColor[3];
    float surfRun;
    float surfRate;
    float surfReach;
    float rain;
    float foam;
    float toPixels[2]; // from a pixel of what is drawn to those of the picture, 1 without the coarse picture
    float mirror;
    float floorEnd;
    float wind[2]; // the way the waves of a sea run
    float broad;
    uint32_t fallCount;
    float current[2];
    float carried[2];
    float stir;
    float hasWalls; // 1 or 0
    float wallCorner[2]; // of the WallMap
    float reflections;
    float dazzle;
    float isRiver; // 1 or 0
    float unused;
    float ripples[WATER_RIPPLES][4];
    float swimmers[WATER_SWIMMERS][4];
    Wave smallWaves[SMALL_WAVES];
    Wave swells[SWELL_WAVES];
    WaterFall falls[WATER_FALLS];
};
static_assert(offsetof(Uniforms, ripples) % 16 == 0 && sizeof(WaterFall) == 48 && sizeof(Uniforms) % 16 == 0);

struct Frame {
    wgpu::TextureView color, depth;
    wgpu::TextureView mirrorColor, mirrorDepth; // the same as the others without a mirrored picture
    wgpu::TextureView surface; // of the water of the game itself, the same as color without one
    struct Kind { // of water
        gfx::Range uniforms;
        uint32_t firstPoint, pointCount;
        bool isSea, isEnhanced;
        std::shared_ptr<const WallMap> walls;
    };
    std::array<Kind, WATER_KINDS> kinds;
    uint32_t kindCount;
    uint32_t fallCount; // the same for all of them
    gfx::Range points;
    host::NormalizedView view;
    uint32_t coarseWidth, coarseHeight; // 0 to draw it at once
    uint32_t mirrorKind;                // the kind with the surface of the mirrored picture, WATER_KINDS without one
    uint32_t mirrorWidth, mirrorHeight;
    gfx::Range mistUniforms;
    uint32_t mistWidth, mistHeight; // the same for the mist
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
std::optional<uint32_t> s_mistFrame; // for the next drawMist()
uint32_t s_nextFrame = 0;

// Between beginMirror() and the next draw()
gfx::ResolvedTargets s_mirrorPicture;
WaterMirror s_mirror;

// Between beginOriginal() and the next draw()
gfx::ResolvedTargets s_originalPicture;

gfx::DrawTypeId s_drawType = gfx::InvalidDrawType, s_mistType = gfx::InvalidDrawType;
gfx::EncoderTaskId s_task = gfx::InvalidEncoderTask, s_mistTask = gfx::InvalidEncoderTask;

// Only for the render thread, until shutdown
struct Pipelines {
    wgpu::RenderPipeline direct, coarse;
} s_lake, s_sea, s_enhanced;
wgpu::RenderPipeline s_fillPipeline;
struct MistPipelines {
    wgpu::RenderPipeline direct, coarse, fill;
} s_mist;
constexpr uint32_t MIST_POINTS = 72 * 6; // of each waterfall, see kMist
wgpu::Sampler s_sampler;
wgpu::TextureView s_slopes; // see getSlope
struct Walls {
    std::shared_ptr<const WallMap> map; // null for an empty one
    wgpu::TextureView distances;
};
std::vector<Walls> s_walls; // the ones used last, at the end
constexpr size_t WALL_MAPS = 4; // one for each player, and those before
uint64_t s_layoutKey = 0;
struct Coarse {
    uint32_t width = 0, height = 0;
    wgpu::TextureView color, wet;
} s_coarse;
struct SoftMirror { // see fsMirrored
    uint32_t width = 0, height = 0;
    wgpu::TextureView scenery, sky, haze;
    wgpu::RenderPipeline pipeline;
} s_softMirror;
constexpr wgpu::TextureFormat SOFT_MIRROR = wgpu::TextureFormat::RGBA8Unorm;
constexpr wgpu::TextureFormat SOFT_MIRROR_HAZE = wgpu::TextureFormat::RG8Unorm;
struct CoarseMist {
    uint32_t width = 0, height = 0;
    wgpu::TextureView color;
} s_coarseMist;
constexpr wgpu::TextureFormat COARSE_COLOR = wgpu::TextureFormat::RGBA16Float;
constexpr wgpu::TextureFormat COARSE_WET = wgpu::TextureFormat::R8Unorm;
// Painted water needs no more lines than this, and each of its pixels takes long
constexpr uint32_t COARSE_LINES = 1080;
// Mist is soft, and has many layers
constexpr uint32_t MIST_LINES = 720;

constexpr double TURN = 6.283185307179586;
constexpr double WIND = 0.65; // the way it blows over lakes, as an angle from x to z

// One wave, for the shader, and its way. The ways of all spread to both sides of the wind, never twice the same. `speed` is
// how fast it is, 1 for one of a real sea.
std::array<double, 2> setWave(Wave& wave, int i, double time, double length, double wind, double spread, double start,
                              double speed, double shift, const double (&carried)[2]) {
    const double part = i * 0.61803399 + start;
    const double angle = wind + spread * (part - std::floor(part) - 0.5);
    const double number = TURN / length;
    const double turns = std::round(std::sqrt(9.81 * number) * speed / TURN * WATER_PERIOD) / WATER_PERIOD; // a second
    wave.number[0] = static_cast<float>(std::cos(angle) * number);
    wave.number[1] = static_cast<float>(std::sin(angle) * number);
    wave.phase = static_cast<float>(i * shift - TURN * std::fmod(turns * time, 1.0) -
                                    std::fmod((std::cos(angle) * carried[0] + std::sin(angle) * carried[1]) * number, TURN));
    return {std::cos(angle), std::sin(angle)};
}

// Sets what of the waves is the same for all pixels. `pace` is how fast they are, 1 for those of a real sea.
void setWaves(Uniforms& uniforms, double time, double pace, const double (&carried)[2]) {
    double length = 11.0;
    for (int i = 0; i < SMALL_WAVES; i++) {
        Wave& wave = uniforms.smallWaves[i];
        const auto way = setWave(wave, i, time, length, WIND, 2.4, 0.31, 0.8 * pace, 1.7, carried);
        wave.share = static_cast<float>(std::pow(length / 11.0, 0.65));
        for (int k = 0; k < 2; k++) {
            wave.slope[k] = static_cast<float>(way[k] * std::pow(length / 11.0, 0.32));
            wave.push[k] = static_cast<float>(way[k] * length * 0.035);
        }
        length *= 0.81;
    }
    double total = 0.0;
    for (int i = 0; i < SWELL_WAVES; i++) {
        total += std::pow(std::pow(0.72, i), 0.85);
    }
    length = 31.0;
    for (int i = 0; i < SWELL_WAVES; i++) {
        Wave& wave = uniforms.swells[i];
        const auto way = setWave(wave, i, time, length, WIND, 1.5, 0.13, 0.7 * pace, 2.3, carried);
        const double share = std::pow(length / 31.0, 0.85) * 1.7 / total;
        wave.share = static_cast<float>(share);
        for (int k = 0; k < 2; k++) {
            wave.slope[k] = static_cast<float>(share * 2.6 * way[k] * TURN / length);
        }
        length *= 0.72;
    }
}

// The same for those of the sea, which are longer and run closer together. It has no smaller ones.
void setSeaWaves(Uniforms& uniforms, double time, double pace, double wind) {
    constexpr int WAVES = 5; // the same as SWELL_WAVES in its shader
    constexpr double LONGEST = 52.0; // in meters
    uniforms.wind[0] = static_cast<float>(std::cos(wind));
    uniforms.wind[1] = static_cast<float>(std::sin(wind));
    double length = LONGEST, total = 0.0;
    for (int i = 0; i < WAVES; i++) {
        total += std::pow(0.72, i);
    }
    for (int i = 0; i < WAVES; i++) {
        Wave& wave = uniforms.swells[i];
        const auto way = setWave(wave, i, time, length, wind, 0.6, 0.13, pace, 2.3, {0.0, 0.0});
        const double share = std::pow(0.72, i) * 1.5 / total;
        wave.share = static_cast<float>(share);
        for (int k = 0; k < 2; k++) {
            wave.slope[k] = static_cast<float>(share * 2.0 * way[k] * TURN / length);
        }
        length *= 0.72;
    }
}

// The directions at the corners of the noise. As a picture, because the shader needs about 60 of them for each pixel.
void createSlopes(const wgpu::Device& device) {
    constexpr uint32_t SIZE = 256;
    std::vector<std::array<float, 2>> slopes(SIZE * SIZE);
    for (uint32_t i = 0; i < slopes.size(); i++) {
        uint32_t hash = (i % SIZE * 0x9E3779B1u) ^ (i / SIZE * 0x85EBCA77u);
        hash = (hash ^ hash >> 15) * 0x2C1B3C6Du;
        hash = (hash ^ hash >> 12) * 0x297A2D39u;
        hash ^= hash >> 15;
        const float angle = static_cast<float>(hash & 0xFFFF) * (6.2831853f / 65536.0f);
        slopes[i] = {std::cos(angle), std::sin(angle)};
    }
    wgpu::TextureDescriptor descriptor;
    descriptor.label = "Water slopes";
    descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    descriptor.size = {SIZE, SIZE, 1};
    descriptor.format = wgpu::TextureFormat::RG32Float;
    const wgpu::Texture texture = device.CreateTexture(&descriptor);
    wgpu::TexelCopyTextureInfo target;
    target.texture = texture;
    wgpu::TexelCopyBufferLayout layout;
    layout.bytesPerRow = SIZE * sizeof(slopes[0]);
    layout.rowsPerImage = SIZE;
    device.GetQueue().WriteTexture(&target, slopes.data(), slopes.size() * sizeof(slopes[0]), &layout, &descriptor.size);
    s_slopes = texture.CreateView();
}

wgpu::VertexBufferLayout getVertexLayout() {
    static const std::array<wgpu::VertexAttribute, 2> attributes = [] {
        std::array<wgpu::VertexAttribute, 2> all;
        all[0].format = wgpu::VertexFormat::Float32x4;
        all[0].offset = 0;
        all[0].shaderLocation = 0;
        all[1].format = wgpu::VertexFormat::Float32;
        all[1].offset = offsetof(WaterPoint, steep);
        all[1].shaderLocation = 1;
        return all;
    }();
    wgpu::VertexBufferLayout vertices;
    vertices.arrayStride = sizeof(WaterPoint);
    vertices.stepMode = wgpu::VertexStepMode::Vertex;
    vertices.attributeCount = attributes.size();
    vertices.attributes = attributes.data();
    return vertices;
}

void createInputs(const wgpu::Device& device) {
    if (s_sampler == nullptr) {
        wgpu::SamplerDescriptor sampler;
        sampler.magFilter = wgpu::FilterMode::Linear;
        sampler.minFilter = wgpu::FilterMode::Linear;
        s_sampler = device.CreateSampler(&sampler);
        createSlopes(device);
    }
}

// How far the closest wall is
wgpu::TextureView getWalls(const wgpu::Device& device, const std::shared_ptr<const WallMap>& map) {
    const auto known = std::find_if(s_walls.begin(), s_walls.end(), [&](const Walls& walls) { return walls.map == map; });
    if (known != s_walls.end()) {
        std::rotate(known, known + 1, s_walls.end());
        return s_walls.back().distances;
    }
    if (s_walls.size() >= WALL_MAPS) {
        s_walls.erase(s_walls.begin());
    }
    const uint32_t size = map != nullptr ? WallMap::SIZE : 1;
    const uint8_t none = 255;
    wgpu::TextureDescriptor descriptor;
    descriptor.label = "Water, distances of walls";
    descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    descriptor.size = {size, size, 1};
    descriptor.format = wgpu::TextureFormat::R8Unorm;
    const wgpu::Texture texture = device.CreateTexture(&descriptor);
    wgpu::TexelCopyTextureInfo target;
    target.texture = texture;
    wgpu::TexelCopyBufferLayout layout;
    layout.bytesPerRow = size;
    layout.rowsPerImage = size;
    device.GetQueue().WriteTexture(&target, map != nullptr ? map->distances.data() : &none, size * size, &layout, &descriptor.size);
    return s_walls.emplace_back(map, texture.CreateView()).distances;
}

wgpu::BindGroup createBindGroup(const wgpu::Device& device, const wgpu::RenderPipeline& pipeline,
                                const wgpu::Buffer& uniforms, const Frame& frame, const Frame::Kind& kind) {
    std::array<wgpu::BindGroupEntry, 12> entries;
    entries[0].binding = 0;
    entries[0].buffer = uniforms;
    entries[0].offset = kind.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.color;
    entries[2].binding = 2;
    entries[2].textureView = frame.depth;
    entries[3].binding = 3;
    entries[3].sampler = s_sampler;
    entries[4].binding = 4;
    entries[4].textureView = frame.mirrorColor;
    entries[5].binding = 5;
    entries[5].textureView = frame.mirrorDepth;
    entries[6].binding = 6;
    entries[6].textureView = frame.surface;
    entries[7].binding = 7;
    entries[7].textureView = s_slopes;
    // Without a mirrored picture the shader does not look at them
    const bool isMirrored = frame.mirrorKind < frame.kindCount;
    entries[8].binding = 10;
    entries[8].textureView = isMirrored ? s_softMirror.scenery : frame.color;
    entries[9].binding = 11;
    entries[9].textureView = isMirrored ? s_softMirror.sky : frame.color;
    entries[10].binding = 12;
    entries[10].textureView = isMirrored ? s_softMirror.haze : frame.color;
    entries[11].binding = 14;
    entries[11].textureView = getWalls(device, kind.walls);
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = pipeline.GetBindGroupLayout(0);
    if (kind.isEnhanced) {
        std::swap(entries[6], entries.back()); // it has nothing of the water of the game
    }
    descriptor.entryCount = entries.size() - (kind.isSea || kind.isEnhanced ? 1 : 0); // seas have no froth at walls
    descriptor.entries = entries.data();
    return device.CreateBindGroup(&descriptor);
}

wgpu::BindGroup createFillBindGroup(const gfx::DrawContext& context, const Frame& frame,
                                    const Frame::Kind& kind) {
    std::array<wgpu::BindGroupEntry, 5> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = kind.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.color;
    entries[2].binding = 2;
    entries[2].textureView = frame.depth;
    entries[3].binding = 8;
    entries[3].textureView = s_coarse.color;
    entries[4].binding = 9;
    entries[4].textureView = s_coarse.wet;
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = s_fillPipeline.GetBindGroupLayout(0);
    descriptor.entryCount = entries.size();
    descriptor.entries = entries.data();
    return context.device.CreateBindGroup(&descriptor);
}

// `source` is what the pipeline draws from besides the depth: the slopes or the coarse mist
wgpu::BindGroup createMistBindGroup(const wgpu::Device& device, const wgpu::RenderPipeline& pipeline,
                                    const wgpu::Buffer& uniforms, const Frame& frame, uint32_t binding,
                                    const wgpu::TextureView& source) {
    std::array<wgpu::BindGroupEntry, 3> entries;
    entries[0].binding = 0;
    entries[0].buffer = uniforms;
    entries[0].offset = frame.mistUniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 2;
    entries[1].textureView = frame.depth;
    entries[2].binding = binding;
    entries[2].textureView = source;
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = pipeline.GetBindGroupLayout(0);
    descriptor.entryCount = entries.size();
    descriptor.entries = entries.data();
    return device.CreateBindGroup(&descriptor);
}

std::string getShader(bool isSea, const char* end) {
    return std::string(host::kHazeShader) + kCommon + (isSea ? std::string(kSea) : std::string(kFroth) + kLake) + end;
}

std::string getShader(const Frame::Kind& kind) {
    return kind.isEnhanced ? std::string(host::kHazeShader) + kCommon + kFroth + kEnhanced + kOutput
                           : getShader(kind.isSea, kOutput);
}

Pipelines& getPipelines(const Frame::Kind& kind) {
    return kind.isEnhanced ? s_enhanced : kind.isSea ? s_sea : s_lake;
}

wgpu::RenderPipeline createCoarsePipeline(const wgpu::Device& device, const Frame::Kind& kind) {
    const wgpu::ShaderModule shader = host::createShader(device, getShader(kind).c_str());
    const wgpu::VertexBufferLayout vertices = getVertexLayout();
    std::array<wgpu::ColorTargetState, 2> targets;
    targets[0].format = COARSE_COLOR;
    targets[1].format = COARSE_WET;
    wgpu::FragmentState fragment;
    fragment.module = shader;
    fragment.entryPoint = "fsCoarse";
    fragment.targetCount = targets.size();
    fragment.targets = targets.data();
    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.label = "Water, coarse";
    descriptor.vertex.module = shader;
    descriptor.vertex.entryPoint = "vs";
    descriptor.vertex.bufferCount = 1;
    descriptor.vertex.buffers = &vertices;
    descriptor.fragment = &fragment;
    return device.CreateRenderPipeline(&descriptor);
}

void drawSoftMirror(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const Frame& frame) {
    SoftMirror& soft = s_softMirror;
    const uint32_t width = frame.mirrorWidth / 2, height = frame.mirrorHeight / 2;
    if (soft.width != width || soft.height != height) {
        soft.width = width;
        soft.height = height;
        wgpu::TextureDescriptor descriptor;
        descriptor.label = "Water: soft mirror";
        descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        descriptor.size = {width, height, 1};
        descriptor.format = SOFT_MIRROR;
        soft.scenery = context.device.CreateTexture(&descriptor).CreateView();
        soft.sky = context.device.CreateTexture(&descriptor).CreateView();
        descriptor.format = SOFT_MIRROR_HAZE;
        soft.haze = context.device.CreateTexture(&descriptor).CreateView();
    }
    if (soft.pipeline == nullptr) {
        const wgpu::ShaderModule shader = host::createShader(context.device, getShader(false, kOutput).c_str());
        std::array<wgpu::ColorTargetState, 3> targets;
        targets[0].format = targets[1].format = SOFT_MIRROR;
        targets[2].format = SOFT_MIRROR_HAZE;
        wgpu::FragmentState fragment;
        fragment.module = shader;
        fragment.entryPoint = "fsMirrored";
        fragment.targetCount = targets.size();
        fragment.targets = targets.data();
        wgpu::RenderPipelineDescriptor descriptor;
        descriptor.label = "Water: soft mirror";
        descriptor.vertex.module = shader;
        descriptor.vertex.entryPoint = "vsFull";
        descriptor.fragment = &fragment;
        soft.pipeline = context.device.CreateRenderPipeline(&descriptor);
    }
    std::array<wgpu::BindGroupEntry, 3> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.kinds[frame.mirrorKind].uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 4;
    entries[1].textureView = frame.mirrorColor;
    entries[2].binding = 5;
    entries[2].textureView = frame.mirrorDepth;
    wgpu::BindGroupDescriptor group;
    group.layout = soft.pipeline.GetBindGroupLayout(0);
    group.entryCount = entries.size();
    group.entries = entries.data();
    std::array<wgpu::RenderPassColorAttachment, 3> attachments;
    attachments[0].view = soft.scenery;
    attachments[1].view = soft.sky;
    attachments[2].view = soft.haze;
    for (wgpu::RenderPassColorAttachment& attachment : attachments) {
        attachment.loadOp = wgpu::LoadOp::Clear;
        attachment.storeOp = wgpu::StoreOp::Store;
    }
    wgpu::RenderPassDescriptor descriptor;
    descriptor.label = "Water: soft mirror";
    descriptor.timestampWrites = gfx::time_pass("Water: soft mirror");
    descriptor.colorAttachmentCount = attachments.size();
    descriptor.colorAttachments = attachments.data();
    const wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
    pass.SetPipeline(soft.pipeline);
    pass.SetBindGroup(0, context.device.CreateBindGroup(&group));
    pass.Draw(3);
    pass.End();
}

// Only the half of this player, and what the other step takes from around it. False if that is empty.
bool setCoarseArea(const wgpu::RenderPassEncoder& pass, const host::NormalizedView& view, uint32_t width, uint32_t height) {
    const auto toPixel = [](float share, uint32_t size, float more) {
        const float all = static_cast<float>(size);
        return static_cast<uint32_t>(std::clamp(share * all + more, 0.0f, all));
    };
    const uint32_t left = toPixel(view.x, width, -1.0f), top = toPixel(view.y, height, -1.0f);
    const uint32_t right = toPixel(view.x + view.width, width, 2.0f);
    const uint32_t bottom = toPixel(view.y + view.height, height, 2.0f);
    if (left >= right || top >= bottom) {
        return false;
    }
    pass.SetScissorRect(left, top, right - left, bottom - top);
    return true;
}

wgpu::RenderPipeline createCoarseMistPipeline(const wgpu::Device& device) {
    const wgpu::ShaderModule shader = host::createShader(device, getShader(false, kMist).c_str());
    wgpu::BlendState blend; // premultiplied, one puff over the others
    blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
    blend.alpha = blend.color;
    wgpu::ColorTargetState target;
    target.format = COARSE_COLOR;
    target.blend = &blend;
    wgpu::FragmentState fragment;
    fragment.module = shader;
    fragment.entryPoint = "fsMist";
    fragment.targetCount = 1;
    fragment.targets = &target;
    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.label = "Mist, coarse";
    descriptor.vertex.module = shader;
    descriptor.vertex.entryPoint = "vsMist";
    descriptor.fragment = &fragment;
    return device.CreateRenderPipeline(&descriptor);
}

void drawCoarseMist(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload,
                    size_t, void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    CoarseMist& coarse = s_coarseMist;
    createInputs(context.device);
    if (coarse.width != frame.mistWidth || coarse.height != frame.mistHeight) {
        coarse.width = frame.mistWidth;
        coarse.height = frame.mistHeight;
        wgpu::TextureDescriptor descriptor;
        descriptor.label = "Mist, coarse";
        descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        descriptor.size = {coarse.width, coarse.height, 1};
        descriptor.format = COARSE_COLOR;
        coarse.color = context.device.CreateTexture(&descriptor).CreateView();
    }
    if (s_mist.coarse == nullptr) {
        s_mist.coarse = createCoarseMistPipeline(context.device);
    }
    wgpu::RenderPassColorAttachment attachment;
    attachment.view = coarse.color;
    attachment.loadOp = wgpu::LoadOp::Clear;
    attachment.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor descriptor;
    descriptor.label = "Mist, coarse";
    descriptor.timestampWrites = gfx::time_pass("Mist, coarse");
    descriptor.colorAttachmentCount = 1;
    descriptor.colorAttachments = &attachment;
    const wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
    if (setCoarseArea(pass, frame.view, coarse.width, coarse.height)) {
        pass.SetPipeline(s_mist.coarse);
        pass.SetBindGroup(0, createMistBindGroup(context.device, s_mist.coarse, context.uniformBuffer, frame, 7, s_slopes));
        pass.Draw(frame.fallCount * MIST_POINTS);
    }
    pass.End();
}

void drawCoarse(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const Frame& frame) {
    Coarse& coarse = s_coarse;
    if (coarse.width != frame.coarseWidth || coarse.height != frame.coarseHeight) {
        coarse.width = frame.coarseWidth;
        coarse.height = frame.coarseHeight;
        wgpu::TextureDescriptor descriptor;
        descriptor.label = "Water, coarse";
        descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        descriptor.size = {coarse.width, coarse.height, 1};
        descriptor.format = COARSE_COLOR;
        coarse.color = context.device.CreateTexture(&descriptor).CreateView();
        descriptor.format = COARSE_WET;
        coarse.wet = context.device.CreateTexture(&descriptor).CreateView();
    }
    std::array<wgpu::RenderPassColorAttachment, 2> attachments;
    attachments[0].view = coarse.color;
    attachments[1].view = coarse.wet;
    for (wgpu::RenderPassColorAttachment& attachment : attachments) {
        attachment.loadOp = wgpu::LoadOp::Clear;
        attachment.storeOp = wgpu::StoreOp::Store;
    }
    wgpu::RenderPassDescriptor descriptor;
    descriptor.label = "Water, coarse";
    descriptor.timestampWrites = gfx::time_pass("Water, coarse");
    descriptor.colorAttachmentCount = attachments.size();
    descriptor.colorAttachments = attachments.data();
    const wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
    if (setCoarseArea(pass, frame.view, coarse.width, coarse.height)) {
        pass.SetVertexBuffer(0, context.vertexBuffer, frame.points.offset, frame.points.size);
        for (const Frame::Kind& kind : std::span(frame.kinds).first(frame.kindCount)) {
            wgpu::RenderPipeline& pipeline = getPipelines(kind).coarse;
            if (pipeline == nullptr) {
                pipeline = createCoarsePipeline(context.device, kind);
            }
            pass.SetPipeline(pipeline);
            pass.SetBindGroup(0, createBindGroup(context.device, pipeline, context.uniformBuffer, frame, kind));
            pass.Draw(kind.pointCount, 1, kind.firstPoint);
        }
    }
    pass.End();
}

// All that has to be there before the water gets into the picture
void prepare(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload, size_t,
             void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    createInputs(context.device);
    if (frame.mirrorKind < frame.kindCount) {
        drawSoftMirror(context, encoder, frame);
    }
    if (frame.coarseWidth != 0) {
        drawCoarse(context, encoder, frame);
    }
}

// Before drawing into the picture itself
void prepareInputs(const gfx::DrawContext& context) {
    if (s_layoutKey != context.layout.key) {
        s_lake.direct = s_sea.direct = s_enhanced.direct = s_fillPipeline = s_mist.direct = s_mist.fill = nullptr;
        s_layoutKey = context.layout.key;
    }
    createInputs(context.device);
}

void drawWater(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
               void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    prepareInputs(context);
    if (!host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    pass.SetVertexBuffer(0, context.vertexBuffer, frame.points.offset, frame.points.size);
    const bool isCoarse = frame.coarseWidth != 0;
    for (const Frame::Kind& kind : std::span(frame.kinds).first(frame.kindCount)) {
        wgpu::RenderPipeline& pipeline = isCoarse ? s_fillPipeline : getPipelines(kind).direct;
        if (pipeline == nullptr) {
            const wgpu::VertexBufferLayout vertices = getVertexLayout();
            pipeline = host::createOverlayPipeline(context, "Water", getShader(kind).c_str(),
                                                   isCoarse ? "fsFill" : "fs", host::OverlayTarget::Colors, &vertices,
                                                   wgpu::CompareFunction::GreaterEqual);
        }
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, isCoarse ? createFillBindGroup(context, frame, kind)
                                      : createBindGroup(context.device, pipeline, context.uniformBuffer, frame, kind));
        pass.Draw(kind.pointCount, 1, kind.firstPoint);
    }
}

void drawMist(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
              void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    prepareInputs(context);
    if (!host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    const bool isCoarse = frame.mistWidth != 0;
    wgpu::RenderPipeline& pipeline = isCoarse ? s_mist.fill : s_mist.direct;
    if (pipeline == nullptr) {
        pipeline = host::createOverlayPipeline(
            context, "Mist", getShader(false, kMist).c_str(), isCoarse ? "fsMistFill" : "fsMist",
            host::OverlayTarget::Colors, nullptr,
            isCoarse ? wgpu::CompareFunction::Always : wgpu::CompareFunction::GreaterEqual,
            isCoarse ? "vsMistFill" : "vsMist");
    }
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, createMistBindGroup(context.device, pipeline, context.uniformBuffer, frame, isCoarse ? 13 : 7,
                                             isCoarse ? s_coarseMist.color : s_slopes));
    pass.Draw(isCoarse ? 3 : frame.fallCount * MIST_POINTS);
}

} // namespace

void start() {
    gfx::DrawTypeDescriptor draw;
    draw.label = "Water";
    draw.draw = &drawWater;
    s_drawType = gfx::register_draw_type(draw);
    gfx::DrawTypeDescriptor mist;
    mist.label = "Mist";
    mist.draw = &drawMist;
    s_mistType = gfx::register_draw_type(mist);
    gfx::EncoderTaskDescriptor task;
    task.label = "Water";
    task.callback = &prepare;
    task.beforePass = true; // it only needs copies of the pictures
    s_task = gfx::register_encoder_task_type(task);
    gfx::EncoderTaskDescriptor mistTask;
    mistTask.label = "Mist, coarse";
    mistTask.callback = &drawCoarseMist;
    mistTask.beforePass = true; // it only needs the depth that draw() took
    s_mistTask = gfx::register_encoder_task_type(mistTask);
}

void shutdown() {
    gfx::unregister_encoder_task_type(s_mistTask);
    gfx::unregister_encoder_task_type(s_task);
    gfx::unregister_draw_type(s_mistType);
    gfx::unregister_draw_type(s_drawType);
    s_frames = {};
    s_mistFrame.reset();
    forgetPictures();
    s_lake = s_sea = s_enhanced = {};
    s_fillPipeline = nullptr;
    s_mist = {};
    s_sampler = nullptr;
    s_slopes = nullptr;
    s_walls.clear();
    s_coarse = {};
    s_softMirror = {};
    s_coarseMist = {};
}

bool beginMirror(float width, float height, const WaterMirror& mirror) {
    s_mirrorPicture = {};
    uint32_t pictureWidth = 0, pictureHeight = 0;
    AuroraGetRenderSize(&pictureWidth, &pictureHeight);
    // Half as fine as the picture: the waves blur it anyway. Even, for the soft one that is half of it
    const auto toPixels = [](float share, uint32_t size) {
        return std::max(2 * static_cast<uint32_t>(0.25f * share * static_cast<float>(size)), 16u);
    };
    const uint32_t mirrorWidth = toPixels(width, pictureWidth), mirrorHeight = toPixels(height, pictureHeight);
    if (!gfx::create_pass(mirrorWidth, mirrorHeight)) {
        return false;
    }
    gfx::name_pass("Water: mirrored scenery");
    s_mirror = mirror;
    GXSetViewport(0.0f, 0.0f, static_cast<float>(mirrorWidth), static_cast<float>(mirrorHeight), 0.0f, 1.0f);
    GXSetProjectionFull(mirror.projection);
    return true;
}

void endMirror() {
    if (!gfx::resolve_pass({.color = true, .depth = true}, s_mirrorPicture) || s_mirrorPicture.color == nullptr ||
        s_mirrorPicture.depth == nullptr) {
        s_mirrorPicture = {};
    }
}

bool beginOriginal(float width, float height, const float (&projection)[4]) {
    s_originalPicture = {};
    uint32_t pictureWidth = 0, pictureHeight = 0;
    AuroraGetRenderSize(&pictureWidth, &pictureHeight);
    const uint32_t w = std::max(static_cast<uint32_t>(width * static_cast<float>(pictureWidth)), 16u);
    const uint32_t h = std::max(static_cast<uint32_t>(height * static_cast<float>(pictureHeight)), 16u);
    if (!gfx::create_pass(w, h)) {
        return false;
    }
    gfx::name_pass("Water of the game");
    float matrix[4][4] = {};
    matrix[0][0] = projection[0];
    matrix[1][1] = projection[1];
    matrix[2][2] = projection[2];
    matrix[2][3] = projection[3];
    matrix[3][2] = -1.0f;
    GXSetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f);
    GXSetProjectionFull(matrix);
    return true;
}

void endOriginal() {
    if (!gfx::resolve_pass({.color = true}, s_originalPicture)) {
        s_originalPicture = {};
    }
}

void forgetPictures() {
    s_mirrorPicture = {};
    s_originalPicture = {};
}

namespace {

Uniforms getUniforms(const host::NormalizedView& picture, const WaterView& view, const gfx::ResolvedTargets& scene,
                     const gfx::ResolvedTargets& mirror, const gfx::ResolvedTargets& surface) {
    Uniforms uniforms = {};
    uniforms.view = host::toUniforms(picture, scene.width, scene.height);
    std::memcpy(uniforms.toView, view.toView, sizeof(uniforms.toView));
    std::copy(std::begin(view.eye), std::end(view.eye), uniforms.eye);
    std::copy(std::begin(view.light), std::end(view.light), uniforms.light);
    std::copy(std::begin(view.shallow), std::end(view.shallow), uniforms.shallow);
    std::copy(std::begin(view.deep), std::end(view.deep), uniforms.deep);
    std::copy(std::begin(view.fogColor), std::end(view.fogColor), uniforms.fogColor);
    uniforms.murk = view.murk;
    if (view.hazeFog != nullptr) {
        uniforms.haze = host::getHaze(*view.hazeFog);
    }
    uniforms.skyTint = view.skyTint;
    uniforms.glints = view.glints;
    uniforms.mirror = view.mirror;
    uniforms.floorEnd = view.floorEnd;
    uniforms.broad = view.broad;
    std::copy(std::begin(view.toSun), std::end(view.toSun), uniforms.toSun);
    std::copy(std::begin(view.sunLight), std::end(view.sunLight), uniforms.sunLight);
    std::memcpy(uniforms.ripples, view.ripples, sizeof(uniforms.ripples));
    std::memcpy(uniforms.swimmers, view.swimmers, sizeof(uniforms.swimmers));
    uniforms.rippleCount = static_cast<uint32_t>(view.rippleCount);
    uniforms.swimmerCount = static_cast<uint32_t>(view.swimmerCount);
    uniforms.fallCount = static_cast<uint32_t>(view.fallCount);
    std::copy(std::begin(view.falls), std::end(view.falls), uniforms.falls);
    uniforms.swell = view.swell;
    uniforms.level = view.level;
    if (mirror.color != nullptr && view.isMirrored) {
        std::memcpy(uniforms.toMirror, s_mirror.toMirror, sizeof(uniforms.toMirror));
        uniforms.heightScale = s_mirror.heightScale;
    }
    uniforms.hasSurface = surface.color != nullptr ? 1.0f : 0.0f;
    std::copy(std::begin(view.skyColor), std::end(view.skyColor), uniforms.skyColor);
    uniforms.surfRun = view.surfRun;
    uniforms.surfRate = view.surfRate;
    uniforms.surfReach = view.surfReach;
    uniforms.rain = view.rain;
    uniforms.stir = view.stir;
    if (view.walls != nullptr) {
        uniforms.hasWalls = 1.0f;
        uniforms.wallCorner[0] = view.walls->x;
        uniforms.wallCorner[1] = view.walls->z;
    }
    for (int i = 0; i < 2; i++) {
        uniforms.current[i] = view.current[i];
        uniforms.carried[i] = static_cast<float>(view.carried[i]);
    }
    uniforms.foam = view.foam;
    uniforms.reflections = view.reflections;
    uniforms.dazzle = view.dazzle;
    uniforms.isRiver = view.isRiver ? 1.0f : 0.0f;
    uniforms.time = view.time;
    if (view.isSea) {
        setSeaWaves(uniforms, view.time, view.pace, view.wind);
    } else {
        setWaves(uniforms, view.time, view.pace, view.carried);
        uniforms.wind[0] = std::cos(view.wind);
        uniforms.wind[1] = std::sin(view.wind);
    }
    uniforms.fogStart = view.fogStart;
    uniforms.fogEnd = view.fogEnd;
    uniforms.fogType = static_cast<uint32_t>(view.fogType);
    uniforms.pictureSize[0] = static_cast<float>(scene.width);
    uniforms.pictureSize[1] = static_cast<float>(scene.height);
    return uniforms;
}

} // namespace

bool draw(const host::NormalizedView& picture, std::span<const WaterView> kinds,
          std::span<const WaterPoint> points) {
    s_mistFrame.reset();
    const gfx::ResolvedTargets mirror = std::exchange(s_mirrorPicture, {});
    const gfx::ResolvedTargets surface = std::exchange(s_originalPicture, {});
    if (picture.isEmpty() || points.empty()) {
        return true;
    }
    gfx::ResolvedTargets scene;
    if (!gfx::resolve_pass({.color = true, .depth = true}, scene) || scene.color == nullptr || scene.depth == nullptr) {
        return false;
    }
    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.coarseWidth = frame.coarseHeight = 0;
    float toPixels[2] = {1.0f, 1.0f}, mistToPixels[2] = {1.0f, 1.0f};
    // Not where it would save little
    if (scene.height >= COARSE_LINES * 5 / 4 && !gfx::is_offscreen()) {
        frame.coarseHeight = std::max(COARSE_LINES, (scene.height + 1) / 2);
        frame.coarseWidth = (scene.width * frame.coarseHeight + scene.height - 1) / scene.height;
        toPixels[0] = static_cast<float>(scene.width) / static_cast<float>(frame.coarseWidth);
        toPixels[1] = static_cast<float>(scene.height) / static_cast<float>(frame.coarseHeight);
    }
    frame.mistWidth = frame.mistHeight = 0;
    if (scene.height >= MIST_LINES * 5 / 4 && !gfx::is_offscreen()) {
        frame.mistHeight = MIST_LINES;
        frame.mistWidth = (scene.width * MIST_LINES + scene.height - 1) / scene.height;
        mistToPixels[0] = static_cast<float>(scene.width) / static_cast<float>(frame.mistWidth);
        mistToPixels[1] = static_cast<float>(scene.height) / static_cast<float>(frame.mistHeight);
    }
    frame.color = scene.color;
    frame.depth = scene.depth;
    frame.mirrorColor = mirror.color != nullptr ? mirror.color : scene.color;
    frame.mirrorDepth = mirror.color != nullptr ? mirror.depth : scene.depth;
    frame.surface = surface.color != nullptr ? surface.color : scene.color;
    frame.view = picture;
    frame.points = gfx::push_verts(reinterpret_cast<const uint8_t*>(points.data()), points.size_bytes(), 4);
    if (frame.points.size == 0) {
        return false;
    }
    frame.kindCount = 0;
    frame.mirrorKind = WATER_KINDS;
    frame.mirrorWidth = mirror.width;
    frame.mirrorHeight = mirror.height;
    frame.fallCount = kinds.empty() ? 0 : static_cast<uint32_t>(kinds[0].fallCount);
    for (const WaterView& view : kinds.first(std::min(kinds.size(), frame.kinds.size()))) {
        Uniforms uniforms = getUniforms(picture, view, scene, mirror, surface);
        std::copy(std::begin(toPixels), std::end(toPixels), uniforms.toPixels);
        if (uniforms.heightScale > 0.0f) {
            frame.mirrorKind = frame.kindCount;
        }
        Frame::Kind& kind = frame.kinds[frame.kindCount++];
        kind.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
        kind.firstPoint = view.firstPoint;
        kind.pointCount = view.pointCount;
        kind.isSea = view.isSea;
        kind.isEnhanced = view.isEnhanced;
        kind.walls = view.walls;
        if (kind.uniforms.size == 0) {
            return false;
        }
        if (frame.kindCount == 1 && frame.fallCount != 0) {
            std::copy(std::begin(mistToPixels), std::end(mistToPixels), uniforms.toPixels);
            frame.mistUniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
            if (frame.mistUniforms.size == 0) {
                return false;
            }
        }
    }
    const bool hasTask = frame.coarseWidth != 0 || frame.mirrorKind < frame.kindCount;
    if (hasTask && !gfx::push_encoder_task(s_task, &index, sizeof(index))) {
        return false;
    }
    if (frame.fallCount != 0 && frame.mistWidth != 0 && !gfx::push_encoder_task(s_mistTask, &index, sizeof(index))) {
        return false;
    }
    if (!gfx::push_custom_draw(s_drawType, &index, sizeof(index))) {
        return false;
    }
    if (frame.fallCount != 0) {
        s_mistFrame = index;
    }
    return true;
}

void drawMist() {
    if (const std::optional<uint32_t> index = std::exchange(s_mistFrame, std::nullopt)) {
        gfx::push_custom_draw(s_mistType, &*index, sizeof(*index));
    }
}

} // namespace water
} // namespace monado
