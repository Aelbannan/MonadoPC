#pragma once

#include <types.h>

struct CPad;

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
void openMainMenu();
bool hasControls();
// Whose menu it is: the one who has the controls
CfObjectActor* getMenuUser();
// Their controller in the place of the first one, once a frame after updatePad, for a menu or while they pick the arts in
// a chain attack that both take part in (fights::getPicker). Returns whether it is.
bool replaceCurrentPad();
// Then the CfPadData of both.
void updatePadData();
// While the second person has the controls and both talk: puts the controller of the first (0) or of the second one in its
// place, for what is updated now.
void usePadOf(int player);
// What the first person plays with, and nothing while a menu of the second one stops the game.
CPad* getLeaderPad();
// The buttons that either of them has just pressed, for a window that is for both.
u32 getPressesOfBoth();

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
