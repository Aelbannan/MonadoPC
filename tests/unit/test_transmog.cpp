#include <types.h>

#include "monado/config.hpp"
#include "monado/save/save_sidecar.hpp"
#include "monado/transmog.hpp"
#include "test_support.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace transmog = monado::transmog;
namespace config = monado::config;
namespace save = monado::save;

void testResolveVanillaVsEnabled() {
    transmog::resetActiveState();
    transmog::setSlot(1, 0, 42);                  // Shulk Head -> row 42
    transmog::setSlot(1, 1, transmog::kDefaultAppearance); // Shulk Body -> default/unequipped
    transmog::setSlot(1, 5, 17);                  // Shulk Weapon -> row 17

    // With config.transmog == false (vanilla default), all slots pass through realRow unchanged.
    config::Config off;
    off.transmog = false;
    config::set(off);
    CHECK(transmog::resolveArmorRow(1, 0, 99) == 99);
    CHECK(transmog::resolveArmorRow(1, 1, 88) == 88);
    CHECK(transmog::resolveArmorRow(1, 2, 77) == 77);
    CHECK(transmog::resolveWeaponRow(1, 12) == 12);

    // With config.transmog == true, overrides apply while unset slots still pass through realRow.
    config::Config on;
    on.transmog = true;
    config::set(on);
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

void testUnlocks() {
    // When config.transmog == false (vanilla default), unlocks are not recorded.
    config::Config off;
    off.transmog = false;
    config::set(off);
    CHECK(!transmog::unlockEquipRow(10));
    CHECK(!transmog::unlockWeaponRow(3));

    config::Config on;
    on.transmog = true;
    config::set(on);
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
    // Vanilla sidecar without transmog omits the field and parses cleanly.
    static save::SaveExtras vanilla;
    const std::string vanillaJson = save::writeSidecarJson(vanilla);
    CHECK(vanillaJson.find("transmog") == std::string::npos);

    static save::SaveExtras parsedVanilla;
    CHECK(save::parseSidecarJson(vanillaJson, parsedVanilla));
    CHECK(!parsedVanilla.hasTransmog);
    CHECK(!transmog::hasAnyActiveOverride(parsedVanilla.transmog));

    // Sidecar with active transmog overrides round-trips accurately.
    static save::SaveExtras withTransmog;
    withTransmog.hasTransmog = true;
    withTransmog.transmog[1] = {42, 0, -1, 15, 22, 7};
    withTransmog.transmog[2] = {-1, 100, -1, -1, -1, -1};

    const std::string json = save::writeSidecarJson(withTransmog);
    CHECK(json.find("\"transmog\"") != std::string::npos);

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
    testUnlocks();
    testSidecarTransmogRoundTrip();
    return test::finish("transmog");
}
