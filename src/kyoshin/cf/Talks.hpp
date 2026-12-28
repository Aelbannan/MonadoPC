#pragma once

#include <types.h>
#include "monolib/vm/yvm_types.h"

struct CPad;

namespace cf {

class CfObject;
class CfObjectActor;
class CfObjectImplWalker;

// PC version: who talks to whom with several players. The game knows one talk at a time (GAME_FLAG_TALK_EVENT), and
// everything stands still for it. Here it belongs to one player, whoever that is, and as long as its windows fit into
// their half of the screen the others play on: the talk is "apart". What takes the whole screen in between, like the
// window of a quest, stops everybody again.
//
// With a single player no talk is ever apart, and everything is as in the original game.
namespace talks {

// The talk is run by the leader's CfObjectImplWalker, also that of another player.
void begin(CfObjectImplWalker* host, CfObjectActor* talker, CfObject* partner);
// Once a frame, when it is known how the screen is divided (split_view::update).
void update();
void clear(); // the characters go away

// The game flags say that somebody talks, also where a scope hides it.
bool isRunning();
// The player who talks, and a moment longer: scripts ask when they see that it is over. Null: nobody.
CfObjectActor* getTalker();
bool isTalker(const CfObject* object);
// By their number, or -1.
int getOwner();
// What runs the talk, and for scripts also without one: that of the leader.
CfObjectImplWalker* getHost();
// One who says something in the talk belongs to it until its end.
void addSpeaker(const CfObject* object);
bool isSpeaker(const CfObject* object);
// Whether everybody else has been faded out for it, as in the original game.
bool hidesOthers();

bool isApart();
// Whether the talk keeps this one from doing anything else, or it is part of it.
bool isBusy(const CfObject* object);
// Nobody can hurt a player in a talk that goes on beside a fight, and enemies do not see them.
bool isUntouchable(const CfObject* object);
// Whether this player may talk, open a chest or a menu now: there is one of these at a time.
bool canBegin(const CfObject* player);
// GAME_MASK_BUSY of the game flags, without a talk that is apart.
u32 getBusyFlags();

// Whether somebody of the party can say something in the talk: close by and not fighting.
bool canWeighIn(CfObjectActor* member);

// Scripts call the leader "player". In the thread that runs a talk it is whoever talks.
void noteThread(const VMThread* thread);
bool isThread(const VMThread* thread);
CfObjectActor* getScriptPlayer(const VMThread* thread);

// While one is updated who has nothing to do with a talk that is apart, there is none for it: the game asks for its
// flags in many places. Null: for something that belongs to nobody in the talk.
class OthersScope {
public:
    explicit OthersScope(const CfObject* object);
    ~OthersScope();
    OthersScope(const OthersScope&) = delete;
    OthersScope& operator=(const OthersScope&) = delete;

    static bool isActive();

private:
    bool mIsActive;
};

// And in the middle of that the flags as they are, for what runs the talk.
class HostScope {
public:
    HostScope();
    ~HostScope();
    HostScope(const HostScope&) = delete;
    HostScope& operator=(const HostScope&) = delete;

private:
    bool mIsActive;
};

} // namespace talks
} // namespace cf
