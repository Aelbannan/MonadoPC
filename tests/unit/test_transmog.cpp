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

void testUnlocksJsonAndFileRoundTrip() {
    const std::filesystem::path tempPath =
        std::filesystem::temp_directory_path() / "monado_test_transmog_unlocks.json";
    std::error_code ec;
    std::filesystem::remove(tempPath, ec);

    transmog::setUnlocksPath(tempPath);
    transmog::clearUnlocks();

    // When config.transmog == false (vanilla default), unlocks are not recorded or written to disk.
    config::Config off;
    off.transmog = false;
    config::set(off);
    CHECK(!transmog::unlockEquipRow(10, true));
    CHECK(!transmog::unlockWeaponRow(3, true));
    CHECK(!std::filesystem::exists(tempPath, ec));

    // When config.transmog == true, unlocks are recorded and persisted.
    config::Config on;
    on.transmog = true;
    config::set(on);

    CHECK(!transmog::unlockEquipRow(0, false));
    CHECK(!transmog::unlockWeaponRow(0, false));
    CHECK(transmog::unlockEquipRow(10, false));
    CHECK(!transmog::unlockEquipRow(10, false)); // duplicate
    CHECK(transmog::unlockEquipRow(25, false));
    CHECK(transmog::unlockWeaponRow(3, false));
    CHECK(transmog::unlockWeaponRow(9, true)); // persists to tempPath

    CHECK(transmog::isEquipRowUnlocked(10));
    CHECK(transmog::isEquipRowUnlocked(25));
    CHECK(!transmog::isEquipRowUnlocked(99));
    CHECK(transmog::isWeaponRowUnlocked(3));
    CHECK(transmog::isWeaponRowUnlocked(9));

    // Reload from disk into a fresh state.
    transmog::clearUnlocks();
    CHECK(!transmog::isEquipRowUnlocked(10));
    CHECK(transmog::loadUnlocks());
    CHECK(transmog::isEquipRowUnlocked(10));
    CHECK(transmog::isEquipRowUnlocked(25));
    CHECK(transmog::isWeaponRowUnlocked(3));
    CHECK(transmog::isWeaponRowUnlocked(9));

    // Forgotten ones come back from the file, without a call of loadUnlocks. Those that are not in it do not.
    CHECK(transmog::unlockEquipRow(42, false));
    transmog::forgetUnlocks();
    CHECK(!transmog::isEquipRowUnlocked(42));
    CHECK(transmog::isEquipRowUnlocked(10));

    // Corrupt JSON is rejected without touching output vectors.
    std::vector<uint16_t> eq = {7};
    std::vector<uint16_t> wp = {8};
    CHECK(!transmog::parseUnlocksJson("{not valid json", eq, wp));
    CHECK(eq.size() == 1 && eq[0] == 7);
    CHECK(wp.size() == 1 && wp[0] == 8);

    // A corrupt file on disk must NOT be silently overwritten on subsequent unlocks.
    {
        std::ofstream bad(tempPath, std::ios::binary | std::ios::trunc);
        bad << "{corrupt unlocks file";
    }
    transmog::setUnlocksPath(tempPath);
    CHECK(!transmog::loadUnlocks());
    CHECK(transmog::unlockEquipRow(77, true)); // recorded in memory, but disk write refused
    {
        std::ifstream verify(tempPath, std::ios::binary);
        std::string contents((std::istreambuf_iterator<char>(verify)), std::istreambuf_iterator<char>());
        CHECK(contents == "{corrupt unlocks file");
    }

    std::filesystem::remove(tempPath, ec);
}

void testSaveSidecarTransmogRoundTrip() {
    // Vanilla sidecar without transmog omits the field and parses cleanly.
    static save::SaveSidecar vanilla;
    const std::string vanillaJson = save::writeSidecarJson(vanilla);
    CHECK(vanillaJson.find("transmog") == std::string::npos);

    static save::SaveSidecar parsedVanilla;
    CHECK(save::parseSidecarJson(vanillaJson, parsedVanilla));
    CHECK(!parsedVanilla.hasTransmog);
    CHECK(!transmog::hasAnyActiveOverride(parsedVanilla.transmog));

    // Sidecar with active transmog overrides round-trips accurately.
    static save::SaveSidecar withTransmog;
    withTransmog.hasTransmog = true;
    withTransmog.transmog[1] = {42, 0, -1, 15, 22, 7};
    withTransmog.transmog[2] = {-1, 100, -1, -1, -1, -1};

    const std::string json = save::writeSidecarJson(withTransmog);
    CHECK(json.find("\"transmog\"") != std::string::npos);

    static save::SaveSidecar parsed;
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
    static save::SaveSidecar clamped;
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
    testUnlocksJsonAndFileRoundTrip();
    testSaveSidecarTransmogRoundTrip();
    return test::finish("transmog");
}
