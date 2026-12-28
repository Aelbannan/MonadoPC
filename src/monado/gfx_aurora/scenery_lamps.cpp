// See scenery_lamps.hpp.

#include "scenery_lamps.hpp"
#include "lamp_tiles.hpp"
#include "overlay_pipeline.hpp"
#include "shadow_map.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace monado {
namespace scenery_lamps {
namespace {

namespace gfx = aurora::gfx;

// The uniforms of the shader
struct Uniforms {
    host::ViewUniforms view;
    float ambient[4]; // and LampView::remaining
    float toWorld[3][4];
    float faceProjection[4]; // and the most light
    uint32_t tiles[TILES_X * TILES_Y][MAX_LAMPS / 32];
    struct LampUniforms {
        float position[3], radius;
        float color[3], distance0;
        float direction[3], distance1;
        float angle[3], distance2;
        float shadow; // 0 to 1
        uint32_t firstLayer;
        uint32_t characterFaces;
        float padding;
        float closeColor[4]; // Lamp::closeLight times the color
    } lamps[MAX_LAMPS];
};
static_assert(MAX_LAMPS == 2 * 4 * 32);

struct Frame {
    gfx::ResolvedTargets scene;
    gfx::Range uniforms;
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;

gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;

// A shadow map on its way from the texture that Aurora only lends for a frame
struct FaceCopy {
    wgpu::Texture source;
    uint32_t layer;
};
std::array<FaceCopy, 64> s_copies; // a ring too
uint32_t s_nextCopy = 0;
gfx::EncoderTaskId s_copyTask = gfx::InvalidEncoderTask;

// Only for the render thread, until shutdown
wgpu::RenderPipeline s_pipeline;
uint64_t s_layoutKey = 0;
wgpu::Texture s_faces; // a layer for each shadow map

// Of all light together, where the Wii has 1
constexpr float BRIGHTEST = 1.25f, BRIGHTEST_CLOSE = 2.5f;

static_assert(CLOSE_RADIUS == 14.0f); // in the shader too

constexpr const char* kShader = R"(
struct Lamp {
    position: vec3f, radius: f32,
    color: vec3f, distance0: f32,
    direction: vec3f, distance1: f32,
    angle: vec3f, distance2: f32,
    shadow: f32, firstLayer: u32, characterFaces: u32, padding: f32,
    closeColor: vec4f,
}
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    ambient: vec4f,
    toWorld: array<vec4f, 3>,
    faceProjection: vec4f,
    tiles: array<array<vec4u, 2>, 144>,
    lamps: array<Lamp, 256>,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;
@group(0) @binding(2) var colorTexture: texture_2d<f32>;
@group(0) @binding(3) var faces: texture_2d_array<f32>;

const TILES = vec2f(16.0, 9.0);
const CLOSE_RADIUS = 14.0;
const OWN_SIZE = 1.8;   // how far a lamp itself reaches from its middle, in meters
const SURFACE_GREY = 0.65; // how much of its hue a surface loses in light without red
const WRAP = 0.25;      // how far the light reaches around a surface, against hard edges between flat triangles

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

// Aurora's depth is 1 at the near plane and 0 at the far one. Where nothing is drawn it is 0.
fn readDepth(pixel: vec2i) -> f32 {
    let limits = vec2i(textureDimensions(depthTexture)) - 1;
    return textureLoad(depthTexture, clamp(pixel, vec2i(0), limits), 0).r;
}

// In view space
fn getPosition(pixel: vec2i) -> vec3f {
    let distance = u.projection.w / (u.projection.z - readDepth(pixel));
    let ndc = (vec2f(pixel) + 0.5 - u.rect.xy) / u.rect.zw * 2.0 - 1.0;
    return vec3f(ndc.x / u.projection.x, -ndc.y / u.projection.y, -1.0) * distance;
}

// The difference to the neighbor on the side that is more likely on the same surface.
fn getSlope(center: vec3f, pixel: vec2i, step: vec2i) -> vec3f {
    let after = getPosition(pixel + step) - center;
    let before = center - getPosition(pixel - step);
    return select(after, before, abs(before.z) < abs(after.z));
}

fn getNormal(center: vec3f, pixel: vec2i) -> vec3f {
    let slope = cross(getSlope(center, pixel, vec2i(1, 0)), getSlope(center, pixel, vec2i(0, 1)));
    let normal = slope / max(length(slope), 1e-20);
    return select(normal, -normal, dot(normal, center) > 0.0); // towards the camera
}

const BLUR = 2; // of the shadows, in pixels of their maps to each side

// How much of the light of a lamp comes through to a point. `way` goes from the lamp to it, in the world.
fn getVisibility(lamp: Lamp, way: vec3f) -> f32 {
    let size = abs(way);
    var axis = 0u;
    if (size.y >= size.x && size.y >= size.z) {
        axis = 1u;
    } else if (size.z >= size.x) {
        axis = 2u;
    }
    let isAlong = way[axis] > 0.0;
    let depth = size[axis];
    let one = way[(axis + 1u) % 3u];
    let two = way[(axis + 2u) % 3u];
    let ndc = select(vec2f(one, two), vec2f(two, one), isAlong) / max(depth, 0.001) * u.faceProjection.x;
    let face = axis * 2u + select(1u, 0u, isAlong);
    let hasCharacters = (lamp.characterFaces & (1u << face)) != 0u;
    let limit = i32(textureDimensions(faces).x) - 1;
    let place = vec2f(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * f32(limit + 1) - 0.5;
    let first = floor(place);
    let share = place - first;
    var sum = 0.0;
    for (var y = -BLUR; y <= BLUR + 1; y++) {
        for (var x = -BLUR; x <= BLUR + 1; x++) {
            let offset = vec2f(f32(x), f32(y));
            let weight = clamp(vec2f(f32(BLUR) + 1.0) - abs(offset - share), vec2f(0.0), vec2f(1.0));
            let texel = clamp(vec2i(first + offset), vec2i(0), vec2i(limit));
            // The nearest is the largest
            var raw = textureLoad(faces, texel, lamp.firstLayer + face, 0).r;
            if (hasCharacters) {
                raw = max(raw, textureLoad(faces, texel, lamp.firstLayer + 6u + face, 0).r);
            }
            let caster = u.faceProjection.z / (u.faceProjection.y - raw);
            // 0 is where nothing is
            sum += select(weight.x * weight.y, 0.0, raw > 0.0 && caster < depth - 0.03);
        }
    }
    let width = f32(2 * BLUR + 1);
    return sum / (width * width);
}

fn getLight(lamp: Lamp, point: vec3f, normal: vec3f) -> vec3f {
    let to = lamp.position - point;
    let distance = length(to);
    if (distance >= lamp.radius) {
        return vec3f(0.0);
    }
    let direction = to / max(distance, 0.001);
    // The game switches a lamp off for characters beyond the radius. Here its light runs out slowly
    let share = distance / lamp.radius;
    let window = 1.0 - share * share * share * share;
    let cosine = max(dot(direction, lamp.direction), 0.0);
    let cone = max(lamp.angle.x + cosine * (lamp.angle.y + cosine * lamp.angle.z), 0.0);
    let falloff = lamp.distance0 + distance * (lamp.distance1 + distance * lamp.distance2);
    let facing = max((dot(normal, direction) + WRAP) / (1.0 + WRAP), 0.0);
    let close = max(1.0 - distance / CLOSE_RADIUS, 0.0);
    let color = lamp.color + lamp.closeColor.rgb * close * close;
    let light = color * (window * window * cone * facing / max(falloff, 0.001));
    var visibility = 1.0;
    if (lamp.shadow > 0.0 && max(light.r, max(light.g, light.b)) > 0.004) { // or nobody would see it
        // Away from the surface, or it would cast a shadow on itself: more where a pixel of the map covers more
        let way = normal * (0.04 + 0.012 * distance) - to;
        let inWorld = vec3f(dot(u.toWorld[0].xyz, way), dot(u.toWorld[1].xyz, way), dot(u.toWorld[2].xyz, way));
        visibility = mix(1.0, getVisibility(lamp, inWorld), lamp.shadow);
    }
    return light * visibility;
}

// How much of a pixel is the lamp itself, which stays bright in the dark: it is close to the middle, and has a bright
// color of its own.
fn getOwnShare(lamp: Lamp, point: vec3f) -> f32 {
    return 1.0 - smoothstep(OWN_SIZE * 0.5, OWN_SIZE, length(lamp.position - point));
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = vec2i(position.xy);
    let tile = vec2u(clamp((position.xy - u.rect.xy) / u.rect.zw * TILES, vec2f(0.0), TILES - 1.0));
    let bits = u.tiles[tile.y * 16u + tile.x];
    if (all((bits[0] | bits[1]) == vec4u(0u)) || readDepth(pixel) <= 0.0) {
        return vec4f(0.0);
    }
    let point = getPosition(pixel);
    let normal = getNormal(point, pixel);
    var light = vec3f(0.0);
    var own = 0.0;
    for (var word = 0u; word < 8u; word++) {
        var left = bits[word / 4u][word % 4u];
        while (left != 0u) {
            let index = word * 32u + firstTrailingBit(left);
            light += getLight(u.lamps[index], point, normal);
            own = max(own, getOwnShare(u.lamps[index], point));
            left &= left - 1u;
        }
    }
    let color = textureLoad(colorTexture, pixel, 0).rgb;
    let full = color / u.ambient.w; // without the settings for darkness
    own *= smoothstep(0.35, 0.7, max(full.r, max(full.g, full.b)));
    light += u.ambient.rgb * (1.0 / u.ambient.w - 1.0) * own;
    if (all(light <= vec3f(0.0))) {
        return vec4f(0.0);
    }
    // The picture has the ambient light in it already
    let sum = u.ambient.rgb + light;
    let factor = sum / u.ambient.rgb * min(u.faceProjection.w / max(sum.r, max(sum.g, sum.b)), 1.0);
    // Wood has next to no blue, and would stay dark in the light of a blue lamp: the less red the light is, the less
    // counts the hue of the surface
    let most = max(light.r, max(light.g, light.b));
    let surface = mix(color, vec3f(dot(color, vec3f(0.3, 0.6, 0.1))), SURFACE_GREY * (1.0 - light.r / max(most, 1e-6)));
    // Only what the lamps add: the shadows of the sun may be on the picture by now, and must not darken that
    return vec4f(surface * max(factor - 1.0, vec3f(0.0)), 0.0);
}
)";

const wgpu::Texture& getFaces(const wgpu::Device& device) {
    if (s_faces == nullptr) {
        wgpu::TextureDescriptor descriptor;
        descriptor.label = "Lamp shadow maps";
        descriptor.usage = wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::TextureBinding;
        descriptor.size = {LAMP_FACE_SIZE, LAMP_FACE_SIZE, LAMP_SHADOW_SLOTS_IN_ALL * LAMP_LAYERS};
        descriptor.format = wgpu::TextureFormat::R32Float;
        s_faces = device.CreateTexture(&descriptor);
    }
    return s_faces;
}

void copyFace(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload, size_t,
              void*) {
    const FaceCopy& copy = s_copies[*static_cast<const uint32_t*>(payload)];
    wgpu::TexelCopyTextureInfo from, to;
    from.texture = copy.source;
    to.texture = getFaces(context.device);
    to.origin = {0, 0, copy.layer};
    const wgpu::Extent3D size = {LAMP_FACE_SIZE, LAMP_FACE_SIZE, 1};
    encoder.CopyTextureToTexture(&from, &to, &size);
}

void drawLamps(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
               void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Scenery lamps", kShader, "apply");
        s_layoutKey = context.layout.key;
    }
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    std::array<wgpu::BindGroupEntry, 4> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.scene.depth;
    entries[2].binding = 2;
    entries[2].textureView = frame.scene.color;
    wgpu::TextureViewDescriptor facesView;
    facesView.dimension = wgpu::TextureViewDimension::e2DArray;
    entries[3].binding = 3;
    entries[3].textureView = getFaces(context.device).CreateView(&facesView);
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
    draw.label = "Scenery lamps";
    draw.draw = &drawLamps;
    s_drawType = gfx::register_draw_type(draw);
    gfx::EncoderTaskDescriptor copy;
    copy.label = "Lamp shadow map";
    copy.callback = &copyFace;
    s_copyTask = gfx::register_encoder_task_type(copy);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    gfx::unregister_encoder_task_type(s_copyTask);
    s_frames = {};
    s_copies = {};
    s_pipeline = nullptr;
    s_faces = nullptr;
}

void draw(const host::NormalizedView& picture, const gfx::ResolvedTargets& scene, const LampView& view) {
    const TiledLamps tiled = sortIntoTiles(view, picture);
    if (tiled.lamps.empty()) {
        return;
    }
    static Uniforms uniforms; // too large for the stack of some threads
    uniforms = {};
    uniforms.view = host::toUniforms(picture, scene.width, scene.height);
    for (int i = 0; i < 3; i++) {
        uniforms.ambient[i] = std::max(view.ambient[i], 0.02f);
    }
    uniforms.ambient[3] = std::clamp(view.remaining, 0.02f, 1.0f);
    for (int row = 0; row < 3; row++) {
        std::copy(std::begin(view.toWorld[row]), std::end(view.toWorld[row]), uniforms.toWorld[row]);
    }
    std::copy(std::begin(view.faceProjection), std::end(view.faceProjection), uniforms.faceProjection);
    uniforms.faceProjection[3] = BRIGHTEST;
    static_assert(sizeof(uniforms.tiles) == sizeof(tiled.tiles));
    std::memcpy(uniforms.tiles, tiled.tiles.data(), sizeof(uniforms.tiles));
    for (size_t i = 0; i < tiled.lamps.size(); i++) {
        const Lamp& lamp = tiled.lamps[i].lamp;
        Uniforms::LampUniforms& to = uniforms.lamps[i];
        const float grey = 0.299f * lamp.color[0] + 0.587f * lamp.color[1] + 0.114f * lamp.color[2];
        for (int k = 0; k < 3; k++) {
            to.position[k] = lamp.position[k];
            to.color[k] = (grey + (lamp.color[k] - grey) * lamp.hue) * tiled.lamps[i].brightness;
            to.direction[k] = -lamp.direction[k]; // from the scenery to the lamp
            to.angle[k] = lamp.angle[k];
        }
        to.radius = lamp.radius;
        const float white = 0.3f * to.color[0] + 0.6f * to.color[1] + 0.1f * to.color[2]; // as bright to getBrightness
        for (int k = 0; k < 3; k++) {
            to.closeColor[k] = (to.color[k] + (white - to.color[k]) * lamp.closeWhite) * lamp.closeLight;
        }
        if (lamp.closeLight > 0.0f) {
            uniforms.faceProjection[3] = BRIGHTEST_CLOSE;
        }
        to.shadow = lamp.shadow;
        to.firstLayer = lamp.slot * LAMP_LAYERS;
        to.characterFaces = lamp.characterFaces;
        to.distance0 = lamp.distance[0];
        to.distance1 = lamp.distance[1];
        to.distance2 = lamp.distance[2];
    }
    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.scene = scene;
    frame.view = picture;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    if (frame.uniforms.size != 0) {
        gfx::push_custom_draw(s_drawType, &index, sizeof(index));
    }
}

bool beginShadow() { return host::beginShadowMap(LAMP_FACE_SIZE); }

void endShadow(uint32_t layer) {
    GXFlush();
    gfx::ResolvedTargets map;
    if (!gfx::resolve_pass({.color = false, .depth = true}, map) || map.depthTexture == nullptr) {
        return;
    }
    const uint32_t index = s_nextCopy++ % s_copies.size();
    s_copies[index] = {map.depthTexture, layer};
    gfx::push_encoder_task(s_copyTask, &index, sizeof(index));
}

} // namespace scenery_lamps
} // namespace monado
