#pragma once

#include <types.h>

#include "monado/expert_mode.hpp"

namespace cf {

class CtrlObjectParamEntry;

// PC version: Expert Mode, as in the Definitive Edition, in Enhanced profiles. The page of the main menu (CMenuExpertMode)
// moves EXP between the level of a character and their reserve, which is part of the save (enhanced_save.hpp). With the
// option keepsRewards of the profile, EXP of quests, places and achievements goes into the reserve first. EXP of fights
// always counts at once.
namespace expert_mode {

bool isEnabled();

const monado::expert_mode::State& getState();
void setState(const monado::expert_mode::State& state);
// The affinity coin of this level is still due: not when the character has been that high before.
bool reachLevel(int character, int level);
// The game counts the coins of a character anew, from the level that they have now.
void forgetHighestLevel(int character);
// Of Fiora, who comes back as another character.
void moveReserve(int from, int to);

// The level that nobody can get beyond at the moment, with the option hasBossLevelCap of the profile. 0: none.
int getLevelCap();
// What a character gets now of EXP from a fight or anything else. What is too much for the cap goes into the reserve.
u32 limitExp(int character, int level, u32 current, u32 gained);

// As CtrlObjectParamEntry::gainExpApSp, for everything but fights.
void gainReward(CtrlObjectParamEntry* entry, u32 exp, u32 ap, u32 sp);

struct Stats {
    int hp, strength, ether, agility;
};

// What a character would have at a level.
struct Preview {
    bool isPossible = false; // the level exists for them, and the EXP is enough
    u32 reserve = 0;
    Stats stats = {};
};

int getLevel(int character);
// Nobody gets below the level that the game's tables have for them.
int getLowestLevel(int character);
Preview getPreview(int character, int level);
// False if it is not possible now. Whose character it may be is up to the caller (party_changes::canChangeLevel).
bool changeLevel(int character, int level);

} // namespace expert_mode
} // namespace cf
