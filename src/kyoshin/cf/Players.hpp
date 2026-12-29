#pragma once

#include <types.h>
#include "monolib/math/CVec3.hpp"

namespace cf {

class CfObject;
class CfObjectActor;

// PC version: the characters of the active party that belong to a person, whoever moves them right now (an event may).
// Rules and limits that hold for each of them go through here instead of naming the first or the second one. Without
// another person that is the leader alone, and everything is as in the original game.
namespace players {

// The members of the active party, and so the most that can play
constexpr int kMaxCount = 3;

bool isPlayer(const CfObject* object);
// Another one than the leader. Never with a single player.
bool isOther(const CfObject* object);
// At least 1. What there may be at once of everything around a player goes by it.
int getCount();
// From 0, the leader first. Null from getCount() on, and when the leader is not there.
CfObjectActor* get(int index);
// The place in the party (CfGameManager::getPlayer) of the player with this index, or -1
int getSlot(int index);

// The nearest other player who is alive, or null. `mayFall`: also one that has fallen to their death and comes back.
CfObjectActor* findOther(CfObjectActor* actor, bool mayFall);

// Where the world has to be there: around every player, who may be anywhere.
// Returns how many places there are, none without a leader.
int getPlaces(ml::CVec3 (&places)[kMaxCount]);

} // namespace players
} // namespace cf
