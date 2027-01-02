#include <types.h>
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/scn/CScn.hpp"
#include <nw4r/db/db_assert.h>
#include <nw4r/g3d/g3d_anmclr.h>
#include <nw4r/g3d/g3d_anmobj.h>
#include <nw4r/g3d/g3d_anmscn.h>
#include <nw4r/g3d/g3d_anmtexpat.h>
#include <nw4r/g3d/g3d_anmtexsrt.h>
#include <nw4r/g3d/g3d_fog.h>
#include <nw4r/g3d/g3d_scnmdl.h>
#include <nw4r/g3d/g3d_scnobj.h>
#include <nw4r/g3d/g3d_scnroot.h>
#include <nw4r/g3d/res/g3d_resfile.h>
#include <nw4r/g3d/res/g3d_resmdl.h>
#include <nw4r/g3d/res/g3d_resanmchr.h>
#include <nw4r/math/math_arithmetic.h>
#include <nw4r/math/math_triangular.h>
#include <revolution/MTX.h>
#include "monolib/math/CCol3.hpp"
#include "CScnEnvLgtCtrl.hpp"
#include "SceneryLamps.hpp"
#include <algorithm>
#include <new>
#include "monolib/scn/ScnColi.hpp"
#include "CScnCameraMan.hpp"
#include "CScnItemModelNw4r.hpp"
#include "CScnFogMan.hpp"
#include "monolib/scn/CScnVirtualLight.hpp"
#include "monolib/scn/CScnBloom.hpp"
#include "monolib/scn/CScnBloomView.hpp"
#include "CScnFilterMan.hpp"
#include "monolib/math/CVec4.hpp"
#include "monolib/scn/CScnEnvLgtData.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/util/reslist.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "monolib/work/PicturePair.hpp"
#include "monolib/scn/MovingSunMath.hpp"
#include "monado/config.hpp"

CScnEnvLgtCtrlResList::CScnEnvLgtCtrlResList(CScn* owner)
    : mOwner(owner), mCtrls() {
    mBlend = nullptr;
    mBloom = nullptr;
    mSceneBloom = nullptr;
    mBlendTint = 0.4f;
    mBlendLevel = 0.5f;
    mTime = 0;
    mIndoorTestCount = 0;
    mCtrls.reserve(mOwner->getGroupHandle(), 8);
    mFlags.clear();
}

CScnEnvLgtCtrlResList::~CScnEnvLgtCtrlResList() {
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        if (*it != nullptr) {
            delete *it;
            *it = nullptr;
        }
    }
    mCtrls.clear();
    mCtrls.destroy();
    if (mFlags.test(FLAG_FILTERS)) {
        if (mBlend != nullptr) {
            delete mBlend;
            mBlend = nullptr;
        }
        if (mBloom != nullptr) {
            delete mBloom;
            mBloom = nullptr;
        }
    }
}

// Creates or deletes the blend and bloom filters.
void CScnEnvLgtCtrlResList::enableFilters(int enable) {
    if (enable != 0) {
        if (!mFlags.test(FLAG_FILTERS)) {
            mBlend = new (mOwner->getGroupHandle()) CScnBlend;
            mBloom = new (mOwner->getGroupHandle()) CScnBloom;
            mSceneBloom = mOwner->getBloom();
            mOwner->mFilterMan->appendFilter(mBlend);
            CScnFilter* filter = mBloom;
            mOwner->mFilterMan->appendFilter(filter);
            mFlags.set(FLAG_FILTERS);
            resetFilters();
            mSceneBloom->mFlags &= ~CScnBloomView::FLAG_ON;
            mBlend->mFlags.reset(CScnFilter::FLAG_DRAW);
            mBloom->mFlags.reset(CScnFilter::FLAG_DRAW);
        }
    } else {
        if (mFlags.test(FLAG_FILTERS)) {
            mOwner->mFilterMan->removeFilter(mBlend);
            CScnFilter* filter = mBloom;
            mOwner->mFilterMan->removeFilter(filter);
            if (mBlend != nullptr) {
                delete mBlend;
                mBlend = nullptr;
            }
            if (mBloom != nullptr) {
                delete mBloom;
                mBloom = nullptr;
            }
            mSceneBloom = nullptr;
            mFlags.reset(FLAG_FILTERS);
        }
    }
}

