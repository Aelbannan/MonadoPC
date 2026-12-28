// See water.hpp.

#include "water.hpp"
#include "overlay_pipeline.hpp"

#include <aurora/gfx.hpp>
#include <dolphin/gx.h>
#include <dolphin/gx/GXAurora.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace monado {
namespace water {
namespace {

namespace gfx = aurora::gfx;

// One of the many waves that run with the wind, for the shader. They are the same for all pixels of a picture.
struct Wave {
    float number[2]; // 2 pi / length, along its way
    float phase;     // at the middle of the world
    float share;     // of the height of all
    float slope[2];  // along its way
    float push[2];   // of the smaller waves, along its way
};
constexpr int SEA_WAVES = 26;
constexpr int SWELL_WAVES = 7;

// The uniforms of the shader
struct Uniforms {
    host::ViewUniforms view;
    float toView[3][4];
    float eye[3];
    float time;
    float light[3];
    float fogStart;
    float shallow[3];
    float fogEnd;
    float deep[3];
    uint32_t fogType;
    float fogColor[3];
    float murk;
    float pictureSize[2];
    float skyTint;
    float glints;
    float toSun[3];
    float swell;
    float sunLight[3];
    float level;
    float toMirror[3][4];
    float heightScale; // 0 without a mirrored picture
    uint32_t rippleCount;
    uint32_t swimmerCount;
    float hasSurface; // 1 or 0
    float skyColor[3];
    float dabs;
    float surfRate;
    float surfReach;
    float rain;
    float unused;
    float ripples[WATER_RIPPLES][4];
    float swimmers[WATER_SWIMMERS][4];
    Wave sea[SEA_WAVES];
    Wave swells[SWELL_WAVES];
};

struct Frame {
    wgpu::TextureView color, depth;
    wgpu::TextureView mirrorColor, mirrorDepth; // the same as the others without a mirrored picture
    wgpu::TextureView surface; // of the water of the game itself, the same as color without one
    gfx::Range uniforms, points;
    uint32_t count;
    host::NormalizedView view;
};

// A ring. The render thread is at most two frames behind, and few scenes are drawn in each.
std::array<Frame, 16> s_frames;
uint32_t s_nextFrame = 0;

// Between beginMirror() and the next draw()
gfx::ResolvedTargets s_mirrorPicture;
WaterMirror s_mirror;

// Between beginOriginal() and the next draw()
gfx::ResolvedTargets s_originalPicture;

gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;

// Only for the render thread, until shutdown
wgpu::RenderPipeline s_pipeline;
wgpu::Sampler s_sampler;
wgpu::TextureView s_slopes; // see getSlope
uint64_t s_layoutKey = 0;

constexpr const char* kShader = R"(
struct Wave { // see above
    number: vec2f,
    phase: f32,
    share: f32,
    slope: vec2f,
    push: vec2f,
}
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    toView: array<vec4f, 3>,
    eye: vec3f,
    time: f32,
    light: vec3f,
    fogStart: f32,
    shallow: vec3f,
    fogEnd: f32,
    deep: vec3f,
    fogType: u32,
    fogColor: vec3f,
    murk: f32,
    pictureSize: vec2f,
    skyTint: f32,
    glints: f32,
    toSun: vec3f,
    swell: f32,
    sunLight: vec3f,
    level: f32,
    toMirror: array<vec4f, 3>,
    heightScale: f32,
    rippleCount: u32,
    swimmerCount: u32,
    hasSurface: f32,
    skyColor: vec3f,
    dabs: f32,
    surfRate: f32,
    surfReach: f32,
    rain: f32,
    ripples: array<vec4f, 40>,
    swimmers: array<vec4f, 8>,
    sea: array<Wave, 26>,
    swells: array<Wave, 7>,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var picture: texture_2d<f32>;
@group(0) @binding(2) var pictureDepth: texture_2d<f32>;
@group(0) @binding(3) var pictureSampler: sampler;
@group(0) @binding(4) var mirrorPicture: texture_2d<f32>;
@group(0) @binding(5) var mirrorDepth: texture_2d<f32>;
@group(0) @binding(6) var originalSurface: texture_2d<f32>;
@group(0) @binding(7) var slopes: texture_2d<f32>;

struct Point {
    @builtin(position) position: vec4f,
    @location(0) world: vec3f,
    @location(1) level: f32, // of the middle of the waves
    @location(2) @interpolate(flat) added: f32, // see WaterPoint
}

const SURF_HEIGHT = 0.9; // more than any wave runs up the beach, see surfReach

// How far the drawn sheet is above the middle of the waves: at their tops, or a bit below the camera. At least as high
// as the surf runs up the beach.
fn getLift(level: f32) -> f32 {
    return clamp(0.6 * (u.eye.y - level), 0.0, max(u.swell, SURF_HEIGHT));
}

@vertex fn vs(@location(0) corner: vec4f) -> Point {
    let world = corner.xyz + vec3f(0.0, getLift(corner.y), 0.0);
    let p = vec4f(world, 1.0);
    let point = vec3f(dot(u.toView[0], p), dot(u.toView[1], p), dot(u.toView[2], p));
    let distance = -point.z;
    // From the viewport to the whole picture
    let scale = u.rect.zw / u.pictureSize;
    let middle = vec2f(2.0, -2.0) * (u.rect.xy + 0.5 * u.rect.zw) / u.pictureSize + vec2f(-1.0, 1.0);
    var out: Point;
    // Aurora's depth is 1 at the near plane and 0 at the far one.
    out.position = vec4f(u.projection.xy * point.xy * scale + middle * distance,
                         u.projection.z * distance - u.projection.w, distance);
    out.world = world;
    out.level = corner.y;
    out.added = corner.w;
    return out;
}

// The slopes at the corners of a grid that repeats after 256 of its squares, see createSlopes.
fn getSlope(corner: vec2i) -> vec2f {
    return textureLoad(slopes, corner & vec2i(255), 0).xy;
}

// Smooth bumps, about -0.7 to 0.7 high, in x. Its slope is in yz.
fn getBumps(place: vec2f) -> vec3f {
    let corner = floor(place);
    let f = place - corner;
    let i = vec2i(corner);
    let w = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    let dw = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    let ga = getSlope(i);
    let gb = getSlope(i + vec2i(1, 0));
    let gc = getSlope(i + vec2i(0, 1));
    let gd = getSlope(i + vec2i(1, 1));
    let a = dot(ga, f);
    let b = dot(gb, f - vec2f(1.0, 0.0));
    let c = dot(gc, f - vec2f(0.0, 1.0));
    let d = dot(gd, f - vec2f(1.0, 1.0));
    let k = a - b - c + d;
    let height = a + w.x * (b - a) + w.y * (c - a) + w.x * w.y * k;
    let slope = ga + w.x * (gb - ga) + w.y * (gc - ga) + w.x * w.y * (ga - gb - gc + gd) +
                dw * (vec2f(b - a, c - a) + w.yx * k);
    return vec3f(height, slope);
}

// Waves `length` meters long. They vanish where a pixel covers too much of them, so that nothing flickers. For them to
// repeat after WATER_PERIOD, `speed` has to be a multiple of 1/32: so many of its squares a second.
fn getWaves(place: vec2f, length: f32, turn: vec2f, speed: vec2f, pixel: f32) -> vec3f {
    let strength = 1.0 - smoothstep(0.12, 0.45, pixel / length);
    if (strength <= 0.0) {
        return vec3f(0.0);
    }
    let turned = vec2f(dot(place, turn), dot(place, vec2f(-turn.y, turn.x)));
    let bumps = getBumps(turned / length + speed * u.time);
    return strength * vec3f(bumps.x, bumps.y * turn - bumps.z * vec2f(turn.y, -turn.x));
}

// Many waves that run with the wind, from 11 meters down to 5 centimeters long, with pointed crests. The height of all
// together is in x, about -1 to 1, and their slope in yz.
fn getSea(start: vec2f, pixel: f32) -> vec3f {
    var place = start;
    var sum = vec3f(0.0);
    var length = 11.0;
    var weight = 0.0;
    for (var i = 0; i < 26; i++) {
        let strength = 1.0 - smoothstep(0.15, 0.5, pixel / length);
        if (strength <= 0.0) {
            break;
        }
        let wave = u.sea[i];
        let phase = dot(place, wave.number) + wave.phase;
        let height = exp(sin(phase) - 1.0);
        let slope = height * cos(phase);
        sum += strength * vec3f(wave.share * (height * 2.0 - 0.9), slope * wave.slope);
        weight += wave.share;
        place -= slope * wave.push; // they push each other around
        length *= 0.81;
    }
    return vec3f(sum.x / max(weight, 1.0) * 2.0, sum.yz);
}

fn getDistance(raw: f32) -> f32 {
    return select(1e5, u.projection.w / (u.projection.z - raw), raw > 0.0);
}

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

const SWELL_END = 420.0; // where the sea is flat, in meters from the camera

// The large waves, which have a real height: that is in x, from -1 to 1, and its slope in yz, for each meter of swell.
// They come in groups.
fn getSwell(place: vec2f, groups: f32) -> vec3f {
    var sum = vec3f(0.0);
    for (var i = 0; i < 7; i++) {
        let wave = u.swells[i];
        let phase = dot(place, wave.number) + wave.phase + groups * 2.0;
        // Pointed at the top and wide below
        let height = exp(1.3 * (sin(phase) - 1.0));
        sum += vec3f(wave.share * (2.0 * height - 0.9), height * cos(phase) * wave.slope);
    }
    return sum;
}

// Only its height
fn getSwellHeight(place: vec2f, groups: f32) -> f32 {
    var sum = 0.0;
    for (var i = 0; i < 7; i++) {
        let wave = u.swells[i];
        let phase = dot(place, wave.number) + wave.phase + groups * 2.0;
        sum += wave.share * (2.0 * exp(1.3 * (sin(phase) - 1.0)) - 0.9);
    }
    return sum;
}

// How far a point is over the large waves.
fn getHeightOver(point: vec3f, level: f32, swell: f32, groups: f32) -> f32 {
    return point.y - level - swell * getSwellHeight(point.xz, groups);
}

// How much of the swell there is: little where the ground is close, around swimmers, and far away.
fn getCalm(place: vec2f, ground: f32, far: f32) -> f32 {
    var calm = mix(0.14, 1.0, smoothstep(0.0, 2.5, ground)) * (1.0 - smoothstep(0.35 * SWELL_END, SWELL_END, far));
    for (var i = 0u; i < u.swimmerCount; i++) {
        calm *= mix(1.0, mix(0.12, 1.0, smoothstep(1.0, 6.0, length(place - u.swimmers[i].xy))), u.swimmers[i].z);
    }
    return calm;
}

// The rings of swimmers: height in x and slope in yz.
fn getRipples(place: vec2f) -> vec3f {
    var sum = vec3f(0.0);
    for (var i = 0u; i < u.rippleCount; i++) {
        let ripple = u.ripples[i];
        let way = place - ripple.xy;
        let far = length(way);
        let radius = 0.35 + 0.95 * ripple.z;
        let width = 0.16 + 0.07 * ripple.z;
        let along = (far - radius) / width;
        if (abs(along) < 3.0) {
            let strength = ripple.w * exp(-0.9 * ripple.z) * smoothstep(4.0, 3.0, ripple.z) * smoothstep(0.0, 0.25, ripple.z);
            let bell = strength * exp(-along * along);
            sum += vec3f(bell * cos(2.6 * along),
                         way / max(far, 0.01) * bell * -(2.6 * sin(2.6 * along) + 2.0 * along * cos(2.6 * along)));
        }
    }
    return sum;
}

// The rings of rain drops, `rate` a second in each square of `size` meters: height in x and slope in yz. For them to
// repeat after WATER_PERIOD, `rate` has to be a multiple of 1/8.
fn getDrops(place: vec2f, size: f32, rate: f32) -> vec3f {
    let square = floor(place / size);
    var seed = (vec2u(vec2i(square)) * vec2u(1597334677u, 3812015801u));
    let start = f32(((seed.x ^ seed.y) * 1597334677u) >> 16u) / 65536.0;
    let time = u.time * rate + start;
    let number = u32(time) % 1024u;
    let age = fract(time);
    seed = (seed ^ vec2u((number + 1u) * 2654435769u)) * vec2u(1597334677u, 3812015801u);
    let hash = (seed.x ^ seed.y ^ (seed.x >> 15u)) * 1597334677u;
    // More drops the harder it rains
    if (f32(hash & 255u) >= 200.0 * u.rain) {
        return vec3f(0.0);
    }
    let shift = vec2f(f32((hash >> 8u) & 255u), f32((hash >> 16u) & 255u)) / 255.0 - 0.5;
    // The ring stays in its square
    let way = place - (square + 0.5 + 0.34 * shift) * size;
    let far = length(way);
    let along = (far - size * 0.27 * sqrt(age)) / (size * 0.045);
    let bell = (1.0 - age) * (1.0 - age) * smoothstep(0.0, 0.06, age) * exp(-along * along);
    return vec3f(bell, way / max(far, 0.001) * bell * -2.0 * along);
}

// Where a point of the view space is in the picture, in pixels, and how far in z.
fn toPicture(point: vec3f) -> vec3f {
    let ndc = u.projection.xy * point.xy / -point.z;
    return vec3f(u.rect.xy + (vec2f(ndc.x, -ndc.y) * 0.5 + 0.5) * u.rect.zw, -point.z);
}

// The pixel of the picture where a point of the world is.
fn getPixel(place: vec3f) -> vec2i {
    let p = vec4f(place, 1.0);
    return vec2i(toPicture(vec3f(dot(u.toView[0], p), dot(u.toView[1], p), min(dot(u.toView[2], p), -0.05))).xy);
}

// Where the ground is that the picture shows there, turned like the world, with the camera as the origin.
fn getGround(pixel: vec2i) -> vec3f {
    let low = vec2i(u.rect.xy);
    let place = clamp(pixel, low, low + vec2i(u.rect.zw) - 1);
    let ndc = ((vec2f(place) + 0.5 - u.rect.xy) / u.rect.zw * 2.0 - 1.0) * vec2f(1.0, -1.0);
    let seen = vec3f(ndc / u.projection.xy, -1.0) * getDistance(textureLoad(pictureDepth, place, 0).r);
    return seen.x * u.toView[0].xyz + seen.y * u.toView[1].xyz + seen.z * u.toView[2].xyz;
}

fn isInPicture(place: vec2f) -> bool {
    return all(place >= u.rect.xy + 1.0) && all(place < u.rect.xy + u.rect.zw - 1.0);
}

// How much deeper the ground gets around a point of it for each meter, in x and z. `local` is the same at the point itself.
fn getWideSlope(middle: vec3f, local: vec2f) -> vec2f {
    // The plane through the point that fits best to those around it, also if some of them are hidden. A bit of `local` for where none is good
    var xx = 0.05;
    var xz = 0.0;
    var zz = 0.05;
    var right = -0.05 * local;
    // Only one character can be so close that it matters
    var swimmer = middle.xz + 100.0;
    for (var i = 0u; i < u.swimmerCount; i++) {
        if (distance(u.swimmers[i].xy, middle.xz) < distance(swimmer, middle.xz)) {
            swimmer = u.swimmers[i].xy;
        }
    }
    for (var i = 0; i < 6; i++) {
        let angle = f32(i) * 1.0471976;
        let offset = select(1.1, 1.8, i % 2 == 0) * vec3f(cos(angle), 0.0, sin(angle));
        let there = u.eye + getGround(getPixel(middle + offset));
        let way = there - middle;
        // Not what stands on the ground
        let uneven = way.y + dot(local, way.xz);
        var share = (1.0 - smoothstep(0.08, 0.25, uneven)) * smoothstep(-0.60, -0.35, uneven);
        share *= smoothstep(0.9, 1.5, length(there.xz - swimmer));
        share *= 1.0 - smoothstep(3.0, 5.0, length(way.xz));
        xx += share * way.x * way.x;
        xz += share * way.x * way.z;
        zz += share * way.z * way.z;
        right += share * way.y * way.xz;
    }
    return -vec2f(zz * right.x - xz * right.y, xx * right.y - xz * right.x) / max(xx * zz - xz * xz, 1e-6);
}

// The way to the next sample of a round blur, whose samples are 2.3999632 apart around the middle.
fn turnOn(way: vec2f) -> vec2f {
    return vec2f(-0.73736888 * way.x - 0.67549029 * way.y, 0.67549029 * way.x - 0.73736888 * way.y);
}

// The colors around a place, `size` pixels to each side.
fn getSoftColor(place: vec2f, size: f32) -> vec3f {
    let low = u.rect.xy + 0.5;
    let high = u.rect.xy + u.rect.zw - 0.5;
    var sum = vec3f(0.0);
    var way = vec2f(1.0, 0.0);
    for (var i = 0; i < 8; i++) {
        let offset = sqrt((f32(i) + 0.5) / 8.0) * size * way;
        way = turnOn(way);
        sum += textureSampleLevel(picture, pictureSampler, clamp(place + offset, low, high) / u.pictureSize, 0.0).rgb;
    }
    return sum / 8.0;
}

const MIRROR_STEPS = 32;

fn toViewSpace(p: vec4f) -> vec3f {
    return vec3f(dot(u.toView[0], p), dot(u.toView[1], p), dot(u.toView[2], p));
}

// The surface of the water of the game itself at a point of the view space, on black.
fn getOriginal(point: vec3f) -> vec3f {
    let ndc = u.projection.xy * point.xy / max(-point.z, 0.01);
    // Turned back at the edges, which the waves can reach over
    let inPicture = 1.0 - abs(1.0 - abs(vec2f(ndc.x, -ndc.y) * 0.5 + 0.5));
    return textureSampleLevel(originalSurface, pictureSampler, inPicture, 0.0).rgb;
}

// What is mirrored along a direction from a point, both in the view space. Its w is how much of it the picture shows.
fn getMirrored(start: vec3f, direction: vec3f) -> vec4f {
    var way = 0.0;
    var next = 0.3;
    var place = vec2f(-1.0);
    var isFound = false;
    for (var i = 0; i < MIRROR_STEPS; i++) {
        let point = start + direction * next;
        if (point.z > -0.5) {
            return vec4f(0.0);
        }
        let p = toPicture(point);
        if (!isInPicture(p.xy)) {
            return vec4f(0.0);
        }
        let behind = p.z - getDistance(textureLoad(pictureDepth, vec2i(p.xy), 0).r);
        if (behind > 0.0 && behind < 1.0 + 1.5 * (next - way)) {
            var low = way;
            var high = next;
            for (var k = 0; k < 5; k++) {
                let half = 0.5 * (low + high);
                let q = toPicture(start + direction * half);
                if (q.z > getDistance(textureLoad(pictureDepth, vec2i(q.xy), 0).r)) {
                    high = half;
                } else {
                    low = half;
                }
            }
            place = toPicture(start + direction * high).xy;
            next = high;
            isFound = true;
            break;
        }
        way = next;
        next *= 1.26;
    }
    if (!isFound) { // the sky, or what is as far away
        if (direction.z > -0.01) {
            return vec4f(0.0);
        }
        let p = toPicture(direction);
        if (!isInPicture(p.xy) || getDistance(textureLoad(pictureDepth, vec2i(p.xy), 0).r) < 300.0) {
            return vec4f(0.0);
        }
        place = p.xy;
    }
    // Nothing ends suddenly at the edges of the picture
    let edge = min(place - u.rect.xy, u.rect.xy + u.rect.zw - place) / u.rect.zw;
    let share = smoothstep(0.0, 0.12, edge.y) * smoothstep(0.0, 0.05, edge.x);
    let softness = u.rect.w * 0.032 * clamp(next / 20.0, 0.15, 1.0);
    return vec4f(getSoftColor(place, softness), share);
}

const SKY_DISTANCE = 40000.0; // it has no fog, and all that is closer has

// How far away it is what the mirrored picture shows there, as the camera below the surface sees it.
fn getMirrorDistance(pixel: vec2i, size: vec2f) -> f32 {
    let raw = textureLoad(mirrorDepth, pixel, 0).r;
    if (raw <= 0.0) {
        return 1e6;
    }
    // Its depth has its height over the surface for each meter of distance. The camera is just as far below
    let slope = (1.0 - raw) / u.heightScale;
    let seen = vec3f(((vec2f(pixel) + 0.5) / size * 2.0 - 1.0) * vec2f(1.0, -1.0) / u.projection.xy, -1.0);
    let rise = dot(vec3f(u.toMirror[0].y, u.toMirror[1].y, u.toMirror[2].y), seen);
    return clamp((u.eye.y - u.level) / max(rise - slope, 1e-6), 0.5, 1e6);
}

// The same from the second picture of the scenery, for a point of the world. Its w is 0 where that has nothing.
fn getFullMirrored(start: vec3f, direction: vec3f) -> vec4f {
    let size = vec2f(textureDimensions(mirrorPicture));
    // How far away something is that is mirrored there, first as if it were very far
    var way = 1000.0;
    var place = vec2f(0.0);
    for (var i = 0; i < 3; i++) {
        let p = vec4f(start + direction * way, 1.0);
        let point = vec3f(dot(u.toMirror[0], p), dot(u.toMirror[1], p), dot(u.toMirror[2], p));
        if (point.z > -0.1) {
            return vec4f(0.0);
        }
        let ndc = u.projection.xy * point.xy / -point.z;
        place = clamp((vec2f(ndc.x, -ndc.y) * 0.5 + 0.5) * size, vec2f(0.5), size - 0.5);
        if (i == 2) {
            break;
        }
        let center = floor(place);
        let found = vec3f(((center + 0.5) / size * 2.0 - 1.0) * vec2f(1.0, -1.0) / u.projection.xy, -1.0) *
                    getMirrorDistance(vec2i(center), size);
        let origin = vec4f(start, 1.0);
        way = clamp(length(found - vec3f(dot(u.toMirror[0], origin), dot(u.toMirror[1], origin),
                                         dot(u.toMirror[2], origin))), 0.3, 2e5);
    }
    let softness = size.y * 0.0205 * clamp(way / 20.0, 0.15, 1.0);
    var sum = vec4f(0.0);
    const SAMPLES = 12; // with fewer an edge would become some thin lines
    var turned = vec2f(1.0, 0.0);
    for (var i = 0; i < SAMPLES; i++) {
        let offset = sqrt((f32(i) + 0.5) / f32(SAMPLES)) * softness * turned;
        turned = turnOn(turned);
        let sample = clamp(place + offset, vec2f(0.5), size - 0.5);
        let away = getMirrorDistance(vec2i(sample), size);
        if (away < 1e6) {
            let fog = select(0.0, getFog(away), away < SKY_DISTANCE);
            let seen = textureSampleLevel(mirrorPicture, pictureSampler, sample / size, 0.0).rgb;
            sum += vec4f(mix(seen, u.fogColor, fog), 1.0);
        }
    }
    return vec4f(sum.rgb / max(sum.a, 1.0), sum.a / f32(SAMPLES));
}

// Steps with soft edges, `count` for each 1
fn getTones(x: f32, count: f32) -> f32 {
    let t = x * count;
    return (floor(t) + smoothstep(0.30, 0.70, fract(t))) / count;
}

// A color as if painted with a few tones of it. `uneven` moves the edges between them.
fn getPainted(color: vec3f, uneven: f32) -> vec3f {
    let bright = max(dot(color, vec3f(0.3, 0.59, 0.11)), 0.01);
    let level = getTones(sqrt(bright) + uneven, 8.0);
    return color * mix(1.0, clamp(level * level / bright, 0.55, 1.7), 0.9);
}

const RISE = 0.30; // the part of its time in which a wave runs up a beach

// Of the highest one
fn getWaveSize(number: f32) -> f32 {
    let repeated = number - 256.0 * floor(number / 256.0); // WATER_PERIOD has a multiple of 256 waves
    return 0.70 + 0.30 * fract(repeated * 0.61803399);
}

struct Run {
    level: f32, // of the water of the wave, over that of the sea
    wet: f32,   // how wet the ground is that it has left
    fresh: f32, // 1 while it runs up, 0 when it is back
}

// The wave that runs up the beach and back, at a place that is so high over the sea.
fn getRun(place: vec2f, high: f32) -> Run {
    let shift = 0.45 * getWaves(place, 21.0, vec2f(0.8, 0.6), vec2f(0.0), 0.0).x;
    let time = u.time * u.surfRate + shift + 16.0;
    let number = floor(time);
    let part = time - number;
    let top = u.surfReach * getWaveSize(number);
    var level = 0.0;
    if (part < RISE) {
        level = top * sin(1.5707963 * part / RISE);
    } else {
        level = top * (0.5 + 0.5 * cos(3.1415927 * (part - RISE) / (1.0 - RISE)));
    }
    // Since when the water is gone, of this wave and the one before it
    var wet = 0.0;
    for (var i = 0; i < 2; i++) {
        let height = u.surfReach * getWaveSize(number - f32(i));
        let left = RISE + (1.0 - RISE) * acos(clamp(2.0 * high / height - 1.0, -1.0, 1.0)) / 3.1415927;
        let since = (part + f32(i) - left) / u.surfRate;
        if (since > 0.0) {
            wet = max(wet, (1.0 - smoothstep(1.0, 9.0, since)) * smoothstep(0.0, 0.12 * u.surfReach, height - high));
        }
    }
    let fresh = smoothstep(0.0, 0.7 * RISE, part) * (1.0 - smoothstep(RISE, 0.95, part));
    return Run(level, wet, fresh);
}

@fragment fn fs(in: Point) -> @location(0) vec4f {
    let pixel = max(length(dpdx(in.world.xz)), length(dpdy(in.world.xz)));
    let dpdxOfPlace = dpdx(in.world.xz);
    let dpdyOfPlace = dpdy(in.world.xz);
    let toSheet = in.world - u.eye;
    let sheetFar = length(toSheet);
    let ray = toSheet / sheetFar;
    let view = -ray;
    let perMeter = 1.0 / (in.position.w * sheetFar); // of the view, how much of it is distance
    let pixelPlace = vec2i(in.position.xy);
    let behindSheet = getDistance(textureLoad(pictureDepth, pixelPlace, 0).r) / perMeter; // along the view
    let scenery = textureLoad(picture, pixelPlace, 0).rgb;

    let seenBelow = u.eye + ray * behindSheet;
    let groundSide = cross(dpdx(seenBelow), dpdy(seenBelow));
    let flatness = smoothstep(0.80, 0.94, abs(groundSide.y) / max(length(groundSide), 1e-6));

    // Down from the sheet until the view meets the waves
    let sheetLift = in.world.y - in.level;
    let steepness = max(-ray.y, 1e-3);
    let ground = in.level - (u.eye.y + ray.y * behindSheet);
    let middleFar = sheetFar + sheetLift / steepness;
    let groups = getWaves(in.world.xz, 45.0, vec2f(0.8, 0.6), vec2f(0.0), pixel).x;
    let swell = u.swell * getCalm(u.eye.xz + ray.xz * middleFar, ground, middleFar) * (0.8 + 0.6 * groups);
    var far = middleFar;
    let first = max(sheetFar, middleFar - swell / steepness);
    // Dry sand is in front of all waves
    if (behindSheet < first && ground < -SURF_HEIGHT) {
        discard;
    }
    if (swell > 0.004 && ray.y < 0.0 && behindSheet >= first) {
        let last = min(middleFar + swell / steepness, first + 90.0);
        // The shortest waves are 4 meters long
        let steps = clamp(ceil((last - first) * length(ray.xz) / 0.7), 2.0, 18.0);
        var low = first;
        var high = last;
        var overLow = getHeightOver(u.eye + ray * first, in.level, swell, groups);
        var overHigh = -1.0;
        if (overLow <= 0.0) {
            high = first;
        } else {
            for (var i = 1.0; i <= steps; i += 1.0) {
                let next = mix(first, last, i / steps);
                let over = getHeightOver(u.eye + ray * next, in.level, swell, groups);
                if (over < 0.0) {
                    high = next;
                    overHigh = over;
                    break;
                }
                low = next;
                overLow = over;
            }
            // Between two steps the waves are almost straight
            if (low < high) {
                for (var i = 0; i < 2; i++) {
                    let next = mix(low, high, clamp(overLow / max(overLow - overHigh, 1e-6), 0.02, 0.98));
                    let over = getHeightOver(u.eye + ray * next, in.level, swell, groups);
                    if (over < 0.0) {
                        high = next;
                        overHigh = over;
                    } else {
                        low = next;
                        overLow = over;
                    }
                }
                high = mix(low, high, overLow / max(overLow - overHigh, 1e-6));
            }
        }
        far = high;
    }

    // The edge of the water on a beach would be a straight line. Below, `bend` makes it wander, but only as far as the
    // ground is flat: not at the sides of rocks and pillars
    let shorePlace = select(u.eye.xz + ray.xz * middleFar, seenBelow.xz, behindSheet < middleFar);
    var clear = 1.0; // 0 around swimmers
    var noLeg = 1.0; // 0 on the legs of those who stand in the water
    for (var i = 0u; i < u.swimmerCount; i++) {
        let swimmer = u.swimmers[i];
        let away = length(shorePlace - swimmer.xy);
        let around = mix(1.0, smoothstep(0.5, 1.1, away), swimmer.z);
        clear *= around;
        // What is higher than the feet and close to them is a leg
        noLeg *= 1.0 - smoothstep(0.03, 0.10, seenBelow.y - swimmer.w) * (1.0 - smoothstep(0.5, 0.8, away));
    }
    let free = clear * noLeg; // of foam
    var bend = vec2f(0.0);
    if (ground < 3.0 && ground > -1.0) {
        let wide = 3.6 * vec2f(getWaves(shorePlace, 8.3, vec2f(0.8, 0.6), vec2f(0.0, 0.03125), pixel).x,
                               getWaves(shorePlace, 9.1, vec2f(-0.28, 0.96), vec2f(0.03125, 0.0), pixel).x);
        let narrow = 0.9 * vec2f(getWaves(shorePlace + wide, 2.7, vec2f(0.6, -0.8), vec2f(0.03125, 0.03125), pixel).x,
                                 getWaves(shorePlace + wide, 3.1, vec2f(0.96, 0.28), vec2f(0.0, -0.03125), pixel).x);
        bend = clear * (wide + narrow);
    }
    // How much deeper the ground gets that way, for each meter. Measured over a few meters, so that the wave has no cuts
    // where the flat pieces of the ground meet
    var run = Run(0.0, 0.0, 0.0);
    var deeper = vec2f(0.0);
    var film = ground; // how deep the water is, that of the wave on the beach too
    // Nothing runs up the sides of rocks
    let beach = flatness * (1.0 - smoothstep(1.0, 1.8, ground));
    if (beach > 0.0 && ground > -SURF_HEIGHT) {
        let local = groundSide.xz / select(groundSide.y, 1e-6, abs(groundSide.y) < 1e-6);
        deeper = getWideSlope(seenBelow, local);
        let high = -ground + 0.95 * min(length(deeper), 0.12) * dot(bend, vec2f(0.7071));
        run = getRun(shorePlace, high);
        film = mix(ground, run.level - high, beach);
    }
    let wet = max(run.wet, smoothstep(-0.02, 0.0, film)) * flatness * (1.0 - smoothstep(0.10, 0.45, ground));
    let sandShade = mix(vec3f(1.0), vec3f(0.80, 0.75, 0.70), wet);
    let shore = scenery * sandShade;
    let isOnSand = behindSheet < far; // that is in front of the middle of the waves
    if (isOnSand) {
        if (film <= 0.0 || ground < -SURF_HEIGHT || flatness <= 0.0) {
            if (wet <= 0.0 || ground < -SURF_HEIGHT) {
                discard;
            }
            return vec4f(shore, 1.0);
        }
        far = behindSheet;
    }
    let world = u.eye + ray * far;
    let place = world.xz;
    let distance = far * perMeter;
    let large = swell * getSwell(place, groups); // slopes in yz

    // Smaller waves on them, calmer in some places than in others
    let wind = 0.75 + 0.7 * groups;
    let middle = getWaves(place, 3.7, vec2f(0.6, -0.8), vec2f(0.0625, 0.0), pixel);
    let lumps = getWaves(place, 9.0, vec2f(0.96, 0.28), vec2f(0.03125, 0.0), pixel);
    // Painted water has no fine ripples
    let sea = getSea(place + 0.8 * lumps.yz, max(pixel, 0.54));
    var ripples = getRipples(place) * (1.0 - smoothstep(0.05, 0.25, pixel));
    let dropsSeen = 1.0 - smoothstep(0.012, 0.045, pixel);
    if (u.rain > 0.0 && dropsSeen > 0.0) {
        let large = getDrops(place, 0.62, 1.25);
        // Turned, so that the squares of both do not show
        let small = getDrops(vec2f(0.8 * place.x - 0.6 * place.y, 0.6 * place.x + 0.8 * place.y), 0.41, 1.5);
        ripples += dropsSeen * (0.8 * large + 0.6 * vec3f(small.x, 0.8 * small.y + 0.6 * small.z, 0.8 * small.z - 0.6 * small.y));
    }
    let slope = 0.9 * large.yz + wind * (0.04 * lumps.yz + 0.06 * middle.yz + 0.085 * sea.yz) + 0.13 * ripples.yz;
    let normal = normalize(vec3f(-slope.x, 1.0, -slope.y));

    // How far the ground is below the surface, along the view and straight down
    let behind = max(behindSheet - far, 0.0);
    let below = behind * abs(view.y);
    // Between the ground and the water of the game there can be a gap, with a black floor far below. That is water too
    let gap = in.added * smoothstep(3.0, 4.0, below) * (1.0 - smoothstep(0.06, 0.12, max(scenery.r, max(scenery.g, scenery.b))));
    let opacity = max(1.0 - in.added * smoothstep(2.2, 3.0, below), gap);
    if (opacity <= 0.0) {
        discard;
    }

    // What is under water moves with the waves. The smallest ones would tear it up
    let bending = 0.7 * large.yz + wind * (0.04 * lumps.yz + 0.10 * middle.yz) + 0.15 * wind * 0.085 * sea.yz +
                  0.08 * ripples.yz;
    let inView = vec2f(dot(u.toView[0].xz, bending), -dot(u.toView[1].xz, bending));
    // Who swims stays whole and in clear water
    var toSwimmer = 1e3;
    for (var i = 0u; i < u.swimmerCount; i++) {
        toSwimmer = min(toSwimmer, length(place - u.swimmers[i].xy) + 5.0 * (1.0 - u.swimmers[i].z));
    }
    let calm = mix(0.12, 1.0, smoothstep(1.5, 4.0, toSwimmer));
    let murky = smoothstep(1.8, 4.5, toSwimmer) * noLeg;
    let refraction = 0.19 * calm * inView * min(below, 2.0) * u.projection.xy * 0.5 * u.rect.zw / distance;
    var source = clamp(in.position.xy + refraction, u.rect.xy + 0.5, u.rect.xy + u.rect.zw - 0.5);
    var path = max(getDistance(textureLoad(pictureDepth, vec2i(source), 0).r) / perMeter - far, 0.0);
    if (path <= 0.02) { // that is in front of the water
        source = in.position.xy;
        path = behind;
    }
    // Also a thin wave has the color of the water
    let depth = max(path * abs(view.y), max(film, 0.0)) + 0.65 * smoothstep(0.0, 0.22, film) * mix(0.3, 1.0, murky);
    // Soft, as if painted through a layer of color
    var bottom = getSoftColor(source, 0.007 * u.rect.w * smoothstep(0.0, 0.12, film) * murky) * sandShade;
    // The waves bundle the light into a net of lines on the ground
    let netPixel = pixel * (1.0 + path / far);
    let netShare = smoothstep(0.05, 0.5, depth) * exp(-0.35 * depth) * (1.0 - smoothstep(0.12, 0.45, netPixel / 1.3));
    if (netShare > 0.02) {
        let onGround = place - view.xz * path;
        let netA = getWaves(onGround, 1.9, vec2f(0.8, 0.6), vec2f(0.0625, 0.03125), netPixel);
        let netB = getWaves(onGround + 0.3 * netA.yz, 1.3, vec2f(-0.28, 0.96), vec2f(-0.03125, 0.0625), netPixel);
        let net = pow(1.0 - smoothstep(0.0, 0.34, abs(netA.x + netB.x)), 2.0);
        bottom *= 1.0 + (netShare - 0.02) * 0.15 * (net - 0.16);
    }

    // The sides of the waves are brighter towards one side, so that they also show from above
    let ringTilt = 1.5 * 0.13 * dot(ripples.yz, vec2f(0.8, 0.6)); // not in steps, they would look like contour lines
    let tilt = 1.5 * dot(slope, vec2f(0.8, 0.6)) - ringTilt;
    let shading = clamp(1.0 + ringTilt + mix(tilt, getTones(tilt + 0.25 * lumps.x, 5.0), 0.9), 0.65, 1.45);
    // Where the ground of the game ends the depth has no end, which must not make a line
    let shownDepth = mix(min(depth, 7.0), 1.0, gap);
    var tint = mix(u.shallow, u.deep, 1.0 - exp(-0.22 * shownDepth)) * shading;
    // Patches of lighter and darker paint
    let patches = lumps.x + 0.55 * middle.x;
    tint *= 1.0 + (0.22 * smoothstep(0.02, 0.22, patches) - 0.20 * smoothstep(0.05, 0.30, -patches));
    // Light comes through the tops of the waves
    tint = mix(tint, u.shallow, 0.45 * smoothstep(0.25, 1.0, large.x / max(u.swell, 0.01)));
    let clearness = exp(-u.murk * (0.30 * depth + 0.035 * path) * vec3f(1.5, 0.95, 0.85));
    let uneven = 0.030 * middle.x + 0.020 * lumps.x;
    var color = mix(getPainted(tint * u.light, uneven), bottom, clearness);

    let grazing = 1.0 - clamp(dot(normal, view), 0.0, 1.0);
    let share = 0.05 + 0.50 * pow(grazing, 3.0);
    // The sky, more of it the flatter the view
    let mirrored = reflect(-view, normal);
    let horizon = mix(u.fogColor, u.light * vec3f(0.80, 0.92, 1.0), 0.5);
    let zenith = u.light * vec3f(0.36, 0.60, 0.92);
    let clearSky = mix(horizon, zenith, smoothstep(0.0, 0.7, abs(mirrored.y)));
    let sky = mix(clearSky, u.shallow * u.light, u.skyTint) * u.skyColor;
    // Flatter waves for the mirror, or it would be all streaks
    let mirrorSlope = select(0.30, 0.20, u.heightScale > 0.0) * slope;
    let mirrorNormal = normalize(vec3f(-mirrorSlope.x, 1.0, -mirrorSlope.y));
    var mirrorWay = reflect(-view, mirrorNormal);
    mirrorWay.y = max(mirrorWay.y, 0.01);
    mirrorWay = normalize(mirrorWay);
    var reflection = sky;
    let isFull = u.heightScale > 0.0 && abs(in.level - u.level) < 0.5;
    if (isFull) {
        let full = getFullMirrored(vec3f(place.x, u.level, place.y), mirrorWay);
        reflection = mix(sky, full.rgb, full.a);
    } else {
        let shown = smoothstep(0.058, 0.09, share); // from above there is too little of it to see
        if (shown > 0.0) {
            let start = vec3f(dot(u.toView[0], vec4f(world, 1.0)), dot(u.toView[1], vec4f(world, 1.0)), -distance);
            let mirroredPicture = getMirrored(start, vec3f(dot(u.toView[0].xyz, mirrorWay), dot(u.toView[1].xyz, mirrorWay),
                                                           dot(u.toView[2].xyz, mirrorWay)));
            reflection = mix(sky, mirroredPicture.rgb, mirroredPicture.a * shown);
        }
    }
    // Painted reflections are a wash of the color of the water
    reflection = mix(reflection, sky * (0.35 + 0.65 * dot(reflection, vec3f(0.3, 0.6, 0.1)) / max(dot(sky, vec3f(0.3, 0.6, 0.1)), 0.05)),
                     select(0.55, 0.50, isFull));
    // Who wants all of the reflections also wants to see them
    let shine = select(0.75 * share, 0.03 + 0.75 * pow(grazing, 2.2), isFull);
    color = mix(color, reflection, shine);
    // Light on the crests
    let crest = wind * (0.4 * lumps.x + 0.35 * middle.x + 0.5 * sea.x);
    let crestLight = 0.09 * smoothstep(0.02, 0.10, crest) + 0.13 * smoothstep(0.20, 0.29, crest);
    color += sky * (crestLight + 0.25 * max(ripples.x, 0.0));

    // Light that dances on the waves: thin lines of the same width everywhere, broken up. Far away it is even, as much
    // as it is on average
    let bent = place + 0.35 * sea.yz * 0.3 + 0.12 * middle.yz;
    let wide = getWaves(bent, 2.6, vec2f(-0.6, 0.8), vec2f(0.0625, -0.03125), pixel);
    let narrow = getWaves(bent, 1.1, vec2f(0.88, 0.47), vec2f(0.0625, 0.03125), pixel);
    let field = wide.x + 0.45 * narrow.x;
    let steep = length(wide.yz / 2.6 + 0.45 * narrow.yz / 1.1);
    let toLine = abs(field) / max(steep, 0.12); // in meters
    let lineWidth = 0.035 + 0.05 * smoothstep(-0.2, 0.4, middle.x) + pixel;
    let line = exp(-toLine * toLine / (lineWidth * lineWidth)) * smoothstep(0.10, 0.45, steep);
    let dance = line * smoothstep(-0.05, 0.45, narrow.x + 0.8 * middle.x + 0.4 * lumps.x);
    let closeness = 1.0 - smoothstep(0.12, 0.45, pixel / 1.1);
    let glint = mix(0.08, dance, closeness);
    color += 0.1 * u.glints * glint * wind * (0.35 + 0.65 * grazing) * (0.6 * u.light + 0.4 * sky);

    var inSun = 0.0; // how much of the sun a speck shows
    // The sparkle of the original water: what is brighter or darker there than around it
    if (u.hasSurface > 0.0 && in.added < 0.5) {
        let across = min(length(dpdxOfPlace), length(dpdyOfPlace));
        let reach = 0.9 + 10.0 * across;
        let middlePoint = toViewSpace(vec4f(place.x, in.level, place.y, 1.0));
        let toEast = toViewSpace(vec4f(1.0, 0.0, 0.0, 0.0));
        let toSouth = toViewSpace(vec4f(0.0, 0.0, 1.0, 0.0));
        var around = vec3f(0.0);
        var turned = vec2f(1.0, 0.0);
        for (var i = 0; i < 8; i++) {
            let offset = sqrt((f32(i) + 0.5) / 8.0) * reach * turned;
            turned = turnOn(turned);
            around += getOriginal(middlePoint + offset.x * toEast + offset.y * toSouth) / 8.0;
        }
        let here = getOriginal(middlePoint);
        let toBrightness = vec3f(0.3, 0.59, 0.11);
        let usual = dot(around, toBrightness);
        let relative = dot(here, toBrightness) / max(usual, 0.02);
        let isThere = smoothstep(0.02, 0.10, usual);
        color *= mix(1.0, clamp(relative, 0.55, 1.35), 0.22 * isThere);
        // Only the brightest, in loose patches with calm water between them
        let drift = getWaves(place, 23.0, vec2f(0.28, -0.96), vec2f(0.0), pixel);
        let torn = place + 5.0 * drift.yz + 1.6 * lumps.yz;
        let spots = getWaves(torn, 13.0, vec2f(-0.6, 0.8), vec2f(0.0), pixel).x +
                    0.6 * getWaves(torn, 5.3, vec2f(0.96, -0.28), vec2f(0.03125, 0.0), pixel).x + 0.5 * drift.x;
        let sparkling = mix(0.05, 1.0, smoothstep(-0.02, 0.42, spots)) * (1.0 - 0.85 * u.rain);
        let specks = max(here - 1.25 * around, vec3f(0.0)) * sparkling;
        let strong = isThere * dot(specks, toBrightness);
        let onCrest = smoothstep(-0.10, 0.30, 0.6 * large.x / max(u.swell, 0.01) + 0.8 * sea.x + 0.5 * middle.x);
        // Soft light, or white dabs of paint with a glow of the water around them
        let soft = (1.35 * isThere * specks + 0.60 * strong) * mix(0.22, 1.0, onCrest);
        let share = strong * mix(0.45, 1.5, onCrest);
        let white = min(2.2 * max(max(u.light.r, u.light.g), u.light.b), 1.0) * vec3f(0.97, 1.0, 1.0);
        let glow = color + 0.35 * u.shallow * u.light * smoothstep(0.0, 0.05, share);
        color = mix(color + soft, mix(glow, white, 0.92 * smoothstep(0.045, 0.12, share)), u.dabs);
        inSun = isThere * smoothstep(1.05, 1.6, relative);
    }

    // The way of the sun over the water. A high one would only shine right below the camera
    let sunFar = length(u.toSun.xz);
    let sunFlat = select(vec2f(1.0, 0.0), u.toSun.xz / max(sunFar, 1e-4), sunFar > 1e-4);
    let sunHeight = clamp(u.toSun.y, 0.08, 0.34);
    let toSun = vec3f(sunFlat * sqrt(1.0 - sunHeight * sunHeight), sunHeight).xzy;
    let half = (toSun + view) / max(length(toSun + view), 1e-4);
    let glitterNormal = normalize(vec3f(-1.5 * slope.x, 1.0, -1.5 * slope.y));
    let facing = max(dot(glitterNormal, half), 0.0);
    // Only towards the horizon: right below the camera it would be a gray patch
    color += u.sunLight * pow(facing, 40.0) * (0.22 + 1.3 * inSun) * (1.0 - 0.7 * u.rain) * (1.0 - smoothstep(0.10, 0.34, view.y));

    // Foam where the water ends: a seam, and lines that run to the shore
    let seen = 1.0 - smoothstep(0.05, 0.5, pixel);
    var foam = 0.0;
    if (below < 1.6 && seen > 0.0) {
        let lace = getWaves(place + 0.25 * middle.yz, 0.9, vec2f(0.8, -0.6), vec2f(0.15625, 0.09375), pixel);
        let holes = getWaves(place, 0.32, vec2f(0.6, 0.8), vec2f(-0.125, 0.1875), pixel);
        // Torn by the noise at both sides
        let torn = 0.10 * lace.x + 0.07 * holes.x;
        let foamy = smoothstep(-0.30, 0.25, lace.x + 0.7 * holes.x);
        let seam = smoothstep(0.0, 0.07, film + torn) * (1.0 - smoothstep(0.07, 0.24, film + 1.4 * torn));
        let wash = sin(5.5 * film + 0.98174770 * u.time + 3.0 * lace.x + 2.0 * middle.x); // 2 pi * 5 / 32 a second
        let lines = smoothstep(0.80, 1.0, wash) * exp(-2.2 * film) * smoothstep(0.03, 0.2, film) *
                    smoothstep(-0.2, 0.25, holes.x + 0.6 * lace.x);
        // Around what stands in the water
        let contact = (1.0 - smoothstep(0.03, 0.22 + 0.15 * lace.x, behind * length(view.xz))) * smoothstep(0.3, 0.8, ground);
        // At a beach the foam of its wave takes the place of those
        let own = 1.0 - flatness;
        foam = clamp(0.62 * max(seam * own, contact) * foamy + 0.5 * lines * own, 0.0, 0.8) * seen * free;
        color = mix(color, u.light * vec3f(1.75, 1.85, 1.9), foam);
    }
    // The foam of the wave: thick at its front, torn into a net behind it that gets thinner as the water runs back
    if (beach > 0.0 && film > 0.0 && ground < 1.2) {
        // It rides on the wave. Less where the ground is so flat that its direction is not clear
        let onWave = shorePlace + 5.0 * run.level * deeper / max(length(deeper), 0.10);
        let wide = getWaves(onWave + 0.3 * bend, 1.7, vec2f(0.6, 0.8), vec2f(0.03125, 0.0), pixel);
        let fine = getWaves(onWave + 0.25 * wide.yz, 0.62, vec2f(0.96, -0.28), vec2f(0.0, 0.03125), pixel);
        let toThread = abs(wide.x + 0.55 * fine.x);
        let across = film / u.surfReach;
        let front = 1.0 - smoothstep(0.05, 0.30, across + 0.20 * fine.x);
        let behindFront = (1.0 - smoothstep(0.15, 1.5, across)) * run.fresh;
        let threads = 1.0 - smoothstep(0.03 + 0.10 * behindFront, 0.08 + 0.14 * behindFront, toThread);
        let white = max(front * (0.35 + 0.65 * run.fresh), 0.75 * threads * behindFront) * beach * free * seen;
        foam = max(foam, white);
        color = mix(color, u.light * vec3f(1.75, 1.85, 1.9), 0.9 * white);
    }

    let fog = getFog(distance);
    color = mix(color, u.fogColor, fog);
    // Without a hard line at the shore
    let result = mix(shore, color, max(smoothstep(0.0, mix(0.15, 0.03, flatness), film), foam) * opacity);
    return vec4f(result, 1.0);
}
)";

// Sets what of the waves is the same for all pixels. `pace` is how fast they are, 1 for those of a real sea.
void setWaves(Uniforms& uniforms, double time, double pace) {
    constexpr double TURN = 6.283185307179586;
    // Their ways spread to both sides of the wind, never twice the same
    const auto setWave = [time, pace](Wave& wave, int i, double length, double spread, double start, double speed, double shift) {
        const double part = i * 0.61803399 + start;
        const double angle = 0.65 + spread * (part - std::floor(part) - 0.5);
        const double number = TURN / length;
        const double turns = std::round(std::sqrt(9.81 * number) * speed * pace / TURN * WATER_PERIOD) / WATER_PERIOD; // a second
        wave.number[0] = static_cast<float>(std::cos(angle) * number);
        wave.number[1] = static_cast<float>(std::sin(angle) * number);
        wave.phase = static_cast<float>(i * shift - TURN * std::fmod(turns * time, 1.0));
        return std::array{std::cos(angle), std::sin(angle)};
    };
    double length = 11.0;
    for (int i = 0; i < SEA_WAVES; i++) {
        Wave& wave = uniforms.sea[i];
        const auto way = setWave(wave, i, length, 2.4, 0.31, 0.8, 1.7);
        wave.share = static_cast<float>(std::pow(length / 11.0, 0.65));
        for (int k = 0; k < 2; k++) {
            wave.slope[k] = static_cast<float>(way[k] * std::pow(length / 11.0, 0.32));
            wave.push[k] = static_cast<float>(way[k] * length * 0.035);
        }
        length *= 0.81;
    }
    double total = 0.0;
    for (int i = 0; i < SWELL_WAVES; i++) {
        total += std::pow(std::pow(0.72, i), 0.85);
    }
    length = 31.0;
    for (int i = 0; i < SWELL_WAVES; i++) {
        Wave& wave = uniforms.swells[i];
        const auto way = setWave(wave, i, length, 1.5, 0.13, 0.7, 2.3);
        const double share = std::pow(length / 31.0, 0.85) * 1.7 / total;
        wave.share = static_cast<float>(share);
        for (int k = 0; k < 2; k++) {
            wave.slope[k] = static_cast<float>(share * 2.6 * way[k] * TURN / length);
        }
        length *= 0.72;
    }
}

// The directions at the corners of the noise. As a picture, because the shader needs about 60 of them for each pixel.
void createSlopes(const wgpu::Device& device) {
    constexpr uint32_t SIZE = 256;
    std::vector<std::array<float, 2>> slopes(SIZE * SIZE);
    for (uint32_t i = 0; i < slopes.size(); i++) {
        uint32_t hash = (i % SIZE * 0x9E3779B1u) ^ (i / SIZE * 0x85EBCA77u);
        hash = (hash ^ hash >> 15) * 0x2C1B3C6Du;
        hash = (hash ^ hash >> 12) * 0x297A2D39u;
        hash ^= hash >> 15;
        const float angle = static_cast<float>(hash & 0xFFFF) * (6.2831853f / 65536.0f);
        slopes[i] = {std::cos(angle), std::sin(angle)};
    }
    wgpu::TextureDescriptor descriptor;
    descriptor.label = "Water slopes";
    descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    descriptor.size = {SIZE, SIZE, 1};
    descriptor.format = wgpu::TextureFormat::RG32Float;
    const wgpu::Texture texture = device.CreateTexture(&descriptor);
    wgpu::TexelCopyTextureInfo target;
    target.texture = texture;
    wgpu::TexelCopyBufferLayout layout;
    layout.bytesPerRow = SIZE * sizeof(slopes[0]);
    layout.rowsPerImage = SIZE;
    device.GetQueue().WriteTexture(&target, slopes.data(), slopes.size() * sizeof(slopes[0]), &layout, &descriptor.size);
    s_slopes = texture.CreateView();
}

void createPipeline(const gfx::DrawContext& context) {
    wgpu::VertexAttribute position;
    position.format = wgpu::VertexFormat::Float32x4;
    position.offset = 0;
    position.shaderLocation = 0;
    wgpu::VertexBufferLayout vertices;
    vertices.arrayStride = sizeof(WaterPoint);
    vertices.stepMode = wgpu::VertexStepMode::Vertex;
    vertices.attributeCount = 1;
    vertices.attributes = &position;
    s_pipeline = host::createOverlayPipeline(context, "Water", kShader, "fs", host::OverlayTarget::Colors, &vertices,
                                             wgpu::CompareFunction::GreaterEqual);
    s_layoutKey = context.layout.key;
    if (s_sampler == nullptr) {
        wgpu::SamplerDescriptor sampler;
        sampler.magFilter = wgpu::FilterMode::Linear;
        sampler.minFilter = wgpu::FilterMode::Linear;
        s_sampler = context.device.CreateSampler(&sampler);
        createSlopes(context.device);
    }
}

void drawWater(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
               void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        createPipeline(context);
    }
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    std::array<wgpu::BindGroupEntry, 8> entries;
    entries[0].binding = 0;
    entries[0].buffer = context.uniformBuffer;
    entries[0].offset = frame.uniforms.offset;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1;
    entries[1].textureView = frame.color;
    entries[2].binding = 2;
    entries[2].textureView = frame.depth;
    entries[3].binding = 3;
    entries[3].sampler = s_sampler;
    entries[4].binding = 4;
    entries[4].textureView = frame.mirrorColor;
    entries[5].binding = 5;
    entries[5].textureView = frame.mirrorDepth;
    entries[6].binding = 6;
    entries[6].textureView = frame.surface;
    entries[7].binding = 7;
    entries[7].textureView = s_slopes;
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = s_pipeline.GetBindGroupLayout(0);
    descriptor.entryCount = entries.size();
    descriptor.entries = entries.data();
    if (!host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    pass.SetPipeline(s_pipeline);
    pass.SetBindGroup(0, context.device.CreateBindGroup(&descriptor));
    pass.SetVertexBuffer(0, context.vertexBuffer, frame.points.offset, frame.points.size);
    pass.Draw(frame.count);
}

} // namespace

