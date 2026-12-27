// See DetailedFace.hpp. For the PC version only.

#include "DetailedFace.hpp"

#include "CScnItemModelNw4r.hpp"
#include "monolib/scn/CScn.hpp"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>

namespace {

using namespace nw4r;

constexpr u32 kMaxNodes = 256;
constexpr float kDegrees = 3.14159265f / 180.0f;

// How far the lower lids turn to close an eye, from the motions of the cutscenes
constexpr float kLowerLidDegrees = -8.0f;
// Of the way, in a frame
constexpr float kLidSpeed = 0.5f;
// The chin of a detailed face opens this far in the cutscenes.
constexpr float kMaxChinDegrees = 25.0f;

float getBlinkTarget(const CMdlAnmEye& eye) {
    switch (eye.mBlinkStep) {
    case CMdlAnmEye::BLINK_STEP_HALF_CLOSED:
        return 0.5f;
    case CMdlAnmEye::BLINK_STEP_CLOSED:
        return 1.0f;
    default:
        return 0.0f;
    }
}

// How far the jaw of the head is open, against how it was modeled.
float getJawDegrees(const g3d::ResMdl& model, const math::MTX34* matrices) {
    const g3d::ResNode jaw = model.GetResNode("JUjaw");
    if (!jaw.IsValid() || !jaw.GetParentNode().IsValid()) {
        return 0.0f;
    }
    math::MTX34 inverse, local;
    if (math::MTX34Inv(&inverse, &matrices[jaw.GetParentNode().GetMtxID()]) == 0) {
        return 0.0f;
    }
    math::MTX34Mult(&local, &inverse, &matrices[jaw.GetMtxID()]);
    const float degrees = std::atan2(local.m[1][0], local.m[0][0]) / kDegrees - jaw.GetRotate().z;
    return std::clamp(std::remainder(degrees, 360.0f), 0.0f, kMaxChinDegrees);
}

} // namespace

void poseDetailedFace(CScnItemModelNw4r* face, math::MTX34* matrices) {
    const g3d::ResMdl model = face->getResMdl();
    const u32 count = std::min(model.GetResNodeNumEntries(), kMaxNodes);

    const auto* head = static_cast<const CScnItemModelNw4r*>(face->mOwner);
    const float step = kLidSpeed * face->mParent->getFrameDelta();
    const float change = getBlinkTarget(head->mAnmEye) - face->mLidClosure;
    face->mLidClosure += std::clamp(change, -step, step);
    const float jawDegrees = getJawDegrees(model, matrices);

    std::bitset<kMaxNodes> shared;
    for (u32 i = 0; i < face->mOwnerNodeMtxCount; i += 2) {
        const auto index = static_cast<u32>(face->mOwnerNodeMtx[i + 1] - matrices);
        if (index < kMaxNodes) {
            shared.set(index);
        }
    }

    // Parents come before their children.
    for (u32 i = 0; i < count; i++) {
        const g3d::ResNode node = model.GetResNode(i);
        const u32 index = node.GetMtxID();
        const g3d::ResNode parent = node.GetParentNode();
        if (index >= kMaxNodes || shared.test(index) || !parent.IsValid()) {
            continue;
        }

        const char* name = node.GetName();
        math::VEC3 rotate = node.GetRotate();
        if (std::strncmp(name, "JUeyA_", 6) == 0) {
            rotate.z += face->mUpperLidDegrees * face->mLidClosure;
        } else if (std::strncmp(name, "JUeyB_", 6) == 0) {
            rotate.z += kLowerLidDegrees * face->mLidClosure;
        } else if (std::strcmp(name, "JUjawH") == 0) {
            rotate.z += jawDegrees;
        }

        const math::VEC3 scale = node.GetScale();
        const math::VEC3 translate = node.GetTranslate();
        math::MTX34 local;
        math::MTX34RotXYZDeg(&local, rotate.x, rotate.y, rotate.z);
        math::MTX34Scale(&local, &local, &scale);
        local.m[0][3] = translate.x;
        local.m[1][3] = translate.y;
        local.m[2][3] = translate.z;
        math::MTX34Mult(&matrices[index], &matrices[parent.GetMtxID()], &local);
    }
}
