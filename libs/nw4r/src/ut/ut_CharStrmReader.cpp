#include <nw4r/ut.h>

namespace nw4r {
namespace ut {
namespace {

inline bool IsSJISLeadByte(u8 ch) {
    return (ch >= 0x81 && ch < 0xA0) || ch >= 0xE0;
}

} // namespace

u16 CharStrmReader::ReadNextCharUTF8() {
    u16 ch;

    if (!(GetChar<u8>(0) & 0x80)) {
        ch = GetChar<u8>(0);
        StepStrm<u8>(1);
    } else if ((GetChar<u8>(0) & 0xE0) == 0xC0) {
        ch = ((GetChar<u8>(0) & 0x1F) << 6) | (GetChar<u8>(1) & 0x3F);
        StepStrm<u8>(2);
    } else {
        ch = ((GetChar<u8>(0) & 0x1F) << 12) | ((GetChar<u8>(1) & 0x3F) << 6) |
             (GetChar<u8>(2) & 0x3F);
        StepStrm<u8>(3);
    }

    return ch;
}

u16 CharStrmReader::ReadNextCharUTF16() {
    // Strings in memory are wchar_t, which the host may have wider than the
    // 16 bits of the console. Text of a file is converted when it is loaded.
    u16 ch = static_cast<u16>(GetChar<wchar_t>(0));
    StepStrm<wchar_t>(1);
    return ch;
}

u16 CharStrmReader::ReadNextCharCP1252() {
    u16 ch = GetChar<u8>(0);
    StepStrm<u8>(1);
    return ch;
}

u16 CharStrmReader::ReadNextCharSJIS() {
    u16 ch;

    if (IsSJISLeadByte(GetChar<u8>(0))) {
        ch = (GetChar<u8>(0) << 8) | GetChar<u8>(1);
        StepStrm<u8>(2);
    } else {
        ch = GetChar<u8>(0);
        StepStrm<u8>(1);
    }

    return ch;
}

} // namespace ut
} // namespace nw4r
