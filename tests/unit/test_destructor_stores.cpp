// Whether the compiler keeps what a destructor writes: cmake/KeepDestructorStores.cmake. The game reads the memory of
// objects that it has destroyed by hand. The game and this test get the same options.

#include "test_support.hpp"

#include <cstddef>
#include <cstring>
#include <new>

#if defined(_MSC_VER)
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

namespace {

// Like MemManager::MemRegion
struct Region {
    void* start;
    int count;

    NOINLINE explicit Region(void* where) : start(where), count(7) {}
    NOINLINE ~Region();
};

int s_destroyed = 0;

Region::~Region() {
    s_destroyed += count;
    start = nullptr;
    count = 0;
}

alignas(Region) unsigned char s_memory[sizeof(Region)];

// The memory comes through a volatile pointer, so that the compiler does not know which object was there
void testStoresStay() {
    unsigned char* volatile memory = s_memory;
    Region* region = new (memory) Region(s_memory);

    void* start = nullptr;
    std::memcpy(&start, memory + offsetof(Region, start), sizeof(start));
    CHECK(start == s_memory);

    region->~Region();
    CHECK(s_destroyed == 7);

    int count = -1;
    std::memcpy(&start, memory + offsetof(Region, start), sizeof(start));
    std::memcpy(&count, memory + offsetof(Region, count), sizeof(count));
    const char* const note = "the compiler left out what a destructor writes: see cmake/KeepDestructorStores.cmake";
    CHECK_NOTE(start == nullptr, note);
    CHECK_NOTE(count == 0, note);
}

} // namespace

int main() {
    testStoresStay();
    return test::finish("test_destructor_stores");
}