void start() {
    gfx::DrawTypeDescriptor draw;
    draw.label = "Water";
    draw.draw = &drawWater;
    s_drawType = gfx::register_draw_type(draw);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    s_frames = {};
    forgetPictures();
    s_pipeline = nullptr;
    s_sampler = nullptr;
    s_slopes = nullptr;
}

bool beginMirror(float width, float height, const WaterMirror& mirror) {
    s_mirrorPicture = {};
    uint32_t pictureWidth = 0, pictureHeight = 0;
    AuroraGetRenderSize(&pictureWidth, &pictureHeight);
    // Half as fine as the picture: the waves blur it anyway
    const auto toPixels = [](float share, uint32_t size) {
        return std::max(static_cast<uint32_t>(0.5f * share * static_cast<float>(size)), 16u);
    };
    const uint32_t mirrorWidth = toPixels(width, pictureWidth), mirrorHeight = toPixels(height, pictureHeight);
    if (!gfx::create_pass(mirrorWidth, mirrorHeight)) {
        return false;
    }
    s_mirror = mirror;
    GXSetViewport(0.0f, 0.0f, static_cast<float>(mirrorWidth), static_cast<float>(mirrorHeight), 0.0f, 1.0f);
    GXSetProjectionFull(mirror.projection);
    return true;
}

