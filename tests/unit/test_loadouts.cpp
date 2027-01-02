#include <types.h>

#include "kyoshin/LoadoutConfirm.hpp"
#include "monado/config.hpp"
#include "monado/loadouts.hpp"
#include "monado/save/save_sidecar.hpp"
#include "test_support.hpp"

#include <cstring>
#include <string>
#include <thread>

namespace {

namespace loadouts = monado::loadouts;
namespace save = monado::save;

loadouts::GearLoadout makeSampleGear() {
    loadouts::GearLoadout g;
    g.used = true;
    // Head piece with 1 gem
    g.slots[0].slotIndex = 12;
    g.slots[0].itemBits = 0x12345678u;
    g.slots[0].slotCount = 1;
    g.slots[0].attrBits = 0x01;
    g.slots[0].gems[0] = {44, 0xABCDEF01u, 0x22334455u, 0x00A1u};
    // Body piece unequipped (slotIndex = -1)
    g.slots[1].slotIndex = -1;
    // Weapon with fixed gem + 2 open gems
    g.slots[5].slotIndex = 3;
    g.slots[5].itemBits = 0x99887766u;
    g.slots[5].slotCount = 3;
    g.slots[5].attrBits = 0x02;
    g.slots[5].fixedGemBits = 0x11223344u;
    g.slots[5].fixedGemSlot = 0x8012u;
    g.slots[5].gems[1] = {7, 0x55443322u, 0x66778899u, 0x0033u};
    g.slots[5].gems[2] = {19, 0x11112222u, 0x33334444u, 0x0044u};
    return g;
}

loadouts::SkillLoadout makeSampleSkills() {
    loadouts::SkillLoadout s;
    s.used = true;
    s.activeBranch = 3;
    s.linkedRows[0][0] = 12;
    s.linkedRows[0][4] = 99;
    s.linkedRows[5][2] = 145;
    return s;
}

loadouts::ArtsLoadout makeSampleArts() {
    loadouts::ArtsLoadout a;
    a.used = true;
    a.palettes[0][0] = {1, 2, 3, 4, 5, 6, 7, 8};
    a.palettes[0][1] = {9, 10, 0, 0, 0, 0, 0, 0};
    a.palettes[1][0] = {11, 12, 13, 0, 0, 0, 0, 0};
    return a;
}

bool hasAnyActiveLoadout() {
    static loadouts::ActiveState state;
    loadouts::copyActiveState(state);
    return loadouts::hasAnyLoadout(state);
}

void testStateStorageAndBounds() {
    loadouts::resetActiveState();
    CHECK(!hasAnyActiveLoadout());

    const auto g = makeSampleGear();
    const auto s = makeSampleSkills();
    const auto a = makeSampleArts();

    loadouts::setGearLoadout(1, 0, g);
    loadouts::setSkillLoadout(1, 2, s);
    loadouts::setArtsLoadout(1, 7, a); // slot 7 (8th slot)
    loadouts::cycleSlotPresetName(1, loadouts::Category::Gear, 0, 2);
    CHECK(loadouts::getSlotPresetName(1, loadouts::Category::Gear, 0) == 2);
    CHECK(loadouts::formatSlotTitle(1, loadouts::Category::Gear, 0) == "DPS");
    CHECK(loadouts::formatSlotTitle(1, loadouts::Category::Gear, 1) == "Loadout 2");
    // Overwriting a slot with a fresh capture preserves its chosen preset name.
    loadouts::setGearLoadout(1, 0, g);
    CHECK(loadouts::getSlotPresetName(1, loadouts::Category::Gear, 0) == 2);

    loadouts::CharacterLoadout ch;
    ch.used = true;
    ch.presetName = 4;
    ch.gear = g;
    ch.skills = s;
    ch.arts = a;
    loadouts::setCharacterLoadout(4, 3, ch);

    CHECK(hasAnyActiveLoadout());
    CHECK(loadouts::isSlotUsed(1, loadouts::Category::Gear, 0));
    CHECK(!loadouts::isSlotUsed(1, loadouts::Category::Gear, 1));
    CHECK(loadouts::getGearLoadout(1, 0).slots == g.slots);
    CHECK(loadouts::getSkillLoadout(1, 2) == s);
    CHECK(loadouts::getArtsLoadout(1, 7) == a);
    CHECK(loadouts::getCharacterLoadout(4, 3) == ch);

    // Out-of-bounds character IDs and slots are safely ignored.
    loadouts::setGearLoadout(99, 0, g);
    loadouts::setGearLoadout(1, -1, g);
    loadouts::setGearLoadout(1, loadouts::kSlotCount, g);
    CHECK(!loadouts::isSlotUsed(99, loadouts::Category::Gear, 0));
    CHECK(!loadouts::isSlotUsed(1, loadouts::Category::Gear, -1));
    CHECK(!loadouts::isSlotUsed(1, loadouts::Category::Gear, loadouts::kSlotCount));

    // Clear individual slot.
    loadouts::clearSlot(1, loadouts::Category::Gear, 0);
    CHECK(!loadouts::isSlotUsed(1, loadouts::Category::Gear, 0));
    CHECK(loadouts::isSlotUsed(1, loadouts::Category::Skills, 2));

    // Full reset wipes everything (as used on New Game / NG+).
    loadouts::resetActiveState();
    CHECK(!hasAnyActiveLoadout());
}

void testJsonAndSidecarRoundTrip() {
    loadouts::resetActiveState();
    const auto g = makeSampleGear();
    const auto s = makeSampleSkills();
    const auto a = makeSampleArts();
    loadouts::CharacterLoadout ch;
    ch.used = true;
    ch.gear = g;
    ch.skills = s;
    ch.arts = a;
    ch.gambitSlot = 3;

    loadouts::setGearLoadout(1, 0, g);
    loadouts::setSkillLoadout(1, 1, s);
    loadouts::setArtsLoadout(2, 4, a);
    loadouts::setCharacterLoadout(7, 6, ch);

    static save::SaveExtras out; // static: too large for the stack on Windows
    out.hasTransmog = true;
    out.transmog[1][0] = 42;
    out.hasLoadouts = true;
    loadouts::copyActiveState(out.loadouts);

    const std::string json = "{\"formatVersion\":1,\"transmog\":" + save::writeTransmogJson(out.transmog) +
                             ",\"loadouts\":" + loadouts::writeLoadoutsJson(out.loadouts) + "}";
    static save::SaveExtras parsed;
    CHECK(save::parseSidecarJson(json, parsed));
    CHECK(parsed.hasTransmog);
    CHECK(parsed.transmog[1][0] == 42);
    CHECK(parsed.hasLoadouts);
    CHECK(parsed.loadouts == out.loadouts);

    // Corrupt loadouts JSON is rejected without clobbering output.
    static loadouts::ActiveState untouched = out.loadouts;
    CHECK(!loadouts::parseLoadoutsJson("{bad json", untouched));
    CHECK(untouched == out.loadouts);

    // Unknown fields inside loadouts object are skipped gracefully.
    static loadouts::ActiveState withExtra;
    CHECK(loadouts::parseLoadoutsJson("{\"1\":{\"futureField\":[1,2,3],\"skills\":{\"0\":{\"b\":2,\"l\":[[5,0,0,0,0]]}}}}",
                                      withExtra));
    CHECK(withExtra[1].skills[0].used);
    CHECK(withExtra[1].skills[0].activeBranch == 2);
    CHECK(withExtra[1].skills[0].linkedRows[0][0] == 5);

    // An unreadable "loadouts" member inside SaveExtras must NOT discard transmog in the same file.
    static save::SaveExtras partial;
    CHECK(save::parseSidecarJson(
        "{\"formatVersion\":1,\"region\":\"US\",\"transmog\":{\"1\":[42,-1,-1,-1,-1,-1]},\"loadouts\":{\"1\":{\"gear\":{\"0\":[\"bad\"]}}}}",
        partial));
    CHECK(partial.hasTransmog);
    CHECK(partial.transmog[1][0] == 42);
    CHECK(!partial.hasLoadouts);

    // A second member that cannot be read leaves nothing of the first one.
    static save::SaveExtras twice;
    CHECK(save::parseSidecarJson("{\"formatVersion\":1,\"loadouts\":{\"1\":{\"skills\":{\"0\":{\"b\":2,\"l\":[[5,0,0,0,0]]}}}},"
                                 "\"loadouts\":{\"1\":{\"gear\":{\"0\":[\"bad\"]}}}}",
                                 twice));
    CHECK(!twice.hasLoadouts);
    CHECK(!loadouts::hasAnyLoadout(twice.loadouts));
}

void testGambitSlotLabels() {
    CHECK(loadouts::formatGambitSlotLabel(0) == "Default");
    CHECK(loadouts::formatGambitSlotLabel(1) == "Loadout 1");
    CHECK(loadouts::formatGambitSlotLabel(8) == "Loadout 8");
    CHECK(loadouts::formatGambitSlotLabel(-1) == "Unchanged");
    CHECK(loadouts::formatGambitSlotLabel(9) == "Unchanged");
}

void testConfirmationFlow() {
    namespace confirm = kyoshin::loadout_confirm;
    confirm::State state;

    // Empty slot: Save commits immediately with no popup, Clear rejects, Cancel closes, Confirm applies.
    CHECK(confirm::handleInput(state, confirm::Input::Save, false) == confirm::Effect::SaveSlot);
    CHECK(!state.isPopupActive());
    CHECK(confirm::handleInput(state, confirm::Input::Clear, false) == confirm::Effect::RejectedEmpty);
    CHECK(!state.isPopupActive());
    CHECK(confirm::handleInput(state, confirm::Input::Cancel, false) == confirm::Effect::CloseWindow);
    CHECK(confirm::handleInput(state, confirm::Input::Confirm, false) == confirm::Effect::ApplySlot);

    // Occupied slot: Save opens the overwrite popup with No selected by default.
    CHECK(confirm::handleInput(state, confirm::Input::Save, true) == confirm::Effect::OpenOverwritePopup);
    CHECK(state.phase == confirm::Phase::Opening);
    CHECK(state.pending == confirm::Pending::Overwrite);
    CHECK(state.choice == confirm::kChoiceNo);
    CHECK(std::strlen(confirm::questionText(state.pending)) > 0);

    // Inputs while the popup is opening are ignored.
    CHECK(confirm::handleInput(state, confirm::Input::Confirm, true) == confirm::Effect::None);
    CHECK(confirm::handleInput(state, confirm::Input::Save, true) == confirm::Effect::None);
    state.onOpened();
    CHECK(state.phase == confirm::Phase::Open);

    // Double-pressing Save or pressing Clear while the popup is open must NOT commit.
    CHECK(confirm::handleInput(state, confirm::Input::Save, true) == confirm::Effect::None);
    CHECK(confirm::handleInput(state, confirm::Input::Clear, true) == confirm::Effect::None);
    CHECK(state.phase == confirm::Phase::Open);

    // Confirming immediately on default selection (No) cancels without overwriting.
    CHECK(confirm::handleInput(state, confirm::Input::Confirm, true) == confirm::Effect::ClosePopupCancelled);
    CHECK(state.phase == confirm::Phase::Closing);
    CHECK(confirm::handleInput(state, confirm::Input::Confirm, true) == confirm::Effect::None);
    CHECK(state.onClosed() == confirm::Effect::None);
    CHECK(!state.isPopupActive());

    // Moving to Yes and confirming commits the overwrite once the popup finishes closing.
    CHECK(confirm::handleInput(state, confirm::Input::Save, true) == confirm::Effect::OpenOverwritePopup);
    state.onOpened();
    CHECK(confirm::handleInput(state, confirm::Input::Up, true) == confirm::Effect::MovePopupCursor);
    CHECK(state.choice == confirm::kChoiceYes);
    CHECK(confirm::handleInput(state, confirm::Input::Confirm, true) == confirm::Effect::ClosePopupAccepted);
    CHECK(state.phase == confirm::Phase::Closing);
    CHECK(state.onClosed() == confirm::Effect::SaveSlot);
    CHECK(!state.isPopupActive());

    // Pressing Cancel (B) even while Yes is highlighted dismisses without overwriting.
    CHECK(confirm::handleInput(state, confirm::Input::Save, true) == confirm::Effect::OpenOverwritePopup);
    state.onOpened();
    CHECK(confirm::handleInput(state, confirm::Input::Down, true) == confirm::Effect::MovePopupCursor);
    CHECK(state.choice == confirm::kChoiceYes);
    CHECK(confirm::handleInput(state, confirm::Input::Cancel, true) == confirm::Effect::ClosePopupCancelled);
    CHECK(state.onClosed() == confirm::Effect::None);
    CHECK(!state.isPopupActive());

    // Occupied slot: Clear opens the clear popup with No selected by default.
    CHECK(confirm::handleInput(state, confirm::Input::Clear, true) == confirm::Effect::OpenClearPopup);
    CHECK(state.pending == confirm::Pending::Clear);
    CHECK(state.choice == confirm::kChoiceNo);
    CHECK(std::strlen(confirm::questionText(state.pending)) > 0);
    state.onOpened();

    // Pressing Clear again does NOT commit.
    CHECK(confirm::handleInput(state, confirm::Input::Clear, true) == confirm::Effect::None);
    CHECK(state.phase == confirm::Phase::Open);

    // Moving to Yes and confirming commits the clear once the popup closes.
    CHECK(confirm::handleInput(state, confirm::Input::Up, true) == confirm::Effect::MovePopupCursor);
    CHECK(state.choice == confirm::kChoiceYes);
    CHECK(confirm::handleInput(state, confirm::Input::Confirm, true) == confirm::Effect::ClosePopupAccepted);
    CHECK(state.onClosed() == confirm::Effect::ClearSlot);
    CHECK(!state.isPopupActive());
}

} // namespace

int main() {
    testStateStorageAndBounds();
    testGambitSlotLabels();
    testConfirmationFlow();
    // In a thread, whose stack is small on macOS too: reading and writing must not put a whole state on it
    std::thread(testJsonAndSidecarRoundTrip).join();
    return test::finish("test_loadouts");
}
