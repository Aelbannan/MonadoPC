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
#include "kyoshin/menu/CMenuEnhancements.hpp"
#include "kyoshin/menu/CMenuOption.hpp"
#include "kyoshin/menu/CMenuQuestLog.hpp"
#include "kyoshin/menu/CMenuSave.hpp"
#include "kyoshin/menu/CMenuSkipTimer.hpp"
#include "kyoshin/menu/CMenuTutorialList.hpp"
#include "monolib/scn/SplitScreen.hpp"

#include <algorithm>

namespace cf {
namespace player_menus {
namespace {

using ml::task_owner::kNobody;

static_assert(ml::task_owner::kMaxCount == players::kMaxCount);

bool s_wasReading[players::kMaxCount] = {};

int getIndex(const CfObject* object) {
    for (int i = 0; object != nullptr && i < players::getCount(); i++) {
        if (object == static_cast<CfObject*>(players::get(i))) {
            return i;
        }
    }
    return kNobody;
}

CfObjectActor* getOwnerObject() { return getOwner() >= 0 ? players::get(getOwner()) : nullptr; }

// The player from whose menu that is open which takes the whole screen. kNobody also when a talk or an event has opened it.
int getFullOwner() {
    const CProcess* screen = nullptr;
    if (CMenuSave::isCreated()) {
        screen = CMenuSave::sInstance;
    } else if (CMenuOption::isCreated()) {
        screen = CMenuOption::sInstance;
    } else if (CMenuEnhancements::isCreated()) {
        screen = CMenuEnhancements::sInstance;
    } else if (CMenuSkipTimer::isCreated()) {
        screen = CMenuSkipTimer::sInstance;
    } else {
        screen = CSysWinScenarioLog::getInstance();
    }
    return screen != nullptr && !CMenuItem::isForEverybody() ? screen->getTaskOwner() : kNobody;
}

bool isPageOpenOf(int player) {
    const ml::task_owner::Scope owner(player);
    return CMainMenu::isAnyPageOpen();
}

// Something else than the menu of this player takes the whole screen.
bool isCoveredFor(int player) { return fights::areSeparate() && !canBeApart() && getFullOwner() != player; }

} // namespace

int getAsker() {
    const int owner = ml::task_owner::get();
    return owner != kNobody ? owner : std::max(getIndex(player_two::getMenuUser()), 0);
}

bool isOpenOf(int player) {
    return player >= 0 && (CMainMenu::sInstance.of(player) != nullptr || isPageOpenOf(player) || getFullOwner() == player);
}

int getOwner() {
    const int owner = ml::task_owner::get();
    if (owner != kNobody) {
        return isOpenOf(owner) ? owner : -1;
    }
    for (int i = 0; i < players::kMaxCount; i++) {
        if (isOpenOf(i)) {
            return i;
        }
    }
    return -1;
}

bool hasOwnerLeft() { return ml::task_owner::get() >= players::getCount(); }

bool canBeApart() {
    return fights::areSeparate() && !CMainMenu::isAnyFullScreenOpen() && CSysWinScenarioLog::getInstance() == nullptr &&
           CSysWinBuff::getInstance() == nullptr;
}

bool isApart() { return CMainMenu::isOpen() && canBeApart(); }

bool isFull() {
    const ml::task_owner::Scope anybody(kNobody);
    return CMainMenu::isOpen() && !canBeApart();
}

bool isWaiting() {
    const int owner = ml::task_owner::get();
    if (owner == kNobody || !fights::areSeparate()) {
        return false; // the item list that is for everybody
    }
    if (!canBeApart()) {
        return isCoveredFor(owner);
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
    return canBeApart() ? isOpenOf(getIndex(object)) : CMainMenu::getInstance() != nullptr;
}

bool isOpenFor(const CfObject* object) {
    const ml::task_owner::Scope anybody(kNobody);
    return canBeApart() ? isOpenOf(getIndex(object)) : CMainMenu::isOpen();
}

bool isAnyPageOpenFor(const CfObject* object) { return isPageOpenOf(getIndex(object)) || CMainMenu::isAnyFullScreenOpen(); }

bool canTravel() {
    if (fights::areSeparate()) {
        for (int i = 0; i < players::getCount(); i++) {
            if (i != getOwner() && isPageOpenOf(i)) {
                return false;
            }
        }
    }
    return !fights::isAnybodyElseInBattle() && (!fights::areSeparate() || talks::countRunning() == 0);
}

bool isNoticePageOpenFor(const CfObject* object) {
    const ml::task_owner::Scope owner(canBeApart() ? getIndex(object) : kNobody);
    return CMenuQuestLog::isCreated() || CMenuKizunagram::isCreated() || CMenuTutorialList::isCreated() ||
           CMenuMakeCrystal::isCreated();
}

bool isReading(const CfObject* object) {
    const int player = canBeApart() ? getIndex(object) : kNobody;
    return player != kNobody && isPageOpenOf(player);
}

void update() {
    // While another screen of the menu stops everybody the second person has the controls, as in a talk
    if (isOpenOf(1) && !isCoveredFor(1) && players::getCount() > 1) {
        if (canBeApart()) {
            player_two::returnControls();
        } else if (!player_two::hasControls()) {
            player_two::takeControls();
        }
    } else if (getFullOwner() == 0) {
        player_two::returnControls(); // just after a talk of the second one
    }
    for (int i = 0; i < players::kMaxCount; i++) {
        const bool isReadingNow = i < players::getCount() && isReading(players::get(i));
        if (isReadingNow && !s_wasReading[i]) {
            talks::forget(players::get(i));
        }
        s_wasReading[i] = isReadingNow;
    }
}

Scope::Scope() : mTalk(isApart() ? getOwnerObject() : nullptr), mPad(isApart() ? getOwner() : -1) {}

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
    if (hasOwnerLeft()) {
        isRemoved = true;
        return false;
    }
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
