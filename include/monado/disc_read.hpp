#pragma once

// Plain-types helper to read a file from the mounted disc image or data directory.
// Safe to call from any thread once the disc has been initialized.

#include <cstdint>
#include <vector>

namespace monado::fs {

bool readDiscFile(const char* path, std::vector<uint8_t>& out);

} // namespace monado::fs
