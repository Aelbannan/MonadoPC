#include <nw4r/g3d.h>
#include <nw4r/ut.h>

#include <revolution/BASE.h>

#include <algorithm>
#ifdef TARGET_PC
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>
#endif

namespace nw4r {
namespace g3d {
namespace detail {

G3DState::IndMtxOp *GetIndMtxOp(ResMat mat, ResNode node, ResShp shp) {
    if (!mat.IsValid() || !shp.IsValid()) {
        return NULL;
    }

    ResMatMisc misc = mat.GetResMatMisc();

    ResMatMiscData::IndirectMethod method[GX_ITM_2 - GX_ITM_0 + 1];
    s8 lightRef[GX_ITM_2 - GX_ITM_0 + 1];

    misc.GetIndirectTexMtxCalcMethod(GX_ITM_0, &method[GX_ITM_0 - 1], &lightRef[GX_ITM_0 - 1]);

    misc.GetIndirectTexMtxCalcMethod(GX_ITM_1, &method[GX_ITM_1 - 1], &lightRef[GX_ITM_1 - 1]);

    misc.GetIndirectTexMtxCalcMethod(GX_ITM_2, &method[GX_ITM_2 - 1], &lightRef[GX_ITM_2 - 1]);

    if (method[GX_ITM_0 - 1] == ResMatMiscData::WARP && method[GX_ITM_1 - 1] == ResMatMiscData::WARP &&
        method[GX_ITM_2 - 1] == ResMatMiscData::WARP) {
        return NULL;
    }

    bool nrmMtxInit = false;
    math::MTX34 nrmMtx;

    u32 i;

    G3DState::IndMtxOp &rOp = *G3DState::GetIndMtxOp();
    rOp.Reset();

    for (i = 0; i < GX_ITM_2 - GX_ITM_0 + 1; i++) {
        GXIndTexMtxID id = static_cast<GXIndTexMtxID>(i + 1);

        if (method[i] == ResMatMiscData::WARP) {
            continue;
        }

        if (!nrmMtxInit) {
            nrmMtxInit = true;

            if (shp.ptr()->curMtxIdx >= 0) {
                if (shp.ptr()->curMtxIdx == node.GetMtxID()) {
                    const math::MTX33 *pViewNrm = G3DState::GetViewNrmMtxPtr(shp.ptr()->curMtxIdx);

                    nrmMtx._00 = pViewNrm->_00;
                    nrmMtx._01 = pViewNrm->_01;
                    nrmMtx._02 = pViewNrm->_02;

                    nrmMtx._10 = pViewNrm->_10;
                    nrmMtx._11 = pViewNrm->_11;
                    nrmMtx._12 = pViewNrm->_12;

                    nrmMtx._20 = pViewNrm->_20;
                    nrmMtx._21 = pViewNrm->_21;
                    nrmMtx._22 = pViewNrm->_22;
                } else {
                    ResMdl mdl = mat.GetParent();

                    int shpNodeID = mdl.GetResMdlInfo().GetNodeIDFromMtxID(shp.ptr()->curMtxIdx);

                    ResNode shpNode = mdl.GetResNode(shpNodeID);

                    const math::MTX34 invModelMtx = shpNode.ref().invModelMtx;
                    const math::MTX34 modelMtx = node.ref().modelMtx;
                    math::MTX34Mult(&nrmMtx, &invModelMtx, &modelMtx);

                    const math::MTX33 *pViewNrm = G3DState::GetViewNrmMtxPtr(shp.ptr()->curMtxIdx);

                    // clang-format off
                    math::MTX34 viewNrm34(
                        pViewNrm->_00, pViewNrm->_01, pViewNrm->_02, 0.0f,
                        pViewNrm->_10, pViewNrm->_11, pViewNrm->_12, 0.0f,
                        pViewNrm->_20, pViewNrm->_21, pViewNrm->_22, 0.0f);
                    // clang-format on

                    math::MTX34Mult(&nrmMtx, &viewNrm34, &nrmMtx);
                }

                nrmMtx._03 = nrmMtx._13 = nrmMtx._23 = 0.0f;

                math::VEC3 col0(nrmMtx._00, nrmMtx._10, nrmMtx._20);
                math::VEC3Normalize(&col0, &col0);
                nrmMtx._00 = col0.x;
                nrmMtx._10 = col0.y;
                nrmMtx._20 = col0.z;

                math::VEC3 col1(nrmMtx._01, nrmMtx._11, nrmMtx._21);
                math::VEC3Normalize(&col1, &col1);
                nrmMtx._01 = col1.x;
                nrmMtx._11 = col1.y;
                nrmMtx._21 = col1.z;

                math::VEC3 col2(nrmMtx._02, nrmMtx._12, nrmMtx._22);
                math::VEC3Normalize(&col2, &col2);
                nrmMtx._02 = col2.x;
                nrmMtx._12 = col2.y;
                nrmMtx._22 = col2.z;

            } else {
                math::MTX34Copy(&nrmMtx, G3DState::GetCameraMtxPtr());
            }
        }

        const LightObj *pLight = G3DState::GetLightObj(lightRef[i]);

        if (pLight != NULL && pLight->IsEnable()) {
            math::VEC3 lightVec;

            if (pLight->IsSpotLight()) {
                pLight->GetLightDir(&lightVec);

                if (lightVec.x == 0.0f && lightVec.y == 0.0f && lightVec.z == 0.0f) {
                    pLight->GetLightPos(&lightVec);
                    lightVec = -lightVec;
                    math::VEC3Normalize(&lightVec, &lightVec);
                }
            } else if (pLight->IsDiffuseLight()) {
                pLight->GetLightPos(&lightVec);
                lightVec = -lightVec;
                math::VEC3Normalize(&lightVec, &lightVec);
            } else {
                math::VEC3 H;
                pLight->GetLightDir(&H);

                lightVec.x = -2.0f * H.z * H.x;
                lightVec.y = -2.0f * H.z * H.y;
                lightVec.z = -2.0f * H.z * H.z + 1.0f;
                math::VEC3Normalize(&lightVec, &lightVec);
            }

            rOp.SetNrmMapMtx(id, &lightVec, &nrmMtx, method[i]);
        } else {
            rOp.SetNrmMapMtx(id, NULL, &nrmMtx, method[i]);
        }
    }

    return &rOp;
}

} // namespace detail

#ifdef TARGET_PC
namespace {

ShapeCullFrustum sShapeCullFrustum;
bool sDepthOnlyShadowPass = false;

struct ShapeLocalBounds {
    math::VEC3 center;
    math::VEC3 halfExtent;
    bool valid = false;
};

struct CachedModelBounds {
    u32 fileSize = 0;
    u32 numShp = 0;
    u32 numVtxPos = 0;
    const void* firstVtxPosData = nullptr;
    std::vector<ShapeLocalBounds> shapes;
};

std::unordered_map<const ResMdlData*, CachedModelBounds> sModelBoundsCache;

f32 readVtxPosComp(const u8* data, GXCompType type, int comp) {
    switch (type) {
    case GX_F32:
        return static_cast<f32>(reinterpret_cast<const be_f32*>(data)[comp]);
    case GX_S16:
        return static_cast<f32>(static_cast<s16>(reinterpret_cast<const be_s16*>(data)[comp]));
    case GX_U16:
        return static_cast<f32>(static_cast<u16>(reinterpret_cast<const be_u16*>(data)[comp]));
    case GX_S8:
        return static_cast<f32>(reinterpret_cast<const s8*>(data)[comp]);
    case GX_U8:
        return static_cast<f32>(data[comp]);
    default:
        return 0.0f;
    }
}

void computeModelShapeBounds(const ResMdl& mdl, CachedModelBounds& out) {
    const u32 numShp = mdl.GetResShpNumEntries();
    const u32 numVtxPos = mdl.GetResVtxPosNumEntries();
    out.fileSize = mdl.ref().header.size;
    out.numShp = numShp;
    out.numVtxPos = numVtxPos;
    out.firstVtxPosData = numVtxPos > 0 ? mdl.GetResVtxPos(0).GetData() : nullptr;
    out.shapes.assign(numShp, ShapeLocalBounds{});

    std::vector<u32> posRefCount(numVtxPos, 0);
    for (u32 s = 0; s < numShp; s++) {
        const int idPos = mdl.GetResShp(s).ref().idVtxPosition;
        if (idPos >= 0 && static_cast<u32>(idPos) < numVtxPos) {
            posRefCount[idPos]++;
        }
    }

    for (u32 s = 0; s < numShp; s++) {
        const ResShp shp = mdl.GetResShp(s);
        if (!shp.IsValid() || shp.ref().curMtxIdx < 0) {
            continue;
        }
        const int idPos = shp.ref().idVtxPosition;
        if (idPos < 0 || static_cast<u32>(idPos) >= numVtxPos) {
            continue;
        }
        const ResVtxPos vtxPos = mdl.GetResVtxPos(idPos);
        if (!vtxPos.IsValid()) {
            continue;
        }
        const ResVtxPosData& info = vtxPos.ref();
        const GXCompType type = info.tp;
        if (info.cmpcnt != GX_POS_XYZ ||
            (type != GX_F32 && type != GX_S16 && type != GX_U16 && type != GX_S8 && type != GX_U8)) {
            continue;
        }
        const u32 numPos = vtxPos.GetNumVtxPos();
        if (numPos == 0) {
            continue;
        }
        const f32 scale = type == GX_F32 ? 1.0f : (1.0f / static_cast<f32>(1u << info.frac));
        const u8* base = static_cast<const u8*>(vtxPos.GetData());
        const u8 stridePos = info.stride;

        f32 minX = std::numeric_limits<f32>::max();
        f32 minY = minX, minZ = minX;
        f32 maxX = -minX, maxY = -minX, maxZ = -minX;
        bool hasVerts = false;
        bool ok = true;

        auto expandVert = [&](u32 idx) {
            if (idx >= numPos) {
                ok = false;
                return;
            }
            const u8* ptr = base + idx * stridePos;
            const f32 x = readVtxPosComp(ptr, type, 0) * scale;
            const f32 y = readVtxPosComp(ptr, type, 1) * scale;
            const f32 z = readVtxPosComp(ptr, type, 2) * scale;
            if (x < minX) minX = x;
            if (y < minY) minY = y;
            if (z < minZ) minZ = z;
            if (x > maxX) maxX = x;
            if (y > maxY) maxY = y;
            if (z > maxZ) maxZ = z;
            hasVerts = true;
        };

        if (posRefCount[idPos] == 1) {
            // Fast path: exclusive ResVtxPos array for this shape.
            for (u32 i = 0; i < numPos; i++) {
                expandVert(i);
            }
        } else {
            // Shared ResVtxPos pool: scan the shape's primitive display list for referenced position indices.
            const u8* descriptor = shp.GetResShpPrePrim().ref().dl.vtxDescv;
            const u32 low = *reinterpret_cast<const be_u32*>(descriptor + 2);
            const u32 high = *reinterpret_cast<const be_u32*>(descriptor + GX_CP_CMD_SZ + 2);
            const u32 sizes[4] = {0, 0, 1, 2};
            u32 dlStride = 0;
            for (int i = 0; i < 9; i++) {
                dlStride += (low >> i) & 1;
            }
            const u32 posType = (low >> 9) & 3;
            const u32 posOffset = dlStride;
            if (posType != GX_INDEX8 && posType != GX_INDEX16) {
                ok = false;
            }
            for (int shift = 9; ok && shift <= 15; shift += 2) {
                const u32 t = (low >> shift) & 3;
                if (t == GX_DIRECT) {
                    ok = false;
                    break;
                }
                dlStride += sizes[t];
            }
            for (int shift = 0; ok && shift < 16; shift += 2) {
                const u32 t = (high >> shift) & 3;
                if (t == GX_DIRECT) {
                    ok = false;
                    break;
                }
                dlStride += sizes[t];
            }
            if (ok) {
                const ResTagDL tag = shp.GetPrimDLTag();
                const u8* next = tag.GetDL();
                const u8* const end = next + tag.GetCmdSize();
                while (next < end && ok) {
                    const u8 op = *next;
                    if (op == 0) {
                        next++;
                        continue;
                    }
                    if (op < 0x80 || op >= 0xC0 || end - next < 3) {
                        ok = false;
                        break;
                    }
                    const u32 count = (static_cast<u32>(next[1]) << 8) | next[2];
                    next += 3;
                    if (static_cast<u32>(end - next) < count * dlStride) {
                        ok = false;
                        break;
                    }
                    for (u32 i = 0; i < count; i++, next += dlStride) {
                        const u32 idx = posType == GX_INDEX8
                                            ? next[posOffset]
                                            : (static_cast<u32>(next[posOffset]) << 8) | next[posOffset + 1];
                        expandVert(idx);
                    }
                }
            }
        }

        if (ok && hasVerts) {
            ShapeLocalBounds& b = out.shapes[s];
            b.center = math::VEC3(0.5f * (minX + maxX), 0.5f * (minY + maxY), 0.5f * (minZ + maxZ));
            b.halfExtent = math::VEC3(0.5f * (maxX - minX), 0.5f * (maxY - minY), 0.5f * (maxZ - minZ));
            b.valid = true;
        }
    }
}

const CachedModelBounds* getModelShapeBounds(const ResMdl& mdl, const DrawResMdlReplacement* pReplacement) {
    if (!sShapeCullFrustum.active || !mdl.IsValid()) {
        return nullptr;
    }
    if (pReplacement != nullptr && !(pReplacement->flag & 1) && pReplacement->vtxPosTable != nullptr) {
        return nullptr;
    }
    const u32 numShp = mdl.GetResShpNumEntries();
    if (numShp == 0) {
        return nullptr;
    }
    const ResMdlData* key = mdl.ptr();
    const u32 fileSize = mdl.ref().header.size;
    const u32 numVtxPos = mdl.GetResVtxPosNumEntries();
    const void* firstData = numVtxPos > 0 ? mdl.GetResVtxPos(0).GetData() : nullptr;

    auto it = sModelBoundsCache.find(key);
    if (it != sModelBoundsCache.end()) {
        const CachedModelBounds& cached = it->second;
        if (cached.fileSize == fileSize && cached.numShp == numShp && cached.numVtxPos == numVtxPos &&
            cached.firstVtxPosData == firstData) {
            return &cached;
        }
    } else if (sModelBoundsCache.size() >= 256) {
        sModelBoundsCache.clear();
    }
    CachedModelBounds& entry = sModelBoundsCache[key];
    computeModelShapeBounds(mdl, entry);
    return &entry;
}

inline bool isShapeCulled(const CachedModelBounds* bounds, const math::MTX34* pViewPosMtxArray, u32 numViewMtx,
                          const ResShp& shp) {
    if (bounds == nullptr || pViewPosMtxArray == nullptr) {
        return false;
    }
    const u32 shpId = shp.ref().id;
    if (shpId >= bounds->shapes.size()) {
        return false;
    }
    const ShapeLocalBounds& b = bounds->shapes[shpId];
    if (!b.valid) {
        return false;
    }
    const int mtxId = shp.ref().curMtxIdx;
    if (mtxId < 0 || static_cast<u32>(mtxId) >= numViewMtx) {
        return false;
    }
    return !sShapeCullFrustum.intersectsAabb(pViewPosMtxArray[mtxId], b.center, b.halfExtent);
}

} // namespace

void ShapeCullFrustum::setFromProjection(const f32 (&proj)[4][4]) {
    auto setPlane = [&](int idx, f32 a, f32 b, f32 c, f32 d) {
        const f32 len = std::sqrt(a * a + b * b + c * c);
        if (len > 1e-8f) {
            const f32 inv = 1.0f / len;
            planes[idx][0] = a * inv;
            planes[idx][1] = b * inv;
            planes[idx][2] = c * inv;
            planes[idx][3] = d * inv;
        } else {
            planes[idx][0] = 0.0f;
            planes[idx][1] = 0.0f;
            planes[idx][2] = 0.0f;
            planes[idx][3] = 1.0f;
        }
    };
    setPlane(0, proj[3][0] + proj[0][0], proj[3][1] + proj[0][1], proj[3][2] + proj[0][2], proj[3][3] + proj[0][3]);
    setPlane(1, proj[3][0] - proj[0][0], proj[3][1] - proj[0][1], proj[3][2] - proj[0][2], proj[3][3] - proj[0][3]);
    setPlane(2, proj[3][0] + proj[1][0], proj[3][1] + proj[1][1], proj[3][2] + proj[1][2], proj[3][3] + proj[1][3]);
    setPlane(3, proj[3][0] - proj[1][0], proj[3][1] - proj[1][1], proj[3][2] - proj[1][2], proj[3][3] - proj[1][3]);
    setPlane(4, proj[3][0] + proj[2][0], proj[3][1] + proj[2][1], proj[3][2] + proj[2][2], proj[3][3] + proj[2][3]);
    setPlane(5, -proj[2][0], -proj[2][1], -proj[2][2], -proj[2][3]);
    active = true;
}

bool ShapeCullFrustum::intersectsAabb(const math::MTX34& m, const math::VEC3& c, const math::VEC3& e) const {
    const f32 cx = m._00 * c.x + m._01 * c.y + m._02 * c.z + m._03;
    const f32 cy = m._10 * c.x + m._11 * c.y + m._12 * c.z + m._13;
    const f32 cz = m._20 * c.x + m._21 * c.y + m._22 * c.z + m._23;
    const f32 ex = std::fabs(m._00) * e.x + std::fabs(m._01) * e.y + std::fabs(m._02) * e.z;
    const f32 ey = std::fabs(m._10) * e.x + std::fabs(m._11) * e.y + std::fabs(m._12) * e.z;
    const f32 ez = std::fabs(m._20) * e.x + std::fabs(m._21) * e.y + std::fabs(m._22) * e.z;

    for (int i = 0; i < 6; i++) {
        const f32 nx = planes[i][0];
        const f32 ny = planes[i][1];
        const f32 nz = planes[i][2];
        const f32 d = planes[i][3];
        const f32 dist = nx * cx + ny * cy + nz * cz + d;
        const f32 radius = std::fabs(nx) * ex + std::fabs(ny) * ey + std::fabs(nz) * ez;
        if (dist + radius < -1e-3f) {
            return false;
        }
    }
    return true;
}

ScopedShapeCull::ScopedShapeCull(const f32 (&proj)[4][4]) : mPrev(sShapeCullFrustum) {
    sShapeCullFrustum.setFromProjection(proj);
}

ScopedShapeCull::~ScopedShapeCull() { sShapeCullFrustum = mPrev; }

ScopedDepthOnlyShadow::ScopedDepthOnlyShadow() : mPrev(sDepthOnlyShadowPass) {
    sDepthOnlyShadowPass = true;
    detail::ResetDepthOnlyShadowState();
}

ScopedDepthOnlyShadow::~ScopedDepthOnlyShadow() {
    detail::ResetDepthOnlyShadowState();
    sDepthOnlyShadowPass = mPrev;
    G3DState::Invalidate();
}

namespace detail {
bool IsDepthOnlyShadowPass() { return sDepthOnlyShadowPass; }
} // namespace detail

void InvalidateModelShapeBounds(const ResMdlData* mdl) {
    if (mdl != nullptr) {
        sModelBoundsCache.erase(mdl);
    }
}

void ClearModelShapeBoundsCache() {
    sModelBoundsCache.clear();
}
#endif

namespace {

void SetupDraw1Mat1ShpSwap(Draw1Mat1ShpSwap *pSwap, DrawResMdlReplacement *pReplacement, u32 id) {
    if (pReplacement->texObjDataArray != NULL) {
        pSwap->texObj = ResTexObj(&pReplacement->texObjDataArray[id]);
    } else {
        pSwap->texObj = ResTexObj(NULL);
    }

    if (pReplacement->tlutObjDataArray != NULL) {
        pSwap->tlutObj = ResTlutObj(&pReplacement->tlutObjDataArray[id]);
    } else {
        pSwap->tlutObj = ResTlutObj(NULL);
    }

    if (pReplacement->texSrtDataArray != NULL) {
        pSwap->texSrt = ResTexSrt(&pReplacement->texSrtDataArray[id]);
    } else {
        pSwap->texSrt = ResTexSrt(NULL);
    }

    if (pReplacement->chanDataArray != NULL) {
        pSwap->chan = ResMatChan(&pReplacement->chanDataArray[id]);
    } else {
        pSwap->chan = ResMatChan(NULL);
    }

    if (pReplacement->genModeDataArray != NULL) {
        pSwap->genMode = ResGenMode(&pReplacement->genModeDataArray[id]);
    } else {
        pSwap->genMode = ResGenMode(NULL);
    }

    if (pReplacement->matMiscDataArray != NULL) {
        pSwap->misc = ResMatMisc(&pReplacement->matMiscDataArray[id]);
    } else {
        pSwap->misc = ResMatMisc(NULL);
    }

    if (pReplacement->pixDLArray != NULL) {
        pSwap->pix = ResMatPix(&pReplacement->pixDLArray[id]);
    } else {
        pSwap->pix = ResMatPix(NULL);
    }

    if (pReplacement->tevColorDLArray != NULL) {
        pSwap->tevColor = ResMatTevColor(&pReplacement->tevColorDLArray[id]);
    } else {
        pSwap->tevColor = ResMatTevColor(NULL);
    }

    if (pReplacement->indMtxAndScaleDLArray != NULL) {
        pSwap->indMtxAndScale = ResMatIndMtxAndScale(&pReplacement->indMtxAndScaleDLArray[id]);
    } else {
        pSwap->indMtxAndScale = ResMatIndMtxAndScale(NULL);
    }

    if (pReplacement->texCoordGenDLArray != NULL) {
        pSwap->texCoordGen = ResMatTexCoordGen(&pReplacement->texCoordGenDLArray[id]);
    } else {
        pSwap->texCoordGen = ResMatTexCoordGen(NULL);
    }

    if (pReplacement->tevDataArray != NULL) {
        pSwap->tev = ResTev(&pReplacement->tevDataArray[id]);
    } else {
        pSwap->tev = ResTev(NULL);
    }

    if (pReplacement->flag & 1) {
        pSwap->vtxPosTable = NULL;
        pSwap->vtxNrmTable = NULL;
        pSwap->vtxClrTable = NULL;
    } else {
        pSwap->vtxPosTable = pReplacement->vtxPosTable;
        pSwap->vtxNrmTable = pReplacement->vtxNrmTable;
        pSwap->vtxClrTable = pReplacement->vtxClrTable;
    }
}

inline bool FrontToBack(const detail::workmem::MdlZ &rLhs, const detail::workmem::MdlZ &rRhs) {
    if (rLhs.priority < rRhs.priority) {
        return true;
    }

    if (rLhs.priority > rRhs.priority) {
        return false;
    }

    if (rLhs.Z > rRhs.Z) {
        return true;
    }

    return false;
}

inline bool BackToFront(const detail::workmem::MdlZ &rLhs, const detail::workmem::MdlZ &rRhs) {
    if (rLhs.priority < rRhs.priority) {
        return true;
    }

    if (rLhs.priority > rRhs.priority) {
        return false;
    }

    if (rLhs.Z < rRhs.Z) {
        return true;
    }

    if (rLhs.Z == rRhs.Z && rLhs.matID < rRhs.matID) {
        return true;
    }

    return false;
}

void DrawResMdlLoop(const ResMdl mdl, const u8 *pByteCode, u32 drawMode,
                    const math::MTX34 *pViewPosMtxArray, u32 numViewMtx, const void *pBounds) {
    u8 c;

    ResMat mat;
    ResMat prevMat;

    ResShp shp;
    ResNode node;

    u32 ctrl = DRAW1MAT1SHP_CTRL_NOPPCSYNC;

    if (drawMode & RESMDL_DRAWMODE_FORCE_LIGHTOFF) {
        ctrl |= DRAW1MAT1SHP_CTRL_FORCE_LIGHTOFF;
    }

    if (drawMode & RESMDL_DRAWMODE_IGNORE_MATERIAL) {
        ctrl |= RESMDL_DRAWMODE_NOPPCSYNC;
    }

#ifdef TARGET_PC
    const CachedModelBounds *bounds = static_cast<const CachedModelBounds *>(pBounds);
    const bool depthOnly = detail::IsDepthOnlyShadowPass();
#endif

    for (; (c = *pByteCode) != ResByteCodeData::END; pByteCode += sizeof(ResByteCodeData::DrawParams)) {
        const ResByteCodeData::DrawParams *pDrawCmd =
            reinterpret_cast<const ResByteCodeData::DrawParams *>(pByteCode);

        node = mdl.GetResNode(pDrawCmd->nodeIdHi << 8 | pDrawCmd->nodeIdLo);
        shp = mdl.GetResShp(pDrawCmd->shpIdHi << 8 | pDrawCmd->shpIdLo);

        if (node.IsVisible() && shp.IsVisible()) {
            mat = mdl.GetResMat(pDrawCmd->matIdHi << 8 | pDrawCmd->matIdLo);
#ifdef TARGET_PC
            if (gpDrawInPlaceOf != NULL && gpDrawInPlaceOf(mat, shp)) {
                continue;
            }
            if (isShapeCulled(bounds, pViewPosMtxArray, numViewMtx, shp)) {
                continue;
            }
            const u32 itemCtrl = (!depthOnly && mat == prevMat) ? (ctrl | RESMDL_DRAWMODE_NOPPCSYNC) : ctrl;
            Draw1Mat1ShpDirectly(
                mat, shp, NULL, NULL, itemCtrl, NULL,
                depthOnly ? NULL : detail::GetIndMtxOp(mat, node, shp)
            );
#else
            Draw1Mat1ShpDirectly(
                mat, shp, NULL, NULL, mat == prevMat ? ctrl | RESMDL_DRAWMODE_NOPPCSYNC : ctrl, NULL,
                detail::GetIndMtxOp(mat, node, shp)
            );
#endif

            prevMat = mat;
        }
    }
}

void DrawResMdlLoop(const ResMdl mdl, const u8 *pByteCode, DrawResMdlReplacement *pReplacement, u32 drawMode,
                    const math::MTX34 *pViewPosMtxArray, u32 numViewMtx, const void *pBounds) {
    u8 c;

    ResMat mat;
    ResMat prevMat;

    ResShp shp;
    ResNode node;

    Draw1Mat1ShpSwap swap;

    u32 ctrl = DRAW1MAT1SHP_CTRL_NOPPCSYNC;

    if (drawMode & RESMDL_DRAWMODE_FORCE_LIGHTOFF) {
        ctrl |= DRAW1MAT1SHP_CTRL_FORCE_LIGHTOFF;
    }

    if (drawMode & RESMDL_DRAWMODE_IGNORE_MATERIAL) {
        ctrl |= RESMDL_DRAWMODE_NOPPCSYNC;
    }

#ifdef TARGET_PC
    const CachedModelBounds *bounds = static_cast<const CachedModelBounds *>(pBounds);
    const bool depthOnly = detail::IsDepthOnlyShadowPass();
#endif

    for (; (c = *pByteCode) != ResByteCodeData::END; pByteCode += sizeof(ResByteCodeData::DrawParams)) {
        const ResByteCodeData::DrawParams *pDrawCmd =
            reinterpret_cast<const ResByteCodeData::DrawParams *>(pByteCode);

        node = mdl.GetResNode(pDrawCmd->nodeIdHi << 8 | pDrawCmd->nodeIdLo);
        shp = mdl.GetResShp(pDrawCmd->shpIdHi << 8 | pDrawCmd->shpIdLo);

        bool visible;
        // @bug Replacement pointer not validated
        if (pReplacement->visArray != NULL) {
            visible = pReplacement->visArray[node.GetID()] != 0;
        } else {
            visible = node.IsVisible();
        }

        if (visible && shp.IsVisible()) {
            mat = mdl.GetResMat(pDrawCmd->matIdHi << 8 | pDrawCmd->matIdLo);
#ifdef TARGET_PC
            if (gpDrawInPlaceOf != NULL && gpDrawInPlaceOf(mat, shp)) {
                continue;
            }
            if (isShapeCulled(bounds, pViewPosMtxArray, numViewMtx, shp)) {
                continue;
            }
#endif

            SetupDraw1Mat1ShpSwap(&swap, pReplacement, mat.GetID());

#ifdef TARGET_PC
            const u32 itemCtrl = (!depthOnly && mat == prevMat) ? (ctrl | RESMDL_DRAWMODE_NOPPCSYNC) : ctrl;
            Draw1Mat1ShpDirectly(
                mat, shp, NULL, NULL, itemCtrl, &swap,
                depthOnly ? NULL : detail::GetIndMtxOp(mat, node, shp)
            );
#else
            Draw1Mat1ShpDirectly(
                mat, shp, NULL, NULL, mat == prevMat ? ctrl | RESMDL_DRAWMODE_NOPPCSYNC : ctrl, &swap,
                detail::GetIndMtxOp(mat, node, shp)
            );
#endif

            prevMat = mat;
        }
    }
}

void DrawResMdlLoop(const ResMdl mdl, const detail::workmem::MdlZ *pMdlZArray, u32 numMdlZ, u32 drawMode,
                    const math::MTX34 *pViewPosMtxArray, u32 numViewMtx, const void *pBounds) {
    u32 i;

    ResMat mat;
    ResMat prevMat;

    ResShp shp;
    ResNode node;

    u32 ctrl = DRAW1MAT1SHP_CTRL_NOPPCSYNC;

    if (drawMode & RESMDL_DRAWMODE_FORCE_LIGHTOFF) {
        ctrl |= DRAW1MAT1SHP_CTRL_FORCE_LIGHTOFF;
    }

    if (drawMode & RESMDL_DRAWMODE_IGNORE_MATERIAL) {
        ctrl |= RESMDL_DRAWMODE_NOPPCSYNC;
    }

#ifdef TARGET_PC
    const CachedModelBounds *bounds = static_cast<const CachedModelBounds *>(pBounds);
    const bool depthOnly = detail::IsDepthOnlyShadowPass();
#endif

    for (i = 0; i < numMdlZ; i++) {
        const detail::workmem::MdlZ &rMdlZ = pMdlZArray[i];

        shp = mdl.GetResShp(rMdlZ.shpID);
        if (shp.IsVisible()) {
            mat = mdl.GetResMat(rMdlZ.matID);
#ifdef TARGET_PC
            if (gpDrawInPlaceOf != NULL && gpDrawInPlaceOf(mat, shp)) {
                continue;
            }
            if (isShapeCulled(bounds, pViewPosMtxArray, numViewMtx, shp)) {
                continue;
            }
#endif
            node = mdl.GetResNode(rMdlZ.nodeID);

#ifdef TARGET_PC
            const u32 itemCtrl = (!depthOnly && mat == prevMat) ? (ctrl | RESMDL_DRAWMODE_NOPPCSYNC) : ctrl;
            Draw1Mat1ShpDirectly(
                mat, shp, NULL, NULL, itemCtrl, NULL,
                depthOnly ? NULL : detail::GetIndMtxOp(mat, node, shp)
            );
#else
            Draw1Mat1ShpDirectly(
                mat, shp, NULL, NULL, mat == prevMat ? ctrl | RESMDL_DRAWMODE_NOPPCSYNC : ctrl, NULL,
                detail::GetIndMtxOp(mat, node, shp)
            );
#endif
            prevMat = mat;
        }
    }
}

void DrawResMdlLoop(
    const ResMdl mdl, const detail::workmem::MdlZ *pMdlZArray, u32 numMdlZ, DrawResMdlReplacement *pReplacement,
    u32 drawMode, const math::MTX34 *pViewPosMtxArray, u32 numViewMtx, const void *pBounds
) {
    u32 i;

    ResMat mat;
    ResMat prevMat;

    ResShp shp;
    ResNode node;

    Draw1Mat1ShpSwap swap;

    u32 ctrl = DRAW1MAT1SHP_CTRL_NOPPCSYNC;

    if (drawMode & RESMDL_DRAWMODE_FORCE_LIGHTOFF) {
        ctrl |= DRAW1MAT1SHP_CTRL_FORCE_LIGHTOFF;
    }

    if (drawMode & RESMDL_DRAWMODE_IGNORE_MATERIAL) {
        ctrl |= RESMDL_DRAWMODE_NOPPCSYNC;
    }

#ifdef TARGET_PC
    const CachedModelBounds *bounds = static_cast<const CachedModelBounds *>(pBounds);
    const bool depthOnly = detail::IsDepthOnlyShadowPass();
#endif

    for (i = 0; i < numMdlZ; i++) {
        const detail::workmem::MdlZ &rMdlZ = pMdlZArray[i];

        shp = mdl.GetResShp(rMdlZ.shpID);
        if (shp.IsVisible()) {
            mat = mdl.GetResMat(rMdlZ.matID);
#ifdef TARGET_PC
            if (gpDrawInPlaceOf != NULL && gpDrawInPlaceOf(mat, shp)) {
                continue;
            }
            if (isShapeCulled(bounds, pViewPosMtxArray, numViewMtx, shp)) {
                continue;
            }
#endif
            node = mdl.GetResNode(rMdlZ.nodeID);

            SetupDraw1Mat1ShpSwap(&swap, pReplacement, mat.GetID());
#ifdef TARGET_PC
            const u32 itemCtrl = (!depthOnly && mat == prevMat) ? (ctrl | RESMDL_DRAWMODE_NOPPCSYNC) : ctrl;
            Draw1Mat1ShpDirectly(
                mat, shp, NULL, NULL, itemCtrl, &swap,
                depthOnly ? NULL : detail::GetIndMtxOp(mat, node, shp)
            );
#else
            Draw1Mat1ShpDirectly(
                mat, shp, NULL, NULL, mat == prevMat ? ctrl | RESMDL_DRAWMODE_NOPPCSYNC : ctrl, &swap,
                detail::GetIndMtxOp(mat, node, shp)
            );
#endif
            prevMat = mat;
        }
    }
}

detail::workmem::MdlZ *SetUpMdlZ(
    u32 *pNumMdlZ, const ResMdl mdl, const math::MTX34 *pViewPosMtxArray, const u8 *pByteCode,
    DrawResMdlReplacement *pReplacement
) {
    u16 nodeID;
    u8 c;
    u32 mdlZNum = 0;
    ResNode node;
    u32 mtxID;

    u32 viewMtxNum = mdl.GetResMdlInfo().GetNumViewMtx();
    detail::workmem::MdlZ *pMdlZArray = detail::workmem::GetMdlZTemporary();

    for (; (c = *pByteCode) != ResByteCodeData::END; pByteCode += sizeof(ResByteCodeData::DrawParams)) {
        const ResByteCodeData::DrawParams *pDrawCmd =
            reinterpret_cast<const ResByteCodeData::DrawParams *>(pByteCode);

        nodeID = pDrawCmd->nodeIdHi << 8 | pDrawCmd->nodeIdLo;
        node = mdl.GetResNode(nodeID);

        bool visible;
        if (pReplacement == NULL || pReplacement->visArray == NULL) {
            visible = node.IsVisible();
        } else {
            visible = pReplacement->visArray[node.GetID()] != 0;
        }

        if (!visible) {
            continue;
        }

        detail::workmem::MdlZ &rMdlZ = pMdlZArray[mdlZNum];

        rMdlZ.nodeID = nodeID;
        rMdlZ.matID = pDrawCmd->matIdHi << 8 | pDrawCmd->matIdLo;
        rMdlZ.shpID = pDrawCmd->shpIdHi << 8 | pDrawCmd->shpIdLo;

        mtxID = node.GetMtxID();
        if (mtxID < viewMtxNum) {
            rMdlZ.Z = pViewPosMtxArray[mtxID]._23;
        } else {
            rMdlZ.Z = 0.f;
        }

        rMdlZ.priority = pDrawCmd->priority;

        mdlZNum++;
    }

    *pNumMdlZ = mdlZNum;
    return pMdlZArray;
}

} // namespace

void DrawResMdlDirectly(
    const ResMdl mdl, const math::MTX34 *pViewPosMtxArray, const math::MTX33 *pViewNrmMtxArray,
    const math::MTX34 *pViewEnvMtxArray, const u8 *pByteCodeOpa, const u8 *pByteCodeXlu,
    DrawResMdlReplacement *pReplacement, u32 drawMode
) {
    G3DState::SetViewPosNrmMtxArray(pViewPosMtxArray, pViewNrmMtxArray, pViewEnvMtxArray);

    if (!(drawMode & RESMDL_DRAWMODE_NOPPCSYNC)) {
        ut::LC::QueueWait(0);
        PPCSync();
    }

    const u32 numViewMtx = mdl.GetResMdlInfo().GetNumViewMtx();
#ifdef TARGET_PC
    const void *pBounds = getModelShapeBounds(mdl, pReplacement);
#else
    const void *pBounds = NULL;
#endif

    if (pByteCodeOpa != NULL) {
        if (drawMode & RESMDL_DRAWMODE_SORT_OPA_Z) {
            u32 numMdlZ;
            detail::workmem::MdlZ *pMdlZArray = SetUpMdlZ(&numMdlZ, mdl, pViewPosMtxArray, pByteCodeOpa, pReplacement);

            std::sort(pMdlZArray, pMdlZArray + numMdlZ, FrontToBack);

            if (pReplacement != NULL) {
                DrawResMdlLoop(mdl, pMdlZArray, numMdlZ, pReplacement, drawMode, pViewPosMtxArray, numViewMtx, pBounds);
            } else {
                DrawResMdlLoop(mdl, pMdlZArray, numMdlZ, drawMode, pViewPosMtxArray, numViewMtx, pBounds);
            }
        } else if (pReplacement != NULL) {
            DrawResMdlLoop(mdl, pByteCodeOpa, pReplacement, drawMode, pViewPosMtxArray, numViewMtx, pBounds);
        } else {
            DrawResMdlLoop(mdl, pByteCodeOpa, drawMode, pViewPosMtxArray, numViewMtx, pBounds);
        }
    }

    if (pByteCodeXlu != NULL) {
        if (drawMode & RESMDL_DRAWMODE_SORT_XLU_Z) {
            u32 numMdlZ;
            detail::workmem::MdlZ *pMdlZArray = SetUpMdlZ(&numMdlZ, mdl, pViewPosMtxArray, pByteCodeXlu, pReplacement);

            std::sort(pMdlZArray, pMdlZArray + numMdlZ, BackToFront);

            if (pReplacement != NULL) {
                DrawResMdlLoop(mdl, pMdlZArray, numMdlZ, pReplacement, drawMode, pViewPosMtxArray, numViewMtx, pBounds);
            } else {
                DrawResMdlLoop(mdl, pMdlZArray, numMdlZ, drawMode, pViewPosMtxArray, numViewMtx, pBounds);
            }
        } else if (pReplacement != NULL) {
            DrawResMdlLoop(mdl, pByteCodeXlu, pReplacement, drawMode, pViewPosMtxArray, numViewMtx, pBounds);
        } else {
            DrawResMdlLoop(mdl, pByteCodeXlu, drawMode, pViewPosMtxArray, numViewMtx, pBounds);
        }
    }

    G3DState::SetViewPosNrmMtxArray(NULL, NULL, NULL);
}

} // namespace g3d
} // namespace nw4r
