#pragma once

// Central registry for Enhanced-mode custom auras, buffs, debuffs, and status effects.
// Keeps metadata, BTL_bufflist extension, custom RGBA8->TPL icons, custom help text,
// composite sub-effects, and optional C++ combat/stat/tick callbacks in one place.
//
// Intentionally free of heavy game headers so unit tests can compile directly against it.

#include "kyoshin/plugin/ocBdat.hpp"
#include <types.h>

#include <cstddef>
#include <string>
#include <vector>

struct TPLPalette;

namespace cf {
class CActorMove;
class CActorParam;
class CfObjectActor;
struct CBattleStateEntry;
} // namespace cf

namespace cf::custom_statuses {

// Validation limits shared by the registry and test_rpc.
constexpr s32 kMaxEffectSlotCount = 44;  // Matches CCharEffect::SLOT_COUNT
constexpr size_t kMaxNameBytes = 255;    // Safe for LayoutSetTextBoxFmtValue (520-byte buffer)
constexpr size_t kMaxHelpTextBytes = 500;
constexpr u16 kMaxIconDimension = 1024;
constexpr int kMaxSubEffectDepth = 4;    // Prevents cycle recursion in composite sub-effects

// Matches StatusKind in CBattleState.cpp (0=Buff, 1=Debuff, 2=Other, 3=Held/Aura).
enum class Kind : u8 {
    Buff = 0,
    Debuff = 1,
    Other = 2,
    Held = 3, // Single-active stance or aura (sets mHeldStatusId)
};

// A sub-status applied alongside a composite aura/buff (grouped via mGroup = parent id
// so ending or replacing the parent cleans up every sub-effect automatically).
struct SubEffect {
    u16 statusId = 0;          // Vanilla or custom BattleStatus ID
    std::string statusKey;     // Optional custom status key resolved to statusId in rebuildBuffListTable()
    s32 value = 0;             // mValue (ignored if useParentValue is true)
    s16 value2 = 0;            // mValue2
    s16 value3 = 0;            // mValue3
    f32 interval = 0.0f;       // Periodic tick interval in seconds (0 = inherit parent interval)
    bool useParentValue = false;
    bool silent = false;       // Sets CBattleStateEntry::FLAG_SILENT on the sub-entry
    bool applyToGiver = false; // Apply to giver instead of target (e.g. duel stances)
};

// Optional C++ callbacks for custom statuses that go beyond declarative SubEffects.
using ApplyFn = bool (*)(cf::CfObjectActor* giver, cf::CfObjectActor* target,
                         cf::CBattleStateEntry* evt, cf::CActorMove* move);
using UpdateStatsFn = void (*)(cf::CActorParam* actor, const cf::CBattleStateEntry* entry);
using TickFn = void (*)(cf::CActorParam* actor, cf::CBattleStateEntry* entry);

struct Spec {
    std::string key;           // Unique stable key (e.g. "enhanced_focus_aura")
    std::string name;          // BTL_bufflist "name" column (<= kMaxNameBytes)
    std::string helpText;      // Optional popup help text (<= kMaxHelpTextBytes); empty = none
    u8 element = 0;            // cf::Element (0 = none, 4..9 = fire..earth)
    u16 iconId = 0;            // Existing game sys TPL icon ID (0 = none; Held uses 0x13D unless custom icon)
    Kind kind = Kind::Buff;
    s32 effectSlot = -1;       // Optional CCharEffect::Slot (-1 or 0..kMaxEffectSlotCount-1)
    bool isEnemyAura = false;  // Cleared by BATTLE_STATUS_REMOVE_ENEMY_AURAS (Monado Purge)
    bool isInstantEvent = false; // Carried out once in applyBattleEvent and not stored (disallowed for Kind::Held)
    f32 defaultInterval = 0.0f;  // Default mInterval (seconds) for periodic tick effects
    std::vector<SubEffect> subEffects;

    // Optional custom icon texture outside the game's .arc files (straight RGBA8 pixels,
    // width * height * 4 bytes, dimensions <= kMaxIconDimension).
    // Automatically tiled into a big-endian Wii TPLPalette (padded to multiples of 4).
    u16 customIconWidth = 0;
    u16 customIconHeight = 0;
    std::vector<u8> customIconRgba;

