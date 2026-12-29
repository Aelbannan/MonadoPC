#include "kyoshin/ItemTexts.hpp"

#include "kyoshin/cf/Fights.hpp"
#include "monolib/device/CFileHandle.hpp"
#include <cstddef>
#include <cstring>
#include <memory>

namespace item_texts {

namespace {

// Never freed: a screen may still show a text of them
std::unique_ptr<std::max_align_t[]> s_files[FILE_COUNT];

BdatNameIndexHdr* getFile(int file) { return reinterpret_cast<BdatNameIndexHdr*>(s_files[file].get()); }

} // namespace

bool areWanted() {
    // Also when the other player has left: their screen may still be open
    return cf::fights::areSeparate() || isKept(FILE_ITEMS) || isKept(FILE_MESSAGES);
}

bool isKept(File file) { return s_files[file] != nullptr; }

void keep(File file, CFileHandle* handle) {
    if (isKept(file)) {
        return;
    }
    const size_t size = handle->mReadSize;
    s_files[file] = std::make_unique<std::max_align_t[]>(size / sizeof(std::max_align_t) + 1);
    memcpy(s_files[file].get(), handle->mData, size);
    CBdat::decodeEntries(getFile(file));
}

BdatHeader* find(const char* name) {
    for (int i = 0; i < FILE_COUNT; i++) {
        if (s_files[i] != nullptr) {
            if (BdatHeader* table = CBdat::findTable(getFile(i), name)) {
                return table;
            }
        }
    }
    return nullptr;
}

} // namespace item_texts
