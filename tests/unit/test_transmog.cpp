#include <types.h>

#include "monado/profiles.hpp"
#include "monado/save/save_sidecar.hpp"
#include "monado/transmog.hpp"
#include "test_support.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace transmog = monado::transmog;
namespace profiles = monado::profiles;
namespace save = monado::save;

void testResolveVanillaVsEnabled() {
    transmog::resetActiveState();
    transmog::setSlot(1, 0, 42);                  // Shulk Head -> row 42
    transmog::setSlot(1, 1, transmog::kDefaultAppearance); // Shulk Body -> default/unequipped
    transmog::setSlot(1, 5, 17);                  // Shulk Weapon -> row 17

    // In a Vanilla profile all slots pass through realRow unchanged.
    test::TempDir directory;
    profiles::open(directory.path(), profiles::Mode::Vanilla);
    CHECK(transmog::resolveArmorRow(1, 0, 99) == 99);
    CHECK(transmog::resolveArmorRow(1, 1, 88) == 88);
    CHECK(transmog::resolveArmorRow(1, 2, 77) == 77);
    CHECK(transmog::resolveWeaponRow(1, 12) == 12);

    // In an Enhanced one overrides apply while unset slots still pass through realRow.
    test::TempDir enhanced;
    profiles::open(enhanced.path(), profiles::Mode::Enhanced);
    CHECK(transmog::resolveArmorRow(1, 0, 99) == 42);
    CHECK(transmog::resolveArmorRow(1, 1, 88) == 0);
    CHECK(transmog::resolveArmorRow(1, 2, 77) == 77);
    CHECK(transmog::resolveWeaponRow(1, 12) == 17);

    // Weapons reject kDefaultAppearance (0) and fall back to kUseEquipped (-1).
    transmog::setSlot(1, 5, transmog::kDefaultAppearance);
    CHECK(transmog::getSlot(1, 5) == transmog::kUseEquipped);
    CHECK(transmog::resolveWeaponRow(1, 12) == 12);

    // Resetting clears all overrides.
    transmog::resetActiveState();
    CHECK(transmog::resolveArmorRow(1, 0, 99) == 99);
    CHECK(!transmog::hasAnyActiveOverride(transmog::getActiveState()));
}

void testClearCharacter() {
    test::TempDir enhanced;
    profiles::open(enhanced.path(), profiles::Mode::Enhanced);
    transmog::resetActiveState();

    // Nothing set yet.
    CHECK(!transmog::hasCharacterOverride(1));
    CHECK(!transmog::clearCharacter(1));
    CHECK(!transmog::hasCharacterOverride(transmog::kMaxChars));
    CHECK(!transmog::clearCharacter(transmog::kMaxChars));

    // Set overrides on multiple slots for character 1 and one slot for character 2.
    transmog::setSlot(1, 0, 42);
    transmog::setSlot(1, 1, transmog::kDefaultAppearance);
    transmog::setSlot(1, transmog::kSlotWeapon, 17);
    transmog::setSlot(2, 1, 55);

    CHECK(transmog::hasCharacterOverride(1));
    CHECK(transmog::hasCharacterOverride(2));
    CHECK(!transmog::hasCharacterOverride(3));

    // Clearing character 1 resets all its slots without touching character 2.
    CHECK(transmog::clearCharacter(1));
    CHECK(!transmog::hasCharacterOverride(1));
    CHECK(transmog::getSlot(1, 0) == transmog::kUseEquipped);
    CHECK(transmog::getSlot(1, 1) == transmog::kUseEquipped);
    CHECK(transmog::getSlot(1, transmog::kSlotWeapon) == transmog::kUseEquipped);
    CHECK(transmog::resolveArmorRow(1, 0, 99) == 99);
    CHECK(transmog::resolveArmorRow(1, 1, 88) == 88);
    CHECK(transmog::resolveWeaponRow(1, 12) == 12);

    // Character 2 stays intact.
    CHECK(transmog::hasCharacterOverride(2));
    CHECK(transmog::getSlot(2, 1) == 55);
    CHECK(transmog::resolveArmorRow(2, 1, 88) == 55);

    // Clearing character 1 again is a no-op.
    CHECK(!transmog::clearCharacter(1));

    // Clearing character 2 removes the remaining override.
    CHECK(transmog::clearCharacter(2));
    CHECK(!transmog::hasCharacterOverride(2));
    CHECK(!transmog::hasAnyActiveOverride(transmog::getActiveState()));
}

