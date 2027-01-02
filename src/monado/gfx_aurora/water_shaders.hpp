#pragma once

// The shaders of water.cpp. Each kind of water has its own `getWater`, put between what all of them share.

namespace monado {
namespace water {

// What all water has: the sheet, its shores, and what is mirrored in it or below it. Needs the shader of haze.hpp.
inline constexpr const char* kCommon = R"(
struct Fall {
    line: vec4f,
    width: f32,
    level: f32,
    height: f32,
    seed: f32,
    color: vec3f,
    pace: f32,
}
struct Inflow { // see WaterInflow
    line: vec4f,
    level: f32,
    steep: f32,
    flow: vec2f,
}
struct Kind { // of water, see WaterView
    shallow: vec3f,
    murk: f32,
    deep: vec3f,
    skyTint: f32,
    skyColor: vec3f,
    glints: f32,
    current: vec2f, // its speed and the angle of the first of the WAYS, until getWater has set it. `carried` has only x, see Drift
    carried: vec2f,
    wind: vec2f,
    foam: f32,
    stir: f32,
    isRiver: f32, // 1 or 0
    dazzle: f32,
    grayness: f32,
    mirror: f32,
    surfRun: f32,
    surfRate: f32,
    surfReach: f32,
    floorEnd: f32,
    level: f32,
    hasWalls: f32,
    wallCorner: vec2f,
}
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    toView: array<vec4f, 3>,
    eye: vec3f,
    time: f32,
    light: vec3f,
    fogStart: f32,
    fogColor: vec3f,
    fogEnd: f32,
    haze: Haze,
    pictureSize: vec2f,
    toPixels: vec2f,
    toSun: vec3f,
    fogType: u32,
    sunLight: vec3f,
    rain: f32,
    toMirror: array<vec4f, 3>,
    heightScale: f32,
    mirrorLevel: f32,
    isRiverMirrored: f32, // 1 or 0
    reflections: f32,
    swimmerCount: u32,
    fallCount: u32,
    inflowCount: u32,
    kinds: array<Kind, 2>, // the one that is drawn, and the river that runs into it
    swimmers: array<vec4f, 8>,
    falls: array<Fall, 24>, // WATER_FALLS
    inflows: array<Inflow, 12>, // WATER_INFLOWS
}
@group(0) @binding(0) var<uniform> u: Uniforms;
var<private> kind: Kind; // of u.kinds, the one that getWater draws
@group(0) @binding(1) var picture: texture_2d<f32>;
@group(0) @binding(2) var pictureDepth: texture_2d<f32>;
@group(0) @binding(3) var pictureSampler: sampler;
@group(0) @binding(4) var mirrorPicture: texture_2d<f32>;
@group(0) @binding(5) var mirrorDepth: texture_2d<f32>;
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
    @location(4) flow: vec2f, // the way that it flows, or 0
    @location(5) pace: f32,
}

const FROTH_HEIGHT = 0.22; // of the highest froth, see getFrothAt
const SURF_HEIGHT = 0.9; // more than any wave runs up the beach, see surfReach
const BANK_WET_HEIGHT = 0.14; // modest wet shoreline margin above still lakes and pools

// How far the drawn sheet is above the middle of the waves: at their tops, or a bit below the camera. At least as high
// as the surf runs up the beach or the wet shoreline band on lakes (faded out near river mouths so no gap opens).
fn getLift(corner: vec3f) -> f32 {
    var nearInflow = 0.0;
    for (var i = 0u; i < u.inflowCount; i++) {
        let line = u.inflows[i].line;
        let along = line.zw - line.xy;
        let away = length(corner.xz - line.xy - clamp(dot(corner.xz - line.xy, along) / max(dot(along, along), 1e-4), 0.0, 1.0) * along);
        if (abs(corner.y - u.inflows[i].level) < 0.5) {
            nearInflow = max(nearInflow, 1.0 - smoothstep(1.0, 8.0, away));
        }
    }
    let bankLift = select(0.0, BANK_WET_HEIGHT * (1.0 - nearInflow), u.kinds[0].foam > 0.0 && u.kinds[0].isRiver == 0.0);
    let maxLift = max(max(select(0.0, SURF_HEIGHT, u.kinds[0].surfReach > 0.0),
                          select(0.0, FROTH_HEIGHT, u.kinds[0].stir > 0.0 && u.kinds[0].hasWalls > 0.0)),
                      bankLift);
    return clamp(0.6 * (u.eye.y - corner.y), 0.0, maxLift);
}

