// PC version. See CurvedObjects.hpp.

#include "CurvedObjects.hpp"

#include "LODBatch.hpp"
#include "monado/config.hpp"
#include "monado/endian.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CurvedDraw.hpp"
#include "monolib/scn/CurvedModelsHost.hpp"
#include "monolib/scn/CurvedTriangles.hpp"

#include <map>

namespace LOD {
namespace curved_objects {
namespace {

using curved_triangles::Vec;

// What one matrix moves
struct Part {
    std::vector<curved_triangles::Ring> rings;
    f32 reach = 0.0f;
    std::map<u32, std::vector<LODManager::ListPart>> lists; // by the offset of the one of the file
};
struct Object {
    std::map<u32, Part> parts; // by LodBatchCommand::mNodeMtx
};
std::map<const void*, Object> s_objects;

ml::CVec3 s_eye;
f32 s_zoom = 1.0f;

// Calls it with the display lists of all chains that one matrix moves, and the number of the chain.
template <typename Use>
void forEachBatch(LodDrawObject* object, const Use& use) {
    for (int chain = 0; chain < 3; chain++) {
        const u8* next = object->getData<u8>(object->mCommandOffsets[chain]);
        for (int i = 0; i < object->mCommandCounts[chain]; i++) {
            const LodCommand* command = reinterpret_cast<const LodCommand*>(next);
            const auto billboards = [&] {
                return static_cast<const LodBillboardCommand*>(command)->mCount * sizeof(LodBillboardRec);
            };
            switch (command->mType) { // as in sLodDrawCommandTable
            case 0:
                use(*static_cast<const LodBatchCommand*>(command), chain);
                next += sizeof(LodNodeBatchCommand);
                break;
            case 3:
                next += sizeof(LodSwingBatchCommand);
                break;
            case 1:
            case 2:
                next += sizeof(LodNodeBillboardCommand) + billboards();
                break;
            default:
                next += sizeof(LodSwingBillboardCommand) + billboards();
                break;
            }
        }
    }
}

struct Normals {
    const u8* data = nullptr;
    u32 count = 0;

    explicit Normals(LodDrawObject* object) {
        if (object->mNrmOffset != 0) {
            data = object->getData<u8>(object->mNrmOffset);
            count = object->getArraySize(object->mNrmOffset) / LodNormalStride;
        }
    }
    bool read(u32 index, Vec* out) const {
        if (index >= count) {
            return false;
        }
        const u8* from = data + index * LodNormalStride;
        const auto get = [&](int i) {
            return LodNormalStride == 6 ? (f32)monado::be_load<s16>(from + 2 * i) / 16384.0f : monado::be_load<f32>(from + 4 * i);
        };
        *out = curved_triangles::normalize({get(0), get(1), get(2)});
        return true;
    }
};

struct Batch {
    const LodBatchCommand* command;
    bool isSeeThrough;
    std::vector<BatchCorner> corners;
    size_t first; // of its triangles
};

struct Mesh {
    curved_triangles::Places places{1e-3f};
    std::vector<curved_triangles::Triangle> triangles;
    std::vector<Batch> batches;

