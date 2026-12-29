// See painted_distance.hpp. One draw over the picture, that finds the distance of each point in the depth buffer.

#include "painted_distance.hpp"
#include "overlay_pipeline.hpp"
#include "../../../include/monado/config.hpp"

#include <array>

namespace monado {
namespace painted_distance {
namespace {

namespace gfx = aurora::gfx;

// As in the shader
struct Uniforms {
    host::ViewUniforms view;
    float color[3];
    float strength;
    float fogStart, fogEnd;
    uint32_t fogType; // GXFogType
    float nearness; // 1 at haze_distance = 100, 2 at 50
};

struct Frame {
    wgpu::TextureView depth;
    gfx::Range uniforms;
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;

gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;

// Only for the render thread, until shutdown
wgpu::RenderPipeline s_pipeline;
uint64_t s_layoutKey = 0;

constexpr const char* kShader = R"(
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    color: vec3f,
    strength: f32,
    fogStart: f32,
    fogEnd: f32,
    fogType: u32, // GXFogType
    nearness: f32,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;

// In the units of the game, about a meter each
const START = 25.0;
const LENGTH = 180.0; // from there to where 63% of the haze is reached
const MOST = 0.5;     // so that the farthest cliffs keep their shape
const GRAY = 0.4;     // how much of its color the fog loses: the game hardly shows any of it, so it is a strong one
const DARK = vec2f(0.05, 0.3); // of the fog. At night there is little haze, which would only make the scenery murky
const SKY = 0.00001;  // of the depth buffer. The sky has its own colors

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

// How much of the game's own fog there is, as GX computes it.
fn getFog(distance: f32) -> f32 {
    let f = clamp((distance - u.fogStart) / max(u.fogEnd - u.fogStart, 1e-3), 0.0, 1.0);
    switch (u.fogType & 7u) {
        case 2u: { return f; }
        case 4u: { return 1.0 - exp2(-8.0 * f); }
        case 5u: { return 1.0 - exp2(-8.0 * f * f); }
        case 6u: { return exp2(-8.0 * (1.0 - f)); }
        case 7u: { return exp2(-8.0 * (1.0 - f) * (1.0 - f)); }
        default: { return 0.0; }
    }
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    // Aurora's depth is 1 at the near plane and 0 at the far one. Where nothing is drawn it is 0.
    let raw = textureLoad(depthTexture, vec2i(position.xy), 0).r;
    if (raw <= SKY) {
        return vec4f(0.0);
    }
    let distance = u.projection.w / (u.projection.z - raw);
    let brightness = dot(u.color, vec3f(0.299, 0.587, 0.114));
    let haze = MOST * u.strength * smoothstep(DARK.x, DARK.y, brightness) * (1.0 - exp(-max(distance * u.nearness - START, 0.0) / LENGTH));
    // The game's fog is in the picture already: only what is missing
    let fog = getFog(distance);
    let more = max(haze - fog, 0.0) / max(1.0 - fog, 0.001);
    return vec4f(mix(u.color, vec3f(brightness), GRAY) * more, more);
}
)";

void drawHaze(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
              void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Painted distance", kShader, "apply");
        s_layoutKey = context.layout.key;
    }
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    if (!host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    std::array<wgpu::BindGroupEntry, 2> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.depth;
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = s_pipeline.GetBindGroupLayout(0);
    descriptor.entryCount = entries.size();
    descriptor.entries = entries.data();
    pass.SetPipeline(s_pipeline);
    pass.SetBindGroup(0, context.device.CreateBindGroup(&descriptor));
    pass.Draw(3);
}

} // namespace

void start() {
    gfx::DrawTypeDescriptor draw;
    draw.label = "Painted distance";
    draw.draw = &drawHaze;
    s_drawType = gfx::register_draw_type(draw);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    s_frames = {};
    s_pipeline = {};
}

void draw(const host::NormalizedView& view, const gfx::ResolvedTargets& scene, const DistanceFog& fog) {
    if (view.isEmpty()) {
        return;
    }
    Uniforms uniforms = {};
    uniforms.view = host::toUniforms(view, scene.width, scene.height);
    std::copy(std::begin(fog.color), std::end(fog.color), uniforms.color);
    uniforms.strength = static_cast<float>(config::getPaintedDistance()) / 100.0f;
    uniforms.fogStart = fog.start;
    uniforms.fogEnd = fog.end;
    uniforms.fogType = static_cast<uint32_t>(fog.type);
    uniforms.nearness = 100.0f / static_cast<float>(config::getHazeDistance());

    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.depth = scene.depth;
    frame.view = view;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    if (frame.uniforms.size != 0) {
        gfx::push_custom_draw(s_drawType, &index, sizeof(index));
    }
}

} // namespace painted_distance
} // namespace monado
