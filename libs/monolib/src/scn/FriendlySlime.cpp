#include "monado/friendly_slime.hpp"
#include "monado/arachnophobia.hpp"
#include "monado/timings.hpp"

#include "monolib/work/PicturePair.hpp"
#include "SlimeMotion.hpp"

#include <nw4r/g3d/g3d_init.h>
#include <nw4r/g3d/g3d_light.h>
#include <nw4r/g3d/g3d_state.h>
#include <nw4r/g3d/res/g3d_resmat.h>
#include <nw4r/g3d/res/g3d_resnode.h>
#include <revolution/GX.h>
#include <revolution/MTX.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace monado {
namespace friendly_slime {

namespace {

using nw4r::math::MTX34;

constexpr float PI = 3.14159265f;

using Color = Vec3; // red, green and blue from 0 to 1

struct Look {
    Color top, middle, bottom;
    Color belly;
    Color feet;
    enum Hat { DROP, LEAVES, CROWN } hat;
};

// Muted like the creatures and the clothes of the game, which are painted with more gray and brown than one thinks.
// The feet are of leather and moss, but always lighter or darker than the body, so that every step can be seen.
Look getLook(const char* name) {
    static constexpr Look ARACHNOS[] = {
        {{0.52f, 0.65f, 0.68f}, {0.31f, 0.47f, 0.54f}, {0.19f, 0.30f, 0.40f}, {0.78f, 0.76f, 0.64f}, {0.65f, 0.50f, 0.34f}, Look::DROP},
        {{0.68f, 0.62f, 0.75f}, {0.47f, 0.41f, 0.59f}, {0.30f, 0.25f, 0.42f}, {0.78f, 0.73f, 0.68f}, {0.66f, 0.54f, 0.37f}, Look::DROP},
        {{0.55f, 0.72f, 0.64f}, {0.29f, 0.52f, 0.48f}, {0.16f, 0.34f, 0.36f}, {0.78f, 0.77f, 0.62f}, {0.66f, 0.46f, 0.32f}, Look::DROP},
        {{0.80f, 0.64f, 0.64f}, {0.65f, 0.42f, 0.46f}, {0.43f, 0.26f, 0.33f}, {0.84f, 0.76f, 0.67f}, {0.37f, 0.30f, 0.38f}, Look::DROP},
    };
    static constexpr Look ANTOLS[] = {
        {{0.89f, 0.77f, 0.49f}, {0.82f, 0.63f, 0.32f}, {0.62f, 0.44f, 0.23f}, {0.93f, 0.86f, 0.66f}, {0.48f, 0.32f, 0.21f}, Look::LEAVES},
        {{0.91f, 0.70f, 0.55f}, {0.82f, 0.48f, 0.35f}, {0.60f, 0.33f, 0.25f}, {0.94f, 0.83f, 0.67f}, {0.86f, 0.71f, 0.42f}, Look::LEAVES},
        {{0.82f, 0.81f, 0.50f}, {0.68f, 0.67f, 0.33f}, {0.48f, 0.49f, 0.23f}, {0.91f, 0.87f, 0.66f}, {0.52f, 0.36f, 0.23f}, Look::LEAVES},
    };
    static constexpr Look QUEEN = {{0.76f, 0.63f, 0.76f}, {0.57f, 0.40f, 0.58f}, {0.37f, 0.24f, 0.41f},
                                   {0.85f, 0.77f, 0.73f}, {0.34f, 0.26f, 0.40f}, Look::CROWN};
    static constexpr Look KING = {{0.64f, 0.77f, 0.60f}, {0.42f, 0.57f, 0.42f}, {0.25f, 0.39f, 0.30f},
                                  {0.84f, 0.82f, 0.65f}, {0.68f, 0.44f, 0.31f}, Look::CROWN};
    const arachnophobia::TargetInfo info = arachnophobia::classifyTarget(name);
    switch (info.kind) {
    case arachnophobia::TargetKind::Arachno: return ARACHNOS[info.variant % 4];
    case arachnophobia::TargetKind::Antol: return ANTOLS[info.variant % 3];
    case arachnophobia::TargetKind::ArachnoQueen: return QUEEN;
    case arachnophobia::TargetKind::AntolKing: return KING;
    case arachnophobia::TargetKind::None: break;
    }
    return ARACHNOS[0];
}

// ----- What moves -----

// The matrix of the model in the last two updates: unlike its bones it is not moved on for a picture between two of them.
struct Root {
    MTX34 last, current;
    u32 update = 0;
};

struct Slime {
    SlimeMotion motion;
    Root root;
};
std::unordered_map<const void*, Slime> s_slimes;

Vec3 getColumn(const MTX34& m, int column) { return {m.m[0][column], m.m[1][column], m.m[2][column]}; }

Place toPlace(const MTX34& m) {
    Place place;
    place.origin = getColumn(m, 3);
    place.scale = std::max(length(getColumn(m, 1)), 0.01f);
    place.axes.y = normalize(getColumn(m, 1), {0.0f, 1.0f, 0.0f});
    place.axes.x = normalize(cross(place.axes.y, getColumn(m, 2)), {1.0f, 0.0f, 0.0f});
    place.axes.z = cross(place.axes.x, place.axes.y);
    return place;
}

Place getPlace(Root& root, const MTX34& world) {
    using namespace ml::picture_pair;
    if (root.update != gUpdateCount) {
        root.last = root.update + 1 == gUpdateCount ? root.current : world;
        root.current = world;
        root.update = gUpdateCount;
    }
    Place place = toPlace(root.current);
    const Place last = toPlace(root.last);
    const Vec3 step = place.origin - last.origin;
    if (gShift != 0.0f && length(step) < 0.75f * place.scale) {
        place.origin += step * gShift;
        const Vec3 ahead = place.axes.z + (place.axes.z - last.axes.z) * gShift;
        place.axes.x = normalize(cross(place.axes.y, ahead), place.axes.x);
        place.axes.z = cross(place.axes.x, place.axes.y);
    }
    return place;
}

struct Bone {
    Vec3 place;     // in the space of the model
    Vec3 restPlace;
    Axes turn;      // from how it is at rest
};

bool findBone(Bone& bone, const nw4r::g3d::ResMdl& mdl, const char* name, const Place& model, const MTX34* bones, u32 count) {
    const nw4r::g3d::ResNode node = mdl.GetResNode(name);
    if (!node.IsValid() || node.GetMtxID() >= count) {
        return false;
    }
    const MTX34 rest = node.ptr()->modelMtx;
    const MTX34& now = bones[node.GetMtxID()];
    bone.restPlace = getColumn(rest, 3);
    bone.place = model.fromWorld(getColumn(now, 3));
    Vec3 turn[3];
    for (int i = 0; i < 3; i++) {
        const Vec3 to = model.axes.rotateBack(normalize(getColumn(now, i), {}));
        const Vec3 from = normalize(getColumn(rest, i), {});
        turn[0] += to * from.x;
        turn[1] += to * from.y;
        turn[2] += to * from.z;
    }
    bone.turn = {normalize(turn[0], {1.0f, 0.0f, 0.0f}), normalize(turn[1], {0.0f, 1.0f, 0.0f}),
                 normalize(turn[2], {0.0f, 0.0f, 1.0f})};
    return true;
}

Pose getPose(const nw4r::g3d::ResMdl& mdl, Place model, const MTX34* bones, u32 count) {
    Pose pose;
    Bone torso, hands[2];
    const bool hasTorso = findBone(torso, mdl, "JUsp", model, bones, count);
    const bool hasHands = findBone(hands[0], mdl, "JUhd_L", model, bones, count) &&
                          findBone(hands[1], mdl, "JUhd_R", model, bones, count);
    // How large it is, from how far its front legs reach
    const float rigSize = hasHands ? std::clamp(std::fabs(hands[0].restPlace.x) / 0.48f, 0.5f, 8.0f) : 1.0f;
    // Queens and Kings are long, not tall: a slime as wide as they are would hide the fight behind it.
    const float size = rigSize > 1.0f ? std::pow(rigSize, 0.82f) : rigSize;
    pose.place = model;
    pose.place.scale *= size;
    if (hasTorso) {
        pose.torso = (torso.place - torso.restPlace) * (1.0f / size);
        pose.torsoTurn = torso.turn;
        for (int i = 0; i < 2 && hasHands; i++) {
            pose.hands[i] = (hands[i].place - torso.place) * (1.0f / size);
        }
    }
    return pose;
}

// ----- How it is drawn -----

struct Vertex {
    Vec3 place;
    Vec3 normal;
    Color color;       // that the light shines on
    Color shine;       // added to it
    float alpha = 1.0f;
    float skin[2] = {0.0f, 0.0f}; // where in the texture of the skin
};

// The brush strokes in its skin: one texture for all, made here, as everything in the game is painted and nothing smooth.
// Only soft clouds and strokes along the body, no spots or stripes, which would look like an insect again.
class Skin {
public:
    static constexpr float MEAN = 0.84f; // how bright it is on average

