# Writes the PNG files in the subdirectories of DIRECTORY to the C++ file OUTPUT, for button_prompts.cpp.

file(GLOB files RELATIVE ${DIRECTORY} ${DIRECTORY}/*/*.png)
list(SORT files)
set(arrays "")
set(entries "")
set(index 0)
foreach (file IN LISTS files)
    file(READ ${DIRECTORY}/${file} bytes HEX)
    string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")
    string(REGEX REPLACE "\\.png$" "" name ${file})
    string(APPEND arrays "constexpr uint8_t kPicture${index}[] = {${bytes}};\n")
    string(APPEND entries "    {\"${name}\", kPicture${index}},\n")
    math(EXPR index "${index} + 1")
endforeach ()

file(WRITE ${OUTPUT} "// Made by cmake/embed_button_prompts.cmake
#include \"${DIRECTORY}/../../src/monado/gfx_aurora/button_prompts.hpp\"

namespace monado::button_prompts {
namespace {
${arrays}constexpr Picture kPictures[] = {
${entries}};
} // namespace

std::span<const Picture> getPictures() { return kPictures; }

} // namespace monado::button_prompts
")
