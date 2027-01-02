#ifndef NW4R_G3D_DRAW_H
#define NW4R_G3D_DRAW_H
#include <nw4r/types_nw4r.h>

#include <nw4r/g3d/res/g3d_resmat.h>
#include <nw4r/g3d/res/g3d_resmdl.h>
#include <nw4r/g3d/res/g3d_resnode.h>
#include <nw4r/g3d/res/g3d_resshp.h>

#include <nw4r/math.h>

namespace nw4r {
namespace g3d {

// Forward declarations
namespace G3DState {
class IndMtxOp;
} // namespace G3DState

namespace detail {

G3DState::IndMtxOp* GetIndMtxOp(ResMat mat, ResNode node, ResShp shp);

} // namespace detail

struct DrawResMdlReplacement {
    u32 flag;                                   // at 0x0
    u8* visArray;                               // at 0x4
    ResTexObjData* texObjDataArray;             // at 0x8
    ResTlutObjData* tlutObjDataArray;           // at 0xC
    ResTexSrtData* texSrtDataArray;             // at 0x10
    ResChanData* chanDataArray;                 // at 0x14
    ResGenModeData* genModeDataArray;           // at 0x18
    ResMatMiscData* matMiscDataArray;           // at 0x1C
    ResPixDL* pixDLArray;                       // at 0x20
    ResTevColorDL* tevColorDLArray;             // at 0x24
    ResIndMtxAndScaleDL* indMtxAndScaleDLArray; // at 0x28
    ResTexCoordGenDL* texCoordGenDLArray;       // at 0x2C
    ResTevData* tevDataArray;                   // at 0x30
    ResVtxPosData** vtxPosTable;                // at 0x34
    ResVtxNrmData** vtxNrmTable;                // at 0x38
    ResVtxClrData** vtxClrTable;                // at 0x3C
};

void DrawResMdlDirectly(const ResMdl mdl, const math::MTX34* pViewPosMtxArray,
                        const math::MTX33* pViewNrmMtxArray,
                        const math::MTX34* pViewEnvMtxArray,
                        const u8* pByteCodeOpa, const u8* pByteCodeXlu,
                        DrawResMdlReplacement* pReplacement, u32 drawMode);

#ifdef TARGET_PC
// Asked before a shape of a model is drawn. If it returns true it has drawn something in its place.
inline bool (*gpDrawInPlaceOf)(const ResMat mat, const ResShp shp) = nullptr;

// Per-shape view-space frustum culling for DrawResMdlDirectly (extracted from the active GX 4x4 projection matrix).
struct ShapeCullFrustum {
    f32 planes[6][4];
    bool active = false;

    void setFromProjection(const f32 (&proj)[4][4]);
    bool intersectsAabb(const math::MTX34& viewMtx, const math::VEC3& center,
                        const math::VEC3& halfExtent) const;
};

class ScopedShapeCull {
public:
    explicit ScopedShapeCull(const f32 (&proj)[4][4]);
    ~ScopedShapeCull();
    ScopedShapeCull(const ScopedShapeCull&) = delete;
    ScopedShapeCull& operator=(const ScopedShapeCull&) = delete;

private:
    ShapeCullFrustum mPrev;
};

// Depth-only shadow pass hint: skips full material/texture/TEV/lighting setup for opaque non-alpha-tested shapes.
class ScopedDepthOnlyShadow {
public:
    ScopedDepthOnlyShadow();
    ~ScopedDepthOnlyShadow();
    ScopedDepthOnlyShadow(const ScopedDepthOnlyShadow&) = delete;
    ScopedDepthOnlyShadow& operator=(const ScopedDepthOnlyShadow&) = delete;

private:
    bool mPrev;
};

namespace detail {
bool IsDepthOnlyShadowPass();
void ResetDepthOnlyShadowState();
} // namespace detail

void InvalidateModelShapeBounds(const ResMdlData* mdl);
void ClearModelShapeBoundsCache();
#endif

} // namespace g3d
} // namespace nw4r

#endif
