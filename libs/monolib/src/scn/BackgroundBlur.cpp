// See BackgroundBlur.hpp.
#include <types.h>
#include "monolib/scn/BackgroundBlur.hpp"

#include <algorithm>
#include <cmath>

#include "CScnItemModelNw4r.hpp"
#include "CharacterShadows.hpp"
#include "monado/config.hpp"
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/SoftPicture.hpp"
#include "monolib/device/CDeviceGX.hpp"
#include "monolib/work/PicturePair.hpp"

namespace background_blur {

namespace {

constexpr f32 HEAD_SIZE = 0.25f;  // in the units of the game, about a meter each
constexpr f32 SEEN_SIZE = 0.05f;  // the least part of the height of the picture that a face has to have to stay sharp,
constexpr f32 CLOSE_START = 0.1f; // that from which on it is a close-up,
constexpr f32 CLOSE_FULL = 0.2f;  // and that for all of the blur
constexpr f32 TURNED_AWAY = -0.3f; // as a cosine: a little beyond a profile
constexpr f32 BEHIND_HEAD = 0.5f; // is still sharp
constexpr f32 FADE = 0.12f;       // in each update of the game

bool sIsCutscene = false;

struct Focus {
    f32 sharpEnd = 0.0f, strength = 0.0f;
};

// Of the last picture. The screen is never split in a cutscene, so there is only one
Focus sFocus;
ml::CMat34 sCamera;

Focus findFocus(CScn* scene, const ml::CMat34& camera, const ml::DepthView& view) {
    Focus focus;
    const ml::CVec3 eye = camera.getTranslation();
    f32 largest = 0.0f;
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        CScnItemModel* model = static_cast<CScnItemModel*>(*it);
        if (!::isDrawnInScene(model) || model->getNodeId("JUhead") < 0) {
            continue;
        }
        const nw4r::math::MTX34* head = model->getNodeMtx("JUhead");
        if (head == nullptr) {
            continue;
        }
        const f32 x = head->m[0][3] - eye.x, y = head->m[1][3] - eye.y, z = head->m[2][3] - eye.z;
        const auto alongAxis = [&](int axis) {
            return x * camera.m[0][axis] + y * camera.m[1][axis] + z * camera.m[2][axis];
        };
        const f32 ahead = -alongAxis(2);
        if (ahead < 0.2f || std::fabs(alongAxis(0) * view.scaleX) > ahead ||
            std::fabs(alongAxis(1) * view.scaleY) > ahead) {
            continue; // not in the picture
        }
        // The first axis of the bone goes out of the face, and is as long as the character is scaled
        const f32 scale = std::sqrt(head->m[0][0] * head->m[0][0] + head->m[1][0] * head->m[1][0] +
                                    head->m[2][0] * head->m[2][0]);
        const f32 size = 0.5f * HEAD_SIZE * scale * view.scaleY / ahead;
        const f32 distance = std::sqrt(x * x + y * y + z * z);
        if (size < SEEN_SIZE) {
            continue;
        }
        // The back of a head is no close-up of it
        const f32 facing = -(x * head->m[0][0] + y * head->m[1][0] + z * head->m[2][0]) / (distance * scale);
        if (facing > TURNED_AWAY) {
            largest = std::max(largest, size);
        }
        focus.sharpEnd = std::max(focus.sharpEnd, ahead + BEHIND_HEAD);
    }
    const f32 share = std::clamp((largest - CLOSE_START) / (CLOSE_FULL - CLOSE_START), 0.0f, 1.0f);
    focus.strength = share * share * (3.0f - 2.0f * share);
    return focus;
}

// Whether the camera shows something else now.
bool isCut(const ml::CMat34& camera) {
    f32 move = 0.0f, turn = 0.0f;
    for (int i = 0; i < 3; i++) {
        const f32 way = camera.m[i][3] - sCamera.m[i][3];
        move += way * way;
        turn += camera.m[i][2] * sCamera.m[i][2];
    }
    return move > 1.0f || turn < 0.97f;
}

} // namespace

void setCutscene(bool isRunning) { sIsCutscene = isRunning; }

void draw(CScn* scene) {
    if (!scene->mHasDepthEffects) {
        return; // a scene of a menu, which says nothing about that of the field
    }
    const int percent = monado::config::getBackgroundBlur();
    if (percent == 0 || !sIsCutscene || ml::gpHostBlurBackground == nullptr) {
        sFocus = {};
        return;
    }
    const auto& projection = scene->findCamera(-1)->mProjMtx2.mtx;
    const ml::CRect16* viewport = CDeviceGX::getCacheInstance()->getViewRectGX();
    const ml::DepthView view = {projection[0][0],         projection[1][1],         projection[2][2],
                                projection[2][3],         (f32)viewport->mPos.x,    (f32)viewport->mPos.y,
                                (f32)viewport->mSize.x,   (f32)viewport->mSize.y};
    const ml::CMat34 camera = *scene->getCameraMtx(-1);
    const Focus wanted = findFocus(scene, camera, view);
    if (isCut(camera) || sFocus.strength == 0.0f) {
        const f32 strength = isCut(camera) ? wanted.strength : 0.0f;
        sFocus = {wanted.sharpEnd, strength};
    }
    const f32 fade = ml::picture_pair::isSecond() ? 0.0f : FADE;
    if (wanted.strength > 0.0f) {
        sFocus.sharpEnd += (wanted.sharpEnd - sFocus.sharpEnd) * fade;
    }
    sFocus.strength += (wanted.strength - sFocus.strength) * fade;
    if (sFocus.strength < 0.005f && wanted.strength == 0.0f) {
        sFocus.strength = 0.0f;
    }
    sCamera = camera;
    if (sFocus.strength > 0.0f) {
        ml::gpHostBlurBackground(view, sFocus.sharpEnd, sFocus.strength * (f32)percent / 100.0f);
    }
}

} // namespace background_blur
