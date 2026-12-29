// See scenery_lamps.hpp.
//
// The light costs a lot for each pixel. Of a large picture, an encoder task first finds it for one pixel of each square
// of 2x2 or 3x3. The draw then takes it from those around that are on the same surface. Where there are too few, as on
// ropes and blades of grass, it finds the light of the pixel itself. Of small pictures it does so for all of them.

#include "scenery_lamps.hpp"
#include "lamp_tiles.hpp"
#include "overlay_pipeline.hpp"
#include "shadow_map.hpp"
#include "../../../include/monado/config.hpp"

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
    float tint[4];    // and how much darker it is close to a lamp, 1 for not at all
    float toWorld[3][4];
    float faceProjection[4]; // and the most light
    uint32_t squareSize;     // of the pixels that share their light, 1 for none
    uint32_t hasMarks;       // whether the alpha of the picture is where plants are
    float shine;             // of metal, 0 for none
    uint32_t hasNormals;     // of the surfaces, with marks for metal
    uint32_t tiles[TILES_X * TILES_Y][MAX_LAMPS / 32];
    struct LampUniforms {
        float position[3], radius;
        float color[3], distance0;
        float direction[3], distance1;
        float angle[3], distance2;
        float shadow; // 0 to 1
        uint32_t firstLayer;
        uint32_t characterFaces;
        float presence;
        float closeColor[4]; // Lamp::closeLight times the color, and Lamp::reach
    } lamps[MAX_LAMPS];
};
static_assert(MAX_LAMPS == 2 * 4 * 32);

struct Frame {
    gfx::ResolvedTargets scene;
    gfx::Range uniforms;
    host::NormalizedView view;
    uint32_t squareSize;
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
gfx::EncoderTaskId s_lightTask = gfx::InvalidEncoderTask;

// The smallest picture that a square of pixels shares its light in has this many pixels for each one of the square
constexpr uint32_t LEAST_SQUARES = 1280 * 720;
constexpr uint32_t MAX_SQUARE_SIZE = 3;
constexpr wgpu::TextureFormat LIGHT_FORMAT = wgpu::TextureFormat::RGBA16Float;

// Only for the render thread, until shutdown
wgpu::RenderPipeline s_pipeline;
uint64_t s_layoutKey = 0;
wgpu::RenderPipeline s_sharedPipeline; // the same for squares
uint64_t s_sharedLayoutKey = 0;
struct {
    wgpu::RenderPipeline pipeline;
    uint32_t width = 0, height = 0;
    wgpu::TextureView light;   // and how much of a lamp itself it is
    wgpu::TextureView normals; // 0 where nothing is, and whether it is a plant
    wgpu::TextureView ways;    // where most of the light comes from, as long as the light is bright
} s_squares;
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
    shadow: f32, firstLayer: u32, characterFaces: u32, presence: f32,
    closeColor: vec4f,
}
struct Uniforms {
    rect: vec4f,
    projection: vec4f,
    ambient: vec4f,
    tint: vec4f,
    toWorld: array<vec4f, 3>,
    faceProjection: vec4f,
    squareSize: u32,
    hasMarks: u32,
    shine: f32,
    hasNormals: u32,
    tiles: array<array<vec4u, 2>, 144>,
    lamps: array<Lamp, 256>,
}
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var depthTexture: texture_2d<f32>;
@group(0) @binding(2) var colorTexture: texture_2d<f32>;
@group(0) @binding(3) var faces: texture_2d_array<f32>;
@group(0) @binding(4) var squareLight: texture_2d<f32>;
@group(0) @binding(5) var squareNormals: texture_2d<f32>;
@group(0) @binding(6) var squareWays: texture_2d<f32>;
@group(0) @binding(7) var normals: texture_2d<f32>; // and what the surface is

const TILES = vec2f(16.0, 9.0);
const CLOSE_RADIUS = 14.0;
const OWN_SIZE = 1.8;   // how far a lamp itself reaches from its middle, in meters
const SURFACE_GREY = 0.65; // how much of its hue a surface loses in light without red
const PLANT_FACING = 0.85; // how much plants face a lamp: their leaves point everywhere, wherever it is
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

fn isPlant(pixel: vec2i) -> bool {
    return u.hasMarks != 0u && textureLoad(colorTexture, pixel, 0).a > 0.5;
}