void endMirror() {
    if (!gfx::resolve_pass({.color = true, .depth = true}, s_mirrorPicture) || s_mirrorPicture.color == nullptr ||
        s_mirrorPicture.depth == nullptr) {
        s_mirrorPicture = {};
    }
}

bool beginOriginal(float width, float height, const float (&projection)[4]) {
    s_originalPicture = {};
    uint32_t pictureWidth = 0, pictureHeight = 0;
    AuroraGetRenderSize(&pictureWidth, &pictureHeight);
    const uint32_t w = std::max(static_cast<uint32_t>(width * static_cast<float>(pictureWidth)), 16u);
    const uint32_t h = std::max(static_cast<uint32_t>(height * static_cast<float>(pictureHeight)), 16u);
    if (!gfx::create_pass(w, h)) {
        return false;
    }
    float matrix[4][4] = {};
    matrix[0][0] = projection[0];
    matrix[1][1] = projection[1];
    matrix[2][2] = projection[2];
    matrix[2][3] = projection[3];
    matrix[3][2] = -1.0f;
    GXSetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f);
    GXSetProjectionFull(matrix);
    return true;
}

void endOriginal() {
    if (!gfx::resolve_pass({.color = true}, s_originalPicture)) {
        s_originalPicture = {};
    }
}

