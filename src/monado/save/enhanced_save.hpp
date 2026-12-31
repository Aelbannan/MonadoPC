#pragma once

// The save files of an Enhanced profile. They have the names of the console's files, but not their format: the game cannot
// mistake one for the other, and neither can a console.
//
//   header    "RMES", the version of the format, the size of the file, the number of sections, the id of the profile
//   table     for each section its name, version, offset, size and CRC-32
//   CRC-32    of both
//   sections  "PREV"  the front part of the console's image, which is all that the list of the saves shows
//             "GAME"  the rest of that image. The version of both is that of the image (SAVE_VERSION),
//                     or 0 if there is no such version, because the image is damaged
//             "TMOG", "UNLK", "LOAD", "EXPM", "CMLK", "GMBT", "BEST"  JSON: appearances, those unlocked,
//                     loadouts, Expert Mode, Camera Lock, Gambits and the enemies in the Bestiary
//
// All numbers are big-endian, like those of the image. Together the first two sections are a file of the console, byte for
// byte, so everything that knows such files works on them, and a Vanilla save becomes an Enhanced one without a change.
//
// A newer version of the game has to raise the version of a section when it changes it, and that of the format when it
// changes the header. This one refuses what it does not know, as the next save would lose it.

#include "save_sidecar.hpp"

#include <cstddef>
#include <string>

namespace monado {
namespace save {
namespace enhanced {

constexpr size_t kImageSize = 0x28000;      // NAND_SAVE_FILE_SIZE
constexpr size_t kMaxFileSize = 0x200000;   // far more than all loadouts take up

enum class Status {
    Ok,
    OtherFormat, // no file of an Enhanced profile
    Newer,       // of a newer version of the game
    Broken
};

bool isEnhancedFile(const u8* file, size_t size);

// `image` is a file of the console, of kImageSize bytes. Empty if the result is larger than kMaxFileSize.
std::string encode(const u8* image, const SaveExtras& extras, const std::string& profileId);

// `file` may be longer than what was read. `image` gets kImageSize bytes. Both outputs only change on success, and
// `extras` may be null.
Status decode(const u8* file, size_t size, u8* image, SaveExtras* extras);

} // namespace enhanced
} // namespace save
} // namespace monado
