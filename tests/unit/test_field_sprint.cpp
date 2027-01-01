// Enhanced mode L3 / Left Ctrl field sprint toggle logic (src/kyoshin/cf/FieldSprint.hpp).

#include "test_support.hpp"

#include "kyoshin/cf/FieldSprint.hpp"

#include <cmath>

namespace {

bool approx(float a, float b) { return std::fabs(a - b) < 1e-5f; }

void testToggleAndAdditiveStacking() {
    cf::FieldSprint sprint;
    CHECK(!sprint.active);

    // Normal movement before toggling: base speed unchanged.
    CHECK(approx(sprint.update(true, false, true, 1.0f, false, 1.0f), 1.0f));
    CHECK(!sprint.active);

    // Press L3 while moving outside battle in Enhanced mode: +0.35 additive bonus.
    CHECK(approx(sprint.update(true, false, true, 1.0f, true, 1.0f), 1.35f));
    CHECK(sprint.active);

    // Stays active on subsequent frames while moving.
    CHECK(approx(sprint.update(true, false, true, 0.8f, false, 1.0f), 1.35f));
    CHECK(sprint.active);

    // Stacks additively with Quick Step (+25% -> 1.25 base + 0.35 sprint = 1.60).
    CHECK(approx(sprint.update(true, false, true, 1.0f, false, 1.25f), 1.60f));
    CHECK(sprint.active);

    // Press L3 again: toggles off.
    CHECK(approx(sprint.update(true, false, true, 1.0f, true, 1.25f), 1.25f));
    CHECK(!sprint.active);
}

void testAutoDisableOnStop() {
    cf::FieldSprint sprint;

    // Pressing L3 while standing still does not activate sprint.
    CHECK(approx(sprint.update(true, false, true, 0.0f, true, 1.0f), 1.0f));
    CHECK(!sprint.active);

    // Activate while moving.
    CHECK(approx(sprint.update(true, false, true, 1.0f, true, 1.0f), 1.35f));
    CHECK(sprint.active);

    // Stopping (stick below threshold) auto-disables sprint.
    CHECK(approx(sprint.update(true, false, true, 0.05f, false, 1.0f), 1.0f));
    CHECK(!sprint.active);

    // Resuming movement stays at base speed until L3 is pressed again.
    CHECK(approx(sprint.update(true, false, true, 1.0f, false, 1.0f), 1.0f));
    CHECK(!sprint.active);
}

void testAutoDisableOnBattleAndControlLoss() {
    cf::FieldSprint sprint;

    // Activate outside battle.
    CHECK(approx(sprint.update(true, false, true, 1.0f, true, 1.0f), 1.35f));
    CHECK(sprint.active);

    // Entering battle auto-disables sprint.
    CHECK(approx(sprint.update(true, true, true, 1.0f, false, 1.0f), 1.0f));
    CHECK(!sprint.active);

    // Pressing L3 in battle does not activate sprint.
    CHECK(approx(sprint.update(true, true, true, 1.0f, true, 1.0f), 1.0f));
    CHECK(!sprint.active);

    // Leaving battle keeps it off until toggled again.
    CHECK(approx(sprint.update(true, false, true, 1.0f, false, 1.0f), 1.0f));
    CHECK(!sprint.active);

    // Losing movement control (bind/held/menu) auto-disables sprint.
    CHECK(approx(sprint.update(true, false, true, 1.0f, true, 1.0f), 1.35f));
    CHECK(sprint.active);
    CHECK(approx(sprint.update(true, false, false, 1.0f, false, 1.0f), 1.0f));
    CHECK(!sprint.active);
}

void testVanillaDisabled() {
    cf::FieldSprint sprint;

    // Vanilla profile ignores L3 toggle.
    CHECK(approx(sprint.update(false, false, true, 1.0f, true, 1.0f), 1.0f));
    CHECK(!sprint.active);

    // Switching from Enhanced to Vanilla clears active sprint.
    CHECK(approx(sprint.update(true, false, true, 1.0f, true, 1.0f), 1.35f));
    CHECK(sprint.active);
    CHECK(approx(sprint.update(false, false, true, 1.0f, false, 1.0f), 1.0f));
    CHECK(!sprint.active);
}

} // namespace

int main() {
    testToggleAndAdditiveStacking();
    testAutoDisableOnStop();
    testAutoDisableOnBattleAndControlLoss();
    testVanillaDisabled();
    return test::finish("field_sprint");
}
