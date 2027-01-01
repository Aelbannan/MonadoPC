#include "monado/friendly_slime.hpp"
#include "monado/arachnophobia.hpp"
#include "monado/timings.hpp"

#include "monolib/util/MemManager.hpp"
#include "monolib/work/PicturePair.hpp"
#include "SlimeRig.hpp"

#include <nw4r/g3d/g3d_calcview.h>
#include <nw4r/g3d/g3d_calcworld.h>
#include <nw4r/g3d/g3d_draw.h>
#include <nw4r/g3d/g3d_scnobj.h>
#include <nw4r/g3d/res/g3d_resfile.h>
#include <nw4r/g3d/res/g3d_resmat.h>
#include <nw4r/g3d/res/g3d_resnode.h>
#include <nw4r/g3d/res/g3d_restev.h>
#include <revolution/GX.h>
#include <revolution/MTX.h>
#include <revolution/OS.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace monado {
namespace friendly_slime {

namespace {

using namespace nw4r::g3d;
using nw4r::math::MTX33;
using nw4r::math::MTX34;

using Color = Vec3; // red, green and blue from 0 to 1

struct Look {
    Color top, middle, bottom;
    Color belly;
    Color feet;
    Hat hat;
};

// Muted like the creatures and the clothes of the game, which are painted with more gray and brown than one thinks.
// The feet are of leather and moss, but always lighter or darker than the body, so that every step can be seen.
Look getLook(const char* name) {
    static constexpr Look ARACHNOS[] = {
        {{0.52f, 0.65f, 0.68f}, {0.31f, 0.47f, 0.54f}, {0.19f, 0.30f, 0.40f}, {0.78f, 0.76f, 0.64f}, {0.65f, 0.50f, 0.34f}, Hat::DROP},
        {{0.68f, 0.62f, 0.75f}, {0.47f, 0.41f, 0.59f}, {0.30f, 0.25f, 0.42f}, {0.78f, 0.73f, 0.68f}, {0.66f, 0.54f, 0.37f}, Hat::DROP},
        {{0.55f, 0.72f, 0.64f}, {0.29f, 0.52f, 0.48f}, {0.16f, 0.34f, 0.36f}, {0.78f, 0.77f, 0.62f}, {0.66f, 0.46f, 0.32f}, Hat::DROP},
        {{0.80f, 0.64f, 0.64f}, {0.65f, 0.42f, 0.46f}, {0.43f, 0.26f, 0.33f}, {0.84f, 0.76f, 0.67f}, {0.37f, 0.30f, 0.38f}, Hat::DROP},
    };
    static constexpr Look ANTOLS[] = {
        {{0.89f, 0.77f, 0.49f}, {0.82f, 0.63f, 0.32f}, {0.62f, 0.44f, 0.23f}, {0.93f, 0.86f, 0.66f}, {0.48f, 0.32f, 0.21f}, Hat::LEAVES},
        {{0.91f, 0.70f, 0.55f}, {0.82f, 0.48f, 0.35f}, {0.60f, 0.33f, 0.25f}, {0.94f, 0.83f, 0.67f}, {0.86f, 0.71f, 0.42f}, Hat::LEAVES},
        {{0.82f, 0.81f, 0.50f}, {0.68f, 0.67f, 0.33f}, {0.48f, 0.49f, 0.23f}, {0.91f, 0.87f, 0.66f}, {0.52f, 0.36f, 0.23f}, Hat::LEAVES},
    };
    static constexpr Look QUEEN = {{0.76f, 0.63f, 0.76f}, {0.57f, 0.40f, 0.58f}, {0.37f, 0.24f, 0.41f},
                                   {0.85f, 0.77f, 0.73f}, {0.34f, 0.26f, 0.40f}, Hat::CROWN};
    static constexpr Look KING = {{0.64f, 0.77f, 0.60f}, {0.42f, 0.57f, 0.42f}, {0.25f, 0.39f, 0.30f},
                                  {0.84f, 0.82f, 0.65f}, {0.68f, 0.44f, 0.31f}, Hat::CROWN};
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
    Place place;
    std::vector<MTX34> matrices; // of the bones and of their mixes, in the world
    float shift = 0.0f;          // the picture that they are for, with root.update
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

struct EnemyBone {
    Vec3 place;     // in the space of the model
    Vec3 restPlace;
    Axes turn;      // from how it is at rest
};

bool findBone(EnemyBone& bone, const nw4r::g3d::ResMdl& mdl, const char* name, const Place& model, const MTX34* bones, u32 count) {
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
    EnemyBone torso, hands[2];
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

void forgetOld() {
    for (auto it = s_slimes.begin(); it != s_slimes.end();) {
        it = ml::picture_pair::gUpdateCount - it->second.root.update > 300 ? s_slimes.erase(it) : std::next(it);
    }
}

// ----- The model -----

enum MaterialIndex { SKIN, FEET, LEAVES, CROWN, CHEEKS, EYES, MOUTH, MATERIAL_COUNT };
constexpr const char* MATERIAL_NAMES[MATERIAL_COUNT] = {"skin", "feet", "leaves", "crown", "cheeks", "eyes", "mouth"};

// The display lists that it draws with are commands that GX has copied, but GX reads the matrices only later. So each draw
// has some of its own, and they are used again only many draws later. All of it is in MEM2, where GX can find it.
struct Matrices {
    static constexpr u32 COUNT = 96; // enough for a mix of some bones in each ring of the body
    MTX34 positions[COUNT];
    MTX34 textures[COUNT];
    MTX33 normals[COUNT];
};
constexpr u32 DRAWS = 128;

class Model {
public:
    // Null if there is not enough memory, or if the file is not what this can draw.
    static Model* get() {
        static const std::unique_ptr<Model> s_model = load();
        return s_model.get();
    }

    ResMdl mdl{nullptr};
    const u8* mix = nullptr;
    const u8* drawOpa = nullptr;
    const u8* drawXlu = nullptr;
    u32 matrixCount = 0;
    std::array<u32, Matrices::COUNT> attributes{}; // of the matrices: none, as their scales are not the same in all directions
    std::array<u8, Matrices::COUNT> isFaceMatrix{}; // for each
    u32 bones[BONE_COUNT] = {};           // their matrices
    u32 materials[MATERIAL_COUNT] = {};
    u32 materialCount = 0;
    std::vector<u8> visible[3][2];        // the nodes, for each hat, without and with the face
    std::array<ResTevData, MATERIAL_COUNT> monochrome{}; // the combiners of the materials when there is only gray

    Matrices& getMatrices() { return mMatrices[mNext++ % DRAWS]; }

private:
    static std::unique_ptr<Model> load() {
        const ModelFile file = getModelFile();
        const auto handle = mtl::MemManager::getHandleMEM2();
        void* data = mtl::MemManager::allocate_tail(handle, static_cast<u32>(file.size), 0x20);
        auto* matrices = static_cast<Matrices*>(mtl::MemManager::allocate_tail(handle, sizeof(Matrices) * DRAWS, 0x20));
        if (data == nullptr || matrices == nullptr) {
            if (data != nullptr) {
                mtl::MemManager::deallocate(data);
            }
            if (matrices != nullptr) {
                mtl::MemManager::deallocate(matrices);
            }
            OSReport("friendly slime: not enough memory for its model\n");
            return nullptr;
        }
        std::memcpy(data, file.data, file.size);
        ResFile resource(data);
        auto model = std::make_unique<Model>();
        model->mMatrices = matrices;
        if (!resource.CheckRevision() || resource.GetResMdlNumEntries() != 1 || !model->find(resource)) {
            mtl::MemManager::deallocate(data);
            mtl::MemManager::deallocate(matrices);
            OSReport("friendly slime: friendly_slime.brres is not as it has to be\n");
            return nullptr;
        }
        return model;
    }

    bool find(ResFile resource) {
        resource.Init();
        if (!resource.Bind(resource)) {
            return false;
        }
        mdl = resource.GetResMdl(0);
        mix = mdl.GetResByteCode("NodeMix");
        drawOpa = mdl.GetResByteCode("DrawOpa");
        drawXlu = mdl.GetResByteCode("DrawXlu");
        matrixCount = mdl.GetResMdlInfo().GetNumViewMtx();
        materialCount = mdl.GetResMatNumEntries();
        if (mix == nullptr || drawOpa == nullptr || drawXlu == nullptr || matrixCount > Matrices::COUNT ||
            materialCount != MATERIAL_COUNT) {
            return false;
        }
        attributes.fill(0);
        for (int i = 0; i < BONE_COUNT; i++) {
            const ResNode node = mdl.GetResNode(BONE_NAMES[i]);
            if (!node.IsValid()) {
                return false;
            }
            bones[i] = node.GetMtxID();
        }
        for (int i = 0; i < MATERIAL_COUNT; i++) {
            const ResMat material = mdl.GetResMat(MATERIAL_NAMES[i]);
            if (!material.IsValid()) {
                return false;
            }
            materials[i] = material.GetID();
        }
        return findHats() && findFaceMatrices() && makeMonochrome();
    }

    bool findHats() {
        const ResNode face = mdl.GetResNode(BONE_NAMES[BONE_FACE]);
        for (int hat = 0; hat < 3; hat++) {
            for (int withFace = 0; withFace < 2; withFace++) {
                std::vector<u8>& nodes = visible[hat][withFace];
                nodes.assign(mdl.GetResNodeNumEntries(), 1);
                nodes[face.GetID()] = static_cast<u8>(withFace);
                for (int i = 0; i < 3; i++) {
                    const ResNode node = mdl.GetResNode(HAT_NODE_NAMES[i]);
                    if (!node.IsValid()) {
                        return false;
                    }
                    nodes[node.GetID()] = i == hat;
                }
            }
        }
        return true;
    }

    bool findFaceMatrices() {
        isFaceMatrix.fill(0);
        isFaceMatrix[bones[BONE_FACE]] = isFaceMatrix[bones[BONE_FACE_TIP]] = 1;
        const u8* code = mix;
        while (*code != ResByteCodeData::END) {
            if (*code == ResByteCodeData::EVPMTX) {
                code += sizeof(ResByteCodeData::EvpMtxParams);
                continue;
            }
            if (*code != ResByteCodeData::WEIGHT) {
                return false;
            }
            const u32 target = static_cast<u32>(code[1] << 8 | code[2]), count = code[3];
            code += sizeof(ResByteCodeData::WeightParams);
            for (u32 i = 0; i < count; i++, code += sizeof(ResByteCodeData::WeightEntry)) {
                const u32 from = static_cast<u32>(code[0] << 8 | code[1]);
                if (target >= matrixCount || from >= matrixCount) {
                    return false;
                }
                isFaceMatrix[target] |= isFaceMatrix[from];
            }
        }
        return true;
    }

    // In a copy, as the state of g3d knows a combiner by its address.
    bool makeMonochrome() {
        for (u32 i = 0; i < materialCount; i++) {
            std::memcpy(&monochrome[i], mdl.GetResMat(i).GetResTev().ptr(), sizeof(ResTevData));
            ResTev(&monochrome[i]).GXSetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA);
        }
        return true;
    }

    Matrices* mMatrices = nullptr;
    u32 mNext = 0;
};

// ----- How it is drawn -----

// What build.py has too
constexpr float SKIN_MEAN = 0.84f; // how bright the texture of the skin is on average
// The colors of the hats are the same for all
constexpr Color DARK_LEAF{0.27f, 0.41f, 0.18f}, LEAF{0.52f, 0.66f, 0.30f};
constexpr Color GOLD{0.90f, 0.71f, 0.34f}, DARK_GOLD{0.62f, 0.44f, 0.19f}, GEM{0.60f, 0.20f, 0.22f};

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

// The two cells of a texture of the face to show, and how much of the second.
struct Cells {
    int first, second;
    float share;
};

// In the order of paint_atlas() in build.py: open eyes of three moods, half closed and closed ones of two, and > <.
Cells getEyes(const SlimeMotion& motion) {
    enum { OPEN, OPEN_MEDIUM, OPEN_SERIOUS, HALF, HALF_SERIOUS, CLOSED, CLOSED_SERIOUS, OUT };
    if (motion.knockedOut > 0.4f) {
        return {OUT, OUT, 0.0f};
    }
    const float mood = std::clamp(motion.mood, 0.0f, 1.0f);
    if (motion.blink < 0.02f) {
        return mood < 0.5f ? Cells{OPEN, OPEN_MEDIUM, 2.0f * mood} : Cells{OPEN_MEDIUM, OPEN_SERIOUS, 2.0f * mood - 1.0f};
    }
    // Too fast to fade from one to the other, which would show two lids
    const int serious = mood > 0.5f ? 1 : 0;
    const int open = mood < 0.25f ? OPEN : mood < 0.75f ? OPEN_MEDIUM : OPEN_SERIOUS;
    const int cell = motion.blink < 0.25f ? open : motion.blink < 0.75f ? HALF + serious : CLOSED + serious;
    return {cell, cell, 0.0f};
}

// A smile, a serious one, that of a knocked out one, and four that are more and more open.
Cells getMouth(const SlimeMotion& motion) {
    enum { SMILE, SERIOUS, OUT, OPEN };
    constexpr float SHOUTS[4] = {0.15f, 0.4f, 0.7f, 1.0f};
    if (motion.knockedOut > 0.4f) {
        return {OUT, OUT, 0.0f};
    }
    if (motion.shout <= 0.12f) {
        return {SMILE, SERIOUS, std::clamp(motion.mood, 0.0f, 1.0f)};
    }
    int i = 0;
    while (i < 2 && motion.shout > SHOUTS[i + 1]) {
        i++;
    }
    return {OPEN + i, OPEN + i + 1, std::clamp((motion.shout - SHOUTS[i]) / (SHOUTS[i + 1] - SHOUTS[i]), 0.0f, 1.0f)};
}

// What is different for each enemy and each light, in place of what the file has.
class Paint {
public:
    Paint(Model& model, const ResMdl& enemy, const Look& look, const SlimeMotion& motion, const Surroundings& around)
        : mModel(model), mMonochrome(around.monochrome), mOpacity(toByte(around.opacity)) {
        s8 lightSet = 0, fog = 0;
        if (enemy.GetResMatNumEntries() > 0) {
            ResMat material = enemy.GetResMat(0);
            const ResMatMisc misc = material.GetResMatMisc();
            lightSet = static_cast<s8>(misc.GetLightSetIdx());
            fog = static_cast<s8>(misc.GetFogIdx());
        }
        for (u32 i = 0; i < model.materialCount; i++) {
            ResMat material = model.mdl.GetResMat(i);
            material.GetResMatTevColor().CopyTo(&mColors[i]);
            mChannels[i] = material.GetResMatChan().ref();
            mMisc[i] = material.GetResMatMisc().ref();
            mMisc[i].light_set_idx = lightSet;
            mMisc[i].fog_idx = fog;
            mMoves[i] = material.GetResTexSrt().ref();
        }
        setLight(look, around);
        setColors(look);
        setFace(look, motion);
    }

    DrawResMdlReplacement get(Hat hat, bool withFace) {
        DrawResMdlReplacement replacement = {};
        replacement.visArray = mModel.visible[static_cast<int>(hat)][withFace ? 1 : 0].data();
        replacement.texSrtDataArray = mMoves.data();
        replacement.chanDataArray = mChannels.data();
        replacement.matMiscDataArray = mMisc.data();
        replacement.tevColorDLArray = mColors.data();
        replacement.tevDataArray = mMonochrome ? mModel.monochrome.data() : nullptr;
        return replacement;
    }

private:
    // As a monochrome model is drawn with only its red.
    GXColor toGx(const Color& color, u8 alpha = 255) const {
        return mMonochrome ? GXColor{toByte(color.x), toByte(color.x), toByte(color.x), alpha}
                           : GXColor{toByte(color.x), toByte(color.y), toByte(color.z), alpha};
    }

    void setColor(MaterialIndex material, GXTevRegID id, const Color& color, u8 alpha = 255) {
        ResMatTevColor(&mColors[mModel.materials[material]]).GXSetTevColor(id, toGx(color, alpha));
    }

    void setKColor(MaterialIndex material, GXTevKColorID id, const Color& color) {
        ResMatTevColor(&mColors[mModel.materials[material]]).GXSetTevKColor(id, toGx(color));
    }

    void setLight(const Look& look, const Surroundings& around) {
        // The materials of characters multiply the light by 4. Not more than white, or the edges glow in the sun
        const auto toColor = [](const float (&c)[3]) {
            return Color{std::min(4.0f * c[0], 1.0f), std::min(4.0f * c[1], 1.0f), std::min(4.0f * c[2], 1.0f)};
        };
        const Color light = toColor(around.light), ambient = toColor(around.ambient);
        const float brightness = getBrightness(around);
        // The combiners double it again: light can be brighter than white
        for (int i = 0; i < MATERIAL_COUNT; i++) {
            const u8 level = toByte(0.5f * brightness / (i < CHEEKS ? SKIN_MEAN : 1.0f));
            mChannels[mModel.materials[i]].chan[0].matColor = {level, level, level, 255};
        }
        const float strength = std::min(0.35f + 0.52f * brightness, 1.0f); // weaker in the sun, or it glows
        const struct {
            MaterialIndex material;
            Color color;
            float gloss;
        } parts[] = {{SKIN, look.middle, 1.0f}, {FEET, look.feet, 0.5f}, {LEAVES, LEAF, 0.6f}, {CROWN, GOLD, 1.0f}};
        for (const auto& part : parts) {
            // Light that comes through it: without it the side away from the sun is only gray
            const Color deep = multiply(mix(light, ambient, 0.5f), mix(part.color, {1.0f, 1.0f, 1.0f}, 0.35f));
            setKColor(part.material, GX_KCOLOR1, deep * (0.16f * brightness * 0.5f / SKIN_MEAN));
            // Light from behind around the edges
            const Color all = multiply(light + ambient, mix(part.color, {1.0f, 1.0f, 1.0f}, 0.25f));
            setKColor(part.material, GX_KCOLOR2, all * (0.35f * strength * part.gloss));
        }
    }

    void setColors(const Look& look) {
        setColor(SKIN, GX_TEVREG0, look.bottom, mOpacity);
        setColor(SKIN, GX_TEVREG1, look.middle);
        setColor(SKIN, GX_TEVREG2, look.top);
        setKColor(SKIN, GX_KCOLOR0, look.belly);
        setColor(FEET, GX_TEVREG0, look.feet * 0.60f, mOpacity);
        setColor(FEET, GX_TEVREG1, look.feet);
        setColor(LEAVES, GX_TEVREG0, DARK_LEAF, mOpacity);
        setColor(LEAVES, GX_TEVREG1, LEAF);
        setColor(CROWN, GX_TEVREG0, GOLD, mOpacity);
        setColor(CROWN, GX_TEVREG1, DARK_GOLD);
        setKColor(CROWN, GX_KCOLOR0, GEM);
    }

    // All its lines are a dark shade of the body, as if painted on the same skin.
    void setFace(const Look& look, const SlimeMotion& motion) {
        const Color dark = mix(look.bottom * 0.28f, {0.09f, 0.06f, 0.08f}, 0.5f), line = look.bottom * 0.48f;
        const Color blush = mix(look.middle, {0.86f, 0.36f, 0.32f}, 0.6f);
        const Color iris = mix(look.middle, look.bottom, 0.3f);
        setPart(CHEEKS, {0, 0, 0.0f}, blush, blush, blush, blush);
        // The light in its eyes is not quite white: the bloom of the game would repeat it all over the face
        setPart(EYES, getEyes(motion), look.bottom, dark, iris, {0.90f, 0.90f, 0.86f});
        setPart(MOUTH, getMouth(motion), line, line, {0.36f, 0.13f, 0.13f}, {0.76f, 0.42f, 0.38f});
    }

    void setPart(MaterialIndex material, const Cells& cells, const Color& first, const Color& red, const Color& green,
                 const Color& blue) {
        setColor(material, GX_TEVREG0, first, mOpacity);
        setKColor(material, GX_KCOLOR0, red);
        setKColor(material, GX_KCOLOR1, green);
        setKColor(material, GX_KCOLOR2, blue);
        const u8 share = toByte(cells.share);
        ResMatTevColor(&mColors[mModel.materials[material]]).GXSetTevKColor(GX_KCOLOR3, {share, share, share, share});
        ResTexSrtData& moves = mMoves[mModel.materials[material]];
        u32 flags = 0;
        for (int i = 0; i < 2; i++) {
            // Two of them across and four down
            const int cell = i == 0 ? cells.first : cells.second;
            moves.texSrt[i].Tu = -0.5f * static_cast<float>(cell % 2);
            moves.texSrt[i].Tv = 0.25f * static_cast<float>(cell / 2);
            flags |= (TexSrt::FLAG_ANM_EXISTS | TexSrt::FLAG_SCALE_ONE | TexSrt::FLAG_ROT_ZERO) << (i * TexSrt::NUM_OF_FLAGS);
        }
        moves.flag = flags;
    }

    Model& mModel;
    bool mMonochrome;
    u8 mOpacity;
    std::array<ResTevColorDL, MATERIAL_COUNT> mColors;
    std::array<ResChanData, MATERIAL_COUNT> mChannels;
    std::array<ResMatMiscData, MATERIAL_COUNT> mMisc;
    std::array<ResTexSrtData, MATERIAL_COUNT> mMoves;
};

// Puts the bones where they are in this picture, if no other view of it has done that.
void move(Slime& slime, const Model& model, const Look& look, const ResMdl& enemy, const MTX34& world, const MTX34* bones,
          u32 boneCount) {
    using namespace ml::picture_pair;
    if (!slime.matrices.empty() && slime.root.update == gUpdateCount && slime.shift == gShift) {
        return;
    }
    const Pose pose = getPose(enemy, getPlace(slime.root, world), bones, boneCount);
    // The time of the game, not that of the clock: it stands still when the game does, and a video is as fast
    slime.motion.update(pose, (static_cast<float>(gUpdateCount % 1000000u) + gShift) / 30.0f);
    slime.place = pose.place;
    slime.shift = gShift;
    slime.matrices.resize(model.matrixCount);
    const auto put = [&](u32 index, const BoneMatrix& bone) {
        MTX34& matrix = slime.matrices[index];
        const Vec3 columns[4] = {pose.place.axes.rotate(bone.axes.x) * pose.place.scale,
                                 pose.place.axes.rotate(bone.axes.y) * pose.place.scale,
                                 pose.place.axes.rotate(bone.axes.z) * pose.place.scale, pose.place.toWorld(bone.origin)};
        for (int i = 0; i < 4; i++) {
            matrix.m[0][i] = columns[i].x;
            matrix.m[1][i] = columns[i].y;
            matrix.m[2][i] = columns[i].z;
        }
    };
    // Nodes without a part of their own are at the root
    for (u32 i = 0; i < model.mdl.GetResNodeNumEntries(); i++) {
        put(model.mdl.GetResNode(i).GetMtxID(), {});
    }
    const std::array<BoneMatrix, BONE_COUNT> places = getBones(slime.motion, look.hat);
    for (int i = 0; i < BONE_COUNT; i++) {
        put(model.bones[i], places[static_cast<size_t>(i)]);
    }
    std::array<u32, Matrices::COUNT> attributes{};
    CalcSkinning(slime.matrices.data(), attributes.data(), model.mdl, model.mix);
}

} // namespace

bool draw(const void* owner, ResMdl mdl, const MTX34& world, const MTX34* bones, u32 boneCount, const MTX34& view,
          const Surroundings& around, Pass pass) {
    if (!around.visible || around.opacity <= 0.004f) {
        return false;
    }
    Model* model = Model::get();
    if (model == nullptr) {
        return false;
    }
    monado::timings::Scope timing("Friendly slime");
    const auto [it, isNew] = s_slimes.try_emplace(owner);
    Slime& slime = it->second;
    if (isNew) {
        // So that they do not all blink at once
        slime.motion.age = std::fmod(static_cast<float>(s_slimes.size()) * 1.37f, 11.1f);
        slime.root.update = ml::picture_pair::gUpdateCount - 2;
    }
    const Look look = getLook(mdl.GetName());
    move(slime, *model, look, mdl, world, bones, boneCount);

    Matrices& matrices = model->getMatrices();
    CalcView(matrices.positions, matrices.normals, slime.matrices.data(), model->attributes.data(), model->matrixCount, &view,
             model->mdl, matrices.textures);
    // How far away it is, in the units of the slime
    const MTX34& body = matrices.positions[model->bones[BONE_BODY]];
    const float distance = length(getColumn(body, 3)) / slime.place.scale;
    const bool withFace = pass == Pass::COLOR && distance < 60.0f;
    if (withFace) {
        // Towards the camera, so that the depth buffer can tell it from the body: it looks the same
        const float nearer = 1.0f - 0.0006f;
        for (u32 i = 0; i < model->matrixCount; i++) {
            for (int value = 0; model->isFaceMatrix[i] != 0 && value < 12; value++) {
                matrices.positions[i].m[value / 4][value % 4] *= nearer;
            }
        }
    }
    Paint paint(*model, mdl, look, slime.motion, around);
    DrawResMdlReplacement replacement = paint.get(look.hat, withFace);
    DrawResMdlDirectly(model->mdl, matrices.positions, matrices.normals, matrices.textures, model->drawOpa,
                       withFace ? model->drawXlu : nullptr, &replacement, RESMDL_DRAWMODE_SORT_OPA_NONE);
    if (isNew) {
        forgetOld();
    }
    return true;
}

void forget(const void* owner) {
    s_slimes.erase(owner);
}

} // namespace friendly_slime
} // namespace monado
