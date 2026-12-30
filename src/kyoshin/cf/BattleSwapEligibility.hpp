#pragma once

#include <cstdint>

namespace cf {
namespace battle_swap {

struct SwapCandidate {
    uint16_t charId = 0;
    bool alive = false;
    bool ready = false;
    bool inBattle = false;
    bool steeredByOtherPlayer = false;
};

struct SwapContext {
    bool enabled = false;
    bool inBattle = false;
    bool blockedByState = false;
    uint16_t currentCharId = 0;
    SwapCandidate slots[3]; // in stable party slot order (CtrlObjectParamWork::getSlots)
};

// Returns the index in [0..2] of the next eligible swap target after currentCharId, or -1 if none.
// direction >= 0 cycles forward (+1), direction < 0 cycles backward (-1).
inline int pickNextSwapTarget(const SwapContext& ctx, int direction = 1) {
    if (!ctx.enabled || !ctx.inBattle || ctx.blockedByState || ctx.currentCharId == 0) {
        return -1;
    }
    int currentIdx = -1;
    for (int i = 0; i < 3; ++i) {
        if (ctx.slots[i].charId == ctx.currentCharId) {
            currentIdx = i;
            break;
        }
    }
    if (currentIdx < 0) {
        return -1;
    }
    const int dir = direction < 0 ? -1 : 1;
    for (int step = 1; step < 3; ++step) {
        const int idx = (currentIdx + dir * step + 3) % 3;
        const SwapCandidate& cand = ctx.slots[idx];
        if (cand.charId != 0 && cand.charId != ctx.currentCharId && cand.alive && cand.ready &&
            cand.inBattle && !cand.steeredByOtherPlayer) {
            return idx;
        }
    }
    return -1;
}

} // namespace battle_swap
} // namespace cf
