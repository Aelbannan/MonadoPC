// See energy_lines.hpp.
//
// 1. An encoder task collects the light of the lines, at half the size of the picture or less, and blurs it.
// 2. A draw adds it to the picture. What stands in front of a line covers its light in the buffer, but the glow around it
//    reaches over that, like the glow of any bright light.

#include "energy_lines.hpp"
#include "blur_chain.hpp"
#include "overlay_pipeline.hpp"
#include "../../../include/monado/config.hpp"

#include <aurora/gfx.hpp>
#include <dolphin/gx.h>

#include <algorithm>
#include <array>
#include <string>

namespace monado {
namespace energy_lines {
namespace {

namespace gfx = aurora::gfx;

// As in the shader
struct Uniforms {
    float rect[4]; // the viewport: x, y, width and height in pixels of the frame buffer
    float step[2]; // pixels of the picture for each of the light
    float strength; // from 0 to 1
    float padding;
};

struct Frame {
    wgpu::TextureView normals;
    gfx::Range uniforms;
    uint32_t width, height; // of the viewport in pixels
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;

gfx::EncoderTaskId s_task = gfx::InvalidEncoderTask;
gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;

constexpr const char* NAME = "Energy lines";

// Only for the render thread, until shutdown
struct {
    wgpu::RenderPipeline collectPipeline;
    wgpu::RenderPipeline applyPipeline;
    uint64_t applyLayoutKey = 0;
    wgpu::Sampler sampler;
    host::BlurChain chain{NAME, 44};
    wgpu::TextureView glow; // the last one
} s_render;

constexpr const char* kShader = R"(
struct Uniforms {
    rect: vec4f,
    step: vec2f,
    strength: f32,
}
@group(0) @binding(0) var<uniform> uniforms: Uniforms;
@group(0) @binding(1) var normals: texture_2d<f32>;
@group(0) @binding(2) var linear: sampler;
@group(0) @binding(3) var glow: texture_2d<f32>;

const GLOW_STRENGTH = 2.6; // the lines are thin, so little is left of them after the blur

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

// All pixels count, or thin lines would flicker
@fragment fn collect(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let low = max(vec2i(round(uniforms.rect.xy)), vec2i(0));
    let high = max(low, min(vec2i(round(uniforms.rect.xy + uniforms.rect.zw)) - 1,
                            vec2i(textureDimensions(normals)) - 1));
    var sum = vec3f(0.0);
    for (var i = 0; i < 16; i++) {
        let part = (vec2f(f32(i % 4), f32(i / 4)) + 0.5) / 4.0;
        let pixel = clamp(vec2i(uniforms.rect.xy + (floor(position.xy) + part) * uniforms.step), low, high);
        let light = textureLoad(normals, pixel, 0);
        // An alpha of 1/3 marks them
        sum += select(vec3f(0.0), light.rgb * light.rgb, light.a > 0.2 && light.a < 0.5);
    }
    return vec4f(sum / 16.0, 1.0);
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let light = blur(glow, linear, (position.xy - uniforms.rect.xy) / uniforms.rect.zw) * GLOW_STRENGTH * uniforms.strength;
    let highest = max(light.r, max(light.g, light.b));
    if (highest < 0.0005) {
        discard;
    }
    // Never white, and what is behind it still shows
    let color = sqrt(light / (1.0 + highest));
    let noise = (fract(52.9829189 * fract(dot(floor(position.xy), vec2f(0.06711056, 0.00583715)))) - 0.5) / 255.0;
    return vec4f(max(color + noise, vec3f(0.0)), 0.6 * max(color.r, max(color.g, color.b)));
}
)";

std::string getShaderCode() { return std::string(host::BLUR_FUNCTION) + kShader; }

void collect(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload, size_t,
             void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    const wgpu::Device& device = context.device;
    auto& r = s_render;
    if (r.collectPipeline == nullptr) {
        const std::string code = getShaderCode();
        r.collectPipeline = host::createStepPipeline(device, NAME, host::createShader(device, code.c_str()), "collect",
                                                     host::BlurChain::FORMAT);
        r.sampler = host::createLinearSampler(device);
    }
    const auto drawLight = [&](const wgpu::TextureView& target) {
        std::array<wgpu::BindGroupEntry, 2> entries;
        entries[0].binding = 0;
        entries[0].buffer = context.uniformBuffer;
        entries[0].offset = frame.uniforms.offset;
        entries[0].size = sizeof(Uniforms);
        entries[1].binding = 1;
        entries[1].textureView = frame.normals;
        wgpu::BindGroupDescriptor group;
        group.layout = r.collectPipeline.GetBindGroupLayout(0);
        group.entryCount = entries.size();
        group.entries = entries.data();
        host::drawStep(encoder, NAME, r.collectPipeline, device.CreateBindGroup(&group), target);
    };
    r.glow = r.chain.blur(device, encoder, frame.width, frame.height, drawLight).blurred;
}

void drawGlow(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t, void*) {
    auto& r = s_render;
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    if (r.glow == nullptr || !host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    if (r.applyPipeline == nullptr || r.applyLayoutKey != context.layout.key) {
        r.applyPipeline = host::createOverlayPipeline(context, NAME, getShaderCode().c_str(), "apply");
        r.applyLayoutKey = context.layout.key;
    }
    std::array<wgpu::BindGroupEntry, 3> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 2;
    entries[1].sampler = r.sampler;
    entries[2].binding = 3;
    entries[2].textureView = r.glow;
    wgpu::BindGroupDescriptor group;
    group.layout = r.applyPipeline.GetBindGroupLayout(0);
    group.entryCount = entries.size();
    group.entries = entries.data();
    pass.SetPipeline(r.applyPipeline);
    pass.SetBindGroup(0, context.device.CreateBindGroup(&group));
    pass.Draw(3);
}

} // namespace

void start() {
    gfx::EncoderTaskDescriptor task;
    task.label = NAME;
    task.callback = &collect;
    s_task = gfx::register_encoder_task_type(task);
    gfx::DrawTypeDescriptor draw;
    draw.label = NAME;
    draw.draw = &drawGlow;
    s_drawType = gfx::register_draw_type(draw);
}

void shutdown() {
    gfx::unregister_encoder_task_type(s_task);
    gfx::unregister_draw_type(s_drawType);
    s_frames = {};
    s_render.collectPipeline = nullptr;
    s_render.applyPipeline = nullptr;
    s_render.applyLayoutKey = 0;
    s_render.sampler = nullptr;
    s_render.chain.reset();
    s_render.glow = nullptr;
}

void draw(const host::NormalizedView& view) {
    // A resolve would close an offscreen pass
    if (view.isEmpty() || gfx::is_offscreen()) {
        return;
    }
    GXFlush();
    gfx::ResolvedTargets scene;
    if (!gfx::resolve_pass({.color = false, .depth = false, .normal = true}, scene) || scene.normal == nullptr) {
        return;
    }
    const host::ViewUniforms area = host::toUniforms(view, scene.width, scene.height);
    Uniforms uniforms = {};
    std::copy(std::begin(area.rect), std::end(area.rect), uniforms.rect);
    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.normals = scene.normal;
    frame.width = std::max(1u, static_cast<uint32_t>(area.rect[2] + 0.5f));
    frame.height = std::max(1u, static_cast<uint32_t>(area.rect[3] + 0.5f));
    const host::BlurChain::Size size = s_render.chain.getLargestSize(frame.width, frame.height);
    uniforms.step[0] = area.rect[2] / static_cast<float>(size.width);
    uniforms.step[1] = area.rect[3] / static_cast<float>(size.height);
    uniforms.strength = 0.01f * static_cast<float>(config::getEnergyLines());
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    frame.view = view;
    if (frame.uniforms.size == 0 || !gfx::push_encoder_task(s_task, &index, sizeof(index))) {
        return;
    }
    gfx::push_custom_draw(s_drawType, &index, sizeof(index));
}

} // namespace energy_lines
} // namespace monado
