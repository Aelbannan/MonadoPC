// See scenery_lamps.hpp.

#include "scenery_lamps.hpp"
#include "lamp_tiles.hpp"
#include "overlay_pipeline.hpp"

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
    float ambient[4];
    uint32_t tiles[TILES_X * TILES_Y][4];
    struct LampUniforms {
        float position[3], radius;
        float color[3], distance0;
        float direction[3], distance1;
        float angle[3], distance2;
    } lamps[MAX_LAMPS];
};
static_assert(MAX_LAMPS == 4 * 32);

struct Frame {
    gfx::ResolvedTargets scene;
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

// How much is left of the hue of the lamps, whose colors are made for characters. The scenery still has the hue of its
// painted light, and would get it twice.
constexpr float HUE = 0.5f;

constexpr const char* kShader = R"(
struct Lamp {
    position: vec3f, radius: f32,
    color: vec3f, distance0: f32,
    direction: vec3f, distance1: f32,
    angle: vec3f, distance2: f32,
}
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    ambient: vec4f,
    tiles: array<vec4u, 144>,
    lamps: array<Lamp, 128>,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;
@group(0) @binding(2) var colorTexture: texture_2d<f32>;

const TILES = vec2f(16.0, 9.0);
const BRIGHTEST = 1.25; // of all light together, where the Wii has 1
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
    return lamp.color * (window * window * cone * facing / max(falloff, 0.001));
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = vec2i(position.xy);
    let tile = vec2u(clamp((position.xy - u.rect.xy) / u.rect.zw * TILES, vec2f(0.0), TILES - 1.0));
    let bits = u.tiles[tile.y * 16u + tile.x];
    if (all(bits == vec4u(0u)) || readDepth(pixel) <= 0.0) {
        return vec4f(0.0);
    }
    let point = getPosition(pixel);
    let normal = getNormal(point, pixel);
    var light = vec3f(0.0);
    for (var word = 0u; word < 4u; word++) {
        var left = bits[word];
        while (left != 0u) {
            light += getLight(u.lamps[word * 32u + firstTrailingBit(left)], point, normal);
            left &= left - 1u;
        }
    }
    if (all(light <= vec3f(0.0))) {
        return vec4f(0.0);
    }
    // The picture has the ambient light in it already
    let sum = u.ambient.rgb + light;
    let factor = sum / u.ambient.rgb * min(BRIGHTEST / max(sum.r, max(sum.g, sum.b)), 1.0);
    return vec4f(textureLoad(colorTexture, pixel, 0).rgb * factor, 1.0);
}
)";

void drawLamps(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
               void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Scenery lamps", kShader, "apply");
        s_layoutKey = context.layout.key;
    }
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    std::array<wgpu::BindGroupEntry, 3> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.scene.depth;
    entries[2].binding = 2;
    entries[2].textureView = frame.scene.color;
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
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    s_frames = {};
    s_pipeline = nullptr;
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
        uniforms.ambient[i] = std::max(view.ambient[i], 0.1f);
    }
    static_assert(sizeof(uniforms.tiles) == sizeof(tiled.tiles));
    std::memcpy(uniforms.tiles, tiled.tiles.data(), sizeof(uniforms.tiles));
    for (size_t i = 0; i < tiled.lamps.size(); i++) {
        const Lamp& lamp = tiled.lamps[i].lamp;
        Uniforms::LampUniforms& to = uniforms.lamps[i];
        const float grey = 0.299f * lamp.color[0] + 0.587f * lamp.color[1] + 0.114f * lamp.color[2];
        for (int k = 0; k < 3; k++) {
            to.position[k] = lamp.position[k];
            to.color[k] = (grey + (lamp.color[k] - grey) * HUE) * tiled.lamps[i].brightness;
            to.direction[k] = -lamp.direction[k]; // from the scenery to the lamp
            to.angle[k] = lamp.angle[k];
        }
        to.radius = lamp.radius;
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

} // namespace scenery_lamps
} // namespace monado
