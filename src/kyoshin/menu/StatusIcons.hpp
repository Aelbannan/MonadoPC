#pragma once

// PC version: all statuses of an actor at once, with the time that is left (setting detailed_status_icons), and the mark for
// Break, Topple, Daze and Crushed with the ring for Unstoppable. The original shows one buff and one debuff in turns.

#include "kyoshin/menu/StatusIconRules.hpp"

#include <optional>

namespace cf { class CfObjectActor; struct CBattleStateEntry; }

namespace status_icons {

constexpr int kRowIcons = 5; // the others are only counted

bool isDetailed();
// Whether the displays leave the status out
bool isSilent(const cf::CBattleStateEntry& entry);
// Whether the mark at the bar shows the status, so that it needs no icon of its own
bool isInMark(u32 statusId);

// What is shown for an actor, also for the tests
struct Mark {
    Step step = Step::None;
    std::optional<Status> stepStatus;
    std::optional<Status> unstoppable;
};
struct Rows {
    std::vector<Status> buffs, debuffs; // without those that have no icon
    u32 heldId = 0; // the aura, the last of the buffs
};
Mark getMark(cf::CfObjectActor* actor);
Rows getRows(cf::CfObjectActor* actor);

// Whether the mark is drawn here in place of the one in the layout
bool hasOwnMark(const Mark& mark);

// All of these draw in the units of the pane, y downwards
void drawMark(const Mark& mark, u8 alpha);
void drawEnemyRows(const Rows& rows, u8 alpha);
void drawPartyRows(const Rows& rows, u8 alpha);
// In one line: the buffs from the left end, the debuffs up to the right one. `y` is its top
void drawNameplateRow(const Rows& rows, f32 left, f32 right, f32 y, f32 size, u8 alpha, int maxPlaces = kRowIcons);

} // namespace status_icons
