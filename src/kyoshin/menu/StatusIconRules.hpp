#pragma once

// PC version: what the icons for the statuses of an actor show, without the game, for the unit tests. StatusIcons.cpp draws them.

#include <types.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace status_icons {

struct Status {
    u16 id = 0;
    f32 time = 0.0f;     // the whole duration in seconds
    f32 timeLeft = 0.0f; // in seconds
    bool hasLimit = true;
};

// The large mark at the bar of an actor: the step of Break, Topple and Daze that it is in
enum class Step { None, Daze, Sleep, Topple, Crushed, Break };

struct Steps {
    bool isDazed = false, isAsleep = false, isToppled = false, isCrushed = false, isBroken = false;
};

inline Step getStep(const Steps& now) {
    if (now.isDazed) return Step::Daze;
    if (now.isAsleep) return Step::Sleep;
    if (now.isToppled) return Step::Topple;
    if (now.isCrushed) return Step::Crushed;
    if (now.isBroken) return Step::Break;
    return Step::None;
}

// The part of the duration that is over, from 0 to 1. Always 0 without a limit.
inline f32 getPartOver(const Status& status) {
    if (!status.hasLimit || status.time <= 0.0f) return 0.0f;
    return std::clamp(1.0f - status.timeLeft / status.time, 0.0f, 1.0f);
}

constexpr f32 kBlinkSeconds = 3.0f;

// An icon blinks twice a second before it goes. By the time that is left, so it also stands still when the battle does.
inline bool isBlinkedOff(const Status& status) {
    if (!status.hasLimit || status.timeLeft >= kBlinkSeconds) return false;
    const f32 phase = status.timeLeft * 2.0f;
    return phase - std::floor(phase) < 0.4f;
}

// Several actors can give the same status: one icon, for the one that lasts the longest
inline void addStatus(std::vector<Status>& row, const Status& status) {
    for (Status& other : row) {
        if (other.id != status.id) continue;
        if (other.hasLimit && (!status.hasLimit || status.timeLeft > other.timeLeft)) other = status;
        return;
    }
    row.push_back(status);
}

// How many icons of a row are left out; the rest stays in its order.
inline int getHiddenCount(size_t count, int limit) { return std::max(static_cast<int>(count) - limit, 0); }

} // namespace status_icons
