// PC version. See CurvedModels.hpp.

#include "CurvedModels.hpp"

#include "CScnItemModelNw4r.hpp"
#include "monado/config.hpp"
#include "monado/endian.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CurvedModelsHost.hpp"
#include "monolib/scn/CurvedTriangles.hpp"
#include "monolib/scn/MapMesh.hpp"
#include "monolib/scn/ModelLighting.hpp"

#include <nw4r/g3d.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_map>
#include <vector>

using namespace nw4r;

namespace curved_models {
namespace {

using curved_triangles::Vec;

// The resource of one or more models
struct Curved {
    u32 users = 0;
    u32 content = 0; // see identify()
    bool isPrepared = false;
    f32 bulge = 0.0f;
    std::vector<std::vector<u8>> lists; // of each shape, empty for those that stay as they are
};
std::unordered_map<const void*, Curved> s_models;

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

struct Reader {
    const g3d::ResMdl& model;
    curved_triangles::Places places;
    std::vector<curved_triangles::Triangle> triangles;
    std::vector<std::array<u32, 3>> matrices; // of the corners of each triangle
    std::vector<Bone> bones;
    std::vector<Vec> fingers; // of each matrix
    bool isTalkingHead = false;

    const Bone& getBone(u32 matrixId) {
        static const Bone unknown;
        return matrixId < bones.size() ? bones[matrixId] : unknown;
    }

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

u32 pack(f32 a, f32 b) { return curved_triangles::toHalf(a) | (u32)curved_triangles::toHalf(b) << 16; }

// The corners of a draw that go somewhere else, each from where its matrix has it
struct Moves {
    static constexpr u32 MAX = 511; // as in AuroraCurve
    std::map<std::pair<u32, u32>, u32> numbers; // of a place and a matrix
    std::vector<u32> words;

