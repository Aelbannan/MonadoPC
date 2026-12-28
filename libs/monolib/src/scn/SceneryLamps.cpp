// PC version. See SceneryLamps.hpp.

#include <types.h>
#include <vector>
#include "SceneryLamps.hpp"
#include "CLightEnv.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "CScnLightMan.hpp"
#include "CScnItemLight.hpp"
#include "CScnItemModelNw4r.hpp"
#include "IScnEnvCtl.hpp"
#include "monado/config.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/SceneryLampHost.hpp"

namespace scenery_lamps {

static CScnItemModelNw4r* s_map = nullptr;

void setMap(CScnItemModelNw4r* map) {
    s_map = map;
    if (map != nullptr) {
        map->mScnMdl->SetPriorityDrawOpa(PRIORITY_SCENERY);
    }
}

bool areOn(CScn* scene) {
    return scene->mHasDepthEffects && s_map != nullptr && s_map->isShown() && ml::gpSceneryLampHost != nullptr &&
           monado::config::getSceneryLamps(monado::maps::s_current);
}

void draw(CScn* scene, const ml::DepthView& picture) {
    static std::vector<monado::Lamp> lamps;
    lamps.clear();
    const ml::CMat34& toView = *scene->getCameraMtxInv(-1);
    const reslist<IScnEnvCtl*>& controllers = scene->mLgtCtrl->mCtrls;
    for (reslist<IScnEnvCtl*>::const_iterator it = controllers.begin(); it != controllers.end(); ++it) {
        if ((*it)->isRunning()) {
            (*it)->collectLamps(lamps, toView);
        }
    }
    if (lamps.empty()) {
        return;
    }
    const ml::CCol4& ambient = scene->mLightMan->mLight->mEnv.mSlotColors[CLightEnv::SLOT_INDOOR];
    ml::gpSceneryLampHost->draw(picture, {{ambient.r, ambient.g, ambient.b}, lamps.data(), (uint32_t)lamps.size()});
}

} // namespace scenery_lamps
