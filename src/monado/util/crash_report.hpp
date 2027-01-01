#pragma once

#include <string>

namespace monado::crash_report {

// From now on a crash leaves two files in this directory (UTF-8), or in MONADO_CRASH_DIR: <name>.dmp for a debugger, and <name>.txt with the
// stack, which has the names of functions if the .pdb of this build is next to the program. The stack also goes to
// stderr. Deletes all but the newest reports. Does not depend on Windows Error Reporting, which whoever starts the
// game can turn off: Git Bash does. Does nothing on other systems.
void install(const std::string& directory, const std::string& version);

} // namespace monado::crash_report