    // From 1 on, or 0 for one that stays
    u32 find(u32 place, u32 matrixId, const Vec& move, Reader& reader) {
        if (curved_triangles::dot(move, move) == 0.0f) {
            return 0;
        }
        const auto [it, isNew] = numbers.try_emplace({place, matrixId}, (u32)numbers.size() + 1);
        if (isNew) {
            const Vec by = apply(reader.getBone(matrixId).fromModel, move, 0.0f);
            words.push_back(pack(by.x, by.y));
            words.push_back(pack(by.z, 0.0f));
        }
        return it->second;
    }
};

// 18 half floats and a word
void appendCurves(std::vector<u32>& out, Moves& moves, const curved_triangles::Result& result, size_t triangle,
                  Reader& reader) {
    const curved_triangles::Curves& curves = result.curves[triangle];
    const std::array<u32, 3>& matrices = reader.matrices[triangle];
    const u32(&places)[3] = reader.triangles[triangle].place;
    static const int kCorners[] = {0, 1, 1, 2, 2, 0};
    u16 halves[18];
    for (int i = 0; i < 6; i++) {
        const int corner = kCorners[i];
        const Vec fromStart = result.moves[places[corner]] + curves.handle[i];
        const Vec handle = apply(reader.getBone(matrices[corner]).fromModel, fromStart, 0.0f);
        halves[i * 3] = curved_triangles::toHalf(handle.x);
        halves[i * 3 + 1] = curved_triangles::toHalf(handle.y);
        halves[i * 3 + 2] = curved_triangles::toHalf(handle.z);
    }
    for (int i = 0; i < 18; i += 2) {
        out.push_back(halves[i] | (u32)halves[i + 1] << 16);
    }
    u32 corners = curves.reversed;
    for (int i = 0; i < 3; i++) {
        corners |= moves.find(places[i], matrices[i], result.moves[places[i]], reader) << (3 + 9 * i);
    }
    out.push_back(corners);
}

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

void build(const g3d::ResMdl& model, Curved* curved) {
    const u32 shapeCount = model.GetResShpNumEntries();
    curved->lists.resize(shapeCount);

    Reader reader{model, curved_triangles::Places(1e-4f), {}, {}, {}};
    const u32 matrixCount = model.GetResMdlInfo().GetNumPosNrmMtx();
    for (u32 i = 0; i < matrixCount; i++) {
        reader.bones.push_back(findBone(model, i));
    }
    reader.fingers = findFingers(model, matrixCount);
    std::vector<Shape> shapes(shapeCount);
    const std::vector<bool> eyes = findEyes(model, shapeCount, &reader.isTalkingHead);
    for (u32 i = 0; i < shapeCount; i++) {
        if (!reader.read(model.GetResShp(i), eyes[i], &shapes[i])) {
            shapes[i].pieces.clear();
        }
    }
    if (reader.isTalkingHead) {
        reader.keepFaceStraight();
    }
    // All shapes together: a model goes on from one material to the next
    const curved_triangles::Result result = curved_triangles::findCurves(reader.places.positions(), reader.triangles);
    curved->bulge = result.bulge;
    if (result.bulge < 1e-5f) {
        return; // all of it is flat
    }
    std::vector<u32> curves;
    for (u32 i = 0; i < shapeCount; i++) {
        for (const Piece& piece : shapes[i].pieces) {
            if (piece.isCommand) {
                curved->lists[i].insert(curved->lists[i].end(), piece.bytes.begin(), piece.bytes.end());
                continue;
            }
            curves.clear();
            Moves moves;
            for (size_t triangle = piece.first; triangle < piece.first + piece.count; triangle++) {
                appendCurves(curves, moves, result, triangle, reader);
            }
            if (moves.numbers.size() > Moves::MAX) { // never seen: the shape stays as it is
                curved->lists[i].clear();
                break;
            }
            if (piece.count != 0) {
                ml::gpCurvedModelsHost->append(curved->lists[i], piece.format, piece.bytes, curves, moves.words, (u32)piece.count);
            }
        }
    }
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

// For nw4r::g3d::gpGetCurvedListOf.
const void* getListOf(const g3d::ResMdl& model, const g3d::ResShp& shape, u32* size) {
    if (!monado::config::getSmoothModels()) {
        return nullptr;
    }
    const auto found = s_models.find(model.ptr());
    if (found == s_models.end() || !found->second.isPrepared) {
        return nullptr;
    }
    const u32 id = shape.ref().id;
    if (id >= found->second.lists.size() || found->second.lists[id].empty()) {
        return nullptr;
    }
    const std::vector<u8>& list = found->second.lists[id];
    *size = (u32)list.size();
    return list.data();
}

} // namespace

// A model that is released is only deleted after the frame. Until then another one may have been loaded to its place, and
// must not get its lists.
void add(const CScnItemModelNw4r* model) {
    Curved& curved = s_models[model->mResMdl.ptr()];
    const u32 content = identify(model->mResMdl);
    if (curved.content != content) {
        const u32 users = curved.users;
        curved = {};
        curved.users = users;
        curved.content = content;
    }
    curved.users++;
}

void remove(const CScnItemModelNw4r* model) {
    const auto found = s_models.find(model->mResMdl.ptr());
    if (found != s_models.end() && --found->second.users == 0) {
        s_models.erase(found);
    }
}

void prepare(CScn* scene, CScnItemModelNw4r* model) {
    if (ml::gpCurvedModelsHost == nullptr || !monado::config::getSmoothModels()) {
        return;
    }
    const ml::LitDraws draws = model->getLitDraws();
    if (draws != ml::LitDraws::MODEL && draws != ml::LitDraws::METAL_MODEL) {
        return;
    }
    const auto found = s_models.find(model->mResMdl.ptr());
    if (found == s_models.end()) {
        return;
    }
    Curved& curved = found->second;
    if (!curved.isPrepared) {
        g3d::gpGetCurvedListOf = getListOf;
        build(model->mResMdl, &curved);
        curved.isPrepared = true;
    }
    const math::MTX34& world = *model->mScnMdl->GetMtxPtr(g3d::ScnObj::MTX_WORLD);
    const f32 scale = curved_triangles::length({world.m[0][1], world.m[1][1], world.m[2][1]});
    const ml::CVec3 eye = scene->getCameraMtx(-1)->getTranslation();
    const ml::CVec3& center = model->mBound.mCenter;
    const f32 distance = curved_triangles::length({center.x - eye.x, center.y - eye.y, center.z - eye.z});
    // Of its closest part
    const f32 closest = std::max(distance - model->mBound.mRadius, 0.5f);
    const f32 zoom = scene->findCamera(-1)->mProjMtx2.mtx[1][1];
    ml::gpCurvedModelsHost->setBulge(curved.bulge * scale * zoom * 0.5f / closest);
}

} // namespace curved_models
