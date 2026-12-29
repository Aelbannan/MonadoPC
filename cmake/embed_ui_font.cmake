# Writes FONT_FILE to the C++ file OUTPUT as a byte array, for monado_ui.cpp.

file(READ ${FONT_FILE} bytes HEX)
string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")

file(WRITE ${OUTPUT} "// Made by cmake/embed_ui_font.cmake
#include \"${HEADER}\"

namespace monado::ui {
namespace {
constexpr uint8_t kUiFontData[] = {${bytes}};
} // namespace

std::span<const uint8_t> getUiFontData() { return kUiFontData; }

} // namespace monado::ui
")