    static void load() {
        static Skin s_skin;
        GXLoadTexObj(&s_skin.mObject, GX_TEXMAP0);
    }

private:
    static constexpr int SIZE = 256, LEVELS = 6;

    Skin() {
        std::vector<float> picture(SIZE * SIZE);
        for (int y = 0; y < SIZE; y++) {
            for (int x = 0; x < SIZE; x++) {
                const float u = static_cast<float>(x) / SIZE, v = static_cast<float>(y) / SIZE;
                // The strokes are not quite straight
                const float shifted = u + 0.03f * (getNoise(u, v, 5, 6, 1) - 0.5f);
                const float clouds = 0.6f * getNoise(u, v, 5, 4, 2) + 0.4f * getNoise(u, v, 11, 9, 3);
                const float strokes = 0.6f * getNoise(shifted, v, 26, 13, 4) + 0.4f * getNoise(shifted, v, 52, 24, 5);
                const float grain = getNoise(u, v, 110, 90, 6);
                // Not at the ends, where it runs together in one point
                const float share = smoothstep(0.0f, 0.3f, v) * smoothstep(1.0f, 0.8f, v);
                const float sum = (0.58f * clouds + 0.27f * strokes + 0.15f * grain - 0.5f) * share;
                picture[static_cast<size_t>(y * SIZE + x)] = std::clamp(MEAN + 0.62f * sum, 0.0f, 1.0f);
            }
        }
        u8* to = mTexels;
        for (int size = SIZE; size > SIZE >> LEVELS; size /= 2) {
            // GX_TF_I8 has blocks of 8 x 4 texels
            for (int block = 0; block < size * size / 32; block++) {
                const int left = block % (size / 8) * 8, top = block / (size / 8) * 4;
                for (int i = 0; i < 32; i++) {
                    const float value = picture[static_cast<size_t>((top + i / 8) * size + left + i % 8)];
                    *to++ = static_cast<u8>(value * 255.0f + 0.5f);
                }
            }
            for (int y = 0; y < size / 2; y++) {
                for (int x = 0; x < size / 2; x++) {
                    const float* from = &picture[static_cast<size_t>(2 * y * size + 2 * x)];
                    picture[static_cast<size_t>(y * (size / 2) + x)] = 0.25f * (from[0] + from[1] + from[size] + from[size + 1]);
                }
            }
        }
        GXInitTexObj(&mObject, mTexels, SIZE, SIZE, GX_TF_I8, GX_REPEAT, GX_REPEAT, GX_TRUE);
        GXInitTexObjLOD(&mObject, GX_LIN_MIP_LIN, GX_LINEAR, 0.0f, static_cast<f32>(LEVELS - 1), 0.0f, GX_FALSE, GX_FALSE,
                        GX_ANISO_1);
    }