// How much of the light gets to a pixel of a plant, see ml::getPlantMark
fn getPlantShare(pixel: vec2i) -> f32 {
    return clamp((textureLoad(colorTexture, pixel, 0).a - 0.55) / 0.45, 0.0, 1.0);
}

fn getNormal(center: vec3f, pixel: vec2i) -> vec3f {
    // Plants are flat and face the camera. For the shadows of the lamps they are a part of the ground
    if (isPlant(pixel)) {
        return u.toWorld[1].xyz; // up
    }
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

fn getLight(lamp: Lamp, point: vec3f, normal: vec3f, isOnPlant: bool) -> vec3f {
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
    let facing = select(max((dot(normal, direction) + WRAP) / (1.0 + WRAP), 0.0), PLANT_FACING, isOnPlant);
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

fn getTile(position: vec2f) -> array<vec4u, 2> {
    let tile = vec2u(clamp((position - u.rect.xy) / u.rect.zw * TILES, vec2f(0.0), TILES - 1.0));
    return u.tiles[tile.y * 16u + tile.x];
}

// How close a point is to a lamp, from 0 to 1. Not to where its light gets: the dark around it is what makes it stand out.
fn getCloseness(lamp: Lamp, point: vec3f) -> f32 {
    let reach = lamp.closeColor.w;
    return lamp.presence * (1.0 - smoothstep(0.35 * reach, reach, length(lamp.position - point)));
}

struct Lights {
    light: vec4f, // of all lamps, and how much of the point is a lamp itself
    closeness: f32,
    way: vec3f, // to where most of the light comes from, as long as the light is bright
}

const BRIGHTNESS = vec3f(0.3, 0.6, 0.1);

// How much of the light metal reflects. The lamps count as one here.
fn getShine(pixel: vec2i, point: vec3f, lights: Lights) -> f32 {
    let surface = textureLoad(normals, pixel, 0);
    let strength = length(lights.way);
    if (u.hasNormals == 0u || surface.a < 0.5 || surface.a > 0.8 || strength < 1e-5 || isPlant(pixel)) {
        return 0.0;
    }
    let way = lights.way / strength;
    let normal = normalize(surface.xyz * 2.0 - 1.0);
    let facing = max((dot(normal, way) + WRAP) / (1.0 + WRAP), 0.0);
    let single = clamp(strength / max(dot(lights.light.rgb, BRIGHTNESS), 1e-5), 0.0, 1.0); // less with lamps on several sides
    let between = way + normalize(-point);
    let mirrored = max(dot(between / max(length(between), 1e-4), normal), 0.0);
    return u.shine * (0.3 * pow(mirrored, 18.0) + 1.5 * pow(mirrored, 90.0)) * single * facing;
}

fn getLights(tile: array<vec4u, 2>, point: vec3f, normal: vec3f, isOnPlant: bool) -> Lights {
    var bits = tile;
    var light = vec3f(0.0);
    var own = 0.0;
    var away = 1.0;
    var way = vec3f(0.0);
    for (var word = 0u; word < 8u; word++) {
        var left = bits[word / 4u][word % 4u];
        while (left != 0u) {
            let index = word * 32u + firstTrailingBit(left);
            let one = getLight(u.lamps[index], point, normal, isOnPlant);
            light += one;
            let to = u.lamps[index].position - point;
            way += to / max(length(to), 0.001) * dot(one, BRIGHTNESS);
            own = max(own, getOwnShare(u.lamps[index], point));
            away *= 1.0 - getCloseness(u.lamps[index], point);
            left &= left - 1u;
        }
    }
    return Lights(vec4f(light, own), 1.0 - away, way);
}

// What the lamps add to the picture, and how much they take of it.
fn lightUp(pixel: vec2i, point: vec3f, normal: vec3f, lights: Lights) -> vec4f {
    let reflected = lights.light.rgb * getShine(pixel, point, lights);
    var light = lights.light.rgb;
    if (isPlant(pixel)) {
        light *= getPlantShare(pixel);
    }
    var own = lights.light.a;
    let color = textureLoad(colorTexture, pixel, 0).rgb;
    let remaining = u.ambient.w * u.tint.rgb;
    let full = color / remaining; // without the settings for darkness
    let brightest = max(full.r, max(full.g, full.b));
    own *= smoothstep(0.35, 0.7, brightest);
    // Windows and signs do not get darker: they have light of their own
    let dark = mix(1.0, u.tint.w, lights.closeness * (1.0 - smoothstep(0.55, 0.85, brightest)));
    light += u.ambient.rgb * max(1.0 / remaining - dark, vec3f(0.0)) * own;
    if (all(light <= vec3f(0.0))) {
        return vec4f(0.0, 0.0, 0.0, 1.0 - dark);
    }
    // The picture has the ambient light in it already
    let sum = u.ambient.rgb * dark + light;
    let factor = sum / u.ambient.rgb * min(u.faceProjection.w / max(sum.r, max(sum.g, sum.b)), 1.0);
    // Wood has next to no blue, and would stay dark in the light of a blue lamp: the less red the light is, the less
    // counts the hue of the surface
    let most = max(light.r, max(light.g, light.b));
    let surface = mix(color, vec3f(dot(color, vec3f(0.3, 0.6, 0.1))), SURFACE_GREY * (1.0 - light.r / max(most, 1e-6)));
    // Only what the lamps add: the shadows of the sun may be on the picture by now, and must not darken that
    return vec4f(surface * max(factor - dark, vec3f(0.0)) + reflected * (0.5 + color), 1.0 - dark);
}

@fragment fn apply(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = vec2i(position.xy);
    let tile = getTile(position.xy);
    if (all((tile[0] | tile[1]) == vec4u(0u)) || readDepth(pixel) <= 0.0) {
        return vec4f(0.0);
    }
    let point = getPosition(pixel);
    let normal = getNormal(point, pixel);
    return lightUp(pixel, point, normal, getLights(tile, point, normal, isPlant(pixel)));
}

// --- Squares that share their light ---

// The pixel that a square has its light from
fn getSquarePixel(square: vec2i) -> vec2i {
    let size = i32(u.squareSize);
    return square * size + size / 2;
}

const CLOSENESS = 0.4;

struct Square {
    @location(0) light: vec4f,
    @location(1) normal: vec4f, // and 1 for plants, plus CLOSENESS times that
    @location(2) way: vec4f,
}

@fragment fn lightSquare(@builtin(position) position: vec4f) -> Square {
    let pixel = getSquarePixel(vec2i(position.xy));
    let place = vec2f(pixel) + 0.5;
    // Those right outside the viewport count as empty
    if (any(place < u.rect.xy) || any(place > u.rect.xy + u.rect.zw) || readDepth(pixel) <= 0.0) {
        return Square(vec4f(0.0), vec4f(0.0), vec4f(0.0));
    }
    let point = getPosition(pixel);
    let normal = getNormal(point, pixel);
    let isOnPlant = isPlant(pixel);
    let lights = getLights(getTile(place), point, normal, isOnPlant);
    return Square(lights.light, vec4f(normal, select(0.0, 1.0, isOnPlant) + CLOSENESS * lights.closeness),
                  vec4f(lights.way, 0.0));
}

const LEAST_SHARE = 0.35; // of the squares around a pixel that have to be on its surface

@fragment fn applySquares(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = vec2i(position.xy);
    let tile = getTile(position.xy);
    if (all((tile[0] | tile[1]) == vec4u(0u)) || readDepth(pixel) <= 0.0) {
        return vec4f(0.0);
    }
    let point = getPosition(pixel);
    let normal = getNormal(point, pixel);
    let isOnPlant = isPlant(pixel);
    let size = i32(u.squareSize);
    let place = vec2f(pixel - size / 2) / f32(size);
    let first = floor(place);
    let share = place - first;
    let limits = vec2i(textureDimensions(squareLight)) - 1;
    // A slanted surface is a little uneven in the depth buffer, the more the further away it is
    let tolerance = 0.01 + 0.003 * -point.z;
    var sum = vec4f(0.0);
    var closeness = 0.0;
    var way = vec3f(0.0);
    var weights = 0.0;
    for (var i = 0; i < 4; i++) {
        let corner = vec2i(i & 1, i >> 1u);
        let square = clamp(vec2i(first) + corner, vec2i(0), limits);
        let near = select(1.0 - share, share, corner == vec2i(1));
        let surface = textureLoad(squareNormals, square, 0);
        if ((surface.w > 0.5) != isOnPlant) {
            continue;
        }
        let other = surface.xyz;
        let gap = getPosition(getSquarePixel(square)) - point;
        let offPlane = max(abs(dot(gap, normal)), abs(dot(gap, other)));
        let weight = near.x * near.y * smoothstep(0.85, 0.97, dot(other, normal)) *
                     (1.0 - smoothstep(tolerance, 2.0 * tolerance, offPlane));
        sum += textureLoad(squareLight, square, 0) * weight;
        way += textureLoad(squareWays, square, 0).xyz * weight;
        closeness += (surface.w - select(0.0, 1.0, isOnPlant)) / CLOSENESS * weight;
        weights += weight;
    }
    if (weights < LEAST_SHARE) {
        return lightUp(pixel, point, normal, getLights(tile, point, normal, isOnPlant));
    }
    return lightUp(pixel, point, normal, Lights(sum / weights, clamp(closeness / weights, 0.0, 1.0), way / weights));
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

// `squares` are for the draw that reads them.
wgpu::BindGroup createBindGroup(const wgpu::Device& device, const wgpu::RenderPipeline& pipeline,
                                const wgpu::Buffer& uniformBuffer, const Frame& frame, bool needsSquares, bool isApplied) {
    wgpu::TextureViewDescriptor facesView;
    facesView.dimension = wgpu::TextureViewDimension::e2DArray;
    std::array<wgpu::BindGroupEntry, 8> entries;
    size_t count = 0;
    entries[count].binding = 0;
    entries[count].buffer = uniformBuffer;
    entries[count].offset = frame.uniforms.offset;
    entries[count++].size = sizeof(Uniforms);
    const auto addTexture = [&](uint32_t binding, const wgpu::TextureView& view) {
        entries[count].binding = binding;
        entries[count++].textureView = view;
    };
    addTexture(1, frame.scene.depth);
    addTexture(2, frame.scene.color);
    addTexture(3, getFaces(device).CreateView(&facesView));
    if (needsSquares) {
        addTexture(4, s_squares.light);
        addTexture(5, s_squares.normals);
        addTexture(6, s_squares.ways);
    }
    if (isApplied) {
        // Something has to be there, even if the shader does not look at it
        addTexture(7, frame.scene.normal != nullptr ? frame.scene.normal : frame.scene.color);
    }
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = pipeline.GetBindGroupLayout(0);
    descriptor.entryCount = count;
    descriptor.entries = entries.data();
    return device.CreateBindGroup(&descriptor);
}

void createSquarePipeline(const wgpu::Device& device) {
    const wgpu::ShaderModule shader = host::createShader(device, kShader);
    std::array<wgpu::ColorTargetState, 3> targets;
    targets[0].format = LIGHT_FORMAT;
    targets[1].format = LIGHT_FORMAT;
    targets[2].format = LIGHT_FORMAT;
    wgpu::FragmentState fragment;
    fragment.module = shader;
    fragment.entryPoint = "lightSquare";
    fragment.targetCount = targets.size();
    fragment.targets = targets.data();
    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.label = "Light of the scenery lamps";
    descriptor.vertex.module = shader;
    descriptor.vertex.entryPoint = "vs";
    descriptor.fragment = &fragment;
    s_squares.pipeline = device.CreateRenderPipeline(&descriptor);
}

void lightSquares(const gfx::EncoderTaskContext& context, const wgpu::CommandEncoder& encoder, const void* payload,
                  size_t, void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    if (s_squares.pipeline == nullptr) {
        createSquarePipeline(context.device);
    }
    const uint32_t width = (frame.scene.width + frame.squareSize - 1) / frame.squareSize;
    const uint32_t height = (frame.scene.height + frame.squareSize - 1) / frame.squareSize;
    if (s_squares.width != width || s_squares.height != height) {
        wgpu::TextureDescriptor texture;
        texture.label = "Light of the scenery lamps";
        texture.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        texture.size = {width, height, 1};
        texture.format = LIGHT_FORMAT;
        s_squares.light = context.device.CreateTexture(&texture).CreateView();
        s_squares.normals = context.device.CreateTexture(&texture).CreateView();
        s_squares.ways = context.device.CreateTexture(&texture).CreateView();
        s_squares.width = width;
        s_squares.height = height;
    }
    std::array<wgpu::RenderPassColorAttachment, 3> attachments;
    attachments[0].view = s_squares.light;
    attachments[1].view = s_squares.normals;
    attachments[2].view = s_squares.ways;
    for (wgpu::RenderPassColorAttachment& attachment : attachments) {
        attachment.loadOp = wgpu::LoadOp::Clear;
        attachment.storeOp = wgpu::StoreOp::Store;
    }
    wgpu::RenderPassDescriptor descriptor;
    descriptor.label = "Light of the scenery lamps";
    descriptor.timestampWrites = gfx::time_pass("Light of the scenery lamps");
    descriptor.colorAttachmentCount = attachments.size();
    descriptor.colorAttachments = attachments.data();
    const wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
    pass.SetPipeline(s_squares.pipeline);
    pass.SetBindGroup(0, createBindGroup(context.device, s_squares.pipeline, context.uniformBuffer, frame, false, false));
    pass.Draw(3);
    pass.End();
}

void drawLamps(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void* payload, size_t,
               void*) {
    const Frame& frame = s_frames[*static_cast<const uint32_t*>(payload)];
    if (!host::setOverlayArea(context, pass, frame.view)) {
        return;
    }
    const bool isShared = frame.squareSize > 1;
    wgpu::RenderPipeline& pipeline = isShared ? s_sharedPipeline : s_pipeline;
    uint64_t& layoutKey = isShared ? s_sharedLayoutKey : s_layoutKey;
    if (pipeline == nullptr || layoutKey != context.layout.key) {
        pipeline = host::createOverlayPipeline(context, "Scenery lamps", kShader, isShared ? "applySquares" : "apply");
        layoutKey = context.layout.key;
    }
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, createBindGroup(context.device, pipeline, context.uniformBuffer, frame, isShared, true));
    pass.Draw(3);
}

uint32_t getSquareSize(uint32_t width, uint32_t height) {
    uint32_t size = 1;
    while (size < MAX_SQUARE_SIZE && uint64_t{width} * height >= uint64_t{LEAST_SQUARES} * (size + 1) * (size + 1)) {
        size++;
    }
    return size;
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
    gfx::EncoderTaskDescriptor light;
    light.label = "Light of the scenery lamps";
    light.callback = &lightSquares;
    light.beforePass = true; // it only needs the copy of the picture and the shadow maps
    s_lightTask = gfx::register_encoder_task_type(light);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    gfx::unregister_encoder_task_type(s_copyTask);
    gfx::unregister_encoder_task_type(s_lightTask);
    s_frames = {};
    s_copies = {};
    s_pipeline = nullptr;
    s_sharedPipeline = nullptr;
    s_squares = {};
    s_faces = nullptr;
}

void draw(const host::NormalizedView& picture, const gfx::ResolvedTargets& scene, const LampView& view,
          bool hasMarks) {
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
    std::copy(std::begin(view.tint), std::end(view.tint), uniforms.tint);
    uniforms.tint[3] = std::clamp(view.atLamps / uniforms.ambient[3], 0.0f, 1.0f);
    for (int row = 0; row < 3; row++) {
        std::copy(std::begin(view.toWorld[row]), std::end(view.toWorld[row]), uniforms.toWorld[row]);
    }
    std::copy(std::begin(view.faceProjection), std::end(view.faceProjection), uniforms.faceProjection);
    uniforms.faceProjection[3] = BRIGHTEST;
    uniforms.squareSize = getSquareSize(scene.width, scene.height);
    uniforms.hasMarks = hasMarks;
    uniforms.shine = 0.0084f * static_cast<float>(config::getMetalShine());
    uniforms.hasNormals = scene.normal != nullptr;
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
        to.closeColor[3] = std::max(lamp.reach, 0.01f);
        to.presence = lamp.presence * tiled.lamps[i].brightness;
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
    frame.squareSize = uniforms.squareSize;
    frame.uniforms = gfx::push_uniform(reinterpret_cast<const uint8_t*>(&uniforms), sizeof(uniforms));
    if (frame.uniforms.size == 0 ||
        (frame.squareSize > 1 && !gfx::push_encoder_task(s_lightTask, &index, sizeof(index)))) {
        return;
    }
    gfx::push_custom_draw(s_drawType, &index, sizeof(index));
}

bool beginShadow() { return host::beginShadowMap("Shadow map: lamps", LAMP_FACE_SIZE); }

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
