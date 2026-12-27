#pragma once

#include <types.h>

#include "monado/config.hpp"

// PC version. How far away enemies and NPCs appear, by the setting character_distance, and how many at once. The lists
// have room for the most of it at any setting: they write past their end when they are full.
namespace cf {
namespace character_distance {

const u32 MAX_SCALE = 8;
const u32 WII_ENEMIES = 32;     // no more appear once there are so many
const u32 WII_PARTIES = 16;     // groups of enemies
const u32 WII_MODEL_BLOCKS = 8; // of memory for the files of enemies and NPCs

const u32 MAX_ENEMIES = WII_ENEMIES * MAX_SCALE;
const u32 MAX_PARTIES = WII_PARTIES * MAX_SCALE;
const u32 MAX_MODEL_BLOCKS = WII_MODEL_BLOCKS * MAX_SCALE;
// One appearance can add a whole group to the most enemies, and events add their own.
const u32 ENEMY_LIST_SIZE = MAX_ENEMIES + 96;
// An enemy or NPC has up to three effects that stay: always, by the time of day, and in or out of battle.
const u32 MORE_EFFECTS = 3 * (ENEMY_LIST_SIZE + 0x80);
const u32 EFFECT_LIST_SIZE = 0x100 + MORE_EFFECTS;
const u32 OBJECT_LIST_SIZE = 702 + ENEMY_LIST_SIZE + MORE_EFFECTS;

// 1 is the Wii's.
inline u32 getScale() { return monado::config::getCharacterDistance(); }

} // namespace character_distance
} // namespace cf
