// See metal_reflections.hpp.
//
// Metal has little color of its own: it gets darker here, and shows what is behind it in the picture instead. For each
// pixel a ray goes on from the surface until it is behind something in the depth buffer.
//
// That costs a lot, and the result is blurry. So an encoder task does it for one pixel of each square of 2x2, and the draw
// takes it from the squares around that are on the same surface.
//
// Models are round, so most of what they reflect is not in the picture. They have a small cube map of the scenery around
// them instead. They keep their colors: gold gets brighter and darker with what it reflects, black gets it on top.

#include "metal_reflections.hpp"
#include "overlay_pipeline.hpp"
#include "../../../include/monado/config.hpp"

#include <dolphin/gx.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace monado {
namespace metal_reflections {
namespace {

namespace gfx = aurora::gfx;

struct Uniforms {
    host::ViewUniforms view;
    float strength;
    float unused[3];
    float toWorld[3][4];
};

struct Frame {
    gfx::ResolvedTargets scene;
    gfx::Range uniforms;
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;
gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;
gfx::EncoderTaskId s_squareTask = gfx::InvalidEncoderTask;

// Only for the render thread, until shutdown
wgpu::RenderPipeline s_pipeline;
uint64_t s_layoutKey = 0;
wgpu::Sampler s_sampler;
struct {
    wgpu::RenderPipeline pipeline;
    uint32_t width = 0, height = 0;
    wgpu::TextureView view;
} s_squares;

// The surroundings of models. The game decides what is drawn, the render thread has the cube
struct Side {
    gfx::ResolvedTargets picture;
    uint32_t layer;
    float share; // of the new picture, the rest stays of the old one
};
// Up to 6 sides in a frame when a place is new, and the render thread is at most two frames behind.
std::array<Side, 32> s_sides;
uint32_t s_nextSide = 0;
struct {
    float toWorld[3][4] = {};
    bool isShown = false;
    uint8_t facesMask = 0; // bitmask of cube faces succeeded since the place was new
    uint32_t layer = 0;
} s_around;
constexpr uint8_t kAllFaces = (1u << 6) - 1;
gfx::EncoderTaskId s_sideTask = gfx::InvalidEncoderTask;
gfx::DrawTypeId s_modelDrawType = gfx::InvalidDrawType;
struct {
    wgpu::RenderPipeline pipeline;
    wgpu::Sampler sampler;
    std::array<wgpu::TextureView, 6> layers;
    wgpu::TextureView view;
} s_cube;
wgpu::RenderPipeline s_modelPipeline;
uint64_t s_modelLayoutKey = 0;
constexpr uint32_t SIDE_SIZE = 256; // as drawn
constexpr uint32_t CUBE_SIZE = 64;  // which makes it blurry
constexpr wgpu::TextureFormat CUBE_FORMAT = wgpu::TextureFormat::RGBA16Float;

constexpr uint32_t SQUARE = 2; // in the shader too
constexpr wgpu::TextureFormat SQUARE_FORMAT = wgpu::TextureFormat::RGBA16Float;

constexpr const char* kShader = R"(
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    strength: f32,
    toWorld: array<vec4f, 3>,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;
@group(0) @binding(2) var colorTexture: texture_2d<f32>;
@group(0) @binding(3) var normals: texture_2d<f32>; // and what the surface is
@group(0) @binding(4) var smoothly: sampler;
@group(0) @binding(5) var squares: texture_2d<f32>; // what is reflected times how much, and how much
@group(0) @binding(6) var around: texture_cube<f32>;

const SQUARE = 2;
const STEPS = 32;
const FARTHEST = 90.0; // meters

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

fn clampPixel(pixel: vec2f) -> vec2i {
    return vec2i(clamp(pixel, u.rect.xy, u.rect.xy + u.rect.zw - 1.0));
}

// Aurora's depth is 1 at the near plane and 0 at the far one. Where nothing is drawn it is 0.
fn getDistance(pixel: vec2i) -> f32 {
    let depth = textureLoad(depthTexture, pixel, 0).r;
    return select(1e6, u.projection.w / (u.projection.z - depth), depth > 0.0);
}

fn getPosition(pixel: vec2i) -> vec3f {
    let ndc = (vec2f(pixel) + 0.5 - u.rect.xy) / u.rect.zw * 2.0 - 1.0;
    return vec3f(ndc.x / u.projection.x, -ndc.y / u.projection.y, -1.0) * getDistance(pixel);
}

fn toPixel(point: vec3f) -> vec2f {
    let ndc = vec2f(point.x * u.projection.x, -point.y * u.projection.y) / max(-point.z, 0.01);
    return (ndc * 0.5 + 0.5) * u.rect.zw + u.rect.xy;
}

fn getSlope(center: vec3f, pixel: vec2i, step: vec2i) -> vec3f {
    let after = getPosition(clampPixel(vec2f(pixel + step))) - center;
    let before = center - getPosition(clampPixel(vec2f(pixel - step)));
    return select(after, before, abs(before.z) < abs(after.z));
}

fn getStep(i: f32) -> f32 {
    let share = i / f32(STEPS);
    return 0.04 + FARTHEST * share * share * share;
}

fn refineHit(start: vec3f, way: vec3f, lowIn: f32, highIn: f32) -> f32 {
    var low = lowIn;
    var high = highIn;
    for (var k = 0; k < 5; k++) {
        let middle = 0.5 * (low + high);
        let there = start + way * middle;
        if (-there.z > getDistance(clampPixel(toPixel(there)))) {
            high = middle;
        } else {
            low = middle;
        }
    }
    return high;
}

fn colorPeak(c: vec3f) -> f32 {
    return max(c.r, max(c.g, c.b));
}

// Brushed metal smears what it reflects, mostly along the way to the eye.
fn readBlurred(center: vec2f, radius: f32) -> vec3f {
    let size = vec2f(textureDimensions(colorTexture));
    var sum = vec3f(0.0);
    var weights = 0.0;
    for (var y = -4; y <= 4; y++) {
        for (var x = -2; x <= 2; x++) {
            let weight = exp(-0.14 * f32(y * y) - 0.4 * f32(x * x));
            // Every other row is moved by half a step, so that no stripes show between them
            let offset = vec2f((f32(x) + 0.5 * f32(y & 1)) * 0.25, f32(y) / 4.0) * radius;
            let place = clamp(center + offset, u.rect.xy + 1.0, u.rect.xy + u.rect.zw - 1.0);
            sum += textureSampleLevel(colorTexture, smoothly, place / size, 0.0).rgb * weight;
            weights += weight;
        }
    }
    return sum / weights;
}

// The pixel that a square has its reflection from
fn getSquarePixel(square: vec2i) -> vec2i {
    return min(square * SQUARE + SQUARE / 2, vec2i(textureDimensions(depthTexture)) - 1);
}

// The normals of models are half as long, which is their mark. Where they are of gold it is two thirds
fn isMetal(surface: vec4f) -> bool {
    return surface.a > 0.5 && surface.a < 0.8 && length(surface.xyz * 2.0 - 1.0) > 0.75;
}

fn isModel(surface: vec4f) -> bool {
    return surface.a > 0.5 && surface.a < 0.8 && length(surface.xyz * 2.0 - 1.0) <= 0.75;
}

fn lookAround(way: vec3f) -> vec3f {
    return textureSampleLevel(around, smoothly, way, 0.0).rgb;
}

@fragment fn applyModel(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = vec2i(position.xy);
    let surface = textureLoad(normals, pixel, 0);
    if (!isModel(surface)) {
        discard;
    }
    let point = getPosition(pixel);
    let strength = u.strength * (1.0 - smoothstep(60.0, 120.0, -point.z));
    let normal = normalize(surface.xyz * 2.0 - 1.0);
    let toCamera = normalize(-point);
    let facing = clamp(dot(normal, toCamera), 0.0, 1.0);
    let way = reflect(-toCamera, normal);
    let world = vec3f(dot(u.toWorld[0].xyz, way), dot(u.toWorld[1].xyz, way), dot(u.toWorld[2].xyz, way));
    let seen = lookAround(world);
    var average = vec3f(0.0);
    for (var i = 0; i < 8; i++) {
        average += lookAround(vec3f(f32(i & 1), f32((i >> 1u) & 1), f32(i >> 2u)) * 2.0 - 1.0) / 8.0;
    }
    let luma = vec3f(0.3, 0.6, 0.1);
    let usual = max(dot(average, luma), 0.03);

    let color = textureLoad(colorTexture, pixel, 0).rgb;
    let most = max(color.r, max(color.g, color.b));
    // What glows is no metal
    let hue = (most - min(color.r, min(color.g, color.b))) / max(most, 0.02);
    let metal = 1.0 - smoothstep(0.75, 0.9, hue) * smoothstep(0.2, 0.4, most);
    let isBright = smoothstep(0.10, 0.35, most);
    // At night the brightest is still dark, so it must not count as bright
    // On average this is about 1, so the color of the metal stays. Dark surroundings hardly count, they look like dirt
    let change = clamp(pow(mix(vec3f(dot(seen, luma)), seen, 0.35) / max(usual, 0.18), vec3f(1.3)), vec3f(0.92), vec3f(2.2));
    let amount = min(0.5 * strength * metal, 1.0);
    let shiny = color * mix(vec3f(1.0), change, amount);
    // At night the light is blue, and gold would look like silver. Where it is dark it stays blue like all around it
    let isGold = smoothstep(0.52, 0.64, length(surface.xyz * 2.0 - 1.0));
    let isNight = 1.0 - smoothstep(0.12, 0.22, usual);
    let light = dot(shiny, luma);
    let golden = light / (1.0 + 0.45 * light) * vec3f(1.42, 1.0, 0.42);
    let gold = min(mix(shiny, golden, 0.85 * min(strength, 1.0) * metal * isGold * isNight * smoothstep(0.05, 0.28, light)), vec3f(1.0));
    // By day it would be too bright. All of the color gets darker, so that it stays the same
    let tooBright = smoothstep(0.35, 1.0, max(gold.r, max(gold.g, gold.b)));
    let bright = gold * (1.0 - 0.17 * tooBright * min(strength, 1.0) * metal * isGold * (1.0 - isNight));
    let edge = 1.0 - facing;
    // Like polished black stone: only the brightest of the surroundings, but much of that. Or all of it would turn gray
    let brightest = smoothstep(1.1, 2.0, dot(seen, luma) / usual);
    let share = brightest * (0.55 + 0.6 * edge * edge) + 0.35 * edge * edge * edge * edge;
    let dark = color * (1.0 - 0.12 * min(strength * metal, 1.0)) + seen * (0.6 * strength * metal * share);
    return vec4f(mix(dark, bright, isBright), 1.0);
}

@fragment fn reflectSquare(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = getSquarePixel(vec2i(position.xy));
    if (any(vec2f(pixel) < u.rect.xy) || any(vec2f(pixel) >= u.rect.xy + u.rect.zw)) {
        return vec4f(0.0);
    }
    let surface = textureLoad(normals, pixel, 0);
    if (!isMetal(surface) || textureLoad(depthTexture, pixel, 0).r <= 0.0) {
        return vec4f(0.0);
    }
    let point = getPosition(pixel);
    // Mountains far away count as metal too, and must not glow
    let nearness = 1.0 - smoothstep(60.0, 120.0, -point.z);
    if (nearness <= 0.0) {
        return vec4f(0.0);
    }
    let slope = cross(getSlope(point, pixel, vec2i(1, 0)), getSlope(point, pixel, vec2i(0, 1)));
    var plane = slope / max(length(slope), 1e-20);
    plane = select(plane, -plane, dot(plane, point) > 0.0);
    let normal = normalize(plane + 0.15 * normalize(surface.xyz * 2.0 - 1.0));
    let toCamera = normalize(-point);
    let facing = clamp(dot(normal, toCamera), 0.0, 1.0);
    let way = reflect(-toCamera, normal);

    let start = point + plane * (0.01 + 0.002 * -point.z);
    var before = 0.0;
    var isInPicture = true;
    var hit = false;
    var hitConfidence = 1.0;
    var last = vec2f(pixel) + 0.5;
    var lastWay = 0.0;
    var lastRayZ = start.z;
    for (var i = 1; i <= STEPS; i++) {
        let at = getStep(f32(i));
        let ray = start + way * at;
        if (ray.z > -0.1) {
            isInPicture = false;
            break;
        }
        let place = toPixel(ray);
        if (any(place < u.rect.xy) || any(place >= u.rect.xy + u.rect.zw)) {
            // Check halfway to the border with the same bisection refinement so coarse steps don't skip near-edge geometry
            let midAt = 0.5 * (before + at);
            let midRay = start + way * midAt;
            let midPlace = toPixel(midRay);
            if (midRay.z <= -0.1 && all(midPlace >= u.rect.xy) && all(midPlace < u.rect.xy + u.rect.zw)) {
                let midBehind = -midRay.z - getDistance(clampPixel(midPlace));
                let midMaxThick = 0.45 + 1.6 * (midAt - before);
                if (midBehind > 0.0 && midBehind < midMaxThick) {
                    let refined = refineHit(start, way, before, midAt);
                    let hitPos = start + way * refined;
                    let hitPlace = toPixel(hitPos);
                    let refinedBehind = -hitPos.z - getDistance(clampPixel(hitPlace));
                    if (refinedBehind < midMaxThick * 1.1) {
                        last = hitPlace;
                        lastWay = refined;
                        lastRayZ = hitPos.z;
                        hit = true;
                        hitConfidence = 1.0 - smoothstep(0.32 + 0.9 * (midAt - before), midMaxThick * 1.1, max(refinedBehind, 0.0));
                        break;
                    }
                }
            }
            isInPicture = false;
            break;
        }
        last = place;
        lastWay = at;
        lastRayZ = ray.z;
        let behind = -ray.z - getDistance(clampPixel(place));
        let maxThick = 0.45 + 1.6 * (at - before);
        if (behind > 0.0 && behind < maxThick) {
            let refined = refineHit(start, way, before, at);
            let hitPos = start + way * refined;
            let hitPlace = toPixel(hitPos);
            let refinedBehind = -hitPos.z - getDistance(clampPixel(hitPlace));
            // Only accept the hit if refined thickness is plausible; otherwise let the ray continue past thin foreground objects
            if (refinedBehind < maxThick * 1.1) {
                last = hitPlace;
                lastWay = refined;
                lastRayZ = hitPos.z;
                hit = true;
                hitConfidence = 1.0 - smoothstep(0.32 + 0.9 * (at - before), maxThick * 1.1, max(refinedBehind, 0.0));
                break;
            }
        }
        before = at;
    }
    // If the ray never hit geometry, reject foreground disocclusion ghosting (e.g. rays passing behind characters)
    if (!hit && isInPicture) {
        let endDist = getDistance(clampPixel(last));
        if (endDist < -lastRayZ * 0.85) {
            hitConfidence = 0.0;
        }
    }
    // What is outside of the picture is not known. The surface stays as it is there, and fades towards that
    let border = min(last - u.rect.xy, u.rect.xy + u.rect.zw - last) / u.rect.zw;
    let edgeFade = smoothstep(0.0, 0.16, border.x) * smoothstep(0.0, 0.16, border.y);
    let known = select(0.0, edgeFade * hitConfidence, isInPicture) *
                (1.0 - smoothstep(-0.15, 0.35, way.z));
    let edge = 1.0 - facing;
    let share = clamp(0.85 * u.strength * nearness * known * (0.3 + 0.7 * edge * edge * edge), 0.0, 0.9);
    if (share <= 0.0) {
        return vec4f(0.0);
    }
    // Average the 2x2 square peak albedo so roughness blur doesn't flicker with single-pixel texture noise
    let basePix = vec2i(position.xy) * SQUARE;
    var sqPeak = 0.0;
    for (var sy = 0; sy < 2; sy++) {
        for (var sx = 0; sx < 2; sx++) {
            sqPeak += colorPeak(textureLoad(colorTexture, clampPixel(vec2f(basePix + vec2i(sx, sy))), 0).rgb);
        }
    }
    let roughness = 1.0 - smoothstep(0.06, 0.35, 0.25 * sqPeak);
    let blur = u.rect.w * (0.010 + 0.016 * roughness + 0.11 * clamp(lastWay / (lastWay - point.z), 0.0, 1.0));
    return vec4f(readBlurred(last, blur) * share, share);
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = vec2i(position.xy);
    if (!isMetal(textureLoad(normals, pixel, 0))) {
        return vec4f(0.0);
    }
    let distance = getDistance(pixel);
    let place = (vec2f(pixel) - f32(SQUARE / 2)) / f32(SQUARE);
    let first = floor(place);
    let part = place - first;
    let limits = vec2i(textureDimensions(squares)) - 1;
    var sum = vec4f(0.0);
    var weights = 0.0;
    for (var i = 0; i < 4; i++) {
        let corner = vec2i(i & 1, i >> 1u);
        let square = clamp(vec2i(first) + corner, vec2i(0), limits);
        let source = getSquarePixel(square);
        if (!isMetal(textureLoad(normals, source, 0))) {
            continue;
        }
        let near = select(1.0 - part, part, corner == vec2i(1));
        let gap = abs(getDistance(source) - distance) / distance;
        let weight = near.x * near.y * (1.0 - smoothstep(0.02, 0.06, gap)) + 1e-5;
        sum += textureLoad(squares, square, 0) * weight;
        weights += weight;
    }
    if (weights <= 0.0) {
        return vec4f(0.0);
    }
    let reflected = sum / weights;
    let color = textureLoad(colorTexture, pixel, 0).rgb;
    let most = colorPeak(color);
    // Sample same-surface metal neighborhood clamped strictly to the active viewport (safe in split-screen),
    // with resolution-scaled step size and surface checks so adjacent characters/sky never create a matte rim.
    let tapStep = max(i32(round(u.rect.w / 720.0)), 1);
    let offsets = array<vec2i, 4>(vec2i(-tapStep, 0), vec2i(tapStep, 0), vec2i(0, -tapStep), vec2i(0, tapStep));
    var taps = array<f32, 4>(most, most, most, most);
    var tapSum = 0.0;
    var tapCount = 0.0;
    for (var t = 0; t < 4; t++) {
        let tp = clampPixel(vec2f(pixel + offsets[t]));
        let sameSurface = isMetal(textureLoad(normals, tp, 0)) &&
                          abs(getDistance(tp) - distance) / distance < 0.04;
        if (sameSurface) {
            let v = colorPeak(textureLoad(colorTexture, tp, 0).rgb);
            taps[t] = v;
            tapSum += v;
            tapCount += 1.0;
        }
    }
    let neighborAvg = select(most, tapSum / tapCount, tapCount > 0.0);
    let localContrast = abs(taps[0] - taps[1]) + abs(taps[2] - taps[3]);

    // Preserve rich reflections on dark clean metal plates (e.g. Central Factory bronze), while making
    // recessed panel grooves/seams and high-contrast weathered grime matte.
    let plateTone = 0.52 + 0.48 * smoothstep(0.03, 0.28, most);
    let recess = clamp((neighborAvg - most) / max(neighborAvg, 0.04), 0.0, 1.0);
    let grooveMask = 1.0 - 0.85 * smoothstep(0.08, 0.35, recess);
    let grimeMask = 1.0 - 0.35 * smoothstep(0.15, 0.50, localContrast / max(neighborAvg, 0.06));
    let surfaceMetal = clamp(plateTone * grooveMask * grimeMask, 0.06, 1.0);

    let tint = mix(vec3f(1.0), color / max(most, 0.02), 0.38);
    let refStrength = (0.78 + 0.28 * min(most, 0.6)) * surfaceMetal;
    return vec4f(reflected.rgb * tint * refStrength, 0.66 * reflected.a * surfaceMetal);
}
)";

// Makes a side smaller, for the cube
constexpr const char* kSideShader = R"(
@group(0) @binding(0) var picture: texture_2d<f32>;
@group(0) @binding(1) var smoothly: sampler;

const SIZE = 64.0;

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

@fragment fn shrink(@builtin(position) position: vec4f) -> @location(0) vec4f {
    var sum = vec3f(0.0);
    for (var i = 0; i < 16; i++) {
        // Wider than a pixel of the cube, against its corners
        let offset = (vec2f(f32(i & 3), f32(i >> 2u)) - 1.5) * 0.5;
        let place = (position.xy + offset) / SIZE;
        sum += textureSampleLevel(picture, smoothly, vec2f(1.0 - place.x, place.y), 0.0).rgb; // cube maps are mirrored
    }
    return vec4f(sum / 16.0, 1.0);
}
)";

void createCube(const wgpu::Device& device) {
    const wgpu::ShaderModule shader = host::createShader(device, kSideShader);
    wgpu::BlendState blend;
    blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::Constant, wgpu::BlendFactor::OneMinusConstant};
    blend.alpha = blend.color;
    wgpu::ColorTargetState target;
    target.format = CUBE_FORMAT;
    target.blend = &blend;
    wgpu::FragmentState fragment;
    fragment.module = shader;
    fragment.entryPoint = "shrink";
    fragment.targetCount = 1;
    fragment.targets = &target;
    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.label = "Surroundings";
    pipeline.vertex.module = shader;
    pipeline.vertex.entryPoint = "vs";
    pipeline.fragment = &fragment;
    s_cube.pipeline = device.CreateRenderPipeline(&pipeline);

