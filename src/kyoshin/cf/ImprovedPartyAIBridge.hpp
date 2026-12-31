#pragma once

namespace cf {

class CAIAction;

// Evaluates improved AI for AI-controlled Shulk and Melia when enabled.
// Returns true if an action was queued into `ai`, or false to fall back to vanilla AI.
bool tryImprovedPartyAI(CAIAction* ai);

} // namespace cf
