// See PlayerMenus.hpp.

#include "kyoshin/cf/PlayerMenus.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CSysWinBuff.hpp"
#include "kyoshin/CSysWinScenarioLog.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/menu/CMenuGetItemMulti.hpp"
#include "kyoshin/menu/CMenuPTChangeNotice.hpp"
#include "kyoshin/menu/CMenuQuestLog.hpp"
#include "monolib/scn/SplitScreen.hpp"

namespace cf {
namespace player_menus {
namespace {

int s_owner = -1; // that of the last one until the next frame
bool s_wasReading = false;

CfObjectActor* getOwnerObject() { return getOwner() >= 0 ? players::get(getOwner()) : nullptr; }

bool isOwner(const CfObject* object) { return object != nullptr && object == static_cast<CfObject*>(getOwnerObject()); }

} // namespace

void begin() { s_owner = players::get(1) != nullptr && player_two::getMenuUser() == players::get(1) ? 1 : 0; }

int getOwner() {
    if (!CMainMenu::isOpen() || s_owner < 0) {
        return -1; // also when a talk has opened one of the screens
    }
    return s_owner < players::getCount() ? s_owner : 0; // the second player may have left
}

bool canBeApart() {
    return fights::areSeparate() && !CMainMenu::isAnyFullScreenOpen() && CSysWinScenarioLog::getInstance() == nullptr &&
           CSysWinBuff::getInstance() == nullptr;
}

bool isApart() { return CMainMenu::isOpen() && canBeApart(); }

bool isFull() { return CMainMenu::isOpen() && !canBeApart(); }

bool isWaiting() {
    if (!isApart()) {
        return false;
    }
    // Some of these windows are in the middle, over both halves
    return !CSplitScreen::isActive() || CMenuGetItemMulti::isActive() ||
           (CMenuPTChangeNotice::isCreated() && talks::countRunning() == 0) || CUIWindowManager::isTalkCovered();
}

bool isInterrupted() {
    CfObjectActor* owner = getOwnerObject();
    return (gmGameFlags & (GAME_FLAG_EVENT | GAME_FLAG_EVENT_STARTED | GAME_MASK_REALTIME_EVENT | GAME_FLAG_MAP_JUMP |
                           GAME_FLAG_GAME_OVER)) != 0 ||
           CfGameManager::isEventActive() || (CMenuQuestLog::isCreated() && owner != nullptr && (owner->isDead() || fights::isInBattle(owner)));
}

int getHalf() { return isApart() && !isWaiting() ? getOwner() : -1; }

bool isMainMenuOpenFor(const CfObject* object) {
    return isApart() ? isOwner(object) : CMainMenu::getInstance() != nullptr;
}

bool isOpenFor(const CfObject* object) { return CMainMenu::isOpen() && (!isApart() || isOwner(object)); }

bool isQuestLogOpenFor(const CfObject* object) { return CMenuQuestLog::isCreated() && isOpenFor(object); }

bool isReading(const CfObject* object) { return CMenuQuestLog::isCreated() && isApart() && isOwner(object); }

void update() {
    if (!CMainMenu::isOpen()) {
        s_owner = -1;
    } else if (s_owner >= players::getCount()) {
        s_owner = 0; // for good, also when the second controller comes back
    }
    // While another screen of the menu stops everybody the second person has the controls, as in a talk
    if (getOwner() == 1) {
        if (isApart()) {
            player_two::returnControls();
        } else if (!player_two::hasControls()) {
            player_two::takeControls();
        }
    }
    const bool isReadingNow = isReading(getOwnerObject());
    if (isReadingNow && !s_wasReading) {
        talks::forget(players::get(getOwner()));
    }
    s_wasReading = isReadingNow;
}

Scope::Scope() : mTalk(isApart() ? getOwnerObject() : nullptr), mPad(isApart() ? getOwner() : -1) {}

} // namespace player_menus
} // namespace cf
