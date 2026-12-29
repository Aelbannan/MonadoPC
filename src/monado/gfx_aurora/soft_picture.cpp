// See soft_picture.hpp.
//
// 1. An encoder task makes smaller copies of the picture, which only have what is to get softer in them. Their alpha is
//    how much of it there is, so nothing else leaves its color there: a character in front does not smear.
// 2. A draw replaces that part of the picture by these copies, a smaller one the softer it gets.

#include "soft_picture.hpp"
#include "overlay_pipeline.hpp"
#include "../../../include/monado/config.hpp"

#include <algorithm>
#include <array>

namespace monado {
namespace soft_picture {
namespace {

namespace gfx = aurora::gfx;

// As in the shader
struct Uniforms {
    host::ViewUniforms view;
    float copyStep[2]; // pixels of the picture for each of the largest copy
    float strength;
    float sharpEnd;    // of the background, 0 for the grass
    float grassRange[2]; // where the grass starts to get softer, and where it is as soft as it gets
    float unused[2];
};

struct Frame {
    wgpu::TextureView picture, depth;
    gfx::Range uniforms;
    uint32_t width, height; // of the largest copy
    uint32_t copyCount;
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;

gfx::EncoderTaskId s_task = gfx::InvalidEncoderTask;
gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;

constexpr size_t COPIES = 3;
constexpr uint32_t GRASS_COPIES = 2; // it never gets soft enough for the smallest one, see GRASS_SIZE in the shader
// Of the largest copy. The same at all resolutions, so that all of them look equally soft
constexpr uint32_t MOST_ROWS = 540;
constexpr wgpu::TextureFormat COPY_FORMAT = wgpu::TextureFormat::RGBA16Float;

// Only for the render thread, until shutdown
struct Copies {
    uint32_t width = 0, height = 0;
    std::array<wgpu::TextureView, COPIES> views;
};
struct {
    wgpu::RenderPipeline takePipeline, shrinkPipeline, applyPipeline;
    uint64_t applyLayoutKey = 0;
    wgpu::Sampler sampler;
    std::array<Copies, 4> copies; // for split views, which can differ in size
    uint32_t nextCopies = 0;
    Copies current; // of the last task
} s_render;

// In the units of the game, about a meter each, for each step of the setting grass_distance, which the range of the grass
// is multiplied by. Around the party it always stays sharp.
constexpr float GRASS_START = 2.4f, GRASS_FULL = 14.0f;
constexpr float LEAST_GRASS_START = 6.0f;

constexpr const char* kShader = R"(
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    copyStep: vec2f,
    strength: f32,
    sharpEnd: f32,
    grassRange: vec2f,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var linear: sampler;
@group(0) @binding(2) var picture: texture_2d<f32>;
@group(0) @binding(3) var depthTexture: texture_2d<f32>;
@group(0) @binding(4) var large: texture_2d<f32>;
@group(0) @binding(5) var medium: texture_2d<f32>;
@group(0) @binding(6) var small: texture_2d<f32>;

const GRASS_MOST = 0.75;  // the rest of the blades is still to be seen
const GRASS_SIZE = 0.5;   // of the copies, counted from the largest
const BLUR_SIZE = 1.4;
const BLUR_GROWTH = 1.2;  // how fast it gets blurred behind what is sharp
const SKY = 0.00001;      // of the depth buffer

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

// How soft a pixel gets by its distance, 0 to 1. Of the grass only those that isPlant() tells
fn getSoftness(pixel: vec2i) -> f32 {
    // Aurora's depth is 1 at the near plane and 0 at the far one. Where nothing is drawn it is 0.
    let raw = textureLoad(depthTexture, pixel, 0).r;
    let isSky = raw <= SKY;
    let distance = u.projection.w / (u.projection.z - raw);
    if (isGrass()) {
        return select(smoothstep(u.grassRange.x, u.grassRange.y, distance), 0.0, isSky);
    }
    // As in a lens
    return select(clamp(BLUR_GROWTH * (1.0 - u.sharpEnd / distance), 0.0, 1.0), 1.0, isSky);
}

fn isGrass() -> bool {
    return u.sharpEnd <= 0.0;
}

fn isPlant(color: vec4f) -> bool {
    return color.a >= 0.5;
}

@fragment fn take(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let first = vec2i(u.rect.xy + floor(position.xy) * u.copyStep);
    let end = vec2i(u.rect.xy + (floor(position.xy) + 1.0) * u.copyStep);
    let last = vec2i(u.rect.xy + u.rect.zw) - 1; // not from the picture of another player
    let count = clamp(end - first, vec2i(1), vec2i(8));
    var sum = vec4f(0.0);
    for (var y = 0; y < count.y; y++) {
        for (var x = 0; x < count.x; x++) {
            let pixel = min(first + vec2i(x, y), last);
            let softness = getSoftness(pixel);
            if (softness <= 0.0) {
                continue;
            }
            let color = textureLoad(picture, pixel, 0);
            // Little of what is hardly soft, which may belong to something sharp
            let weight = select(smoothstep(0.0, 0.2, softness), 0.0, isGrass() && !isPlant(color));
            sum += vec4f(color.rgb, 1.0) * weight;
        }
    }
    return sum / f32(count.x * count.y);
}

@fragment fn shrink(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = 1.0 / vec2f(textureDimensions(large));
    let uv = position.xy * 2.0 * pixel;
    var sum = 4.0 * textureSampleLevel(large, linear, uv, 0.0);
    for (var i = 0; i < 4; i++) {
        sum += textureSampleLevel(large, linear, uv + (vec2f(f32(i & 1), f32(i >> 1)) * 2.0 - 1.0) * pixel, 0.0);
    }
    return sum / 8.0;
}

// Smoother than the steps between the pixels of a copy
fn sampleCopy(copy: texture_2d<f32>, uv: vec2f) -> vec4f {
    let pixel = 1.0 / vec2f(textureDimensions(copy));
    var sum = 4.0 * textureSampleLevel(copy, linear, uv, 0.0);
    for (var i = 0; i < 4; i++) {
        let corner = vec2f(f32(i & 1), f32(i >> 1)) * 2.0 - 1.0;
        sum += textureSampleLevel(copy, linear, uv + corner * pixel, 0.0);
        let side = select(vec2f(0.0, corner.x), vec2f(corner.x, 0.0), i < 2);
        sum += 2.0 * textureSampleLevel(copy, linear, uv + side * pixel, 0.0);
    }
    return sum / 16.0;
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = vec2i(position.xy);
    let softness = getSoftness(pixel);
    if (softness * u.strength <= 0.0 || (isGrass() && !isPlant(textureLoad(picture, pixel, 0)))) {
        return vec4f(0.0);
    }
    let uv = (position.xy - u.rect.xy) / u.rect.zw;
    let size = select(BLUR_SIZE * softness * u.strength, GRASS_SIZE * softness, isGrass());
    // Each has its alpha in it, so that a copy with little of it here counts little
    var soft = sampleCopy(large, uv) * max(1.0 - size, 0.0) + sampleCopy(medium, uv) * (1.0 - abs(1.0 - size));
    if (size > 1.0) {
        soft += sampleCopy(small, uv) * (size - 1.0);
    }
    if (soft.a <= 0.001) {
        return vec4f(0.0);
    }
    let share = select(smoothstep(0.0, 0.3, softness * u.strength), GRASS_MOST * softness * u.strength, isGrass());
    return vec4f(soft.rgb / soft.a, 1.0) * share;
}
)";

wgpu::TextureView createCopy(const wgpu::Device& device, uint32_t width, uint32_t height) {
    wgpu::TextureDescriptor descriptor;
    descriptor.label = "Soft picture";
    descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    descriptor.size = {std::max(width, 1u), std::max(height, 1u), 1};
    descriptor.format = COPY_FORMAT;
    return device.CreateTexture(&descriptor).CreateView();
}

const Copies& getCopies(const wgpu::Device& device, uint32_t width, uint32_t height) {
    auto& r = s_render;
    for (const Copies& copies : r.copies) {
        if (copies.width == width && copies.height == height) {
            return copies;
        }
    }
    Copies& copies = r.copies[r.nextCopies++ % r.copies.size()];
    copies.width = width;
    copies.height = height;
    for (size_t i = 0; i < COPIES; i++) {
        copies.views[i] = createCopy(device, width >> i, height >> i);
    }
    return copies;
}

// Null for what the entry point does not use: the layout comes from the shader.
wgpu::BindGroup createBindGroup(const wgpu::Device& device, const wgpu::RenderPipeline& pipeline,
                                const wgpu::Buffer& uniformBuffer, const Frame* frame, bool withSampler,
                                const std::array<wgpu::TextureView, COPIES>& copies) {
    std::array<wgpu::BindGroupEntry, 7> entries;
    size_t count = 0;
    if (withSampler) {
        entries[count].binding = 1;
        entries[count++].sampler = s_render.sampler;
    }
    if (frame != nullptr) {
        entries[count].binding = 0;
        entries[count].buffer = uniformBuffer;
        entries[count].offset = frame->uniforms.offset;
        entries[count++].size = sizeof(Uniforms);
        entries[count].binding = 2;
        entries[count++].textureView = frame->picture;
        entries[count].binding = 3;
        entries[count++].textureView = frame->depth;
    }
    for (size_t i = 0; i < COPIES; i++) {
        if (copies[i] != nullptr) {
            entries[count].binding = static_cast<uint32_t>(4 + i);
            entries[count++].textureView = copies[i];
        }
    }
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = pipeline.GetBindGroupLayout(0);
    descriptor.entryCount = count;
    descriptor.entries = entries.data();
    return device.CreateBindGroup(&descriptor);
}

void makeCopies(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload,
                size_t, void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    const wgpu::Device& device = context.device;
    auto& r = s_render;
    if (r.takePipeline == nullptr) {
        const wgpu::ShaderModule shader = host::createShader(device, kShader);
        r.takePipeline = host::createStepPipeline(device, "Soft picture", shader, "take", COPY_FORMAT);
        r.shrinkPipeline = host::createStepPipeline(device, "Soft picture", shader, "shrink", COPY_FORMAT);
        wgpu::SamplerDescriptor sampler;
        sampler.magFilter = wgpu::FilterMode::Linear;
        sampler.minFilter = wgpu::FilterMode::Linear;
        r.sampler = device.CreateSampler(&sampler);
    }
    r.current = getCopies(device, frame.width, frame.height);
    host::drawStep(encoder, "Soft picture", r.takePipeline,
                   createBindGroup(device, r.takePipeline, context.uniformBuffer, &frame, false, {}),
                   r.current.views[0]);
    for (size_t i = 1; i < frame.copyCount; i++) {
        host::drawStep(encoder, "Soft picture", r.shrinkPipeline,
                       createBindGroup(device, r.shrinkPipeline, nullptr, nullptr, true, {r.current.views[i - 1]}),
                       r.current.views[i]);
    }
}

void drawSoftPart(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
                  void*) {
    auto& r = s_render;
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    if (r.current.views[0] == nullptr || !host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    if (r.applyPipeline == nullptr || r.applyLayoutKey != context.layout.key) {
        r.applyPipeline = host::createOverlayPipeline(context, "Soft picture", kShader, "apply");
        r.applyLayoutKey = context.layout.key;
    }
    pass.SetPipeline(r.applyPipeline);
    pass.SetBindGroup(0, createBindGroup(context.device, r.applyPipeline, context.uniformBuffer, &frame, true,
                                         r.current.views));
    pass.Draw(3);
}

void draw(const host::NormalizedView& view, const gfx::ResolvedTargets& scene, float sharpEnd, float strength,
          uint32_t copyCount) {
    if (view.isEmpty() || scene.color == nullptr || scene.depth == nullptr) {
        return;
    }
    Uniforms uniforms = {};
    uniforms.view = host::toUniforms(view, scene.width, scene.height);
    uniforms.sharpEnd = sharpEnd;
    uniforms.strength = strength;
    const float grassDistance = static_cast<float>(config::getGrassDistance());
    uniforms.grassRange[0] = std::max(GRASS_START * grassDistance, LEAST_GRASS_START);
    uniforms.grassRange[1] = GRASS_FULL * grassDistance;
    const float width = std::max(uniforms.view.rect[2], 1.0f), height = std::max(uniforms.view.rect[3], 1.0f);

    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.height = std::clamp(static_cast<uint32_t>(height + 0.5f), 1u, MOST_ROWS);
    frame.width = std::max(1u, static_cast<uint32_t>(width * static_cast<float>(frame.height) / height + 0.5f));
    uniforms.copyStep[0] = width / static_cast<float>(frame.width);
    uniforms.copyStep[1] = height / static_cast<float>(frame.height);
    frame.picture = scene.color;
    frame.depth = scene.depth;
    frame.copyCount = copyCount;
    frame.view = view;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    if (frame.uniforms.size != 0 && gfx::push_encoder_task(s_task, &index, sizeof(index))) {
        gfx::push_custom_draw(s_drawType, &index, sizeof(index));
    }
}

} // namespace

void start() {
    gfx::EncoderTaskDescriptor task;
    task.label = "Soft picture";
    task.callback = &makeCopies;
    s_task = gfx::register_encoder_task_type(task);
    gfx::DrawTypeDescriptor draw;
    draw.label = "Soft picture";
    draw.draw = &drawSoftPart;
    s_drawType = gfx::register_draw_type(draw);
}

void shutdown() {
    gfx::unregister_encoder_task_type(s_task);
    gfx::unregister_draw_type(s_drawType);
    s_frames = {};
    s_render = {};
}

void drawFarGrass(const host::NormalizedView& view, const gfx::ResolvedTargets& scene) {
    draw(view, scene, 0.0f, static_cast<float>(config::getSoftFarGrass()) / 100.0f, GRASS_COPIES);
}

void drawBackgroundBlur(const host::NormalizedView& view, const gfx::ResolvedTargets& scene, float sharpEnd,
                        float strength) {
    draw(view, scene, std::max(sharpEnd, 0.01f), strength, COPIES);
}

} // namespace soft_picture
} // namespace monado
