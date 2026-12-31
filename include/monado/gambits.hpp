#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace monado {
namespace gambits {

constexpr int kMaxChars = 16;      // Indexed by character id (1=Shulk .. 8=Seven)
constexpr int kMaxRules = 20;      // Priority-ordered gambit slots per loadout
constexpr int kLoadoutCount = 8;   // Quick-switch Gambit loadouts per character (1..8)

// Persisted in Enhanced saves ("GMBT"); never renumber existing values.
enum class Mode : uint8_t {
    SmartDefault = 0, // Built-in smart AI for Shulk & Melia; vanilla for other party members.
    Custom = 1,       // Evaluates this character's active Gambit loadout top-to-bottom.
    Vanilla = 2,      // Pure vanilla battle AI for this character.
    Count
};

// Persisted in Enhanced saves ("GMBT"); never renumber existing values.
// Gaps are reserved per section so new conditions can be added without shifting existing saves.
enum class Condition : uint8_t {
    // General (0..9)
    Always = 0,
    // Visions (10..19)
    VisionAny = 10,
    VisionTalent = 11,
    VisionPhysical = 12,
    VisionEther = 13,
    VisionOnSelf = 14,
    // Health (20..29)
    AllyHpBelow50 = 20,
    AllyHpBelow75 = 21,
    SelfHpBelow50 = 22,
    SelfHpAbove75 = 23,
    // Enemy status (30..49)
    EnemyIsMechon = 30,
    EnemyHasSpikeOrAura = 31,
    EnemyHasBuff = 32,
    EnemyHasBreak = 33,
    EnemyHasTopple = 34,
    EnemyNotToppled = 35,
    EnemyHpBelow25 = 36,
    // Position & Aggro (50..59)
    HoldingAggro = 50,
    NotHoldingAggro = 51,
    BehindTarget = 52,
    BesideTarget = 53,
    // Talent & Combo (60..69)
    TpFull = 60,
    TpBelow50 = 61,
    ComboActive = 62,
    // Elementals - Melia (70..79)
    OrbsZeroOrOne = 70,
    OrbsTwo = 71,
    OrbsThree = 72,
    InElementalBurst = 73,
    Count = 80
};

// Persisted in Enhanced saves ("GMBT"); never renumber existing values.
// Gaps are reserved per section so new actions can be added without shifting existing saves.
enum class Action : uint8_t {
    None = 0,
    // Palette-independent smart role actions (10..39)
    RoleHeal = 10,
    RoleCureDebuff = 11,
    RoleBreak = 12,
    RoleTopple = 13,
    RoleDaze = 14,
    RoleAggroUp = 15,
    RoleAggroDown = 16,
    RoleAura = 17,
    RoleDebuff = 18,
    RoleBackArt = 19,
    RoleSideArt = 20,
    RoleComboStarter = 21,
    RoleComboFinisher = 22,
    RoleBattleSoul = 23,
    RoleReflection = 24,
    RoleSummonBuff = 25,
    RoleSummonDot = 26,
    RoleBurstArt = 27,
    RoleAttackArt = 28,
    // Specific palette slots 1..8 (40..47)
    ArtSlot0 = 40,
    ArtSlot1 = 41,
    ArtSlot2 = 42,
    ArtSlot3 = 43,
    ArtSlot4 = 44,
    ArtSlot5 = 45,
    ArtSlot6 = 46,
    ArtSlot7 = 47,
    // Talent Art (50)
    TalentArt = 50,
    // Monado Arts - Shulk only (60..69)
    MonadoShield = 60,
    MonadoSpeed = 61,
    MonadoEnchant = 62,
    MonadoPurge = 63,
    MonadoEater = 64,
    MonadoArmour = 65,
    MonadoCyclone = 66,
    MonadoBuster = 67,
    // Positioning (70..79)
    MoveBehind = 70,
    MoveBeside = 71,
    Count = 80
};

enum class Preset : uint8_t {
    CharacterDefault = 0, // Resets to this character's tailored default gambits.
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

    bool operator==(const Rule& o) const {
        return enabled == o.enabled && condition == o.condition && action == o.action;
    }
    bool operator!=(const Rule& o) const { return !(*this == o); }
};

struct CharacterConfig {
    Mode mode = Mode::SmartDefault;
    std::array<Rule, kMaxRules> rules{};

    bool operator==(const CharacterConfig& o) const {
        return mode == o.mode && rules == o.rules;
    }
    bool operator!=(const CharacterConfig& o) const { return !(*this == o); }
};

struct CharacterGambits {
    uint8_t activeSlot = 0; // 0 .. kLoadoutCount - 1
    std::array<CharacterConfig, kLoadoutCount> slots{};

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
const char* modeName(Mode mode);
const char* conditionName(Condition cond);
const char* actionName(Action action);
const char* presetName(Preset preset);
ConditionGroup conditionGroup(Condition cond);
const char* conditionGroupName(ConditionGroup group);
ActionGroup actionGroup(Action action);
const char* actionGroupName(ActionGroup group);

// Whether this character has a dedicated built-in Smart AI (Shulk and Melia).
bool hasSmartAI(uint16_t charId);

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

// Character-specific default gambit list (an editable approximation of each character's role;
// for Shulk/Melia, Smart AI mode runs the richer built-in planner while Custom mode runs these rules).
CharacterConfig makeDefaultForChar(uint16_t charId);
// Builds a preset rule list. For Preset::CharacterDefault, returns makeDefaultForChar(charId).
CharacterConfig makePreset(Preset preset, uint16_t charId = 1);

// Builds a fresh default state where every character's slot 0 is initialized to makeDefaultForChar(ch).
ActiveState makeDefaultState();

// Thread-safe active state accessors (operate on the character's currently active loadout slot).
CharacterConfig getCharacter(uint16_t charId);
void setCharacter(uint16_t charId, const CharacterConfig& cfg);
void applyPreset(uint16_t charId, Preset preset);
void resetCharacterToDefault(uint16_t charId);

// Per-character Gambit loadout slot accessors (0 .. kLoadoutCount - 1).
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
