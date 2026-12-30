#pragma once

#include "monado/loadouts.hpp"
#include <types.h>
#include <string>
#include <vector>

namespace cf {
namespace loadouts {

struct ApplyReport {
    bool applied = false;
    bool blockedInBattle = false;
    bool gearChanged = false;
    int skippedBusyGear = 0;
    int skippedMissingGear = 0;
    int skippedLockedGear = 0;
    int skippedBusyGems = 0;
    int skippedMissingGems = 0;
    int skippedSkills = 0;
    int skippedArts = 0;
    int unequippedArmor = 0;

    int totalSkipped() const {
        return skippedBusyGear + skippedMissingGear + skippedLockedGear + skippedBusyGems + skippedMissingGems +
               skippedSkills + skippedArts;
    }
};

// Capture current character state into a loadout struct.
monado::loadouts::GearLoadout captureGear(u16 charId);
monado::loadouts::SkillLoadout captureSkills(u16 charId);
monado::loadouts::ArtsLoadout captureArts(u16 charId);
monado::loadouts::CharacterLoadout captureCharacter(u16 charId);

// Apply a saved loadout to a character. Busy items/gems worn by other characters are skipped.
ApplyReport applyGear(u16 charId, const monado::loadouts::GearLoadout& loadout, bool enforceArmorWeight = true,
                      bool refreshFieldActor = true);
ApplyReport applySkills(u16 charId, const monado::loadouts::SkillLoadout& loadout, bool enforceArmorWeight = true);
ApplyReport applyArts(u16 charId, const monado::loadouts::ArtsLoadout& loadout);
ApplyReport applyCharacter(u16 charId, const monado::loadouts::CharacterLoadout& loadout);

// Rich icon+text preview data for the bottom panel of CLoadoutWin.
struct GemPreview {
    bool present = false; // false = empty gem slot
    u8 element = 0;       // 0..6 -> mf00_reg30_crys00..06.tpl
    std::string label;    // e.g. "Strength Up IV" or "Empty"
};

struct SlotPreview {
    bool used = false;
    u16 weaponIconId = 0;         // ItemIcon.arc MakeTplNameSysFile(id), 0 if none
    u16 armorIconIds[5] = {0};    // Head, Body, Arms, Legs, Feet icon IDs (0 if unequipped)
    u16 artsBaseIds[8] = {0};     // ArtsList.arc icon_base IDs for slots 0..7
    u16 artsIconIds[8] = {0};     // ArtsList.arc icon IDs for slots 0..7
    bool hasArtsRow = false;      // true for Arts loadouts (render 8-slot arts icon row)
    u8 skillBranch = 0;           // 1..5 for Skills loadouts (0 if not Skills)
    u8 linkedTargets[10] = {0};   // targetKind (1/2/3) of linked skills for shape icons
    int linkedIconCount = 0;
    std::string line1;            // Top row text (or empty when top row is pure icons)
    std::string line2;            // Bottom row text (when gems row is not shown)
    std::vector<GemPreview> gems; // Weapon gem slots (up to 3) for bottom row
};

SlotPreview buildSlotPreview(u16 charId, monado::loadouts::Category category, int slot);

// Character display name from BTL_pclist (e.g. "Shulk").
std::string formatCharName(u16 charId);
// Short right-column label for a loadout row in CLoadoutWin (fits pill on one line).
std::string formatSlotSummary(u16 charId, monado::loadouts::Category category, int slot);
// Detailed bottom-bar description for the highlighted loadout slot (no controls text).
std::string formatSlotDetail(u16 charId, monado::loadouts::Category category, int slot);
// Human-readable notification when applying a loadout skips items or is blocked.
std::string formatApplyReport(const ApplyReport& report);

} // namespace loadouts
} // namespace cf