void CScnEnvLgtCtrlResList::showBlend(int show) {
    CScnBlend* blend = mBlend;
    if (blend == nullptr) return;
    if (show != 0)
        blend->mFlags.set(CScnFilter::FLAG_DRAW);
    else
        blend->mFlags.reset(CScnFilter::FLAG_DRAW);
}

void CScnEnvLgtCtrlResList::showSceneBloom(int show) {
    CScnBloomView* bloom = mSceneBloom;
    if (bloom == nullptr) return;
    if (show != 0)
        bloom->mFlags |= CScnBloomView::FLAG_ON;
    else
        bloom->mFlags &= ~CScnBloomView::FLAG_ON;
}

// Steps every controller. Returns whether there is one.
u32 CScnEnvLgtCtrlResList::advanceControllers() {
    u32 ret = 0;
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        f32 delta = mOwner->getFrameDelta();
        (*it)->advance(delta);
        ret = 1;
    }
    if (ret != 0) {
        mFlags.set(FLAG_ADVANCED);
    } else {
        mFlags.reset(FLAG_ADVANCED);
    }
    return ret;
}

// Resets the slots of `env` and lets every controller fill them, seen from the current camera.
void CScnEnvLgtCtrlResList::dispatchEnv(CLightEnv* env) {
    CScnItemCamera* camView = mOwner->mCamWork->findItem(mOwner->mCamWork->mCamId);
    ml::CCol4 ambient;
    ml::CCol4 color;
    for (u32 i = 0; i < 4; i++) {
        env->selectSlot(i);
        color.r = 0.0f;
        color.g = 0.0f;
        color.b = 0.0f;
        color.a = 1.0f;
        env->blendSlotAmbient(&color);
        env->resetSlotIndex();
    }
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        if ((*it)->isRunning()) {
            (*it)->exportAmbient(env);
            if ((*it)->getMapAmbient(&ambient)) {
                mOwner->mVirtualLight->setMapAmbient(&ambient, 1.0f);
            }
            if ((*it)->getIndoorAmbient(&ambient)) {
                mOwner->mVirtualLight->setIndoorAmbient(&ambient, 1.0f);
            }
        }
    }
    for (reslist<IScnEnvCtl*>::iterator it = --mCtrls.end(); it != mCtrls.end(); --it) {
        if ((*it)->isRunning()) {
            (*it)->exportLights(env, &camView->mTransform.mPrevPos);
        }
    }
}

// PC version. Returns the new number of lights.
static u32 addGlowLight(CScnEnvLgtData* data, const ml::CVec3& pos, int second, u32 count) {
    const u32 maxLights = 7; // like the controllers, see createController. The virtual lights may need the last one
    u32 index = 0;
    // Not CLight::isEnabled, which clearLights leaves as it was
    while (index < maxLights && data->mLights[index].mpLightObj->IsEnable()) {
        index++;
    }
    ml::CCol3 color;
    ml::CVec3 toLight;
    if (index >= maxLights || !scenery_lamps::getGlowLight(pos, second, &color, &toLight)) {
        return count;
    }
    const f32 DISTANCE = 20.0f; // the same direction for all of the model
    const ml::CVec3 place(pos.x + toLight.x * DISTANCE, pos.y + toLight.y * DISTANCE, pos.z + toLight.z * DISTANCE);
    const ml::CCol4 withAlpha(color.r, color.g, color.b, 1.0f);
    CLight& light = data->mLights[index];
    light.setType(CLight::TYPE_POINT);
    light.setColor(&withAlpha);
    light.scaleColor(1.0f); // a virtual light may have left its own
    light.setPos(&place);
    light.initDistAttn(14.0f, 0.4f, GX_DA_OFF);
    light.setEnable(1);
    return std::max(count, index + 1);
}

// PC version. Adds soft omnidirectional ambient bounce from nearby lit lamps, without clamping vanilla ambient when
// bounce is 0.
static void addAmbientBounce(CScnEnvLgtData* data, const ml::CVec3& pos, int second) {
    const bool isIndoors = data->isFlag(CScnEnvLgtData::FLAG_INDOOR);
    const ml::CCol3 bounce = scenery_lamps::getAmbientBounce(pos, isIndoors, second);
    if (bounce.r > 0.0f) {
        data->mAmbient.x = std::min(data->mAmbient.x + bounce.r, std::max(data->mAmbient.x, 1.0f));
    }
    if (bounce.g > 0.0f) {
        data->mAmbient.y = std::min(data->mAmbient.y + bounce.g, std::max(data->mAmbient.y, 1.0f));
    }
    if (bounce.b > 0.0f) {
        data->mAmbient.z = std::min(data->mAmbient.z + bounce.b, std::max(data->mAmbient.z, 1.0f));
    }
}

