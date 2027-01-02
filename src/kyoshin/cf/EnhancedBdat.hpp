#pragma once

// Central registry for Enhanced-mode runtime BDAT table extensions and edits.
// Every table overridden in Enhanced mode is built once per load through a single
// TableExtender so multiple features never overwrite each other's rows.

#include <types.h>
#include <vector>

#include "kyoshin/cf/object/CActorParamSkillTable.hpp"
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
