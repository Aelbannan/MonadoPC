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

// True when the character is eligible to have a loadout applied (not in battle, not guest, canEquip).
bool canApplyLoadout(u16 charId);

// Apply a saved loadout to a character. Busy items/gems worn by other characters are skipped.
ApplyReport applyGear(u16 charId, const monado::loadouts::GearLoadout& loadout, bool enforceArmorWeight = true,
                      bool refreshFieldActor = true);
ApplyReport applySkills(u16 charId, const monado::loadouts::SkillLoadout& loadout, bool enforceArmorWeight = true);
ApplyReport applyArts(u16 charId, const monado::loadouts::ArtsLoadout& loadout);
ApplyReport applyCharacter(u16 charId, const monado::loadouts::CharacterLoadout& loadout);

// What the preview pane of CLoadoutWin shows of a saved loadout.
struct GemPreview {
    bool present = false; // false = empty gem slot
    u8 element = 0;       // 0..6 -> mf00_reg30_crys00..06.tpl
    std::string label;    // e.g. "Strength Up IV"
};

struct EquipPreview {
    bool present = false;   // false = nothing worn there
    bool available = false; // the item is still in the inventory
    u16 iconId = 0;         // ItemIcon.arc MakeTplNameSysFile(id)
    std::string name;
    std::vector<GemPreview> gems; // one for each gem slot, up to 3
};

struct ArtPreview {
    u16 baseId = 0; // ArtsList.arc icon_base, 0 if the slot is empty
    u16 iconId = 0; // ArtsList.arc icon
    std::string name;
};

struct SkillPreview {
    u8 shape = 0;   // 1..5, also of an empty link slot
    u8 target = 0;  // 1 = the character, 2 = others, 0 if the link slot is empty
    u16 iconId = 0; // of the figures in it
    bool learned = false; // or for a link slot: open
};

struct SkillLinkPreview {
    u16 faceId = 0; // tag_icon of the partner, 0 if this link is not shown
    SkillPreview skills[monado::loadouts::kLinkedEntries];
};

struct SlotPreview {
    bool used = false;
    EquipPreview weapon;
    EquipPreview armor[5]; // head, body, arms, legs, feet
    ArtPreview talentArt;
    ArtPreview arts[monado::loadouts::kArtsSlots];
    int artsCount = 0;
    int gemCount = 0;
    int gemSlotCount = 0;
    u8 skillBranch = 0; // 1..5, 0 if the category has no skills
    SkillPreview tree[5];
    SkillLinkPreview links[monado::loadouts::kLinkedChars];
    int linkedCount = 0;
    int linkedCoins = 0;
    int8_t gambitSlot = -1; // 0 = Default, 1..8 = Loadout 1..8, -1 = not stored
};

SlotPreview buildSlotPreview(u16 charId, monado::loadouts::Category category, int slot);

// Picture of the character for the medallion (icon_type2, in ArtsList.arc).
u16 getPortraitIconId(u16 charId);
// Character display name from BTL_pclist (e.g. "Shulk").
std::string formatCharName(u16 charId);
// Short label at the right of a loadout row in CLoadoutWin.
std::string formatSlotSummary(u16 charId, monado::loadouts::Category category, int slot);
// Human-readable notification when applying a loadout skips items or is blocked.
std::string formatApplyReport(const ApplyReport& report);

} // namespace loadouts
} // namespace cf