// Collects the ambient colour and the lights around `pos` from every controller.
void CScnEnvLgtCtrlResList::exportToModel(CScnEnvLgtData* data, const ml::CVec3* pos,
                   float radius) {
    u32 count = 0;
    data->clearLights();
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        if ((*it)->isRunning()) {
            (*it)->exportModelAmbient(data, pos);
        }
    }
    for (reslist<IScnEnvCtl*>::iterator it = --mCtrls.end(); it != mCtrls.end(); --it) {
        if ((*it)->isRunning()) {
            count = (*it)->exportModelLights(data, pos, count, radius);
        }
    }
    if (scenery_lamps::areOn(mOwner)) { // PC version
        count = addGlowLight(data, *pos, mTime, count);
        addAmbientBounce(data, *pos, mTime);
    }
    data->onUpdate();
    data->mLightCount = count;
}

// Sets the time of day, in seconds.
void CScnEnvLgtCtrlResList::setTime(u32 time, bool canSunMove) {
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        (*it)->setTime(time, canSunMove);
    }
    mTime = time;
    mCanSunMove = canSunMove; // PC version
}

bool CScnEnvLgtCtrlResList::isSunMoving() const {
    const int map = monado::maps::s_current;
    return mCanSunMove && hasControllers() && monado::config::getMovingSun(map) &&
           (!isIndoor() || monado::maps::isIndoorsOpen(map));
}

f32 CScnEnvLgtCtrlResList::getSunShare() const {
    return isSunMoving() ? moving_sun::getPosition({0.0f, 1.0f, 0.0f}, mTime).share : 1.0f;
}

// Gives the fog states to the scene and starts with the outdoor fog.
void CScnEnvLgtCtrlResList::importFogs() {
    mFlags.reset(FLAG_INDOOR_FOG);
    mFlags.set(FLAG_OUTDOOR_FOG);
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        if ((*it)->isRunning()) {
            (*it)->importFogs(getScnG3dRoot(mOwner), mOwner->mFogMan->mMonochrome);
        }
    }
}

void CScnEnvLgtCtrlResList::loadModelLights(CScnEnvLgtData* lights) {
    mOwner->mLightMan->loadModelLights(lights);
}

// Back to the lights of the scene and the outdoor fog. Fog 30 is pushed out of sight.
void CScnEnvLgtCtrlResList::loadSceneLights() {
    mOwner->mLightMan->loadSceneLights();
    mFlags.reset(FLAG_NO_FOG);
    if (!mFlags.test(FLAG_OUTDOOR_FOG)) {
        for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
            if ((*it)->isRunning()) {
                (*it)->loadOutdoorFog(getScnG3dRoot(mOwner));
            }
        }
        mFlags.set(FLAG_OUTDOOR_FOG);
        mFlags.reset(FLAG_INDOOR_FOG);
    }
    if (mFlags.test(FLAG_FOG_30)) {
        GXColor col = {0xFF, 0xFF, 0xFF, 0xFF};
        nw4r::g3d::Fog fog = getScnG3dRoot(mOwner)
                ->GetFog(30);
        fog.SetFogType(GX_FOG_NONE);
        GXColor colParam = col;
        fog.SetFogColor(colParam);
        fog.SetZ(1000000.0f, 1000001.0f);
        fog.SetNearFar(1000000.0f, 1000001.0f);
    }
}

void CScnEnvLgtCtrlResList::useIndoorFog() {
    mFlags.reset(FLAG_NO_FOG);
    if (!mFlags.test(FLAG_INDOOR_FOG)) {
        for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
            if ((*it)->isRunning()) {
                (*it)->loadIndoorFog(getScnG3dRoot(mOwner));
            }
        }
        mFlags.set(FLAG_INDOOR_FOG);
        mFlags.reset(FLAG_OUTDOOR_FOG);
    }
}

void CScnEnvLgtCtrlResList::useOutdoorFog() {
    mFlags.reset(FLAG_NO_FOG);
    if (!mFlags.test(FLAG_OUTDOOR_FOG)) {
        for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
            if ((*it)->isRunning()) {
                (*it)->loadOutdoorFog(getScnG3dRoot(mOwner));
            }
        }
        mFlags.set(FLAG_OUTDOOR_FOG);
        mFlags.reset(FLAG_INDOOR_FOG);
    }
}

