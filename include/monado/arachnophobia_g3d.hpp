#pragma once

// nw4r/g3d helper for Arachnophobia Mode's HideLegs option. Kept separate from arachnophobia.hpp so
// pure classification helpers remain stdlib-only and directly unit-testable.

#include "monado/arachnophobia.hpp"

#include <nw4r/g3d/g3d_calcworld.h>
#include <nw4r/g3d/res/g3d_resmdl.h>
#include <nw4r/g3d/res/g3d_resnode.h>
#include <nw4r/math/math_types.h>

#include <cstring>

namespace monado {
namespace arachnophobia {

inline constexpr u32 kMaxTempMatrices = 256;

// Copies all world matrices (GetNumPosNrmMtx, which includes blend-source bones beyond GetNumViewMtx)
// into outMtx/outAttr, collapses leg bone matrices into JUsp's world position (zero rotation/scale),
// and re-runs CalcSkinning so any hip-blended vertices tuck cleanly inside the body.
// Returns true if outMtx/outAttr should be used for CalcView.
inline bool prepareHiddenLegMatrices(const nw4r::g3d::ResMdl mdl, const nw4r::math::MTX34* srcMtx,
                                     const u32* srcAttr, const u8* byteCodeMix,
                                     nw4r::math::MTX34* outMtx, u32* outAttr) {
    const u32 numMtx = mdl.GetResMdlInfo().GetNumPosNrmMtx();
    if (srcMtx == nullptr || srcAttr == nullptr || byteCodeMix == nullptr || numMtx == 0 ||
        numMtx > kMaxTempMatrices) {
        return false;
    }

    std::memcpy(outMtx, srcMtx, numMtx * sizeof(nw4r::math::MTX34));
    std::memcpy(outAttr, srcAttr, numMtx * sizeof(u32));

    // Collapse leg vertices to JUsp's world position (the center of the torso).
    float cx = outMtx[0].m[0][3];
    float cy = outMtx[0].m[1][3];
    float cz = outMtx[0].m[2][3];
    nw4r::g3d::ResNode torso = mdl.GetResNode("JUsp");
    if (torso.IsValid()) {
        const u32 torsoMtx = torso.GetMtxID();
        if (torsoMtx < numMtx) {
            cx = outMtx[torsoMtx].m[0][3];
            cy = outMtx[torsoMtx].m[1][3];
            cz = outMtx[torsoMtx].m[2][3];
        }
    }

    bool collapsedAny = false;
    const u32 nodeCount = mdl.GetResNodeNumEntries();
    for (u32 i = 0; i < nodeCount; i++) {
        nw4r::g3d::ResNode node = mdl.GetResNode(i);
        if (!isLegNodeName(node.GetName())) {
            continue;
        }
        const u32 mtxId = node.GetMtxID();
        if (mtxId < numMtx) {
            nw4r::math::MTX34& m = outMtx[mtxId];
            m.m[0][0] = 0.0f; m.m[0][1] = 0.0f; m.m[0][2] = 0.0f; m.m[0][3] = cx;
            m.m[1][0] = 0.0f; m.m[1][1] = 0.0f; m.m[1][2] = 0.0f; m.m[1][3] = cy;
            m.m[2][0] = 0.0f; m.m[2][1] = 0.0f; m.m[2][2] = 0.0f; m.m[2][3] = cz;
            collapsedAny = true;
        }
    }

    if (collapsedAny) {
        nw4r::g3d::CalcSkinning(outMtx, outAttr, mdl, byteCodeMix);
    }
    return collapsedAny;
}

} // namespace arachnophobia
} // namespace monado
