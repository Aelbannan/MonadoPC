// CScnItemCameraNw4r - scene item camera with an nw4r frustum.

#include <monolib/scn/CScnItemCameraNw4r.hpp>
#include <monolib/device/CDeviceVI.hpp>
#include <nw4r/math.h>
#include "monado/config.hpp"

// The view volume of `camera`, as wide and high as C_MTXPerspective makes the picture.
static void setCullingFrustum(nw4r::math::FRUSTUM& frustum, const CScnItemCamera& camera) {
    f32 fovY = camera.mFovY;
    f32 aspect = camera.mAspectRatio * CDeviceVI::getWidthScale();
    const monado::config::ViewExtent extent = monado::config::getViewExtent();
    if (extent.x != 1.0f) {
        aspect *= extent.x;
    }
    if (extent.y != 1.0f) {
        const f32 halfHeight = nw4r::math::TanDeg(0.5f * fovY) * extent.y;
        fovY = 2.0f * nw4r::math::Atan2Deg(halfHeight, 1.0f);
        aspect /= extent.y;
    }
    frustum.Set(fovY, aspect, camera.mNearZ, camera.mFarZ, *camera.mTransform.mLocalMatInv);
}

CScnItemCameraNw4r::CScnItemCameraNw4r(CScn* pParent, const char* name)
    : CScnItemCamera(pParent, name) {}

CScnItemCameraNw4r::~CScnItemCameraNw4r() {}

// Rebuild the base camera, then the nw4r frustum from its projection.
void CScnItemCameraNw4r::rebuild() {
    CScnItemCamera::rebuild();
    setCullingFrustum(mFrustum, *this);
}

// Register the view in the base camera, then refresh the nw4r frustum.
void CScnItemCameraNw4r::apply() {
    CScnItemCamera::apply();
    setCullingFrustum(mFrustum, *this);
}

bool CScnItemCameraNw4r::testSphere(const ml::CSphere* sphere) {
    return mFrustum.IntersectSphere(*sphere);
}