    // Smooth noise from 0 to 1 that repeats, with so many cells across and down.
    static float getNoise(float u, float v, int across, int down, u32 seed) {
        const float x = (u - std::floor(u)) * static_cast<float>(across), y = v * static_cast<float>(down);
        const int left = static_cast<int>(x), top = static_cast<int>(y);
        const auto at = [&](int column, int row) {
            u32 hash = static_cast<u32>(column % across) * 374761393u + static_cast<u32>(row % down) * 668265263u + seed * 2246822519u;
            hash = (hash ^ (hash >> 13)) * 1274126177u;
            return static_cast<float>((hash ^ (hash >> 16)) & 0xFFFFu) / 65535.0f;
        };
        const float right = smoothstep(0.0f, 1.0f, x - static_cast<float>(left));
        const float below = smoothstep(0.0f, 1.0f, y - static_cast<float>(top));
        const float upper = at(left, top) + (at(left + 1, top) - at(left, top)) * right;
        const float lower = at(left, top + 1) + (at(left + 1, top + 1) - at(left, top + 1)) * right;
        return upper + (lower - upper) * below;
    }

    GXTexObj mObject;
    alignas(32) u8 mTexels[SIZE * SIZE * 4 / 3 + 32]; // of all levels
};

// The light and the camera in the space of the model, for what GX does not do.
struct Shading {
    Vec3 eye;
    Vec3 toLight;
    Color light;   // the brightest
    Color ambient; // everything else
    float brightness; // of its colors, in this light
    float opacity;
};

// A little brighter than the textures around it in a cave, so that it is found. In the sun the same colors would glow.
float getBrightness(const Surroundings& around) {
    float level = 0.0f;
    for (int i = 0; i < 3; i++) {
        level += (around.ambient[i] + around.light[i]) * (4.0f / 3.0f);
    }
    constexpr float FULL = 1.1f;
    return 1.35f * std::pow(FULL / std::max(level, FULL), 0.95f);
}

Color multiply(const Color& a, const Color& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

u8 toByte(float v) { return static_cast<u8>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

class Painter {
public:
    explicit Painter(const Shading& shading) : mShading(shading) {}

    // Light that comes through it, light from behind around the edges, and a dull reflection of the brightest light.
    Color getShine(const Vec3& place, const Vec3& normal, const Color& color, float gloss) const {
        const Vec3 toEye = normalize(mShading.eye - place, {0.0f, 0.0f, 1.0f});
        const float facing = std::max(dot(normal, toEye), 0.0f);
        const float edge = std::pow(1.0f - facing, 2.5f) * (0.55f + 0.45f * normal.y);
        const Color all = mShading.light + mShading.ambient;
        const Vec3 half = normalize(toEye + mShading.toLight, toEye);
        const float mirrored = std::max(dot(normal, half), 0.0f);
        // Wide and weak, as on skin. A small bright spot makes it a toy of plastic
        const float spot = 0.08f * std::pow(mirrored, 9.0f);
        const Color rim = multiply(mix(color, {1.0f, 1.0f, 1.0f}, 0.25f), all) * (0.35f * std::max(edge, 0.0f));
        // Without it the side away from the sun is only gray
        const Color through = multiply(mix(multiply(color, color), color, 0.35f), mix(mShading.light, mShading.ambient, 0.5f)) *
                              (0.16f * mShading.brightness);
        const float strength = std::min(0.35f + 0.52f * mShading.brightness, 1.0f); // weaker in the sun, or it glows
        return through + (rim + multiply(mShading.light, mix(color, {1.0f, 0.97f, 0.88f}, 0.5f)) * spot) * (gloss * strength);
    }

    // The sky is a little cooler than the ground is warm: tints of a few percent, as the lights of the game do the rest.
    static Color getTint(const Vec3& normal) {
        return mix({1.05f, 0.99f, 0.93f}, {0.98f, 1.00f, 1.04f}, smoothstep(-0.8f, 0.8f, normal.y));
    }

    void emit(const Vertex& v) const {
        GXPosition3f32(v.place.x, v.place.y, v.place.z);
        GXNormal3f32(v.normal.x, v.normal.y, v.normal.z);
        // The TEV doubles it again: light can be brighter than white
        const Color color = v.color * (0.5f / Skin::MEAN * mShading.brightness);
        GXColor4u8(toByte(color.x), toByte(color.y), toByte(color.z), toByte(v.alpha * mShading.opacity));
        GXColor4u8(toByte(v.shine.x), toByte(v.shine.y), toByte(v.shine.z), 255);
        GXTexCoord2f32(v.skin[0], v.skin[1]);
    }

    // `get(row, column)` gives the places. The columns run around once, so the last is the first again.
    // At a closed end all columns meet in a point. An open one is inside of something else.
    template <typename Place, typename Paint>
    void drawTube(int rows, int columns, float gloss, const Place& get, const Paint& paint, bool isClosed = true) {
        const int width = columns + 1;
        mVertices.resize(static_cast<size_t>((rows + 1) * width));
        const auto at = [&](int row, int column) -> Vertex& { return mVertices[static_cast<size_t>(row * width + column)]; };
        for (int row = 0; row <= rows; row++) {
            for (int column = 0; column < columns; column++) {
                at(row, column).place = get(row, column);
            }
            at(row, columns).place = at(row, 0).place;
        }
        const Vec3 first = at(0, 0).place, last = at(rows, 0).place;
        const Vec3 along = normalize(first - last, {0.0f, 1.0f, 0.0f});
        for (int row = 0; row <= rows; row++) {
            for (int column = 0; column <= columns; column++) {
                Vertex& v = at(row, column);
                const Vec3 down = at(std::min(row + 1, rows), column).place - at(std::max(row - 1, 0), column).place;
                const Vec3 around = at(row, (column + 1) % columns).place - at(row, (column + columns - 1) % columns).place;
                const Vec3 fallback = row <= rows / 2 ? along : along * -1.0f;
                v.normal = isClosed && (row == 0 || row == rows) ? fallback : normalize(cross(down, around), fallback);
                v.color = multiply(paint(row, column, v), getTint(v.normal));
                v.skin[0] = SKIN_AROUND * static_cast<float>(column) / static_cast<float>(columns);
                v.skin[1] = static_cast<float>(row) / static_cast<float>(rows);
                v.shine = getShine(v.place, v.normal, v.color, gloss);
            }
        }
        for (int row = 0; row < rows; row++) {
            GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, static_cast<u16>(2 * width));
            for (int column = 0; column <= columns; column++) {
                emit(at(row + 1, column));
                emit(at(row, column));
            }
            GXEnd();
        }
    }

    const Shading& getShading() const { return mShading; }

    static constexpr float SKIN_AROUND = 2.0f; // how often the texture of the skin repeats around something

private:
    const Shading& mShading;
    std::vector<Vertex> mVertices;
};

// The body, in the space of the model. Its surface is found by two angles: from the top down, and from the front
// around to its left.
class Body {
public:
    Body(const SlimeMotion& motion, const Look& look) : mMotion(motion), mLook(look) {
        mWide = 1.0f / std::sqrt(motion.stretch);
    }

    Vec3 getPlace(float down, float around) const {
        const float up = std::cos(down);
        float out = std::sin(down);
        Vec3 p;
        // Heavy at the bottom, with a drop that points up
        const float drop = mLook.hat == Look::DROP ? 0.25f : mLook.hat == Look::LEAVES ? 0.05f : 0.0f;
        const float isTop = up > 0.0f ? 1.0f : 0.0f;
        const float width = up > 0.0f ? out * (1.0f - 0.07f * up) : out * (1.0f - 0.05f * up);
        p.y = up * (up > 0.0f ? BODY_HEIGHT : 0.84f * BODY_HEIGHT) + drop * std::exp(-out * out / 0.055f) * isTop;
        p.x = BODY_WIDTH * width * std::sin(around);
        p.z = BODY_WIDTH * width * std::cos(around) * 0.97f;
        // The higher, the more it bends
        const float bend = std::max((p.y - 0.12f) / 0.5f, 0.0f);
        const float bent = bend * bend;
        p.x = p.x * mWide + mMotion.tip.x * bent;
        p.z = p.z * mWide + mMotion.tip.z * bent - 0.07f * drop * 4.0f * bent;
        p.y *= mMotion.stretch;
        // A lunge pulls its front along
        p.z *= 1.0f + mMotion.lunge * (p.z > 0.0f ? 1.5f : 0.7f);
        return toModel(p);
    }

    // Where in the texture of the skin that is, as drawTube() has it.
    static float getSkinDown(float down) { return (std::sqrt(0.5184f + 1.12f * down / PI) - 0.72f) / 0.56f; }

    Vec3 toModel(const Vec3& p) const { return mMotion.body + mMotion.bodyTurn.rotate(p); }

    Vec3 getNormal(float down, float around) const {
        constexpr float STEP = 0.02f;
        const Vec3 a = getPlace(down + STEP, around) - getPlace(down - STEP, around);
        const Vec3 b = getPlace(down, around + STEP) - getPlace(down, around - STEP);
        return normalize(cross(a, b), mMotion.bodyTurn.y);
    }

    void draw(Painter& painter, int rows, int columns) const {
        painter.drawTube(
            rows, columns, 1.0f,
            [&](int row, int column) {
                // More of them at the drop
                const float t = static_cast<float>(row) / static_cast<float>(rows);
                return getPlace(PI * (0.72f * t + 0.28f * t * t), 2.0f * PI * static_cast<float>(column) / static_cast<float>(columns));
            },
            [&](int, int, const Vertex& v) {
                const Vec3 p = mMotion.bodyTurn.rotateBack(v.place - mMotion.body);
                const float height = p.y / (BODY_HEIGHT * mMotion.stretch);
                Color color = mix(mLook.bottom, mLook.middle, smoothstep(-0.95f, 0.05f, height));
                color = mix(color, mLook.top, smoothstep(0.0f, 1.35f, height));
                // A light belly, without an edge
                const float beside = p.x / (0.80f * BODY_WIDTH), below = (height + 0.60f) / 0.85f;
                const float isBelly = smoothstep(1.0f, 0.15f, std::sqrt(beside * beside + below * below)) * smoothstep(0.0f, 0.5f, p.z / BODY_WIDTH);
                color = mix(color, mLook.belly, 0.8f * isBelly);
                // Little light gets below it
                return color * (1.0f - 0.3f * smoothstep(-0.40f, -1.0f, height));
            });
    }

private:
    const SlimeMotion& mMotion;
    const Look& mLook;
    float mWide;
};

// A ball or an egg.
template <typename Paint>
void drawBall(Painter& painter, const Vec3& middle, const Axes& axes, const Vec3& size, float gloss, int rows, int columns,
              const Paint& paint, float flatBelow = -1.0f) {
    painter.drawTube(
        rows, columns, gloss,
        [&](int row, int column) {
            const float down = PI * static_cast<float>(row) / static_cast<float>(rows);
            const float around = 2.0f * PI * static_cast<float>(column) / static_cast<float>(columns);
            const float up = std::max(std::cos(down), flatBelow);
            return middle + axes.rotate({size.x * std::sin(down) * std::sin(around), size.y * up,
                                         size.z * std::sin(down) * std::cos(around)});
        },
        paint);
}

// From one place to another, with a bulge in the middle.
template <typename Paint>
void drawLimb(Painter& painter, const Vec3& from, const Vec3& to, float fromWidth, float toWidth, float bulge,
              const Paint& paint) {
    const Vec3 along = normalize(to - from, {0.0f, -1.0f, 0.0f});
    const Vec3 side = normalize(cross(along, {0.0f, 0.0f, 1.0f}), {1.0f, 0.0f, 0.0f});
    const Vec3 front = cross(side, along);
    constexpr int ROWS = 7, COLUMNS = 14;
    painter.drawTube(
        ROWS, COLUMNS, 0.6f,
        [&](int row, int column) {
            const float t = static_cast<float>(row) / static_cast<float>(ROWS);
            const float around = 2.0f * PI * static_cast<float>(column) / static_cast<float>(COLUMNS);
            const float width = fromWidth + (toWidth - fromWidth) * t + bulge * std::sin(PI * t);
            return mix(from, to, t) + (side * std::sin(around) - front * std::cos(around)) * -width;
        },
        paint, false);
}

void drawFeet(Painter& painter, const Body& body, const SlimeMotion& motion, const Look& look) {
    for (int i = 0; i < 2; i++) {
        const Foot& foot = motion.feet[i];
        const float side = i == 0 ? 1.0f : -1.0f;
        // Its toes point outwards a little
        const Vec3 outwards{0.24f * side, 0.0f, 0.0f};
        Axes axes;
        const float isHanging = std::max(motion.airborne, motion.knockedOut);
        const Vec3 up = normalize(mix({0.0f, 1.0f, 0.0f}, motion.bodyTurn.y, isHanging), {0.0f, 1.0f, 0.0f});
        const Vec3 ahead = normalize(mix(foot.ahead, motion.bodyTurn.z, isHanging) + outwards, {0.0f, 0.0f, 1.0f});
        axes.x = normalize(cross(up, ahead), {1.0f, 0.0f, 0.0f});
        axes.z = cross(axes.x, up);
        axes.y = up;
        const float c = std::cos(foot.pitch), s = std::sin(foot.pitch);
        const Vec3 flat = axes.z;
        axes.z = flat * c + up * s;
        axes.y = up * c - flat * s;
        const float flatness = 0.22f * foot.squash;
        const Vec3 size{0.135f * (1.0f + 0.5f * flatness), 0.105f * (1.0f - flatness), 0.185f * (1.0f + 0.4f * flatness)};
        const Vec3 middle = foot.place + axes.y * (SOLE * (1.0f - flatness)) + axes.z * 0.035f;
        const Color sole = look.feet * 0.60f;
        drawBall(
            painter, middle, axes, size, 0.5f, 14, 20,
            [&](int, int, const Vertex& v) {
                const float height = axes.rotateBack(v.place - middle).y / size.y;
                return mix(sole, look.feet, smoothstep(-0.65f, 0.05f, height)) * (1.0f - 0.18f * smoothstep(0.55f, 1.0f, height));
            },
            -0.7f);

        // The leg goes into the shoe, and at the top into the body
        const Vec3 ankle = foot.place + axes.y * 0.085f - axes.z * 0.015f;
        const Vec3 hip = body.toModel({0.165f * side, -0.21f * motion.stretch, 0.0f});
        drawLimb(painter, hip, ankle, 0.115f, 0.080f, 0.012f, [&](int row, int, const Vertex&) {
            // Darker where the body keeps the light away, and where it goes into the foot
            const float t = static_cast<float>(row) / 7.0f;
            return mix(look.bottom * 0.70f, mix(look.bottom, look.middle, 0.75f), smoothstep(0.0f, 0.8f, t)) *
                   (1.0f - 0.25f * smoothstep(0.75f, 1.0f, t));
        });
    }
}

void drawHands(Painter& painter, const Body& body, const SlimeMotion& motion, const Look& look) {
    for (int i = 0; i < 2; i++) {
        const float side = i == 0 ? 1.0f : -1.0f;
        const Vec3 shoulder = body.toModel({0.36f * side, -0.03f, 0.10f});
        const Vec3 hand = body.toModel(Vec3{0.50f * side, -0.10f, 0.17f} + motion.hands[i]);
        drawLimb(painter, shoulder, hand, 0.095f, 0.085f, 0.0f, [&](int row, int, const Vertex&) {
            return mix(look.bottom, look.middle, smoothstep(0.1f, 0.8f, static_cast<float>(row) / 7.0f));
        });
        const Vec3 size{0.115f, 0.108f, 0.115f};
        drawBall(painter, hand, motion.bodyTurn, size, 0.6f, 10, 16, [&](int, int, const Vertex& v) {
            return mix(mix(look.bottom, look.middle, 0.6f), look.top, smoothstep(-1.0f, 1.2f, v.normal.y));
        });
    }
}

// What is painted on its face: x is to its left, y is up, and both are lengths on the surface.
class Face {
public:
    Face(const Painter& painter, const Body& body, float distance)
        // Farther off the surface where the depth buffer can not tell them apart
        : mPainter(painter), mBody(body), mLift(0.004f + 0.0006f * distance) {}

    Vertex getVertex(const Vec3& p, float lift) const {
        const float down = 0.5f * PI - p.y / (0.92f * BODY_HEIGHT);
        const float around = p.x / (BODY_WIDTH * std::max(std::sin(down), 0.4f));
        Vertex v;
        v.normal = mBody.getNormal(down, around);
        v.place = mBody.getPlace(down, around) + v.normal * (mLift * lift + p.z);
        v.skin[0] = Painter::SKIN_AROUND * around / (2.0f * PI);
        v.skin[1] = Body::getSkinDown(std::max(down, 0.0f));
        return v;
    }

    // Around the middle, whose color can be another one. `bulge` is how far that stands out.
    template <typename Outline>
    void drawDisc(const Vec3& middle, const Outline& outline, const Color& inside, const Color& edge, float insideAlpha,
                  float edgeAlpha, float lift, float glow = 0.0f, float bulge = 0.0f) const {
        constexpr int RINGS = 3, SIDES = 22;
        const auto emit = [&](int ring, int side) {
            const float share = static_cast<float>(ring) / static_cast<float>(RINGS);
            const float angle = 2.0f * PI * static_cast<float>(side % SIDES) / static_cast<float>(SIDES);
            Vec3 p = middle + outline(std::sin(angle), std::cos(angle)) * share;
            p.z += bulge * (1.0f - share * share);
            Vertex v = getVertex(p, lift);
            v.color = mix(inside, edge, share);
            v.alpha = insideAlpha + (edgeAlpha - insideAlpha) * smoothstep(0.0f, 1.0f, share);
            const Color all = mPainter.getShading().light + mPainter.getShading().ambient;
            v.shine = multiply(v.color, all) * glow;
            mPainter.emit(v);
        };
        for (int ring = 0; ring < RINGS; ring++) {
            GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, static_cast<u16>(2 * (SIDES + 1)));
            for (int side = 0; side <= SIDES; side++) {
                emit(ring, side);
                emit(ring + 1, side);
            }
            GXEnd();
        }
    }

    // A line with round ends. `get` gives its places from 0 to 1.
    template <typename Get>
    void drawStroke(const Get& get, float width, const Color& color, float lift) const {
        constexpr int STEPS = 14;
        GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, static_cast<u16>(2 * (STEPS + 1)));
        for (int i = 0; i <= STEPS; i++) {
            const float t = static_cast<float>(i) / static_cast<float>(STEPS);
            const Vec3 way = normalize(get(std::min(t + 0.03f, 1.0f)) - get(std::max(t - 0.03f, 0.0f)), {1.0f, 0.0f, 0.0f});
            const Vec3 across{-way.y, way.x, 0.0f};
            const float end = 2.0f * std::fabs(t - 0.5f);
            const float half = 0.5f * width * std::sqrt(std::max(1.0f - std::pow(end, 6.0f), 0.0f));
            for (const float sign : {1.0f, -1.0f}) {
                Vertex v = getVertex(get(t) + across * (sign * half), lift);
                v.color = color;
                mPainter.emit(v);
            }
        }
        GXEnd();
    }

private:
    const Painter& mPainter;
    const Body& mBody;
    float mLift;
};

void drawFace(const Face& face, const SlimeMotion& motion, const Look& look) {
    constexpr Color GLINT{0.80f, 0.80f, 0.76f};
    constexpr float GLINT_GLOW = 0.16f;
    // All its lines are a dark shade of the body, as if painted on the same skin
    const Color dark = mix(look.bottom * 0.28f, {0.09f, 0.06f, 0.08f}, 0.5f), line = look.bottom * 0.48f;
    const Color blush = mix(look.middle, {0.86f, 0.36f, 0.32f}, 0.6f);
    const bool isOut = motion.knockedOut > 0.4f;
    for (const float side : {1.0f, -1.0f}) {
        // The cheeks
        face.drawDisc(
            {side * 0.255f, -0.045f, 0.0f}, [](float x, float y) { return Vec3{0.075f * x, 0.05f * y, 0.0f}; },
            blush, blush, 0.60f, 0.0f, 1.0f);

        const Vec3 eye{side * 0.150f, 0.060f, 0.0f};
        if (isOut) {
            // > <
            face.drawStroke(
                [&](float t) {
                    const float y = 1.0f - 2.0f * t;
                    return eye + Vec3{side * (0.055f * std::fabs(y) * 1.2f - 0.035f), 0.058f * y, 0.0f};
                },
                0.030f, dark, 2.0f);
            continue;
        }
        const float open = 1.0f - 0.93f * motion.blink;
        // Its brows push the upper lid down towards the middle
        const auto outline = [&](float x, float y) {
            Vec3 p{0.066f * x, 0.098f * y * open, 0.0f};
            const float lid = 0.105f - motion.mood * (0.050f - 0.45f * side * p.x);
            p.y = std::min(p.y, lid);
            return p;
        };
        // In a soft shadow, as if it lay in the skin
        face.drawDisc(
            eye, [&](float x, float y) { return outline(x, y) * 1.45f; }, look.bottom, look.bottom, 0.75f, 0.0f, 1.5f);
        face.drawDisc(eye, outline, dark, dark, 1.0f, 1.0f, 2.0f, 0.0f, 0.012f * open);
        if (open > 0.15f) {
            face.drawDisc(
                eye + Vec3{0.0f, -0.040f * open, 0.0f}, [&](float x, float y) { return Vec3{0.046f * x, 0.045f * y * open, 0.0f}; },
                mix(look.middle, look.bottom, 0.3f), dark, 0.85f, 0.0f, 3.0f, 0.0f, 0.012f);
            // The same light in both eyes. Not quite white: the bloom of the game would repeat it all over the face.
            const float low = 0.028f * motion.mood;
            face.drawDisc(
                eye + Vec3{0.022f, (0.043f - low) * open, 0.0f}, [&](float x, float y) { return Vec3{0.023f * x, 0.027f * y * open, 0.0f}; },
                GLINT, GLINT, 1.0f, 1.0f, 4.0f, GLINT_GLOW, 0.013f);
            face.drawDisc(
                eye + Vec3{-0.020f, -0.040f * open, 0.0f}, [&](float x, float y) { return Vec3{0.011f * x, 0.012f * y * open, 0.0f}; },
                GLINT, GLINT, 0.9f, 0.9f, 4.0f, GLINT_GLOW, 0.013f);
        }
        if (motion.mood > 0.05f) {
            face.drawStroke(
                [&](float t) {
                    const float x = t - 0.5f;
                    return eye + Vec3{side * 0.150f * x, 0.088f + 0.055f * x - 0.05f * x * x + 0.03f * (1.0f - motion.mood), 0.0f};
                },
                0.032f * motion.mood, line, 3.0f);
        }
    }

    const float open = isOut ? 0.0f : motion.shout;
    const Vec3 mouth{0.0f, -0.050f, 0.0f};
    if (open > 0.12f) {
        face.drawDisc(
            mouth + Vec3{0.0f, -0.025f * open, 0.0f},
            [&](float x, float y) { return Vec3{(0.052f + 0.022f * open) * x, 0.062f * open * (y > 0.0f ? 0.6f * y : y), 0.0f}; },
            {0.36f, 0.13f, 0.13f}, line * 0.7f, 1.0f, 1.0f, 2.0f);
        face.drawDisc(
            mouth + Vec3{0.0f, -0.058f * open, 0.0f},
            [&](float x, float y) { return Vec3{0.038f * x, 0.024f * open * y, 0.0f}; }, {0.76f, 0.42f, 0.38f},
            {0.66f, 0.34f, 0.32f}, 1.0f, 1.0f, 3.0f);
        return;
    }
    // A smile, which gets smaller and firmer when it is serious
    const float width = 0.115f - 0.035f * motion.mood;
    const float depth = isOut ? -0.020f : 0.038f - 0.022f * motion.mood;
    face.drawStroke(
        [&](float t) {
            const float x = 2.0f * t - 1.0f;
            return mouth + Vec3{0.5f * width * x, depth * (x * x - 0.6f), 0.0f};
        },
        0.022f, line, 2.0f);
}

void drawHat(Painter& painter, const Body& body, const SlimeMotion& motion, const Look& look) {
    if (look.hat == Look::DROP) {
        return;
    }
    const Vec3 top = body.getPlace(0.0f, 0.0f);
    Axes axes;
    axes.y = normalize(top - body.getPlace(0.45f, 0.0f) + top - body.getPlace(0.45f, PI), motion.bodyTurn.y);
    axes.x = normalize(cross(axes.y, motion.bodyTurn.z), motion.bodyTurn.x);
    axes.z = cross(axes.x, axes.y);
    GXSetCullMode(GX_CULL_NONE);
    if (look.hat == Look::LEAVES) {
        constexpr Color LIGHT{0.52f, 0.66f, 0.30f}, DARK{0.27f, 0.41f, 0.18f};
        const Vec3 stem = top + axes.y * 0.10f;
        drawLimb(painter, top - axes.y * 0.05f, stem, 0.026f, 0.020f, 0.0f, [&](int, int, const Vertex&) { return DARK; });
        for (const float side : {1.0f, -1.0f}) {
            // They flutter with the drop below them
            const float lift = 0.62f + 0.05f * std::sin(motion.age * 2.1f + side) + 1.3f * side * motion.tip.x;
            // Turned a little, so that one is always seen from its broad side
            const Vec3 way = axes.x * (side * 0.82f) + axes.z * 0.57f;
            const Vec3 out = way * std::cos(lift) + axes.y * std::sin(lift);
            const Vec3 up = axes.y * std::cos(lift) - way * std::sin(lift);
            const Vec3 across = cross(out, up);
            drawBall(painter, stem + out * 0.145f, {out, up, across}, {0.16f, 0.024f, 0.095f}, 0.6f, 10, 16,
                     [&](int, int, const Vertex& v) {
                         const Vec3 p = v.place - stem;
                         return mix(DARK, LIGHT, smoothstep(0.004f, 0.03f, std::fabs(dot(p, across))) * 0.7f +
                                                     0.3f * smoothstep(0.0f, 0.25f, dot(p, out)));
                     });
        }
        return;
    }
    constexpr Color GOLD{0.90f, 0.71f, 0.34f}, DARK_GOLD{0.62f, 0.44f, 0.19f};
    constexpr int POINTS = 5, COLUMNS = POINTS * 6;
    const Vec3 base = top - axes.y * 0.045f;
    painter.drawTube(
        3, COLUMNS, 1.0f,
        [&](int row, int column) {
            const float around = 2.0f * PI * static_cast<float>(column) / static_cast<float>(COLUMNS);
            const float point = std::fabs(std::fmod(static_cast<float>(column) / 6.0f, 1.0f) - 0.5f) * 2.0f;
            const float height = row == 3 ? 0.0f : row == 2 ? 0.035f : row == 1 ? 0.07f : 0.095f + 0.10f * point;
            const float width = 0.150f + 0.22f * height;
            return base + axes.rotate({width * std::sin(around), height, width * std::cos(around)});
        },
        [&](int row, int, const Vertex&) { return mix(GOLD, DARK_GOLD, 0.33f * static_cast<float>(row)); }, false);
    for (int i = 0; i < POINTS; i++) {
        const float around = 2.0f * PI * static_cast<float>(i) / static_cast<float>(POINTS);
        const Vec3 tip = base + axes.rotate({0.195f * std::sin(around), 0.205f, 0.195f * std::cos(around)});
        drawBall(painter, tip, axes, {0.026f, 0.026f, 0.026f}, 1.0f, 6, 10, [&](int, int, const Vertex&) { return GOLD; });
    }
    drawBall(painter, base + axes.rotate({0.0f, 0.052f, 0.165f}), axes, {0.030f, 0.036f, 0.018f}, 1.0f, 6, 10,
             [&](int, int, const Vertex&) { return Color{0.60f, 0.20f, 0.22f}; });
}

// The lights and the fog of the enemy that is replaced.
void loadLights(const nw4r::g3d::ResMdl& mdl) {
    using namespace nw4r::g3d;
    u32 lights = 0;
    AmbLightObj ambient = {255, 255, 255, 255};
    if (mdl.GetResMatNumEntries() > 0) {
        ResMat material = mdl.GetResMat(0);
        const ResMatMisc misc = material.GetResMatMisc();
        G3DState::LoadLightSet(misc.GetLightSetIdx(), &lights, nullptr, &ambient);
        G3DState::LoadFog(misc.GetFogIdx());
    }
    GXSetNumChans(2);
    GXSetChanAmbColor(GX_COLOR0, {ambient.r, ambient.g, ambient.b, 255});
    GXSetChanCtrl(GX_COLOR0, GX_TRUE, GX_SRC_REG, GX_SRC_VTX, static_cast<GXLightID>(lights), GX_DF_CLAMP, GX_AF_SPOT);
    GXSetChanCtrl(GX_ALPHA0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetChanCtrl(GX_COLOR1A1, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
}

void setUpGx(const nw4r::g3d::ResMdl& mdl, bool monochrome) {
    loadLights(mdl);
    Skin::load();
    if (monochrome) {
        GXSetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA);
    } else {
        GXSetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
    }
    GXSetNumTexGens(1);
    GXSetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    GXSetNumIndStages(0);
    GXSetNumTevStages(2);
    GXSetTevDirect(GX_TEVSTAGE0);
    GXSetTevDirect(GX_TEVSTAGE1);
    // The skin in the light, then what shines
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR1A1);
    GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_RASC, GX_CC_ONE, GX_CC_CPREV);
    GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GXSetZCompLoc(GX_TRUE);
    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    GXSetCullMode(GX_CULL_BACK);
    GXClearVtxDesc();
    for (const GXAttr attribute : {GX_VA_POS, GX_VA_NRM, GX_VA_CLR0, GX_VA_CLR1, GX_VA_TEX0}) {
        GXSetVtxDesc(attribute, GX_DIRECT);
    }
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR1, GX_CLR_RGBA, GX_RGBA8, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
}

