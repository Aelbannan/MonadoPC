// The regions of MemManager: there are only MAX_ALLOC_REGION, so erase has to make room for the next one.

#include "test_support.hpp"

#include "monolib/util.hpp"

#include <string>
#include <vector>

using mtl::ALLOC_HANDLE;
using mtl::MemManager;

namespace {

constexpr u32 REGION_SIZE = 0x400;

ALLOC_HANDLE createRegion() { return MemManager::create(MemManager::getHandleMEM2(), REGION_SIZE, "test"); }

// Each load of the game creates and erases the regions of all its menus
void testErasedRegionsAreUsedAgain() {
    const u32 freeBytes = MemManager::getMaxAllocSize(MemManager::getHandleMEM2());
    for (int i = 0; i < mtl::MAX_ALLOC_REGION * 3; i++) {
        const ALLOC_HANDLE region = createRegion();
        const std::string note = "region " + std::to_string(i);
        if (!CHECK_NOTE(region != mtl::INVALID_HANDLE, note)) {
            return;
        }
        CHECK_NOTE(MemManager::getMaxAllocData(region) != nullptr, note);
        CHECK_NOTE(MemManager::erase(region), note);
        CHECK_NOTE(!MemManager::empty(region), note); // it says whether the region exists
        CHECK_NOTE(!MemManager::erase(region), note);
    }
    CHECK(MemManager::getMaxAllocSize(MemManager::getHandleMEM2()) == freeBytes);
}

// All that fit at once, then one more in the place of one from the middle
void testFullTable() {
    std::vector<ALLOC_HANDLE> regions;
    for (int i = 0; i < mtl::MAX_ALLOC_REGION - 2; i++) { // without MEM1 and MEM2
        regions.push_back(createRegion());
        CHECK_NOTE(regions.back() != mtl::INVALID_HANDLE, "region " + std::to_string(i));
    }
    const size_t middle = regions.size() / 2;
    const ALLOC_HANDLE erased = regions[middle];
    CHECK(MemManager::erase(erased));
    regions[middle] = createRegion();
    CHECK(regions[middle] != mtl::INVALID_HANDLE);
    CHECK(ALLOC_HANDLE_REGION(regions[middle]) == ALLOC_HANDLE_REGION(erased));
    for (const ALLOC_HANDLE region : regions) {
        CHECK(MemManager::erase(region));
    }
}

} // namespace

int main() {
    MemManager::initialize();
    testErasedRegionsAreUsedAgain();
    testFullTable();
    return test::finish("test_mem_regions");
}
