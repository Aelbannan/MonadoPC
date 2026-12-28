#pragma once

#include <types.h>

namespace cf {

class CfObjEnumList;
class CfObject;
class CfObjectActor;

// PC version: who fights whom while several players each have a view of their own. There is one battle in the game
// (CBattleManager), and every player is in it or out of it on their own: they join when they attack or are hit, and
// leave when no enemy of theirs is left. A member that the computer moves helps the nearest player who fights.
//
// Without a split screen all are in the battle of the leader, as in the original game, and the functions say so.
namespace fights {

bool areSeparate();

// Once a frame: whom each member helps, and who is done with a fight while others go on.
void update();

// The player whose side the member is on: a player their own, others the one they help, or the leader.
CfObjectActor* getLeader(const CfObjectActor* member);
// The one that a member walks with and is put next to. For players that is always the first one.
CfObjectActor* getFollowed(const CfObjectActor* member);
// Whether the computer may take this member into the battle of getLeader(), or keep it there. Not when that one is far.
bool canHelp(const CfObjectActor* member);

// Whether an enemy in the battle has to do with this member: they aim at each other, or one of the same side is
// involved, or it is close to somebody who already fights.
bool hasEnemies(CfObjectActor* member);
// Whether there is a battle for this member, so that menus, talks and the like have to wait. Null: for anybody.
bool isInBattle(CfObjectActor* member);
// The same for all players: nobody has time for the world.
bool isEverybodyInBattle();
// Whether a menu is open although somebody fights. What would disturb that has to wait: other members, equipment or
// arts, another place or time of day, and a save.
bool isAnybodyElseInBattle();
// While a player talks, and until they are back after it, no enemy can be seen. Those who fight keep their targets.
bool areEnemiesHidden();
// Whether the display of the battle belongs into a half of the screen: that of a player who fights or has just done so.
bool isShownInHalf(int half);

// Keeps what `member` can have to do with: its own enemies, or for allies and as an enemy those in reach.
void filterInReach(CfObjEnumList* list, const CfObjectActor* member);

// Keeps the members of the party who fight with this player and take their orders.
void keepSide(CfObjEnumList* list, const CfObjectActor* leader);
// Keeps the side that an enemy joins the battle against: that of its target, or of who attacks it. All if there is none.
void filterOpponents(CfObjEnumList* list, CfObjectActor* enemy);

// Whether hate does not go from one to the other: they are in different fights.
bool areApart(const CfObjectActor* a, const CfObjectActor* b);
// The leader for the actions of the computer: that of the member's side, or of the one that an enemy is after.
void appendLeader(CfObjEnumList* list, const CfObjectActor* member);

// Whether the member has no time for a menu, a talk or a chest: in battle, or while there is a chain attack.
bool isOccupied(CfObjectActor* member);

// A chain attack stops only those who are close to it: players who are not, with the members that help them and the
// enemies that are after them, go on. It is decided when the chain begins, and who goes on then does so to its end,
// wherever they go. CChain::isRunningFor asks for the state of the chain too.
void onChainStart(CfObjectActor* starter);
void onChainEnd();
bool isApartFromChain(const CfObject* object);
bool isAnybodyApartFromChain();
// Keeps the ones that the chain concerns.
void keepInChain(CfObjEnumList* list);
// The halves of the screen that show the chain, or the last one: one bit for each.
u32 getChainHalves();
// Whether `member` would be close enough to take part in a chain of `starter`.
bool canChain(const CfObjectActor* member, const CfObjectActor* starter);

// A member has left the battle (CBattleManager::unregisterBattleActor).
void onLeave(const CfObjectActor* member);
// A member has stolen something. It is handed out when that side is done.
void onTheft(const CfObjectActor* member);

} // namespace fights
} // namespace cf
