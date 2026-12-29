#pragma once

#include <types.h>

namespace cf {

// PC version: what one player may do on the party page and in a shop while the others play on. With a single player everything is allowed.
namespace party_changes {

// The equipment of a character can change while they have time for it: not in a fight, a vision or a talk of somebody else.
bool canEquip(int character);

// A shop can take away what they wear: the same, but the talk of the one who sells does not count.
bool canTakeOff(int character);

} // namespace party_changes
} // namespace cf