void forgetPictures() {
    s_mirrorPicture = {};
    s_originalPicture = {};
}

bool draw(const host::NormalizedView& picture, const WaterView& view, const WaterPoint* points, uint32_t count) {
    const gfx::ResolvedTargets mirror = std::exchange(s_mirrorPicture, {});
    const gfx::ResolvedTargets surface = std::exchange(s_originalPicture, {});
    if (picture.isEmpty() || count == 0) {
        return true;
    }
    gfx::ResolvedTargets scene;
    if (!gfx::resolve_pass({.color = true, .depth = true}, scene) || scene.color == nullptr || scene.depth == nullptr) {
        return false;
    }
    Uniforms uniforms = {};
    uniforms.view = host::toUniforms(picture, scene.width, scene.height);
    std::memcpy(uniforms.toView, view.toView, sizeof(uniforms.toView));
    std::copy(std::begin(view.eye), std::end(view.eye), uniforms.eye);
    std::copy(std::begin(view.light), std::end(view.light), uniforms.light);
    std::copy(std::begin(view.shallow), std::end(view.shallow), uniforms.shallow);
    std::copy(std::begin(view.deep), std::end(view.deep), uniforms.deep);
    std::copy(std::begin(view.fogColor), std::end(view.fogColor), uniforms.fogColor);
    uniforms.murk = view.murk;
    uniforms.skyTint = view.skyTint;
    uniforms.glints = view.glints;
    std::copy(std::begin(view.toSun), std::end(view.toSun), uniforms.toSun);
    std::copy(std::begin(view.sunLight), std::end(view.sunLight), uniforms.sunLight);
    std::memcpy(uniforms.ripples, view.ripples, sizeof(uniforms.ripples));
    std::memcpy(uniforms.swimmers, view.swimmers, sizeof(uniforms.swimmers));
    uniforms.rippleCount = static_cast<uint32_t>(view.rippleCount);
    uniforms.swimmerCount = static_cast<uint32_t>(view.swimmerCount);
    uniforms.swell = view.swell;
    uniforms.level = view.level;
    if (mirror.color != nullptr) {
        std::memcpy(uniforms.toMirror, s_mirror.toMirror, sizeof(uniforms.toMirror));
        uniforms.heightScale = s_mirror.heightScale;
    }
    uniforms.hasSurface = surface.color != nullptr ? 1.0f : 0.0f;
    std::copy(std::begin(view.skyColor), std::end(view.skyColor), uniforms.skyColor);
    uniforms.dabs = view.dabs;
    uniforms.surfRate = view.surfRate;
    uniforms.surfReach = view.surfReach;
    uniforms.rain = view.rain;
    uniforms.time = view.time;
    setWaves(uniforms, view.time, view.pace);
    uniforms.fogStart = view.fogStart;
    uniforms.fogEnd = view.fogEnd;
    uniforms.fogType = static_cast<uint32_t>(view.fogType);
    uniforms.pictureSize[0] = static_cast<float>(scene.width);
    uniforms.pictureSize[1] = static_cast<float>(scene.height);

    const uint32_t index = s_nextFrame++ % s_frames.size();
    Frame& frame = s_frames[index];
    frame.color = scene.color;
    frame.depth = scene.depth;
    frame.mirrorColor = mirror.color != nullptr ? mirror.color : scene.color;
    frame.mirrorDepth = mirror.color != nullptr ? mirror.depth : scene.depth;
    frame.surface = surface.color != nullptr ? surface.color : scene.color;
    frame.view = picture;
    frame.count = count;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    frame.points = gfx::push_verts(reinterpret_cast<const uint8_t*>(points), count * sizeof(points[0]), 4);
    return frame.uniforms.size != 0 && frame.points.size != 0 && gfx::push_custom_draw(s_drawType, &index, sizeof(index));
}

} // namespace water
} // namespace monado
