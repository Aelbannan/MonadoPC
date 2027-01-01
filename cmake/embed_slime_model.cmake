# Writes MODEL_FILE to the C++ file OUTPUT as a byte array, for FriendlySlime.cpp.

file(READ ${MODEL_FILE} bytes HEX)
string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")

file(WRITE ${OUTPUT} "// Made by cmake/embed_slime_model.cmake
#include \"${HEADER}\"

namespace monado::friendly_slime {
namespace {
constexpr uint8_t kModelFile[] = {${bytes}};
} // namespace

ModelFile getModelFile() { return {kModelFile, sizeof(kModelFile)}; }

} // namespace monado::friendly_slime
")