void testUnlocks() {
    // In a Vanilla profile unlocks are not recorded.
    test::TempDir directory;
    profiles::open(directory.path(), profiles::Mode::Vanilla);
    CHECK(!transmog::unlockEquipRow(10));
    CHECK(!transmog::unlockWeaponRow(3));

    test::TempDir enhanced;
    profiles::open(enhanced.path(), profiles::Mode::Enhanced);
    CHECK(!transmog::unlockEquipRow(0));
    CHECK(!transmog::unlockWeaponRow(0));
    CHECK(transmog::unlockEquipRow(25));
    CHECK(transmog::unlockEquipRow(10));
    CHECK(!transmog::unlockEquipRow(10)); // duplicate
    CHECK(transmog::unlockWeaponRow(3));
    CHECK(transmog::isEquipRowUnlocked(10));
    CHECK(!transmog::isEquipRowUnlocked(99));
    CHECK(transmog::isWeaponRowUnlocked(3));

    const std::string json = transmog::writeUnlocksJson(transmog::getUnlockedEquipRows(), transmog::getUnlockedWeaponRows());
    std::vector<uint16_t> equip, weapons;
    CHECK(transmog::parseUnlocksJson(json, equip, weapons));
    CHECK((equip == std::vector<uint16_t>{10, 25} && weapons == std::vector<uint16_t>{3}));

    // Another save has others, and nothing of the last one
    transmog::setUnlocks({7}, {});
    CHECK(transmog::isEquipRowUnlocked(7) && !transmog::isEquipRowUnlocked(10) && !transmog::isWeaponRowUnlocked(3));

    // Corrupt JSON is rejected without touching output vectors.
    std::vector<uint16_t> eq = {7};
    std::vector<uint16_t> wp = {8};
    CHECK(!transmog::parseUnlocksJson("{not valid json", eq, wp));
    CHECK(eq.size() == 1 && eq[0] == 7);
    CHECK(wp.size() == 1 && wp[0] == 8);
}

void testSidecarTransmogRoundTrip() {
    static save::SaveExtras parsedVanilla;
    CHECK(save::parseSidecarJson("{\"formatVersion\":1,\"region\":\"US\"}", parsedVanilla));
    CHECK(!parsedVanilla.hasTransmog);
    CHECK(!transmog::hasAnyActiveOverride(parsedVanilla.transmog));

    // Overrides round-trip accurately.
    static save::SaveExtras withTransmog;
    withTransmog.transmog[1] = {42, 0, -1, 15, 22, 7};
    withTransmog.transmog[2] = {-1, 100, -1, -1, -1, -1};
    const std::string json = "{\"formatVersion\":1,\"transmog\":" + save::writeTransmogJson(withTransmog.transmog) + "}";

    static save::SaveExtras parsed;
    CHECK(save::parseSidecarJson(json, parsed));
    CHECK(parsed.hasTransmog);
    CHECK(parsed.transmog[1][0] == 42);
    CHECK(parsed.transmog[1][1] == 0);
    CHECK(parsed.transmog[1][2] == -1);
    CHECK(parsed.transmog[1][3] == 15);
    CHECK(parsed.transmog[1][4] == 22);
    CHECK(parsed.transmog[1][5] == 7);
    CHECK(parsed.transmog[2][1] == 100);
    CHECK(parsed.transmog[3][0] == -1);

    // Malformed negative values (< -1) and weapon == 0 are clamped to -1.
    static save::SaveExtras clamped;
    CHECK(save::parseSidecarJson(
        "{\"formatVersion\":1,\"region\":\"US\",\"transmog\":{\"1\":[-5,-2,0,-1,-1,0]}}", clamped));
    CHECK(clamped.transmog[1][0] == -1);
    CHECK(clamped.transmog[1][1] == -1);
    CHECK(clamped.transmog[1][2] == 0);
    CHECK(clamped.transmog[1][5] == -1);
}

} // namespace

int main() {
    testResolveVanillaVsEnabled();
    testClearCharacter();
    testUnlocks();
    testSidecarTransmogRoundTrip();
    return test::finish("transmog");
}
