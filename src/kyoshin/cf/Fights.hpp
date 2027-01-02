#pragma once

#include <types.h>

namespace cf {

class CfObjEnumList;
class CfObject;
class CfObjectActor;

// PC version: who fights whom with several players. There is one battle in the game
// (CBattleManager), and every player is in it or out of it on their own: they join when they attack or are hit, and
// leave when no enemy of theirs is left. A member that the computer moves helps the nearest player who fights.
//
// With a single player all are in the battle of the leader, as in the original game, and the functions say so.
namespace fights {

bool areSeparate();

// Once a frame: whom each member helps, and who is done with a fight while others go on.
void update();

// At the end of a mission, which can come in the middle of a fight: nothing of it is there in the next one.
void reset();

// The player whose side the member is on: a player their own, others the one they help, or the leader.
CfObjectActor* getLeader(const CfObjectActor* member);
// The one that a member walks with and is put next to. For players that is always the first one.
CfObjectActor* getFollowed(const CfObjectActor* member);
// Whether the computer may take this member into the battle of getLeader(), or keep it there. Not when that one is far.
bool canHelp(const CfObjectActor* member);
// Whether an art of `user` for allies can go to this member: only to those who are close.
bool canReachAlly(const CfObjectActor* user, const CfObjectActor* member);

// Whether an enemy in the battle has to do with this member: they aim at each other, or one of the same side is
// involved, or it is close to somebody who already fights.
bool hasEnemies(CfObjectActor* member);
// Whether there is a battle for this member, so that menus, talks and the like have to wait. Null: for anybody.
bool isInBattle(CfObjectActor* member);
// The same for a character of the party by its number, beside a player who does not fight. Its equipment, arts and skills
// have to stay as they are.
bool isCharacterInBattle(int character);
// The same for all players: nobody has time for the world.
bool isEverybodyInBattle();
// Whether a menu is open although somebody fights. What would disturb that has to wait: other members, equipment or
// arts, another place or time of day, and a save.
bool isAnybodyElseInBattle();
// While a talk stops everybody, and until the enemies are back after it, none can be seen. Those who fight keep their
// targets.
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

// Whether the member has no time for a menu, a talk or a chest: in battle, or while something stops the time.
bool isOccupied(CfObjectActor* member);

// What stops the time, or slows it down, one of them after the other.
enum Interruption {
    CHAIN,    // CChain
    VISION,   // CVision: while it acts out the attack, and when the enemy carries it out
    TELL,     // CVisionTell: the turn of the member that is warned
    SLOWDOWN, // when a vision has been changed
    INTERRUPTION_COUNT
};

// It stops only those who are close to it: players who are not, with the members that help them and the enemies that are
// after them, are left alone and go on. That is decided when it begins, and who goes on then does so to its end, wherever
// they go. `target`: null for the one that `starter` is after.
//
// Visions are Shulk's: while he is on the field they are for him, for players close to him and for the target. An attack
// far from him is not foreseen (canForesee). Without him it goes by the distance to the attack, like the others.
bool canForesee(const CfObjectActor* attacker, const CfObjectActor* target);
void onInterruptionStart(Interruption kind, CfObjectActor* starter, CfObjectActor* target = nullptr, bool isForAll = false);
void onInterruptionEnd(Interruption kind);
// Whether something stops the time now and leaves this one alone. The isRunningFor functions ask for its state too.
bool isLeftAlone(const CfObject* object);
bool isAnybodyLeftAlone();
// Whether lifts and the like go on during a vision, for a player whom it leaves alone. Not when one of those it stops
// stands on a lift. Null: they stop, or there is no vision.
const CfObject* getUserBesideVision();
// The first player who stands and whom such an attack would concern, or whom the present vision does: their number, or -1.
int findViewer(CfObjectActor* attacker, CfObjectActor* target);
int findViewer();
void removeLeftAlone(CfObjEnumList* list);

// A chain attack of the party, and the turn of a member that is warned, make the one whose turn it is the leader, and the
// player picks an art for them. Each player picks for their own character; whoever has begun it picks for the members
// that the computer moves.
//
// The place in the party that they take for their turn (CfGameManager::swapLeader), and so the arts palette that is for
// them: 0, or that of the player who is there when the first one is left alone and goes on as the leader.
int getTurnSlot();
// The same for one of the party: the place whose palette and prompts are for them, or 0.
int getPaletteSlot(const CfObject* member);
// The place of the player who presses the button for the talent art of this member: as above, and otherwise the
// player who steers it. -1: nobody.
int getPromptSlot(const CfObject* member);
// The player who picks now, by their number. 0 when there is no such turn.
int getPicker();
// Whether nobody is there to pick any more: the player whose palette it is has left.
bool isPickerGone();
// The halves of the screen that show it, or the last one of its kind: one bit for each.
u32 getHalves(Interruption kind);
u32 getHalves(); // of the present one

// Whether a vision stops this one now, or holds it for its attack: the vision itself goes on in time (CVision::isPlaying).
bool isInVision(const CfObject* object);
// Whether a vision or a talk takes this half of the screen from the displays, while the other one goes on.
bool isHalfBusy(int half);
// Whether the last vision concerns this player, who may then warn others of it.
bool isVisionOf(const CfObjectActor* player);
// GAME_MASK_BUSY of the game flags, without a vision or a talk (Talks.hpp) that leaves somebody alone.
u32 getBusyFlags();

// While one that a vision leaves alone is updated, there is none for it: the game asks for GAME_FLAG_VISION_EVENT in
// some hundred places. What it does to those of the vision must not count twice or be lost with what the vision puts
// back, see CVision::isFromOutside.
class LeftAloneScope {
public:
    explicit LeftAloneScope(const CfObject* object);
    ~LeftAloneScope();
    LeftAloneScope(const LeftAloneScope&) = delete;
    LeftAloneScope& operator=(const LeftAloneScope&) = delete;

    static bool isActive() { return sIsActive; }

private:
    static inline bool sIsActive = false;
    bool mIsActive;
};
// Whether `member` would be close enough to take part in a chain of `starter`.
bool canChain(const CfObjectActor* member, const CfObjectActor* starter);
// Whether `member` would be one of those whom the warning of `caller` about this attacker stops.
bool canWarn(const CfObjectActor* member, CfObjectActor* caller, CfObjectActor* attacker);

// A member has left the battle (CBattleManager::unregisterBattleActor).
void onLeave(const CfObjectActor* member);
// A member has stolen something. It is handed out when that side is done.
void onTheft(const CfObjectActor* member);

// Battle-Start Zeal shared-group tracking so non-stacking buffs and awards apply once per shared battle start.
u32 nextBattleStartGroupId();
bool claimBattleStartSideEffects(u32 groupId);

} // namespace fights
} // namespace cf
