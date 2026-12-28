// See character_shadows.hpp.

#include "character_shadows.hpp"
#include "overlay_pipeline.hpp"
#include "scenery_shadows.hpp"
#include "shadow_map.hpp"

#include <aurora/gfx.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <utility>

namespace monado {
namespace character_shadows {
namespace {

namespace gfx = aurora::gfx;

// The uniforms of the shader
struct Caster {
    float x, y, radius, opacity;
    float lightShare, reach;
    float padding[2];
};

struct Uniforms {
    host::ViewUniforms view;
    float toShadowMap[3][4];
    float toLight[3];
    float depthRange;
    uint32_t casterCount;
    uint32_t hasScenery;
    float padding[2];
    Caster casters[MAX_SHADOW_CASTERS];
    scenery_shadows::MapUniforms scenery[SCENERY_SHADOW_MAPS];
};
static_assert(MAX_SHADOW_CASTERS == 16, "the shader has this number too");

struct Frame {
    wgpu::TextureView pictureDepth;
    wgpu::TextureView farMap;
    wgpu::TextureView nearMap;
    wgpu::TextureView nearSceneryMap; // null without shadows of the scenery
    uint32_t farSceneryMap;
    gfx::Range uniforms;
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;
// Between beginFar() and end()
gfx::ResolvedTargets s_scene;
gfx::ResolvedTargets s_farMap;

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
    casterCount: vec4u, // y is whether there are shadows of the scenery
    casters: array<array<vec4f, 2>, 16>, // x, y, radius, opacity; share of the light, reach
    scenery: array<SceneryMap, 2>,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;
@group(0) @binding(2) var farMap: texture_2d<f32>;  // the far side of the characters, seen towards the light
@group(0) @binding(3) var nearMap: texture_2d<f32>; // the side that the light shines on
@group(0) @binding(4) var nearScenery: texture_2d<f32>;
@group(0) @binding(5) var farScenery: texture_2d<f32>;

const STRENGTH = 0.5;    // of the shadow on the ground in full light
// How far behind the map something must be, in the units of the game, about a meter each. Little for the ground
// at the feet; but the dark side of a character is not exactly where the map has it.
const BIAS = 0.02;
const BIAS_AWAY = 0.25;  // for what faces away from the light
const BIAS_NEAR = 0.05;
const BLUR = 3;          // in pixels of the map, to each side

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

// How much of the light does not come to a point at `place` in the pixels of the map: the average of the pixels
// around it, with those at the edge only in part, so that it changes smoothly. What is `side` times deeper than
// the map by more than `bias` is in the shadow, up to `reach`.
fn findShadow(map: texture_2d<f32>, place: vec2f, depth: f32, side: f32, bias: f32, reach: f32) -> f32 {
    let first = floor(place - 0.5);
    let share = place - 0.5 - first;
    let size = f32(2 * BLUR + 1);
    var sum = 0.0;
    for (var y = -BLUR; y <= BLUR + 1; y++) {
        for (var x = -BLUR; x <= BLUR + 1; x++) {
            let offset = vec2f(f32(x), f32(y));
            let weight = clamp(vec2f(f32(BLUR) + 1.0) - abs(offset - share), vec2f(0.0), vec2f(1.0));
            let caster = textureLoad(map, vec2i(first + offset), 0).r;
            let behind = (depth - caster) * side * u.depthRange;
            if (caster > 0.0 && behind > bias) {
                sum += (1.0 - smoothstep(0.6 * reach, reach, behind)) * weight.x * weight.y;
            }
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

    // Whose shadow this can be
    var opacity = 0.0;
    var lightShare = 0.0;
    var reach = 0.0;
    for (var i = 0u; i < u.casterCount.x; i++) {
        let caster = u.casters[i];
        if (length(inMap.xy - caster[0].xy) < caster[0].z + 0.004) {
            opacity = max(opacity, caster[0].w);
            lightShare = max(lightShare, caster[1].x);
            reach = max(reach, caster[1].y);
        }
    }
    if (reach == 0.0 || inMap.z <= 0.0 || inMap.z >= 1.0) {
        return vec4f(0.0);
    }

    let normal = slope / max(length(slope), 1e-20);
    let facing = smoothstep(0.05, 0.4, dot(normal, u.toLight));
    let size = vec2f(textureDimensions(farMap));
    let place = inMap.xy * size;
    // What is behind all characters is the ground, or a wall
    let ground = findShadow(farMap, place, inMap.z, 1.0, mix(BIAS_AWAY, BIAS, facing), reach);
    // On the characters only the light is missing that shines on them from there. The game has already left it out
    // where they face away from it. The other map is mirrored.
    var own = 0.0;
    if (facing > 0.0 && ground < 1.0) {
        own = findShadow(nearMap, vec2f(place.x, size.y - place.y), 1.0 - inMap.z, -1.0, BIAS_NEAR, reach);
    }
    var shadow = mix(own * facing * lightShare, STRENGTH * opacity, ground);
    if (u.casterCount.y != 0u && shadow > 0.0) {
        // The scenery has taken its part of the light already
        let slant = clamp(dot(normal, u.toLight), 0.0, 1.0);
        shadow *= 1.0 - findSceneryShadow(nearScenery, farScenery, u.scenery, point, slant);
    }
    return vec4f(0.0, 0.0, 0.0, shadow);
}
)";

void drawShadows(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass,
                 const void* payload, size_t, void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Character shadows",
                                                 (std::string(scenery_shadows::kLookupShader) + kShader).c_str(), "apply");
        s_layoutKey = context.layout.key;
    }
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    std::array<wgpu::BindGroupEntry, 6> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.pictureDepth;
    entries[2].binding = 2;
    entries[2].textureView = frame.farMap;
    entries[3].binding = 3;
    entries[3].textureView = frame.nearMap;
    // Something has to be there, even if the shader does not look at it
    const bool hasScenery = frame.nearSceneryMap != nullptr;
    entries[4].binding = 4;
    entries[4].textureView = hasScenery ? frame.nearSceneryMap : frame.nearMap;
    entries[5].binding = 5;
    entries[5].textureView = hasScenery ? scenery_shadows::getFarMapView(context.device, frame.farSceneryMap) : frame.nearMap;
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
    draw.label = "Character shadows";
    draw.draw = &drawShadows;
    s_drawType = gfx::register_draw_type(draw);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    s_frames = {};
    s_scene = {};
    s_farMap = {};
    s_pipeline = nullptr;
}

bool beginFar(gfx::ResolvedTargets scene) {
    if (!host::beginShadowMap()) {
        return false;
    }
    s_scene = std::move(scene);
    return true;
}

bool beginNear() {
    GXFlush();
    return gfx::resolve_pass({.color = false, .depth = true}, s_farMap) && s_farMap.depth != nullptr &&
           host::beginShadowMap();
}

void end(const host::NormalizedView& picture, const ShadowView& view) {
    GXFlush();
    gfx::ResolvedTargets nearMap;
    if (!gfx::resolve_pass({.color = false, .depth = true}, nearMap) || nearMap.depth == nullptr ||
        picture.isEmpty()) {
        return;
    }
    Uniforms uniforms = {};
    uniforms.view = host::toUniforms(picture, s_scene.width, s_scene.height);
    std::memcpy(uniforms.toShadowMap, view.toShadowMap, sizeof(uniforms.toShadowMap));
    std::memcpy(uniforms.toLight, view.toLight, sizeof(uniforms.toLight));
    uniforms.depthRange = view.depthRange;
    uniforms.casterCount = std::min(view.casterCount, MAX_SHADOW_CASTERS);
    for (uint32_t i = 0; i < uniforms.casterCount; i++) {
        const ShadowCaster& caster = view.casters[i];
        uniforms.casters[i] = {caster.x,          caster.y,     caster.radius, caster.opacity,
                               caster.lightShare, caster.reach, {}};
    }

    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    uniforms.hasScenery = scenery_shadows::takeLast(uniforms.scenery, frame.nearSceneryMap, frame.farSceneryMap);
    frame.pictureDepth = s_scene.depth;
    frame.farMap = s_farMap.depth;
    frame.nearMap = nearMap.depth;
    frame.view = picture;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    if (frame.uniforms.size != 0) {
        gfx::push_custom_draw(s_drawType, &index, sizeof(index));
    }
}

} // namespace character_shadows
} // namespace monado
