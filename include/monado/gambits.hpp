#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace monado {
namespace gambits {

constexpr int kMaxChars = 16;             // Indexed by character id (1=Shulk .. 8=Seven)
constexpr int kMaxRules = 32;             // Priority-ordered gambit slots per loadout
constexpr int kDefaultSlot = 0;           // Permanent read-only Default slot
constexpr int kEditableLoadoutCount = 8;  // Editable custom loadouts (1..8)
constexpr int kLoadoutCount = 1 + kEditableLoadoutCount; // 0 = Default (read-only), 1..8 = Loadout 1..8

inline bool isReadOnlySlot(int slot) { return slot == kDefaultSlot; }

// Persisted in Enhanced saves ("GMBT"); gaps are reserved per section.
enum class Condition : uint8_t {
    // General (0..9)
    Always = 0,
    // Visions (10..19)
    VisionAny = 10,
    VisionTalent = 11,
    VisionPhysical = 12,
    VisionEther = 13,
    VisionOnSelf = 14,
    VisionUncountered = 15,
    // Health (20..29)
    AllyHpBelow50 = 20,
    AllyHpBelow75 = 21,
    AllyHpAbove60 = 22,
    SelfHpBelow50 = 23,
    SelfHpBelow75 = 24,
    SelfHpAbove50 = 25,
    SelfHpAbove75 = 26,
    MultipleAlliesLowHp = 27,
    // Enemy status (30..49)
    EnemyIsMechon = 30,
    EnemyHasSpikeOrAura = 31,
    EnemyHasBuff = 32,
    EnemyHasBreak = 33,
    EnemyHasTopple = 34,
    EnemyNotToppled = 35,
    EnemyHpBelow25 = 36,
    HasUntargetedEnemy = 37,
    MultipleEnemies = 38,
    EnemyHasUnstoppable = 39,
    EnemyNotUnstoppable = 40,
    // Position & Aggro (50..59)
    HoldingAggro = 50,
    NotHoldingAggro = 51,
    BehindTarget = 52,
    BesideTarget = 53,
    // Talent & Combo (60..69)
    TpFull = 60,
    TpAbove70 = 61,
    TpBelow50 = 62,
    ComboActive = 63,
    // Elementals - Melia (70..79)
    OrbsZeroOrOne = 70,
    OrbsTwo = 71,
    OrbsTwoOrMore = 72,
    OrbsThree = 73,
    TopOrbIsDot = 74,
    TopOrbIsAqua = 75,
    InElementalBurst = 76,
    Count = 80
};

// Persisted in Enhanced saves ("GMBT"); gaps are reserved per section.
enum class Action : uint8_t {
    None = 0,
    // Palette-independent smart role actions (10..39)
    RoleHeal = 10,
    RoleAoeHeal = 11,
    RoleCureDebuff = 12,
    RoleBarrier = 13,
    RoleBreak = 14,
    RoleTopple = 15,
    RoleDaze = 16,
    RoleAggroUp = 17,
    RoleAggroDown = 18,
    RoleDamageBuff = 19,
    RoleAura = 20,
    RoleDebuff = 21,
    RoleBackArt = 22,
    RoleSideArt = 23,
    RoleComboStarter = 24,
    RoleComboFinisher = 25,
    RoleBattleSoul = 26,
    RoleReflection = 27,
    RoleSummonBuff = 28,
    RoleSummonDot = 29,
    RoleMindBlast = 30,
    RoleBurstArt = 31,
    RolePowerEffect = 32,
    RoleSleepUntargeted = 33,
    RoleBind = 34,
    RoleAoeAttack = 35,
    RoleAttackArt = 36,
    // Specific palette slots 1..8 (40..47)
    ArtSlot0 = 40,
    ArtSlot1 = 41,
    ArtSlot2 = 42,
    ArtSlot3 = 43,
    ArtSlot4 = 44,
    ArtSlot5 = 45,
    ArtSlot6 = 46,
    ArtSlot7 = 47,
    // Talent & Monado (50..69)
    TalentArt = 50,
    MonadoShield = 60,
    MonadoSpeed = 61,
    MonadoEnchant = 62,
    MonadoPurge = 63,
    MonadoEater = 64,
    MonadoArmour = 65,
    MonadoCyclone = 66,
    MonadoBuster = 67,
    HoldMonado = 68,
    // Positioning (70..79)
    MoveBehind = 70,
    MoveBeside = 71,
    Count = 80
};

enum class Preset : uint8_t {
    CharacterDefault = 0, // Resets editable slot to this character's tailored default gambits.
    SmartShulk,
    DotMelia,
    SupportHealer,
    TankAggro,
    ClearAll,
    Count
};

struct Rule {
    bool enabled = false;
    Condition condition = Condition::Always;
    Action action = Action::None;
    Condition condition2 = Condition::Always; // Optional second condition (Always = unused).

