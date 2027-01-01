// PC version. See CurvedModels.hpp.

#include "CurvedModels.hpp"

#include "CScnItemModelNw4r.hpp"
#include "monado/config.hpp"
#include "monado/endian.hpp"
#include "monado/steady_frames.hpp"
#include "monolib/coli/CColiMoverState.hpp"
#include "monolib/scn/BackgroundWork.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CurvedDraw.hpp"
#include "monolib/scn/CurvedModelsHost.hpp"
#include "monolib/scn/CurvedTriangles.hpp"
#include "monolib/scn/MapMesh.hpp"
#include "monolib/scn/ModelLighting.hpp"
#include "monolib/scn/ScnColi.hpp"

#include <nw4r/g3d.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <numeric>
#include <unordered_map>
#include <vector>

using namespace nw4r;

namespace curved_models {
namespace {

using curved_triangles::Vec;

struct Curved {
    bool isPrepared = false;
    f32 bulge = 0.0f;
    f32 reach = 0.0f; // only of scenery
    std::vector<curved_triangles::Ring> rings; // only of scenery
    struct List {
        std::vector<u8> data; // empty for a shape that stays as it is
        std::vector<curved_triangles::CurvedDraw::Steps> steps;
    };
    std::vector<List> lists; // of each shape
    std::vector<f32> bulges; // of each region as the camera sees them, only of scenery
    // Only of scenery. What nobody can come near depends on the collision of the map and on where the model is.
    bool needsCollision = false, hasLarge = false;
    bool isMoving = false; // or in more than one place, so nothing is out of reach for good
    u32 collision = 0;     // the one that it was built with, see sColiFileSerial
    math::MTX34 world;
};
// Built once on a thread of its own, and then never changed: where it is does not matter, unlike with scenery.
struct Character {
    Curved curved;
    std::atomic<bool> isDone = false; // until then only that thread may touch `curved`
};
// The resource of one or more models
struct Model {
    u32 users = 0;
    u32 content = 0; // see identify()
    // The same one can be both, as it depends on the light.
    std::shared_ptr<Character> asModel; // shared with others that look the same, see findCharacter()
    Curved asScenery;
    Curved* drawn = nullptr; // what prepare() has chosen, or null for what the file has
};
std::unordered_map<const void*, Model> s_models;

// Where the corners of a shape are when no joint is bent
struct Bone {
    bool isKnown = false;
    math::MTX34 toModel, fromModel;
};

Vec apply(const math::MTX34& m, const Vec& v, f32 w) {
    const auto row = [&](int r) { return m.m[r][0] * v.x + m.m[r][1] * v.y + m.m[r][2] * v.z + m.m[r][3] * w; };
    return {row(0), row(1), row(2)};
}

Bone findBone(const g3d::ResMdl& model, u32 matrixId) {
    Bone bone;
    if (matrixId >= model.GetResMdlInfo().GetNumPosNrmMtx()) {
        return bone;
    }
    bone.isKnown = true;
    const s32 node = model.GetResMdlInfo().GetNodeIDFromMtxID(matrixId);
    if (node < 0) { // of several bones: its corners are where they are in the whole model
        math::MTX34Identity(&bone.toModel);
        math::MTX34Identity(&bone.fromModel);
        return bone;
    }
    bone.toModel = model.GetResNode((int)node).ref().modelMtx;
    bone.fromModel = model.GetResNode((int)node).ref().invModelMtx;
    return bone;
}

// The direction of the finger that hangs on each matrix, or 0. One bone moves all four fingers of a hand and points along
// them. Another one moves the thumb, which lies along the hand.
std::vector<Vec> findFingers(const g3d::ResMdl& model, u32 matrixCount) {
    std::vector<Vec> fingers(matrixCount);
    for (const auto& [name, guideName] : {std::pair("JUfgA_L", "JUfgA_L"), std::pair("JUfgA_R", "JUfgA_R"),
                                          std::pair("JUfgB_L", "JUhd_L"), std::pair("JUfgB_R", "JUhd_R")}) {
        const g3d::ResNode bone = model.GetResNode(name), guide = model.GetResNode(guideName);
        if (bone.IsValid() && guide.IsValid() && bone.ref().mtxID < matrixCount) {
            const math::MTX34 toModel = guide.ref().modelMtx;
            fingers[bone.ref().mtxID] = curved_triangles::normalize({toModel.m[0][0], toModel.m[1][0], toModel.m[2][0]});
        }
    }
    // Those of several bones belong to what pulls at them most
    using namespace g3d::ResByteCodeData;
    const u8* code = model.GetResByteCode("NodeMix");
    while (code != nullptr && (*code == WEIGHT || *code == EVPMTX)) {
        if (*code == EVPMTX) {
            code += sizeof(EvpMtxParams);
            continue;
        }
        const u32 target = code[1] << 8 | code[2];
        const u32 count = code[3];
        code += sizeof(WeightParams);
        f32 most = 0.0f;
        for (u32 i = 0; i < count; i++, code += sizeof(WeightEntry)) {
            const u32 source = code[0] << 8 | code[1];
            const f32 weight = monado::be_load<f32>(code + 2);
            if (weight > most && source < matrixCount && target < matrixCount) {
                most = weight;
                fingers[target] = fingers[source];
            }
        }
    }
    return fingers;
}

// Three numbers of an array of the file
struct Array {
    const u8* data = nullptr;
    u32 count = 0;
    GXCompType type = GX_F32;
    u32 stride = 0;
    f32 scale = 1.0f;