    void add(Batch batch, const BatchLayout& layout, const Normals& normals) {
        batch.first = triangles.size();
        for (size_t i = 0; i + 2 < batch.corners.size(); i += 3) {
            curved_triangles::Triangle& triangle = triangles.emplace_back();
            triangle.isRigid = true;
            triangle.isFlat = !layout.hasNormals;
            for (int k = 0; k < 3; k++) {
                const BatchCorner& corner = batch.corners[i + k];
                triangle.place[k] = places.find({corner.place.x, corner.place.y, corner.place.z});
                triangle.isFlat |= layout.hasNormals &&
                                   !normals.read(layout.readIndex(corner.data, layout.normalOffset), &triangle.normal[k]);
            }
        }
        batches.push_back(std::move(batch));
    }
};

std::vector<u8> makeList(const Batch& batch, const Mesh& mesh, const curved_triangles::Result& result, u32 stride) {
    std::vector<u8> list;
    curved_triangles::CurvedDraw draw(list, GX_VTXFMT0, batch.isSeeThrough, ml::gpCurvedModelsHost->append);
    for (size_t i = 0; i + 2 < batch.corners.size(); i += 3) {
        const u8* const corners[3] = {batch.corners[i].data, batch.corners[i + 1].data, batch.corners[i + 2].data};
        const size_t triangle = batch.first + i / 3;
        if (!result.isBent[triangle]) {
            draw.addStraight(corners, stride);
            continue;
        }
        draw.addCurved(corners, stride, result, triangle, mesh.triangles[triangle], {}, [](int, const Vec& v) { return v; });
    }
    draw.end();
    return list;
}

Object build(LodDrawObject* object) {
    std::map<u32, Mesh> meshes;
    const Normals normals(object);
    forEachBatch(object, [&](const LodBatchCommand& command, int chain) {
        const BatchLayout layout(command);
        if (!layout.isKnown || layout.positionOffset != 0) { // or each corner has a matrix of its own
            return;
        }
        std::vector<BatchCorner> corners = readBatch(object, command, nullptr);
        if (!corners.empty()) {
            meshes[command.mNodeMtx].add({&command, chain == 1, std::move(corners), 0}, layout, normals);
        }
    });

    Object built;
    for (const auto& [matrix, mesh] : meshes) {
        // All of them together: a step goes on from one material to the next
        const curved_triangles::Result result = curved_triangles::findCurves(mesh.places.positions(), mesh.triangles, true);
        Part part;
        part.rings = result.rings;
        part.reach = result.reach;
        for (const Batch& batch : mesh.batches) {
            const auto first = result.isBent.begin() + batch.first;
            const auto last = first + batch.corners.size() / 3;
            if (std::find(first, last, true) != last) {
                part.lists[batch.command->mDisplayListOffset] =
                    makeListParts(makeList(batch, mesh, result, BatchLayout(*batch.command).stride));
            }
        }
        if (!part.lists.empty()) {
            built.parts.emplace(matrix, std::move(part));
        }
    }
    return built;
}

// From the space of a part of the object that is drawn now
ml::CMat34 findWorldMatrix(LodDrawObject* object, u32 nodeMatrix) {
    if (object->mFlags & LodDrawObject::FLAG_HAS_NODES) {
        const LodNode* nodes = object->getData<LodNode>(object->mRecordOffset);
        for (int i = 0; i < object->mRecordCount; i++) {
            if ((nodes[i].mFlags & LodNode::FLAG_DRAWN) && nodes[i].mMtxSlot == nodeMatrix) {
                ml::CMat34 matrix;
                ml::CMat34::mul(matrix, LodNodeMtxs[i], LodElemMtx);
                return matrix;
            }
        }
    }
    return LodElemMtx;
}

} // namespace

void setScene(CScn* scene) {
    if (ml::gpCurvedModelsHost == nullptr || !monado::config::getSmoothModels()) {
        return;
    }
    s_eye = scene->getCameraMtx(-1)->getTranslation();
    s_zoom = scene->findCamera(-1)->mProjMtx2.mtx[1][1];
}

const std::vector<LODManager::ListPart>* find(LodDrawObject* object, const LodBatchCommand& batch) {
    if (ml::gpCurvedModelsHost == nullptr || !monado::config::getSmoothModels()) {
        return nullptr;
    }
    auto found = s_objects.find(object);
    if (found == s_objects.end()) {
        found = s_objects.emplace(object, build(object)).first;
    }
    const auto part = found->second.parts.find(batch.mNodeMtx);
    if (part == found->second.parts.end()) {
        return nullptr;
    }
    const auto list = part->second.lists.find(batch.mDisplayListOffset);
    if (list == part->second.lists.end()) {
        return nullptr;
    }
    ml::CMat34 toObject = findWorldMatrix(object, batch.mNodeMtx);
    const auto& m = toObject.mtx;
    const f32 scale = std::max({curved_triangles::length({m[0][0], m[1][0], m[2][0]}),
                                curved_triangles::length({m[0][1], m[1][1], m[2][1]}),
                                curved_triangles::length({m[0][2], m[1][2], m[2][2]})});
    if (curved_triangles::isScaledTooFar(part->second.reach, scale)) {
        return nullptr;
    }
    PSMTXInverse(toObject.mtx, toObject.mtx);
    const ml::CVec3 eye = toObject * s_eye;
    const f32 bulge = curved_triangles::findLargestBulge(part->second.rings, {eye.x, eye.y, eye.z});
    // From far away nobody sees a difference to the one of the file, which is faster
    return ml::gpCurvedModelsHost->setBulge(bulge * s_zoom * 0.5f) ? &list->second : nullptr;
}

void forget(const void* from, size_t size) {
    s_objects.erase(s_objects.lower_bound(from), s_objects.lower_bound((const u8*)from + size));
}

void forgetAll() { s_objects.clear(); }

} // namespace curved_objects
} // namespace LOD