void loadMatrices(const Place& place, const MTX34& view) {
    const Vec3 columns[3] = {place.axes.x, place.axes.y, place.axes.z};
    MTX34 model, turn, toView;
    for (int i = 0; i < 3; i++) {
        const float v[3] = {columns[i].x, columns[i].y, columns[i].z};
        for (int row = 0; row < 3; row++) {
            turn.m[row][i] = v[row];
            model.m[row][i] = v[row] * place.scale;
        }
    }
    const float origin[3] = {place.origin.x, place.origin.y, place.origin.z};
    for (int row = 0; row < 3; row++) {
        turn.m[row][3] = 0.0f;
        model.m[row][3] = origin[row];
    }
    PSMTXConcat(view.m, model.m, toView.m);
    GXLoadPosMtxImm(toView.m, GX_PNMTX0);
    MTX34 rotation = view;
    rotation.m[0][3] = rotation.m[1][3] = rotation.m[2][3] = 0.0f;
    PSMTXConcat(rotation.m, turn.m, toView.m);
    GXLoadNrmMtxImm(toView.m, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
}

void forgetOld() {
    for (auto it = s_slimes.begin(); it != s_slimes.end();) {
        it = ml::picture_pair::gUpdateCount - it->second.root.update > 300 ? s_slimes.erase(it) : std::next(it);
    }
}

Surroundings s_pendingSurroundings;

} // namespace