    bool read(u32 index, Vec* out) const {
        if (index >= count) {
            return false;
        }
        const u8* at = data + index * stride;
        const auto get = [&](int i) -> f32 {
            switch (type) {
            case GX_F32:
                return (f32) reinterpret_cast<const be_f32*>(at)[i];
            case GX_S16:
                return (f32)(s16) reinterpret_cast<const be_s16*>(at)[i] * scale;
            default: // GX_S8
                return (f32) reinterpret_cast<const s8*>(at)[i] * scale;
            }
        };
        *out = {get(0), get(1), get(2)};
        return true;
    }
};

bool isKnownType(GXCompType type) { return type == GX_F32 || type == GX_S16 || type == GX_S8; }

bool findPositions(const g3d::ResMdl& model, const g3d::ResShp& shape, Array* out) {
    if (shape.ref().idVtxPosition < 0) {
        return false;
    }
    const g3d::ResVtxPos positions = model.GetResVtxPos((int)shape.ref().idVtxPosition);
    const g3d::ResVtxPosData& info = positions.ref();
    const GXCompType type = info.tp;
    *out = {static_cast<const u8*>(positions.GetData()), positions.GetNumVtxPos(), type, info.stride,
            1.0f / (f32)(1 << info.frac)};
    return isKnownType(type) && info.cmpcnt == GX_POS_XYZ;
}

bool findNormals(const g3d::ResMdl& model, const g3d::ResShp& shape, Array* out) {
    if (shape.ref().idVtxNormal < 0) {
        return false;
    }
    const g3d::ResVtxNrm normals = model.GetResVtxNrm((int)shape.ref().idVtxNormal);
    const g3d::ResVtxNrmData& info = normals.ref();
    const GXCompType type = info.tp;
    *out = {static_cast<const u8*>(normals.GetData()), normals.GetNumVtxNrm(), type, info.stride, 1.0f};
    return isKnownType(type) && info.cmpcnt == GX_NRM_XYZ;
}

// How a vertex lies in the display list of a shape
struct Layout {
    bool hasMatrix = false;
    u32 positionType = 0, normalType = 0;
    u32 positionOffset = 0, normalOffset = 0;
    u32 stride = 0;
};

// False if a shape has something that is not in an array of its own.
bool findLayout(const g3d::ResShp& shape, Layout* out) {
    const u8* descriptor = shape.GetResShpPrePrim().ref().dl.vtxDescv;
    const u32 low = monado::be_load<u32>(descriptor + 2);
    const u32 high = monado::be_load<u32>(descriptor + GX_CP_CMD_SZ + 2);
    out->hasMatrix = (low & 1) != 0;
    for (int i = 0; i < 9; i++) {
        out->stride += low >> i & 1;
    }
    const auto add = [&](u32 type) {
        out->stride += type == GX_INDEX16 ? 2 : type == GX_INDEX8 ? 1 : 0;
        return type != GX_DIRECT;
    };
    out->positionType = low >> 9 & 3;
    out->normalType = low >> 11 & 3;
    out->positionOffset = out->stride;
    bool isIndexed = add(out->positionType);
    out->normalOffset = out->stride;
    isIndexed &= add(out->normalType);
    isIndexed &= add(low >> 13 & 3) && add(low >> 15 & 3);
    for (int shift = 0; shift < 16; shift += 2) {
        isIndexed &= add(high >> shift & 3);
    }
    return isIndexed && out->positionType != GX_NONE;
}

// A piece of a display list: triangles that are drawn with the same matrices, or a command that loads one
struct Piece {
    std::vector<u8> bytes; // the command, or the vertices
    u32 format = 0;
    size_t first = 0, count = 0; // triangles, in the ones of the model. None for a command
    bool isCommand = false;
};

struct Shape {
    std::vector<Piece> pieces;
};

// All that build() uses of a model. A copy, as the resource may be gone before another thread is done.
struct Source {
    curved_triangles::Places places;
    std::vector<curved_triangles::Triangle> triangles;
    std::vector<std::array<u32, 3>> matrices; // of the corners of each triangle
    std::vector<Bone> bones;
    std::vector<Shape> shapes;
    std::vector<bool> isSeeThrough; // of each shape

