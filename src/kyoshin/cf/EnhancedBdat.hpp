#pragma once

// Central registry for Enhanced-mode runtime BDAT table extensions and edits.
// Every table overridden in Enhanced mode is built once per load through a single
// TableExtender so multiple features never overwrite each other's rows.

#include <types.h>
#include <vector>

namespace cf::enhanced_bdat {

// Clears previous overrides and registers all Enhanced-mode BDAT extensions.
// In Vanilla profiles this leaves all base BDAT tables untouched.
void registerAll();

// Whether BTL_skilllist has the rows of the gems in GemRegistry.hpp. Never in Vanilla.
bool hasGems();

// Rebuilds only the BTL_bufflist override from the CustomStatuses registry and
// refreshes CfBdat::spBtlBuffListFileData. Safe to call at runtime after adding
// or removing runtime custom statuses (no-op in Vanilla profiles).
void rebuildBuffListTable();

// The gems of Enhanced mode that a crystal of this element can have. None in Vanilla.
std::vector<u16> getGemIdsOfElement(u8 element);

} // namespace cf::enhanced_bdat