@vertex fn vs(@location(0) corner: vec4f, @location(1) river: vec4f) -> Point { // steep, flow and pace, see WaterPoint
    let world = corner.xyz + vec3f(0.0, getLift(corner.xyz), 0.0);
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
    out.steep = river.x;
    out.flow = river.yz;
    out.pace = river.w;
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

// One of the ways that the water flows at a place, see getWater
struct Drift {
    carried: vec2f, // how far the current has brought the pattern
    way: vec2f,     // 0 where it stands still
    share: f32,     // of their squares the sum is 1. So waves that are mixed are as high as each of them
}
var<private> drifts: array<Drift, 5>;
var<private> driftCount = 0u;

// getWaves of a pattern that drifts with the current. `place` is on the water
fn getDrifting(place: vec2f, length: f32, turn: vec2f, speed: vec2f, pixel: f32) -> vec3f {
    if (pixel >= 0.45 * length) {
        return vec3f(0.0);
    }
    var waves = vec3f(0.0);
    for (var i = 0u; i < driftCount; i++) {
        waves += drifts[i].share * getWaves(place - drifts[i].carried, length, turn, speed, pixel);
    }
    return waves;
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

fn getFallSize(fall: Fall) -> f32 {
    // Those of Makna Forest are almost 300 m high
    let size = clamp(0.35 + fall.height / 90.0, 0.4, 1.6) + max(fall.height - 185.0, 0.0) / 25.0;
    return size * mix(0.65, 1.0, isTall(fall));
}

// 0 for the foot of a steep river, see addRapids
fn isTall(fall: Fall) -> f32 {
    return step(1.0, fall.height);
}

struct Landing {
    foam: f32,
    ripples: vec3f, // as in getRipples
}

// Where waterfalls land in the water: thick foam that breaks up on its way out, and low waves around it.
fn getLanding(place: vec2f, level: f32, inRiver: f32, pixel: f32) -> Landing {
    var landing = Landing(0.0, vec3f(0.0));
    for (var i = 0u; i < u.fallCount; i++) {
        let fall = u.falls[i];
        let tall = isTall(fall); // otherwise only thin threads with gaps, low waves, and all of it reaches up the ramp
        let high = mix(0.5, mix(2.2, 0.5, tall), inRiver); // not in another lake close by
        if (fall.height < 0.0 || abs(level - fall.level) > high) {
            continue;
        }
        let line = fall.line.zw - fall.line.xy;
        let length2 = max(dot(line, line), 1e-4);
        let along = dot(place - fall.line.xy, line) / length2;
        // How much it stirs the water, less at both ends
        let size = getFallSize(fall) * mix(1.0, 0.45, smoothstep(0.15, 0.55, abs(along - 0.5)));
        let way = place - fall.line.xy - clamp(along, 0.0, 1.0) * line;
        let toLine = length(way);
        let out = max(toLine - fall.width, 0.0);
        if (out > 42.0 * size) {
            continue;
        }
        let outward = way / max(toLine, 0.01);
        // Moves away from the line
        var moving = vec2f(along * sqrt(length2), toLine);
        if (tall == 0.0) { // with the river, down the ramp and on into the lake
            let onWater = place - fall.line.xy;
            let way = line / sqrt(length2);
            moving = vec2f(dot(onWater, way), dot(onWater, vec2f(-way.y, way.x)) - fall.pace * u.kinds[1].carried.x);
        }
        let eddy = getWaves(moving, 11.0, vec2f(1.0, 0.0), vec2f(0.0, -0.0625), pixel);
        moving += 2.2 * eddy.zy * vec2f(1.0, -1.0); // it swirls
        let large = getWaves(moving, 4.6, vec2f(1.0, 0.0), vec2f(0.0, -0.15625), pixel);
        let torn = moving + 0.5 * large.yz;
        let middle = getWaves(torn, 1.9, vec2f(1.0, 0.0), vec2f(0.03125, -0.375), pixel);
        let small = getWaves(torn + 0.3 * middle.yz, 0.7, vec2f(1.0, 0.0), vec2f(-0.0625, -0.8125), pixel);
        // Whole at the line, then a net whose threads get thinner and break
        let near = out / size;
        let toThread = abs(middle.x + 0.55 * small.x + 0.25 * large.x);
        let thick = mix(0.40, 1.0, tall) * (0.90 * exp(-near / 4.5) + 0.20 * exp(-near / 14.0));
        // Far away the threads are too thin for the pixels. Then it is even, as white as they are on average
        let threads = 1.0 - smoothstep(thick, thick + 0.05 + 0.10 * exp(-near / 4.0), toThread);
        let net = mix(threads, min(1.9 * thick, 1.0), smoothstep(0.15, 0.6, pixel));
        let broken = smoothstep(-0.35, 0.15, large.x + 0.4 * middle.x + mix(0.25, 1.0, tall) * exp(-near / 9.0) - 0.022 * near);
        let same = mix(1.0 - smoothstep(0.0, high, abs(level - fall.level)), 1.0, tall); // or it would end in a line there
        landing.foam = max(landing.foam, mix(0.58, 1.0, tall) * same * net * broken * (0.45 + 0.52 * exp(-near / 11.0)) * (1.0 - smoothstep(26.0, 42.0, near)) * (0.88 + 0.5 * small.x));
        // About 5 m long, uneven
        let phase = 1.35 * out + 1.6 * large.x - 1.76714587 * u.time; // 2 pi * 9 / 32 a second
        let strength = mix(0.35, 1.0, tall) * same * size * exp(-near / 12.0) * (1.0 - smoothstep(20.0, 40.0, near)) * (0.7 + large.x);
        landing.ripples += strength * vec3f(0.30 * sin(phase), 1.35 * 0.8 * cos(phase) * outward);
        landing.ripples += mix(0.35, 1.0, tall) * same * exp(-near / 3.0) * vec3f(0.4 * middle.x, 1.2 * (middle.z * outward + middle.y * vec2f(-outward.y, outward.x)));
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
    let size = select(1.0, 1.7, kind.surfRun > 0.0);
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
    return clamp((u.eye.y - u.mirrorLevel) / max(rise - slope, 1e-6), 0.5, 1e6);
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
    let softness = size.y * mix(0.0205, 0.010, kind.mirror) * clamp(way / 20.0, 0.15, 1.0);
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
    let time = u.time * kind.surfRate + shift + 16.0;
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
        let since = (part + f32(i) - left) / kind.surfRate;
        if (since > 0.0) {
            wet = max(wet, (1.0 - smoothstep(1.0, 9.0, since)) * smoothstep(0.0, 0.12 * reach, height - high));
        }
    }
    let fresh = smoothstep(0.0, 0.7 * RISE, part) * (1.0 - smoothstep(RISE, 0.95, part));
    return Run(level, wet, fresh);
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
    // How much deeper the ground gets that way, for each meter. Measured over a few meters, so that the wave has no cuts
    // where the flat pieces of the ground meet
    var reach = kind.surfReach;
    var run = Run(0.0, 0.0, 0.0);
    var deeper = vec2f(0.0);
    var film = ground; // how deep the water is, that of the wave on the beach too
    // Nothing runs up the sides of rocks
    let beach = select(0.0, flatness * (1.0 - smoothstep(1.0, 1.8, ground)), kind.surfReach > 0.0);
    var bend = vec2f(0.0);
    if (beach > 0.0 && ground > -SURF_HEIGHT) {
        let sidewards = 3.6 * vec2f(getWaves(place, 8.3, vec2f(0.8, 0.6), vec2f(0.0, 0.03125), pixel).x,
                                    getWaves(place, 9.1, vec2f(-0.28, 0.96), vec2f(0.03125, 0.0), pixel).x);
        let narrow = 0.9 * vec2f(getWaves(place + sidewards, 2.7, vec2f(0.6, -0.8), vec2f(0.03125, 0.03125), pixel).x,
                                 getWaves(place + sidewards, 3.1, vec2f(0.96, 0.28), vec2f(0.0, -0.03125), pixel).x);
        bend = around * (sidewards + narrow);
        let local = groundSide.xz / select(groundSide.y, 1e-6, abs(groundSide.y) < 1e-6);
        let wide = getWideSlope(seenBelow, local);
        deeper = wide.xy;
        let high = -ground + select(0.0, wide.z, kind.surfRun > 0.0) + 0.95 * min(length(deeper), 0.12) * dot(bend, vec2f(0.7071));
        if (kind.surfRun > 0.0) {
            reach = clamp(length(deeper) * kind.surfRun, 0.2 * reach, reach);
        }
        run = getRun(place, high, reach);
        film = mix(ground, run.level - high, beach);
    }
    var wet = max(run.wet, smoothstep(-0.02, 0.0, film)) * flatness * (1.0 - smoothstep(0.10, 0.45, ground));
    if (kind.surfReach <= 0.0 && kind.foam > 0.0 && kind.isRiver == 0.0) {
        let bankWobble = 0.035 * getWaves(place, 2.3, vec2f(0.8, 0.6), vec2f(0.03125, 0.0), pixel).x +
                         0.020 * getWaves(place, 0.9, vec2f(-0.28, 0.96), vec2f(0.0, 0.03125), pixel).x;
        let bankWet = 0.75 * smoothstep(-0.14, 0.0, film + bankWobble) * mix(0.10, 1.0, flatness) * (1.0 - smoothstep(0.08, 0.40, ground));
        wet = max(wet, bankWet);
    }
    return Shore(place, film, wet, beach, bend, deeper, reach, run);
}

const FOAM = vec3f(1.75, 1.85, 1.9);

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

const TO_BRIGHTNESS = vec3f(0.3, 0.59, 0.11);

// The way of the sun over the water: crisp sparkling micro-ripples plus a tight directional sun-path sheen.
fn getSunlight(slope: vec2f, detailSlope: vec2f, view: vec3f, inSun: f32) -> vec3f {
    let sunFar = length(u.toSun.xz);
    let sunFlat = select(vec2f(1.0, 0.0), u.toSun.xz / max(sunFar, 1e-4), sunFar > 1e-4);
    let sunHeight = clamp(u.toSun.y, 0.08, 0.34);
    let toSun = vec3f(sunFlat * sqrt(1.0 - sunHeight * sunHeight), sunHeight).xzy;
    let half = (toSun + view) / max(length(toSun + view), 1e-4);
    let pathNormal = normalize(vec3f(-1.6 * slope.x, 1.0, -1.6 * slope.y));
    let sparkleNormal = normalize(vec3f(-2.4 * detailSlope.x, 1.0, -2.4 * detailSlope.y));
    let pathFacing = max(dot(pathNormal, half), 0.0);
    let sparkleFacing = max(dot(sparkleNormal, half), 0.0);
    let sparkle = pow(sparkleFacing, 340.0) * (2.6 + 2.0 * inSun);
    let path = pow(pathFacing, 120.0) * (0.28 + 0.55 * inSun);
    let fade = (1.0 - 0.7 * u.rain) * (1.0 - smoothstep(0.18, 0.50, view.y));
    return u.sunLight * (sparkle + path) * fade;
}

struct Water {
    @location(0) color: vec4f, // its alpha is how much of the scene it hides
    @location(1) wet: vec4f,   // in x, how wet the sand is where there is no water
}
)";

// Where rocks and banks are.
inline constexpr const char* kFroth = R"(
// From a place on the water to the closest rock or bank, in meters. Beyond 17 meters it grows
// faster than that, up to 60, so that nothing shows where the map ends.
// Not `level`: Metal has a function of that name.
fn getWallDistance(place: vec2f, surface: f32) -> f32 {
    const SIZE = 384.0; // of a WallMap, in meters
    const REACH = 24.0;
    let part = (place - kind.wallCorner) / SIZE;
    let toEdge = max(abs(part.x - 0.5), abs(part.y - 0.5));
    if (kind.hasWalls == 0.0 || toEdge > 0.5 || abs(surface - kind.level) > 0.5) {
        return 60.0;
    }
    let known = textureSampleLevel(wallDistances, pictureSampler, part, 0.0).r;
    return known * REACH + 36.0 * max(smoothstep(0.7, 1.0, known), smoothstep(0.38, 0.45, toEdge));
}

)";