void CScnEnvLgtCtrlResList::useNoFog() {
    mFlags.reset(FLAG_INDOOR_FOG | FLAG_OUTDOOR_FOG);
    if (!mFlags.test(FLAG_NO_FOG)) {
        mFlags.set(FLAG_NO_FOG);
        nw4r::g3d::ScnRoot* root = getScnG3dRoot(mOwner);
        nw4r::g3d::Fog fog = root->GetFog(0);
        fog.SetFogType(GX_FOG_NONE);
        nw4r::g3d::G3DState::SetFog(fog, 0);
    }
}

void CScnEnvLgtCtrlResList::blendFogs(float indoorRate) {
    mFlags.reset(FLAG_INDOOR_FOG | FLAG_OUTDOOR_FOG | FLAG_NO_FOG);
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        if ((*it)->isRunning()) {
            (*it)->loadBlendedFog(getScnG3dRoot(mOwner), indoorRate);
        }
    }
}

// Creates the controller of an 'STGL' resource. An exclusive one suspends the controllers that do not
// have FLAG_KEEP; one that is created alone gets a sun.
IScnEnvCtl* CScnEnvLgtCtrlResList::createController(void* data, s32 lightCap) {
    reslist<IScnEnvCtl*>* list = &mCtrls;
    IScnEnvCtl* obj = createEnvLgtCtrl(
        mOwner->getGroupHandle(), static_cast<CScnEnvLgtCtrlHeader*>(data), lightCap);
    if (obj != nullptr) {
        list->push_back(obj);
        mFlags.set(FLAG_HAS_CONTROLLERS);
        if (obj->isExclusive()) {
            for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
                if (!(*it)->isKept()) {
                    (*it)->setSuspended(1);
                }
            }
        }
    }
    resetFilters();
    for (View& view : mViews) { // PC version
        view.isKnown = false;
    }
    if (list->size() == 1) {
        for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
            (*it)->pickSunLight(1);
        }
    }
    return obj;
}

// Deletes a controller. The others resume when no exclusive controller is left.
void CScnEnvLgtCtrlResList::removeController(IScnEnvCtl* target) {
    bool resume = false;
    if (target != nullptr) {
        reslist<IScnEnvCtl*>::iterator it = mCtrls.find(target);
        if (it != mCtrls.end()) {
            if ((*it)->isExclusive()) {
                resume = true;
            }
            if (*it != nullptr) {
                delete *it;
                *it = nullptr;
            }
            mCtrls.erase(it);
        }
    }
    if (resume) {
        for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
            if ((*it)->isExclusive()) {
                resume = false;
                break;
            }
        }
        if (resume) {
            for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
                (*it)->setSuspended(0);
            }
        }
    }
    if (mCtrls.size() == 0) {
        mFlags.reset(FLAG_HAS_CONTROLLERS);
    }
    resetFilters();
}

// Changes to the weather of an area (WEATHER_AREA_*) over `frames` frames; WEATHER_AREA_NONE is the
// normal one.
void CScnEnvLgtCtrlResList::setWeather(s32 weather, float frames) {
    if (weather != 0) {
        for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
            if ((*it)->isRunning()) {
                (*it)->setWeather(1, weather - 1, frames);
            }
        }
    } else {
        for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
            if ((*it)->isRunning()) {
                (*it)->setWeather(0, 0, frames);
            }
        }
    }
}

void CScnEnvLgtCtrlResList::enableLight(int id, int enable) {
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        (*it)->enableLight(id, enable);
    }
}

// Fades a light in or out over `frames` frames.
void CScnEnvLgtCtrlResList::fadeLight(int id, int fadeIn, float frames) {
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        (*it)->fadeLight(id, fadeIn, frames);
    }
}

