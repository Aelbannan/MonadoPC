#pragma once

// Plain-types helper to read a file from the mounted disc image or data directory.
// Safe to call from any thread once the disc has been initialized.

#include <cstdint>
#include <vector>

namespace monado::fs {

bool readDiscFile(const char* path, std::vector<uint8_t>& out);

// For tests: how much longer each read in the background takes, as if the computer was busy.
void setReadDelay(uint32_t milliseconds);
// How many reads have been slowed down like that since the start.
uint32_t getDelayedReads();

} // namespace monado::fs
