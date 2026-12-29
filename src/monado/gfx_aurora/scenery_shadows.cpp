// See scenery_shadows.hpp.

#include "scenery_shadows.hpp"
#include "overlay_pipeline.hpp"
#include "shadow_map.hpp"

#include <array>
#include <cstring>
#include <string>
#include <utility>

namespace monado {
namespace scenery_shadows {
namespace {

namespace gfx = aurora::gfx;

// The uniforms of the shader
struct Uniforms {
    host::ViewUniforms view;
    MapUniforms maps[SCENERY_SHADOW_MAPS];
    float toLight[3];
    float strength;
    float up[3];
    uint32_t hasMarks;
};

struct Frame {
    wgpu::TextureView pictureDepth;
    wgpu::TextureView marks; // null without those of the plants
    wgpu::TextureView nearMap;
    uint32_t farMap;
    gfx::Range uniforms;
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;
// Between beginNear() and end()
gfx::ResolvedTargets s_scene;
gfx::ResolvedTargets s_nearMap;

gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;

// Far maps on their way from the textures that Aurora only lends for a frame. A ring too
struct FarMapCopy {
    wgpu::Texture source;
    uint32_t map;
};
std::array<FarMapCopy, 16> s_copies;
uint32_t s_nextCopy = 0;
gfx::EncoderTaskId s_copyTask = gfx::InvalidEncoderTask;

// Only for the render thread, until shutdown
wgpu::RenderPipeline s_pipeline;
uint64_t s_layoutKey = 0;
std::array<wgpu::Texture, FAR_SCENERY_SHADOW_MAPS> s_farMaps; // stay for a few frames

// Of the last end(), until takeLast()
MapUniforms s_lastMaps[SCENERY_SHADOW_MAPS];
wgpu::TextureView s_lastNearMap;
uint32_t s_lastFarMap = 0;

constexpr const char* kShader = R"(
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    maps: array<SceneryMap, 2>,
    toLight: vec3f,
    strength: f32,
    up: vec3f,
    hasMarks: u32,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;
@group(0) @binding(2) var nearMap: texture_2d<f32>;
@group(0) @binding(3) var farMap: texture_2d<f32>;
@group(0) @binding(4) var marks: texture_2d<f32>; // its alpha is where plants are

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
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
    // Plants are flat and face the camera, so they get the shadows of the ground
    let isPlant = u.hasMarks != 0u && textureLoad(marks, vec2i(position.xy), 0).a > 0.5;
    let normal = select(slope / max(length(slope), 1e-20), u.up, isPlant);
    let facing = clamp(dot(normal, u.toLight), 0.0, 1.0);
    let shadow = findSceneryShadow(nearMap, farMap, u.maps, point, facing);
    // Only the light of the sun is missing. What faces away from it has none that could be.
    let sunlight = u.strength * facing;
    return vec4f(0.0, 0.0, 0.0, sunlight / (1.0 + sunlight) * shadow);
}
)";

const wgpu::Texture& getFarMap(const wgpu::Device& device, uint32_t map) {
    if (s_farMaps[map] == nullptr) {
        wgpu::TextureDescriptor descriptor;
        descriptor.label = "Far scenery shadow map";
        descriptor.usage = wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::TextureBinding;
        descriptor.size = {SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, 1};
        descriptor.format = wgpu::TextureFormat::R32Float;
        s_farMaps[map] = device.CreateTexture(&descriptor);
    }
    return s_farMaps[map];
}

void copyFarMap(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload,
                size_t, void*) {
    const FarMapCopy& copy = s_copies[*static_cast<const uint32_t*>(payload)];
    wgpu::TexelCopyTextureInfo from, to;
    from.texture = copy.source;
    to.texture = getFarMap(context.device, copy.map);
    const wgpu::Extent3D size = {SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, 1};
    encoder.CopyTextureToTexture(&from, &to, &size);
}

void drawShadows(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
                 void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Scenery shadows",
                                                  (std::string(kLookupShader) + kShader).c_str(), "apply");
        s_layoutKey = context.layout.key;
    }
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    std::array<wgpu::BindGroupEntry, 5> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.pictureDepth;
    entries[2].binding = 2;
    entries[2].textureView = frame.nearMap;
    entries[3].binding = 3;
    entries[3].textureView = getFarMapView(context.device, frame.farMap);
    entries[4].binding = 4;
    // Something has to be there, even if the shader does not look at it
    entries[4].textureView = frame.marks != nullptr ? frame.marks : frame.pictureDepth;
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

const char* const kLookupShader = R"(struct SceneryMap {
    toShadowMap: array<vec4f, 3>,
    depthRange: f32,
    pixelSize: f32,
}

// How much closer to the light than a point something must be, in pixels of the map. More where the light grazes the
// surface.
const SCENERY_BIAS = 1.8;
const SCENERY_BIAS_GRAZING = 11.0;
const SCENERY_BLUR = 2; // in pixels of the map, to each side

// The average of the pixels around `place`, with those at the edge only in part, so that it changes smoothly.
fn blurSceneryMap(map: texture_2d<f32>, place: vec2f, depth: f32, bias: f32) -> f32 {
    let first = floor(place - 0.5);
    let share = place - 0.5 - first;
    let size = f32(2 * SCENERY_BLUR + 1);
    var sum = 0.0;
    for (var y = -SCENERY_BLUR; y <= SCENERY_BLUR + 1; y++) {
        for (var x = -SCENERY_BLUR; x <= SCENERY_BLUR + 1; x++) {
            let offset = vec2f(f32(x), f32(y));
            let weight = clamp(vec2f(f32(SCENERY_BLUR) + 1.0) - abs(offset - share), vec2f(0.0), vec2f(1.0));
            let caster = textureLoad(map, vec2i(first + offset), 0).r;
            sum += select(0.0, weight.x * weight.y, caster - depth > bias);
        }
    }
    return sum / (size * size);
}