void setPendingSurroundings(const Surroundings& surroundings) {
    s_pendingSurroundings = surroundings;
}

Surroundings takePendingSurroundings() {
    Surroundings out = s_pendingSurroundings;
    s_pendingSurroundings = {};
    return out;
}

void draw(const void* owner, nw4r::g3d::ResMdl mdl, const MTX34& world, const MTX34* bones, u32 boneCount,
          const MTX34& view, const Surroundings& around) {
    if (!around.visible || around.opacity <= 0.004f) {
        return;
    }
    monado::timings::Scope timing("Friendly slime");
    const auto [it, isNew] = s_slimes.try_emplace(owner);
    Slime& slime = it->second;
    if (isNew) {
        // So that they do not all blink at once
        slime.motion.age = std::fmod(static_cast<float>(s_slimes.size()) * 1.37f, 11.1f);
        slime.root.update = ml::picture_pair::gUpdateCount - 2;
    }
    const Place model = getPlace(slime.root, world);
    const Pose pose = getPose(mdl, model, bones, boneCount);
    // The time of the game, not that of the clock: it stands still when the game does, and a video is as fast
    const float time = (static_cast<float>(ml::picture_pair::gUpdateCount % 1000000u) + ml::picture_pair::gShift) / 30.0f;
    slime.motion.update(pose, time);
    const SlimeMotion& motion = slime.motion;

    MTX34 fromView;
    PSMTXInverse(view.m, fromView.m);
    Shading shading;
    shading.eye = pose.place.fromWorld(getColumn(fromView, 3));
    shading.toLight = normalize(pose.place.axes.rotateBack({around.toLight[0], around.toLight[1], around.toLight[2]}), {0.0f, 1.0f, 0.0f});
    // The materials of characters multiply the light by 4
    // Not more than white, or the highlights glow in the sun
    const auto toColor = [](const float (&c)[3]) {
        return Color{std::min(4.0f * c[0], 1.0f), std::min(4.0f * c[1], 1.0f), std::min(4.0f * c[2], 1.0f)};
    };
    shading.light = toColor(around.light);
    shading.ambient = toColor(around.ambient);
    shading.brightness = getBrightness(around);
    shading.opacity = std::clamp(around.opacity, 0.0f, 1.0f);
    const float distance = length(shading.eye - motion.body);

    const Look look = getLook(mdl.GetName());
    const Body body(motion, look);
    Painter painter(shading);
    setUpGx(mdl, around.monochrome);
    loadMatrices(pose.place, view);
    const bool isFar = distance > 25.0f;
    drawFeet(painter, body, motion, look);
    drawHands(painter, body, motion, look);
    body.draw(painter, isFar ? 20 : 44, isFar ? 20 : 40);
    drawHat(painter, body, motion, look);
    if (distance < 60.0f) {
        GXSetCullMode(GX_CULL_NONE);
        GXSetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
        drawFace(Face(painter, body, distance), motion, look);
    }
    nw4r::g3d::G3dReset();

    if (isNew) {
        forgetOld();
    }
}

void forget(const void* owner) {
    s_slimes.erase(owner);
}

} // namespace friendly_slime
} // namespace monado
