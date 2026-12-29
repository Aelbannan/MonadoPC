// PC version. See SmallPicture.hpp.

#include "monolib/scn/SmallPicture.hpp"
#include "monolib/device/CDeviceGX.hpp"
#include "monolib/device/CGXCache.hpp"
#include <revolution/GX.h>
#include <revolution/MTX.h>

namespace ml {

SmallPicture::SmallPicture(u16 width, u16 height)
    : isOn(gpHostBeginSmallPicture != nullptr && gpHostBeginSmallPicture(width, height)) {
    if (isOn) {
        GXSetViewport(0.0f, 0.0f, width, height, 0.0f, 1.0f);
        Mtx44 projection;
        C_MTXOrtho(projection, 0.0f, height, 0.0f, width, 0.0f, 1.0f);
        GXSetProjection(projection, GX_ORTHOGRAPHIC);
    }
}

SmallPicture::~SmallPicture() {
    if (isOn) {
        gpHostEndSmallPicture();
        CGXCache* cache = CDeviceGX::getCacheInstance();
        const CRect16* view = cache->getViewRectGX();
        GXSetViewport(view->mPos.x, view->mPos.y, view->mSize.x, view->mSize.y, 0.0f, 1.0f);
        cache->updateOrthoGX();
    }
}

} // namespace ml