    wgpu::SamplerDescriptor sampler;
    sampler.magFilter = wgpu::FilterMode::Linear;
    sampler.minFilter = wgpu::FilterMode::Linear;
    s_cube.sampler = device.CreateSampler(&sampler);

    wgpu::TextureDescriptor descriptor;
    descriptor.label = "Surroundings";
    descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    descriptor.size = {CUBE_SIZE, CUBE_SIZE, 6};
    descriptor.format = CUBE_FORMAT;
    const wgpu::Texture texture = device.CreateTexture(&descriptor);
    wgpu::TextureViewDescriptor view;
    view.dimension = wgpu::TextureViewDimension::Cube;
    view.arrayLayerCount = 6;
    s_cube.view = texture.CreateView(&view);
    view.dimension = wgpu::TextureViewDimension::e2D;
    view.arrayLayerCount = 1;
    for (uint32_t i = 0; i < s_cube.layers.size(); i++) {
        view.baseArrayLayer = i;
        s_cube.layers[i] = texture.CreateView(&view);
    }
}

void keepSide(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload, size_t,
              void*) {
    const Side& side = s_sides[*static_cast<const uint32_t*>(payload)];
    if (s_cube.pipeline == nullptr) {
        createCube(context.device);
    }
    std::array<wgpu::BindGroupEntry, 2> entries;
    entries[0].binding = 0;
    entries[0].textureView = side.picture.color;
    entries[1].binding = 1;
    entries[1].sampler = s_cube.sampler;
    wgpu::BindGroupDescriptor group;
    group.layout = s_cube.pipeline.GetBindGroupLayout(0);
    group.entryCount = entries.size();
    group.entries = entries.data();

    wgpu::RenderPassColorAttachment attachment;
    attachment.view = s_cube.layers[side.layer];
    attachment.loadOp = wgpu::LoadOp::Load;
    attachment.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor descriptor;
    descriptor.label = "Surroundings";
    descriptor.timestampWrites = gfx::time_pass("Surroundings of metal models, kept");
    descriptor.colorAttachmentCount = 1;
    descriptor.colorAttachments = &attachment;
    const wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
    pass.SetPipeline(s_cube.pipeline);
    const wgpu::Color share = {side.share, side.share, side.share, side.share};
    pass.SetBlendConstant(&share);
    pass.SetBindGroup(0, context.device.CreateBindGroup(&group));
    pass.Draw(3);
    pass.End();
}

