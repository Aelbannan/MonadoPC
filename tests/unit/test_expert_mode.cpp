// The rules of Expert Mode, and what the file beside a save keeps of it.

#include "test_support.hpp"

#include "monado/expert_mode.hpp"
#include "monado/save/save_sidecar.hpp"

#include <string>

namespace expert = monado::expert_mode;
namespace save = monado::save;

namespace {

expert::LevelExp makeTable() {
    expert::LevelExp table{};
    for (int level = 2; level <= expert::kMaxLevel; level++) {
        table[level] = static_cast<uint32_t>(level * 100);
    }
    return table;
}

void testLevels() {
    const expert::LevelExp table = makeTable();
    CHECK(expert::getExpUpTo(table, 1) == 0);
    CHECK(expert::getExpUpTo(table, 3) == 500);

    // Down: the EXP of both levels and that for the next one
    expert::Progress progress{5, 70};
    uint32_t reserve = 10;
    CHECK(expert::moveTo(table, 3, progress, reserve));
    CHECK(progress.level == 3 && progress.exp == 0);
    CHECK(reserve == 10 + 70 + 400 + 500);

    // Up again: nothing is lost and nothing is won
    CHECK(expert::moveTo(table, 5, progress, reserve));
    CHECK(progress.level == 5 && reserve == 80);

    // Not enough: nothing changes
    CHECK(!expert::moveTo(table, 6, progress, reserve));
    CHECK(progress.level == 5 && progress.exp == 0 && reserve == 80);

    // What counted for the next level helps to pay for it
    progress = {5, 550};
    reserve = 50;
    CHECK(expert::moveTo(table, 6, progress, reserve));
    CHECK(progress.level == 6 && progress.exp == 0 && reserve == 0);

    // The same level leaves the progress alone
    progress = {5, 70};
    CHECK(expert::moveTo(table, 5, progress, reserve));
    CHECK(progress.exp == 70);

    CHECK(!expert::moveTo(table, 0, progress, reserve));
    CHECK(!expert::moveTo(table, 100, progress, reserve));

    // After the last level the EXP goes on
    progress = {99, 99999999};
    reserve = expert::kMaxReserve - 5;
    CHECK(expert::moveTo(table, 98, progress, reserve));
    CHECK(reserve == expert::kMaxReserve);

    // A full reserve stays full, also on the way up
    progress = {5, 5000};
    reserve = expert::kMaxReserve;
    CHECK(expert::moveTo(table, 6, progress, reserve));
    CHECK(reserve == expert::kMaxReserve);
}

void testLevelCap() {
    CHECK(expert::getBossLevel(0, false) == 8);
    CHECK(expert::getBossLevel(20, false) == 8); // until the boss is beaten
    CHECK(expert::getBossLevel(21, false) == 10);
    CHECK(expert::getBossLevel(100, false) == 28 && expert::getBossLevel(124, false) == 28);
    CHECK(expert::getBossLevel(358, false) == 72); // Zanza has 50 there
    CHECK(expert::getBossLevel(389, false) == 75 && expert::getBossLevel(389, true) == 78);
    CHECK(expert::getBossLevel(388, true) == 78 && expert::getBossLevel(385, true) == 75);
    CHECK(expert::getBossLevel(390, true) == 79);
    CHECK(expert::getBossLevel(401, true) == 82);
    CHECK(expert::getBossLevel(402, true) == 0);
    for (int step = 1; step <= 401; step++) {
        CHECK(expert::getBossLevel(step, true) >= expert::getBossLevel(step - 1, true)); // never lower
    }

    const expert::LevelExp table = makeTable();
    CHECK(expert::getExpBelowCap(table, 0, {5, 70}, 123456) == 123456);
    CHECK(expert::getExpBelowCap(table, 7, {5, 70}, 100) == 100);
    CHECK(expert::getExpBelowCap(table, 7, {5, 70}, 99999) == 600 + 700 - 70); // just the level
    CHECK(expert::getExpBelowCap(table, 7, {7, 0}, 1) == 0);
    CHECK(expert::getExpBelowCap(table, 7, {9, 20}, 1000) == 0);
    CHECK(expert::getExpBelowCap(table, 7, {6, 5000}, 10) == 0); // has more than it takes already
}

void testCoins() {
    expert::Character character;
    CHECK(expert::noteReached(character, 6)); // as in the original game
    CHECK(expert::isEmpty(character));

    expert::noteLowered(character, 6);
    expert::noteLowered(character, 4); // further down: 6 was still the highest
    CHECK(character.highestLevel == 6);
    CHECK(!expert::noteReached(character, 5));
    CHECK(!expert::noteReached(character, 6));
    CHECK(expert::noteReached(character, 7));
    CHECK(expert::isEmpty(character));
}

void testReserve() {
    expert::Character character;
    expert::addReserve(character, 5);
    expert::addReserve(character, 7);
    CHECK(character.reserve == 12);
    expert::addReserve(character, 0xFFFFFFFF);
    CHECK(character.reserve == expert::kMaxReserve);
}

void testSidecar() {
    static save::SaveExtras sidecar; // static: too large for the stack on Windows
    sidecar.expertMode[1] = {2579494, 73};
    sidecar.expertMode[8] = {0, 12};
    static save::SaveExtras read;
    CHECK(save::parseSidecarJson("{\"formatVersion\":1,\"expertMode\":" + save::writeExpertModeJson(sidecar.expertMode) + "}", read));
    CHECK(read.expertMode[1].reserve == 2579494 && read.expertMode[1].highestLevel == 73);
    CHECK(read.expertMode[8].reserve == 0 && read.expertMode[8].highestLevel == 12);
    CHECK(expert::isEmpty(read.expertMode[2]));

    // Edited by hand
    CHECK(save::parseSidecarJson("{\"formatVersion\":1,\"expertMode\":{\"1\":[4000000000,200,7],\"40\":[1,2],\"2\":[],\"3\":[9]}}", read));
    CHECK(read.expertMode[1].reserve == expert::kMaxReserve && read.expertMode[1].highestLevel == expert::kMaxLevel);
    CHECK(expert::isEmpty(read.expertMode[2]));
    CHECK(read.expertMode[3].reserve == 9);
    CHECK(!save::parseSidecarJson("{\"formatVersion\":1,\"expertMode\":{\"1\":[-1,2]}}", read));
}

} // namespace

int main() {
    testLevels();
    testLevelCap();
    testCoins();
    testReserve();
    testSidecar();
    return test::finish("expert_mode");
}
