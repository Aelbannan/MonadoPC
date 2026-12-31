// See PlayerTwo.hpp.

#include <types.h>

#include "kyoshin/cf/Talks.hpp" // PC version
#include "kyoshin/cf/CfPadTask.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "kyoshin/menu/CMenuTimeAttack.hpp"
#include "kyoshin/cf/TimeAttack.hpp" // PC version
#include "monado/config.hpp"
#include "monolib/device.hpp"
#include "monolib/scn/SplitScreen.hpp"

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
    return player_menus::isOpenOf(1) || (gmGameFlags & (GAME_FLAG_TALK_EVENT | GAME_FLAG_TBOX_OPENING)) != 0 || CUIWindowManager::isInWay();
}

// For what is current now. That of the first person is for their talk while the second one has the controls.
bool isLeaderPadUsed() { return talks::getPadOwner() == 0; }

// Their menu beside the first person, who has the controls
bool hasOwnMenu() { return !sHasControls && player_menus::canBeApart() && player_menus::isOpenOf(1); }

void updateControls() {
    if (hasOwnMenu()) {
        sMenuPad = sPad;
        clearInput(sPad);
        return;
    }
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
        returnControls(); // with the pad: isAnythingOpen has put that of the second person there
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
    // Time Attack is for one player: who connects meanwhile joins afterwards
    const bool isAlone = time_attack::isActive() || CMenuTimeAttack::isCreated();
    const CPad* pad = isEnabled() && !isAlone ? CDeviceRemotePad::getPadData(1) : nullptr;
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

// After one of their menus has opened
static void beginMenu() {
    if (!hasOwnMenu()) {
        takeControls();
        return;
    }
    clearInput(sPad); // what has opened it
    sMenuPad = sPad;
    std::memset(&sMenuData, 0, sizeof(sMenuData));
}

void openMenu(int player, const std::function<bool()>& open) {
    const ml::task_owner::Scope owner(player); // whether it may open depends on who asks
    const bool isOpened = open();
    if (isOpened && player == 1) {
        beginMenu();
    }
}

void openMainMenu(int player) {
    if (time_attack::isActive()) {
        time_attack::askToLeave();
        return;
    }
    openMenu(player, [] { return CUICfManager::createMainMenu() != nullptr; });
}

void returnControls() {
    if (sHasControls) {
        sHasControls = false;
        *CfGameManager::getCurrentPad() = sLeaderPad;
        *CfGameManager::getCfPadData() = sLeaderData;
    }
}

CfObjectActor* getMenuUser() {
    int user = ml::task_owner::get();
    if (user < 0) {
        user = sHasControls && !isLeaderPadUsed() && !talks::isApart() ? 1 : 0;
    }
    return static_cast<CfObjectActor*>(CfGameManager::getPlayer(user));
}

bool hasControls() {
    return sHasControls;
}

bool isLeaderPadReplaced() { return sHasControls || player_menus::isReading(CfGameManager::getPlayer(0)); }

bool replaceCurrentPad() {
    // With a palette of their own the first one keeps their controller
    const bool isPicking = fights::getPicker() == 1 && fights::getTurnSlot() == 0;
    if (sHasControls || isPicking) {
        *CfGameManager::getCurrentPad() = !sHasControls ? sPad : isLeaderPadUsed() ? sLeaderPad : sMenuPad;
    }
    return sHasControls || isPicking;
}

void updatePadData() {
    if (hasOwnMenu()) {
        CfPadTask::updateCfPadData(&sMenuData, &sMenuPad);
    }
    if (sHasControls) {
        CfPadTask::updateCfPadData(&sMenuData, &sMenuPad);
        CfPadTask::updateCfPadData(&sLeaderData, &sLeaderPad);
        *CfGameManager::getCfPadData() = isLeaderPadUsed() ? sLeaderData : sMenuData;
    }
}

static void setCurrentPad(const CPad& pad, const CfPadData& data) {
    static_assert(sizeof(CfPadData) < 0x400); // small enough to copy around every window
    *CfGameManager::getCurrentPad() = pad;
    *CfGameManager::getCfPadData() = data;
    CfGameManager::getCurrentPad()->mPressedButtonFlags &= sValidPresses;
    CfGameManager::getCfPadData()->mPad.mPressedButtonFlags &= sValidPresses;
    CfGameManager::getCfPadData()->mPressedButtonFlags &= sValidPresses;
    CfGameManager::getCfPadData()->mTurboPressButtonFlags &= sValidPresses;
}

void usePadOf(int player) {
    if (sHasControls) {
        setCurrentPad(player == 0 ? sLeaderPad : sMenuPad, player == 0 ? sLeaderData : sMenuData);
    }
}

// Without the controls the pad of the first one is the current one anyway
PadScope::PadScope(int player) : mIsReplaced(player == 1 || (player == 0 && sHasControls)) {
    if (mIsReplaced) {
        mPad = *CfGameManager::getCurrentPad();
        mData = *CfGameManager::getCfPadData();
        setCurrentPad(player == 0 ? sLeaderPad : sMenuPad, player == 0 ? sLeaderData : sMenuData);
    }
}

PadScope::~PadScope() {
    if (mIsReplaced) {
        *CfGameManager::getCurrentPad() = mPad;
        *CfGameManager::getCfPadData() = mData;
    }
}

CPad* getLeaderPad() {
    if (player_menus::isReading(CfGameManager::getPlayer(0))) {
        return CPadManager::getDummyPad();
    }
    if (!sHasControls) {
        return CfGameManager::getCurrentPad();
    }
    // While the screen is divided nothing stops them, also when the last window of a talk of the second one still closes
    return talks::isApart() || CSplitScreen::isActive() ? &sLeaderPad : CPadManager::getDummyPad();
}

void dropPresses(u32 enabledFlags) { sValidPresses &= enabledFlags; }

u32 getPressesOfBoth() {
    const u32 current = CfGameManager::getCurrentPad()->mPressedButtonFlags;
    if (!isPresent()) {
        return current;
    }
    // With the controls the second one's is the menu pad, which is not the current one in a talk of the first
    const u32 menu = sHasControls || hasOwnMenu() ? sMenuPad.mPressedButtonFlags : 0;
    return current | ((sLeaderPad.mPressedButtonFlags | sPad.mPressedButtonFlags | menu) & sValidPresses);
}

namespace {

} // namespace

u32 getPressesOf(int player) {
    const u32 second = sPad.mPressedButtonFlags | (sHasControls || hasOwnMenu() ? sMenuPad.mPressedButtonFlags : 0);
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
    const auto isInMenu = [](int index) {
        const ml::task_owner::Scope owner(index);
        return player_menus::isApart() && !player_menus::isWaiting();
    };
    if (isInMenu(0) != isInMenu(1)) {
        return getPressesOf(isInMenu(0) ? 1 : 0); // those of the other one are for the menu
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
