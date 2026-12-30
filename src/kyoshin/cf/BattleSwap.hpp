#pragma once

#include <types.h>
#include "kyoshin/cf/BattleSwapEligibility.hpp"

namespace cf {

class CfObject;
class CfObjectActor;

// PC version: in-battle character swapping for Player 1.
// Swaps CfGameManager::mPlayers[0] in-place while preserving CtrlObjectParamWork::getSlots()
// and gmLeaderId, and automatically reverts to the original field leader when battle ends.
namespace battle_swap {

// True when the feature is enabled and P1 is currently controlling a non-leader party member.
bool isSwapped();

// True when P1 is currently controlling `obj` as a swapped-in non-leader party member.
bool isControlling(const CfObject* obj);

// True when `obj` is the original field leader currently swapped out to AI control.
bool isSwappedOut(const CfObject* obj);

// Character ID (mDataIndex) of the currently controlled actor when swapped, or 0.
u16 getActiveCharId();

// The actor P1 is currently controlling: the swapped-in character when swapped, else CfGameManager::getLeader().
CfObjectActor* getControlledActor();

// Once per frame before fights::update() and before object controllers update.
void update();

// Cycle to the next (+1) or previous (-1) eligible party member in stable slot order. Returns true if swapped.
bool cycle(int direction = 1);
bool cycleNext();

// Swap P1 control to a specific live party actor (or back to the original field leader).
bool swapTo(CfObjectActor* target);

// Re-applies the active swap after CChain / CVisionTell calls CfGameManager::reorderPlayers().
void reapplyAfterReorder();

// Reverts control back to the original field leader (slot 0) and restores camera/selector/AI tables.
void revertToLeader();

// Hard-resets static state (called when mPlayers is cleared on map init/teardown/reset).
void reset();

} // namespace battle_swap
} // namespace cf
