// See profiles.hpp.

#include "monado/profiles.hpp"

#include "monado/fs/host_path.hpp"
#include "monado/save/enhanced_save.hpp"
#include "monado/transmog.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <system_error>
#include <utility>

namespace monado {
namespace profiles {
namespace {

namespace stdfs = std::filesystem;

constexpr int kFormat = 1;
constexpr const char* kDirectory = "profiles";
constexpr const char* kUnfinished = "profiles.new"; // what an import has made so far
constexpr const char* kUnlocks = "transmog_unlocks.json"; // of older versions, beside their saves
constexpr const char* kIdPrefix = "profile-";
constexpr const char* kSlots[] = {"monado01", "monado02", "monado03"};
constexpr const char* kSidecarSuffix = ".mpc.json";
constexpr size_t kSaveFileSize = save::enhanced::kImageSize; // of the console

std::mutex s_mutex;
stdfs::path s_saveDirectory;
std::vector<Profile> s_profiles;
std::string s_current;
// Of the current one
std::atomic<bool> s_isEnhanced{false};
std::atomic<bool> s_keepsRewards{false};
std::atomic<bool> s_hasBossLevelCap{false};
bool s_hasImportFailed = false;

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

std::optional<std::string> readFile(const stdfs::path& path, size_t most) {
    const FilePtr file = openHostFile(path, false);
    if (file == nullptr) {
        return {};
    }
    std::string data(most, '\0');
    data.resize(std::fread(data.data(), 1, data.size(), file.get()));
    if (std::ferror(file.get()) != 0) {
        return {};
    }
    return data;
}

// Empty if there is no such file. Throws if there is one that cannot be read, which must not pass for an unused save.
std::string readIfThere(const stdfs::path& path, size_t most) {
    if (!stdfs::exists(path)) {
        return "";
    }
    const std::optional<std::string> data = readFile(path, most);
    if (!data) {
        throw stdfs::filesystem_error("cannot read", path, std::make_error_code(std::errc::io_error));
    }
    return *data;
}

// Not every file system can keep the time, and it is only nice to have
void copyTime(const stdfs::path& from, const stdfs::path& to) {
    std::error_code error;
    const auto time = stdfs::last_write_time(from, error);
    if (!error) {
        stdfs::last_write_time(to, time, error);
    }
}

// Throws, like everything that builds a directory which is thrown away on a failure
void copyFile(const stdfs::path& from, const stdfs::path& to) {
    stdfs::create_directories(to.parent_path());
    stdfs::copy_file(from, to, stdfs::copy_options::overwrite_existing);
    copyTime(from, to);
}

// ---------------------------------------------------------------------------
// profile.ini
// ---------------------------------------------------------------------------

std::string writeDescription(const Profile& profile) {
    return "; A profile of Replica Monado. Its mode cannot be changed: the saves of the two modes are different.\n"
           "format = " + std::to_string(kFormat) + "\nname = " + profile.name +
           "\nmode = " +
           (profile.mode == Mode::Vanilla
                ? "vanilla\n"
                : std::string("enhanced\n; EXP of quests, landmarks and achievements: at_once (default) or reserve, for Expert "
                              "Mode in the System menu\nquest_exp = ") +
                      (profile.options.keepsRewards ? "reserve" : "at_once") +
                      "\n; The highest level that EXP leads to: off (default) or story_boss, that of the next boss of the story\n"
                      "level_cap = " + (profile.options.hasBossLevelCap ? "story_boss" : "off") + "\n");
}

std::string trim(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

// No longer than that many bytes, without half a character at the end.
std::string shorten(const std::string& text, size_t length) {
    if (text.size() <= length) {
        return text;
    }
    while (length > 0 && (static_cast<unsigned char>(text[length]) & 0xC0) == 0x80) {
        length--;
    }
    return trim(text.substr(0, length));
}

// Valid as a line of profile.ini and as UTF-8 text of the game.
std::string cleanName(const std::string& text) {
    std::string name;
    for (const char c : text) {
        if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F) {
            name += c;
        }
    }
    return shorten(trim(name), kMaxNameLength);
}

// Nothing if this version cannot tell what kind of profile it is. Its saves are then left alone.
std::optional<Profile> readDescription(const stdfs::path& directory) {
    const std::optional<std::string> text = readFile(directory / "profile.ini", 0x10000);
    if (!text) {
        return {};
    }
    Profile profile;
    profile.id = directory.filename().u8string();
    profile.name = profile.id;
    int format = 0;
    bool hasMode = false;
    for (size_t begin = 0; begin < text->size();) {
        const size_t end = std::min(text->find('\n', begin), text->size());
        const std::string line = text->substr(begin, end - begin);
        begin = end + 1;
        const size_t equals = line.find('=');
        if (equals == std::string::npos || trim(line)[0] == ';') {
            continue;
        }
        const std::string key = trim(line.substr(0, equals)), value = trim(line.substr(equals + 1));
        if (key == "format") {
            std::from_chars(value.data(), value.data() + value.size(), format);
        } else if (key == "name" && !cleanName(value).empty()) {
            profile.name = cleanName(value); // the player can have changed the file
        } else if (key == "mode" && (value == "vanilla" || value == "enhanced")) {
            profile.mode = value == "enhanced" ? Mode::Enhanced : Mode::Vanilla;
            hasMode = true;
        } else if (key == "quest_exp") {
            profile.options.keepsRewards = value == "reserve";
        } else if (key == "level_cap") {
            profile.options.hasBossLevelCap = value == "story_boss";
        }
    }
    if (format != kFormat || !hasMode) {
        return {};
    }
    if (profile.mode == Mode::Vanilla) {
        profile.options = {};
    }
    return profile;
}

// ---------------------------------------------------------------------------
// Saves
// ---------------------------------------------------------------------------

// The game makes all slots anew if one of the files is missing or has nothing in it. This is what it writes for an empty
// one: a header, and a first block whose data, and so also the CRC of it, is zero.
std::string makeUnusedSlot() {
    constexpr uint32_t kHeader[] = {0x444D4D59 /* DMMY */, 0x248F0, 0x10, 0x70002, 0x444D4D59, 0xA010, 0x10, 0};
    std::string file(kSaveFileSize, '\0');
    for (size_t i = 0; i < std::size(kHeader); i++) {
        for (int byte = 0; byte < 4; byte++) {
            file[i * 4 + byte] = static_cast<char>(kHeader[i] >> (24 - byte * 8));
        }
    }
    return file;
}

// The directories that hold the save files: one for each region of the game. Throws.
std::vector<stdfs::path> findDataDirectories(const stdfs::path& root) {
    std::vector<stdfs::path> found;
    if (!stdfs::exists(root / "title" / "00010000")) {
        return found;
    }
    for (const stdfs::directory_entry& region : stdfs::directory_iterator(root / "title" / "00010000")) {
        if (stdfs::is_directory(region.path() / "data")) {
            found.push_back(region.path() / "data");
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

const u8* getBytes(const std::string& data) { return reinterpret_cast<const u8*>(data.data()); }

// In the format of either mode. Also if it is damaged: that is for the game to say. Throws if it cannot be read.
bool isUsed(const stdfs::path& slot) {
    std::string magic = readIfThere(slot, 4);
    if (save::enhanced::isEnhancedFile(getBytes(magic), magic.size())) {
        const std::string file = readIfThere(slot, save::enhanced::kMaxFileSize);
        std::string image(kSaveFileSize, '\0');
        save::enhanced::decode(getBytes(file), file.size(), reinterpret_cast<u8*>(image.data()), nullptr);
        magic = image.substr(0, 4);
    }
    return !magic.empty() && magic != "DMMY";
}

stdfs::path getSidecar(const stdfs::path& slot) {
    stdfs::path path = slot;
    path += kSidecarSuffix;
    return path;
}

// Whether something of the features of an Enhanced profile is in the file beside the save. Throws if it cannot be read.
bool hasEnhancedData(const stdfs::path& slot) {
    const std::string sidecar = readIfThere(getSidecar(slot), 0x100000);
    return sidecar.find("\"transmog\":") != std::string::npos || sidecar.find("\"loadouts\":") != std::string::npos ||
           sidecar.find("\"expertMode\":") != std::string::npos;
}

// What older versions kept beside the save and for all of them together. Throws if it cannot be read, but a file with
// nonsense in it counts as missing, as it always did. A Vanilla profile has no sidecars (`hasSidecar`): one that lies there
// need not belong to the save.
std::unique_ptr<save::SaveExtras> readExtras(const stdfs::path& slot, const stdfs::path& root, bool hasSidecar) {
    auto extras = std::make_unique<save::SaveExtras>();
    if (hasSidecar) {
        readIfThere(getSidecar(slot), 1);
        if (stdfs::exists(getSidecar(slot)) && !save::loadSidecar(getSidecar(slot), *extras)) {
            std::fprintf(stderr, "[profiles] cannot understand '%s'\n", getSidecar(slot).u8string().c_str());
        }
    }
    const std::string unlocks = readIfThere(root / kUnlocks, 0x100000);
    if (!unlocks.empty() && !transmog::parseUnlocksJson(unlocks, extras->unlockedEquip, extras->unlockedWeapons)) {
        std::fprintf(stderr, "[profiles] cannot understand '%s'\n", kUnlocks);
    }
    return extras;
}

std::string encodeEnhanced(std::string image, const save::SaveExtras& extras, const std::string& id) {
    // As the game reads it: the end of a file that is too short is no zeros, whose CRC would be right
    image.resize(kSaveFileSize, '\xFF');
    return save::enhanced::encode(getBytes(image), extras, id);
}

// Copies the save files for which `isWanted` is true, which have the format of the console, into those of the profile, and
// makes the other slots unused ones. Throws.
template <typename Filter>
void copySaves(const stdfs::path& from, const stdfs::path& to, const Profile& profile, Filter isWanted) {
    const bool isEnhanced = profile.mode == Mode::Enhanced;
    const bool isImport = from == s_saveDirectory;
    for (const stdfs::path& data : findDataDirectories(from)) {
        const stdfs::path target = to / stdfs::relative(data, from);
        stdfs::create_directories(target);
        // Without it the game takes the slots for those of a broken memory, and deletes them
        if (stdfs::exists(data / "banner.bin")) {
            copyFile(data / "banner.bin", target / "banner.bin");
        }
        for (const char* name : kSlots) {
            const stdfs::path slot = data / name;
            const bool isCopied = isUsed(slot) && isWanted(slot);
            const std::string magic = isCopied ? readIfThere(slot, 4) : "";
            // One that already has the format of an Enhanced profile, though it is in a place for the other, stays as it is
            if (isCopied && (!isEnhanced || save::enhanced::isEnhancedFile(getBytes(magic), magic.size()))) {
                copyFile(slot, target / name);
                continue;
            }
            std::string file = isCopied ? readIfThere(slot, kSaveFileSize) : makeUnusedSlot();
            if (isEnhanced) {
                const auto extras = isCopied ? readExtras(slot, from, isImport) : std::make_unique<save::SaveExtras>();
                file = encodeEnhanced(std::move(file), *extras, profile.id);
            }
            if (file.empty() || !writeHostFile(target / name, file)) {
                throw stdfs::filesystem_error("cannot write", target / name, std::make_error_code(std::errc::io_error));
            }
            if (isCopied) {
                copyTime(slot, target / name);
            }
        }
    }
    if (!isEnhanced && stdfs::exists(from / kUnlocks)) {
        copyFile(from / kUnlocks, to / kUnlocks); // not for the game, but for a copy into an Enhanced profile
    }
}

// ---------------------------------------------------------------------------
// The list
// ---------------------------------------------------------------------------

int getNumber(const std::string& id) {
    const size_t length = std::strlen(kIdPrefix);
    int number = 0;
    if (id.compare(0, length, kIdPrefix) == 0) {
        std::from_chars(id.data() + length, id.data() + id.size(), number);
    }
    return number;
}

const Profile* find(const std::string& id) {
    const auto found = std::find_if(s_profiles.begin(), s_profiles.end(), [&](const Profile& p) { return p.id == id; });
    return found != s_profiles.end() ? &*found : nullptr;
}

void readAll() {
    s_profiles.clear();
    std::error_code error;
    for (stdfs::directory_iterator it(s_saveDirectory / kDirectory, error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().u8string()[0] == '.') {
            continue; // one that was not completed
        }
        if (std::optional<Profile> profile = readDescription(it->path())) {
            s_profiles.push_back(std::move(*profile));
        }
    }
    std::sort(s_profiles.begin(), s_profiles.end(), [](const Profile& a, const Profile& b) {
        return std::pair(getNumber(a.id), a.id) < std::pair(getNumber(b.id), b.id);
    });
}

// One that no directory has, also none of a profile that this version cannot read.
std::string makeId() {
    int number = 1;
    std::error_code error;
    for (stdfs::directory_iterator it(s_saveDirectory / kDirectory, error), end; !error && it != end; it.increment(error)) {
        number = std::max(number, getNumber(it->path().filename().u8string()) + 1);
    }
    return kIdPrefix + std::to_string(number);
}

std::string makeName(const std::string& wanted) {
    const auto isTaken = [](const std::string& name) {
        return std::any_of(s_profiles.begin(), s_profiles.end(), [&](const Profile& p) { return p.name == name; });
    };
    std::string name = wanted;
    for (int i = 2; isTaken(name); i++) {
        const std::string number = " " + std::to_string(i);
        name = shorten(wanted, kMaxNameLength - number.size()) + number;
    }
    return name;
}

// The directory only gets its name once `fill` has put everything into it.
template <typename Fill> std::optional<Profile> addProfile(Profile profile, Fill fill) {
    if (s_hasImportFailed) {
        return {};
    }
    const stdfs::path directory = s_saveDirectory / kDirectory;
    profile.id = makeId();
    const stdfs::path unfinished = directory / ("." + profile.id);
    std::error_code error;
    try {
        stdfs::remove_all(unfinished);
        stdfs::create_directories(unfinished);
        fill(unfinished, profile);
        if (writeHostFile(unfinished / "profile.ini", writeDescription(profile))) {
            stdfs::rename(unfinished, directory / profile.id);
            s_profiles.push_back(profile);
            return profile;
        }
    } catch (const std::exception& exception) {
        std::fprintf(stderr, "[profiles] %s\n", exception.what());
    }
    stdfs::remove_all(unfinished, error);
    return {};
}

// What any thread may ask for
void publishCurrent() {
    const Profile* profile = find(s_current);
    const bool isEnhanced = profile != nullptr && profile->mode == Mode::Enhanced;
    s_isEnhanced = isEnhanced;
    s_keepsRewards = isEnhanced && profile->options.keepsRewards;
    s_hasBossLevelCap = isEnhanced && profile->options.hasBossLevelCap;
}

// Writes the description of a profile, and takes it over if that worked.
bool replace(const Profile& changed) {
    const Profile* found = find(changed.id);
    if (found == nullptr ||
        !writeHostFile(s_saveDirectory / kDirectory / changed.id / "profile.ini", writeDescription(changed))) {
        return false;
    }
    s_profiles[static_cast<size_t>(found - s_profiles.data())] = changed;
    publishCurrent();
    return true;
}

bool setCurrent(const std::string& id) {
    if (find(id) == nullptr) {
        return false;
    }
    s_current = id;
    publishCurrent();
    if (!writeHostFile(s_saveDirectory / kDirectory / "last_used", id + "\n")) {
        std::fprintf(stderr, "[profiles] cannot remember the profile for the next start\n");
    }
    return true;
}

// ---------------------------------------------------------------------------
// Saves from before there were profiles
// ---------------------------------------------------------------------------

// False if something went wrong, and then nothing has changed. `only`: see open().
bool importSaves(std::optional<Mode> only) {
    struct Part {
        Mode mode;
        bool hasSaves = false;
        stdfs::file_time_type newest = stdfs::file_time_type::min();
    };
    std::array<Part, 2> parts = {{{Mode::Vanilla}, {Mode::Enhanced}}};
    const auto getPart = [&](const stdfs::path& slot) -> Part& {
        const bool isEnhanced = only ? *only == Mode::Enhanced : hasEnhancedData(slot);
        return parts[isEnhanced ? 1 : 0];
    };

    const stdfs::path unfinished = s_saveDirectory / kUnfinished;
    std::error_code error;
    try {
        for (const stdfs::path& data : findDataDirectories(s_saveDirectory)) {
            for (const char* name : kSlots) {
                if (isUsed(data / name)) {
                    Part& part = getPart(data / name);
                    part.hasSaves = true;
                    part.newest = std::max(part.newest, stdfs::last_write_time(data / name));
                }
            }
        }
        if (only) {
            parts[*only == Mode::Enhanced ? 1 : 0].hasSaves = true;
        }
        if (!parts[0].hasSaves && !parts[1].hasSaves) {
            return true;
        }

        stdfs::remove_all(unfinished);
        stdfs::create_directories(unfinished);
        int number = 1;
        std::string lastUsed;
        for (const Part& part : parts) {
            if (!part.hasSaves) {
                continue;
            }
            const std::string id = kIdPrefix + std::to_string(number++);
            const Profile profile = {id, getModeName(part.mode), part.mode};
            const stdfs::path directory = unfinished / id;
            stdfs::create_directories(directory);
            copySaves(s_saveDirectory, directory, profile, [&](const stdfs::path& slot) { return &getPart(slot) == &part; });
            if (!writeHostFile(directory / "profile.ini", writeDescription(profile))) {
                throw stdfs::filesystem_error("cannot write", directory, std::make_error_code(std::errc::io_error));
            }
            if (lastUsed.empty() || part.newest > parts[0].newest) {
                lastUsed = id;
            }
        }
        if (!writeHostFile(unfinished / "last_used", lastUsed + "\n")) {
            throw stdfs::filesystem_error("cannot write", unfinished, std::make_error_code(std::errc::io_error));
        }
        stdfs::rename(unfinished, s_saveDirectory / kDirectory);
        std::printf("[profiles] copied the saves of '%s' into profiles; the originals stay\n",
                    s_saveDirectory.u8string().c_str());
        return true;
    } catch (const std::exception& exception) {
        std::fprintf(stderr, "[profiles] cannot copy the saves into profiles: %s\n", exception.what());
    }
    stdfs::remove_all(unfinished, error);
    return false;
}

} // namespace

const char* getModeName(Mode mode) { return mode == Mode::Enhanced ? "Enhanced" : "Vanilla"; }

void open(const stdfs::path& saveDirectory, std::optional<Mode> only) {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_saveDirectory = saveDirectory;
    s_current.clear();
    std::error_code error;
    const bool isThere = stdfs::exists(saveDirectory / kDirectory, error);
    s_hasImportFailed = error || (!isThere && !importSaves(only));
    readAll();
    if (const std::optional<std::string> lastUsed = readFile(saveDirectory / kDirectory / "last_used", 0x100)) {
        const std::string id = trim(lastUsed->substr(0, lastUsed->find('\n')));
        if (find(id) != nullptr) {
            s_current = id;
        }
    }
    publishCurrent();
}

bool hasImportFailed() {
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_hasImportFailed;
}

std::vector<Profile> getAll() {
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_profiles;
}

std::optional<Profile> getCurrent() {
    std::lock_guard<std::mutex> lock(s_mutex);
    const Profile* profile = find(s_current);
    return profile != nullptr ? std::optional<Profile>(*profile) : std::nullopt;
}

bool isEnhanced() { return s_isEnhanced; }

Options getOptions() {
    Options options;
    options.keepsRewards = s_keepsRewards;
    options.hasBossLevelCap = s_hasBossLevelCap;
    return options;
}

stdfs::path getDirectory(const std::string& id) {
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_saveDirectory / kDirectory / id;
}

int countSaves(const std::string& id) {
    int count = 0;
    try {
        for (const stdfs::path& data : findDataDirectories(getDirectory(id))) {
            count += static_cast<int>(std::count_if(std::begin(kSlots), std::end(kSlots),
                                                    [&](const char* name) { return isUsed(data / name); }));
        }
    } catch (const std::exception& exception) {
        std::fprintf(stderr, "[profiles] %s\n", exception.what());
    }
    return count;
}

bool select(const std::string& id) {
    std::lock_guard<std::mutex> lock(s_mutex);
    return setCurrent(id);
}

std::optional<Profile> create(Mode mode) {
    std::lock_guard<std::mutex> lock(s_mutex);
    return addProfile({"", makeName(getModeName(mode)), mode}, [](const stdfs::path&, const Profile&) {});
}

std::optional<Profile> copyToEnhanced(const std::string& id) {
    std::lock_guard<std::mutex> lock(s_mutex);
    const Profile* source = find(id);
    if (source == nullptr || source->mode != Mode::Vanilla) {
        return {};
    }
    const std::string name = source->name == getModeName(Mode::Vanilla) ? getModeName(Mode::Enhanced) : source->name;
    const stdfs::path from = s_saveDirectory / kDirectory / id;
    return addProfile({"", makeName(name), Mode::Enhanced}, [&](const stdfs::path& to, const Profile& copy) {
        copySaves(from, to, copy, [](const stdfs::path&) { return true; });
    });
}

bool rename(const std::string& id, const std::string& name) {
    std::lock_guard<std::mutex> lock(s_mutex);
    const std::string cleaned = cleanName(name);
    const Profile* found = find(id);
    if (found == nullptr || cleaned.empty()) {
        return false;
    }
    Profile renamed = *found;
    renamed.name = cleaned;
    return replace(renamed);
}

bool setOptions(const std::string& id, const Options& options) {
    std::lock_guard<std::mutex> lock(s_mutex);
    const Profile* found = find(id);
    if (found == nullptr || found->mode != Mode::Enhanced) {
        return false;
    }
    Profile changed = *found;
    changed.options = options;
    return replace(changed);
}

bool remove(const std::string& id) {
    std::lock_guard<std::mutex> lock(s_mutex);
    const Profile* found = find(id);
    if (found == nullptr || id == s_current || s_profiles.size() <= 1) {
        return false;
    }
    const stdfs::path root = s_saveDirectory / kDirectory;
    const stdfs::path directory = root / id;
    const stdfs::path trash = root / (".deleting-" + id);
    std::error_code error;
    // Rename to a dot-prefixed name ignored by readAll() first so a partial remove_all()
    // can never leave a half-deleted profile listed on reload.
    stdfs::remove_all(trash, error);
    error.clear();
    stdfs::rename(directory, trash, error);
    if (error) {
        std::fprintf(stderr, "[profiles] cannot delete '%s': %s\n", id.c_str(), error.message().c_str());
        return false;
    }
    s_profiles.erase(s_profiles.begin() + (found - s_profiles.data()));
    stdfs::remove_all(trash, error);
    if (error) {
        std::fprintf(stderr, "[profiles] cannot finish deleting '%s': %s\n", id.c_str(), error.message().c_str());
    }
    return true;
}

} // namespace profiles
} // namespace monado