void drawModels(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
                void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    if (s_cube.view == nullptr || !host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    if (s_modelPipeline == nullptr || s_modelLayoutKey != context.layout.key) {
        s_modelPipeline = host::createOverlayPipeline(context, "Reflections on models", kShader, "applyModel");
        s_modelLayoutKey = context.layout.key;
    }
    std::array<wgpu::BindGroupEntry, 6> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.scene.depth;
    entries[2].binding = 2;
    entries[2].textureView = frame.scene.color;
    entries[3].binding = 3;
    entries[3].textureView = frame.scene.normal;
    entries[4].binding = 4;
    entries[4].sampler = s_cube.sampler;
    entries[5].binding = 6;
    entries[5].textureView = s_cube.view;
    wgpu::BindGroupDescriptor group;
    group.layout = s_modelPipeline.GetBindGroupLayout(0);
    group.entryCount = entries.size();
    group.entries = entries.data();
    pass.SetPipeline(s_modelPipeline);
    pass.SetBindGroup(0, context.device.CreateBindGroup(&group));
    pass.Draw(3);
}

// Without `squares` for the task that draws them.
wgpu::BindGroup createBindGroup(const wgpu::Device& device, const wgpu::RenderPipeline& pipeline,
                                const wgpu::Buffer& uniformBuffer, const Frame& frame, bool withSquares) {
    std::array<wgpu::BindGroupEntry, 5> entries;
    entries[0].binding = 0;
    entries[0].buffer = uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.scene.depth;
    entries[2].binding = 2;
    entries[2].textureView = frame.scene.color;
    entries[3].binding = 3;
    entries[3].textureView = frame.scene.normal;
    if (withSquares) {
        entries[4].binding = 5;
        entries[4].textureView = s_squares.view;
    } else {
        entries[4].binding = 4;
        entries[4].sampler = s_sampler;
    }
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = pipeline.GetBindGroupLayout(0);
    descriptor.entryCount = entries.size();
    descriptor.entries = entries.data();
    return device.CreateBindGroup(&descriptor);
}

void reflectSquares(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload,
                    size_t, void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    if (s_squares.pipeline == nullptr) {
        s_squares.pipeline = host::createStepPipeline(context.device, "Metal reflections",
                                                      host::createShader(context.device, kShader), "reflectSquare",
                                                      SQUARE_FORMAT);
        wgpu::SamplerDescriptor sampler;
        sampler.magFilter = wgpu::FilterMode::Linear;
        sampler.minFilter = wgpu::FilterMode::Linear;
        s_sampler = context.device.CreateSampler(&sampler);
    }
    const uint32_t width = (frame.scene.width + SQUARE - 1) / SQUARE;
    const uint32_t height = (frame.scene.height + SQUARE - 1) / SQUARE;
    if (s_squares.width != width || s_squares.height != height) {
        wgpu::TextureDescriptor texture;
        texture.label = "Metal reflections";
        texture.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        texture.size = {width, height, 1};
        texture.format = SQUARE_FORMAT;
        s_squares.view = context.device.CreateTexture(&texture).CreateView();
        s_squares.width = width;
        s_squares.height = height;
    }
    host::drawStep(encoder, "Metal reflections", s_squares.pipeline,
                   createBindGroup(context.device, s_squares.pipeline, context.uniformBuffer, frame, false),
                   s_squares.view);
}

void drawReflections(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
                     void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    if (s_squares.view == nullptr || !host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Metal reflections", kShader, "apply");
        s_layoutKey = context.layout.key;
    }
    pass.SetPipeline(s_pipeline);
    pass.SetBindGroup(0, createBindGroup(context.device, s_pipeline, context.uniformBuffer, frame, true));
    pass.Draw(3);
}

} // namespace

