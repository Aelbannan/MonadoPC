// See PlayerTwo.hpp.

#include <types.h>

#include "kyoshin/cf/CfPadTask.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"

#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "monado/config.hpp"
#include "monolib/device.hpp"

#include <cstring>

namespace cf {
namespace player_two {
namespace {

CPad sPad;

} // namespace

bool isEnabled() {
    return monado::config::getCoop() != monado::config::Coop::Off;
}

void updatePad(u32 enabledFlags) {
    const CPad* pad = isEnabled() ? CDeviceRemotePad::getPadData(1) : nullptr;
    // The masks of the buttons are those of the first controller, so both have to be of one kind
    if (pad == nullptr || !pad->mConnected || pad->mPadType != CfPadTask::getDetectedPadType()) {
        std::memset(&sPad, 0, sizeof(sPad));
        return;
    }
    sPad = *pad;
    if (sPad.mPadType == PAD_TYPE_CLASSIC) { // as CfPadTask::update
        CfPadTask::copyInputFlag(&sPad, PAD_INPUT_FLAG_CLASSIC_A, PAD_INPUT_FLAG_CORE_A);
        CfPadTask::copyInputFlag(&sPad, PAD_INPUT_FLAG_CLASSIC_B, PAD_INPUT_FLAG_CORE_B);
    }
    sPad.mPressedButtonFlags &= enabledFlags;
    sPad.mTurboPressButtonFlags &= enabledFlags;
    sPad.mReleasedButtonFlags &= enabledFlags;
    sPad.mHeldButtonFlags &= enabledFlags;
    sPad.mLongHoldButtonFlags &= enabledFlags;
    sPad.mShortPressButtonFlags &= enabledFlags;
    if ((enabledFlags & (PAD_INPUT_FLAG_LSTICK_LEFT | PAD_INPUT_FLAG_LSTICK_RIGHT)) == 0) {
        sPad.mLStickX = 0;
        sPad.mLStickXRaw = 0;
    }
    if ((enabledFlags & (PAD_INPUT_FLAG_LSTICK_UP | PAD_INPUT_FLAG_LSTICK_DOWN)) == 0) {
        sPad.mLStickY = 0;
        sPad.mLStickYRaw = 0;
    }
}

bool isPresent() {
    return isEnabled() && sPad.mConnected;
}

CPad* getPad() {
    return &sPad;
}

bool isSteering(const CfObject* object) {
    return object != nullptr && isPresent() && object == static_cast<CfObject*>(CfGameManager::getPlayer(1));
}

bool isLeftToComputer() {
    const CBattleManager* battle = CBattleManager::getInstance();
    return CfGameManager::getPlayer(0) == nullptr ||
           (gmGameFlags & (GAME_FLAG_REALTIME_EVENT | GAME_FLAG_EVENT_SEQUENCE | GAME_FLAG_VISION_EVENT |
                           GAME_FLAG_EVENT_SCRIPT | GAME_FLAG_GIMMICK_JUMP | GAME_FLAG_VOICE_EVENT)) != 0 ||
           battle->mChain.isRunning() || battle->mVisionTell.isRunning();
}

bool isSteeredByPerson(const CfObject* object) {
    return object == static_cast<CfObject*>(CfGameManager::getPlayer(0)) ||
           (isSteering(object) && !isLeftToComputer());
}

} // namespace player_two
} // namespace cf
