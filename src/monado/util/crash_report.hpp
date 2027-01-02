#pragma once

#include <string>

namespace monado::crash_report {

// From now on a crash leaves a report in this directory (UTF-8), or in MONADO_CRASH_DIR:
//   Windows: <name>.dmp for a debugger and <name>.txt with the stack (with function names if the
//            .pdb of this build is next to the program).
//   macOS / Linux: <name>.txt with the signal info and backtrace.
// The stack also goes to stderr. Deletes all but the newest reports. Does nothing on Android.
void install(const std::string& directory, const std::string& version);

// Returns the active crash reports directory (UTF-8), or empty if not installed / unsupported.
std::string getDirectory();

// Installs a per-thread alternate signal stack (POSIX) or stack guarantee (Windows) on the calling
// worker thread so stack overflows on worker threads also produce a crash report. Safe to call
// multiple times or on the main thread (no-op if already installed).
void installThreadStack();

} // namespace monado::crash_report
