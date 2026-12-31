#pragma once

// Central registry for Enhanced-mode runtime BDAT table extensions and edits.
// Every table overridden in Enhanced mode is built once per load through a single
// TableExtender so multiple features never overwrite each other's rows.

#include <types.h>

namespace cf::enhanced_bdat {

struct CancelGemIds {
    u16 cancelPower = 0;
    u16 cancelRecast = 0;
    u16 cancelGauge = 0;
    u16 physicalCancel = 0;
    u16 etherCancel = 0;
};

// Clears previous overrides and registers all Enhanced-mode BDAT extensions.
// In Vanilla profiles this leaves all base BDAT tables untouched.
void registerAll();

// Returns the registered BTL_skilllist row IDs for the 5 Art Cancel gems (0 in Vanilla).
const CancelGemIds& getCancelGemIds();

} // namespace cf::enhanced_bdat
