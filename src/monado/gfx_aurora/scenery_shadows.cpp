// See scenery_shadows.hpp.

#include "scenery_shadows.hpp"
#include "overlay_pipeline.hpp"
#include "shadow_map.hpp"

#include <array>
#include <cstring>

namespace monado {
namespace scenery_shadows {
namespace {

namespace gfx = aurora::gfx;

// The uniforms of the shader
struct Uniforms {
    host::ViewUniforms view;
    float toShadowMap[3][4];
    float toLight[3];
    float depthRange;
    float strength;
    float unused[3];
};

struct Frame {
    wgpu::TextureView pictureDepth;
    wgpu::TextureView map;
    gfx::Range uniforms;
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;
gfx::ResolvedTargets s_scene; // between begin() and end()

gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;

// Only for the render thread, until shutdown
wgpu::RenderPipeline s_pipeline;
uint64_t s_layoutKey = 0;

constexpr const char* kShader = R"(
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    toShadowMap: array<vec4f, 3>,
    toLight: vec3f,
    depthRange: f32,
    strength: f32,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;
@group(0) @binding(2) var map: texture_2d<f32>;

// How much closer to the light than a point something must be, in the units of the game, about a meter each. More
// where the light grazes the surface.
const BIAS = 0.08;
const BIAS_GRAZING = 0.5;
const BLUR = 2; // in pixels of the map, to each side

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

// The average of the pixels around `place`, with those at the edge only in part, so that it changes smoothly.
fn findShadow(place: vec2f, depth: f32, bias: f32) -> f32 {
    let first = floor(place - 0.5);
    let share = place - 0.5 - first;
    let size = f32(2 * BLUR + 1);
    var sum = 0.0;
    for (var y = -BLUR; y <= BLUR + 1; y++) {
        for (var x = -BLUR; x <= BLUR + 1; x++) {
            let offset = vec2f(f32(x), f32(y));
            let weight = clamp(vec2f(f32(BLUR) + 1.0) - abs(offset - share), vec2f(0.0), vec2f(1.0));
            let caster = textureLoad(map, vec2i(first + offset), 0).r;
            sum += select(0.0, weight.x * weight.y, (caster - depth) * u.depthRange > bias);
        }
    }
    return sum / (size * size);
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    // Aurora's depth is 1 at the near plane and 0 at the far one. Where nothing is drawn it is 0.
    let raw = textureLoad(depthTexture, vec2i(position.xy), 0).r;
    let distance = u.projection.w / (u.projection.z - raw);
    let ndc = (position.xy - u.rect.xy) / u.rect.zw * 2.0 - 1.0;
    let point = vec3f(ndc.x / u.projection.x, -ndc.y / u.projection.y, -1.0) * distance;
    let slope = cross(dpdy(point), dpdx(point)); // towards the camera
    if (raw <= 0.0) {
        return vec4f(0.0);
    }
    let inMap = vec3f(dot(u.toShadowMap[0], vec4f(point, 1.0)), dot(u.toShadowMap[1], vec4f(point, 1.0)),
                      dot(u.toShadowMap[2], vec4f(point, 1.0)));
    let edge = max(abs(inMap.x - 0.5), abs(inMap.y - 0.5));
    if (edge >= 0.495 || inMap.z <= 0.0 || inMap.z >= 1.0) {
        return vec4f(0.0);
    }
    let normal = slope / max(length(slope), 1e-20);
    let facing = clamp(dot(normal, u.toLight), 0.0, 1.0);
    let shadow = findShadow(inMap.xy * vec2f(textureDimensions(map)), inMap.z, mix(BIAS_GRAZING, BIAS, facing));
    // Only the light of the sun is missing. What faces away from it has none that could be.
    let sunlight = u.strength * facing;
    return vec4f(0.0, 0.0, 0.0, sunlight / (1.0 + sunlight) * shadow * (1.0 - smoothstep(0.4, 0.495, edge)));
}
)";

void drawShadows(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
                 void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Scenery shadows", kShader, "apply");
        s_layoutKey = context.layout.key;
    }
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    std::array<wgpu::BindGroupEntry, 3> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.pictureDepth;
    entries[2].binding = 2;
    entries[2].textureView = frame.map;
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = s_pipeline.GetBindGroupLayout(0);
    descriptor.entryCount = entries.size();
    descriptor.entries = entries.data();
    if (!host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    pass.SetPipeline(s_pipeline);
    pass.SetBindGroup(0, context.device.CreateBindGroup(&descriptor));
    pass.Draw(3);
}

} // namespace

void start() {
    gfx::DrawTypeDescriptor draw;
    draw.label = "Scenery shadows";
    draw.draw = &drawShadows;
    s_drawType = gfx::register_draw_type(draw);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    s_frames = {};
    s_scene = {};
    s_pipeline = nullptr;
}

bool begin(const gfx::ResolvedTargets& scene) {
    if (!host::beginShadowMap()) {
        return false;
    }
    s_scene = scene;
    return true;
}

void end(const host::NormalizedView& picture, const SceneryShadowView& view) {
    GXFlush();
    gfx::ResolvedTargets map;
    if (!gfx::resolve_pass({.color = false, .depth = true}, map) || map.depth == nullptr || picture.isEmpty()) {
        return;
    }
    Uniforms uniforms = {};
    uniforms.view = host::toUniforms(picture, s_scene.width, s_scene.height);
    std::memcpy(uniforms.toShadowMap, view.toShadowMap, sizeof(uniforms.toShadowMap));
    std::memcpy(uniforms.toLight, view.toLight, sizeof(uniforms.toLight));
    uniforms.depthRange = view.depthRange;
    uniforms.strength = view.strength;

    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.pictureDepth = s_scene.depth;
    frame.map = map.depth;
    frame.view = picture;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    if (frame.uniforms.size != 0) {
        gfx::push_custom_draw(s_drawType, &index, sizeof(index));
    }
    s_scene = {};
}

} // namespace scenery_shadows
} // namespace monado
