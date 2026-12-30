#pragma once

#include <types.h>

namespace cf {

// PC version: what one player may do on the party page and in a shop while the others play on. With a single player everything is allowed.
namespace party_changes {

// The equipment of a character can change while they have time for it: not in a fight, a vision or a talk of somebody else.
bool canEquip(int character);

// A shop can take away what they wear: the same, but the talk of the one who sells does not count.
bool canTakeOff(int character);

// Expert Mode: the first player can change the level of everybody, the others only that of their own character. Nobody's
// while they fight or talk.
bool canChangeLevel(int character);
// The one whom the player steers for whom the page is open.
bool isOwnCharacter(int character);

// The party page of one player: who of the party can change places, by their numbers there. The first three are in the
// field. A player can give away their own character and that of the computer that is with them. Whoever is in reserve is
// free. Nobody while somebody else talks: their shop goes by these places.
bool canMove(int place);
bool canSwap(int first, int second);

} // namespace party_changes
} // namespace cf
