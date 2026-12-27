#pragma once

// The printf of the console's C library prints nothing for a null string, and the game relies on it: texts of
// tables are null for empty cells. Other libraries print "(null)" or crash.
#ifdef TARGET_PC

#include <cstddef>
#include <cstdio>

namespace ml {

template <typename T>
inline T formatArg(T arg) { return arg; }
inline const char* formatArg(std::nullptr_t) { return ""; }
inline const char* formatArg(const char* arg) { return arg != nullptr ? arg : ""; }
inline const char* formatArg(char* arg) { return arg != nullptr ? arg : ""; }

template <typename... Args>
int consoleSprintf(char* buffer, const char* format, Args... args) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-security"
#pragma clang diagnostic ignored "-Wformat-nonliteral"
    return std::sprintf(buffer, format, formatArg(args)...);
#pragma clang diagnostic pop
}

} // namespace ml

#define sprintf(...) ::ml::consoleSprintf(__VA_ARGS__)

#endif
