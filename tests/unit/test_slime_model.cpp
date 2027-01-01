// The model of the friendly slime (assets/arachnophobia/friendly_slime.brres): whether g3d finds what FriendlySlime.cpp
// draws, and whether its bones are where SlimeRig.cpp puts them.

#include "scn/SlimeRig.hpp"
#include "test_support.hpp"

#include <nw4r/g3d/res/g3d_resfile.h>
#include <nw4r/g3d/res/g3d_resmat.h>
#include <nw4r/g3d/res/g3d_resmdl.h>
#include <nw4r/g3d/res/g3d_resnode.h>
#include <nw4r/g3d/res/g3d_resshp.h>
#include <nw4r/g3d/res/g3d_restex.h>

#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace nw4r::g3d;
using namespace monado::friendly_slime;

namespace {

std::vector<u32> s_file; // aligned

template <typename T>
T* at(const void* base, s32 offset) {
    return reinterpret_cast<T*>(const_cast<char*>(static_cast<const char*>(base)) + offset);
}

void* findInFile(const char* group, const char* name) {
    ResDic top(&reinterpret_cast<ResFileData*>(s_file.data())->dict.topLevel);
    void* dictionary = top[group];
    return dictionary != nullptr ? ResDic(dictionary)[name] : nullptr;
}

ResMdlData* getModel() { return static_cast<ResMdlData*>(findInFile("3DModels(NW4R)", "friendly_slime")); }

ResNodeData* findNode(const char* name) {
    ResMdlData* mdl = getModel();
    return static_cast<ResNodeData*>(ResDic(at<void>(mdl, mdl->toResNodeDic))[name]);
}

void testFile() {
    const auto* header = reinterpret_cast<const ResFileData*>(s_file.data());
    CHECK(std::memcmp(header, "bres", 4) == 0);
    CHECK(header->fileHeader.fileSize == getModelFile().size);
    ResMdlData* mdl = getModel();
    if (mdl == nullptr) {
        CHECK_NOTE(false, "no model");
        std::exit(test::finish("slime_model"));
    }
    CHECK(mdl->revision == 11);
    for (const char* name : {"NodeTree", "NodeMix", "DrawOpa", "DrawXlu"}) {
        CHECK_NOTE(ResDic(at<void>(mdl, mdl->toResByteCodeDic))[name] != nullptr, name);
    }
    CHECK(ResDic(at<void>(mdl, mdl->toResByteCodeDic))["Nothing"] == nullptr);
    for (const char* name : HAT_NODE_NAMES) {
        CHECK_NOTE(findNode(name) != nullptr, name);
    }
}

// Each material has its textures in the file, and a combiner.
void testMaterials() {
    ResMdlData* mdl = getModel();
    for (const char* name : {"skin", "feet", "leaves", "crown", "cheeks", "eyes", "mouth"}) {
        auto* material = static_cast<ResMatData*>(ResDic(at<void>(mdl, mdl->toResMatDic))[name]);
        CHECK_NOTE(material != nullptr, name);
        if (material == nullptr) {
            continue;
        }
        CHECK_NOTE(at<char>(material, material->name) == std::string(name), name);
        CHECK_NOTE(material->numResTexPlttInfo == material->genMode.nTexGens, name);
        CHECK_NOTE(at<ResTevData>(material, material->toResTevData)->nStages == material->genMode.nTevs, name);
        auto* textures = at<ResTexPlttInfoData>(material, material->toResTexPlttInfo);
        for (u32 i = 0; i < material->numResTexPlttInfo; i++) {
            const char* texture = at<char>(&textures[i], textures[i].nameTex);
            auto* data = static_cast<ResTexData*>(findInFile("Textures(NW4R)", texture));
            CHECK_NOTE(data != nullptr && data->revision == 3 && std::memcmp(data, "TEX0", 4) == 0, texture);
        }
    }
}

// A slime that stands still has all its bones where the model has them at rest. Otherwise it would be bent.
void testRestPose() {
    for (const Hat hat : {Hat::DROP, Hat::LEAVES, Hat::CROWN}) {
        SlimeMotion motion;
        motion.body = {0.0f, MIDDLE, 0.0f};
        motion.feet[0].place = {0.165f, 0.0f, 0.0f};
        motion.feet[1].place = {-0.165f, 0.0f, 0.0f};
        motion.age = 0.0f;
        const auto bones = getBones(motion, hat);
        for (int i = 0; i < BONE_COUNT; i++) {
            const ResNodeData* node = findNode(BONE_NAMES[i]);
            CHECK_NOTE(node != nullptr, BONE_NAMES[i]);
            if (node == nullptr) {
                continue;
            }
            const nw4r::math::MTX34 rest = node->modelMtx;
            const Vec3 off = bones[static_cast<size_t>(i)].origin - Vec3{rest.m[0][3], rest.m[1][3], rest.m[2][3]};
            // The model has the leaves on a body without the little top that is below them
            const bool isOnTop = i == BONE_HAT || i == BONE_LEAF_L || i == BONE_LEAF_R;
            const float higher = !isOnTop ? 0.0f : hat == Hat::DROP ? 0.25f : hat == Hat::LEAVES ? 0.05f : 0.0f;
            // Its feet are turned outwards a little
            const float tolerance = i == BONE_FOOT_L || i == BONE_FOOT_R ? 0.01f : 0.001f;
            CHECK_NOTE(length(off - Vec3{0.0f, higher, 0.0f}) < tolerance, BONE_NAMES[i]);
            const nw4r::math::MTX34 back = node->invModelMtx;
            CHECK_NOTE(std::fabs(back.m[1][3] + rest.m[1][3]) < 1e-5f, BONE_NAMES[i]);
        }
    }
}

// The mixes of bones: each is of bones that are there, and its weights are 1 together.
void testWeights() {
    ResMdlData* mdl = getModel();
    const u32 count = mdl->info.numViewMtx;
    const u32 boneCount = ResDic(at<void>(mdl, mdl->toResNodeDic)).GetNumData();
    const u8* code = static_cast<const u8*>(ResDic(at<void>(mdl, mdl->toResByteCodeDic))["NodeMix"]);
    std::set<u32> targets, prepared;
    while (*code != ResByteCodeData::END) {
        const u32 first = static_cast<u32>(code[1] << 8 | code[2]);
        if (*code == ResByteCodeData::EVPMTX) {
            prepared.insert(first);
            code += sizeof(ResByteCodeData::EvpMtxParams);
            continue;
        }
        CHECK(*code == ResByteCodeData::WEIGHT);
        const int number = code[3];
        code += sizeof(ResByteCodeData::WeightParams);
        float sum = 0.0f;
        for (int i = 0; i < number; i++, code += sizeof(ResByteCodeData::WeightEntry)) {
            CHECK(prepared.count(static_cast<u32>(code[0] << 8 | code[1])) == 1);
            const u32 bits = static_cast<u32>(code[2]) << 24 | code[3] << 16 | code[4] << 8 | code[5];
            float weight;
            std::memcpy(&weight, &bits, sizeof(weight));
            sum += weight;
        }
        CHECK(std::fabs(sum - 1.0f) < 1e-5f);
        CHECK(first >= boneCount && first < count);
        targets.insert(first);
    }
    CHECK(targets.size() == count - boneCount);
}

// The commands of each mesh: only such as it may have, no more matrices at once than fit, and as many corners as it says.
void testMeshes() {
    ResMdlData* mdl = getModel();
    ResDic shapes(at<void>(mdl, mdl->toResShpDic));
    CHECK(shapes.GetNumData() == 10);
    for (u32 i = 0; i < shapes.GetNumData(); i++) {
        auto* shape = static_cast<ResShpData*>(shapes[static_cast<int>(i)]);
        const u8* code = at<u8>(&shape->tagPrimDL, shape->tagPrimDL.toDL);
        const u8* end = code + shape->tagPrimDL.cmdSize;
        const bool hasTextureMatrix = (shape->vcdBitmap & 1 << GX_VA_TEX1MTXIDX) != 0;
        u32 corners = 0;
        std::set<u32> loaded;
        while (code < end) {
            if (*code == 0) {
                code++;
            } else if (*code == 0x20 || *code == 0x28 || *code == 0x30) {
                CHECK(static_cast<u32>(code[1] << 8 | code[2]) < mdl->info.numViewMtx);
                if (*code == 0x20) {
                    loaded.insert((code[3] << 8 | code[4]) & 0xFFF);
                }
                code += 5;
            } else if (*code == 0x98) {
                const u32 number = static_cast<u32>(code[1] << 8 | code[2]);
                code += 3;
                for (u32 n = 0; n < number; n++) {
                    CHECK(loaded.count(code[0] * 4u) == 1); // the first row of a matrix that is there
                    code += (hasTextureMatrix ? 2 : 1) + 5 * 2;
                }
                corners += number;
            } else {
                CHECK_NOTE(false, "an unknown command");
                return;
            }
        }
        CHECK(loaded.size() <= 10);
        CHECK(corners == shape->numVtx && corners > 0);
    }
}

} // namespace

int main() {
    const ModelFile file = getModelFile();
    s_file.resize(file.size / 4 + 1);
    std::memcpy(s_file.data(), file.data, file.size);
    testFile();
    testMaterials();
    testRestPose();
    testWeights();
    testMeshes();
    return test::finish("slime_model");
}
