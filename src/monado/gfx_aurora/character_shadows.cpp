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
    uint32_t hasMarks;
    float padding;
    float up[4];
    Caster casters[MAX_SHADOW_CASTERS];
    scenery_shadows::MapUniforms scenery[SCENERY_SHADOW_MAPS];
};
static_assert(MAX_SHADOW_CASTERS == 16, "the shader has this number too");

struct Frame {
    wgpu::TextureView pictureDepth;
    wgpu::TextureView marks; // null without those of the plants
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
    casterCount: vec4u, // y is whether there are shadows of the scenery, z whether there are marks
    up: vec4f,
    casters: array<array<vec4f, 2>, 16>, // x, y, radius, opacity; share of the light, reach
    scenery: array<SceneryMap, 2>,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;
@group(0) @binding(2) var farMap: texture_2d<f32>;  // the far side of the characters, seen towards the light
@group(0) @binding(3) var nearMap: texture_2d<f32>; // the side that the light shines on
@group(0) @binding(4) var nearScenery: texture_2d<f32>;
@group(0) @binding(5) var farScenery: texture_2d<f32>;
@group(0) @binding(6) var marks: texture_2d<f32>; // its alpha is where plants are

const STRENGTH = 0.5;    // of the shadow on the ground in full light
// How far behind the map something must be, in the units of the game, about a meter each. Little for the ground
// at the feet; but the dark side of a character is not exactly where the map has it.
const BIAS = 0.008;
const BIAS_CHAR = 0.02;  // for pixels that may lie on a character
const BIAS_AWAY = 0.25;  // for what faces away from the light
const BIAS_NEAR = 0.05;
const BIAS_FLAT = 0.06;  // soles are a little in the ground
const MAX_RISE = 0.06;   // of a slanted surface with each pixel of the map, in the units of the game
const BLUR = 3;          // in pixels of the map, to each side
const CONTACT_REACH = 0.26; // height along the light ray over which foot contact hardens
// Of a triangle to the light, as a cosine. Below that, the round surface does not face the light either.
const MIN_SLANT = -0.5;
// Of the area that getRoundNormal() looks at
const ROUND_RADIUS = 0.04;       // in the units of the game
const ROUND_STEPS = 3;           // to each side
const MAX_ROUND_SPACING = 0.016; // of its steps, in widths of the picture

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

// How much of the light does not come to a point at `place` in the pixels of the map: the average of the pixels
// around it, with those at the edge only in part, so that it changes smoothly. What is `side` times deeper than
// the map by more than `bias` is in the shadow, up to `reach`. `slope` is how much nearer to the light the surface itself
// gets with each pixel of the map.
fn findShadow(map: texture_2d<f32>, place: vec2f, depth: f32, side: f32, bias: f32, slope: vec2f, reach: f32) -> f32 {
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
            // A slanted surface is itself nearer to the light at the pixels to one side
            let itself = max(dot(slope, offset - share), 0.0);
            if (caster > 0.0 && behind > bias + itself) {
                sum += (1.0 - smoothstep(0.6 * reach, reach, behind)) * weight.x * weight.y;
            }
        }
    }
    return sum / (size * size);
}

// Tight 3x3 contact shadow right where boots/feet meet the ground (within CONTACT_REACH along the light ray).
fn findContactShadow(place: vec2f, depth: f32, bias: f32, slope: vec2f) -> f32 {
    let first = floor(place - 0.5);
    let share = place - 0.5 - first;
    var sum = 0.0;
    for (var y = -1; y <= 2; y++) {
        for (var x = -1; x <= 2; x++) {
            let offset = vec2f(f32(x), f32(y));
            let weight = clamp(vec2f(2.0) - abs(offset - share), vec2f(0.0), vec2f(1.0));
            let caster = textureLoad(farMap, vec2i(first + offset), 0).r;
            let behind = (depth - caster) * u.depthRange;
            let itself = max(dot(slope, offset - share), 0.0);
            if (caster > 0.0 && behind > bias + itself && behind < CONTACT_REACH) {
                let close = 1.0 - smoothstep(0.03, CONTACT_REACH, behind);
                sum += close * weight.x * weight.y;
            }
        }
    }
    return sum / 9.0;
}

