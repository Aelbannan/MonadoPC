#pragma once

// Central registry for Enhanced-mode runtime BDAT table extensions and edits.
// Every table overridden in Enhanced mode is built once per load through a single
// TableExtender so multiple features never overwrite each other's rows.

#include <types.h>
#include <vector>

#include "kyoshin/cf/object/CActorParamSkillTable.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/plugin/BdatExtend.hpp"

namespace cf::enhanced_bdat {

// Enhanced description for Dunban's Critical Drain passive skill (MNU_PSskil "help").
inline constexpr const char* kCriticalDrainEnhancedHelp =
    "[Battle Party]\nRestores HP on crits\n(1% on multi-hit arts).";

// Builds an overridden MNU_PSskil table with Enhanced passive skill descriptions.
// Returns an empty vector in Vanilla mode or if no rows were modified.
inline std::vector<u8> patchPassiveSkillHelpTable(
    const BdatHeader* baseHelp,
    const BdatHeader* basePsvSkills,
    bool enhanced) {
    if (!enhanced || baseHelp == nullptr || basePsvSkills == nullptr) {
        return {};
    }

    monado::bdat::TableExtender ext(baseHelp);
    if (!ext.isValid()) {
        return {};
    }

    const s32 rowBase = static_cast<s32>(CBdat::getRowBase(basePsvSkills));
    const u32 rowCount = CBdat::getMaxRow(basePsvSkills);
    bool edited = false;
    for (u32 i = 0; i < rowCount; ++i) {
        const s32 rowId = rowBase + static_cast<s32>(i);
        const u8 skillId = getBdatStringColumnValue(basePsvSkills, "skill", rowId).b;
        if (skillId == cf::SKILL_CRITICAL_HEALS) {
            auto row = ext.editRow(rowId);
            if (row.isValid()) {
                row.setString("help", kCriticalDrainEnhancedHelp);
                edited = true;
            }
        }
    }

    return edited ? ext.build() : std::vector<u8>{};
}

// The damage of the party's poison (Lurgy and Earth Discharge) against Vanilla, in percent. It ticks 15 times.
inline constexpr u32 kPoisonPercent = 75;

// Builds an overridden pc_arts table with weaker poison. Empty in Vanilla mode or if no row was changed.
inline std::vector<u8> patchPoisonArts(const BdatHeader* baseArts, bool enhanced) {
    if (!enhanced || baseArts == nullptr) {
        return {};
    }
    monado::bdat::TableExtender ext(baseArts);
    if (!ext.isValid()) {
        return {};
    }
    const s32 rowBase = static_cast<s32>(CBdat::getRowBase(baseArts));
    const u32 rowCount = CBdat::getMaxRow(baseArts);
    bool edited = false;
    for (u32 i = 0; i < rowCount; ++i) {
        const s32 rowId = rowBase + static_cast<s32>(i);
        if (getBdatStringColumnValue(baseArts, "st_type", rowId).h != cf::BATTLE_STATUS_DOT_D) continue;
        auto row = ext.editRow(rowId);
        if (!row.isValid()) continue;
        row.setU8("st_val", static_cast<u8>(getBdatStringColumnValue(baseArts, "st_val", rowId).b * kPoisonPercent / 100));
        edited = true;
    }
    return edited ? ext.build() : std::vector<u8>{};
}

// Ties of Friendship raises the chance of a chain attack by 5% in Vanilla, and here as much as Chain of Friendship.
// For that, linking it costs more: 35 affinity coins instead of 14 (Chain of Friendship costs 45).
inline constexpr u8 kChainSkillPercent = 15;
inline constexpr u16 kChainSkillCoins = 35;

// Builds an overridden BTL_PSVskill table in which no skill for the chance of chain attacks gives less, and the ones
// raised cost more coins. Empty in Vanilla mode or if no row was changed.
inline std::vector<u8> patchChainSkills(const BdatHeader* basePsvSkills, bool enhanced) {
    if (!enhanced || basePsvSkills == nullptr) {
        return {};
    }
    monado::bdat::TableExtender ext(basePsvSkills);
    if (!ext.isValid()) {
        return {};
    }
    const s32 rowBase = static_cast<s32>(CBdat::getRowBase(basePsvSkills));
    const u32 rowCount = CBdat::getMaxRow(basePsvSkills);
    bool edited = false;
    for (u32 i = 0; i < rowCount; ++i) {
        const s32 rowId = rowBase + static_cast<s32>(i);
        if (getBdatStringColumnValue(basePsvSkills, "skill", rowId).b != cf::SKILL_CHAIN_CHANCE_UP) continue;
        if (getBdatStringColumnValue(basePsvSkills, "val1", rowId).b >= kChainSkillPercent) continue;
        auto row = ext.editRow(rowId);
        if (!row.isValid()) continue;
        row.setU8("val1", kChainSkillPercent);
        row.setU16("point_SP", kChainSkillCoins); // the coins; "point_PP" is the price of learning the skill
        edited = true;
    }
    return edited ? ext.build() : std::vector<u8>{};
}

// Clears previous overrides and registers all Enhanced-mode BDAT extensions.
// In Vanilla profiles this leaves all base BDAT tables untouched.
void registerAll();

// Whether BTL_skilllist has the rows of the gems in GemRegistry.hpp. Never in Vanilla.
bool hasGems();

// Rebuilds only the BTL_bufflist override from the CustomStatuses registry and
// refreshes CfBdat::spBtlBuffListFileData. Safe to call at runtime after adding
// or removing runtime custom statuses (no-op in Vanilla profiles).
void rebuildBuffListTable();

// Builds and registers the MNU_PSskil override once the Passive Skill menu page BDAT
// is loaded (no-op in Vanilla profiles).
void rebuildPassiveSkillHelpTable();

// The gems of Enhanced mode that a crystal of this element can have. None in Vanilla.
std::vector<u16> getGemIdsOfElement(u8 element);

} // namespace cf::enhanced_bdat
