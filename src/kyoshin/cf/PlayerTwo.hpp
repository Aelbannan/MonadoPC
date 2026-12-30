#pragma once

#include <functional>
#include <types.h>
#include "kyoshin/cf/CfPadData.hpp"

namespace cf {

class CfObject;
class CfObjectActor;

// PC version: a second person can steer the second member of the party. The leader stays with
// the first one. Each has half of the screen (SplitView.hpp). See CtrlPartner.
//
// The menus, talks and shops are there once for both and read the current controller. Whoever opens one has it: for
// the second person their controller takes the place of the first one, until all of it is closed. Neither character
// moves meanwhile, except beside a talk (Talks.hpp).
namespace player_two {

// Takes over the second controller, once a frame. `enabledFlags`: the inputs that the game listens to.
void updatePad(u32 enabledFlags);
// Port 1 has to stay connected (CfPadTask).
bool isEnabled();
// The setting is on and there is a second controller.
bool isPresent();
// Without any input while they have the controls, which are for the menu then.
CPad* getPad();

// The second person has just opened a menu or begun a talk.
void takeControls();
// Of either one, by their number.
void openMainMenu(int player);
// `open` opens a page of the menu for them, and returns whether it has.
void openMenu(int player, const std::function<bool()>& open);
// The first one has them again, though the menu of the second one stays open beside them (PlayerMenus.hpp).
void returnControls();
bool hasControls();
// Whose menu it is: that of the task that runs (TaskOwner.hpp), or the one who has the controls
CfObjectActor* getMenuUser();
// Whether the pad of the first one is not that of the game now, but getLeaderPad.
bool isLeaderPadReplaced();
// Their controller in the place of the first one, once a frame after updatePad, for a menu or while they pick the arts in
// a chain attack that both take part in (fights::getPicker). Returns whether it is.
bool replaceCurrentPad();
// Then the CfPadData of both.
void updatePadData();
// While the second person has the controls and both talk: puts the controller of the first (0) or of the second one in its
// place, for what is updated now.
void usePadOf(int player);
// What the first person plays with. Nothing while a menu of the second one stops the game, or they are in a page of theirs.
CPad* getLeaderPad();
// The game switches off all other buttons in the middle of a frame.
void dropPresses(u32 enabledFlags);
// The buttons that either of them has just pressed, for a window that is for both.
u32 getPressesOfBoth();
// And those of one of them, by their number.
u32 getPressesOf(int player);
// For a message window: either may close it. But one of a talk (its ID, 0: none) belongs to the one who talks, one beside
// a talk to the other one, and one in the menu of the second one to them.
u32 getPressesForMessage(u32 talkId, int player = -1); // player: the only one it is for, -1: nobody in particular

// The controller of one of them in the place of the current one, for their menu beside the others. -1: it stays.
class PadScope {
public:
    explicit PadScope(int player);
    ~PadScope();
    PadScope(const PadScope&) = delete;
    PadScope& operator=(const PadScope&) = delete;

private:
    bool mIsReplaced;
    CPad mPad;
    CfPadData mData;
};

// Whether the second person steers this object.
bool isSteering(const CfObject* object);
// Events, visions and a chain attack that everybody is close to move the whole party.
bool isPartyMoved();
// The member of the second person moves without them: with the party, or in a chain attack that only they are close to.
bool isLeftToComputer();
// Whether a person steers it right now and not the computer: the leader, or the second member.
bool isSteeredByPerson(const CfObject* object);

} // namespace player_two
} // namespace cf