// Raises and lowers the tint of the blend with the time of day, eases tint and level towards their
// targets and gives them to the blend filter: the sign of the level picks the blend mode.
void CScnEnvLgtCtrlResList::updateBlend(int indoor) {
    // The tint rises between the first two times and falls between the last two.
    static int riseStart = 5 * 3600;             // 5:00
    static int riseEnd = 6 * 3600;               // 6:00
    static int fallStart = 18 * 3600 + 30 * 60;  // 18:30
    static int fallEnd = 19 * 3600;              // 19:00

    f32 speed = ml::picture_pair::isSecond() ? 0.0f : 0.06f; // PC version: no update before it
    f32 level = 0.5f;
    f32 tint;
    if (riseStart >= mTime || fallEnd <= mTime) {
        tint = 0.15f;
    } else if (indoor != 0) {
        tint = 0.15f;
    } else if (riseStart < mTime && mTime < riseEnd) {
        f32 t = (f32)(mTime - riseStart) / (f32)(riseEnd - riseStart);
        tint = 0.4f * t + 0.15f * (1.0f - t);
    } else if (fallStart < mTime && mTime < fallEnd) {
        f32 t = (f32)(mTime - fallStart) / (f32)(fallEnd - fallStart);
        tint = 0.4f * (1.0f - t) + 0.15f * t;
    } else {
        tint = 0.4f;
    }
    mBlendLevel += speed * (level - mBlendLevel);
    mBlendTint += speed * (tint - mBlendTint);
    f32 alpha;
    if (mBlendLevel < 0.0f) {
        mBlend->mBlendType = GX_BM_SUBTRACT;
        alpha = -mBlendLevel;
    } else {
        mBlend->mBlendType = GX_BM_BLEND;
        alpha = mBlendLevel;
    }
    ml::CCol3 tintColor(mBlendTint, mBlendTint, mBlendTint);
    mBlend->mColors.color = ml::CCol4(1.0f, 1.0f, 1.0f, alpha);
    mBlend->mColors.tint = tintColor;
}

// PC version
void CScnEnvLgtCtrlResList::useView(int view) {
    if (view == mView) {
        return;
    }
    CScnVirtualLight& light = *mOwner->mVirtualLight;
    mViews[mView] = { true, isIndoor(), mIndoorTestCount, mBlendTint, mBlendLevel, light.mIndoorRate, light.mAmbient };
    const View& next = mViews[view];
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        (*it)->changeView(mView, next.isKnown ? view : mView);
    }
    if (next.isKnown) { // otherwise it begins with what the last one has
        mFlags.set(FLAG_INDOOR, next.isIndoor);
        mIndoorTestCount = next.indoorTestCount;
        mBlendTint = next.blendTint;
        mBlendLevel = next.blendLevel;
        light.mIndoorRate = next.indoorRate;
        light.mAmbient = next.ambient;
    }
    mView = view;
}

// A ray down from the camera tells whether it is indoors; the state follows after more than five
// frames of the other answer. Then every controller in use sets up the filters and the fog, and
// filters nobody uses are turned off.
void CScnEnvLgtCtrlResList::updateFilters() {
    if (mFlags.test(FLAG_ADVANCED)) {
        mOwner->mFogMan->setMode(CScnFogMan::MODE_LIGHT);
    }
    if (!mFlags.test(FLAG_FILTERS)) {
        return;
    }
    CScnCameraMan* cam = mOwner->mCamWork;
    CScnItemCamera* camera = cam->findItem(cam->mCamId);
    bool indoor = false;
    const bool isUpdate = !ml::picture_pair::isSecond(); // PC version: there is none before the second picture of one
    if (mFlags.test(FLAG_TEST_INDOOR) && isUpdate) {
        if (mOwner->mVirtualLight->mEnabled) {
            ml::CVec3 pos = camera->mTransform.mPrevPos + ml::CVec3(0.0f, 1.0f, 0.0f);
            if (ScnColi_QueryVertical(&pos, -20.0f, 0.0f, SCN_COLI_SKIP_ALL | SCN_COLI_CLIMB, 0, 0)) {
                if (ScnColi_IsIndoor()) {
                    indoor = true;
                    if (!mFlags.test(FLAG_INDOOR)) {
                        if (mIndoorTestCount++ <= 5) indoor = false;
                    } else {
                        mIndoorTestCount = 0;
                    }
                } else {
                    indoor = false;
                    if (mFlags.test(FLAG_INDOOR)) {
                        if (mIndoorTestCount++ <= 5) indoor = true;
                    } else {
                        mIndoorTestCount = 0;
                    }
                }
                if (ScnColi_AnyHitHasFlag(SCN_COLI_NO_FOG)) {
                    mFlags.set(FLAG_GROUND_NO_FOG);
                } else {
                    mFlags.reset(FLAG_GROUND_NO_FOG);
                }
            } else if (mFlags.test(FLAG_INDOOR)) {
                indoor = true;
            }
            if (indoor) {
                mFlags.set(FLAG_INDOOR);
            } else {
                mFlags.reset(FLAG_INDOOR);
            }
        } else {
            mFlags.reset(FLAG_INDOOR);
        }
    }

    indoor = isIndoor();
    bool hasBlend = false;
    bool hasBloom = false;
    if (isUpdate) {
        mOwner->mVirtualLight->blendIndoor(indoor);
    }
    u32 fog = 0;
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        if ((*it)->isRunning()) {
            hasBlend = hasBlend | (*it)->applyBlend(mBlend, indoor);
            (*it)->applySceneBloom(mSceneBloom, indoor);
            hasBloom = hasBloom | (*it)->applyBloom(mBloom, indoor);
            (*it)->getActiveFog(&fog);
        }
    }
    if (!indoor) {
        fog = 0;
    }
    if (mFlags.test(FLAG_FOG_30)) {
        fog = 30;
    }
    mOwner->mFogMan->mActiveFog = fog;
    if (hasBloom == 0) {
        mBloom->mFlags.reset(CScnFilter::FLAG_DRAW);
    }
    if (hasBlend == 0) {
        if (mFlags.test(FLAG_TEST_INDOOR)) {
            updateBlend(indoor);
            hasBlend = 1;
        }
        if (hasBlend == 0) {
            mBlend->mFlags.reset(CScnFilter::FLAG_DRAW);
        }
    }
}

