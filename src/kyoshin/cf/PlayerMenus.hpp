#pragma once

#include <types.h>
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/Talks.hpp"

namespace cf {

class CfObject;

// PC version: the main menu of one player while the others play on. The game has one menu at a time, which stops
// everybody. With several players it belongs to whoever opens it. As long as nothing but the row of icons and the quest
// log is open it is "apart": in the half of its owner, with their controller, and the time goes on. The other screens of
// the menu take the whole screen and stop everybody, as in the original game.
//
// With a single player no menu is ever apart.
namespace player_menus {

// Once a frame, before it is decided how the screen is divided (split_view::update).
void update();

// A menu opens. Whose it is follows from who asks for it (player_two::getMenuUser).
void begin();
// The number of the player who has the menu open. -1: none is, or not from the main menu.
int getOwner();
// Whether a menu that opens now, or the one that is open, leaves the others alone.
bool canBeApart();
bool isApart();
// A screen of the menu takes the whole screen. Not what covers it for another reason (isWaiting).
bool isFull();
// Something else is for everybody, like the reward of a quest, or has the whole screen. The menu is not visible then.
bool isWaiting();
// Something begins that ends a menu that is apart, like a cutscene. The quest log also when its reader has to fight.
bool isInterrupted();
// The half to draw it in, -1: the whole screen.
int getHalf();

// Whether the menu keeps this one from acting. The first is about the row of icons, as CMainMenu::getInstance() is, and
// the second one also about all screens, as CMainMenu::isOpen().
bool isMainMenuOpenFor(const CfObject* object);
bool isOpenFor(const CfObject* object);
bool isQuestLogOpenFor(const CfObject* object);
// Reads the quest log beside the others: stands still, is not seen by enemies and cannot be hurt.
bool isReading(const CfObject* object);

// While the menu is updated: the controller of its owner, and without the talks of others.
class Scope {
public:
    Scope();

private:
    talks::ObjectScope mTalk;
    player_two::PadScope mPad;
};

} // namespace player_menus
} // namespace cf