    explicit Source(f32 tolerance) : places(tolerance) {}

    const Bone& getBone(u32 matrixId) const {
        static const Bone unknown;
        return matrixId < bones.size() ? bones[matrixId] : unknown;
    }
};

struct Reader : Source {
    const g3d::ResMdl& model;
    std::vector<Vec> fingers; // of each matrix
    bool isTalkingHead = false;

    Reader(const g3d::ResMdl& model, f32 tolerance) : Source(tolerance), model(model) {}

    // False if it has to stay as it is
    bool read(const g3d::ResShp& shape, bool isFlat, Shape* out) {
        Layout layout;
        Array positions, normals;
        if (!findLayout(shape, &layout) || !findPositions(model, shape, &positions)) {
            return false;
        }
        const bool hasNormals = layout.normalType != GX_NONE;
        if (hasNormals && !findNormals(model, shape, &normals)) {
            return false;
        }
        const u32 matrixId = (u32)(s32)shape.ref().curMtxIdx;
        const bool isRigid = (matrixId & g3d::ResShpData::ID_FLAG_ENVELOPE) == 0;
        std::array<u32, 10> loaded;
        loaded.fill(isRigid ? matrixId : 0xFFFFFFFF);

        const g3d::ResTagDL tag = shape.GetPrimDLTag();
        const u8* next = tag.GetDL();
        const u8* const end = next + tag.GetCmdSize();
        const size_t firstTriangle = triangles.size();
        const auto fail = [&] {
            triangles.resize(firstTriangle);
            matrices.resize(firstTriangle);
            return false;
        };
        while (next < end) {
            const u8 opcode = *next;
            if (opcode == 0) {
                next++;
                continue;
            }
            if (opcode >= 0x20 && opcode < 0x40) { // loads a matrix, or for normals or textures the one that goes with it
                if (end - next < 5) {
                    return fail();
                }
                const u32 address = (next[3] << 8 | next[4]) & 0xFFF;
                if (opcode < 0x28 && address / 12 < loaded.size()) {
                    loaded[address / 12] = next[1] << 8 | next[2];
                }
                out->pieces.push_back({std::vector<u8>(next, next + 5), 0, 0, 0, true});
                next += 5;
                continue;
            }
            if (opcode < 0x80 || opcode >= 0xA8 || end - next < 3) {
                return fail();
            }
            const u32 count = next[1] << 8 | next[2];
            next += 3;
            if ((u32)(end - next) < count * layout.stride) {
                return fail();
            }
            const u32 format = opcode & 7;
            if (out->pieces.empty() || out->pieces.back().isCommand || out->pieces.back().format != format) {
                out->pieces.push_back({{}, format, triangles.size(), 0, false});
            }
            Piece& piece = out->pieces.back();
            bool isGood = true;
            const auto add = [&](u32 a, u32 b, u32 c) {
                curved_triangles::Triangle triangle;
                std::array<u32, 3> ids;
                triangle.isRigid = isRigid;
                triangle.isSteady = isTalkingHead;
                triangle.isFlat = isFlat;
                for (int i = 0; i < 3; i++) {
                    const u8* vertex = next + (i == 0 ? a : i == 1 ? b : c) * layout.stride;
                    const auto index = [&](u32 type, u32 offset) -> u32 {
                        return type == GX_INDEX8 ? vertex[offset] : vertex[offset] << 8 | vertex[offset + 1];
                    };
                    const u32 slot = layout.hasMatrix ? vertex[0] / 3 : 0;
                    ids[i] = slot < loaded.size() ? loaded[slot] : 0xFFFFFFFF;
                    const Bone& bone = getBone(ids[i]);
                    Vec position, normal;
                    if (!bone.isKnown || !positions.read(index(layout.positionType, layout.positionOffset), &position) ||
                        (hasNormals && !normals.read(index(layout.normalType, layout.normalOffset), &normal))) {
                        isGood = false;
                        return;
                    }
                    if (curved_triangles::dot(fingers[ids[i]], fingers[ids[i]]) != 0.0f) {
                        triangle.limb = fingers[ids[i]];
                    }
                    triangle.place[i] = places.find(apply(bone.toModel, position, 1.0f));
                    triangle.normal[i] = curved_triangles::normalize(apply(bone.toModel, normal, 0.0f));
                }
                for (const u32 i : {a, b, c}) {
                    piece.bytes.insert(piece.bytes.end(), next + i * layout.stride, next + (i + 1) * layout.stride);
                }
                triangles.push_back(triangle);
                matrices.push_back(ids);
                piece.count++;
            };
            switch (opcode & 0xF8) {
            case GX_TRIANGLES:
                for (u32 i = 0; i + 2 < count; i += 3) {
                    add(i, i + 1, i + 2);
                }
                break;
            case GX_TRIANGLESTRIP:
                for (u32 i = 0; i + 2 < count; i++) {
                    add(i, i + 1 + i % 2, i + 2 - i % 2); // every other one is the other way around
                }
                break;
            case GX_TRIANGLEFAN:
                for (u32 i = 1; i + 1 < count; i++) {
                    add(0, i, i + 1);
                }
                break;
            case GX_QUADS:
                for (u32 i = 0; i + 3 < count; i += 4) {
                    add(i, i + 1, i + 2);
                    add(i, i + 2, i + 3);
                }
                break;
            default:
                isGood = false;
            }
            if (!isGood) {
                return fail();
            }
            next += count * layout.stride;
        }
        return triangles.size() > firstTriangle;
    }