// Moves the point light slots to the camera.
void CScnEnvLgtCtrlResList::updateSlots() {
    CScnCameraMan* cam = mOwner->mCamWork;
    CScnItemCamera* camView = cam->findItem(cam->mCamId);
    for (reslist<IScnEnvCtl*>::iterator it = mCtrls.begin(); it != mCtrls.end(); ++it) {
        if ((*it)->isRunning()) {
            (*it)->updateSlots(&camView->mTransform.mPrevPos);
        }
    }
}

// Default parameters of the filters.
void CScnEnvLgtCtrlResList::resetFilters() {
    if (!mFlags.test(FLAG_FILTERS)) {
        return;
    }
    u32 one = 1;
    u32 minLevel = 0xf;
    u32 maxLevel = 0xeb;
    u32 four = 4;
    u32 zero = 0;

    mSceneBloom->mColor = ml::CCol4(1.0f, 1.0f, 1.0f, 1.0f);
    mSceneBloom->mBlurColor = ml::CCol4(1.0f, 1.0f, 1.0f, 1.0f);
    mSceneBloom->mBlurTint = ml::CVec3(0.5f, 0.5f, 0.5f);
    mSceneBloom->mFlags &= ~CScnBloomView::FLAG_BLUR_PASS;
    mSceneBloom->mFourTap = one;
    mSceneBloom->mBlurStep = 2.0f;
    mSceneBloom->mPassNum = 3;
    mSceneBloom->mMinLevel = minLevel;
    mSceneBloom->mMaxLevel = maxLevel;
    mSceneBloom->mBlendType = one;
    mSceneBloom->mBlendSrc = four;
    mSceneBloom->mBlendDst = one;
    mSceneBloom->mBlendOp = zero;
    mSceneBloom->mBlurBlendType = one;
    mSceneBloom->mBlurBlendSrc = four;
    mSceneBloom->mBlurBlendDst = one;
    mSceneBloom->mBlurBlendOp = zero;

    mBlend->mBlendType = one;
    mBlend->mBlendSrc = four;
    mBlend->mBlendDst = one;
    mBlend->mBlendOp = zero;
    mBlend->setRenderToTexture(1);
    mBlend->mTexFormat = four;
    mBlend->setHalfSize(1);
    mBlend->mColors.color = ml::CCol4(1.0f, 1.0f, 1.0f, 0.5f);
    mBlend->mColors.tint = ml::CCol3(0.4f, 0.4f, 0.4f);

    mBloom->mBlendType = one;
    mBloom->mBlendSrc = four;
    mBloom->mBlendDst = one;
    mBloom->mBlendOp = zero;
    mBloom->mTexFormat = four;
    mBloom->mBlurTexFormat = four;
    mBloom->mTileDivisor = 8;
    mBloom->CScnBloomBase::mFourTap = zero;
    mBloom->mPassNum = 2;
    mBloom->mBlurStep = 1.5f;
    mBloom->mColor = ml::CCol4(1.0f, 1.0f, 1.0f, 1.0f);
    mBloom->mMinLevel = minLevel;
    mBloom->mMaxLevel = maxLevel;
}
