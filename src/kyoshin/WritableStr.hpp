#pragma once

// A string that the game changes in place, such as a column name with a digit in it. On the console string literals
// are writable; on a host they are not, so the string needs storage of its own.
#define WRITABLE_STR(literal)                                                                                          \
    ([]() -> char* {                                                                                                   \
        static char buffer[] = literal;                                                                                \
        return buffer;                                                                                                 \
    }())
