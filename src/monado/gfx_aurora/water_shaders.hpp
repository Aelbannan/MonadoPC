#pragma once

// The shaders of water.cpp. Each kind of water has its own `getWater`, put between what all of them share.

namespace monado {
namespace water {

// What all water has: the sheet, its shores, and what is mirrored in it or below it. Needs the shader of haze.hpp.
inline constexpr const char* kCommon = R"(
struct Wave { // see water.cpp
    number: vec2f,
    phase: f32,
    share: f32,
    slope: vec2f,
    push: vec2f,
}
struct Fall {
    line: vec4f,
    width: f32,
    level: f32,
    height: f32,
    seed: f32,
    color: vec3f,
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
    haze: Haze,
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
    surfRun: f32,
    surfRate: f32,
    surfReach: f32,
    rain: f32,
    foam: f32,
    toPixels: vec2f,
    mirror: f32,
    floorEnd: f32,
    wind: vec2f,
    broad: f32,
    fallCount: u32,
    current: vec2f, // see WaterView
    carried: vec2f,
    stir: f32,
    hasWalls: f32,
    wallCorner: vec2f,
    reflections: f32,
    dazzle: f32,
    isRiver: f32, // 1 or 0
    unused: f32,
    ripples: array<vec4f, 40>,
    swimmers: array<vec4f, 8>,
    smallWaves: array<Wave, 26>,
    swells: array<Wave, 7>,
    falls: array<Fall, 24>, // WATER_FALLS
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var picture: texture_2d<f32>;
@group(0) @binding(2) var pictureDepth: texture_2d<f32>;
@group(0) @binding(3) var pictureSampler: sampler;
@group(0) @binding(4) var mirrorPicture: texture_2d<f32>;
@group(0) @binding(5) var mirrorDepth: texture_2d<f32>;
@group(0) @binding(6) var originalSurface: texture_2d<f32>;
@group(0) @binding(7) var slopes: texture_2d<f32>;
@group(0) @binding(14) var wallDistances: texture_2d<f32>; // of the WallMap
// What fsCoarse draws, for fsFill
@group(0) @binding(8) var coarseColor: texture_2d<f32>;
@group(0) @binding(9) var coarseWet: texture_2d<f32>;
// What fsMirrored draws: the mirrored picture for what is blurred. Samples far apart in the large one take long
@group(0) @binding(10) var softScenery: texture_2d<f32>;
@group(0) @binding(11) var softSky: texture_2d<f32>;
@group(0) @binding(12) var softHaze: texture_2d<f32>;

struct Point {
    @builtin(position) position: vec4f,
    @location(0) world: vec3f,
    @location(1) level: f32, // of the middle of the waves
    @location(2) added: f32, // see WaterPoint
    @location(3) steep: f32,
}

const FROTH_HEIGHT = 0.22; // of the highest froth on enhanced water, see getFrothAt
const SURF_HEIGHT = 0.9; // more than any wave runs up the beach, see surfReach

// How far the drawn sheet is above the middle of the waves: at their tops, or a bit below the camera. At least as high
// as the surf runs up the beach.
fn getLift(level: f32) -> f32 {
    return clamp(0.6 * (u.eye.y - level), 0.0, max(1.5 * u.swell, max(select(0.0, SURF_HEIGHT, u.surfReach > 0.0), select(0.0, FROTH_HEIGHT, u.stir > 0.0 && u.hasWalls > 0.0))));
}

@vertex fn vs(@location(0) corner: vec4f, @location(1) steep: f32) -> Point {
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
    out.steep = steep;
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

fn getDistance(raw: f32) -> f32 {
    return select(1e5, u.projection.w / (u.projection.z - raw), raw > 0.0);
}

// The four pixels of a coarse picture around one of the whole picture
struct Texels {
    corner: vec2f,
    part: vec2f, // of the way to the next ones
}

fn getTexels(pixel: vec2f) -> Texels {
    let place = pixel / u.toPixels - 0.5;
    return Texels(floor(place), fract(place));
}

fn getTexel(texels: Texels, i: i32) -> vec2i {
    // Not from the half of another player
    let first = vec2i(ceil(u.rect.xy / u.toPixels - 0.5));
    let last = vec2i(floor((u.rect.xy + u.rect.zw) / u.toPixels - 0.5));
    return clamp(vec2i(texels.corner) + vec2i(i & 1, i >> 1), first, last);
}

// How much to take from one of them: mostly from those that show the same thing, which is `toOwn` away
fn getShare(texels: Texels, i: i32, toOwn: f32) -> f32 {
    let place = (vec2f(getTexel(texels, i)) + 0.5) * u.toPixels;
    let there = getDistance(textureLoad(pictureDepth, vec2i(place), 0).r);
    let sameness = 1.0 / (1.0 + pow(abs(there - toOwn) / (0.03 * toOwn), 4.0));
    let shares = mix(1.0 - texels.part, texels.part, vec2f(f32(i & 1), f32(i >> 1)));
    return (shares.x * shares.y + 1e-3) * (sameness + 1e-4);
}

fn getFog(distance: f32) -> f32 {
    return getFogBetween(distance, u.fogStart, u.fogEnd, u.fogType);
}

// With the fog and the haze in front of the water. `shown` is how much of the color is from the picture of the scenery,
// which has its haze already.
fn getDistant(color: vec3f, distance: f32, shown: vec3f) -> vec3f {
    let fog = getFog(distance);
    let more = getMissing(getHaze(u.haze, distance), fog);
    return mix(mix(color, u.fogColor, fog), u.haze.color, more * (1.0 - shown));
}

// How far a point is over the large waves.
fn getHeightOver(point: vec3f, level: f32, swell: f32, groups: f32) -> f32 {
    return point.y - level - swell * getSwellHeight(point.xz, groups);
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
            let strength = ripple.w * exp(-0.9 * ripple.z) * (1.0 - smoothstep(3.0, 4.0, ripple.z)) * smoothstep(0.0, 0.25, ripple.z);
            let bell = strength * exp(-along * along);
            sum += vec3f(bell * cos(2.6 * along),
                         way / max(far, 0.01) * bell * -(2.6 * sin(2.6 * along) + 2.0 * along * cos(2.6 * along)));
        }
    }
    return sum;
}

fn getFallSize(fall: Fall) -> f32 {
    // Those of Makna Forest are almost 300 m high
    return clamp(0.35 + fall.height / 90.0, 0.4, 1.6) + max(fall.height - 185.0, 0.0) / 25.0;
}

struct Landing {
    foam: f32,
    ripples: vec3f, // as in getRipples
}

// Where waterfalls land in the water: thick foam that breaks up on its way out, and low waves around it.
fn getLanding(place: vec2f, level: f32, pixel: f32) -> Landing {
    var landing = Landing(0.0, vec3f(0.0));
    for (var i = 0u; i < u.fallCount; i++) {
        let fall = u.falls[i];
        let line = fall.line.zw - fall.line.xy;
        let length2 = max(dot(line, line), 1e-4);
        let along = dot(place - fall.line.xy, line) / length2;
        // How much it stirs the water, less at both ends
        let size = getFallSize(fall) * mix(1.0, 0.45, smoothstep(0.15, 0.55, abs(along - 0.5)));
        let way = place - fall.line.xy - clamp(along, 0.0, 1.0) * line;
        let toLine = length(way);
        let out = max(toLine - fall.width, 0.0);
        if (fall.height < 0.0 || abs(level - fall.level) > 0.5 || out > 42.0 * size) {
            continue;
        }
        let outward = way / max(toLine, 0.01);
        // Moves away from the line
        var moving = vec2f(along * sqrt(length2), toLine);
        let eddy = getWaves(moving, 11.0, vec2f(1.0, 0.0), vec2f(0.0, -0.0625), pixel);
        moving += 2.2 * eddy.zy * vec2f(1.0, -1.0); // it swirls
        let large = getWaves(moving, 4.6, vec2f(1.0, 0.0), vec2f(0.0, -0.15625), pixel);
        let torn = moving + 0.5 * large.yz;
        let middle = getWaves(torn, 1.9, vec2f(1.0, 0.0), vec2f(0.03125, -0.375), pixel);
        let small = getWaves(torn + 0.3 * middle.yz, 0.7, vec2f(1.0, 0.0), vec2f(-0.0625, -0.8125), pixel);
        // Whole at the line, then a net whose threads get thinner and break
        let near = out / size;
        let toThread = abs(middle.x + 0.55 * small.x + 0.25 * large.x);
        let thick = 0.90 * exp(-near / 4.5) + 0.20 * exp(-near / 14.0);
        // Far away the threads are too thin for the pixels. Then it is even, as white as they are on average
        let threads = 1.0 - smoothstep(thick, thick + 0.05 + 0.10 * exp(-near / 4.0), toThread);
        let net = mix(threads, min(1.9 * thick, 1.0), smoothstep(0.15, 0.6, pixel));
        let broken = smoothstep(-0.35, 0.15, large.x + 0.4 * middle.x + 1.0 * exp(-near / 9.0) - 0.022 * near);
        landing.foam = max(landing.foam, net * broken * (0.45 + 0.52 * exp(-near / 11.0)) * (1.0 - smoothstep(26.0, 42.0, near)) * (0.88 + 0.5 * small.x));
        // About 5 m long, uneven
        let phase = 1.35 * out + 1.6 * large.x - 1.76714587 * u.time; // 2 pi * 9 / 32 a second
        let strength = size * exp(-near / 12.0) * (1.0 - smoothstep(20.0, 40.0, near)) * (0.7 + large.x);
        landing.ripples += strength * vec3f(0.30 * sin(phase), 1.35 * 0.8 * cos(phase) * outward);
        landing.ripples += exp(-near / 3.0) * vec3f(0.4 * middle.x, 1.2 * (middle.z * outward + middle.y * vec2f(-outward.y, outward.x)));
    }
    landing.foam = clamp(landing.foam, 0.0, 1.0);
    return landing;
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

// How far from a character the line from a point of the ground to the camera passes, and how high there.
fn getPassing(point: vec3f, character: vec2f) -> vec2f {
    let toEye = u.eye - point;
    let toCharacter = character - point.xz;
    let part = clamp(dot(toCharacter, toEye.xz) / max(dot(toEye.xz, toEye.xz), 1e-4), 0.0, 1.0);
    return vec2f(length(part * toEye.xz - toCharacter), part * toEye.y);
}

// How much deeper the ground gets around a point of it for each meter, in x and z, and how much higher it is there than a
// plane with the slope at the point itself, `local`.
fn getWideSlope(middle: vec3f, local: vec2f) -> vec3f {
    // The plane through the point that fits best to those around it, also if some of them are hidden. A bit of `local` for where none is good
    var xx = 0.3;
    var xz = 0.0;
    var zz = 0.3;
    var right = -0.3 * local;
    // Who could be in front of the points around it. More than two so close to each other make no difference
    var near = array<vec2f, 2>();
    var nearCount = 0u;
    // A wave that runs far over flat ground needs more of it, or its front would have corners
    let size = select(1.0, 1.7, u.surfRun > 0.0);
    var higher = 0.0;
    var total = 1.0;
    for (var i = 0u; i < u.swimmerCount && nearCount < 2u; i++) {
        let passing = getPassing(middle, u.swimmers[i].xy);
        if (passing.x < 3.5 && passing.y < 3.5) {
            near[nearCount] = u.swimmers[i].xy;
            nearCount++;
        }
    }
    for (var i = 0; i < 6; i++) {
        let angle = f32(i) * 1.0471976;
        let offset = select(1.1, 1.8, i % 2 == 0) * size * vec3f(cos(angle), 0.0, sin(angle));
        let there = u.eye + getGround(getPixel(middle + offset));
        let way = there - middle;
        // Not what stands on the ground
        let uneven = way.y + dot(local, way.xz);
        var share = (1.0 - smoothstep(0.08, 0.25, uneven)) * smoothstep(-0.60, -0.35, uneven);
        for (var k = 0u; k < nearCount; k++) { // fades out before the character covers the point, which would be a step
            let passing = getPassing(middle + offset, near[k]);
            share *= max(smoothstep(0.9, 1.7, passing.x), smoothstep(1.9, 2.6, passing.y));
        }
        share *= 1.0 - smoothstep(3.0 * size, 5.0 * size, length(way.xz));
        higher += share * uneven;
        total += share;
        xx += share * way.x * way.x;
        xz += share * way.x * way.z;
        zz += share * way.z * way.z;
        right += share * way.y * way.xz;
    }
    return vec3f(-vec2f(zz * right.x - xz * right.y, xx * right.y - xz * right.x) / max(xx * zz - xz * xz, 1e-6), higher / total);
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
const SOFT_SAMPLES = 8; // of softScenery and softSky, each of which covers some of the mirrored picture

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
// `distance` is that of the water, whose own haze comes on top.
fn getFullMirrored(start: vec3f, direction: vec3f, distance: f32, withSky: bool) -> vec4f {
    let size = vec2f(textureDimensions(mirrorPicture));
    // How far away something is that is mirrored there: the first thing that the way passes behind, or nothing but the sky.
    // To look only where the way ends would find the sky over a cliff that is close.
    var way = 1e4;
    var place = vec2f(0.0);
    var before = 0.0;
    var next = 2.0;
    var isFound = false;
    var isSeen = false; // any of the way
    for (var i = 0; i < 12; i++) {
        let tried = select(next, 0.5 * (before + way), isFound);
        let p = vec4f(start + direction * tried, 1.0);
        let point = vec3f(dot(u.toMirror[0], p), dot(u.toMirror[1], p), dot(u.toMirror[2], p));
        if (point.z > -0.1) {
            break;
        }
        isSeen = true;
        let ndc = u.projection.xy * point.xy / -point.z;
        let there = clamp((vec2f(ndc.x, -ndc.y) * 0.5 + 0.5) * size, vec2f(0.5), size - 0.5);
        if (-point.z > getMirrorDistance(vec2i(there), size)) {
            isFound = true;
            way = tried;
            place = there;
        } else {
            before = tried;
            if (!isFound) {
                place = there;
                next *= 2.6;
                if (next > 1e4) {
                    break;
                }
            }
        }
    }
    if (!isSeen) {
        return vec4f(0.0);
    }
    let softness = size.y * mix(0.0205, 0.010, u.mirror) * clamp(way / 20.0, 0.15, 1.0);
    var scenery = vec4f(0.0);
    var sky = vec4f(0.0);
    var hazy = vec2f(0.0);
    var turned = vec2f(1.0, 0.0);
    for (var i = 0; i < SOFT_SAMPLES; i++) {
        let offset = sqrt((f32(i) + 0.5) / f32(SOFT_SAMPLES)) * softness * turned;
        turned = turnOn(turned);
        scenery += textureSampleLevel(softScenery, pictureSampler, (place + offset) / size, 0.0);
        if (withSky) {
            sky += textureSampleLevel(softSky, pictureSampler, (place + offset) / size, 0.0);
        }
        if (u.haze.most > 0.0) {
            hazy += textureSampleLevel(softHaze, pictureSampler, (place + offset) / size, 0.0).xy;
        }
    }
    // The haze of the scenery, without what lies in front of the water, which gets that later
    hazy /= max(scenery.a, 1e-4);
    let haze = getMissing(hazy.x, max(hazy.y, getHaze(u.haze, distance)));
    let color = sky.rgb + mix(scenery.rgb, u.haze.color * scenery.a, haze);
    let amount = sky.a + scenery.a;
    return vec4f(color / max(amount, 1e-4), amount / f32(SOFT_SAMPLES));
}

struct Full {
    @builtin(position) position: vec4f,
}
@vertex fn vsFull(@builtin(vertex_index) i: u32) -> Full {
    return Full(vec4f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0, 0.0, 1.0));
}

struct Mirrored { // all premultiplied
    @location(0) scenery: vec4f, // with its fog
    @location(1) sky: vec4f,
    @location(2) haze: vec4f, // of the scenery: how much it should have in x, and its fog in y
}
// The mirrored picture, half as large
@fragment fn fsMirrored(in: Full) -> Mirrored {
    let size = textureDimensions(mirrorPicture);
    var result = Mirrored(vec4f(0.0), vec4f(0.0), vec4f(0.0));
    for (var i = 0u; i < 4u; i++) {
        let texel = min(2u * vec2u(in.position.xy) + vec2u(i & 1u, i >> 1u), size - 1u);
        let away = getMirrorDistance(vec2i(texel), vec2f(size));
        if (away >= 1e6) {
            continue;
        }
        let color = textureLoad(mirrorPicture, texel, 0).rgb;
        if (away >= SKY_DISTANCE) {
            result.sky += 0.25 * vec4f(color, 1.0);
        } else {
            let fog = getFog(away);
            result.scenery += 0.25 * vec4f(mix(color, u.fogColor, fog), 1.0);
            result.haze += 0.25 * vec4f(getHaze(u.haze, away), fog, 0.0, 0.0);
        }
    }
    return result;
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

// The wave that runs up the beach and back, `reach` high, at a place that is so high over the sea.
fn getRun(place: vec2f, high: f32, reach: f32) -> Run {
    let shift = 0.45 * getWaves(place, 21.0, vec2f(0.8, 0.6), vec2f(0.0), 0.0).x;
    let time = u.time * u.surfRate + shift + 16.0;
    let number = floor(time);
    let part = time - number;
    let top = reach * getWaveSize(number);
    var level = 0.0;
    if (part < RISE) {
        level = top * sin(1.5707963 * part / RISE);
    } else {
        level = top * (0.5 + 0.5 * cos(3.1415927 * (part - RISE) / (1.0 - RISE)));
    }
    // Since when the water is gone, of this wave and the one before it
    var wet = 0.0;
    for (var i = 0; i < 2; i++) {
        let height = reach * getWaveSize(number - f32(i));
        let left = RISE + (1.0 - RISE) * acos(clamp(2.0 * high / height - 1.0, -1.0, 1.0)) / 3.1415927;
        let since = (part + f32(i) - left) / u.surfRate;
        if (since > 0.0) {
            wet = max(wet, (1.0 - smoothstep(1.0, 9.0, since)) * smoothstep(0.0, 0.12 * reach, height - high));
        }
    }
    let fresh = smoothstep(0.0, 0.7 * RISE, part) * (1.0 - smoothstep(RISE, 0.95, part));
    return Run(level, wet, fresh);
}

// Where the view meets the waves, between two distances from the camera. Looks at `most` points, each `step` meters.
fn findWaves(ray: vec3f, first: f32, last: f32, level: f32, swell: f32, groups: f32, step: f32, most: f32) -> f32 {
    let steps = clamp(ceil((last - first) * length(ray.xz) / step), 2.0, most);
    var low = first;
    var high = last;
    var overLow = getHeightOver(u.eye + ray * first, level, swell, groups);
    var overHigh = -1.0;
    if (overLow <= 0.0) {
        high = first;
    } else {
        for (var i = 1.0; i <= steps; i += 1.0) {
            let next = mix(first, last, i / steps);
            let over = getHeightOver(u.eye + ray * next, level, swell, groups);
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
                let over = getHeightOver(u.eye + ray * next, level, swell, groups);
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
    return high;
}

const WET_SAND = vec3f(0.80, 0.75, 0.70);

// Where the water ends on the ground, with the wave that runs up a beach.
struct Shore {
    place: vec2f,
    film: f32,  // how deep the water is, that of the wave too
    wet: f32,   // how wet the ground is
    beach: f32, // 0 where no wave runs up
    bend: vec2f,
    deeper: vec2f,
    reach: f32,
    run: Run,
}

// `around` is 0 around swimmers.
fn getShore(place: vec2f, seenBelow: vec3f, groundSide: vec3f, flatness: f32, ground: f32, around: f32, pixel: f32) -> Shore {
    var bend = vec2f(0.0);
    if (ground < 3.0 && ground > -1.0) {
        let wide = 3.6 * vec2f(getWaves(place, 8.3, vec2f(0.8, 0.6), vec2f(0.0, 0.03125), pixel).x,
                               getWaves(place, 9.1, vec2f(-0.28, 0.96), vec2f(0.03125, 0.0), pixel).x);
        let narrow = 0.9 * vec2f(getWaves(place + wide, 2.7, vec2f(0.6, -0.8), vec2f(0.03125, 0.03125), pixel).x,
                                 getWaves(place + wide, 3.1, vec2f(0.96, 0.28), vec2f(0.0, -0.03125), pixel).x);
        bend = around * (wide + narrow);
    }
    // How much deeper the ground gets that way, for each meter. Measured over a few meters, so that the wave has no cuts
    // where the flat pieces of the ground meet
    var reach = u.surfReach;
    var run = Run(0.0, 0.0, 0.0);
    var deeper = vec2f(0.0);
    var film = ground; // how deep the water is, that of the wave on the beach too
    // Nothing runs up the sides of rocks
    let beach = select(0.0, flatness * (1.0 - smoothstep(1.0, 1.8, ground)), u.surfReach > 0.0);
    if (beach > 0.0 && ground > -SURF_HEIGHT) {
        let local = groundSide.xz / select(groundSide.y, 1e-6, abs(groundSide.y) < 1e-6);
        let wide = getWideSlope(seenBelow, local);
        deeper = wide.xy;
        let high = -ground + select(0.0, wide.z, u.surfRun > 0.0) + 0.95 * min(length(deeper), 0.12) * dot(bend, vec2f(0.7071));
        if (u.surfRun > 0.0) {
            reach = clamp(length(deeper) * u.surfRun, 0.2 * reach, reach);
        }
        run = getRun(place, high, reach);
        film = mix(ground, run.level - high, beach);
    }
    let wet = max(run.wet, smoothstep(-0.02, 0.0, film)) * flatness * (1.0 - smoothstep(0.10, 0.45, ground));
    return Shore(place, film, wet, beach, bend, deeper, reach, run);
}

const FOAM = vec3f(1.75, 1.85, 1.9);

// Foam where the water ends: a seam and lines that run to the shore, `own` of them, and `contact` of that around what
// stands in the water, which is `behind` meters away.
fn getEdgeFoam(place: vec2f, film: f32, behind: f32, ground: f32, own: f32, contact: f32, middle: vec3f, pixel: f32) -> f32 {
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
    let around = contact * (1.0 - smoothstep(0.03, 0.22 + 0.15 * lace.x, behind)) * smoothstep(0.3, 0.8, ground);
    return u.foam * clamp(0.62 * max(seam * own, around) * foamy + 0.5 * lines * own, 0.0, 0.8);
}

// The foam of the wave on a beach: thick at its front, torn into a net behind it that gets thinner as the water runs back.
fn getSurfFoam(shore: Shore, pixel: f32) -> f32 {
    // It rides on the wave. Less where the ground is so flat that its direction is not clear
    let onWave = shore.place + 5.0 * shore.run.level * shore.deeper / max(length(shore.deeper), 0.10);
    let wide = getWaves(onWave + 0.3 * shore.bend, 1.7, vec2f(0.6, 0.8), vec2f(0.03125, 0.0), pixel);
    let fine = getWaves(onWave + 0.25 * wide.yz, 0.62, vec2f(0.96, -0.28), vec2f(0.0, 0.03125), pixel);
    let toThread = abs(wide.x + 0.55 * fine.x);
    let across = shore.film / shore.reach;
    let front = 1.0 - smoothstep(0.05, 0.30, across + 0.20 * fine.x);
    let behindFront = (1.0 - smoothstep(0.15, 1.5, across)) * shore.run.fresh;
    let threads = 1.0 - smoothstep(0.03 + 0.10 * behindFront, 0.08 + 0.14 * behindFront, toThread);
    return max(front * (0.35 + 0.65 * shore.run.fresh), 0.75 * threads * behindFront) * shore.beach;
}

struct Bottom {
    color: vec3f,
    depth: f32, // straight down
    path: f32,  // along the view
}

// What is under the water at a pixel. The waves shift it by `bent`.
fn getBottom(position: vec2f, bent: vec2f, place: vec2f, view: vec3f, far: f32, perMeter: f32, film: f32, murky: f32,
             shade: vec3f, pixel: f32) -> Bottom {
    let refraction = bent * u.projection.xy * 0.5 * u.rect.zw / (far * perMeter);
    var source = clamp(position + refraction, u.rect.xy + 0.5, u.rect.xy + u.rect.zw - 0.5);
    var path = max(getDistance(textureLoad(pictureDepth, vec2i(source), 0).r) / perMeter - far, 0.0);
    if (path <= 0.02) { // that is in front of the water
        source = position;
        path = max(getDistance(textureLoad(pictureDepth, vec2i(position), 0).r) / perMeter - far, 0.0);
    }
    // Also a thin wave has the color of the water
    let depth = max(path * abs(view.y), max(film, 0.0)) + 0.65 * smoothstep(0.0, 0.22, film) * mix(0.3, 1.0, murky);
    // Soft, as if painted through a layer of color
    var color = getSoftColor(source, 0.007 * u.rect.w * smoothstep(0.0, 0.12, film) * murky) * shade;
    // The waves bundle the light into a net of lines on the ground
    let netPixel = pixel * (1.0 + path / far);
    let netShare = smoothstep(0.05, 0.5, depth) * exp(-0.35 * depth) * (1.0 - smoothstep(0.12, 0.45, netPixel / 1.3));
    if (netShare > 0.02) {
        let onGround = place - view.xz * path - u.carried;
        let netA = getWaves(onGround, 1.9, vec2f(0.8, 0.6), vec2f(0.0625, 0.03125), netPixel);
        let netB = getWaves(onGround + 0.3 * netA.yz, 1.3, vec2f(-0.28, 0.96), vec2f(-0.03125, 0.0625), netPixel);
        let net = pow(1.0 - smoothstep(0.0, 0.34, abs(netA.x + netB.x)), 2.0);
        color *= 1.0 + (netShare - 0.02) * 0.15 * (net - 0.16);
    }

    return Bottom(color, depth, path);
}

const TO_BRIGHTNESS = vec3f(0.3, 0.59, 0.11);

// The sparkle of the water of the game itself: what is brighter or darker than around it.
struct Sparkle {
    more: vec3f, // than around it
    relative: f32,
    isThere: f32,
}

// `across` is the size of a pixel on the water, the smaller one of both ways.
fn getSparkle(place: vec2f, level: f32, across: f32) -> Sparkle {
    let reach = 0.9 + 10.0 * across;
    let middlePoint = toViewSpace(vec4f(place.x, level, place.y, 1.0));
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
    let usual = dot(around, TO_BRIGHTNESS);
    let relative = dot(here, TO_BRIGHTNESS) / max(usual, 0.02);
    let isThere = smoothstep(0.02, 0.10, usual);
    return Sparkle(max(here - 1.25 * around, vec3f(0.0)), relative, isThere);
}

// The way of the sun over the water. A high one would only shine right below the camera
fn getSunlight(slope: vec2f, view: vec3f, inSun: f32) -> vec3f {
    let sunFar = length(u.toSun.xz);
    let sunFlat = select(vec2f(1.0, 0.0), u.toSun.xz / max(sunFar, 1e-4), sunFar > 1e-4);
    let sunHeight = clamp(u.toSun.y, 0.08, 0.34);
    let toSun = vec3f(sunFlat * sqrt(1.0 - sunHeight * sunHeight), sunHeight).xzy;
    let half = (toSun + view) / max(length(toSun + view), 1e-4);
    let glitterNormal = normalize(vec3f(-1.5 * slope.x, 1.0, -1.5 * slope.y));
    let facing = max(dot(glitterNormal, half), 0.0);
    // Only towards the horizon: right below the camera it would be a gray patch
    return u.sunLight * pow(facing, 40.0) * (0.22 + 1.3 * inSun) * (1.0 - 0.7 * u.rain) * (1.0 - smoothstep(0.10, 0.34, view.y));
}

struct Water {
    @location(0) color: vec4f, // its alpha is how much of the scene it hides
    @location(1) wet: vec4f,   // in x, how wet the sand is where there is no water
}
)";

// What the current does at rocks and banks, for all but seas.
inline constexpr const char* kFroth = R"(
// From a place on the water to the closest rock or bank, in meters. Beyond 17 meters it grows
// faster than that, up to 60, so that nothing shows where the map ends.
// Not `level`: Metal has a function of that name.
fn getWallDistance(place: vec2f, surface: f32) -> f32 {
    const SIZE = 384.0; // of a WallMap, in meters
    const REACH = 24.0;
    let part = (place - u.wallCorner) / SIZE;
    let toEdge = max(abs(part.x - 0.5), abs(part.y - 0.5));
    if (u.hasWalls == 0.0 || toEdge > 0.5 || abs(surface - u.level) > 0.5) {
        return 60.0;
    }
    let known = textureSampleLevel(wallDistances, pictureSampler, part, 0.0).r;
    return known * REACH + 36.0 * max(smoothstep(0.7, 1.0, known), smoothstep(0.38, 0.45, toEdge));
}

// Froth on rough water: thick and white at walls, a net that tears further out, and loose rafts of it in between.
// `place` moves with the current, and `toWall` is the distance to the closest one in meters.
fn getFroth(place: vec2f, toWall: f32, lumps: f32, pixel: f32) -> f32 {
    if (u.stir <= 0.0) {
        return 0.0;
    }
    let speed = length(u.current);
    let wide = getWaves(place, 31.0, vec2f(0.6, 0.8), vec2f(0.0, 0.03125), pixel).x;
    // It washes to and fro
    let wash = 0.5 + 0.5 * sin(0.98174770 * u.time + 7.0 * wide + 3.0 * lumps); // 2 pi * 5 / 32 a second
    // Wider far away, where it would be less than a pixel high
    let near = toWall / ((0.9 + 1.3 * wash) * (0.6 + 0.6 * u.stir) * (1.0 + 0.9 * lumps) + 4.0 * min(pixel, 2.5));
    let atWall = exp(-1.1 * near * near);
    // More of it where the water is fast
    let raft = smoothstep(-0.14, 0.38, wide + 0.45 * lumps + 0.05 * min(speed, 4.0)) * min(u.stir, 1.5) *
               (0.75 + 0.12 * min(speed, 4.0)) * (1.0 - smoothstep(0.8, 3.0, pixel));
    let thick = 0.42 * atWall + 0.13 * exp(-0.5 * near) + 0.09 * raft;
    if (thick < 0.03) {
        return 0.0;
    }
    let large = getWaves(place, 4.1, vec2f(0.8, -0.6), vec2f(0.0625, 0.03125), pixel);
    let torn = place + 0.7 * large.yz;
    let middle = getWaves(torn, 1.7, vec2f(0.6, 0.8), vec2f(0.0625, -0.09375), pixel);
    let small = getWaves(torn + 0.3 * middle.yz, 0.62, vec2f(-0.28, 0.96), vec2f(-0.125, 0.15625), pixel);
    let toThread = abs(middle.x + 0.55 * small.x + 0.25 * large.x);
    let threads = 1.0 - smoothstep(thick, thick + 0.07, toThread);
    // Far away the threads are too thin for the pixels
    let net = mix(threads, min(1.9 * thick, 1.0), smoothstep(0.15, 0.6, pixel));
    let broken = smoothstep(-0.30, 0.15, large.x + 0.4 * middle.x + 0.6 * lumps + 0.75 * atWall);
    return min(net * broken * smoothstep(0.03, 0.09, thick) * mix(0.55, 1.1, atWall) * (0.9 + 0.4 * small.x), 1.0);
}
)";

// Lakes, rivers and pools.
inline constexpr const char* kLake = R"(
// Many waves that run with the wind, from 11 meters down to 5 centimeters long, with pointed crests. The height of all
// together is in x, about -1 to 1, and their slope in yz.
fn getSmallWaves(start: vec2f, pixel: f32) -> vec3f {
    var place = start;
    var sum = vec3f(0.0);
    var length = 11.0;
    var weight = 0.0;
    for (var i = 0; i < 26; i++) {
        let strength = 1.0 - smoothstep(0.15, 0.5, pixel / length);
        if (strength <= 0.0) {
            break;
        }
        let wave = u.smallWaves[i];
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

// How much of the swell there is: little where the ground is close, around swimmers, and far away.
fn getCalm(place: vec2f, ground: f32, far: f32) -> f32 {
    var calm = mix(0.14, 1.0, smoothstep(0.0, 2.5, ground)) * (1.0 - smoothstep(0.35 * SWELL_END, SWELL_END, far));
    for (var i = 0u; i < u.swimmerCount; i++) {
        calm *= mix(1.0, mix(0.12, 1.0, smoothstep(1.0, 6.0, length(place - u.swimmers[i].xy))), u.swimmers[i].z);
    }
    return calm;
}

// Strokes of paint that point where a current flows, and move with `place`.
fn getStreaks(place: vec2f, lumps: f32, pixel: f32) -> f32 {
    let speed = length(u.current);
    let seen = 1.0 - smoothstep(0.08, 0.40, pixel);
    if (speed < 0.1 || seen <= 0.0) {
        return 0.0;
    }
    let along = u.current / speed;
    let patches = getWaves(place, 17.0, vec2f(0.28, 0.96), vec2f(0.03125, 0.0), pixel).x + 0.3 * lumps;
    let amount = smoothstep(-0.25, 0.30, patches);
    // One in each square. They turn around their own middle, so nothing swings around in a bend
    const SIZE = 3.2;
    let square = vec2i(floor(place / SIZE));
    var most = 0.0;
    for (var i = 0; i < 9; i++) {
        let corner = square + vec2i(i % 3, i / 3) - 1;
        let hash = getSlope(corner);
        let other = getSlope(corner + vec2i(91, 47));
        let way = place - (vec2f(corner) + 0.5 + 0.45 * hash) * SIZE;
        let half = mix(1.1, 2.9, 0.5 + 0.5 * other.x);
        let part = dot(way, along) / half;
        if (abs(part) >= 1.0) {
            continue;
        }
        let side = dot(way, vec2f(-along.y, along.x)) + 0.16 * other.y * sin(2.2 * part + 3.0 * hash.x);
        let width = (0.075 + 0.035 * u.stir) * (0.7 + 0.5 * other.y) * (1.0 - part * part) + 0.4 * pixel;
        let line = 1.0 - smoothstep(0.35 * width, width, abs(side));
        // Some are missing, and those far away are thinner than a pixel
        let strength = smoothstep(-0.5, 0.4, hash.y) * min(0.075 / (0.075 + 0.4 * pixel) * 1.2, 1.0);
        most = max(most, line * strength * (1.0 - part * part));
    }
    return min(0.42 + 0.2 * u.stir, 0.8) * most * amount * smoothstep(0.2, 1.2, speed) * seen;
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

fn getWater(in: Point) -> Water {
    let nothing = Water(vec4f(0.0), vec4f(0.0));
    let position = in.position.xy * u.toPixels;
    let pixel = max(length(dpdx(in.world.xz)), length(dpdy(in.world.xz)));
    let dpdxOfPlace = dpdx(in.world.xz);
    let dpdyOfPlace = dpdy(in.world.xz);
    let toSheet = in.world - u.eye;
    let sheetFar = length(toSheet);
    let ray = toSheet / sheetFar;
    let view = -ray;
    let perMeter = 1.0 / (in.position.w * sheetFar); // of the view, how much of it is distance
    let pixelPlace = vec2i(position);
    let behindSheet = getDistance(textureLoad(pictureDepth, pixelPlace, 0).r) / perMeter; // along the view
    let scenery = textureLoad(picture, pixelPlace, 0).rgb;

    let seenBelow = u.eye + getGround(pixelPlace);
    let groundSide = cross(dpdx(seenBelow), dpdy(seenBelow));
    let flatness = smoothstep(0.80, 0.94, abs(groundSide.y) / max(length(groundSide), 1e-6));

    // The coarse picture has no depth buffer
    if (behindSheet < sheetFar) {
        return nothing;
    }

    // Down from the sheet until the view meets the waves
    let sheetLift = in.world.y - in.level;
    let steepness = max(-ray.y, 1e-3);
    let ground = in.level - seenBelow.y;
    let middleFar = sheetFar + sheetLift / steepness;
    let groups = getWaves(in.world.xz, 45.0, vec2f(0.8, 0.6), vec2f(0.0), pixel).x;
    let swell = u.swell * getCalm(u.eye.xz + ray.xz * middleFar, ground, middleFar) * (0.8 + 0.6 * groups);
    var far = middleFar;
    let first = max(sheetFar, middleFar - swell / steepness);
    // Dry sand is in front of all waves
    if (behindSheet < first && ground < -SURF_HEIGHT) {
        return nothing;
    }
    if (swell > 0.004 && ray.y < 0.0 && behindSheet >= first) {
        far = findWaves(ray, first, min(middleFar + swell / steepness, first + 90.0), in.level, swell, groups, 0.7, 18.0);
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
    let shore = getShore(shorePlace, seenBelow, groundSide, flatness, ground, clear, pixel);
    let film = shore.film;
    let wet = shore.wet;
    let sandShade = mix(vec3f(1.0), WET_SAND, wet);
    let isOnSand = behindSheet < far; // that is in front of the middle of the waves
    if (isOnSand) {
        if (film <= 0.0 || ground < -SURF_HEIGHT || flatness <= 0.0) {
            if (wet <= 0.0 || ground < -SURF_HEIGHT) {
                return nothing;
            }
            return Water(vec4f(0.0), vec4f(wet));
        }
        far = behindSheet;
    }
    let world = u.eye + ray * far;
    let place = world.xz;
    let distance = far * perMeter;
    let large = swell * getSwell(place, groups); // slopes in yz

    // Smaller waves on them, calmer in some places than in others
    let wind = (0.75 + 0.7 * groups) * (1.0 + 0.55 * u.stir);
    let onWater = place - u.carried; // where the current brought it from
    let middle = getWaves(onWater, 3.7, vec2f(0.6, -0.8), vec2f(0.0625, 0.0), pixel);
    let lumps = getWaves(onWater, 9.0, vec2f(0.96, 0.28), vec2f(0.03125, 0.0), pixel);
    // Painted water has no fine ripples. The current is in the phases of the waves
    let small = getSmallWaves(place + 0.8 * lumps.yz, max(pixel, 0.54));
    var ripples = getRipples(place) * (1.0 - smoothstep(0.05, 0.25, pixel));
    let dropsSeen = 1.0 - smoothstep(0.012, 0.045, pixel);
    if (u.rain > 0.0 && dropsSeen > 0.0) {
        let large = getDrops(place, 0.62, 1.25);
        // Turned, so that the squares of both do not show
        let small = getDrops(vec2f(0.8 * place.x - 0.6 * place.y, 0.6 * place.x + 0.8 * place.y), 0.41, 1.5);
        ripples += dropsSeen * (0.8 * large + 0.6 * vec3f(small.x, 0.8 * small.y + 0.6 * small.z, 0.8 * small.z - 0.6 * small.y));
    }
    let landing = getLanding(place, in.level, pixel);
    ripples += landing.ripples;
    let slope = 0.9 * large.yz + wind * (0.04 * lumps.yz + 0.06 * middle.yz + 0.085 * small.yz) + 0.13 * ripples.yz;
    let normal = normalize(vec3f(-slope.x, 1.0, -slope.y));

    // How far the ground is below the surface, along the view and straight down
    let behind = max(behindSheet - far, 0.0);
    let below = behind * abs(view.y);
    // Between the ground and the water of the game there can be a gap, with a black floor far below. That is water too
    let gap = in.added * smoothstep(3.0, 4.0, below) * (1.0 - smoothstep(0.06, 0.12, max(scenery.r, max(scenery.g, scenery.b))));
    let opacity = max(1.0 - in.added * smoothstep(2.2, 3.0, below), gap);
    if (opacity <= 0.0) {
        return nothing;
    }

    // What is under water moves with the waves. The smallest ones would tear it up
    let bending = 0.7 * large.yz + wind * (0.04 * lumps.yz + 0.10 * middle.yz) + 0.15 * wind * 0.085 * small.yz +
                  0.08 * ripples.yz;
    let inView = vec2f(dot(u.toView[0].xz, bending), -dot(u.toView[1].xz, bending));
    // Who swims stays whole and in clear water
    var toSwimmer = 1e3;
    for (var i = 0u; i < u.swimmerCount; i++) {
        toSwimmer = min(toSwimmer, length(place - u.swimmers[i].xy) + 5.0 * (1.0 - u.swimmers[i].z));
    }
    let calm = mix(0.12, 1.0, smoothstep(1.5, 4.0, toSwimmer));
    let murky = smoothstep(1.8, 4.5, toSwimmer) * noLeg;
    let bottom = getBottom(position, 0.19 * calm * inView * min(below, 2.0), place, view, far, perMeter, film, murky, sandShade, pixel);
    let path = bottom.path;
    let depth = bottom.depth;
    // The sides of the waves are brighter towards one side, so that they also show from above
    let ringTilt = 1.5 * 0.13 * dot(ripples.yz, vec2f(0.8, 0.6)); // not in steps, they would look like contour lines
    let tilt = 1.5 * dot(slope, vec2f(0.8, 0.6)) - ringTilt;
    // From high above, all of the waves in view would look like camouflage
    let contrast = 1.0 - 0.85 * smoothstep(50.0, 250.0, u.eye.y - in.level);
    let shading = mix(1.0, clamp(1.0 + ringTilt + mix(tilt, getTones(tilt + 0.25 * lumps.x, 5.0), 0.9), 0.65, 1.45), 0.4 + 0.6 * contrast);
    // Where the ground of the game ends the depth has no end, which must not make a line
    let shownDepth = mix(min(depth, 7.0), 1.0, gap);
    var tint = mix(u.shallow, u.deep, 1.0 - exp(-0.22 * shownDepth)) * shading;
    // Patches of lighter and darker paint
    let patches = lumps.x + 0.55 * middle.x;
    tint *= 1.0 + contrast * (0.22 * smoothstep(0.02, 0.22, patches) - 0.20 * smoothstep(0.05, 0.30, -patches));
    // Light comes through the tops of the waves
    tint = mix(tint, u.shallow, 0.45 * contrast * smoothstep(0.25, 1.0, large.x / max(u.swell, 0.01)));
    let clearness = exp(-u.murk * (0.30 * depth + 0.035 * path) * vec3f(1.5, 0.95, 0.85));
    let uneven = 0.030 * middle.x + 0.020 * lumps.x;
    var color = mix(getPainted(tint * u.light, uneven), bottom.color, clearness);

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
    var copied = 0.0; // how much of it is from the picture, which has its haze already
    let isFull = u.heightScale > 0.0 && abs(in.level - u.level) < 0.5;
    if (isFull) {
        let full = getFullMirrored(vec3f(place.x, u.level, place.y), mirrorWay, distance, true);
        reflection = mix(sky, full.rgb, full.a);
    } else {
        let shown = smoothstep(0.058, 0.09, share); // from above there is too little of it to see
        if (shown > 0.0) {
            let start = vec3f(dot(u.toView[0], vec4f(world, 1.0)), dot(u.toView[1], vec4f(world, 1.0)), -distance);
            let mirroredPicture = getMirrored(start, vec3f(dot(u.toView[0].xyz, mirrorWay), dot(u.toView[1].xyz, mirrorWay),
                                                           dot(u.toView[2].xyz, mirrorWay)));
            reflection = mix(sky, mirroredPicture.rgb, mirroredPicture.a * shown);
            copied = (1.0 - 0.55) * mirroredPicture.a * shown; // see below
        }
    }
    // Painted reflections are a wash of the color of the water
    reflection = mix(reflection, sky * (0.35 + 0.65 * dot(reflection, vec3f(0.3, 0.6, 0.1)) / max(dot(sky, vec3f(0.3, 0.6, 0.1)), 0.05)),
                     select(0.55, mix(0.50, 0.15, u.mirror), isFull));
    // Who wants all of the reflections also wants to see them
    let fullShine = 0.03 + 0.75 * pow(grazing, 2.2);
    let shine = select(0.75 * share, min(fullShine + u.mirror * (0.05 + 0.5 * fullShine), 0.9), isFull);
    color = mix(color, reflection, shine);
    // Light on the crests
    let crest = wind * (0.4 * lumps.x + 0.35 * middle.x + 0.5 * small.x);
    let crestLight = 0.09 * smoothstep(0.02, 0.10, crest) + 0.13 * smoothstep(0.20, 0.29, crest);
    color += sky * (contrast * crestLight + 0.25 * max(ripples.x, 0.0));

    // Light that dances on the waves: thin lines of the same width everywhere, broken up. Far away it is even, as much
    // as it is on average
    let bent = onWater + 0.35 * small.yz * 0.3 + 0.12 * middle.yz;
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
        let original = getSparkle(place, in.level, across);
        color *= mix(1.0, clamp(original.relative, 0.55, 1.35), 0.22 * contrast * original.isThere);
        // Only the brightest, in loose patches with calm water between them
        let drift = getWaves(onWater, 23.0, vec2f(0.28, -0.96), vec2f(0.0), pixel);
        let torn = onWater + 5.0 * drift.yz + 1.6 * lumps.yz;
        let spots = getWaves(torn, 13.0, vec2f(-0.6, 0.8), vec2f(0.0), pixel).x +
                    0.6 * getWaves(torn, 5.3, vec2f(0.96, -0.28), vec2f(0.03125, 0.0), pixel).x + 0.5 * drift.x;
        let sparkling = mix(0.05, 1.0, smoothstep(-0.02, 0.42, spots)) * (1.0 - 0.85 * u.rain);
        let specks = original.more * sparkling;
        let strong = original.isThere * dot(specks, TO_BRIGHTNESS);
        let onCrest = smoothstep(-0.10, 0.30, 0.6 * large.x / max(u.swell, 0.01) + 0.8 * small.x + 0.5 * middle.x);
        color += (1.35 * original.isThere * specks + 0.60 * strong) * mix(0.22, 1.0, onCrest);
        inSun = original.isThere * smoothstep(1.05, 1.6, original.relative);
    }

    color += getSunlight(slope, view, inSun);
    let seen = 1.0 - smoothstep(0.05, 0.5, pixel);
    var foam = 0.0;
    if (below < 1.6 && seen > 0.0) {
        // At a beach the foam of its wave takes the place of the other
        foam = getEdgeFoam(onWater, film, behind * length(view.xz), ground, select(1.0, 1.0 - flatness, u.surfReach > 0.0), 1.0,
                           middle, pixel) * seen * free;
        color = mix(color, u.light * FOAM, foam);
    }
    if (shore.beach > 0.0 && film > 0.0 && ground < 1.2) {
        let white = getSurfFoam(shore, pixel) * free * seen;
        foam = max(foam, white);
        color = mix(color, u.light * FOAM, 0.9 * white);
    }
    if (u.stir > 0.0) {
        let froth = getFroth(onWater, getWallDistance(place, in.level), lumps.x, pixel) * free;
        foam = max(foam, froth);
        color = mix(color, u.light * FOAM, 0.85 * froth);
    }
    // The strokes are faster than the rest of the pattern
    let streaks = getStreaks(place - 1.5 * u.carried + 0.5 * lumps.yz, lumps.x, pixel) * free;
    color = mix(color, u.light * FOAM, streaks);
    if (landing.foam > 0.0) {
        let white = landing.foam * free;
        color = mix(color, u.light * FOAM, 0.8 * white);
    }

    color = getDistant(color, distance, mix(clearness, vec3f(copied), shine) * (1.0 - foam));
    // Without a hard line at the shore
    let amount = max(smoothstep(0.0, mix(0.15, 0.03, flatness), film), foam) * opacity;
    return Water(vec4f(color, amount), vec4f(wet));
}
)";

// The open sea: calm, long waves.
inline constexpr const char* kSea = R"(
const SWELL_WAVES = 5;
const SWELL_END = 600.0; // where the sea is flat, in meters from the camera

// The waves: how high in x, about -1 to 1, and their slope in yz for each meter of swell.
fn getSwell(place: vec2f, groups: f32) -> vec3f {
    var sum = vec3f(0.0);
    for (var i = 0; i < SWELL_WAVES; i++) {
        let wave = u.swells[i];
        let phase = dot(place, wave.number) + wave.phase + groups * 1.5;
        let height = exp(sin(phase) - 1.0);
        sum += vec3f(wave.share * (2.0 * height - 0.93), height * cos(phase) * wave.slope);
    }
    return sum;
}

fn getSwellHeight(place: vec2f, groups: f32) -> f32 {
    var sum = 0.0;
    for (var i = 0; i < SWELL_WAVES; i++) {
        let wave = u.swells[i];
        sum += wave.share * (2.0 * exp(sin(dot(place, wave.number) + wave.phase + groups * 1.5) - 1.0) - 0.93);
    }
    return sum;
}

// How much of the swell there is: as much as fits over the ground and below the camera, little around swimmers, and none
// far away.
fn getCalm(place: vec2f, ground: f32, far: f32) -> f32 {
    let deep = select(1.6 * u.swell, u.floorEnd, u.floorEnd > 0.0);
    var calm = min(smoothstep(-0.2 * u.swell, deep, ground), (0.8 * getLift(u.level) + 0.03 * far) / u.swell);
    calm *= 1.0 - smoothstep(0.4 * SWELL_END, SWELL_END, far);
    // Over a long way: a steep one would bend all that is painted on the waves into rings
    for (var i = 0u; i < u.swimmerCount; i++) {
        calm *= mix(1.0, mix(0.15, 1.0, smoothstep(0.0, 24.0, length(place - u.swimmers[i].xy))), u.swimmers[i].z);
    }
    return calm;
}

// Smaller waves, `length` meters long and with crests `wide` times as long. They run with the wind, `speed` of them a
// second: a multiple of 1/32.
fn getChop(place: vec2f, length: f32, wide: f32, speed: f32, pixel: f32) -> vec3f {
    let strength = 1.0 - smoothstep(0.10, 0.45, pixel / length);
    if (strength <= 0.0) {
        return vec3f(0.0);
    }
    let across = vec2f(-u.wind.y, u.wind.x);
    let bumps = getBumps(vec2f(dot(place, u.wind) / length - speed * u.time, dot(place, across) / (length * wide)));
    return strength * vec3f(bumps.x, (bumps.y * u.wind + bumps.z / wide * across));
}

// What the color of a place depends on
struct Paint {
    high: f32,   // of the waves, about -1 to 1
    facing: f32, // 1 on the side that the wind pushes, -1 on the other
    broad: f32,  // patches, about -0.5 to 0.5
}

// From dark to light, 0 to 1
fn getLightness(paint: Paint) -> f32 {
    return 0.46 + 0.24 * paint.high + 0.22 * paint.facing + 0.36 * paint.broad;
}

// Strokes of a brush along the waves, in x the light ones and in y the dark ones. Near the camera they are smaller.
// There are more light ones the higher `more` is, and more dark ones the lower.
fn getStrokes(place: vec2f, pixel: f32, more: f32) -> vec2f {
    var sum = vec2f(0.0);
    let along = vec2f(dot(place, u.wind), dot(place, vec2f(-u.wind.y, u.wind.x)));
    var size = 9.6;
    for (var i = 0; i < 6; i++) {
        // Those that are neither too small nor too large to look like strokes
        let seen = size / pixel * mix(1.0, 0.45, u.broad);
        let share = smoothstep(6.0, 13.0, seen) * (1.0 - smoothstep(110.0, 220.0, mix(1.0, 1.6, u.broad) * seen));
        if (share > 0.01) {
            // In rows that bend a little. Each stroke is thickest in its middle and pointed at both ends
            let bend = mix(1.3, 2.2, u.broad) * getBumps(vec2f(along.x, along.y * 0.5) / (size * 6.0) + f32(i) * 7.3).x;
            let x = along.x / size + bend - 0.125 * u.time;
            let row = floor(x);
            let hash = getSlope(vec2i(i32(row), 37 * i));
            let away = abs(x - row - 0.5 - 0.14 * hash.x);
            let widest = mix(0.24, 0.38, u.broad);
            if (away >= widest) {
                size *= 0.5;
                continue;
            }
            let thick = getBumps(vec2f(3.0 * row + 0.5, along.y / (size * mix(6.0, 3.6, u.broad)) + 4.0 * hash.y)).x;
            let widths = clamp(mix(0.9, 1.1, u.broad) * vec2f(thick, -thick) + vec2f(0.4, -0.4) * more - 0.06, vec2f(0.0), vec2f(widest));
            sum = max(sum, share * smoothstep(vec2f(0.0), vec2f(0.05), widths - away));
        }
        size *= 0.5;
    }
    return sum;
}

// The sky in rough water: soft, and stretched towards the camera. Its w is 0 where there is none.
fn getMirroredSky(direction: vec3f) -> vec4f {
    let point = vec3f(dot(u.toMirror[0].xyz, direction), dot(u.toMirror[1].xyz, direction), dot(u.toMirror[2].xyz, direction));
    if (point.z > -0.05) {
        return vec4f(0.0);
    }
    let size = vec2f(textureDimensions(mirrorPicture));
    let ndc = u.projection.xy * point.xy / -point.z;
    let place = vec2f(ndc.x, -ndc.y) * 0.5 + 0.5;
    let reach = vec2f(0.045 * size.y / size.x, 0.10);
    var sum = vec4f(0.0);
    var turned = vec2f(1.0, 0.0);
    for (var i = 0; i < SOFT_SAMPLES; i++) {
        let offset = sqrt((f32(i) + 0.5) / f32(SOFT_SAMPLES)) * reach * turned;
        turned = turnOn(turned);
        sum += textureSampleLevel(softSky, pictureSampler, place + offset, 0.0);
    }
    return vec4f(sum.rgb / max(sum.a, 1e-4), sum.a / f32(SOFT_SAMPLES));
}

fn getWater(in: Point) -> Water {
    let nothing = Water(vec4f(0.0), vec4f(0.0));
    let position = in.position.xy * u.toPixels;
    let dpdxOfPlace = dpdx(in.world.xz);
    let dpdyOfPlace = dpdy(in.world.xz);
    let pixel = max(length(dpdxOfPlace), length(dpdyOfPlace));
    let toSheet = in.world - u.eye;
    let sheetFar = length(toSheet);
    let ray = toSheet / sheetFar;
    let view = -ray;
    let perMeter = 1.0 / (in.position.w * sheetFar); // of the view, how much of it is distance
    let pixelPlace = vec2i(position);
    let behindSheet = getDistance(textureLoad(pictureDepth, pixelPlace, 0).r) / perMeter; // along the view
    let seenBelow = u.eye + getGround(pixelPlace);
    let groundSide = cross(dpdx(seenBelow), dpdy(seenBelow));
    let flatness = smoothstep(0.80, 0.94, abs(groundSide.y) / max(length(groundSide), 1e-6));
    // The coarse picture has no depth buffer
    if (behindSheet < sheetFar) {
        return nothing;
    }

    // Down from the sheet until the view meets the waves
    let steepness = max(-ray.y, 1e-3);
    let ground = in.level - seenBelow.y;
    let middleFar = sheetFar + (in.world.y - in.level) / steepness;
    let groups = getWaves(in.world.xz, 120.0, vec2f(0.8, 0.6), vec2f(0.0), pixel).x;
    let swell = u.swell * getCalm(u.eye.xz + ray.xz * middleFar, ground, middleFar) * (0.85 + 0.5 * groups);
    let first = max(sheetFar, middleFar - swell / steepness);
    // Dry sand is in front of all waves
    if (behindSheet < first && ground < -SURF_HEIGHT) {
        return nothing;
    }
    var far = middleFar;
    if (swell > 0.004 && ray.y < 0.0 && behindSheet >= first) {
        far = findWaves(ray, first, min(middleFar + swell / steepness, first + 160.0), in.level, swell, groups, 2.0, 10.0);
    }

    let shorePlace = select(u.eye.xz + ray.xz * middleFar, seenBelow.xz, behindSheet < middleFar);
    var clear = 1.0;  // 0 around swimmers
    var noLeg = 1.0;  // 0 on the legs of those who stand in the water
    var toSwimmer = 1e3;
    for (var i = 0u; i < u.swimmerCount; i++) {
        let swimmer = u.swimmers[i];
        let away = length(shorePlace - swimmer.xy);
        clear *= mix(1.0, smoothstep(0.5, 1.1, away), swimmer.z);
        // What is higher than the feet and close to them is a leg
        noLeg *= 1.0 - smoothstep(0.03, 0.10, seenBelow.y - swimmer.w) * (1.0 - smoothstep(0.5, 0.8, away));
        toSwimmer = min(toSwimmer, away + 5.0 * (1.0 - swimmer.z));
    }
    let shore = getShore(shorePlace, seenBelow, groundSide, flatness, ground, clear, pixel);
    let film = shore.film;
    if (behindSheet < far) { // the ground is in front of the middle of the waves
        if (film <= 0.0 || ground < -SURF_HEIGHT || flatness <= 0.0) {
            if (shore.wet <= 0.0 || ground < -SURF_HEIGHT) {
                return nothing;
            }
            return Water(vec4f(0.0), vec4f(shore.wet));
        }
        far = behindSheet;
    }
    let behind = max(behindSheet - far, 0.0);
    let below = behind * abs(view.y);
    let opacity = 1.0 - in.added * smoothstep(2.2, 3.0, below);
    if (opacity <= 0.0) {
        return nothing;
    }

    let place = (u.eye + ray * far).xz;
    let distance = far * perMeter;
    let wave = getSwell(place, groups);
    let large = swell * wave;
    let broad = getChop(place, 11.0, 2.6, 0.125, pixel);
    let chop = getChop(place + 1.5 * broad.yz, 4.3, 3.2, 0.1875, pixel);
    let fine = getChop(place + 0.8 * chop.yz, 1.7, 1.8, 0.25, pixel);
    var ripples = getRipples(place) * (1.0 - smoothstep(0.05, 0.25, pixel));
    let dropsSeen = 1.0 - smoothstep(0.012, 0.045, pixel);
    if (u.rain > 0.0 && dropsSeen > 0.0) {
        let drops = getDrops(place, 0.62, 1.25);
        // Turned, so that the squares of both do not show
        let small = getDrops(vec2f(0.8 * place.x - 0.6 * place.y, 0.6 * place.x + 0.8 * place.y), 0.41, 1.5);
        ripples += dropsSeen * (0.8 * drops + 0.6 * vec3f(small.x, 0.8 * small.y + 0.6 * small.z, 0.8 * small.z - 0.6 * small.y));
    }
    let slope = large.yz + 0.05 * broad.yz + 0.07 * chop.yz + 0.05 * fine.yz + 0.08 * ripples.yz;
    let normal = normalize(vec3f(-slope.x, 1.0, -slope.y));

    // What is under the water. Who swims stays whole and in clear water
    let bending = 0.7 * large.yz + 0.04 * broad.yz + 0.10 * chop.yz + 0.08 * ripples.yz;
    let inView = vec2f(dot(u.toView[0].xz, bending), -dot(u.toView[1].xz, bending));
    let murky = smoothstep(1.8, 4.5, toSwimmer) * noLeg;
    var toFloorEnd = 0.0; // the floor of the game ends, which must not make a line
    if (u.floorEnd > 0.0) {
        toFloorEnd = smoothstep(0.35, 1.0, ground / u.floorEnd);
    }
    var bottom = Bottom(vec3f(0.0), 7.0, 7.0);
    if (toFloorEnd < 1.0) {
        bottom = getBottom(position, 0.19 * mix(0.12, 1.0, smoothstep(1.5, 4.0, toSwimmer)) * inView * min(below, 2.0), place, view,
                           far, perMeter, film, murky, mix(vec3f(1.0), WET_SAND, shore.wet), pixel);
    }
    let shownDepth = mix(min(bottom.depth, 7.0), 7.0, toFloorEnd);
    let clearness = (1.0 - toFloorEnd) * exp(-u.murk * (0.30 * bottom.depth + 0.035 * bottom.path) * vec3f(1.5, 0.95, 0.85));

    // The paint
    let contrast = 1.0 - 0.85 * smoothstep(50.0, 250.0, u.eye.y - in.level); // from high above the waves would be camouflage
    let shallow = exp(-0.22 * shownDepth);
    let local = mix(u.deep, u.shallow, shallow);
    let dark = mix(local * vec3f(0.62, 0.76, 0.84), local, 1.0 - contrast);
    let bright = mix(mix(local, u.shallow, 0.75) * 1.12, local, 1.0 - contrast);
    let paint = Paint(wave.x, clamp(-7.0 * dot(wave.yz, u.wind), -1.0, 1.0), broad.x);
    let lightness = getLightness(paint);
    let strokes = 0.80 * contrast * getStrokes(place, pixel, lightness - 0.46);
    var tint = mix(dark, bright, smoothstep(0.0, 1.0, lightness));
    tint = mix(mix(tint, dark, strokes.y), bright * 1.12, strokes.x);
    var color = mix(tint * u.light, bottom.color, clearness);

    // What is mirrored, more of it the flatter the view
    let grazing = 1.0 - clamp(dot(normal, view), 0.0, 1.0);
    let mirrored = reflect(-view, normal);
    let horizon = mix(u.fogColor, u.light * vec3f(0.80, 0.92, 1.0), 0.5);
    let clearSky = mix(horizon, u.light * vec3f(0.36, 0.60, 0.92), smoothstep(0.0, 0.7, abs(mirrored.y)));
    let sky = mix(clearSky, u.shallow * u.light, u.skyTint) * u.skyColor;
    // The light strokes lie on top of it
    let shine = min(0.06 + 0.90 * pow(grazing, 2.0), 0.88) * (1.0 - 0.75 * strokes.x) * (1.0 - 0.3 * strokes.y);
    var reflection = sky;
    if (u.heightScale > 0.0 && abs(in.level - u.level) < 0.5 && shine > 0.02) {
        // Scenery in calmer waves, or it would be all streaks
        let calmer = normalize(vec3f(-0.2 * slope.x, 1.0, -0.2 * slope.y));
        var way = reflect(-view, calmer);
        way.y = max(way.y, 0.01);
        let scenery = getFullMirrored(vec3f(place.x, u.level, place.y), normalize(way), distance, false);
        // The clouds as they are would stand still among the waves
        if (scenery.a < 0.98) {
            let rough = normalize(vec3f(-0.9 * slope.x, 1.0, -0.9 * slope.y));
            var skyWay = reflect(-view, rough);
            skyWay.y = max(skyWay.y, 0.01);
            let clouds = getMirroredSky(normalize(skyWay));
            reflection = mix(sky, clouds.rgb, 0.85 * clouds.a);
        }
        reflection = mix(reflection, scenery.rgb, scenery.a);
    }
    color = mix(color, reflection, shine);
    color += 0.16 * sky * max(ripples.x, 0.0);

    // The sparkle of the game's water, mostly on the crests
    var inSun = 0.0;
    if (u.hasSurface > 0.0 && in.added < 0.5) {
        let spots = getChop(place, 27.0, 1.6, 0.0625, pixel).x + 0.5 * broad.x;
        let patches = smoothstep(-0.05, 0.40, spots + 0.22 * wave.x) * (1.0 - 0.85 * u.rain);
        // Each one takes many samples. In flat views the way of the sun shows it too
        if (patches > 0.0 || view.y < 0.34) {
            let sparkle = getSparkle(place, in.level, min(length(dpdxOfPlace), length(dpdyOfPlace)));
            let share = 0.75 * sparkle.isThere * dot(sparkle.more, TO_BRIGHTNESS) * patches;
            let white = min(2.2 * max(max(u.light.r, u.light.g), u.light.b), 1.0) * vec3f(0.97, 1.0, 1.0);
            color = mix(color + 0.30 * u.shallow * u.light * smoothstep(0.0, 0.05, share), white, 0.92 * smoothstep(0.045, 0.12, share));
            inSun = sparkle.isThere * smoothstep(1.05, 1.6, sparkle.relative);
        }
    }
    color += getSunlight(slope, view, inSun);

    let seen = 1.0 - smoothstep(0.05, 0.5, pixel);
    let free = clear * noLeg; // of foam
    var foam = 0.0;
    if (below < 1.6 && seen > 0.0) {
        // At a beach the foam of its wave takes the place of the other. The valleys of the waves come close to a flat ground
        foam = getEdgeFoam(place, film, behind * length(view.xz), ground, 1.0 - flatness, 1.0 - flatness, chop, pixel) * seen * free;
        color = mix(color, u.light * FOAM, foam);
    }
    if (shore.beach > 0.0 && film > 0.0 && ground < 1.2) {
        let white = getSurfFoam(shore, pixel) * free * seen;
        foam = max(foam, white);
        color = mix(color, u.light * FOAM, 0.9 * white);
    }
    color = getDistant(color, distance, clearness * (1.0 - shine) * (1.0 - foam));
    // Without a hard line at the shore
    let amount = max(smoothstep(0.0, mix(0.15, 0.03, flatness), film), foam) * opacity;
    return Water(vec4f(color, amount), vec4f(shore.wet));
}
)";

// The water of the game itself, in its own colors, with more on it: a surf that is not straight, wet sand, foam below
// waterfalls, froth in fast water, and rings of rain.
inline constexpr const char* kEnhanced = R"(
fn getSwellHeight(place: vec2f, groups: f32) -> f32 { // its sheet is flat
    return 0.0;
}

// Waves that all run with the wind, `turn` away from it as a sine, with crests `wide` times as long as they are apart:
// height in x, about -0.5 to 0.5, and slope in yz
fn getRow(place: vec2f, length: f32, wide: f32, turn: f32, speed: f32, pixel: f32) -> vec3f {
    let strength = 1.0 - smoothstep(0.15, 0.6, pixel / length);
    if (strength <= 0.0) {
        return vec3f(0.0);
    }
    let way = u.wind * sqrt(1.0 - turn * turn) + vec2f(-u.wind.y, u.wind.x) * turn;
    let across = vec2f(-way.y, way.x);
    let bumps = getBumps(vec2f(dot(place, way) / length - speed * getHurry() * u.time, dot(place, across) / (length * wide)));
    return strength * vec3f(bumps.x, bumps.y * way + bumps.z / wide * across);
}

// How fast the waves are. A whole number, so that they still repeat after WATER_PERIOD
fn getHurry() -> f32 {
    return select(1.0, 2.0, u.dazzle > 0.0);
}

// Lights that twinkle all over the water, where two patterns that run through each other are both high. They stay about
// as large in the picture at any distance: `pixel` is the size of one on the water.
fn getTwinkle(place: vec2f, pixel: f32) -> f32 {
    let octave = max(log2(pixel * 8.0 / 0.24), 0.0);
    let first = floor(octave);
    var sum = 0.0;
    for (var i = 0; i < 2; i++) {
        let share = select(1.0 - (octave - first), octave - first, i == 1);
        if (share > 0.01) {
            let size = 0.24 * exp2(first + f32(i));
            let a = getWaves(place, size, vec2f(0.8, 0.6), vec2f(0.6875, 0.25), 0.0).x;
            let b = getWaves(place, 1.31 * size, vec2f(-0.28, 0.96), vec2f(0.4375, -0.5625), 0.0).x;
            sum += share * smoothstep(0.34, 0.60, a + b);
        }
    }
    return sum;
}

// Foam of bubbles instead of flat paint: thin at its edges, with small holes and grain
fn getBubbles(foam: f32, place: vec2f, pixel: f32) -> f32 {
    if (foam <= 0.0) {
        return 0.0;
    }
    let holes = getWaves(place, 0.55, vec2f(0.8, 0.6), vec2f(0.03125, -0.0625), pixel);
    let grain = getWaves(place + 0.12 * holes.yz, 0.17, vec2f(-0.28, 0.96), vec2f(-0.0625, 0.03125), pixel).x;
    let torn = 0.80 + 0.60 * holes.x + 0.80 * grain;
    return foam * clamp(mix(torn, 1.0, 0.55 * foam * foam), 0.0, 1.0);
}

// Foam along the edge of the water, and `behind` meters in front of what stands in it. `own` is how much an edge has
fn getSeam(place: vec2f, film: f32, behind: f32, ground: f32, own: f32, pixel: f32) -> f32 {
    let lumps = getWaves(place, 0.9, vec2f(0.8, -0.6), vec2f(0.15625, 0.09375), pixel).x;
    let holes = getWaves(place, 0.32, vec2f(0.6, 0.8), vec2f(-0.125, 0.1875), pixel).x;
    let torn = 0.10 * lumps + 0.07 * holes;
    let seam = smoothstep(0.0, 0.07, film + torn) * (1.0 - smoothstep(0.07, 0.24, film + 1.4 * torn));
    let around = 0.8 * (1.0 - smoothstep(0.03, 0.22 + 0.15 * lumps, behind)) * smoothstep(0.3, 0.8, ground);
    return u.foam * 0.62 * max(seam * own, around) * smoothstep(-0.30, 0.25, lumps + 0.7 * holes);
}

// Froth of a rough current, that lies on the water in heaps: high where the current hits rocks and banks, and lower rafts
// of it that drift along. How high it is at a place, 0 to 1. `toBank` is the distance to them in meters, `strike` how hard
// the current hits there, and `rapid` is 1 where a river falls fast. `lumps` is from getFrothLumps, which change
// so slowly that a view ray needs them only once.
fn getFrothAt(place: vec2f, lumps: vec3f, toBank: f32, strike: f32, rapid: f32, pixel: f32) -> f32 {
    // Up to the edge of a river, with nothing beyond it
    let thick = getMostFroth(lumps, toBank, strike, rapid, pixel) * smoothstep(-0.12, 0.12, toBank);
    if (thick < 0.08) {
        return 0.0;
    }
    // Whole where it is thick, and torn into shreds where it ends
    let onWater = place - u.carried;
    let size = select(0.75, 0.34, u.isRiver > 0.0);
    let along = 0.22 * u.current / max(length(u.current), 0.3);
    let torn = 0.5 * (getWaves(onWater - along, size, vec2f(0.6, 0.8), vec2f(0.125, -0.0625), pixel).x +
                      getWaves(onWater + along, size, vec2f(0.6, 0.8), vec2f(0.125, -0.0625), pixel).x);
    let small = getWaves(onWater, 0.26, vec2f(0.8, -0.6), vec2f(-0.15625, 0.09375), pixel).x;
    return thick * smoothstep(0.22, 0.62, thick + (1.15 - 0.7 * thick) * (1.0 * torn + 0.6 * small) + 0.05);
}

// Large ones that drift, in x. For rivers also how much froth there is along the bank, in y, and streaks on the current,
// in z
fn getFrothLumps(place: vec2f, pixel: f32) -> vec3f {
    let onWater = place - u.carried;
    let drifting = getWaves(onWater, 5.3, vec2f(0.96, 0.28), vec2f(0.03125, 0.0), pixel).x;
    if (u.isRiver == 0.0) {
        return vec3f(drifting, 0.0, 0.0);
    }
    // More of it where the bank is rough. It grows and shrinks there, as both of the next ones pass through each other,
    // and what the current tears off comes past in surges
    let rough = getWaves(place, 9.7, vec2f(0.8, 0.6), vec2f(0.0), pixel).x;
    let growing = getWaves(place, 3.4, vec2f(-0.28, 0.96), vec2f(0.09375, 0.03125), pixel).x +
                  getWaves(place, 2.9, vec2f(0.6, 0.8), vec2f(-0.0625, -0.09375), pixel).x;
    let surges = getWaves(onWater, 6.7, vec2f(0.6, -0.8), vec2f(0.03125, 0.0), pixel).x + 0.5 * getWaves(onWater, 1.9, vec2f(0.6, -0.8), vec2f(0.0625, 0.0), pixel).x;
    let bank = 0.50 * rough + 0.50 * growing + 0.60 * surges;
    let way = u.current / max(length(u.current), 1e-3);
    let bend = getWaves(onWater, 1.6, vec2f(0.8, -0.6), vec2f(0.0, 0.03125), pixel).x;
    let turned = vec2f(0.38 * dot(onWater, way), dot(onWater, vec2f(-way.y, way.x)) + 0.35 * bend);
    let streaks = getWaves(turned, 0.22, vec2f(0.96, 0.28), vec2f(0.03125, 0.0), pixel).x;
    return vec3f(drifting, bank, streaks);
}

// How high it can be there. Less, the farther the bank is
fn getMostFroth(lumps: vec3f, toBank: f32, strike: f32, rapid: f32, pixel: f32) -> f32 {
    let surge = sin(0.98174770 * u.time + 9.0 * lumps.x); // 2 pi * 5 / 32 a second
    if (u.isRiver > 0.0) {
        let much = smoothstep(-0.50, 0.75, lumps.y + 0.5 * rapid);
        let reach = mix(0.09, 0.66, much * much) * (1.0 + 0.25 * surge) + 0.6 * min(pixel, 2.5);
        let near = max(toBank, 0.0) / reach;
        return mix(0.30, 0.70, much) * exp(-near * near) * (1.0 - 0.15 * smoothstep(0.03, 0.25, pixel));
    }
    let wide = (0.35 + 1.05 * strike) * (1.0 + 0.8 * lumps.x + 0.18 * surge);
    let near = max(toBank, 0.0) / max(wide + 3.0 * min(pixel, 2.5), 0.05);
    let raft = smoothstep(0.16 - 0.40 * rapid, 0.50 - 0.25 * rapid, lumps.x) * max(min(0.5 * u.stir, 1.0), rapid);
    // Low where it is narrow, or it would stand there like a fin
    let tall = min(0.55 + 0.45 * strike, 1.0) * smoothstep(0.0, 0.9, wide);
    let thick = max(tall * exp(-near * near), (0.50 + 0.32 * rapid) * raft);
    return thick * (1.0 - 0.6 * smoothstep(0.03, 0.25, pixel)); // far away it would be a white line
}

// The froth that a view ray meets: its color, and in w how much it covers. The ray reaches the water at `place`, `far`
// away, and what is behind it is `behind` away.
fn getFrothBody(place: vec2f, lumps: vec3f, view: vec3f, far: f32, behind: f32, level: f32, toEdge: f32, fromEdge: vec2f, rapid: f32, pixel: f32, across: f32) -> vec4f {
    // Rivers run downhill and have no map of their banks
    let isRiver = u.isRiver > 0.0;
    let slant = view.xz / max(view.y, 0.12);
    var strike = 0.10;
    if (!isRiver) {
        // In front of the rock, not in it
        let front = place + view.xz * (max(far - behind, 0.0) + 0.3);
        let side = vec2f(getWallDistance(front + vec2f(0.4, 0.0), level), getWallDistance(front + vec2f(0.0, 0.4), level)) - getWallDistance(front, level);
        let speed = length(u.current);
        strike = 0.30 + 0.70 * min(0.7 * speed, 1.0) * clamp(-dot(side, u.current) / max(length(side) * speed, 1e-4), 0.0, 1.0);
    }
    let tall = FROTH_HEIGHT * select(1.0, 0.35, isRiver); // lower in rivers, whose banks are flat
    // Down to the water, or to what is in front of it
    let last = clamp((far - behind) * max(view.y, 0.12) / tall, 0.0, 1.0);
    // From the highest that it can be anywhere on the way
    let closest = select(toEdge, getWallDistance(place, level) + 0.13, !isRiver) - tall * length(slant);
    let first = min(getMostFroth(lumps, closest, strike, rapid, pixel), 1.0);
    if (first < 0.08 || first <= last) {
        return vec4f(0.0);
    }
    // One step from far away, where its height would be less than a pixel
    let steps = select(1, i32(ceil(9.0 * (first - last))), pixel < 0.07 && u.eye.y > level);
    let step = (first - last) / f32(steps);
    var body = 0.0;
    var found = place;
    var over = 1.0; // how high the froth is over the ray where that is in it, little at the outline of a heap
    var above = max(first, step); // how far the ray is over the froth, at the step before
    for (var i = 0; i < steps; i++) {
        let high = first - f32(i + 1) * step; // of the ray
        let at = place + high * tall * slant;
        let bank = select(toEdge + dot(fromEdge, at - place), getWallDistance(at, level) + 0.13, !isRiver);
        body = getFrothAt(at, lumps, bank, strike, rapid, pixel);
        if (body > high) {
            // Between both steps, or the heaps would have terraces
            let under = body - high;
            found = place + (high + step * under / max(under + above, 1e-3)) * tall * slant;
            // At the outline of a heap, unless there is more froth behind it
            over = under;
            for (var next = i + 1; next < steps && over < 0.1; next++) {
                let lower = first - f32(next + 1) * step;
                let there = place + lower * tall * slant;
                let bankThere = select(toEdge + dot(fromEdge, there - place), getWallDistance(there, level) + 0.13, !isRiver);
                over = max(over, getFrothAt(there, lumps, bankThere, strike, rapid, pixel) - lower);
            }
            break;
        }
        above = high - body;
        body = 0.0;
    }
    if (body <= 0.02) {
        return vec4f(0.0);
    }
    // Light from the side that the sun is on, so that the heaps have a dark one too
    let bank = select(toEdge + dot(fromEdge, found - place), getWallDistance(found, level) + 0.13, !isRiver);
    let gap = max(0.05, 1.5 * pixel);
    let here = getFrothAt(found, lumps, bank, strike, rapid, pixel);
    let slope = vec2f(getFrothAt(found + vec2f(gap, 0.0), lumps, bank, strike, rapid, pixel), getFrothAt(found + vec2f(0.0, gap), lumps, bank, strike, rapid, pixel)) - here;
    let onWater = found - u.carried;
    // White, of bubbles, and hardly shaded: with dark sides it would look like wool
    let bubbles = getWaves(onWater, 0.075, vec2f(-0.28, 0.96), vec2f(-0.125, 0.1875), pixel).x;
    let holes = getWaves(onWater, 0.17, vec2f(0.6, 0.8), vec2f(0.09375, 0.0625), pixel);
    let normal = normalize(vec3f(-tall * slope.x / gap - 0.05 * holes.y, 1.0, -tall * slope.y / gap - 0.05 * holes.z));
    let hasSun = length(u.toSun) > 0.1;
    let toLight = normalize(select(vec3f(0.55, 0.62, 0.35), vec3f(u.toSun.x, clamp(u.toSun.y, 0.35, 0.8), u.toSun.z), hasSun));
    let lit = smoothstep(0.0, 0.9, dot(normal, toLight));
    let shade = mix(vec3f(0.74, 0.80, 0.85), vec3f(1.0), lit) * (1.0 + 0.16 * bubbles + 0.10 * holes.x);
    let outline = select(1.0, smoothstep(0.0, clamp(2.0 * across / tall, 0.02, 0.10), over), steps > 1);
    // Round holes that show the water, more of them where it is thin. Soft where the ray only grazes it in front of a rock
    let whole = smoothstep(-0.10, 0.16, here - 0.22 + (0.62 - 0.45 * here) * (0.9 * holes.x + 0.6 * bubbles));
    let cover = outline * smoothstep(0.0, 0.12, here - last) * whole;
    return vec4f(u.light * 0.80 * FOAM * shade, 0.92 * cover * mix(0.40, 1.0, smoothstep(0.10, 0.50, here)));
}

// Light that the waves bundle on the ground
fn getCaustics(place: vec2f, pixel: f32) -> f32 {
    let a = getWaves(place, 1.7, vec2f(0.8, 0.6), vec2f(0.09375, 0.03125), pixel);
    let b = getWaves(place + 0.35 * a.yz, 1.1, vec2f(-0.28, 0.96), vec2f(-0.0625, 0.09375), pixel);
    let line = 1.0 - smoothstep(0.0, 0.24, abs(a.x + b.x));
    return line * line * (0.75 + 1.2 * a.x) - 0.12;
}

fn getWater(in: Point) -> Water {
    let nothing = Water(vec4f(0.0), vec4f(0.0));
    let position = in.position.xy * u.toPixels;
    let pixel = max(length(dpdx(in.world.xz)), length(dpdy(in.world.xz)));
    let across = min(length(dpdx(in.world.xz)), length(dpdy(in.world.xz)));
    // How far the edge of a river is, and which way it gets farther
    var toEdge = -in.added;
    let onX = dpdx(in.world.xz);
    let onY = dpdy(in.world.xz);
    let turned = onX.x * onY.y - onX.y * onY.x;
    let fromEdge = vec2f(dpdx(toEdge) * onY.y - dpdy(toEdge) * onX.y, dpdy(toEdge) * onX.x - dpdx(toEdge) * onY.x) *
                   select(1.0 / turned, 0.0, abs(turned) < 1e-9);
    let toSheet = in.world - u.eye;
    let sheetFar = length(toSheet);
    let ray = toSheet / sheetFar;
    let view = -ray;
    let perMeter = 1.0 / (in.position.w * sheetFar); // of the view, how much of it is distance
    let pixelPlace = vec2i(position);
    let behindSheet = getDistance(textureLoad(pictureDepth, pixelPlace, 0).r) / perMeter; // along the view
    let seenBelow = u.eye + getGround(pixelPlace);
    let groundSide = cross(dpdx(seenBelow), dpdy(seenBelow));
    let flatness = smoothstep(0.80, 0.94, abs(groundSide.y) / max(length(groundSide), 1e-6));
    let isRiver = u.isRiver > 0.0;
    var far = sheetFar + (in.world.y - in.level) / max(-ray.y, 1e-3); // to the level of the water
    var ground = in.level - seenBelow.y; // how far it is below the water
    if (isRiver) { // that is a slope. Who looks up it would see the bed in front of the level
        let side = cross(dpdx(in.world), dpdy(in.world));
        let towards = max(abs(dot(ray, side)) / max(abs(side.y), 1e-9), 1e-3); // how much deeper the view gets for each meter
        far = sheetFar + (in.world.y - in.level) / towards;
        ground = (behindSheet - far) * towards;
    }
    let isOnSand = behindSheet < far;
    // The coarse picture has no depth buffer
    if (behindSheet < sheetFar || (isOnSand && ground < -SURF_HEIGHT)) {
        return nothing;
    }

    // Where the water ends, with the one wave that runs up a beach
    let shorePlace = select(u.eye.xz + ray.xz * far, seenBelow.xz, isOnSand);
    var clear = 1.0; // 0 around swimmers
    var noLeg = 1.0; // 0 on the legs of those who stand in the water
    var toSwimmer = 1e3;
    for (var i = 0u; i < u.swimmerCount; i++) {
        let swimmer = u.swimmers[i];
        let away = length(shorePlace - swimmer.xy);
        clear *= mix(1.0, smoothstep(0.5, 1.1, away), swimmer.z);
        // What is higher than the feet and close to them is a leg
        noLeg *= 1.0 - smoothstep(0.03, 0.10, seenBelow.y - swimmer.w) * (1.0 - smoothstep(0.5, 0.8, away));
        toSwimmer = min(toSwimmer, away + 5.0 * (1.0 - swimmer.z));
    }
    let free = clear * noLeg; // of foam
    var shore = getShore(shorePlace, seenBelow, groundSide, flatness, ground, clear, pixel);
    var film = shore.film;
    if (isRiver) { // its water ends in the middle of the ground, in straight lines
        let bends = 0.42 * getWaves(shorePlace, 3.1, vec2f(0.8, 0.6), vec2f(0.0), pixel).x + 0.26 * getWaves(shorePlace, 1.1, vec2f(-0.28, 0.96), vec2f(0.0), pixel).x;
        toEdge -= 0.34 + bends + 0.04 * sin(1.96349541 * u.time + 9.0 * bends);
        film = min(film, 0.30 * toEdge);
        shore.wet = 0.8 * smoothstep(-0.11, -0.01, film) * smoothstep(0.0, 0.3, -in.added) * flatness;
    }
    var froth = vec4f(0.0);
    let rapid = smoothstep(0.09, 0.22, in.steep);
    var frothLumps = vec3f(0.0);
    if (u.stir > 0.0) {
        frothLumps = getFrothLumps(u.eye.xz + ray.xz * far, pixel);
        froth = getFrothBody(u.eye.xz + ray.xz * far, frothLumps, view, far, behindSheet, in.level, toEdge, fromEdge, rapid, pixel, across);
        for (var i = 0u; i < u.swimmerCount; i++) { // it makes room for them
            let away = length(u.eye.xz + ray.xz * far - u.swimmers[i].xy);
            froth.w *= mix(1.0, smoothstep(0.3, 0.9, away), 0.85 * u.swimmers[i].z);
        }
    }
    if (isOnSand) {
        if ((film <= 0.0 || flatness <= 0.0) && froth.w > 0.0) { // in front of a rock
            return Water(vec4f(getDistant(froth.rgb, behindSheet * perMeter, vec3f(0.0)), froth.w), vec4f(shore.wet));
        }
        if (film <= 0.0 || flatness <= 0.0) {
            return Water(vec4f(0.0), vec4f(shore.wet));
        }
        far = behindSheet;
    }
    let place = (u.eye + ray * far).xz;
    let distance = far * perMeter;
    let onWater = place - u.carried; // where the current brought it from
    let behind = max(behindSheet - far, 0.0);
    let below = behind * abs(view.y);
    let scenery = textureLoad(picture, pixelPlace, 0).rgb;
    // Between the ground and the water of the game there can be a gap, with a black floor far below. That is water too
    let gap = max(in.added, 0.0) * smoothstep(3.0, 4.0, below) * (1.0 - smoothstep(0.06, 0.12, max(scenery.r, max(scenery.g, scenery.b))));
    let opacity = max(1.0 - max(in.added, 0.0) * smoothstep(2.2, 3.0, below), gap);
    if (opacity <= 0.0) {
        return nothing;
    }

    // The waves: long and calm ones, with smaller ones on them, stronger in some places than in others
    let gusts = getWaves(place, 47.0, vec2f(0.8, 0.6), vec2f(0.0), pixel).x;
    let breeze = max(1.0 + 0.8 * gusts, 0.65) * (1.0 + 0.35 * u.stir) * smoothstep(-0.05, 0.6, film + 0.15);
    let long = getRow(onWater, 13.0, 2.6, 0.10, 0.0625, pixel);
    let large = getRow(onWater + 0.8 * long.yz, 5.1, 2.0, -0.30, 0.125, pixel);
    let middle = getRow(onWater + 0.4 * large.yz, 2.1, 1.7, 0.34, 0.1875, pixel);
    let small = getRow(onWater + 0.2 * middle.yz, 0.85, 1.5, -0.42, 0.28125, pixel);
    let fine = getRow(onWater + 0.1 * small.yz, 0.36, 1.4, 0.25, 0.4375, pixel);
    var ripples = vec3f(0.0); // height in x and slope in yz
    let dropsSeen = 1.0 - smoothstep(0.012, 0.045, pixel);
    if (u.rain > 0.0 && dropsSeen > 0.0) {
        let wide = getDrops(place, 0.62, 1.25);
        // Turned, so that the squares of both do not show
        let narrow = getDrops(vec2f(0.8 * place.x - 0.6 * place.y, 0.6 * place.x + 0.8 * place.y), 0.41, 1.5);
        ripples += dropsSeen * (0.8 * wide + 0.6 * vec3f(narrow.x, 0.8 * narrow.y + 0.6 * narrow.z, 0.8 * narrow.z - 0.6 * narrow.y));
    }
    let landing = getLanding(place, in.level, pixel);
    ripples += landing.ripples;
    let calmSlope = breeze * (0.050 * long.yz + 0.055 * large.yz + 0.050 * middle.yz);
    let slope = calmSlope + breeze * (0.040 * small.yz + 0.028 * fine.yz) + 0.12 * ripples.yz;
    let height = 0.8 * long.x + 0.7 * large.x + 0.5 * middle.x + 0.3 * small.x; // about -1 to 1

    // The ground, bent by the waves, and how much water is over it. Who swims stays whole and in clear water
    let bending = (calmSlope + 0.35 * (slope - calmSlope)) * mix(0.12, 1.0, smoothstep(1.5, 4.0, toSwimmer));
    let inView = vec2f(dot(u.toView[0].xz, bending), -dot(u.toView[1].xz, bending));
    var source = position + 0.55 * inView * min(below, 2.5) * u.projection.xy * 0.5 * u.rect.zw / distance;
    source = clamp(source, u.rect.xy + 0.5, u.rect.xy + u.rect.zw - 0.5);
    var path = getDistance(textureLoad(pictureDepth, vec2i(source), 0).r) / perMeter - far;
    if (path <= 0.02) { // that is in front of the water
        source = position;
        path = behind;
    }
    path = max(path, 0.0);
    var depth = max(path * abs(view.y), max(film, 0.0));
    var noFloor = gap; // the ground of the game ends there, which must not make a line
    if (u.floorEnd > 0.0) {
        noFloor = max(noFloor, smoothstep(0.30, 0.95, ground / u.floorEnd));
    }
    if (u.murk > 10.0) { // nothing shows through, so there is no shallow place either
        depth = max(depth, 6.0);
    }
    let shownDepth = mix(min(depth, 7.0), 6.0, noFloor);
    var bottom = textureSampleLevel(picture, pictureSampler, source / u.pictureSize, 0.0).rgb * mix(vec3f(1.0), WET_SAND, shore.wet);
    let netPixel = pixel * (1.0 + path / far);
    let netShare = smoothstep(0.08, 0.6, depth) * exp(-0.30 * depth) * free;
    if (netShare > 0.02) {
        bottom *= 1.0 + (select(0.22, 0.55, u.surfReach > 0.0) + 0.35 * u.dazzle) * netShare * getCaustics(place - view.xz * path - u.carried, netPixel);
    }

    // The water takes away red first, and has its own color the deeper it is
    let takesAway = select(vec3f(1.7, 0.85, 0.75), vec3f(1.38, 1.0, 0.78), isRiver); // or shallow rivers would be teal
    let clearness = exp(-u.murk * ((0.42 + 0.30 * u.dazzle) * shownDepth + 0.03 * min(path, 40.0)) * takesAway) * (1.0 - noFloor) *
                    select(1.0, mix(0.72, 0.30, smoothstep(12.0, 70.0, distance)), isRiver); // seen from below its bed would look dry
    let contrast = 1.0 - 0.85 * smoothstep(50.0, 250.0, u.eye.y - in.level); // from high above all waves would be noise
    var body = mix(u.shallow, u.deep, 1.0 - exp(-0.40 * shownDepth));
    // Gray water gets a clearer color
    let gray = dot(body, TO_BRIGHTNESS);
    let colorful = clamp(length(body - gray) / max(gray, 0.01) * 1.6, 0.0, 1.0);
    if (!isRiver) { // those stay as gray as their stones
        body = max(gray + (body - gray) * mix(2.6, 1.0, colorful), vec3f(0.0)) * mix(vec3f(0.66, 0.84, 0.90), vec3f(1.0), colorful);
    }
    body = mix(body, 1.15 * u.shallow, 0.35 * u.dazzle * contrast);
    var crest = 1.12 * u.shallow;
    if (u.surfReach == 0.0) { // brighter than the picture can show, all waves would be lost
        let bright = body * u.light;
        let brighter = crest * u.light;
        body *= min(1.0, 0.72 / max(max(bright.r, bright.g), max(bright.b, 1e-3)));
        crest *= min(1.0, 0.95 / max(max(brighter.r, brighter.g), max(brighter.b, 1e-3)));
    }
    // Light comes through the crests, and the sides away from it are darker
    body = mix(body, crest, 0.42 * contrast * breeze * smoothstep(0.05, 0.75, height));
    body *= 1.0 + contrast * clamp((2.2 + 1.3 * u.dazzle) * dot(slope, u.wind) + 0.20 * height, -0.30 - 0.12 * u.dazzle, 0.34 + 0.12 * u.dazzle);
    var color = mix(body * u.light, bottom, clearness);

    // What it mirrors, more of it the flatter the view. Flatter waves for that, or it would be all streaks
    let normal = normalize(vec3f(-slope.x, 1.0, -slope.y));
    let grazing = 1.0 - clamp(dot(normal, view), 0.0, 1.0);
    let mirrorSlope = 0.42 * calmSlope + 0.20 * (slope - calmSlope);
    var way = reflect(-view, normalize(vec3f(-mirrorSlope.x, 1.0, -mirrorSlope.y)));
    way.y = max(way.y, select(0.05, 0.08, isRiver)); // at the horizon the mirrored ground has gaps
    way = normalize(way);
    let horizon = mix(u.fogColor, u.light * vec3f(0.80, 0.92, 1.0), 0.5);
    let zenith = u.light * vec3f(0.36, 0.60, 0.92);
    let up = abs(reflect(-view, normal).y);
    let sky = mix(mix(horizon, zenith, smoothstep(0.0, 0.7, up)), u.shallow * u.light, u.skyTint) * u.skyColor;
    var mirrored = sky;
    var copied = 0.0; // how much of it is from the picture, which has its haze already
    var shine = (0.03 + (0.62 - 0.20 * u.dazzle) * pow(grazing, 3.2)) * smoothstep(0.0, 0.25, film);
    // There is one mirror, but a river runs downhill. Higher up than that, it would mirror its own bed
    let atMirror = select(1.0 - step(0.5, abs(in.level - u.level)),
                          1.0 - smoothstep(3.0, 8.0, u.level - in.level) - smoothstep(-1.5, 0.0, in.level - u.level), isRiver);
    if (u.heightScale > 0.0 && atMirror > 0.0) {
        let full = getFullMirrored(vec3f(place.x, u.level, place.y), way, distance, true);
        mirrored = mix(sky, full.rgb, full.a * atMirror * mix(0.55, 0.9, u.mirror));
    } else if (u.reflections > 0.0 && shine > 0.05) {
        let start = vec3f(dot(u.toView[0], vec4f(place.x, in.level, place.y, 1.0)),
                          dot(u.toView[1], vec4f(place.x, in.level, place.y, 1.0)), -distance);
        let found = getMirrored(start, vec3f(dot(u.toView[0].xyz, way), dot(u.toView[1].xyz, way), dot(u.toView[2].xyz, way)));
        copied = 0.6 * found.a * smoothstep(0.05, 0.10, shine);
        mirrored = mix(sky, found.rgb, copied);
    }
    color = mix(color, mirrored, shine);

    // Small lights on the crests, in loose patches, and the way of the sun
    let patches = smoothstep(-0.10, 0.35, gusts + 0.6 * long.x + 0.4 * large.x);
    // Close to the camera they would be large flat spots
    let glint = smoothstep(0.26, 0.60, 0.9 * small.x + 0.9 * fine.x + 0.5 * middle.x) * patches * min(breeze, 1.2) *
                smoothstep(0.009, 0.034, pixel) * min(u.glints / 0.35, 1.0);
    color += (0.20 * u.light + 0.10 * sky) * glint * (1.0 - 0.8 * u.rain) * contrast * smoothstep(0.1, 0.5, film);
    if (u.dazzle > 0.0) {
        let lit = smoothstep(-0.45, 0.35, height + 0.6 * gusts); // more of them on the crests
        color += u.dazzle * getTwinkle(onWater + 0.3 * middle.yz, pixel) * (0.25 + 0.75 * lit) * (1.0 - 0.7 * u.rain) * contrast *
                 smoothstep(0.1, 0.6, film) * mix(0.35, 1.0, smoothstep(0.008, 0.030, pixel)) * u.light * vec3f(0.80, 0.95, 0.95);
    }
    color += getSunlight(slope, view, glint) + 0.25 * sky * max(ripples.x, 0.0);

    // One foam for all
    let seen = 1.0 - smoothstep(0.05, 0.5, pixel);
    var white = 0.0;
    if (below < 1.6 && seen > 0.0) {
        // At a beach the foam of its wave takes the place of the other
        white = getSeam(onWater, film, behind * length(view.xz), ground, select(1.0 - 0.75 * flatness, 1.0 - flatness, u.surfReach > 0.0), pixel) * seen * free;
    }
    if (shore.beach > 0.0 && film > 0.0 && ground < 1.2) {
        white = max(white, 0.92 * getSurfFoam(shore, pixel) * free * seen);
    }
    if (landing.foam > 0.0) { // torn, or up close it would have the smooth edges of glass
        let grain = getWaves(onWater + 0.1 * fine.yz, 0.17, vec2f(0.6, 0.8), vec2f(0.03125, 0.0625), pixel).x;
        let torn = smoothstep(-0.05, 0.28, landing.foam - 0.45 + 0.55 * small.x + 0.75 * fine.x + 0.65 * grain);
        white = max(white, mix(0.8 * landing.foam, min(1.3 * landing.foam, 0.85) * torn, seen) * free);
    }
    if (isRiver) { // thin streaks on the current, in loose groups, and more where it falls fast. Flat, or they would look like floating stones
        let group = max(smoothstep(0.08, 0.45, frothLumps.x), 0.7 * rapid);
        let streak = group * smoothstep(0.12, 0.60, frothLumps.z);
        white = max(white, streak * (0.38 + 0.30 * rapid) * free * seen);
        // Down a ramp all of it tumbles
        let tumbling = smoothstep(0.16, 0.30, in.steep) * smoothstep(-0.30, 0.45, frothLumps.z + 0.6 * small.x + 0.6 * fine.x + 0.4 * middle.x);
        white = max(white, 0.85 * tumbling * free * mix(0.6, 1.0, seen));
    }
    let foam = getBubbles(white, onWater, pixel);
    color = mix(color, u.light * FOAM, foam);
    if (u.stir > 0.0) {
        let toBank = select(getWallDistance(place, in.level), toEdge, isRiver);
        // Around and under it the water is milky, full of air
        let air = smoothstep(0.05, 0.9, getMostFroth(frothLumps, 0.6 * max(toBank, 0.0), 0.35, rapid, pixel)) * smoothstep(-0.1, 0.2, toBank);
        color = mix(color, u.light * mix(u.shallow, vec3f(0.80, 0.86, 0.88), 0.55), 0.42 * air * free * (0.8 + 0.5 * middle.x));
        // Its shadow
        color *= 1.0 - 0.38 * smoothstep(0.05, 0.5, getFrothAt(place + 0.16 * normalize(u.toSun.xz + vec2f(0.011, 0.007)), frothLumps, toBank, 0.25, rapid, pixel));
    }
    color = mix(color, froth.rgb, froth.w);

    color = getDistant(color, distance, mix(clearness, vec3f(copied), shine) * (1.0 - max(foam, froth.w)));
    // Without a hard line at the shore
    let amount = max(smoothstep(0.0, mix(0.15, 0.03, flatness), film), max(foam, froth.w)) * opacity;
    return Water(vec4f(color, amount), vec4f(shore.wet));
}
)";

// The mist where waterfalls land: soft puffs that rise and drift away from it, in front of the fall and of the water.
inline constexpr const char* kMist = R"(
@group(0) @binding(13) var coarseMist: texture_2d<f32>; // what fsMist draws, for fsMistFill
const PUFFS = 72u; // of each waterfall, see MIST_POINTS
const MIST_TINT = 0.3; // 0 for white to 1 for the color of the water
const CLOUD = 48u; // of them. They hide the foot of the fall. The others are a thin veil above it

struct Puff {
    @builtin(position) position: vec4f,
    @location(0) corner: vec2f,
    @location(1) height: f32, // over the water
    @location(2) @interpolate(flat) alpha: f32,
    @location(3) @interpolate(flat) seed: vec2f,
    @location(4) @interpolate(flat) isCloud: f32,
    @location(5) @interpolate(flat) top: f32,
    @location(6) @interpolate(flat) hue: vec3f,
    @location(7) @interpolate(flat) soft: f32, // how thick it is, in meters
}

// A burst of spray where a current hits a rock: thrown up, and down again within a second.
fn getSpray(fall: Fall, puff: u32, index: u32) -> Puff {
    const CLOUDS = 34u; // the other puffs are drops, small and sharp, that fly higher
    var out: Puff;
    out.position = vec4f(0.0, 0.0, 2.0, 1.0); // not to be seen
    let isDrop = puff >= CLOUDS;
    let time = u.time * 0.59375 + 0.618 * fall.seed; // 19 / 32
    let burst = i32(floor(time)) % 256;
    let cell = vec2i(i32(puff * 37u) + i32(fall.seed) * 91, burst * 7);
    let ways = vec4f(getSlope(cell), getSlope(cell + vec2i(11, 5)));
    let power = 0.5 + 0.5 * getSlope(vec2i(i32(fall.seed) * 53 + 7, burst * 31)).x; // some waves hit harder
    let strength = fall.width * (0.35 + 0.65 * smoothstep(0.25, 0.85, power));
    let age = fract(time) * 1.7 - 0.12 * abs(ways.w); // in seconds
    if (strength < 0.05 || age < 0.0 || age > 1.05) {
        return out;
    }
    let side = vec2f(-fall.line.w, fall.line.z);
    let up = (1.9 + 2.9 * abs(ways.x) + select(0.0, 0.9, isDrop)) * sqrt(strength);
    let ground = fall.line.xy + fall.line.zw * (0.15 + (0.35 + 0.8 * abs(ways.z)) * age) + side * (0.55 * ways.y + 0.9 * ways.w * age);
    let height = 0.12 + up * age - 2.9 * age * age;
    let radius = select((0.13 + 0.42 * age + 0.12 * abs(ways.y)) * (0.6 + 0.6 * strength), 0.022 + 0.03 * abs(ways.y), isDrop);
    let corner = vec2f(f32(index == 1u || index >= 4u), f32(index == 2u || index == 3u || index == 5u)) * 2.0 - 1.0;
    let middle = vec4f(ground.x, fall.level + height, ground.y, 1.0);
    let point = vec3f(dot(u.toView[0], middle), dot(u.toView[1], middle), dot(u.toView[2], middle)) + vec3f(corner * radius, 0.0);
    let distance = -point.z;
    let center = vec2f(2.0, -2.0) * (u.rect.xy + 0.5 * u.rect.zw) / u.pictureSize + vec2f(-1.0, 1.0);
    out.position = vec4f(u.projection.xy * point.xy * u.rect.zw / u.pictureSize + center * distance,
                         u.projection.z * distance - u.projection.w, distance);
    out.corner = corner;
    out.height = height + corner.y * radius;
    out.seed = 20.0 * ways.xy;
    out.hue = vec3f(1.0);
    out.top = 1.0;
    out.soft = select(0.10, 0.02, isDrop);
    out.alpha = select(0.60, 0.95, isDrop) * smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.45, 1.05, age)) * smoothstep(1.0, 3.0, distance) * (1.0 - smoothstep(32.0, 44.0, distance));
    return out;
}

@vertex fn vsMist(@builtin(vertex_index) index: u32) -> Puff {
    let fall = u.falls[index / (6u * PUFFS)];
    let puff = index / 6u % PUFFS;
    if (fall.height < 0.0) {
        return getSpray(fall, puff, index % 6u);
    }
    let isCloud = puff < CLOUD;
    let time = u.time * select(0.09375, 0.1875, isCloud) + f32(puff * 29u % PUFFS) / f32(PUFFS); // 3 / 32 or 6 / 32
    let age = fract(time);
    let cell = vec2i(i32(puff * 37u) + i32(fall.seed) * 91, i32(floor(time)) % 256 * 7);
    let ways = vec4f(getSlope(cell), getSlope(cell + vec2i(11, 5)));
    let seed = vec2f(atan2(ways.y, ways.x), atan2(ways.w, ways.z)) / 3.14159265; // -1 to 1
    let size = getFallSize(fall);
    let line = fall.line.zw - fall.line.xy;
    let along = 0.5 + 0.60 * seed.x;
    // As many for a wide fall, so larger ones
    let wide = clamp(length(line) / (8.0 * size), 1.0, 2.2);
    var outward = vec2f(-line.y, line.x) / max(length(line), 0.01);
    outward *= select(-1.0, 1.0, dot(u.eye.xz - fall.line.xy, outward) > 0.0);
    let far = 0.6 * seed.y * fall.width + select(5.0, 3.5, isCloud) * age * size;
    // The cloud also drifts to both sides, where it is lower
    let sideways = select(0.0, 4.5 * seed.x * age * size, isCloud);
    let ground = fall.line.xy + along * line + outward * far + sideways * line / max(length(line), 0.01);
    let height = select(1.0 + (6.5 + 3.0 * ways.x) * age, 0.2 + (3.4 + 2.0 * ways.x) * (1.0 - 0.75 * abs(seed.x)) * age, isCloud) * size;
    var out: Puff;
    let radius = select(3.0 + 4.0 * age, (1.3 + 2.1 * age + 0.5 * wide) * wide, isCloud) * (0.75 + 0.5 * abs(seed.y)) * size;
    let corner = vec2f(f32(index % 6u == 1u || index % 6u >= 4u), f32(index % 6u == 2u || index % 6u == 3u || index % 6u == 5u)) * 2.0 - 1.0;
    let middle = vec4f(ground.x, fall.level + height, ground.y, 1.0);
    let point = vec3f(dot(u.toView[0], middle), dot(u.toView[1], middle), dot(u.toView[2], middle)) +
                vec3f(corner * radius, 0.0);
    let distance = -point.z;
    let scale = u.rect.zw / u.pictureSize;
    let center = vec2f(2.0, -2.0) * (u.rect.xy + 0.5 * u.rect.zw) / u.pictureSize + vec2f(-1.0, 1.0);
    out.position = vec4f(u.projection.xy * point.xy * scale + center * distance,
                         u.projection.z * distance - u.projection.w, distance);
    out.corner = corner;
    out.height = height + corner.y * radius;
    out.seed = 20.0 * seed;
    out.isCloud = f32(isCloud);
    out.soft = 1.0;
    out.hue = fall.color / max(max(fall.color.r, fall.color.g), max(fall.color.b, 0.01));
    out.top = (3.0 + 2.4 * ways.z) * size * sqrt(wide);
    // The veil piles up seen from the side
    let side = abs(dot(normalize(u.eye.xz - ground + vec2f(1e-3, 0.0)), outward));
    out.alpha = select(0.30 * mix(0.6, 1.0, side), mix(0.62, 0.93, clamp(2.0 * wide - 2.0, 0.0, 1.0)), isCloud) * (1.0 - select(0.4, 0.15, isCloud) * min(abs(2.0 * along - 1.0), 1.0)) *
                smoothstep(0.0, 0.15, age) * (1.0 - smoothstep(0.4, 1.0, age)) * smoothstep(2.0, 7.0, distance);
    return out;
}

@fragment fn fsMist(in: Puff) -> @location(0) vec4f {
    let distance = 1.0 / in.position.w;
    let behind = getDistance(textureLoad(pictureDepth, vec2i(in.position.xy * u.toPixels), 0).r) - distance;
    let inside = max(1.0 - dot(in.corner, in.corner), 0.0);
    // Without lines where it meets the water and the rock
    let thin = mix(1.0, 0.12 + 0.88 * exp(-pow(max(in.height, 0.0) / in.top, 2.0)), in.isCloud); // the cloud, at its top
    let most = in.alpha * thin * smoothstep(-0.6 * in.soft, in.soft, in.height) * smoothstep(0.0, 2.0 * in.soft, behind);
    // Many puffs cover each other, so none of the work below where one can't be seen
    if (most <= 0.002 || inside <= 0.01) {
        discard;
    }
    let noise = getWaves(in.corner + in.seed, 0.9, vec2f(0.8, 0.6), vec2f(0.0, -0.0625), 0.0).x +
                0.6 * getWaves(in.corner + in.seed, 0.4, vec2f(0.6, -0.8), vec2f(0.0, -0.125), 0.0).x +
                0.35 * getWaves(in.corner + in.seed, 0.19, vec2f(0.8, -0.6), vec2f(0.0, -0.1875), 0.0).x;
    let shape = smoothstep(0.0, 1.0, inside * (1.15 * inside + (2.0 + in.isCloud) * noise * inside + 1.0 * in.isCloud * inside)); // no round edge
    let alpha = most * shape;
    if (alpha <= 0.002) {
        discard;
    }
    // Billows, lit from above
    // Where the light is bright, all of it would be the same white
    let white = u.light * vec3f(1.42, 1.50, 1.55);
    let lit = white * min(1.0, 1.15 / max(max(white.r, white.g), max(white.b, 1e-3))) * clamp(0.86 + 0.16 * in.corner.y + 0.55 * noise, 0.55, 1.15);
    // A little of the color of the water. Only of what the screen can show, or bright mist would stay white
    let color = getDistant(min(lit, vec3f(1.0)) * mix(vec3f(1.0), in.hue, MIST_TINT), distance, vec3f(0.0));
    // The veil hides less than it adds, and so takes on some of the colors of the place
    let veil = 0.5 + 0.5 * dot(min(color, vec3f(1.0)), vec3f(1.0 / 3.0));
    return vec4f(color * alpha, alpha * mix(veil, 1.0, in.isCloud));
}

@vertex fn vsMistFill(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    return vec4f(f32(index & 1u) * 4.0 - 1.0, f32(index >> 1u) * 4.0 - 1.0, 0.0, 1.0);
}

// The mist in fewer pixels, over the scene
@fragment fn fsMistFill(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let texels = getTexels(position.xy);
    var mist: array<vec4f, 4>;
    var most = 0.0;
    for (var i = 0; i < 4; i++) {
        mist[i] = textureLoad(coarseMist, getTexel(texels, i), 0);
        most = max(most, mist[i].a);
    }
    if (most <= 0.0) {
        discard;
    }
    let toOwn = getDistance(textureLoad(pictureDepth, vec2i(position.xy), 0).r);
    var color = vec4f(0.0);
    var total = 0.0;
    for (var i = 0; i < 4; i++) {
        let share = getShare(texels, i, toOwn);
        color += share * mist[i];
        total += share;
    }
    return color / total;
}
)";

// How it gets into the picture.
inline constexpr const char* kOutput = R"(
fn getOverScenery(pixel: vec2i, water: vec4f, wet: f32) -> vec4f {
    if (water.a <= 0.0 && wet <= 0.0) {
        discard;
    }
    let shore = textureLoad(picture, pixel, 0).rgb * mix(vec3f(1.0), WET_SAND, wet);
    return vec4f(mix(shore, water.rgb, water.a), 1.0);
}

// All at once, in the pixels of the picture
@fragment fn fs(in: Point) -> @location(0) vec4f {
    let water = getWater(in);
    return getOverScenery(vec2i(in.position.xy), water.color, water.wet.x);
}

// In two steps: the water in fewer pixels, then from those over the scene, which stays sharp
@fragment fn fsCoarse(in: Point) -> Water {
    let water = getWater(in);
    // Another surface that shows may be in the picture already
    if (water.color.a <= 0.0 && water.wet.x <= 0.0) {
        discard;
    }
    return water;
}

@fragment fn fsFill(in: Point) -> @location(0) vec4f {
    let pixel = vec2i(in.position.xy);
    let toOwn = getDistance(textureLoad(pictureDepth, pixel, 0).r);
    let texels = getTexels(in.position.xy);
    var color = vec4f(0.0); // premultiplied
    var wet = 0.0;
    var total = 0.0;
    for (var i = 0; i < 4; i++) {
        let texel = getTexel(texels, i);
        let share = getShare(texels, i, toOwn);
        let water = textureLoad(coarseColor, texel, 0);
        color += share * vec4f(water.rgb * water.a, water.a);
        wet += share * textureLoad(coarseWet, texel, 0).r;
        total += share;
    }
    return getOverScenery(pixel, vec4f(color.rgb / max(color.a, 1e-5), color.a / total), wet / total);
}
)";

} // namespace water
} // namespace monado
