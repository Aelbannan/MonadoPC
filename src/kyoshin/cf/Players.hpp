#pragma once

#include <types.h>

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
// At least 1
int getCount();
// From 0, the leader first. Null from getCount() on, and when the leader is not there.
CfObjectActor* get(int index);

// The nearest other player who is alive, or null. `mayFall`: also one that has fallen to their death and comes back.
CfObjectActor* findOther(CfObjectActor* actor, bool mayFall);

} // namespace players
} // namespace cf
