#pragma once

#include <filesystem>

namespace monado {
namespace fs {

// The save files of the game are in this directory from now on, which is made if it is not there. False while the game has
// one of the old ones open: nothing has changed then. Whoever has read something from the old ones has to forget it.
bool switchSaveRoot(const std::filesystem::path& directory);

} // namespace fs
} // namespace monado
