// See painted_distance.hpp. One draw over the picture, that finds the distance of each point in the depth buffer.

#include "painted_distance.hpp"
#include "haze.hpp"
#include "overlay_pipeline.hpp"

#include <array>
#include <string>

namespace monado {
namespace painted_distance {
namespace {

namespace gfx = aurora::gfx;

// As in the shader
struct Uniforms {
    host::ViewUniforms view;
    host::HazeUniforms haze;
    float fogStart, fogEnd;
    uint32_t fogType; // GXFogType
    float padding;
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
    haze: Haze,
    fogStart: f32,
    fogEnd: f32,
    fogType: u32, // GXFogType
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;

const SKY = 0.00001;  // of the depth buffer. The sky has its own colors

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    // Aurora's depth is 1 at the near plane and 0 at the far one. Where nothing is drawn it is 0.
    let raw = textureLoad(depthTexture, vec2i(position.xy), 0).r;
    if (raw <= SKY) {
        return vec4f(0.0);
    }
    let distance = u.projection.w / (u.projection.z - raw);
    // The game's fog is in the picture already: only what is missing
    let more = getMissing(getHaze(u.haze, distance), getFogBetween(distance, u.fogStart, u.fogEnd, u.fogType));
    return vec4f(u.haze.color * more, more);
}
)";

void drawHaze(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
              void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Painted distance",
                                                 (std::string(host::kHazeShader) + kShader).c_str(), "apply");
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
    uniforms.haze = host::getHaze(fog);
    uniforms.fogStart = fog.start;
    uniforms.fogEnd = fog.end;
    uniforms.fogType = static_cast<uint32_t>(fog.type);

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