    bool operator==(const Rule& o) const {
        return enabled == o.enabled && condition == o.condition && action == o.action &&
               condition2 == o.condition2;
    }
    bool operator!=(const Rule& o) const { return !(*this == o); }
};

struct CharacterConfig {
    std::array<Rule, kMaxRules> rules{};

    bool operator==(const CharacterConfig& o) const { return rules == o.rules; }
    bool operator!=(const CharacterConfig& o) const { return !(*this == o); }
};

struct CharacterGambits {
    uint8_t activeSlot = kDefaultSlot; // 0 = Default (read-only), 1..8 = Loadout 1..8
    // Editable slots 1..8 stored at indices 0..7 (slot 0 is always makeDefaultForChar).
    std::array<CharacterConfig, kEditableLoadoutCount> slots{};

    bool operator==(const CharacterGambits& o) const {
        return activeSlot == o.activeSlot && slots == o.slots;
    }
    bool operator!=(const CharacterGambits& o) const { return !(*this == o); }
};

using ActiveState = std::array<CharacterGambits, kMaxChars>;

enum class ConditionGroup : uint8_t {
    General = 0,
    Visions,
    Health,
    Enemy,
    PositionAggro,
    TalentCombo,
    Elementals,
    Count
};

enum class ActionGroup : uint8_t {
    None = 0,
    SmartRoles,
    EquippedArts,
    TalentMonado,
    Positioning,
    Count
};

// Display names for native UI menus.
const char* conditionName(Condition cond);
const char* actionName(Action action);
const char* presetName(Preset preset);
ConditionGroup conditionGroup(Condition cond);
const char* conditionGroupName(ConditionGroup group);
ActionGroup actionGroup(Action action);
const char* actionGroupName(ActionGroup group);

// Enum validity checks (returns false for unused gap values).
bool isValidCondition(Condition cond);
bool isValidAction(Action action);

// Character-specific filtering so e.g. Monado arts only appear for Shulk (1)
// and Elemental orb conditions/summons only appear for Melia (7).
bool isConditionValidForChar(uint16_t charId, Condition cond);
bool isActionValidForChar(uint16_t charId, Action action);

// Cycle helpers for UI left/right navigation (skipping invalid/gap items for charId).
Condition nextCondition(uint16_t charId, Condition current, int delta);
Action nextAction(uint16_t charId, Action current, int delta);

// Character-specific default gambit list (used for permanent read-only slot 0 and Preset::CharacterDefault).
CharacterConfig makeDefaultForChar(uint16_t charId);
// Builds a preset rule list. For Preset::CharacterDefault, returns makeDefaultForChar(charId).
CharacterConfig makePreset(Preset preset, uint16_t charId = 1);

// Builds a fresh default state where every character starts on slot 0 (Default) and
// editable slots 1..8 are initialized to makeDefaultForChar(ch).
ActiveState makeDefaultState();

// Thread-safe active state accessors (operate on the character's currently active loadout slot).
// Writes while on read-only slot 0 are ignored.
CharacterConfig getCharacter(uint16_t charId);
void setCharacter(uint16_t charId, const CharacterConfig& cfg);
void applyPreset(uint16_t charId, Preset preset);
void resetCharacterToDefault(uint16_t charId);

// Per-character Gambit loadout slot accessors (0 = Default read-only, 1..8 = Loadout 1..8).
int getActiveLoadoutSlot(uint16_t charId);
void setActiveLoadoutSlot(uint16_t charId, int slot);
CharacterConfig getLoadout(uint16_t charId, int slot);
void setLoadout(uint16_t charId, int slot, const CharacterConfig& cfg);

void copyActiveState(ActiveState& out);
void setActiveState(const ActiveState& state);
void reset();
bool isEmpty(const ActiveState& state);

// Compact JSON serialization for Enhanced save "GMBT" section.
std::string writeConfigJson(const CharacterConfig& cfg);
bool parseConfigJson(const std::string& json, CharacterConfig& out);
std::string writeGambitsJson(const ActiveState& state);
bool parseGambitsJson(const std::string& json, ActiveState& out);

} // namespace gambits
} // namespace monado
