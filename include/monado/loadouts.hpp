#pragma once

// Per-character loadouts (Gear+Gems, Skills, Arts, and combined Character Loadouts).
// Stored in each save (save_sidecar.hpp, enhanced_save.hpp). Wiped on New Game+.
// Pure C++ types with no game-header dependencies so unit tests can build directly against this.

#include <array>
#include <cstdint>
#include <string>

namespace monado {
namespace loadouts {

constexpr int kMaxChars = 14;        // Character IDs 1..13 (index 0 unused)
constexpr int kSlotCount = 8;        // 8 loadout slots per category per character (all 8 fit on one screen)
constexpr int kEquipSlots = 6;       // 0=head, 1=body, 2=arm, 3=waist, 4=leg, 5=weapon
constexpr int kMaxGemSlots = 4;      // CItemData::mEntries[4]
constexpr int kLinkedChars = 6;      // CActorParamSkillTable::linkedSlots[6]
constexpr int kLinkedEntries = 5;    // entries[1..5] per linked character
constexpr int kArtsRows = 2;         // CtrlObjectParamArtsTable::rows[2]
constexpr int kArtsPalettes = 3;     // palette[3][8]
constexpr int kArtsSlots = 8;

enum class Category : uint8_t {
    Gear = 0,
    Skills = 1,
    Arts = 2,
    Character = 3,
};

struct GemRef {
    int16_t slotIndex = -1;     // Bag index in ITEM_KIND_GEM (-1 = empty)
    uint32_t itemBits = 0;      // CItemData::mBits fingerprint
    uint32_t gemBits = 0;       // CItemData::mGem.mBits fingerprint
    uint16_t gemSlotBits = 0;   // CItemData::mGem.mSlotBits fingerprint

    bool empty() const { return slotIndex < 0; }
    bool operator==(const GemRef& o) const {
        return slotIndex == o.slotIndex && itemBits == o.itemBits && gemBits == o.gemBits &&
               gemSlotBits == o.gemSlotBits;
    }
    bool operator!=(const GemRef& o) const { return !(*this == o); }
};

struct EquipSlotRef {
    int16_t slotIndex = -1;     // Bag index in corresponding ITEM_KIND_* (-1 = unequipped)
    uint32_t itemBits = 0;      // CItemData::mBits fingerprint
    uint8_t slotCount = 0;      // CItemData::mCount (number of gem slots)
    uint8_t attrBits = 0;       // CItemData::mAttrBits
    uint32_t fixedGemBits = 0;  // If unique/fixed gem, mGems[0].mBits
    uint16_t fixedGemSlot = 0;  // If unique/fixed gem, mGems[0].mSlotBits
    std::array<GemRef, kMaxGemSlots> gems{};

    bool empty() const { return slotIndex < 0; }
    bool operator==(const EquipSlotRef& o) const {
        return slotIndex == o.slotIndex && itemBits == o.itemBits && slotCount == o.slotCount &&
               attrBits == o.attrBits && fixedGemBits == o.fixedGemBits && fixedGemSlot == o.fixedGemSlot &&
               gems == o.gems;
    }
    bool operator!=(const EquipSlotRef& o) const { return !(*this == o); }
};

struct GearLoadout {
    bool used = false;
    uint8_t presetName = 0; // 0 = default ("Loadout N"), 1..kPresetNameCount-1 = preset label
    std::array<EquipSlotRef, kEquipSlots> slots{};

    bool operator==(const GearLoadout& o) const {
        return used == o.used && presetName == o.presetName && slots == o.slots;
    }
    bool operator!=(const GearLoadout& o) const { return !(*this == o); }
};

struct SkillLoadout {
    bool used = false;
    uint8_t presetName = 0;
    int32_t activeBranch = 0;
    std::array<std::array<uint16_t, kLinkedEntries>, kLinkedChars> linkedRows{};

    bool operator==(const SkillLoadout& o) const {
        return used == o.used && presetName == o.presetName && activeBranch == o.activeBranch &&
               linkedRows == o.linkedRows;
    }
    bool operator!=(const SkillLoadout& o) const { return !(*this == o); }
};

struct ArtsLoadout {
    bool used = false;
    uint8_t presetName = 0;
    std::array<std::array<std::array<uint8_t, kArtsSlots>, kArtsPalettes>, kArtsRows> palettes{};

