#pragma once

#include <types.h>
#include "kyoshin/cf/Players.hpp"
#include "monolib/vm/yvm_types.h"

struct CPad;

namespace cf {

class CfObject;
class CfObjectActor;
class CfObjectImplWalker;

// PC version: who talks to whom with several players. The game knows one talk at a time (GAME_FLAG_TALK_EVENT), and
// everything stands still for it. Here each talk belongs to one player, whoever that is, and every player can have one.
// As long as their windows fit into the half of their player the others play on: the talks are "apart". What takes the
// whole screen in between, like the window of a quest, stops everybody again, also a second talk (isHeld).
//
// The code of a talk asks for "the" talk in many places: its flags, its windows, the answer picked, the controller. So
// one of the talks is the current one while its script, windows and characters are updated (the scopes below), and all
// of that means this talk then. Outside of them it is the first one, and the flags say that anybody talks.
//
// With a single player no talk is ever apart, there is never a second one, and everything is as in the original game.
namespace talks {

constexpr int kMaxCount = players::kMaxCount;

// The talk is run by the leader's CfObjectImplWalker, also that of another player. `flags`: of GAME_MASK_TALK.
void begin(CfObjectImplWalker* host, CfObjectActor* talker, CfObject* partner, u32 flags);
// Once a frame, when it is known how the screen is divided (split_view::update).
void update();
// The first part of it, with which one of several talks goes on when the screen is not divided.
void chooseShown(bool isDivided);
void clear(); // the characters go away

// Whether anybody talks, also where a scope hides it.
bool isRunning();
bool isRunningOf(int player);
int countRunning();

// Of the current talk. The player who talks, and a moment longer: scripts ask when they see that it is over. Null: nobody.
CfObjectActor* getTalker();
CfObjectActor* getTalkerAt(int index);
// These only look, and do not make the talk the current one. For something outside of the game, like the test commands.
int getOwnerAt(int index);
int getOwnerOfId(u32 id);
bool isWaitingAt(int index); // held or covered, see below
// By their number, or -1.
int getOwner();
// Its place among those that run, which it keeps until its end. Without a talk that of the first.
int getPlace();
// What runs the talk, and for scripts also without one: that of the leader.
CfObjectImplWalker* getHost();
// One who says something in the talk belongs to it until its end.
void addSpeaker(const CfObject* object);
// Once a frame: whether the talk ends since the talker has nothing under their feet. With several players not after a
// single frame, which happens on uneven ground: the script goes on, and its text would belong to nobody and stop everybody.
bool hasLostGround(bool isInAir);
// Whether everybody else has been faded out for it, as in the original game.
bool hidesOthers();
// Whether somebody of the party can say something in the talk: close by, not fighting and not in another one.
bool canWeighIn(CfObjectActor* member);
// It waits for another one that has the whole screen.
bool isHeld();
// Something that is not part of the current talk covers the whole screen, like a tutorial or the reward of another talk
// that is already over. The buttons are for that, and the windows of the talk wait.
bool isCovered();
// Identifies the talk for its windows. 0: none.
u32 getId();
// Whose windows have the whole screen while several talk. -1: nobody's.
int getShownOwner();
// Whose controller the game reads now, while the second person has the controls. -1: that of whoever has them.
int getPadOwner();

// Of any talk
bool isTalker(const CfObject* object);
bool isSpeaker(const CfObject* object);
// Whether the object is part of the current talk, or of none.
bool isOfCurrent(const CfObject* object);
// The flags as the talk of this object has them.
u32 getFlagsOf(const CfObject* object);

bool isApart();
// For a shop that has stopped the time: lets it go on when a player has joined and does not stand still for it.
void releaseTime(bool& stopsTime);
// Whether a talk keeps this one from doing anything else, or it is part of one.
bool isBusy(const CfObject* object);
// Nobody can hurt a player in a talk that goes on beside a fight, and enemies do not see them.
bool isUntouchable(const CfObject* object);
// Enemies that are after a player have to look for somebody else.
void forget(const CfObject* player);
// Whether this player may open a chest or a menu now: nobody else has a talk or something like that open.
bool canBegin(const CfObject* player);
// Whether this player may talk now, with this one or (null) at all.
bool canTalk(const CfObject* player, const CfObject* person);
// Whether the player may touch the marker of a lift, a door or the like now: also as soon as somebody else talks.
// The same is true for the main menu.
bool canTouch(const CfObject* player);
// GAME_MASK_BUSY of the game flags, without talks that are apart.
u32 getBusyFlags();

// Scripts call the leader "player". In the thread that runs a talk it is whoever talks. `object` is part of the talk.
void noteThread(const VMThread* thread, const CfObject* object);
bool isThread(const VMThread* thread);
CfObjectActor* getScriptPlayer(const VMThread* thread);

// Makes a talk the current one, or none.
class Scope {
public:
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

protected:
    explicit Scope(int next);

private:
    int mPrevious;
};

// By its place: 0 to kMaxCount. At a place without a talk it is outside of all of them.
class TalkScope : public Scope {
public:
    explicit TalkScope(int index);
};

// For a window: the talk that has opened it, if it still runs.
class WindowScope : public Scope {
public:
    explicit WindowScope(u32 id);
};

// While an object is updated: the talk it is part of. When it has nothing to do with those that are apart there are none
// for it, since the game asks for its flags in many places. Null: for something that belongs to nobody in a talk.
class ObjectScope : public Scope {
public:
    explicit ObjectScope(const CfObject* object);

    static bool isBeside(); // beside the talks of others
};

// All of them
class OutsideScope : public Scope {
public:
    OutsideScope();
};

// Whether a window belongs to what is current: everything outside of a scope, otherwise those of the talk and those of
// nobody, and beside the talks only the latter.
bool isCurrent(u32 id);
// Whether the talk with this ID still goes on.
bool isOpen(u32 id);
// The same without the moment after its end.
bool isRunningWith(u32 id);
// Whether two windows belong together.
bool isSameTalk(u32 id, u32 other);

// The windows of a class of which each talk can have one, where the game has a single instance.
template <typename Window>
class Instances {
public:
    void add(Window* window) {
        for (Window*& place : mWindows) {
            if (place == nullptr) {
                place = window;
                return;
            }
        }
    }
    void remove(Window* window) {
        for (Window*& place : mWindows) {
            place = place == window ? nullptr : place;
        }
    }
    // That of the current talk, and outside of the talks any. Null: none.
    Window* get() const {
        for (Window* window : mWindows) {
            if (window != nullptr && isCurrent(window->mTalkId)) {
                return window;
            }
        }
        return nullptr;
    }

private:
    Window* mWindows[kMaxCount + 1] = {};
};

} // namespace talks
} // namespace cf