// Whether a point is on a character, 0 to 1: it is not behind the far side of the characters right there. The blur
// alone does not tell, as it also sees the cheek beside a nose. The ground beside a sole is as deep as the sole, so what
// faces up has to be further inside the characters of the pixels next to it: `flatness` is how much it does, 0 to 1.
fn isOnCharacter(place: vec2f, depth: f32, slope: vec2f, flatness: f32, facing: f32) -> f32 {
    let center = floor(place);
    var result = 0.0;
    let groundContact = flatness * facing;
    let centerLimit = mix(BIAS_CHAR, 0.008, groundContact);
    let centerSpread = mix(BIAS_CHAR, 0.010, groundContact);
    for (var y = -1; y <= 1; y++) {
        for (var x = -1; x <= 1; x++) {
            let texel = center + vec2f(f32(x), f32(y));
            let far = textureLoad(farMap, vec2i(texel), 0).r;
            if (far > 0.0) {
                let itself = max(dot(slope, texel + 0.5 - place), 0.0);
                let isCenter = x == 0 && y == 0;
                let limit = select(mix(BIAS_CHAR, -BIAS_FLAT, flatness), centerLimit, isCenter);
                let spread = select(BIAS_CHAR, centerSpread, isCenter);
                result = max(result, 1.0 - smoothstep(limit, limit + spread, (depth - far) * u.depthRange - itself));
            }
        }
    }
    return result;
}

fn getPoint(pixel: vec2f, raw: f32) -> vec3f {
    let distance = u.projection.w / (u.projection.z - raw);
    let ndc = (pixel - u.rect.xy) / u.rect.zw * 2.0 - 1.0;
    return vec3f(ndc.x / u.projection.x, -ndc.y / u.projection.y, -1.0) * distance;
}

