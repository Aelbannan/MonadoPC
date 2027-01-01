#pragma once

// Central registry for Enhanced-mode runtime BDAT table extensions and edits.
// Every table overridden in Enhanced mode is built once per load through a single
// TableExtender so multiple features never overwrite each other's rows.

#include "kyoshin/cf/ElementalAutoAttack.hpp"

#include <cstddef>
#include <types.h>

namespace cf::enhanced_bdat {

struct CancelGemIds {
    u16 cancelPower = 0;
    u16 cancelRecast = 0;
    u16 cancelGauge = 0;
    u16 physicalCancel = 0;
    u16 etherCancel = 0;
};

using ElementalAutoGemIds = cf::elemental_auto::GemIds;

// Clears previous overrides and registers all Enhanced-mode BDAT extensions.
// In Vanilla profiles this leaves all base BDAT tables untouched.
void registerAll();

// Rebuilds only the BTL_bufflist override from the CustomStatuses registry and
// refreshes CfBdat::spBtlBuffListFileData. Safe to call at runtime after adding
// or removing runtime custom statuses (no-op in Vanilla profiles).
void rebuildBuffListTable();

// Returns the registered BTL_skilllist row IDs for the 5 Art Cancel gems (0 in Vanilla).
const CancelGemIds& getCancelGemIds();

// Returns the registered BTL_skilllist row IDs for the 6 Elemental Imbue gems (0 in Vanilla).
const ElementalAutoGemIds& getElementalAutoGemIds();

// Writes all Enhanced-mode custom gem skill IDs associated with `element` into `outIds`
// (up to `maxOut`) and returns how many were written (0 in Vanilla).
size_t getCustomSkillIdsForElement(u8 element, u16* outIds, size_t maxOut);

} // namespace cf::enhanced_bdat