    // The joints of a face pull at its skin, and a curve there would get waves. Only what hangs on the skull alone, which
    // is most of a head, can bend.
    void keepFaceStraight() {
        std::unordered_map<u32, u32> uses;
        for (const std::array<u32, 3>& ids : matrices) {
            for (const u32 id : ids) {
                uses[id]++;
            }
        }
        const auto skull = std::max_element(uses.begin(), uses.end(),
                                            [](const auto& a, const auto& b) { return a.second < b.second; });
        for (size_t i = 0; i < triangles.size(); i++) {
            for (int corner = 0; corner < 3; corner++) {
                triangles[i].isStraight[corner] =
                    matrices[i][corner] != skull->first || matrices[i][(corner + 1) % 3] != skull->first;
            }
        }
    }
};

// Eyeballs lie closely behind the skin. They would come through it if they became rounder, and look surprised.
// `isTalkingHead` is set for the heads of cutscenes, whose eyes move by themselves.
std::vector<bool> findEyes(const g3d::ResMdl& model, u32 shapeCount, bool* isTalkingHead) {
    std::vector<bool> eyes(shapeCount);
    for (const char* list : {"DrawOpa", "DrawXlu"}) {
        map_mesh::forEachDraw(model, list, [&](u32 materialId, u32 shapeId) {
            const g3d::ResMat material = model.GetResMat((int)materialId);
            const char* name = material.ofs_to_ptr<char>(material.ref().name);
            for (const char* eye : {"mtEye", "mtIris", "mtWhiteEyes"}) {
                if (shapeId < shapeCount && std::strncmp(name, eye, std::strlen(eye)) == 0) {
                    eyes[shapeId] = true;
                    *isTalkingHead |= std::strcmp(eye, "mtWhiteEyes") == 0;
                }
            }
        });
    }
    return eyes;
}

std::vector<bool> findSeeThrough(const g3d::ResMdl& model, u32 shapeCount) {
    std::vector<bool> shapes(shapeCount);
    map_mesh::forEachDraw(model, "DrawXlu", [&](u32, u32 shapeId) {
        if (shapeId < shapeCount) {
            shapes[shapeId] = true;
        }
    });
    return shapes;
}

bool hasCollision() { return sColiMoverState.mFile != nullptr && sColiMoverState.hasTriTree(); }

f32 findLargestScale(const math::MTX34& world) {
    const auto getScale = [&](int axis) {
        return curved_triangles::length({world.m[0][axis], world.m[1][axis], world.m[2][axis]});
    };
    return std::max({getScale(0), getScale(1), getScale(2)});
}

// Lifts and the like, which go up and down and take the party along. Where else they go is not known.
bool isAboveOrBelowMover(const ml::CVec3& center, f32 distance) {
    for (u32 i = 0; i < sColiMoverState.mMoverCount; i++) {
        const CColiMtx& mover = sColiMoverState.mMovers[i].mtx;
        const f32 reach = distance + sColiMoverState.mMoverDefs[i].radius;
        if (std::hypot(mover.m[0][3] - center.x, mover.m[2][3] - center.z) < reach) {
            return true;
        }
    }
    return false;
}

// Whether the party cannot come near to a place of a model. Water counts too, as they can swim.
bool isOutOfReach(const math::MTX34& world, const Vec& place, f32 distance) {
    const Vec at = apply(world, place, 1.0f);
    const ml::CVec3 center(at.x, at.y, at.z);
    // The party does not get smaller with the model
    const f32 radius = distance * std::max(findLargestScale(world), 1.0f);
    if (isAboveOrBelowMover(center, radius) || ScnColi_QuerySphere(&center, SCN_COLI_SKIP_PC, 0, 0, radius) != 0) {
        return false;
    }
    const u32 kMostVolumes = 16; // the query leaves out any others
    return sColiQueryState.volumeCount < kMostVolumes;
}

Source read(const g3d::ResMdl& model, bool isScenery) {
    const u32 shapeCount = model.GetResShpNumEntries();
    Reader reader(model, isScenery ? 1e-3f : 1e-4f);
    const u32 matrixCount = model.GetResMdlInfo().GetNumPosNrmMtx();
    for (u32 i = 0; i < matrixCount; i++) {
        reader.bones.push_back(findBone(model, i));
    }
    reader.fingers = findFingers(model, matrixCount);
    reader.shapes.resize(shapeCount);
    const std::vector<bool> eyes = findEyes(model, shapeCount, &reader.isTalkingHead);
    for (u32 i = 0; i < shapeCount; i++) {
        if (!reader.read(model.GetResShp(i), eyes[i], &reader.shapes[i])) {
            reader.shapes[i].pieces.clear();
        }
    }
    if (reader.isTalkingHead) {
        reader.keepFaceStraight();
    }
    reader.isSeeThrough = findSeeThrough(model, shapeCount);
    return std::move(static_cast<Source&>(reader));
}

void build(const Source& source, Curved* curved, bool isScenery, const math::MTX34& world) {
    const std::vector<Shape>& shapes = source.shapes;
    const size_t shapeCount = shapes.size();
    curved->lists.resize(shapeCount);
    // All shapes together: a model goes on from one material to the next
    if (isScenery) { // the rest also runs on another thread
        curved->world = world;
        curved->collision = sColiFileSerial;
    }
    curved_triangles::IsOutOfReach check;
    if (isScenery && !curved->isMoving) {
        check = [&](const Vec& place, f32 distance) {
            curved->needsCollision = true;
            return hasCollision() && isOutOfReach(world, place, distance);
        };
    }
    const curved_triangles::Result result =
        curved_triangles::findCurves(source.places.positions(), source.triangles, isScenery, check);
    curved->hasLarge = result.hasLarge;
    curved->bulge = result.bulge;
    curved->rings = result.rings;
    curved->reach = result.reach;
    curved->bulges.resize(result.regionCount);
    if (!isScenery && result.bulge < 1e-5f) {
        return; // all of it is flat
    }
    const std::vector<bool>& isSeeThrough = source.isSeeThrough;
    for (size_t i = 0; i < shapeCount; i++) {
        const auto isBent = [&](const Piece& piece) {
            const auto first = result.isBent.begin() + piece.first;
            return std::find(first, first + piece.count, true) != first + piece.count;
        };
        if (std::none_of(shapes[i].pieces.begin(), shapes[i].pieces.end(), isBent)) {
            continue; // the one of the file is as good
        }
        Curved::List& list = curved->lists[i];
        for (const Piece& piece : shapes[i].pieces) {
            if (piece.isCommand) {
                list.data.insert(list.data.end(), piece.bytes.begin(), piece.bytes.end());
                continue;
            }
            curved_triangles::CurvedDraw draw(list.data, piece.format, isSeeThrough[i], ml::gpCurvedModelsHost->append);
            const u32 stride = piece.count != 0 ? (u32)(piece.bytes.size() / piece.count / 3) : 0;
            std::vector<size_t> order(piece.count);
            std::iota(order.begin(), order.end(), piece.first);
            if (isScenery) {
                draw.useRegions(ml::gpCurvedModelsHost->appendSteps, &list.steps);
                if (!isSeeThrough[i]) { // one draw for each region
                    std::stable_sort(order.begin(), order.end(),
                                     [&](size_t a, size_t b) { return result.region[a] < result.region[b]; });
                }
            }
            for (const size_t triangle : order) {
                const u8* vertex = piece.bytes.data() + (triangle - piece.first) * 3 * stride;
                const u8* const corners[3] = {vertex, vertex + stride, vertex + 2 * stride};
                if (!result.isBent[triangle]) {
                    draw.addStraight(corners, stride);
                    continue;
                }
                if (isScenery) {
                    draw.setRegion(result.region[triangle]);
                }
                const std::array<u32, 3>& matrices = source.matrices[triangle];
                draw.addCurved(corners, stride, result, triangle, source.triangles[triangle], matrices,
                               [&](int corner, const Vec& v) { return apply(source.getBone(matrices[corner]).fromModel, v, 0.0f); });
            }
            draw.end();
        }
    }
}

// The map model can be drawn before its collision is there, and then nothing is known to be out of reach.
bool isCollisionNew(const Curved& curved) {
    return curved.needsCollision && curved.collision != sColiFileSerial && hasCollision();
}

bool hasMoved(const Curved& curved, const math::MTX34& world, bool isAnimated) {
    return curved.hasLarge && (isAnimated || std::memcmp(&curved.world, &world, sizeof(world)) != 0);
}

// Tells models apart that were loaded to the same place one after the other.
u32 identify(const g3d::ResMdl& model) {
    const g3d::ResMdlInfoData& info = model.GetResMdlInfo().ref();
    u32 hash = 2166136261u; // FNV-1a
    const auto add = [&](u32 value) { hash = (hash ^ value) * 16777619u; };
    for (const char* letter = model.GetName(); *letter != '\0'; letter++) {
        add((u8)*letter);
    }
    add(model.ref().header.size);
    add((u32)(s32)info.vertex_size);
    add((u32)(s32)info.triangle_size);
    add(model.GetResShpNumEntries());
    return hash;
}

// Of everything in it, so that only equal ones get the same number.
u64 identify(const Source& source) {
    u64 hash = 14695981039346656037ull;
    const auto add = [&](u64 value) {
        hash = (hash ^ value) * 1099511628211ull;
        hash ^= hash >> 32;
    };
    const auto addNumbers = [&](const f32* numbers, size_t count) {
        for (size_t i = 0; i < count; i++) {
            u32 bits;
            std::memcpy(&bits, &numbers[i], sizeof(bits));
            add(bits);
        }
    };
    const auto addVec = [&](const Vec& v) {
        for (const f32 number : {v.x, v.y, v.z}) {
            addNumbers(&number, 1);
        }
    };
    const auto addBytes = [&](const std::vector<u8>& bytes) {
        add(bytes.size());
        for (size_t i = 0; i < bytes.size(); i += sizeof(u64)) {
            u64 value = 0;
            std::memcpy(&value, bytes.data() + i, std::min(bytes.size() - i, sizeof(value)));
            add(value);
        }
    };
    add(source.places.positions().size());
    for (const Vec& position : source.places.positions()) {
        addVec(position);
    }
    add(source.triangles.size());
    for (size_t i = 0; i < source.triangles.size(); i++) {
        const curved_triangles::Triangle& triangle = source.triangles[i];
        for (int corner = 0; corner < 3; corner++) {
            add((u64)triangle.place[corner] << 32 | source.matrices[i][corner]);
            addVec(triangle.normal[corner]);
            add(triangle.isStraight[corner]);
        }
        addVec(triangle.limb);
        add(triangle.isRigid | triangle.isSteady << 1 | triangle.isFlat << 2);
    }
    add(source.bones.size());
    for (const Bone& bone : source.bones) { // the other matrix is already in the places
        addNumbers(&bone.fromModel.m[0][0], 12);
    }
    add(source.shapes.size());
    for (size_t i = 0; i < source.shapes.size(); i++) {
        add(source.isSeeThrough[i]);
        add(source.shapes[i].pieces.size());
        for (const Piece& piece : source.shapes[i].pieces) {
            addBytes(piece.bytes);
            add(piece.format);
            add(piece.first);
            add(piece.count);
            add(piece.isCommand);
        }
    }
    return hash;
}

// The party comes along to each map, and many people of a town have the same body. It takes some milliseconds to build
// one, so a group that appears at once would hold up the picture. Until it is done, a character is drawn as it is in the
// file. In tests nothing may depend on how fast another thread is.
std::shared_ptr<Character> findCharacter(const g3d::ResMdl& model) {
    struct Kept {
        std::shared_ptr<Character> character;
        u64 lastUse = 0;
    };
    static std::unordered_map<u64, Kept> s_kept;
    static u64 s_uses = 0;
    const size_t kMostKept = 128; // about 0.1 MB each
    const auto source = std::make_shared<const Source>(read(model, false));
    Kept& kept = s_kept[identify(*source)];
    kept.lastUse = ++s_uses;
    if (kept.character == nullptr) {
        kept.character = std::make_shared<Character>();
        const auto finish = [source, waiting = std::weak_ptr(kept.character)] {
            if (const auto character = waiting.lock()) { // else nobody needs it any more
                build(*source, &character->curved, false, {});
                character->isDone.store(true, std::memory_order_release);
            }
        };
        if (monado::steady_frames::isOn()) {
            finish();
        } else {
            static BackgroundWork& s_work = *new BackgroundWork; // never ends, so leaving the game does not wait for it
            s_work.add(finish);
        }
    }
    const std::shared_ptr<Character> found = kept.character;
    if (s_kept.size() > kMostKept) {
        s_kept.erase(std::min_element(s_kept.begin(), s_kept.end(), [](const auto& a, const auto& b) {
            return a.second.lastUse < b.second.lastUse;
        }));
    }
    return found;
}

// For nw4r::g3d::gpGetCurvedListOf.
const void* getListOf(const g3d::ResMdl& model, const g3d::ResShp& shape, u32* size) {
    if (!monado::config::getSmoothModels()) {
        return nullptr;
    }
    const auto found = s_models.find(model.ptr());
    if (found == s_models.end() || found->second.drawn == nullptr) {
        return nullptr;
    }
    Curved& curved = *found->second.drawn;
    const u32 id = shape.ref().id;
    if (id >= curved.lists.size() || curved.lists[id].data.empty()) {
        return nullptr;
    }
    Curved::List& list = curved.lists[id];
    for (const auto& [offset, region] : list.steps) {
        list.data[offset] = ml::gpCurvedModelsHost->findSteps(curved.bulges[region]);
    }
    *size = (u32)list.data.size();
    return list.data.data();
}

} // namespace

// A model that is released is only deleted after the frame. Until then another one may have been loaded to its place, and
// must not get its lists.
void add(const CScnItemModelNw4r* model) {
    Model& entry = s_models[model->mResMdl.ptr()];
    const u32 content = identify(model->mResMdl);
    if (entry.content != content) {
        const u32 users = entry.users;
        entry = {};
        entry.users = users;
        entry.content = content;
    }
    entry.users++;
}

void remove(const CScnItemModelNw4r* model) {
    const auto found = s_models.find(model->mResMdl.ptr());
    if (found != s_models.end() && --found->second.users == 0) {
        s_models.erase(found);
    }
}

void expectCharacter(const CScnItemModelNw4r* model) {
    if (ml::gpCurvedModelsHost == nullptr || !monado::config::getSmoothModels()) {
        return;
    }
    const auto found = s_models.find(model->mResMdl.ptr());
    if (found != s_models.end() && found->second.asModel == nullptr) {
        found->second.asModel = findCharacter(model->mResMdl);
    }
}

void prepare(CScn* scene, CScnItemModelNw4r* model, bool isPicture) {
    if (ml::gpCurvedModelsHost == nullptr || !monado::config::getSmoothModels()) {
        return;
    }
    const auto found = s_models.find(model->mResMdl.ptr());
    if (found == s_models.end()) {
        return;
    }
    found->second.drawn = nullptr;
    const ml::LitDraws draws = model->getLitDraws();
    const bool isScenery = draws == ml::LitDraws::SCENERY || draws == ml::LitDraws::METAL_SCENERY;
    if (draws != ml::LitDraws::MODEL && draws != ml::LitDraws::METAL_MODEL && !isScenery) {
        return;
    }
    g3d::gpGetCurvedListOf = getListOf;
    if (!isScenery) {
        expectCharacter(model); // if nobody has before
        // None if the setting has just been switched off, which the window does at any time
        if (found->second.asModel == nullptr || !found->second.asModel->isDone.load(std::memory_order_acquire)) {
            return;
        }
    }
    Curved& curved = isScenery ? found->second.asScenery : found->second.asModel->curved;
    const math::MTX34& world = *model->mScnMdl->GetMtxPtr(g3d::ScnObj::MTX_WORLD);
    const bool isAnimated = model->mScnMdl->GetAnmObjChr() != nullptr; // moves its parts
    if (isScenery && curved.isPrepared && (isCollisionNew(curved) || hasMoved(curved, world, isAnimated))) {
        const bool isMoving = curved.isMoving || hasMoved(curved, world, isAnimated);
        curved = {};
        curved.isMoving = isMoving;
    }
    if (isScenery && !curved.isPrepared) {
        curved.isMoving |= isAnimated;
        build(read(model->mResMdl, true), &curved, isScenery, world);
        curved.isPrepared = true;
    }
    const ml::CVec3 eye = scene->getCameraMtx(-1)->getTranslation();
    const f32 zoom = scene->findCamera(-1)->mProjMtx2.mtx[1][1];
    const auto getScale = [&](int axis) {
        return curved_triangles::length({world.m[0][axis], world.m[1][axis], world.m[2][axis]});
    };
    if (isScenery && curved_triangles::isScaledTooFar(curved.reach, findLargestScale(world))) {
        return;
    }
    found->second.drawn = &curved;
    if (isScenery) { // the map is all around the camera, so each region has steps of its own
        math::MTX34 toModel;
        math::MTX34Inv(&toModel, &world);
        const Vec from = apply(toModel, {eye.x, eye.y, eye.z}, 1.0f);
        const ml::CMat34& camera = *scene->getCameraMtx(-1);
        const Vec forward = apply(toModel, {-camera.m[0][2], -camera.m[1][2], -camera.m[2][2]}, 0.0f);
        const auto& projection = scene->findCamera(-1)->mProjMtx2.mtx;
        const f32 slope = std::hypot(1.0f / projection[0][0], 1.0f / projection[1][1]);
        // In a shadow or a reflection a few steps are enough to look round
        const f32 mostUnseen = isPicture ? 0.0f : 0.002f / (zoom * 0.5f);
        curved_triangles::findBulges(curved.rings, {from, curved_triangles::normalize(forward), slope}, mostUnseen,
                                     &curved.bulges);
        for (f32& bulge : curved.bulges) {
            bulge *= zoom * 0.5f;
        }
        return;
    }
    const ml::CVec3& center = model->mBound.mCenter;
    const f32 distance = curved_triangles::length({center.x - eye.x, center.y - eye.y, center.z - eye.z});
    // Of its closest part
    const f32 closest = std::max(distance - model->mBound.mRadius, 0.5f);
    ml::gpCurvedModelsHost->setBulge(curved.bulge * getScale(1) * zoom * 0.5f / closest);
}

} // namespace curved_models
