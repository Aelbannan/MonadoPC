#pragma once

// Profiles: collections of saves, each with a mode that is chosen once. A Vanilla profile plays by the rules of the Wii,
// an Enhanced one has what this port adds to the game itself. How the game looks, sounds and is steered is no part of
// them: those are the settings of config.hpp.
//
// In the save directory:
//     profiles/last_used               the id of the profile that the next start of the game takes
//     profiles/<id>/profile.ini        its name, mode and options
//     profiles/<id>/title/...          its save files, as in the memory of the console
//
// Saves from before there were profiles lie in the save directory itself. They are copied into profiles once, and stay
// where they are.
//
// Usable from every part of the project: only needs the standard library. All functions may be called on any thread, but
// see select().

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace monado {
namespace profiles {

enum class Mode { Vanilla, Enhanced };

// Can be changed at any time. A Vanilla profile always has the defaults.
struct Options {
    // Expert Mode: EXP of quests, places and achievements goes into the reserve, and not to the characters at once
    bool keepsRewards = false;
    // Nobody gets beyond the level of the next story boss. EXP that would do that goes into the reserve
    bool hasBossLevelCap = false;
};

struct Profile {
    std::string id; // the name of its directory
    std::string name;
    Mode mode = Mode::Vanilla;
    Options options;
};

constexpr size_t kMaxNameLength = 24; // in bytes

const char* getModeName(Mode mode); // "Vanilla" or "Enhanced"

// Reads the profiles of a save directory, copies older saves into new ones if there are none yet, and takes the one that
// was used last. Afterwards there may be no current one: then the player has to choose.
// `only`: for tests. One profile of that mode gets everything, also if there are no saves.
void open(const std::filesystem::path& saveDirectory, std::optional<Mode> only = {});

// Older saves could not be copied, for example because the disk is full. There are no profiles then and none can be
// made, as the older saves would otherwise never be copied. The next start tries again.
bool hasImportFailed();

std::vector<Profile> getAll(); // in the order in which they were made
std::optional<Profile> getCurrent();
// Of the current one. Any thread may ask, as often as it likes
bool isEnhanced();
Options getOptions(); // the defaults for a Vanilla one
std::filesystem::path getDirectory(const std::string& id);
int countSaves(const std::string& id);

// Makes it the current one, also for the next start. The game must not be using its save files: whoever calls this also
// has to call fs::switchSaveRoot. False if there is no such profile.
bool select(const std::string& id);

// Nothing if it could not be written. These do not change the current one.
std::optional<Profile> create(Mode mode);
std::optional<Profile> copyToEnhanced(const std::string& id); // only of a Vanilla one
bool rename(const std::string& id, const std::string& name);
bool setOptions(const std::string& id, const Options& options); // only of an Enhanced one
// Deletes a profile and its saves. False if it does not exist, is the current one, or is the last remaining one.
bool remove(const std::string& id);

} // namespace profiles
} // namespace monado