void start() {
    gfx::DrawTypeDescriptor draw;
    draw.label = "Metal reflections";
    draw.draw = &drawReflections;
    s_drawType = gfx::register_draw_type(draw);
    gfx::EncoderTaskDescriptor task;
    task.label = "Metal reflections";
    task.callback = &reflectSquares;
    s_squareTask = gfx::register_encoder_task_type(task);
    draw.label = "Reflections on models";
    draw.draw = &drawModels;
    s_modelDrawType = gfx::register_draw_type(draw);
    task.label = "Surroundings";
    task.callback = &keepSide;
    s_sideTask = gfx::register_encoder_task_type(task);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    gfx::unregister_encoder_task_type(s_squareTask);
    gfx::unregister_draw_type(s_modelDrawType);
    gfx::unregister_encoder_task_type(s_sideTask);
    s_sides = {};
    s_cube = {};
    s_around = {};
    s_modelPipeline = nullptr;
    s_frames = {};
    s_pipeline = nullptr;
    s_sampler = nullptr;
    s_squares = {};
}

bool beginSurroundings(int side, bool isNew) {
    if (isNew) {
        s_around.facesMask = 0;
    }
    if (side < 0 || static_cast<size_t>(side) >= s_cube.layers.size() || !gfx::create_pass(SIDE_SIZE, SIDE_SIZE)) {
        return false;
    }
    gfx::name_pass("Surroundings of metal models");
    s_around.layer = static_cast<uint32_t>(side);
    GXSetViewport(0.0f, 0.0f, static_cast<float>(SIDE_SIZE), static_cast<float>(SIDE_SIZE), 0.0f, 1.0f);
    return true;
}

