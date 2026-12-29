#pragma once

#include <functional>
#include <types.h>
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/Talks.hpp"
#include "monolib/work/TaskOwner.hpp"

namespace cf {

class CfObject;

// PC version: the main menu of each player while the others play on. The game has one menu at a time, which stops
// everybody. With several players each can have their own. The row of icons and most of its pages are "apart": in the half
// of their owner, with their controller, and the time goes on. The others (CMainMenu::isAnyFullScreenOpen) take the whole
// screen and stop everybody, as in the original game, and then the menus of the others wait.
//
// Whose menu is meant follows from the task that runs (TaskOwner.hpp): the menus are tasks of their player. What is asked
// here for "the" menu is about that one, and in a task of nobody, like the world or the display, about that of anybody.
//
// With a single player no menu is ever apart.
namespace player_menus {

// Once a frame, before it is decided how the screen is divided (split_view::update).
void update();

// The number of the player for whom a menu opens now: that of the task that runs, or who asks for it
// (player_two::getMenuUser).
int getAsker();

// While a menu opens: whose it is.
class OwnerScope : public ml::task_owner::Scope {
public:
    explicit OwnerScope(int player = -1) : Scope(player >= 0 ? player : getAsker()) {} // -1: getAsker
};

// The number of the player who has the menu open, or of the first of them. -1: none is, or not from the main menu.
int getOwner();
bool isOpenOf(int player);
// The second player has left, and their menu closes.
bool hasOwnerLeft();
// Whether a menu that opens now, or the one that is open, leaves the others alone.
bool canBeApart();
bool isApart();
// A screen of a menu takes the whole screen. Not what covers it for another reason (isWaiting).
bool isFull();
// Something else is for everybody, like the reward of a quest, or has the whole screen, like a save screen that a talk or
// another player has opened. The menu is not visible then.
bool isWaiting();
// Something begins that ends a menu that is apart, like a cutscene. A page also when its reader has to fight.
bool isInterrupted();
// The half to draw it in, -1: the whole screen.
int getHalf();

// Whether a menu keeps this one from acting. The first is about the row of icons, as CMainMenu::getInstance() is, and
// the second one also about all screens, as CMainMenu::isOpen().
bool isMainMenuOpenFor(const CfObject* object);
bool isOpenFor(const CfObject* object);
// Whether no other page can open for this one, who has one, or since something takes the whole screen.
bool isAnyPageOpenFor(const CfObject* object);
// Whether the menu may take everybody to another place: not while another player fights, talks or reads a page.
bool canTravel();
// One of the pages that a notice or a talk can open without the row of icons.
bool isNoticePageOpenFor(const CfObject* object);
// Is in a page of the menu beside the others: stands still, is not seen by enemies and cannot be hurt.
bool isReading(const CfObject* object);

// While the menu is updated: the controller of its owner, and without the talks of others.
class Scope {
public:
    Scope();

private:
    talks::ObjectScope mTalk;
    player_two::PadScope mPad;
};

// What a page of the menu does beside the others. In a full screen, or alone, it stops the time as always.
class Page {
public:
    // Some pages also count for getMenuDepth
    explicit Page(bool isCounted) : mIsCounted(isCounted) {}

    void begin();
    void end();
    // Once a frame, before anything else and inside of a Scope. Without it the page does nothing in this frame, and with
    // `isRemoved` it closes; the row of icons goes as well then (CMainMenu::moveMain).
    bool update(bool& isRemoved);

    // The background and what covers it fill the half, and the rest is smaller there. Nothing while the page waits.
    static void draw(const std::function<void()>& drawBackground, const std::function<void()>& drawPage,
                     const std::function<void()>& drawCover = nullptr);

private:
    void stopTime(bool stops);

    bool mIsCounted;
    bool mStopsTime = false;
};

} // namespace player_menus
} // namespace cf