// Lakes, rivers and seas, in the colors of those of the game, with more on it: a surf that is not straight, wet sand, foam below
// waterfalls, froth in fast water, and rings of rain.
inline constexpr const char* kSurface = R"(
const WAYS = 16.0; // see addFlowing. The same as in Water.cpp

fn getWayOf(flow: vec2f, river: Kind) -> f32 { return (atan2(flow.y, flow.x) - river.current.y) / 6.28318531 * WAYS; }
fn getFlowOf(way: f32, river: Kind) -> vec2f {
    let angle = river.current.y + 6.28318531 / WAYS * way;
    return vec2f(cos(angle), sin(angle));
}

// Where a river runs into a lake
struct Mouth {
    share: f32, // how much a lake looks like the river there, 1 at the line between them
    near: f32,  // 1 at that line to 0 some meters away, on both sides
    steep: f32, // how steep the river is there, and less further out in the lake
    flow: vec2f, // the way of the river there
    pace: f32,
    away: f32, // how far that line is, in meters
}
fn getMouth(place: vec2f, level: f32, pixel: f32) -> Mouth {
    const REACH = 34.0; // in meters
    const HIGH = 2.2; // up the river, which can be steep
    var closest = REACH;
    var nearest = 0u;
    for (var i = 0u; i < u.inflowCount; i++) {
        let line = u.inflows[i].line;
        let along = line.zw - line.xy;
        let away = length(place - line.xy - clamp(dot(place - line.xy, along) / max(dot(along, along), 1e-4), 0.0, 1.0) * along);
        if (away < closest && abs(level - u.inflows[i].level) < HIGH) {
            closest = away;
            nearest = i;
        }
    }
    if (closest >= REACH) {
        return Mouth(0.0, 0.0, 0.0, vec2f(0.0), 0.0, REACH);
    }
    let low = 1.0 - smoothstep(0.1, HIGH, abs(level - u.inflows[nearest].level));
    var flow = u.inflows[nearest].flow;
    let pace = length(flow);
    if (pace > 0.0) {
        flow = getFlowOf(round(getWayOf(flow, u.kinds[1])), u.kinds[1]); // all of a mouth flows the same way, and never between two of them
    }
    // Uneven, and it drifts with the river
    let onWater = place - pace * u.kinds[1].carried.x * flow;
    let out = closest * (1.0 + 0.7 * getWaves(onWater, 7.3, vec2f(0.8, 0.6), vec2f(0.0), pixel).x + 0.35 * getWaves(onWater, 2.3, vec2f(-0.28, 0.96), vec2f(0.0), pixel).x);
    let inReach = 1.0 - smoothstep(0.7 * REACH, REACH, closest); // or the furthest of it would be cut off
    // Far enough to see the current run into the lake, but no farther: both waters are drawn where they mix. Not in another lake close by that lies higher or lower
    let isSame = step(abs(level - u.inflows[nearest].level), 0.5);
    return Mouth((1.0 - smoothstep(6.0, 28.0, out)) * inReach * isSame, low * (1.0 - smoothstep(0.5, 6.0, closest)),
                 u.inflows[nearest].steep * (1.0 - smoothstep(0.0, 15.0, out)), flow, pace, closest);
}

// Waves that all run with the wind, `turn` away from it as a sine, with crests `wide` times as long as they are apart:
// height in x, about -0.5 to 0.5, and slope in yz
fn getRow(place: vec2f, length: f32, wide: f32, turn: f32, speed: f32, pixel: f32) -> vec3f {
    let strength = 1.0 - smoothstep(0.15, 0.6, pixel / length);
    if (strength <= 0.0) {
        return vec3f(0.0);
    }
    let way = kind.wind * sqrt(1.0 - turn * turn) + vec2f(-kind.wind.y, kind.wind.x) * turn;
    let across = vec2f(-way.y, way.x);
    var bumps = vec3f(0.0);
    for (var i = 0u; i < driftCount; i++) {
        let onWater = place - drifts[i].carried;
        bumps += drifts[i].share * getBumps(vec2f(dot(onWater, way) / length - speed * getHurry() * u.time, dot(onWater, across) / (length * wide)));
    }
    return strength * vec3f(bumps.x, bumps.y * way + bumps.z / wide * across);
}

// How fast the waves are. A whole number, so that they still repeat after WATER_PERIOD
fn getHurry() -> f32 {
    return select(1.0, 2.0, kind.dazzle > 0.0);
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
            let a = getDrifting(place, size, vec2f(0.8, 0.6), vec2f(0.6875, 0.25), 0.0).x;
            let b = getDrifting(place, 1.31 * size, vec2f(-0.28, 0.96), vec2f(0.4375, -0.5625), 0.0).x;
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
    let holes = getDrifting(place, 0.55, vec2f(0.8, 0.6), vec2f(0.03125, -0.0625), pixel);
    let grain = getDrifting(place + 0.12 * holes.yz, 0.17, vec2f(-0.28, 0.96), vec2f(-0.0625, 0.03125), pixel).x;
    let torn = 0.80 + 0.60 * holes.x + 0.80 * grain;
    return foam * clamp(mix(torn, 1.0, 0.55 * foam * foam), 0.0, 1.0);
}

