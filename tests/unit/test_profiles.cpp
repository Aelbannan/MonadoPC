// Profiles (src/monado/profiles/profiles.cpp): the import of older saves, the list, copies, and the change of the directory
// that the game's save files are in (src/monado/fs/nand.cpp).

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include "monado/fs/host_path.hpp"
#include "monado/fs/save_root.hpp"
#include "monado/profiles.hpp"
#include "monado/save/enhanced_save.hpp"
#include "monado/save/save_serializer.hpp"

#include "test_support.hpp"

#include <revolution/NAND.h>

#include <chrono>
#include <fstream>
#include <iterator>

namespace stdfs = std::filesystem;
namespace profiles = monado::profiles;
using profiles::Mode;

namespace {

const char* const kData = "title/00010000/53583445/data";

void write(const stdfs::path& path, const std::string& text) {
    stdfs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string read(const stdfs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// What the game's memory looked like before there were profiles. `ages`: hours since each slot was saved.
struct OldSaves {
    test::TempDir directory;
    stdfs::path data = directory.path() / kData;

    void add(int slot, const std::string& text, int age, const std::string& sidecar = "") {
        const stdfs::path path = data / ("monado0" + std::to_string(slot));
        write(path, text);
        stdfs::last_write_time(path, stdfs::file_time_type::clock::now() - std::chrono::hours(age));
        if (!sidecar.empty()) {
            write(path.string() + ".mpc.json", sidecar);
        }
        write(data / "banner.bin", "banner");
    }
    stdfs::path slot(const std::string& id, int number) const {
        return profiles::getDirectory(id) / kData / ("monado0" + std::to_string(number));
    }
};

// The save of the console that is in an Enhanced one, up to the length that it had
std::string readImage(const stdfs::path& slot, size_t length, monado::save::SaveExtras* extras = nullptr) {
    const std::string file = read(slot);
    std::string image(monado::save::enhanced::kImageSize, '\0');
    const auto status = monado::save::enhanced::decode(reinterpret_cast<const u8*>(file.data()), file.size(),
                                                       reinterpret_cast<u8*>(image.data()), extras);
    return status == monado::save::enhanced::Status::Ok ? image.substr(0, length) : "";
}

const char* const kPlainSidecar = "{\"formatVersion\":1,\"region\":\"US\"}";
const char* const kEnhancedSidecar = "{\"formatVersion\":1,\"region\":\"US\",\"expertMode\":{\"1\":[500,0]}}";

void testNoSaves() {
    test::TempDir directory;
    profiles::open(directory.path());
    CHECK(profiles::getAll().empty());
    CHECK(!profiles::getCurrent());
    CHECK(!profiles::hasImportFailed());
    CHECK(!stdfs::exists(directory.path() / "profiles")); // older saves can still be put there

    // The game has started before, but nobody has saved
    OldSaves unused;
    unused.add(1, "DMMY", 0);
    profiles::open(unused.directory.path());
    CHECK(profiles::getAll().empty());

    const auto made = profiles::create(Mode::Enhanced);
    CHECK(made && made->name == "Enhanced" && made->mode == Mode::Enhanced);
    CHECK(!profiles::getCurrent()); // only select() does that
    CHECK(made && profiles::select(made->id));
    CHECK(!profiles::select("profile-9"));
    profiles::open(unused.directory.path());
    CHECK(profiles::getCurrent() && profiles::getCurrent()->id == made->id);
}

void testImport() {
    OldSaves saves;
    saves.add(1, "USRD first", 5, kPlainSidecar);
    saves.add(2, "USRD second", 1, kEnhancedSidecar);
    saves.add(3, "DMMY", 0);
    write(saves.directory.path() / "transmog_unlocks.json",
          "{\"formatVersion\":1,\"equip\":[10,25],\"weapons\":[3]}");
    profiles::open(saves.directory.path());

    const auto all = profiles::getAll();
    CHECK(all.size() == 2);
    if (all.size() != 2) return;
    CHECK(all[0].mode == Mode::Vanilla && all[0].name == "Vanilla");
    CHECK(all[1].mode == Mode::Enhanced && all[1].name == "Enhanced");
    CHECK(profiles::isEnhanced());
    CHECK(profiles::getCurrent()->id == all[1].id); // the newest save, and not the unused slot, which is newer

    CHECK(read(saves.slot(all[0].id, 1)) == "USRD first");
    CHECK(!stdfs::exists(saves.slot(all[0].id, 1).string() + ".mpc.json"));
    static monado::save::SaveExtras extras; // all that was in files of its own is in the save
    CHECK(readImage(saves.slot(all[1].id, 2), 11, &extras) == "USRD second");
    CHECK(extras.expertMode[1].reserve == 500);
    // What a short file lacks must not become zeros, whose CRC is right
    CHECK(readImage(saves.slot(all[1].id, 2), monado::save::enhanced::kImageSize).substr(11, 100) == std::string(100, '\xFF'));
    CHECK(extras.unlockedEquip.size() == 2 && extras.unlockedWeapons.size() == 1);
    CHECK(readImage(saves.slot(all[1].id, 1), 4, &extras) == "DMMY" && extras.unlockedEquip.empty());
    CHECK(profiles::countSaves(all[0].id) == 1);
    CHECK(profiles::countSaves(all[1].id) == 1);
    write(saves.slot(all[0].id, 1).string() + ".mpc.json", kEnhancedSidecar); // whatever it is from, not from this save
    const auto copy = profiles::copyToEnhanced(all[0].id); // the Vanilla one has kept the unlocks for this
    CHECK(copy && readImage(saves.slot(copy->id, 1), 10, &extras) == "USRD first" && extras.unlockedEquip.size() == 2);
    CHECK(extras.expertMode[1].reserve == 0);
    for (const auto& profile : all) {
        // Without these the game would make all three slots anew
        CHECK_NOTE(read(profiles::getDirectory(profile.id) / kData / "banner.bin") == "banner", profile.id);
        for (int slot = 1; slot <= 3; slot++) {
            CHECK_NOTE(stdfs::exists(saves.slot(profile.id, slot)), profile.id + "/" + std::to_string(slot));
        }
    }
    const std::string unused = read(saves.slot(all[0].id, 2));
    CHECK(unused.size() == 0x28000 && unused.compare(0, 4, "DMMY") == 0);
    CHECK(monado::save::verifySaveChecksumsBE(reinterpret_cast<const u8*>(unused.data()), unused.size()));

    // The originals are the backup
    CHECK(read(saves.data / "monado01") == "USRD first");
    CHECK(read(saves.data / "monado02") == "USRD second");

    // Only once, also if somebody saves with an older version of the game again
    saves.add(1, "USRD later", 0);
    profiles::open(saves.directory.path());
    CHECK(profiles::getAll().size() == 3); // with the copy
    CHECK(read(saves.slot(all[0].id, 1)) == "USRD first");
}

void testNewestSaveIsVanilla() {
    OldSaves saves;
    saves.add(1, "USRD", 1);
    saves.add(2, "USRD", 5, kEnhancedSidecar);
    profiles::open(saves.directory.path());
    CHECK(profiles::getCurrent() && profiles::getCurrent()->mode == Mode::Vanilla);
}

void testFailedImport() {
    OldSaves saves;
    saves.add(1, "USRD first", 1);
    // In the place of the directory that the import works in, and with something in it that cannot be deleted
    write(saves.directory.path() / "profiles.new" / "locked" / "file", "");
    std::error_code error;
    stdfs::permissions(saves.directory.path() / "profiles.new" / "locked", stdfs::perms::none, error);
    if (stdfs::exists(saves.directory.path() / "profiles.new" / "locked" / "file", error)) {
        return; // the user may do everything, as on some build servers and on Windows
    }
    profiles::open(saves.directory.path());
    CHECK(profiles::hasImportFailed());
    CHECK(profiles::getAll().empty());
    CHECK(!profiles::create(Mode::Vanilla)); // the older saves would never be copied after that
    CHECK(read(saves.data / "monado01") == "USRD first");

    stdfs::permissions(saves.directory.path() / "profiles.new" / "locked", stdfs::perms::owner_all, error);
    profiles::open(saves.directory.path());
    CHECK(!profiles::hasImportFailed());
    CHECK(profiles::getAll().size() == 1);
}

void testUnreadableSave() {
    OldSaves saves;
    saves.add(1, "USRD first", 1);
    saves.add(2, "USRD second", 1);
    std::error_code error;
    stdfs::permissions(saves.data / "monado02", stdfs::perms::none, error);
    if (std::ifstream(saves.data / "monado02").good()) {
        return; // the user may read everything
    }
    profiles::open(saves.directory.path()); // not without the second one
    CHECK(profiles::hasImportFailed() && profiles::getAll().empty());
    stdfs::permissions(saves.data / "monado02", stdfs::perms::owner_all, error);
    profiles::open(saves.directory.path());
    CHECK(profiles::getAll().size() == 1 && profiles::countSaves("profile-1") == 2);

    stdfs::permissions(saves.slot("profile-1", 1), stdfs::perms::none, error);
    CHECK(!profiles::copyToEnhanced("profile-1"));
    CHECK(profiles::getAll().size() == 1);
}

void testCopy() {
    OldSaves saves;
    saves.add(1, "USRD first", 1);
    profiles::open(saves.directory.path());
    const auto vanilla = profiles::getCurrent();
    CHECK(vanilla.has_value());
    if (!vanilla) return;
    const auto copy = profiles::copyToEnhanced(vanilla->id);
    // Somebody puts a file of an Enhanced profile into a Vanilla one: it is copied, not wrapped a second time
    const std::string enhancedFile = copy ? read(saves.slot(copy->id, 1)) : "";
    CHECK(copy && copy->mode == Mode::Enhanced && copy->name == "Enhanced" && copy->id != vanilla->id);
    if (!copy) return;
    CHECK(readImage(saves.slot(copy->id, 1), 10) == "USRD first");
    CHECK(profiles::getCurrent()->id == vanilla->id && !profiles::isEnhanced());
    write(saves.slot(copy->id, 1), "USRD changed");
    CHECK(read(saves.slot(vanilla->id, 1)) == "USRD first");

    CHECK(!profiles::copyToEnhanced(copy->id)); // one way, and only once
    CHECK(!profiles::copyToEnhanced("profile-9"));
    CHECK(profiles::copyToEnhanced(vanilla->id)->name == "Enhanced 2");
    write(saves.slot(vanilla->id, 1), enhancedFile);
    const auto another = profiles::copyToEnhanced(vanilla->id);
    CHECK(another && read(saves.slot(another->id, 1)) == enhancedFile && readImage(saves.slot(another->id, 1), 10) == "USRD first");
    const std::string longest = std::string(21, 'a') + "\xC3\xA9" + "b";
    CHECK(profiles::rename(vanilla->id, longest));
    CHECK(profiles::copyToEnhanced(vanilla->id)->name == std::string(21, 'a') + " 2");
}

void testRename() {
    test::TempDir directory;
    profiles::open(directory.path());
    const std::string id = profiles::create(Mode::Vanilla)->id;
    const auto getName = [] { return profiles::getAll().at(0).name; };
    CHECK(profiles::rename(id, "  My = game\n; mode = enhanced "));
    CHECK(getName() == "My = game; mode = enhanc"); // the length has a limit
    profiles::open(directory.path());
    CHECK(getName() == "My = game; mode = enhanc" && profiles::getAll().at(0).mode == Mode::Vanilla);
    CHECK(!profiles::rename(id, " \n "));
    CHECK(profiles::rename(id, std::string(23, 'a') + "\xC3\xA9")); // no half character at the end
    CHECK(getName() == std::string(23, 'a'));
}

void testUnreadableProfiles() {
    test::TempDir directory;
    const stdfs::path root = directory.path() / "profiles";
    write(root / "profile-1" / "profile.ini", "format = 2\nname = Newer\nmode = vanilla\n");
    write(root / "profile-2" / "profile.ini", "format = 1\nname = Other\nmode = hard\n");
    write(root / "profile-3" / "profile.ini", "format = 1\r\nname = Fine\r\nmode = enhanced\r\n");
    write(root / "profile-10" / "profile.ini", "format = 1\nname = " + std::string(64, 'a') + "\nmode = vanilla\n");
    write(root / ".profile-11" / "profile.ini", "format = 1\nmode = vanilla\n");
    write(root / "last_used", "profile-1\n");
    profiles::open(directory.path());
    const auto all = profiles::getAll();
    CHECK(all.size() == 2 && all[0].name == "Fine" && all[0].mode == Mode::Enhanced && all[1].id == "profile-10");
    CHECK(all[1].name == std::string(profiles::kMaxNameLength, 'a')); // the pages have no room for more
    CHECK(!profiles::getCurrent()); // the player has to choose
    CHECK(profiles::create(Mode::Vanilla)->id == "profile-11");
    CHECK(read(root / "profile-1" / "profile.ini").find("Newer") != std::string::npos);
}

void testOptions() {
    test::TempDir directory;
    profiles::open(directory.path());
    const std::string enhanced = profiles::create(Mode::Enhanced)->id, vanilla = profiles::create(Mode::Vanilla)->id;
    CHECK(profiles::select(enhanced));
    CHECK(!profiles::getOptions().keepsRewards); // EXP counts at once unless the player wants something else
    profiles::Options options;
    options.keepsRewards = true;
    CHECK(profiles::setOptions(enhanced, options) && profiles::getOptions().keepsRewards);
    CHECK(profiles::rename(enhanced, "Mine") && profiles::getOptions().keepsRewards);
    CHECK(!profiles::setOptions("profile-9", options));
    CHECK(profiles::select(vanilla) && !profiles::getOptions().keepsRewards);
    CHECK(!profiles::setOptions(vanilla, options) && !profiles::getOptions().keepsRewards); // no part of that mode
    CHECK(!profiles::getCurrent()->options.keepsRewards);
    CHECK(profiles::select(enhanced));
    profiles::open(directory.path());
    CHECK(profiles::getOptions().keepsRewards && profiles::getCurrent()->name == "Mine");
    CHECK(!profiles::getOptions().hasBossLevelCap);
    options.hasBossLevelCap = true;
    CHECK(profiles::setOptions(enhanced, options));
    profiles::open(directory.path());
    CHECK(profiles::getOptions().hasBossLevelCap && profiles::getOptions().keepsRewards);
    options.keepsRewards = false;
    CHECK(profiles::setOptions(enhanced, options) && !profiles::getOptions().keepsRewards);
}

void ignore(s32, NANDCommandBlock*) {}

void testSwitch() {
    test::TempDir first, second, unused;
    monado::SaveRoot::set(unused.path());
    CHECK(monado::fs::switchSaveRoot(first.path()));
    CHECK(stdfs::is_empty(unused.path())); // nothing is made in a directory that is not used
    CHECK(monado::fs::switchSaveRoot(first.path()));
    NANDCommandBlock block = {};
    NANDFileInfo info = {};
    CHECK(NANDCreateAsync("monado01", NAND_PERM_RUSR | NAND_PERM_WUSR, 0, &ignore, &block) == NAND_RESULT_OK);
    CHECK(stdfs::exists(first.path() / kData / "monado01"));
    CHECK(NANDOpen("monado01", &info, NAND_ACCESS_RW) == NAND_RESULT_OK);
    CHECK(!monado::fs::switchSaveRoot(second.path())); // it would go on in the old directory
    CHECK(monado::SaveRoot::get() == first.path());
    CHECK(NANDClose(&info) == NAND_RESULT_OK);
    CHECK(monado::fs::switchSaveRoot(second.path()));
    CHECK(monado::SaveRoot::get() == second.path());
    CHECK(NANDOpen("monado01", &info, NAND_ACCESS_READ) == NAND_RESULT_NOEXISTS);
}

void testRemove() {
    test::TempDir directory;
    profiles::open(directory.path());
    const auto first = profiles::create(Mode::Vanilla);
    CHECK(first.has_value());
    if (!first) return;
    // Cannot delete nonexistent or last remaining profile (even with none selected)
    CHECK(!profiles::remove("profile-99"));
    CHECK(!profiles::remove(first->id));
    CHECK(profiles::getAll().size() == 1);

    const auto second = profiles::create(Mode::Enhanced);
    CHECK(second.has_value());
    if (!second) return;
    CHECK(profiles::select(first->id));

    // Cannot delete the currently active profile
    CHECK(!profiles::remove(first->id));
    CHECK(profiles::getAll().size() == 2);
    CHECK(stdfs::exists(profiles::getDirectory(first->id)));

    // Can delete an inactive profile when another remains
    write(profiles::getDirectory(second->id) / kData / "monado01", "USRD");
    CHECK(profiles::remove(second->id));
    CHECK(!stdfs::exists(profiles::getDirectory(second->id)));
    CHECK(!stdfs::exists(directory.path() / "profiles" / (".deleting-" + second->id)));
    CHECK(profiles::getAll().size() == 1 && profiles::getAll()[0].id == first->id);
    CHECK(profiles::getCurrent() && profiles::getCurrent()->id == first->id);

    // A leftover .deleting-* directory (from an interrupted remove_all) is ignored on reload
    write(directory.path() / "profiles" / ".deleting-profile-99" / "profile.ini",
          "format = 1\nname = Interrupted\nmode = vanilla\n");

    // Persists across reload, and still cannot delete the last remaining profile
    profiles::open(directory.path());
    CHECK(profiles::getAll().size() == 1 && profiles::getAll()[0].id == first->id);
    CHECK(!profiles::remove(first->id));

    // Switching active profile allows deleting the previously active one
    const auto third = profiles::create(Mode::Enhanced);
    CHECK(third.has_value());
    if (!third) return;
    CHECK(profiles::select(third->id));
    CHECK(profiles::remove(first->id));
    CHECK(!stdfs::exists(profiles::getDirectory(first->id)));
    CHECK(profiles::getAll().size() == 1 && profiles::getAll()[0].id == third->id);
    CHECK(!profiles::remove(third->id));
}

} // namespace

int main() {
    testNoSaves();
    testImport();
    testNewestSaveIsVanilla();
    testFailedImport();
    testUnreadableSave();
    testCopy();
    testRename();
    testUnreadableProfiles();
    testOptions();
    testSwitch();
    testRemove();
    return test::finish("profiles");
}
