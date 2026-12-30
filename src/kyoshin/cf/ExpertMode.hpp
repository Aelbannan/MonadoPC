#pragma once

#include <types.h>

#include "monado/expert_mode.hpp"

namespace cf {

class CtrlObjectParamEntry;

// PC version: Expert Mode, as in the Definitive Edition (setting expert_mode). EXP of quests, places and achievements goes
// into the reserve of the character, and the page of the main menu (CMenuExpertMode) moves it between the reserve and the
// level. EXP of fights counts at once as always. What there is in reserve is kept, also while the setting is off, and it
// is part of the save (save_sidecar.hpp, enhanced_save.hpp).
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
