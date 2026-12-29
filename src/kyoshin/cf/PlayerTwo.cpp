// See PlayerTwo.hpp.

#include <types.h>

#include "kyoshin/cf/Talks.hpp" // PC version
#include "kyoshin/cf/CfPadTask.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/PlayerTwo.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "monado/config.hpp"
#include "monolib/device.hpp"

#include <cstring>

namespace cf {
namespace player_two {
namespace {

CPad sPad;
CPad sMenuPad; // the input, while they have the controls
u32 sValidPresses = 0xFFFFFFFF; // without the buttons that the game has switched off since the start of the frame
CPad sLeaderPad; // that of the first controller, which it replaces
CfPadData sMenuData; // and the same as CfPadData
CfPadData sLeaderData;
bool sHasControls = false;
bool sIsAsking = false; // opens the main menu
int sIdleFrames = 0; // since nothing is open any more

// Between two menus, and between a talk and the shop, nothing is open for a moment.
constexpr int kIdleFrames = 5;

void clearInput(CPad& pad) {
    CPad empty;
    std::memset(&empty, 0, sizeof(empty));
    empty.mConnected = pad.mConnected;
    empty.mPadType = pad.mPadType;
    empty.mChannel = pad.mChannel;
    pad = empty;
}

bool isAnythingOpen() {
    // Not what belongs to the talk of somebody else
    const talks::ObjectScope scope(CfGameManager::getPlayer(1));
    return CMainMenu::isOpen() || (gmGameFlags & (GAME_FLAG_TALK_EVENT | GAME_FLAG_TBOX_OPENING)) != 0 || CUIWindowManager::isBlocking(1);
}

// For what is current now. That of the first person is for their talk while the second one has the controls.
bool isLeaderPadUsed() { return talks::getPadOwner() == 0; }

void updateControls() {
    if (!sHasControls) {
        // The controller was gone for a while, and the talk went on with the first one
        if (!sPad.mConnected || !talks::isRunningOf(1)) {
            return;
        }
        takeControls();
    }
    sIdleFrames = isAnythingOpen() ? 0 : sIdleFrames + 1;
    // A cutscene is for both, and the first person can skip it
    if (!sPad.mConnected || sIdleFrames > kIdleFrames || CfGameManager::getInstance()->isEventRunning()) {
        sHasControls = false;
        *CfGameManager::getCfPadData() = sLeaderData;
        return;
    }
    sMenuPad = sPad;
    clearInput(sPad);
}

} // namespace

bool isEnabled() {
    return monado::config::getCoop() != monado::config::Coop::Off;
}

void updatePad(u32 enabledFlags) {
    sLeaderPad = *CfGameManager::getCurrentPad();
    sValidPresses = 0xFFFFFFFF;
    const CPad* pad = isEnabled() ? CDeviceRemotePad::getPadData(1) : nullptr;
    // The masks of the buttons are those of the first controller, so both have to be of one kind
    if (pad == nullptr || !pad->mConnected || pad->mPadType != CfPadTask::getDetectedPadType()) {
        std::memset(&sPad, 0, sizeof(sPad));
        updateControls();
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
    updateControls();
}

void takeControls() {
    if (!sHasControls) {
        sLeaderData = *CfGameManager::getCfPadData();
        std::memset(&sMenuData, 0, sizeof(sMenuData));
    }
    sHasControls = true;
    sIdleFrames = 0;
    // What is pressed now has opened the menu and does nothing in it
    clearInput(sPad);
    sMenuPad = sPad;
    replaceCurrentPad();
}

void openMainMenu() {
    sIsAsking = true; // whether it may open depends on who asks
    const bool isOpened = CUICfManager::createMainMenu() != nullptr;
    sIsAsking = false;
    if (isOpened) {
        takeControls();
    }
}

CfObjectActor* getMenuUser() {
    return static_cast<CfObjectActor*>(CfGameManager::getPlayer((sHasControls && !isLeaderPadUsed()) || sIsAsking ? 1 : 0));
}

bool hasControls() {
    return sHasControls;
}

bool replaceCurrentPad() {
    // With a palette of their own the first one keeps their controller
    const bool isPicking = fights::getPicker() == 1 && fights::getTurnSlot() == 0;
    if (sHasControls || isPicking) {
        *CfGameManager::getCurrentPad() = !sHasControls ? sPad : isLeaderPadUsed() ? sLeaderPad : sMenuPad;
    }
    return sHasControls || isPicking;
}

void updatePadData() {
    if (sHasControls) {
        CfPadTask::updateCfPadData(&sMenuData, &sMenuPad);
        CfPadTask::updateCfPadData(&sLeaderData, &sLeaderPad);
        *CfGameManager::getCfPadData() = isLeaderPadUsed() ? sLeaderData : sMenuData;
    }
}

void usePadOf(int player) {
    static_assert(sizeof(CfPadData) < 0x400); // small enough to copy around every window
    if (sHasControls) {
        *CfGameManager::getCurrentPad() = player == 0 ? sLeaderPad : sMenuPad;
        *CfGameManager::getCfPadData() = player == 0 ? sLeaderData : sMenuData;
        CfGameManager::getCurrentPad()->mPressedButtonFlags &= sValidPresses;
        CfGameManager::getCfPadData()->mPad.mPressedButtonFlags &= sValidPresses;
        CfGameManager::getCfPadData()->mPressedButtonFlags &= sValidPresses;
        CfGameManager::getCfPadData()->mTurboPressButtonFlags &= sValidPresses;
    }
}

CPad* getLeaderPad() {
    if (!sHasControls) {
        return CfGameManager::getCurrentPad();
    }
    return talks::isApart() ? &sLeaderPad : CPadManager::getDummyPad();
}

void dropPresses(u32 enabledFlags) { sValidPresses &= enabledFlags; }

u32 getPressesOfBoth() {
    const u32 current = CfGameManager::getCurrentPad()->mPressedButtonFlags;
    if (!isPresent()) {
        return current;
    }
    // With the controls the second one's is the menu pad, which is not the current one in a talk of the first
    const u32 menu = sHasControls ? sMenuPad.mPressedButtonFlags : 0;
    return current | ((sLeaderPad.mPressedButtonFlags | sPad.mPressedButtonFlags | menu) & sValidPresses);
}

namespace {

} // namespace

u32 getPressesOf(int player) {
    const u32 second = sPad.mPressedButtonFlags | (sHasControls ? sMenuPad.mPressedButtonFlags : 0);
    return (player == 0 ? sLeaderPad.mPressedButtonFlags : second) & sValidPresses;
}

u32 getPressesForMessage(u32 talkId, int player) {
    const u32 current = CfGameManager::getCurrentPad()->mPressedButtonFlags;
    if (!isPresent() || talks::isOpen(talkId)) {
        return current;
    }
    if (player >= 0) {
        return getPressesOf(player);
    }
    if (talks::isApart()) {
        // The button of somebody who talks is for the talk
        const bool isFirst = !talks::isTalker(CfGameManager::getPlayer(0));
        const bool isSecond = !talks::isTalker(CfGameManager::getPlayer(1));
        if (isFirst != isSecond) {
            return getPressesOf(isFirst ? 0 : 1);
        }
    }
    return sHasControls ? current : getPressesOfBoth();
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

bool isPartyMoved() {
    const CBattleManager* battle = CBattleManager::getInstance();
    return CfGameManager::getPlayer(0) == nullptr ||
           (gmGameFlags & (GAME_FLAG_REALTIME_EVENT | GAME_FLAG_EVENT_SEQUENCE | GAME_FLAG_EVENT_SCRIPT |
                           GAME_FLAG_GIMMICK_JUMP | GAME_FLAG_VOICE_EVENT)) != 0 ||
           (!fights::isAnybodyLeftAlone() &&
            (battle->mChain.isRunning() || battle->mVision.isPlaying() || battle->mVisionTell.isRunning()));
}

bool isLeftToComputer() {
    const CBattleManager* battle = CBattleManager::getInstance();
    const CfObject* member = CfGameManager::getPlayer(1);
    return isPartyMoved() || battle->mChain.isRunningFor(member) || battle->mVisionTell.isRunningFor(member) ||
           fights::isInVision(member);
}

bool isSteeredByPerson(const CfObject* object) {
    return object == static_cast<CfObject*>(CfGameManager::getPlayer(0)) ||
           (isSteering(object) && !isLeftToComputer());
}

} // namespace player_two
} // namespace cf