// Foam along the edge of the water, and `behind` meters in front of what stands in it. `own` is how much an edge has
fn getSeam(place: vec2f, film: f32, behind: f32, ground: f32, own: f32, pixel: f32) -> f32 {
    let lumps = getDrifting(place, 0.9, vec2f(0.8, -0.6), vec2f(0.15625, 0.09375), pixel).x;
    let holes = getDrifting(place, 0.32, vec2f(0.6, 0.8), vec2f(-0.125, 0.1875), pixel).x;
    let lap = 0.03 * sin(1.96349541 * u.time + 3.5 * lumps);
    let torn = 0.11 * lumps + 0.07 * holes + lap;
    let seam = smoothstep(0.0, 0.08, film + torn) * (1.0 - smoothstep(0.08, 0.28, film + 1.35 * torn));
    let around = 0.8 * (1.0 - smoothstep(0.03, 0.24 + 0.15 * lumps, behind)) * smoothstep(0.3, 0.8, ground);
    return kind.foam * 0.65 * max(seam * own, around) * smoothstep(-0.28, 0.24, lumps + 0.7 * holes);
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
    let size = select(mix(0.75, 0.38, smoothstep(0.8, 2.5, toBank)), 0.34, kind.isRiver > 0.0);
    let along = 0.22 * kind.current / max(length(kind.current), 0.3);
    let torn = 0.5 * (getDrifting(place - along, size, vec2f(0.6, 0.8), vec2f(0.125, -0.0625), pixel).x +
                      getDrifting(place + along, size, vec2f(0.6, 0.8), vec2f(0.125, -0.0625), pixel).x);
    let small = getDrifting(place, 0.26, vec2f(0.8, -0.6), vec2f(-0.15625, 0.09375), pixel).x;
    return thick * smoothstep(0.22, 0.62, thick + (1.15 - 0.7 * thick) * (1.0 * torn + 0.6 * small) + 0.05);
}

// Thin streaks of foam along the current, as strong as if none of the water stood still
fn getStreaks(place: vec2f, pixel: f32) -> f32 {
    var streaks = 0.0;
    var squares = 0.0;
    for (var i = 0u; i < driftCount; i++) {
        let way = drifts[i].way;
        if (all(way == vec2f(0.0))) {
            continue;
        }
        let onWater = place - drifts[i].carried;
        let bend = getWaves(onWater, 1.6, vec2f(0.8, -0.6), vec2f(0.0, 0.03125), pixel).x;
        let turned = vec2f(0.38 * dot(onWater, way), dot(onWater, vec2f(-way.y, way.x)) + 0.35 * bend);
        streaks += drifts[i].share * getWaves(turned, 0.22, vec2f(0.96, 0.28), vec2f(0.03125, 0.0), pixel).x;
        squares += drifts[i].share * drifts[i].share;
    }
    return streaks / sqrt(max(squares, 1e-4));
}

// Large ones that drift, in x, and in y the patches of froth on them. For rivers that is how much froth there is along the
// bank, and z has streaks on the current
fn getFrothLumps(place: vec2f, pixel: f32) -> vec3f {
    let drifting = getDrifting(place, 5.3, vec2f(0.96, 0.28), vec2f(0.03125, 0.0), pixel).x;
    if (kind.isRiver == 0.0) { // small patches, drawn out along the current, in loose groups. None where nothing flows
        var patches = 0.0;
        for (var i = 0u; i < driftCount; i++) {
            let onWater = place - drifts[i].carried;
            let way = select(vec2f(1.0, 0.0), drifts[i].way, any(drifts[i].way != vec2f(0.0)));
            let long = vec2f(0.45 * dot(onWater, way), dot(onWater, vec2f(-way.y, way.x)));
            patches += drifts[i].share * getWaves(long, 1.5, vec2f(0.8, 0.6), vec2f(0.03125, 0.0), pixel).x;
        }
        return vec3f(drifting, 0.75 * patches + 0.45 * drifting - 1.2 * (1.0 - smoothstep(0.1, 0.6, length(kind.current))), 0.0);
    }
    // More of it where the bank is rough. It grows and shrinks there, as both of the next ones pass through each other,
    // and what the current tears off comes past in surges
    let rough = getWaves(place, 9.7, vec2f(0.8, 0.6), vec2f(0.0), pixel).x;
    let growing = getWaves(place, 3.4, vec2f(-0.28, 0.96), vec2f(0.09375, 0.03125), pixel).x +
                  getWaves(place, 2.9, vec2f(0.6, 0.8), vec2f(-0.0625, -0.09375), pixel).x;
    let surges = getDrifting(place, 6.7, vec2f(0.6, -0.8), vec2f(0.03125, 0.0), pixel).x + 0.5 * getDrifting(place, 1.9, vec2f(0.6, -0.8), vec2f(0.0625, 0.0), pixel).x;
    let bank = 0.50 * rough + 0.50 * growing + 0.60 * surges;
    return vec3f(drifting, bank, getStreaks(place, pixel));
}

// How high it can be there. Less, the farther the bank is
fn getMostFroth(lumps: vec3f, toBank: f32, strike: f32, rapid: f32, pixel: f32) -> f32 {
    let surge = sin(0.98174770 * u.time + 9.0 * lumps.x); // 2 pi * 5 / 32 a second
    if (kind.isRiver > 0.0) {
        let fast = smoothstep(0.8, 1.7, length(kind.current));
        let much = smoothstep(-0.50, 0.75, lumps.y + 0.5 * rapid + 0.48 * fast);
        let reach = mix(0.09, 0.66 + 0.45 * fast, much * much) * (1.0 + 0.25 * surge) + 0.6 * min(pixel, 2.5);
        let near = max(toBank, 0.0) / reach;
        return mix(0.30, 0.70 - 0.16 * fast, much) * exp(-near * near) * (1.0 - 0.15 * smoothstep(0.03, 0.25, pixel));
    }
    let wide = (0.35 + 1.05 * strike) * (1.0 + 0.8 * lumps.x + 0.18 * surge);
    let near = max(toBank, 0.0) / max(wide + 3.0 * min(pixel, 2.5), 0.05);
    let raft = smoothstep(0.02 - 0.26 * rapid, 0.42 - 0.17 * rapid, lumps.y) * max(min(0.5 * kind.stir, 1.0), rapid);
    // Low where it is narrow, or it would stand there like a fin
    let tall = min(0.55 + 0.45 * strike, 1.0) * smoothstep(0.0, 0.9, wide);
    let thick = max(tall * exp(-near * near), (0.34 + 0.48 * rapid) * raft); // flat ones, or they would look like foam rubber
    return thick * (1.0 - 0.6 * smoothstep(0.03, 0.25, pixel)); // far away it would be a white line
}

