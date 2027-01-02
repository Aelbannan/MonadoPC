// What the icons for buffs and debuffs and the mark for Break, Topple and Daze show.

#include "kyoshin/menu/StatusIconRules.hpp"
#include "test_support.hpp"

#include <cmath>

namespace {

using namespace status_icons;

bool isNear(f32 a, f32 b) { return std::abs(a - b) < 0.001f; }

void testStep() {
    CHECK(getStep({}) == Step::None);
    Steps now;
    now.isBroken = true;
    CHECK(getStep(now) == Step::Break);
    now.isCrushed = true; // Break can be given again while the target is crushed, but Daze is what it needs now
    CHECK(getStep(now) == Step::Crushed);
    now.isToppled = true;
    CHECK(getStep(now) == Step::Topple);
    now.isAsleep = true;
    CHECK(getStep(now) == Step::Sleep);
    now.isDazed = true;
    CHECK(getStep(now) == Step::Daze);
}

void testTime() {
    CHECK(isNear(getPartOver({1, 20.0f, 20.0f, true}), 0.0f));
    CHECK(isNear(getPartOver({1, 20.0f, 5.0f, true}), 0.75f));
    CHECK(isNear(getPartOver({1, 20.0f, 30.0f, true}), 0.0f)); // longer than its duration
    CHECK(isNear(getPartOver({1, 0.0f, 0.0f, false}), 0.0f));
    CHECK(isNear(getPartOver({1, 20.0f, 5.0f, false}), 0.0f));
}

void testBlinking() {
    int changes = 0;
    bool wasOff = false;
    for (int frame = 0; frame < 30 * 6; frame++) {
        const Status status = {1, 20.0f, 6.0f - static_cast<f32>(frame) / 30.0f, true};
        const bool isOff = isBlinkedOff(status);
        CHECK(!isOff || status.timeLeft < kBlinkSeconds);
        changes += isOff != wasOff ? 1 : 0;
        wasOff = isOff;
    }
    CHECK(changes >= 11 && changes <= 12); // off and on twice in each of the last three seconds
    CHECK(!isBlinkedOff({1, 0.0f, 0.0f, false}));
}

void testRow() {
    std::vector<Status> row;
    addStatus(row, {7, 20.0f, 10.0f, true});
    addStatus(row, {8, 20.0f, 4.0f, true});
    addStatus(row, {7, 30.0f, 25.0f, true}); // the same one from another actor, for longer
    addStatus(row, {7, 30.0f, 2.0f, true});
    CHECK(row.size() == 2);
    CHECK(row[0].id == 7 && isNear(row[0].timeLeft, 25.0f) && isNear(row[0].time, 30.0f));
    CHECK(row[1].id == 8);
    addStatus(row, {8, 0.0f, 0.0f, false});
    addStatus(row, {8, 90.0f, 90.0f, true});
    CHECK(!row[1].hasLimit);
    CHECK(getHiddenCount(3, 5) == 0 && getHiddenCount(5, 5) == 0 && getHiddenCount(8, 5) == 3);
}

} // namespace

int main() {
    testStep();
    testTime();
    testBlinking();
    testRow();
    return test::finish("test_status_icons");
}
