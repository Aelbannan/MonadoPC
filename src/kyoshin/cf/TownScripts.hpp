#pragma once

#include <types.h>

namespace cf {

class CfObjectColl;

// PC version: a town or a quarter of one (CfObjectColl::AREA_TOWN) has a script that makes its people. In the original one
// of them runs, that of the town the leader is in. Here every player has the script of the town they are in. That of the
// leader still goes through CfGameManager::startAreaScript and stopAreaScript, this keeps the others and hands a script
// over when the leader enters or leaves the town of somebody else, so that nobody there disappears for a moment.
namespace town_scripts {

// The leader leaves this town, which has its script for the day or the night. Whether its script goes on for another player.
bool leave(u32 town, bool isDay);
// The leader enters this town. Whether its script already ran for another player.
bool enter(u32 town, bool isDay);
// Whether the script runs for another player than the leader.
bool isKept(u32 town);

// Starts and stops the scripts of the others, once per frame.
void update();
// Forgets them all, for another map.
void clear();

// The town whose script has its file at this address, or 0. For the people it makes (CfObject::mTown).
u32 findTown(const void* script);

} // namespace town_scripts
} // namespace cf