// The froth that a view ray meets: its color, and in w how much it covers. The ray reaches the water at `place`, `far`
// away, and what is behind it is `behind` away.
fn getFrothBody(place: vec2f, lumps: vec3f, view: vec3f, far: f32, behind: f32, level: f32, toEdge: f32, fromEdge: vec2f, rapid: f32, pixel: f32, across: f32) -> vec4f {
    // Rivers run downhill and have no map of their banks
    let isRiver = kind.isRiver > 0.0;
    let slant = view.xz / max(view.y, 0.12);
    var strike = 0.10;
    if (!isRiver) {
        // In front of the rock, not in it
        let front = place + view.xz * (max(far - behind, 0.0) + 0.3);
        let side = vec2f(getWallDistance(front + vec2f(0.4, 0.0), level), getWallDistance(front + vec2f(0.0, 0.4), level)) - getWallDistance(front, level);
        let speed = length(kind.current);
        strike = 0.30 + 0.70 * min(0.7 * speed, 1.0) * clamp(-dot(side, kind.current) / max(length(side) * speed, 1e-4), 0.0, 1.0);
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
    // White, of bubbles, and hardly shaded: with dark sides it would look like wool
    let bubbles = getDrifting(found, 0.075, vec2f(-0.28, 0.96), vec2f(-0.125, 0.1875), pixel).x;
    let holes = getDrifting(found, 0.17, vec2f(0.6, 0.8), vec2f(0.09375, 0.0625), pixel);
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
    let a = getDrifting(place, 1.7, vec2f(0.8, 0.6), vec2f(0.09375, 0.03125), pixel);
    let b = getDrifting(place + 0.35 * a.yz, 1.1, vec2f(-0.28, 0.96), vec2f(-0.0625, 0.09375), pixel);
    let line = 1.0 - smoothstep(0.0, 0.24, abs(a.x + b.x));
    return line * line * (0.75 + 1.2 * a.x) - 0.12;
}

// What needs the pixels next to it, which is not allowed in what only some of them do
struct Sides {
    pixel: f32, // how large it is on the water, in meters
    across: f32,
    fromEdge: vec2f, // which way the edge of a river gets farther
    seenBelow: vec3f,
    ground: vec3f,
    sheet: vec3f,
}
fn getSides(in: Point) -> Sides {
    let onX = dpdx(in.world.xz);
    let onY = dpdy(in.world.xz);
    let turned = onX.x * onY.y - onX.y * onY.x;
    let toEdge = -in.added;
    let fromEdge = vec2f(dpdx(toEdge) * onY.y - dpdy(toEdge) * onX.y, dpdy(toEdge) * onX.x - dpdx(toEdge) * onY.x) *
                   select(1.0 / turned, 0.0, abs(turned) < 1e-9);
    let seenBelow = u.eye + getGround(vec2i(in.position.xy * u.toPixels));
    return Sides(max(length(onX), length(onY)), min(length(onX), length(onY)), fromEdge, seenBelow, cross(dpdx(seenBelow), dpdy(seenBelow)),
                 cross(dpdx(in.world), dpdy(in.world)));
}

// The water of `kind`. `inRiver` is how much of it is that of the river: 1 there, and in a lake where one runs into it.
// At the line between them all has to be the same
fn getWaterOf(in: Point, sides: Sides, mouth: Mouth, inRiver: f32) -> Water {
    let nothing = Water(vec4f(0.0), vec4f(0.0));
    let position = in.position.xy * u.toPixels;
    var pixel = sides.pixel;
    let across = sides.across;
    let isRiver = kind.isRiver > 0.0;
    var toEdge = -in.added; // how far the edge of a river is
    let toSheet = in.world - u.eye;
    let sheetFar = length(toSheet);
    let ray = toSheet / sheetFar;
    let view = -ray;
    let perMeter = 1.0 / (in.position.w * sheetFar); // of the view, how much of it is distance
    let pixelPlace = vec2i(position);
    let behindSheet = getDistance(textureLoad(pictureDepth, pixelPlace, 0).r) / perMeter; // along the view
    let seenBelow = sides.seenBelow;
    let groundSide = sides.ground;
    let flatness = smoothstep(0.80, 0.94, abs(groundSide.y) / max(length(groundSide), 1e-6));
    var far = sheetFar + (in.world.y - in.level) / max(-ray.y, 1e-3); // to the level of the water
    var ground = in.level - seenBelow.y; // how far it is below the water
    if (isRiver) { // that is a slope. Who looks up it would see the bed in front of the level
        let side = sides.sheet;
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
    var toLeg = 1e3; // of who stands in it
    var wading = 0.0; // how much they do
    var feet = 0.0; // the shade around theirs
    for (var i = 0u; i < u.swimmerCount; i++) {
        let swimmer = u.swimmers[i];
        let away = length(shorePlace - swimmer.xy);
        clear *= mix(1.0, smoothstep(0.5, 1.1, away), swimmer.z);
        // What is higher than the feet and close to them is a leg
        noLeg *= 1.0 - smoothstep(0.03, 0.10, seenBelow.y - swimmer.w) * (1.0 - smoothstep(0.5, 0.8, away));
        toSwimmer = min(toSwimmer, away + 5.0 * (1.0 - swimmer.z));
        // Clear and shallow water would not show that they stand in it
        let wades = (1.0 - swimmer.z) * smoothstep(0.02, 0.15, in.level - swimmer.w) * step(in.level - swimmer.w, 2.0);
        let onGround = length(seenBelow.xz - swimmer.xy);
        feet = max(feet, wades * exp(-onGround * onGround / 0.30));
        let fromLeg = length(u.eye.xz + ray.xz * far - swimmer.xy);
        if (wades > 0.0 && fromLeg < toLeg) {
            toLeg = fromLeg;
            wading = wades;
        }
    }
    let free = clear * noLeg; // of foam
    var shore = getShore(shorePlace, seenBelow, groundSide, flatness, ground, clear, pixel);
    shore.wet *= noLeg;
    var film = shore.film;
    if (isRiver) { // its water ends in the middle of the ground, in straight lines
        let bends = 0.42 * getWaves(shorePlace, 3.1, vec2f(0.8, 0.6), vec2f(0.0), pixel).x + 0.26 * getWaves(shorePlace, 1.1, vec2f(-0.28, 0.96), vec2f(0.0), pixel).x;
        toEdge -= 0.34 + bends + 0.04 * sin(1.96349541 * u.time + 9.0 * bends);
        toEdge = mix(toEdge, 4.0, smoothstep(0.6, 1.0, mouth.near)); // the banks end where the lake begins
        film = min(film, 0.30 * toEdge);
        shore.wet = 0.8 * smoothstep(-0.11, -0.01, film) * smoothstep(0.0, 0.3, -in.added) * mix(flatness, 1.0, mouth.near);
    } else { // there too, or its bed would be brighter. All of it, or the edges of the ground would show
        shore.wet = mix(shore.wet, 0.8 * smoothstep(-0.11, -0.01, film), inRiver);
    }
    let steep = select(max(mix(in.steep, mouth.steep, mouth.near), inRiver * mouth.steep), mix(in.steep, mouth.steep, mouth.near), isRiver);
    // There is no shore between them, though the ground reaches the surface
    let joined = 0.4 * mouth.near * smoothstep(-0.25, -0.05, ground) * step(0.5, toEdge + select(1.0, 0.0, isRiver));
    if (joined > 0.0) { // elsewhere it stays below 0 behind the edge, or there would be foam
        film = max(film, joined);
    }
    var froth = vec4f(0.0);
    let rapid = smoothstep(0.09, 0.22, steep);
    // Who looks down a ramp sees it almost from the side. Its white water would be a smooth gray strip there
    pixel = mix(pixel, min(pixel, 3.0 * across), rapid);
    var frothLumps = vec3f(0.0);
    // Fade river-only froth smoothly at the mouth so aerated water and froth do not cut off at the geometric seam
    let ownFroth = select(1.0 - inRiver, 1.0 - smoothstep(0.30, 0.92, mouth.near), isRiver);
    let hasFroth = u.kinds[0].stir > 0.0 && ownFroth > 0.0;
    if (hasFroth) {
        frothLumps = getFrothLumps(u.eye.xz + ray.xz * far, pixel);
        if (!isRiver) { // the current is weak where it is shallow
            frothLumps.y -= 0.5 * (1.0 - smoothstep(0.35, 1.3, ground));
        }
        froth = getFrothBody(u.eye.xz + ray.xz * far, frothLumps, view, far, behindSheet, in.level, toEdge, sides.fromEdge, rapid, pixel, across);
        froth.w *= ownFroth;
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
    let behind = max(behindSheet - far, 0.0);
    let below = behind * abs(view.y);
    let scenery = textureLoad(picture, pixelPlace, 0).rgb;
    // Between the ground and the water of the game there can be a gap, with a black floor far below. That is water too
    let gap = max(in.added, 0.0) * smoothstep(3.0, 4.0, below) * (1.0 - smoothstep(0.06, 0.12, max(scenery.r, max(scenery.g, scenery.b))));
    let opacity = max(1.0 - max(in.added, 0.0) * smoothstep(2.2, 3.0, below), gap);
    if (opacity <= 0.0) {
        return nothing;
    }

    // Anisotropic pixel footprint blended toward pixel so grazing surfaces stay flicker-free while matching river ramps
    let ripplePixel = mix(sqrt(max(pixel * across, 1e-8)), pixel, 0.35);
    // The waves: long and calm ones, with smaller ones on them, stronger in some places than in others
    let gusts = getWaves(place, 47.0, vec2f(0.8, 0.6), vec2f(0.0), pixel).x;
    let breeze = max(1.0 + 0.8 * gusts, 0.65) * (1.0 + 0.35 * kind.stir) * smoothstep(-0.05, 0.6, film + 0.15);
    let long = getRow(place, 13.0, 2.6, 0.10, 0.0625, pixel);
    let large = getRow(place + 0.8 * long.yz, 5.1, 2.0, -0.30, 0.125, pixel);
    let middle = getRow(place + 0.4 * large.yz, 2.1, 1.7, 0.34, 0.1875, ripplePixel);
    let small = getRow(place + 0.2 * middle.yz, 0.85, 1.5, -0.42, 0.28125, ripplePixel);
    let fine = getRow(place + 0.1 * small.yz, 0.36, 1.4, 0.25, 0.4375, ripplePixel);
    let micro = getRow(place + 0.06 * fine.yz, 0.17, 1.3, -0.35, 0.5625, pixel);
    var ripples = vec3f(0.0); // height in x and slope in yz
    let dropsSeen = 1.0 - smoothstep(0.012, 0.045, pixel);
    if (u.rain > 0.0 && dropsSeen > 0.0) {
        let wide = getDrops(place, 0.62, 1.25);
        // Turned, so that the squares of both do not show
        let narrow = getDrops(vec2f(0.8 * place.x - 0.6 * place.y, 0.6 * place.x + 0.8 * place.y), 0.41, 1.5);
        ripples += dropsSeen * (0.8 * wide + 0.6 * vec3f(narrow.x, 0.8 * narrow.y + 0.6 * narrow.z, 0.8 * narrow.z - 0.6 * narrow.y));
    }
    let landing = getLanding(place, in.level, inRiver, ripplePixel);
    ripples += landing.ripples;
    let calmSlope = breeze * (0.050 * long.yz + 0.055 * large.yz + 0.050 * middle.yz);
    let detailSlope = breeze * (0.042 * small.yz + 0.036 * fine.yz + 0.028 * micro.yz) + 0.12 * ripples.yz;
    let slope = calmSlope + detailSlope;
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
    if (kind.floorEnd > 0.0) {
        noFloor = max(noFloor, smoothstep(0.30, 0.95, ground / kind.floorEnd));
    }
    if (kind.murk > 10.0) { // nothing shows through, so there is no shallow place either
        depth = max(depth, 6.0);
    }
    // A river stirs up the ground, so that its edges do not show
    var shownDepth = mix(min(depth, 7.0), 6.0, noFloor);
    let lakeDepth = shownDepth;
    if (isRiver) {
        shownDepth = mix(shownDepth, 0.9, mouth.near);
    } else {
        shownDepth = mix(shownDepth, mix(2.4, 0.9, mouth.near), max(0.92, mouth.near));
    }
    var bottom = textureSampleLevel(picture, pictureSampler, source / u.pictureSize, 0.0).rgb * mix(vec3f(1.0), WET_SAND, shore.wet) * (1.0 - 0.5 * feet);
    let netPixel = pixel * (1.0 + path / far);
    let netShare = smoothstep(0.08, 0.6, depth) * exp(-0.30 * depth) * free;
    if (netShare > 0.02) {
        bottom *= 1.0 + (select(0.22, 0.55, kind.surfReach > 0.0) + 0.35 * kind.dazzle) * netShare * getCaustics(place - view.xz * path, netPixel);
    }

    // The water takes away red first, and has its own color the deeper it is
    let murky = 0.42 + 0.30 * kind.dazzle;
    let further = 0.03 * min(path, 40.0);
    var clearness = vec3f(0.0);
    if (inRiver < 1.0) {
        clearness = exp(-u.kinds[0].murk * (murky * lakeDepth + further) * mix(vec3f(1.7, 0.85, 0.75), vec3f(1.10, 1.0, 0.92), u.kinds[0].grayness));
    }
    if (inRiver > 0.0) {
        let ofRiver = exp(-select(u.kinds[1].murk, kind.murk, isRiver) * (murky * shownDepth + select(0.0, further * (1.0 - mouth.near), isRiver)) * vec3f(1.38, 1.0, 0.78)) * // or shallow rivers would be teal
                      select(mouth.near, 1.0, isRiver) * // the ground of the lake gets deep there in one straight edge
                      mix(0.72, 0.30, smoothstep(12.0, 70.0, distance)); // seen from below its bed would look dry
        clearness = mix(clearness, ofRiver, inRiver);
    }
    clearness *= 1.0 - noFloor;
    let contrast = 1.0 - 0.85 * smoothstep(50.0, 250.0, u.eye.y - in.level); // from high above all waves would be noise
    var body = mix(kind.shallow, kind.deep, 1.0 - exp(-0.40 * mix(lakeDepth, shownDepth, inRiver)));
    // Gray water gets a clearer color
    let gray = dot(body, TO_BRIGHTNESS);
    let colorful = clamp(length(body - gray) / max(gray, 0.01) * 1.6, 0.0, 1.0);
    let clearer = max(gray + (body - gray) * mix(2.6, 1.0, colorful), vec3f(0.0)) * mix(vec3f(0.66, 0.84, 0.90), vec3f(1.0), colorful);
    body = mix(clearer, body, mix(kind.grayness, 1.0, inRiver)); // rivers stay as gray as their stones
    body = mix(body, 1.15 * kind.shallow, 0.35 * kind.dazzle * contrast);
    var crest = 1.12 * kind.shallow;
    if (kind.surfReach == 0.0) { // brighter than the picture can show, all waves would be lost
        let bright = body * u.light;
        let brighter = crest * u.light;
        body *= min(1.0, 0.72 / max(max(bright.r, bright.g), max(bright.b, 1e-3)));
        crest *= min(1.0, 0.95 / max(max(brighter.r, brighter.g), max(brighter.b, 1e-3)));
    }
    // Light comes through the crests, and the sides away from it are darker
    body = mix(body, crest, 0.42 * contrast * breeze * smoothstep(0.05, 0.75, height));
    body *= 1.0 + contrast * clamp((2.2 + 1.3 * kind.dazzle) * dot(slope, kind.wind) + 0.20 * height, -0.30 - 0.12 * kind.dazzle, 0.34 + 0.12 * kind.dazzle);
    var color = mix(body * u.light, bottom, clearness);

    // What it mirrors, more of it the flatter the view. Flatter waves for that, or it would be all streaks
    let normal = normalize(vec3f(-slope.x, 1.0, -slope.y));
    let grazing = 1.0 - clamp(dot(normal, view), 0.0, 1.0);
    let mirrorSlope = 0.42 * calmSlope + 0.20 * (slope - calmSlope);
    var way = reflect(-view, normalize(vec3f(-mirrorSlope.x, 1.0, -mirrorSlope.y)));
    way.y = max(way.y, mix(0.05, 0.08, inRiver)); // at the horizon the mirrored ground has gaps
    way = normalize(way);
    let sunFar = length(u.toSun.xz);
    let sunFlat = select(vec2f(1.0, 0.0), u.toSun.xz / max(sunFar, 1e-4), sunFar > 1e-4);
    let sunWarmth = smoothstep(0.06, 0.32, (u.sunLight.r - u.sunLight.b) / max(u.sunLight.r, 0.01));
    let lowSun = (1.0 - smoothstep(0.08, 0.48, u.toSun.y)) * sunWarmth * step(0.01, dot(u.sunLight, vec3f(1.0)));
    let sunFacing = pow(max(dot(normalize(way.xz + vec2f(1e-4, 0.0)), sunFlat), 0.0), 2.0);
    let sunsetGlow = u.sunLight * vec3f(1.0, 0.92, 0.78) * (0.42 * lowSun * (0.50 + 0.50 * sunFacing));
    let horizon = mix(u.fogColor, u.light * vec3f(0.80, 0.92, 1.0), 0.5) + sunsetGlow;
    let zenith = u.light * vec3f(0.36, 0.60, 0.92) + 0.24 * sunsetGlow;
    let up = abs(reflect(-view, normal).y);
    let sky = mix(mix(horizon, zenith, smoothstep(0.0, 0.7, up)), kind.shallow * u.light, kind.skyTint) * kind.skyColor;
    var mirrored = sky;
    var skyShare = 1.0; // how much of mirrored is sky (not scenery), so sunset sky glow does not tint reflected cliffs
    var copied = 0.0; // how much of it is from the picture, which has its haze already
    var shine = (0.04 + (0.82 - 0.18 * kind.dazzle) * pow(grazing, 3.0)) * smoothstep(0.0, 0.22, film);
    // There is one mirror, but a river runs downhill. Higher up than that, it would mirror its own bed
    let above = in.level - u.mirrorLevel;
    let highest = select(1.5, 0.0, u.isRiverMirrored > 0.0);
    let atMirror = mix(1.0 - step(0.5, abs(above)), 1.0 - smoothstep(3.0, 8.0, -above) - smoothstep(highest - 1.5, highest, above), inRiver);
    // The water of rivers is in neither of them. Where one runs into a lake, that would mirror its brown bed, in a line
    let onlySky = select(max(mouth.near, inRiver), mouth.near, isRiver);
    let fromMirror = select(0.0, atMirror, u.heightScale > 0.0);
    if (u.reflections > 0.0 && onlySky < 1.0 && fromMirror < 1.0 && shine > 0.05) {
        let start = vec3f(dot(u.toView[0], vec4f(place.x, in.level, place.y, 1.0)),
                          dot(u.toView[1], vec4f(place.x, in.level, place.y, 1.0)), -distance);
        let found = getMirrored(start, vec3f(dot(u.toView[0].xyz, way), dot(u.toView[1].xyz, way), dot(u.toView[2].xyz, way)));
        copied = 0.6 * found.a * smoothstep(0.05, 0.10, shine);
        mirrored = mix(sky, found.rgb, copied);
        skyShare *= 1.0 - copied;
    }
    if (fromMirror > 0.0 && onlySky < 1.0) { // one turns into the other up a river, or there would be a line across it
        let full = getFullMirrored(vec3f(place.x, u.mirrorLevel, place.y), way, distance, true);
        let fullShare = full.a * mix(0.62, 0.94, kind.mirror);
        mirrored = mix(mirrored, mix(sky, full.rgb, fullShare), fromMirror);
        skyShare = mix(skyShare, 1.0 - fullShare, fromMirror);
        copied *= 1.0 - fromMirror;
    }
    mirrored = mix(mirrored, sky, onlySky);
    skyShare = mix(skyShare, 1.0, onlySky);
    copied *= 1.0 - onlySky;
    // Subtle warm sunset sky veil on sky reflections only (not reflected cliffs or rivers)
    mirrored += sunsetGlow * (0.28 * pow(grazing, 2.0) * skyShare * (1.0 - inRiver) * (1.0 - 0.5 * kind.skyTint));
    // Gray water softens reflections slightly without turning warm sunset skies into flat beige
    mirrored = mix(mirrored, vec3f(dot(mirrored, TO_BRIGHTNESS)) * vec3f(0.95, 1.0, 1.05), 0.20 * kind.grayness);
    shine *= 1.0 - 0.12 * kind.grayness;
    color = mix(color, mirrored, shine);

    // Crisp ripple highlights on sunlit crests, and sparkling sun path
    let patches = smoothstep(-0.05, 0.45, gusts + 0.5 * long.x + 0.4 * large.x);
    let glint = smoothstep(0.60, 0.92, 0.90 * fine.x + 0.85 * micro.x + 0.30 * small.x) * patches * min(breeze, 1.2) *
                smoothstep(0.008, 0.028, ripplePixel) * min(kind.glints / 0.35, 1.0);
    color += (0.12 * u.light + 0.16 * sky) * glint * (1.0 - 0.8 * u.rain) * contrast * smoothstep(0.1, 0.5, film);
    if (kind.dazzle > 0.0) {
        let lit = smoothstep(-0.45, 0.35, height + 0.6 * gusts); // more of them on the crests
        color += kind.dazzle * getTwinkle(place + 0.3 * middle.yz, ripplePixel) * (0.25 + 0.75 * lit) * (1.0 - 0.7 * u.rain) * contrast *
                 smoothstep(0.1, 0.6, film) * mix(0.35, 1.0, smoothstep(0.008, 0.030, ripplePixel)) * u.light * vec3f(0.80, 0.95, 0.95);
    }
    color += getSunlight(slope, detailSlope + 0.35 * calmSlope, view, glint) + 0.25 * sky * max(ripples.x, 0.0);

    // One foam for all
    let seen = 1.0 - smoothstep(0.05, 0.5, ripplePixel);
    var white = 0.0;
    if (below < 1.6 && seen > 0.0) {
        // At a beach the foam of its wave takes the place of the other; on lakes keep gentle shoreline foam along banks
        white = getSeam(place, film, behind * length(view.xz), ground, select(1.0 - 0.30 * flatness, 1.0 - flatness, kind.surfReach > 0.0), ripplePixel) * seen * free;
    }
    if (shore.beach > 0.0 && film > 0.0 && ground < 1.2) {
        white = max(white, 0.92 * getSurfFoam(shore, ripplePixel) * free * seen);
    }
    if (toLeg < 1.0) { // a broken ring where they come out of it
        let grain = getDrifting(place, 0.31, vec2f(0.6, 0.8), vec2f(0.0625, -0.09375), ripplePixel).x;
        let ring = toLeg - 0.36 - 0.16 * grain - 0.10 * small.x - 0.05 * sin(1.96349541 * u.time);
        white = max(white, 0.40 * wading * exp(-ring * ring / 0.005) * smoothstep(-0.35, 0.45, grain + 0.8 * small.x) * seen);
    }
    if (landing.foam > 0.0) { // torn, or up close it would have the smooth edges of glass
        let grain = getDrifting(place + 0.1 * fine.yz, 0.17, vec2f(0.6, 0.8), vec2f(0.03125, 0.0625), ripplePixel).x;
        let torn = smoothstep(-0.05, 0.28, landing.foam - 0.45 + 0.55 * small.x + 0.75 * fine.x + 0.65 * grain);
        white = max(white, mix(0.8 * landing.foam, min(1.3 * landing.foam, 0.85) * torn, seen) * free);
    }
    if (mouth.steep > 0.0 && mouth.near > 0.0) { // where a ramp ends in the lake, its surface has a crease
        let wide = max(0.40 + 0.70 * middle.x + 0.55 * small.x, 0.0) + 0.7 * ripplePixel;
        let grain = getDrifting(place, 0.17, vec2f(0.6, 0.8), vec2f(0.03125, 0.0625), ripplePixel).x;
        let line = 1.0 - smoothstep(0.25 * wide, max(wide, 0.05), mouth.away + 0.12 * grain);
        white = max(white, 0.62 * line * smoothstep(-0.55, 0.25, middle.x + small.x + 0.5 * grain) * smoothstep(0.05, 0.12, mouth.steep) * mouth.near * free);
    }
    if (inRiver > 0.0) { // thin streaks on the current, in loose groups, and more where it falls fast. Flat, or they would look like floating stones
        var streaks = frothLumps.xz;
        if (!isRiver) {
            streaks = vec2f(getDrifting(place, 5.3, vec2f(0.96, 0.28), vec2f(0.03125, 0.0), ripplePixel).x, getStreaks(place, ripplePixel));
        }
        let group = max(smoothstep(0.14, 0.50, streaks.x), 0.6 * rapid);
        white = max(white, inRiver * group * smoothstep(0.22, 0.66, streaks.y) * (0.28 + 0.26 * rapid) * free * seen);
    }
    let foam = getBubbles(white, place, ripplePixel);
    let foamHue = mix(FOAM, FOAM * normalize(max(kind.shallow, vec3f(0.05))) * 1.45, 0.35 * colorful);
    color = mix(color, u.light * foamHue, foam);
    if (hasFroth) {
        let toBank = select(getWallDistance(place, in.level), toEdge, isRiver);
        // Around and under it the water is milky, full of air
        let air = smoothstep(0.05, 0.9, getMostFroth(frothLumps, 0.6 * max(toBank, 0.0), 0.35, rapid, pixel)) * smoothstep(-0.1, 0.2, toBank);
        color = mix(color, u.light * mix(kind.shallow, vec3f(0.80, 0.86, 0.88), 0.55), 0.42 * ownFroth * air * free * (0.8 + 0.5 * middle.x));
        // Its shadow
        color *= 1.0 - 0.38 * ownFroth * smoothstep(0.05, 0.5, getFrothAt(place + 0.16 * normalize(u.toSun.xz + vec2f(0.011, 0.007)), frothLumps, toBank, 0.25, rapid, pixel));
    }
    color = mix(color, froth.rgb, froth.w);

    color = getDistant(color, distance, mix(clearness, vec3f(copied), shine) * (1.0 - max(foam, froth.w)));
    // Soft, organic shoreline depth-fade on still lakes/pools; keep tight fade on beach surf and river banks
    let keepTight = max(shore.beach, select(0.0, 1.0, isRiver));
    let softWidth = mix(mix(0.42, 0.24, flatness), mix(0.15, 0.03, flatness), keepTight);
    let edgeNoise = (0.055 * small.x + 0.030 * fine.x) * (1.0 - keepTight);
    let amount = max(smoothstep(0.0, softWidth, film + edgeNoise), max(foam, froth.w)) * opacity;
    return Water(vec4f(color, amount), vec4f(shore.wet));
}

// Adds a way that the water of u.kinds[index] flows, for so much of it
fn addDrift(index: u32, pace: f32, way: f32, share: f32) {
    if (share > 0.01) {
        let flow = select(vec2f(0.0), getFlowOf(way, u.kinds[index]), pace > 0.0);
        drifts[driftCount] = Drift(pace * u.kinds[index].carried.x * flow, flow, share);
        kind.current += share * pace * u.kinds[index].current.x * flow;
        driftCount++;
    }
}

// A river, or a part of a lake with a current. Its bends flow another way each. A pattern that turns gradually would be
// torn apart in time, so there is one for each of some ways, and they blend into each other.
fn addFlowing(index: u32, flow: vec2f, pace: f32, share: f32) {
    if (pace <= 0.0 || dot(flow, flow) < 0.01) {
        addDrift(index, 0.0, 0.0, share);
        return;
    }
    let way = getWayOf(flow, u.kinds[index]);
    let first = floor(way);
    let next = smoothstep(0.2, 0.8, way - first); // not all of the way, as both are drawn there
    addDrift(index, pace, first, share * (1.0 - next));
    addDrift(index, pace, first + 1.0, share * next);
}

// That of the drawn kind. A lake turns into the river where that runs into it: at the line both are the same water
fn getWater(in: Point) -> Water {
    let sides = getSides(in);
    let isRiver = u.kinds[0].isRiver > 0.0;
    let ray = in.world - u.eye;
    // Behind the scenery. The coarse picture has no depth buffer
    if (getDistance(textureLoad(pictureDepth, vec2i(in.position.xy * u.toPixels), 0).r) * in.position.w < 1.0) {
        return Water(vec4f(0.0), vec4f(0.0));
    }
    var mouth = Mouth(0.0, 0.0, 0.0, vec2f(0.0), 0.0, 0.0);
    if (u.inflowCount > 0u) {
        let onLevel = in.world.xz + ray.xz * (in.world.y - in.level) / max(-ray.y, 1e-3);
        mouth = getMouth(select(onLevel, sides.seenBelow.xz, sides.seenBelow.y > in.level), in.level, sides.pixel);
    }
    kind = u.kinds[0];
    kind.current = vec2f(0.0); // from here on the speed and the way at this place
    var inRiver = 1.0;
    if (isRiver) {
        addFlowing(0u, mix(in.flow, mouth.flow, mouth.near), in.pace, 1.0);
    } else { // that flows only where the game has a current for who swims there
        inRiver = mouth.share;
        let flowing = smoothstep(0.15, 0.6, in.pace);
        addDrift(0u, 0.0, 0.0, (1.0 - inRiver) * (1.0 - flowing));
        addFlowing(0u, in.flow, 1.0, (1.0 - inRiver) * flowing);
        if (inRiver > 0.0) {
            addFlowing(1u, mouth.flow, mouth.pace, inRiver);
            kind.shallow = mix(kind.shallow, u.kinds[1].shallow, inRiver);
            kind.deep = mix(kind.deep, u.kinds[1].deep, inRiver);
            kind.skyColor = mix(kind.skyColor, u.kinds[1].skyColor, inRiver);
            kind.skyTint = mix(kind.skyTint, u.kinds[1].skyTint, inRiver);
            kind.murk = mix(kind.murk, u.kinds[1].murk, inRiver);
            kind.glints = mix(kind.glints, u.kinds[1].glints, inRiver);
            kind.foam = mix(kind.foam, u.kinds[1].foam, inRiver);
            kind.stir = mix(kind.stir, u.kinds[1].stir, inRiver);
            kind.grayness = mix(kind.grayness, u.kinds[1].grayness, inRiver);
        }
    }
    var squares = 0.0;
    for (var i = 0u; i < driftCount; i++) {
        squares += drifts[i].share * drifts[i].share;
    }
    for (var i = 0u; i < driftCount; i++) {
        drifts[i].share /= sqrt(squares);
    }
    return getWaterOf(in, sides, mouth, inRiver);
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
                smoothstep(0.0, 0.15, age) * (1.0 - smoothstep(0.4, 1.0, age)) * smoothstep(2.0, 7.0, distance) * mix(0.2, 1.0, isTall(fall));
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