bool endSurroundings() {
    const uint32_t index = s_nextSide++ % s_sides.size();
    Side& side = s_sides[index];
    if (!gfx::resolve_pass({.color = true}, side.picture) || side.picture.color == nullptr) {
        return false;
    }
    const uint8_t faceBit = static_cast<uint8_t>(1u << s_around.layer);
    side.layer = s_around.layer;
    side.share = (s_around.facesMask & faceBit) == 0 ? 1.0f : 0.5f;
    if (!gfx::push_encoder_task(s_sideTask, &index, sizeof(index))) {
        return false;
    }
    s_around.facesMask |= faceBit;
    return true;
}

void showSurroundings(const float (*toWorld)[3]) {
    s_around.isShown = toWorld != nullptr;
    for (int row = 0; toWorld != nullptr && row < 3; row++) {
        std::copy_n(toWorld[row], 3, s_around.toWorld[row]);
    }
}

bool hasSurroundings() { return s_around.isShown && s_around.facesMask == kAllFaces; }

void draw(const host::NormalizedView& picture, const gfx::ResolvedTargets& scene, bool withScenery) {
    if (scene.color == nullptr || scene.depth == nullptr || scene.normal == nullptr) {
        return;
    }
    Uniforms uniforms = {};
    uniforms.view = host::toUniforms(picture, scene.width, scene.height);
    uniforms.strength = 0.0126f * static_cast<float>(config::getMetalShine());
    std::memcpy(uniforms.toWorld, s_around.toWorld, sizeof(uniforms.toWorld));
    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.scene = scene;
    frame.view = picture;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    if (frame.uniforms.size == 0) {
        return;
    }
    if (hasSurroundings()) {
        gfx::push_custom_draw(s_modelDrawType, &index, sizeof(index));
    }
    if (withScenery && gfx::push_encoder_task(s_squareTask, &index, sizeof(index))) {
        gfx::push_custom_draw(s_drawType, &index, sizeof(index));
    }
}

} // namespace metal_reflections
} // namespace monado
