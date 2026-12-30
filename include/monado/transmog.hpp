#pragma once

// Appearance override (transmog) state and global permanent unlock registry.
// Active transmog slots are stored per-save in the save sidecar; unlocked equipment/weapon
// BDAT rows are stored globally in transmog_unlocks.json so once obtained they remain
// available across all saves.
//
// Plain C++ standard library types only (no game SDK headers).

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace monado {
namespace transmog {

constexpr int kMaxChars = 16;
constexpr int kSlotCount = 6; // 0=Head, 1=Body, 2=Arm, 3=Waist, 4=Legg, 5=Weapon
constexpr int kSlotWeapon = 5;

constexpr int16_t kUseEquipped = -1;       // Use the character's actually equipped item
constexpr int16_t kDefaultAppearance = 0;  // Force unequipped/default look (armor slots only)

using CharSlots = std::array<int16_t, kSlotCount>;
using ActiveState = std::array<CharSlots, kMaxChars>;

inline ActiveState makeEmptyActiveState() {
    ActiveState state;
    for (auto& slots : state) {
        slots.fill(kUseEquipped);
    }
    return state;
}

// Active transmog state for the currently loaded save.
void resetActiveState();
int16_t getSlot(uint32_t charId, uint32_t slot);
void setSlot(uint32_t charId, uint32_t slot, int16_t bdatRow);
ActiveState getActiveState();
void setActiveState(const ActiveState& state);
bool hasAnyActiveOverride(const ActiveState& state);

// Resolves the BDAT row to render for a character slot. Returns `realRow` unchanged when
// the `transmog` config toggle is off or no override is set for that slot.
uint16_t resolveArmorRow(uint32_t charId, uint32_t slot, uint16_t realRow);
uint16_t resolveWeaponRow(uint32_t charId, uint16_t realRow);

// Global permanent unlocks (BDAT rows in ITM_equiplist and ITM_wpnlist).
bool unlockEquipRow(uint16_t row, bool persist = true);
bool unlockWeaponRow(uint16_t row, bool persist = true);
std::vector<uint16_t> getUnlockedEquipRows();
std::vector<uint16_t> getUnlockedWeaponRows();
bool isEquipRowUnlocked(uint16_t row);
bool isWeaponRowUnlocked(uint16_t row);
void clearUnlocks();
void forgetUnlocks(); // without a change of the file, which is read again when they are needed next

// Persistence for global unlocks.
std::filesystem::path getDefaultUnlocksPath();
void setUnlocksPath(const std::filesystem::path& path);
bool loadUnlocks();
bool saveUnlocks();
bool flushUnlocksIfDirty();

// JSON helpers (exposed for unit tests).
std::string writeUnlocksJson(const std::vector<uint16_t>& equipRows, const std::vector<uint16_t>& weaponRows);
bool parseUnlocksJson(const std::string& json, std::vector<uint16_t>& equipRows, std::vector<uint16_t>& weaponRows);

} // namespace transmog
} // namespace monado
