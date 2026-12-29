// See PlayerMenus.hpp.

#include "kyoshin/cf/PlayerMenus.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CSysWinBuff.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/CSysWinScenarioLog.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/makecrystal/CMenuMakeCrystal.hpp"
#include "kyoshin/menu/CMenuGetItemMulti.hpp"
#include "kyoshin/menu/CMenuItem.hpp"
#include "kyoshin/menu/CMenuKizunagram.hpp"
#include "kyoshin/menu/CMenuPTChangeNotice.hpp"
#include "kyoshin/menu/CMenuQuestLog.hpp"
#include "kyoshin/menu/CMenuTutorialList.hpp"
#include "monolib/scn/SplitScreen.hpp"

#include <algorithm>

namespace cf {
namespace player_menus {
namespace {

int s_owner = -1; // that of the last one until the next frame
bool s_wasReading = false;
bool s_isForAll = false; // see ForAllScope

CfObjectActor* getOwnerObject() { return getOwner() >= 0 ? players::get(getOwner()) : nullptr; }

// A talk, or a window for everybody, has opened a full screen while somebody has the menu open.
bool isCovered() {
    return fights::areSeparate() && getOwner() >= 0 && CMainMenu::isAnyFullScreenOpen() &&
           (CMainMenu::isAnyPageOpen() || CMenuItem::isForEverybody() || talks::countRunning() != 0);
}

bool isOwner(const CfObject* object) { return object != nullptr && object == static_cast<CfObject*>(getOwnerObject()); }

} // namespace

void begin() { s_owner = players::get(1) != nullptr && player_two::getMenuUser() == players::get(1) ? 1 : 0; }

bool beginFromTalk() {
    if (CMainMenu::isOpen()) {
        return false;
    }
    s_owner = std::max(talks::getOwner(), 0);
    return true;
}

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
    if (s_isForAll) {
        return false;
    }
    if (isCovered()) {
        return true;
    }
    if (!isApart()) {
        return false;
    }
    // Some of these windows are in the middle, over both halves
    return !CSplitScreen::isActive() || CMenuGetItemMulti::isForEverybody() ||
           (CMenuPTChangeNotice::isCreated() && talks::countRunning() == 0) || CUIWindowManager::isTalkCovered();
}

bool isInterrupted() {
    CfObjectActor* owner = getOwnerObject();
    return (gmGameFlags & (GAME_FLAG_EVENT | GAME_FLAG_EVENT_STARTED | GAME_MASK_REALTIME_EVENT | GAME_FLAG_MAP_JUMP |
                           GAME_FLAG_GAME_OVER)) != 0 ||
           CfGameManager::isEventActive() || (CMainMenu::isAnyMenuOpen() && owner != nullptr && (owner->isDead() || fights::isInBattle(owner)));
}

int getHalf() { return isApart() && !isWaiting() ? getOwner() : -1; }

bool isMainMenuOpenFor(const CfObject* object) {
    return isApart() ? isOwner(object) : CMainMenu::getInstance() != nullptr;
}

bool isOpenFor(const CfObject* object) { return CMainMenu::isOpen() && (!isApart() || isOwner(object)); }

bool canTravel() { return !fights::isAnybodyElseInBattle() && (!fights::areSeparate() || talks::countRunning() == 0); }

bool isNoticePageOpenFor(const CfObject* object) {
    return (CMenuQuestLog::isCreated() || CMenuKizunagram::isCreated() || CMenuTutorialList::isCreated() ||
            CMenuMakeCrystal::isCreated()) && isOpenFor(object);
}

bool isReading(const CfObject* object) { return CMainMenu::isAnyMenuOpen() && isApart() && isOwner(object); }

void update() {
    if (!CMainMenu::isOpen()) {
        s_owner = -1;
    } else if (s_owner >= players::getCount()) {
        s_owner = 0; // for good, also when the second controller comes back
    }
    // While another screen of the menu stops everybody the second person has the controls, as in a talk
    if (getOwner() == 1 && !isCovered()) {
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

ForAllScope::ForAllScope(bool isForAll) : mWasForAll(s_isForAll) { s_isForAll = isForAll; }

ForAllScope::~ForAllScope() { s_isForAll = mWasForAll; }

void Page::begin() {
    if (!canBeApart()) {
        stopTime(true);
    }
}

void Page::end() {
    if (mStopsTime) {
        stopTime(false);
    }
}

void Page::stopTime(bool stops) {
    mStopsTime = stops;
    if (mIsCounted) {
        stops ? pushMenuDepth() : popMenuDepth();
        stops = getMenuDepth() != 0;
    }
    CfGameManager::setTimeStop(stops);
}

bool Page::update(bool& isRemoved) {
    if (isApart() == mStopsTime) {
        stopTime(!mStopsTime); // another player has joined or left meanwhile
    }
    if (!mStopsTime && isInterrupted()) {
        isRemoved = true;
        return false;
    }
    return !isWaiting();
}

void Page::draw(const std::function<void()>& drawBackground, const std::function<void()>& drawPage,
                const std::function<void()>& drawCover) {
    if (isWaiting()) {
        return;
    }
    drawInHalf(getHalf(), 1.0f, drawBackground);
    drawInHalf(getHalf(), SHOP_SPLIT_SCALE, drawPage);
    if (drawCover) {
        drawInHalf(getHalf(), 1.0f, drawCover);
    }
}

} // namespace player_menus
} // namespace cf