    bool operator==(const ArtsLoadout& o) const {
        return used == o.used && presetName == o.presetName && palettes == o.palettes;
    }
    bool operator!=(const ArtsLoadout& o) const { return !(*this == o); }
};

struct CharacterLoadout {
    bool used = false;
    uint8_t presetName = 0;
    GearLoadout gear{};
    SkillLoadout skills{};
    ArtsLoadout arts{};
    int8_t gambitSlot = -1; // 0 = Default (read-only), 1..8 = Loadout 1..8, -1 = not stored

    bool operator==(const CharacterLoadout& o) const {
        return used == o.used && presetName == o.presetName && gear == o.gear && skills == o.skills &&
               arts == o.arts && gambitSlot == o.gambitSlot;
    }
    bool operator!=(const CharacterLoadout& o) const { return !(*this == o); }
};

struct CharLoadouts {
    std::array<GearLoadout, kSlotCount> gear{};
    std::array<SkillLoadout, kSlotCount> skills{};
    std::array<ArtsLoadout, kSlotCount> arts{};
    std::array<CharacterLoadout, kSlotCount> character{};

    bool hasAny() const;
    bool operator==(const CharLoadouts& o) const {
        return gear == o.gear && skills == o.skills && arts == o.arts && character == o.character;
    }
    bool operator!=(const CharLoadouts& o) const { return !(*this == o); }
};

using ActiveState = std::array<CharLoadouts, kMaxChars>;

ActiveState makeEmptyActiveState();
// An ActiveState has 141 KB, too much for the stack of some threads. These two need no temporary one.
void clearState(ActiveState& state);
void copyActiveState(ActiveState& out);
bool hasAnyLoadout(const ActiveState& state);

// Thread-safe access to the currently loaded save's loadouts.
void resetActiveState();
void setActiveState(const ActiveState& state);

GearLoadout getGearLoadout(uint32_t charId, int slot);
void setGearLoadout(uint32_t charId, int slot, const GearLoadout& loadout);
void clearGearLoadout(uint32_t charId, int slot);

SkillLoadout getSkillLoadout(uint32_t charId, int slot);
void setSkillLoadout(uint32_t charId, int slot, const SkillLoadout& loadout);
void clearSkillLoadout(uint32_t charId, int slot);

ArtsLoadout getArtsLoadout(uint32_t charId, int slot);
void setArtsLoadout(uint32_t charId, int slot, const ArtsLoadout& loadout);
void clearArtsLoadout(uint32_t charId, int slot);

CharacterLoadout getCharacterLoadout(uint32_t charId, int slot);
void setCharacterLoadout(uint32_t charId, int slot, const CharacterLoadout& loadout);
void clearCharacterLoadout(uint32_t charId, int slot);

bool isSlotUsed(uint32_t charId, Category category, int slot);
void clearSlot(uint32_t charId, Category category, int slot);

// Preset slot names (index 0 = default "Loadout N").
int getPresetNameCount();
const char* getPresetNameLabel(uint8_t presetIndex);
std::string formatSlotTitle(uint32_t charId, Category category, int slot);
uint8_t getSlotPresetName(uint32_t charId, Category category, int slot);
void cycleSlotPresetName(uint32_t charId, Category category, int slot, int delta);

// Human-readable label for a CharacterLoadout's saved Gambit slot (0 = "Default", 1..8 = "Loadout N", else "Unchanged").
std::string formatGambitSlotLabel(int8_t gambitSlot);

// JSON serialization for the "loadouts" member inside SaveSidecar.
// writeLoadoutsJson writes a JSON object string "{...}" representing `state`.
std::string writeLoadoutsJson(const ActiveState& state);
// parseLoadoutsJson parses a JSON object string "{...}" into `out`.
bool parseLoadoutsJson(const std::string& json, ActiveState& out);

} // namespace loadouts
} // namespace monado