// The direction of the surface around a pixel. The models have few triangles, and the game lights them as if they
// were round, so this must not change at the edge of a triangle. It is that of the plane which fits the depth
// around the pixel best: the depth of a plane is linear in the picture. Where too little is there for a plane, it
// is `flatNormal`, the direction of the triangle.
fn getRoundNormal(pixel: vec2f, raw: f32, distance: f32, flatNormal: vec3f) -> vec3f {
    let reach = ROUND_RADIUS * u.projection.x * u.rect.z * 0.5 / distance;
    let spacing = clamp(round(reach / f32(ROUND_STEPS)), 1.0, max(MAX_ROUND_SPACING * u.rect.z, 1.0));
    let limit = vec2i(textureDimensions(depthTexture)) - 1;
    var sum = vec4f(0.0);     // weight, x, y, depth
    var squares = vec3f(0.0); // xx, xy, yy
    var products = vec2f(0.0);
    for (var y = -ROUND_STEPS; y <= ROUND_STEPS; y++) {
        for (var x = -ROUND_STEPS; x <= ROUND_STEPS; x++) {
            let offset = vec2f(f32(x), f32(y));
            let other = textureLoad(depthTexture, clamp(vec2i(pixel + offset * spacing), vec2i(0), limit), 0).r;
            let away = abs(u.projection.w / (u.projection.z - other) - distance);
            // Not what is in front of the surface or behind it
            let weight = max(1.0 - length(offset) / (f32(ROUND_STEPS) + 1.0), 0.0) *
                         (1.0 - smoothstep(ROUND_RADIUS, 2.0 * ROUND_RADIUS, away));
            let depth = other - raw;
            sum += weight * vec4f(1.0, offset, depth);
            squares += weight * vec3f(offset.x * offset.x, offset.x * offset.y, offset.y * offset.y);
            products += weight * offset * depth;
        }
    }
    let mean = sum.yzw / sum.x;
    let spread = squares / sum.x - vec3f(mean.x * mean.x, mean.x * mean.y, mean.y * mean.y);
    let joint = products / sum.x - mean.xy * mean.z;
    let determinant = spread.x * spread.z - spread.y * spread.y;
    if (determinant < 0.01) {
        return flatNormal;
    }
    let gradient = vec2f(spread.z * joint.x - spread.y * joint.y, spread.x * joint.y - spread.y * joint.x) /
                   (determinant * spacing);
    // How the point moves with each pixel, divided by its distance
    let ray = getPoint(pixel, raw) / distance;
    let further = gradient * distance / u.projection.w;
    let across = ray * further.x + vec3f(2.0 / (u.rect.z * u.projection.x), 0.0, 0.0);
    let down = ray * further.y - vec3f(0.0, 2.0 / (u.rect.w * u.projection.y), 0.0);
    let slope = cross(down, across);
    return slope / max(length(slope), 1e-20);
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    // Aurora's depth is 1 at the near plane and 0 at the far one. Where nothing is drawn it is 0.
    let raw = textureLoad(depthTexture, vec2i(position.xy), 0).r;
    let distance = u.projection.w / (u.projection.z - raw);
    let point = getPoint(position.xy, raw);
    let slope = cross(dpdy(point), dpdx(point)); // towards the camera
    let inMap = vec3f(dot(u.toShadowMap[0], vec4f(point, 1.0)), dot(u.toShadowMap[1], vec4f(point, 1.0)),
                      dot(u.toShadowMap[2], vec4f(point, 1.0)));
    let size = vec2f(textureDimensions(farMap));
    let plane = cross(dpdx(vec3f(inMap.xy * size, inMap.z * u.depthRange)),
                      dpdy(vec3f(inMap.xy * size, inMap.z * u.depthRange)));
    if (raw <= 0.0) {
        return vec4f(0.0);
    }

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

    // Plants are flat and face the camera, so they get the shadows of the ground
    let isPlant = u.casterCount.z != 0u && textureLoad(marks, vec2i(position.xy), 0).a > 0.5;
    let normal = select(slope / max(length(slope), 1e-20), u.up.xyz, isPlant);
    let slant = dot(normal, u.toLight);
    let facing = smoothstep(0.05, 0.32, slant);
    let upDot = dot(normal, u.up.xyz);
    let groundFlatness = smoothstep(0.7, 0.9, upDot);
    let flatness = smoothstep(0.82, 0.95, upDot);
    let place = inMap.xy * size;
    // How much nearer to the light the surface gets with each pixel of the map
    let rise = plane.xy * select(-1.0, 1.0, plane.z >= 0.0) /
               max(max(abs(plane.z), length(plane.xy) / MAX_RISE), 1e-20);
    // What is behind all characters is the ground, or a wall
    let bias = mix(BIAS_AWAY, BIAS, facing);
    var ground = findShadow(farMap, place, inMap.z, 1.0, bias, rise, reach);
    var contact = 0.0;
    if (flatness > 0.0 && facing > 0.0) {
        contact = findContactShadow(place, inMap.z, mix(bias, 0.008, flatness * facing), rise) * flatness;
    }
    if (ground > 0.0 || contact > 0.0) {
        let onChar = isOnCharacter(place, inMap.z, rise, groundFlatness, facing);
        ground *= 1.0 - onChar;
        contact *= 1.0 - onChar;
    }
    // Contact hardening: tight crisp shadow right where boots touch the ground, softening smoothly further away
    ground = max(ground, contact);
    // On the characters only the light is missing that shines on them from there. The game has already left it out
    // where they face away from it. The other map is mirrored.
    var own = 0.0;
    if (ground < 1.0 && slant > MIN_SLANT) {
        own = findShadow(nearMap, vec2f(place.x, size.y - place.y), 1.0 - inMap.z, -1.0, BIAS_NEAR,
                         vec2f(rise.x, -rise.y), reach);
    }
    if (own > 0.0) {
        // The part of all light at this point that comes from there
        var rounded = normal;
        if (!isPlant) {
            rounded = getRoundNormal(position.xy, raw, distance, normal);
        }
        let received = max(dot(rounded, u.toLight), 0.0) * lightShare;
        own *= received / max(1.0 - lightShare + received, 1e-6);
    }
    // Tight contact occlusion right under the soles grounds characters on both sunlit ground and reflective metal
    let groundDark = mix(STRENGTH * opacity, min(STRENGTH * opacity * 1.35 + 0.16 * max(opacity, lightShare * 0.5), 0.72), contact);
    var shadow = mix(own, groundDark, ground);
    if (u.casterCount.y != 0u && shadow > 0.0) {
        // The scenery has taken its part of the light already, leaving only subtle ambient contact occlusion at the soles
        let scenery = findSceneryShadow(nearScenery, farScenery, u.scenery, point, clamp(slant, 0.0, 1.0));
        shadow *= 1.0 - scenery * (1.0 - 0.25 * contact);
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
    std::array<wgpu::BindGroupEntry, 7> entries;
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
    entries[6].binding = 6;
    entries[6].textureView = frame.marks != nullptr ? frame.marks : frame.nearMap;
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
    if (!host::beginShadowMap("Shadow map: characters")) {
        return false;
    }
    s_scene = std::move(scene);
    return true;
}

bool beginNear() {
    GXFlush();
    return gfx::resolve_pass({.color = false, .depth = true}, s_farMap) && s_farMap.depth != nullptr &&
           host::beginShadowMap("Shadow map: characters");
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
    std::memcpy(uniforms.up, view.up, sizeof(view.up));
    uniforms.hasMarks = s_scene.color != nullptr;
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
    frame.marks = s_scene.color;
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