    // Optional C++ hooks
    ApplyFn onApply = nullptr;
    UpdateStatsFn onUpdateStats = nullptr;
    TickFn onTick = nullptr;
};

struct RegisteredStatus {
    u16 id = 0; // Assigned BTL_bufflist row ID (>= BATTLE_STATUS_VANILLA_COUNT when built)
    bool isBuiltin = false;
    bool helpShown = false;
    Spec spec;
    std::vector<u8> customIconTpl; // Big-endian TPLPalette bytes when customIconRgba is provided
};

// Encodes straight RGBA8 pixels (width * height * 4 bytes) into a valid big-endian
// Wii TPLPalette (GX_TF_RGBA8, 4x4 tiled). Dimensions must be 1..kMaxIconDimension
// (padded up to multiples of 4). Returns empty vector on invalid input.
std::vector<u8> buildRgba8Tpl(u16 width, u16 height, const u8* rgba);

// Validates a Spec without registering it. Returns false if any field is out of bounds.
bool validateSpec(const Spec& spec);

// Registers a built-in Enhanced-mode custom status (survives session resets).
// Returns false if validation fails, key already exists, or capacity is exceeded.
bool registerBuiltin(Spec spec);

// Registers a runtime custom status (e.g. from test_rpc or scripts; cleared by clearRuntime()).
// If a runtime status with the same key already exists, replaces its spec.
// Returns false if validation fails, key collides with a built-in, or capacity is exceeded.
bool registerRuntime(Spec spec);

// Removes a runtime custom status by key. Returns true if found and removed.
bool unregisterRuntime(const std::string& key);

// Clears all runtime custom statuses (called on session reset). Built-in statuses remain.
// Retired icon TPL buffers are kept alive to avoid dangling HUD TexMap pointers.
void clearRuntime();

// Clears all custom statuses (built-in and runtime), retired icon buffers, and the
// extended BTL_bufflist buffer. Primarily for unit tests.
void clearAllForTests();

// Rebuilds the extended BTL_bufflist table from `baseBuffList` (typically CBdat::getBaseFP("BTL_bufflist"))
// when `enabled` is true, assigning each registered custom status its BTL_bufflist row ID
// (>= BATTLE_STATUS_VANILLA_COUNT) and resolving any SubEffect::statusKey references.
// Returns nullptr if `enabled` is false, `baseBuffList` is null, or its nextRowId() < BATTLE_STATUS_VANILLA_COUNT.
BdatHeader* rebuildBuffListTable(const BdatHeader* baseBuffList, bool enabled);

// O(1) lookup by assigned status ID (returns nullptr for id == 0 or unassigned).
const RegisteredStatus* findById(u32 id);
const RegisteredStatus* findByKey(const std::string& key);
u16 getIdByKey(const std::string& key);

// Copies the Spec for `id` by value so callers can safely invoke callbacks without
// holding pointers into the internal registry vector.
bool copySpecById(u32 id, Spec& outSpec);

// Returns all currently registered statuses (in registration order).
const std::vector<RegisteredStatus>& getAll();

// Convenience queries used by engine dispatch points.
Kind getKind(u32 id);
bool isInstantEvent(u32 id);
s32 getEffectSlot(u32 id);
f32 getDefaultInterval(u32 id);
bool isEnemyAura(u32 id);

// Custom help text & "shown once" tracking (never touches save FLAG_BUFF_HELP).
bool hasHelpText(u32 id);
const char* getHelpText(u32 id);
bool wasHelpShown(u32 id);
void markHelpShown(u32 id);
void resetHelpShown();

// Custom HUD icon TPL lookup. Returns nullptr if id == 0 or has no custom icon texture.
TPLPalette* getCustomIconTpl(u32 id);

// Invokes optional C++ callbacks if registered for `entry->mId`.
void invokeUpdateStats(cf::CActorParam* actor, const cf::CBattleStateEntry* entry);
void invokeTick(cf::CActorParam* actor, cf::CBattleStateEntry* entry);

} // namespace cf::custom_statuses