// Its x is how much of the light of the sun is missing at a point in the view space, y how much the map knows of it:
// that becomes less towards its edge.
fn findInSceneryMap(map: texture_2d<f32>, info: SceneryMap, point: vec3f, facing: f32) -> vec2f {
    let p = vec4f(point, 1.0);
    let inMap = vec3f(dot(info.toShadowMap[0], p), dot(info.toShadowMap[1], p), dot(info.toShadowMap[2], p));
    let edge = max(abs(inMap.x - 0.5), abs(inMap.y - 0.5));
    if (edge >= 0.495 || inMap.z <= 0.0 || inMap.z >= 1.0) {
        return vec2f(0.0);
    }
    let bias = mix(SCENERY_BIAS_GRAZING, SCENERY_BIAS, facing) * info.pixelSize / info.depthRange;
    let shadow = blurSceneryMap(map, inMap.xy * vec2f(textureDimensions(map)), inMap.z, bias);
    return vec2f(shadow, 1.0 - smoothstep(0.4, 0.495, edge));
}

// The same from both maps: the near one, and the far one where that ends.
fn findSceneryShadow(nearMap: texture_2d<f32>, farMap: texture_2d<f32>, maps: array<SceneryMap, 2>, point: vec3f,
                     facing: f32) -> f32 {
    let close = findInSceneryMap(nearMap, maps[0], point, facing);
    var shadow = close.x * close.y;
    if (close.y < 1.0) {
        let far = findInSceneryMap(farMap, maps[1], point, facing);
        shadow += far.x * far.y * (1.0 - close.y);
    }
    return shadow;
}
)";

bool takeLast(MapUniforms (&maps)[SCENERY_SHADOW_MAPS], wgpu::TextureView& nearMap, uint32_t& farMap) {
    std::memcpy(maps, s_lastMaps, sizeof(maps));
    nearMap = std::exchange(s_lastNearMap, {});
    farMap = s_lastFarMap;
    return nearMap != nullptr;
}

wgpu::TextureView getFarMapView(const wgpu::Device& device, uint32_t map) { return getFarMap(device, map).CreateView(); }

void start() {
    gfx::DrawTypeDescriptor draw;
    draw.label = "Scenery shadows";
    draw.draw = &drawShadows;
    s_drawType = gfx::register_draw_type(draw);
    gfx::EncoderTaskDescriptor copy;
    copy.label = "Far scenery shadow map";
    copy.callback = &copyFarMap;
    copy.beforePass = true; // no pass still uses the old one by then
    s_copyTask = gfx::register_encoder_task_type(copy);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    gfx::unregister_encoder_task_type(s_copyTask);
    s_frames = {};
    s_copies = {};
    s_farMaps = {};
    s_scene = {};
    s_nearMap = {};
    s_lastNearMap = nullptr;
    s_pipeline = nullptr;
}

void startScene() { s_lastNearMap = nullptr; }

bool beginNear(const gfx::ResolvedTargets& scene) {
    if (!host::beginShadowMap("Shadow map: scenery")) {
        return false;
    }
    s_scene = scene;
    return true;
}

bool beginFar() {
    GXFlush();
    if (gfx::resolve_pass({.color = false, .depth = true}, s_nearMap) && s_nearMap.depth != nullptr &&
        host::beginShadowMap("Shadow map: scenery")) {
        return true;
    }
    s_scene = {};
    s_nearMap = {};
    return false;
}

bool end(const host::NormalizedView& picture, const SceneryShadowView& view) {
    const gfx::ResolvedTargets scene = std::exchange(s_scene, {});
    gfx::ResolvedTargets nearMap = std::exchange(s_nearMap, {});
    GXFlush();
    gfx::ResolvedTargets last;
    if (!gfx::resolve_pass({.color = false, .depth = true}, last) || last.depthTexture == nullptr) {
        return false;
    }
    if (nearMap.depth == nullptr) {
        nearMap = last; // no beginFar()
    } else {
        const uint32_t copy = s_nextCopy++ % s_copies.size();
        s_copies[copy] = {last.depthTexture, view.farMap};
        if (!gfx::push_encoder_task(s_copyTask, &copy, sizeof(copy))) {
            return false;
        }
    }
    if (picture.isEmpty()) {
        return true;
    }
    Uniforms uniforms = {};
    uniforms.view = host::toUniforms(picture, scene.width, scene.height);
    for (uint32_t i = 0; i < SCENERY_SHADOW_MAPS; i++) {
        std::memcpy(uniforms.maps[i].toShadowMap, view.maps[i].toShadowMap, sizeof(uniforms.maps[i].toShadowMap));
        uniforms.maps[i].depthRange = view.maps[i].depthRange;
        uniforms.maps[i].pixelSize = view.maps[i].pixelSize;
    }
    std::memcpy(uniforms.toLight, view.toLight, sizeof(uniforms.toLight));
    uniforms.strength = view.strength;
    std::memcpy(uniforms.up, view.up, sizeof(uniforms.up));
    uniforms.hasMarks = scene.color != nullptr;

    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.pictureDepth = scene.depth;
    frame.marks = scene.color;
    frame.nearMap = nearMap.depth;
    frame.farMap = view.farMap;
    frame.view = picture;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    if (frame.uniforms.size != 0) {
        gfx::push_custom_draw(s_drawType, &index, sizeof(index));
        std::memcpy(s_lastMaps, uniforms.maps, sizeof(s_lastMaps));
        s_lastNearMap = frame.nearMap;
        s_lastFarMap = frame.farMap;
    }
    return true;
}

} // namespace scenery_shadows
} // namespace monado
