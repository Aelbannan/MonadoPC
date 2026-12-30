// What the scenery of the maps is made of (monado/maps.hpp)

#include "test_support.hpp"
#include "monado/maps.hpp"

using namespace monado;

namespace {

void testMetalTextures() {
    const int swordValley = maps::find(1401);
    const int agniratha = maps::find(1901);
    CHECK(maps::isOfMetal(agniratha, "test022")); // gold, which has the colors of rust
    CHECK(maps::isOfMetal(swordValley, "test062"));
    CHECK(!maps::isOfMetal(swordValley, "test005")); // the rock at Bionis' Thumb
    CHECK(!maps::isOfMetal(swordValley, "test023")); // rust
    // The numbers are those of each map
    CHECK(maps::isOfMetal(swordValley, "test047") && !maps::isOfMetal(agniratha, "test047"));
    // Those of the ground
    CHECK(maps::isOfMetal(agniratha, "ma1901_jimen_16") && maps::isOfMetal(swordValley, "m14_toride_jimen01"));
    CHECK(!maps::isOfMetal(maps::find(1701), "ma17_jimen01_soto") && maps::isOfMetal(maps::find(1701), "ma17_jimen01"));
    CHECK(!maps::isOfMetal(swordValley, "cave_03") && !maps::isOfMetal(maps::find(101), "ma17_jimen01"));
    CHECK(!maps::hasMetal(maps::find(101)) && !maps::isOfMetal(maps::find(101), "test062"));
    CHECK(!maps::hasMetal(-1) && !maps::isOfMetal(-1, "test062"));
    for (const char* name : {"", "test", "test62", "test0062", "test06x", "tset062"}) {
        CHECK(!maps::isOfMetal(swordValley, name));
    }
}

void testReliefDepth() {
    const float metal = maps::getReliefDepth(maps::find(1701), true);
    CHECK(metal < 1.0f && maps::getReliefDepth(maps::find(1701), false) == metal); // the rusty bridge
    CHECK(maps::getReliefDepth(maps::find(1601), true) == metal && maps::getReliefDepth(maps::find(1601), false) == 1.0f);
    CHECK(maps::getReliefDepth(maps::find(101), false) == 1.0f && maps::getReliefDepth(-1, false) == 1.0f);
}

} // namespace

int main() {
    testReliefDepth();
    testMetalTextures();
    return test::finish("test_maps");
}
