// The bestiary: its part of the save, and the chances of the drops against draws like those of CItem.cpp.

#include "test_support.hpp"

#include "monado/bestiary.hpp"
#include "monado/save/enhanced_save.hpp"

#include <cmath>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace bestiary = monado::bestiary;
using bestiary::Item;
using bestiary::Kind;

namespace {

bool isNear(double a, double b, double tolerance = 1e-9) { return std::fabs(a - b) <= tolerance; }

void testState() {
    bestiary::State state;
    CHECK(bestiary::isEmpty(state) && bestiary::writeJson(state) == "[]");
    for (const int row : {1, 201, 2700, 0, -1, bestiary::kMaxRows}) bestiary::add(state, row); // the last three are no rows
    CHECK(bestiary::writeJson(state) == "[1,201,2700]");
    CHECK(bestiary::has(state, 201) && !bestiary::has(state, 202) && !bestiary::has(state, -1));
    CHECK(!bestiary::has(state, bestiary::kMaxRows));

    bestiary::State read;
    CHECK(bestiary::parseJson("[1,201,2700]", read) && read == state);
    for (const char* broken : {"", "[", "1", "[1", "[,]", "[1,]", "[,1]", "[1,,2]", "[-1]", "[0]", "[4096]", "[99999999999]", "[a]", "{}", "[1 2]"}) {
        CHECK_NOTE(!bestiary::parseJson(broken, read) && read == state, broken);
    }
    CHECK(bestiary::parseJson("[]", read) && bestiary::isEmpty(read));
}

void testSave() {
    const std::vector<u8> image(monado::save::enhanced::kImageSize);
    static monado::save::SaveExtras extras, read; // too large for the stack
    bestiary::add(extras.bestiary, 7);
    bestiary::add(extras.bestiary, 2408);
    std::vector<u8> readImage(image.size());
    for (const bool isUsed : {true, false}) {
        if (!isUsed) extras.bestiary.reset();
        const std::string file = monado::save::enhanced::encode(image.data(), extras, "profile-1");
        CHECK((file.find("BEST") != std::string::npos) == isUsed); // an unused one does not keep older versions out
        CHECK(monado::save::enhanced::decode(reinterpret_cast<const u8*>(file.data()), file.size(), readImage.data(), &read) ==
              monado::save::enhanced::Status::Ok);
        CHECK(read.bestiary == extras.bestiary);
    }
}

void testChests() {
    const auto alone = bestiary::getChestChances(100, 20, 1, true, true, true, false);
    CHECK(isNear(alone.superRare, 0.01) && isNear(alone.rare, 0.99 * 0.2) && isNear(alone.normal, 0.99 * 0.8));
    const auto group = bestiary::getChestChances(100, 20, 1, true, true, true, true);
    CHECK(isNear(group.superRare, 0.03) && isNear(group.rare, 0.97) && isNear(group.normal, 0.0));
    const auto certain = bestiary::getChestChances(100, 20, 50, true, true, true, true); // 150%
    CHECK(isNear(certain.superRare, 1.0) && isNear(certain.rare, 0.0));
    const auto missing = bestiary::getChestChances(100, 20, 1, true, false, true, false);
    CHECK(isNear(missing.rare, 0.0) && isNear(missing.normal, 0.99 * 0.8));
    const auto noRare = bestiary::getChestChances(100, 0, 0, true, false, false, true);
    CHECK(isNear(noRare.normal, 1.0));
}

void testMaterials() {
    const auto both = bestiary::getMaterialChances(25, 70, true, true);
    CHECK(isNear(both[0], 0.25) && isNear(both[1], 0.75 + 0.25 * 0.7));
    const auto second = bestiary::getMaterialChances(25, 70, false, true);
    CHECK(isNear(second[0], 0.0) && isNear(second[1], 1.0));
    // The one in a better chest
    CHECK((bestiary::getOneMaterialChances(25, true, true, false) == std::array<double, 2>{1.0, 0.0}));
    CHECK((bestiary::getOneMaterialChances(25, true, true, true) == std::array<double, 2>{0.25, 0.75}));
    CHECK((bestiary::getOneMaterialChances(25, false, true, false) == std::array<double, 2>{0.0, 1.0}));
}

// As CItemFour::rollRareList and what it calls
int drawItem(std::mt19937& random, const std::vector<Kind>& kinds) {
    const auto isDrawn = [&](double percent) { return static_cast<double>(random() % 100) < percent; };
    while (true) {
        size_t pick = 0;
        for (int tries = 0, found = 0; tries < 100 && !found; tries++) {
            for (size_t i = 0; i < kinds.size() && !found; i++) {
                if (isDrawn(kinds[i].percent)) {
                    pick = i;
                    found = 1;
                }
            }
        }
        for (const Item& item : kinds[pick].items) {
            if (item.id != 0 && isDrawn(item.chance)) return item.id;
        }
    }
}

void testDraws() {
    // Like a row of drop_rarlist0301, with an item that stands there twice and one that never comes
    const std::vector<Kind> kinds = {{20, {{873, 0, 25}, {883, 0, 35}, {893, 0, 45}, {873, 0, 55}}},
                                     {10, {{282, 1, 15}, {0, 1, 45}, {296, 1, 55}, {297, 1, 0}}},
                                     {50, {{371, 2, 50}, {372, 2, 100}}},
                                     {0, {{1500, 3, 100}}}};
    const auto draw = bestiary::getDrawChances(kinds);
    const auto pair = bestiary::getPairChances(draw);
    CHECK(draw.size() == 7);
    double sum = 0.0, pairSum = 0.0;
    std::mt19937 random(1234);
    constexpr int kCount = 400000;
    std::map<int, int> first, any;
    for (int i = 0; i < kCount; i++) {
        const int a = drawItem(random, kinds);
        int b = a;
        while (b == a) b = drawItem(random, kinds);
        first[a]++;
        any[a]++;
        any[b]++;
    }
    for (size_t i = 0; i < draw.size(); i++) {
        sum += draw[i].chance;
        pairSum += pair[i].chance;
        CHECK_NOTE(isNear(draw[i].chance, first[draw[i].id] / static_cast<double>(kCount), 0.005), std::to_string(draw[i].id));
        CHECK_NOTE(isNear(pair[i].chance, any[pair[i].id] / static_cast<double>(kCount), 0.005), std::to_string(pair[i].id));
    }
    CHECK(isNear(sum, 1.0) && isNear(pairSum, 2.0));

    CHECK(bestiary::getDrawChances({}).empty());
    CHECK(bestiary::getDrawChances({{50, {{0, 0, 100}}}, {0, {{5, 1, 100}}}}).empty());
    const auto fallback = bestiary::getDrawChances({{0, {{4, 0, 10}}}, {0, {{5, 1, 100}}}}); // no kind has a chance
    CHECK(fallback.size() == 1 && fallback[0].id == 4 && isNear(fallback[0].chance, 1.0));
    CHECK(isNear(bestiary::getPairChances(fallback)[0].chance, 1.0));
    const auto rare = bestiary::getDrawChances({{0, {{4, 0, 100}}}, {1, {{5, 1, 100}}}}); // 100 tries often draw no kind
    // A crystal and another item with the same id do not come together: 7 or 8 is always the other one
    const auto twins = bestiary::getPairChances({{7, 0, 0.3}, {7, 1, 0.2}, {8, 0, 0.5}});
    CHECK(isNear(twins[0].chance, 0.6) && isNear(twins[1].chance, 0.4) && isNear(twins[2].chance, 1.0));
    CHECK(rare.size() == 2 && isNear(rare[0].chance, std::pow(0.99, 100)) && isNear(rare[1].chance, 1.0 - std::pow(0.99, 100)));
}

} // namespace

int main() {
    testState();
    testSave();
    testChests();
    testMaterials();
    testDraws();
    return test::finish("bestiary");
}
