#pragma once

#include <atomic>
#include <initializer_list>
#include <iterator>
#include <string_view>

// The maps of the game, for settings that a map can have its own value of.
namespace monado {
namespace maps {

struct Map {
    int id;           // map * 100 + area, as in the names of the files: ma0402 is 402
    const char* name; // in FLD_maplist
};

// Without those that have no name, which the game does not use.
constexpr Map MAPS[] = {
    {101, "Colony 9"},
    {201, "Tephra Cave"},
    {301, "Bionis' Leg"},
    {401, "Colony 6"},
    {402, "Ether Mine"},
    {501, "Satorl Marsh"},
    {601, "Makna Forest"},
    {701, "Frontier Village"},
    {901, "High Entia Tomb"},
    {1001, "Eryth Sea"},
    {1101, "Alcamoth"},
    {1201, "Prison Island"},
    {1202, "Prison Island"},
    {1301, "Valak Mountain"},
    {1401, "Sword Valley"},
    {1501, "Galahad Fortress"},
    {1601, "Fallen Arm"},
    {1701, "Mechonis Field"},
    {1901, "Agniratha"},
    {2001, "Central Factory"},
    {2101, "Bionis' Interior"},
    {2201, "Memory Space"},
    {2301, "Mechonis Core"},
    {2401, "Junks"},
    {2501, "Procedural Cave"},
};
constexpr int MAP_COUNT = static_cast<int>(std::size(MAPS));

// Index into MAPS, -1 for others.
constexpr int find(int id) {
    for (int i = 0; i < MAP_COUNT; i++) {
        if (MAPS[i].id == id) {
            return i;
        }
    }
    return -1;
}

// How the lamps of a map light its scenery.
struct LampLook {
    int id;           // of the map
    int darkness;     // how much darker it is inside the map together with its lamps, in percent, for them to stand out.
                      // Outdoors only at night, and not in houses
    int paintedLight; // how much of that stays, in percent: some of it is not from lamps
    float closeLight; // how much more light they give right next to them, in multiples of theirs. The game's reach far
                      // and are even, where the painted light has bright spots
    float hue;        // how much is left of theirs: their colors are made for characters, and the scenery is painted in
                      // them already
    float closeWhite; // how white the light right next to them is, 0 to 1
    bool isOutdoors = false; // the scenery has the light of the sun and the moon
    float streetLight = 1.0f; // how much is left of the light of the lamps that reach far, like those on posts
    float roomLight = 1.0f;   // how much is left of all of it inside the houses of a map that is outdoors
    float smallLampColor[3] = {}; // in the place of theirs if the game has another one for characters than what one sees,
                                  // for a brightness of 1. Not of those that reach far
    int characterDarkness = -1; // in the place of `darkness` for characters and other models, for them to stay
                                // visible away from the lamps. Below 0 it is the same
    int ruinDarkness = -1; // in the place of `darkness` while nothing of the map is rebuilt, since its lamps come with
                           // the houses. Below 0 it is the same. See s_rebuilt
    float smallLight = 1.0f; // how much is left of the light of the lamps that do not reach far
};

// The maps that scenery_lamps is made for: their lamps are where the painted light of the scenery comes from.
constexpr LampLook LAMP_LOOKS[] = {
    {101, 60, 100, 1.0f, 1.0f, 0.0f, true, 0.3f, 0.25f, {}, 35}, // some light of its lamps is painted on, and stays
    {201, 34, 55, 0.25f, 0.75f, 0.3f, false, 1.0f, 1.0f, {}, 14}, // with glowing mushrooms and water, and several lamps on pale ground
    {301, 60, 100, 1.0f, 1.0f, 0.0f, true, 0.3f, 0.25f, {}, 35}, // the same lamps as in Colony 9, in the Refugee Camp
    {401, 60, 100, 1.0f, 1.0f, 0.0f, true, 0.3f, 0.25f, {}, 35, 25}, // the same lamps as in Colony 9
    {402, 30, 0, 5.0f, 0.5f, 0.8f},
    {501, 60, 100, 1.0f, 1.0f, 0.0f, true, 1.0f, 1.0f, {}, 35}, // its light is that of the glowing trees
    {601, 60, 100, 0.0f, 0.75f, 0.3f, true, 1.0f, 1.0f, {}, 35}, // large parts have no lamps
    {701, 25, 0, 2.0f, 0.75f, 0.3f},
    {1001, 60, 100, 1.0f, 1.0f, 0.0f, true, 1.0f, 1.0f, {}, 35},
    {1101, 60, 100, 1.0f, 1.0f, 0.0f, true, 1.0f, 0.25f, {0.37f, 0.35f, 0.91f}, 35}, // purple crystals, with yellow light
    {1201, 60, 100, 1.0f, 1.0f, 0.0f, true, 1.0f, 1.0f, {}, 35},
    {1202, 30, 50, 1.0f, 1.0f, 0.0f, false, 1.0f, 1.0f, {}, 20}, // the same place, without day and night
    {1301, 60, 100, 1.0f, 1.0f, 0.0f, true, 1.0f, 1.0f, {}, 35},
    {1401, 60, 100, 1.0f, 1.0f, 0.0f, true, 1.0f, 1.0f, {}, 35},
    {1501, 15, 30, 2.5f, 0.75f, 0.3f, false, 1.0f, 1.0f, {}, 10}, // the same lamps as in Central Factory
    {1601, 60, 100, 1.0f, 1.0f, 0.0f, true, 1.0f, 1.0f, {}, 35},
    {1701, 25, 50, 0.0f, 0.75f, 0.3f, false, 1.0f, 1.0f, {}, 15},
    {1901, 30, 50, 0.0f, 0.75f, 0.3f, false, 1.0f, 1.0f, {}, 20, -1, 0.45f}, // its lamps are in bright rooms
    {2001, 20, 30, 2.5f, 0.75f, 0.3f}, // its lamps do not reach far
    {2101, 10, 50, 0.0f, 1.0f, 0.0f, false, 1.0f, 1.0f, {}, 0},
    {2501, 34, 55, 0.25f, 0.75f, 0.3f, false, 1.0f, 1.0f, {}, 14},
};

constexpr const LampLook* findLampLook(int index) {
    for (const LampLook& look : LAMP_LOOKS) {
        if (index >= 0 && look.id == MAPS[index].id) {
            return &look;
        }
    }
    return nullptr;
}

constexpr bool hasSceneryLamps(int index) { return findLampLook(index) != nullptr; }

// Also for the others, where a setting can turn the lamps on.
constexpr LampLook getLampLook(int index) {
    const LampLook* look = findLampLook(index);
    return look != nullptr ? *look : LampLook{0, 0, 0, 0.0f, 0.75f, 0.3f};
}

// Whether the nights of the map have yellow light instead of moonlight. Valak Mountain has that from its crystals, and
// would turn green with bluer nights.
constexpr bool hasYellowNights(int index) { return index >= 0 && MAPS[index].id == 1301; }

// Whether the sky shines into what the game has as indoors, so that it gets dark there at night.
constexpr bool isIndoorsOpen(int index) { return index >= 0 && MAPS[index].id == 701; }

// The textures of bare metal in the scenery, chosen by looking at them, without rust and wreckage: by the color, gold can
// not be told from rust. Those of small things have numbers, which each map has its own of: the 12 of "test012".
struct MetalTextures {
    int id; // of the map
    std::initializer_list<int> numbers;
};
constexpr MetalTextures METAL_TEXTURES[] = {
    {1401, {47, 48, 49, 50, 53, 62, 63, 64, 65, 67, 71, 73, 75, 76}},
    {1501, {8,  9,  10, 11, 12, 13, 17, 19, 21, 22, 23, 24, 26, 28, 29,
            31, 32, 33, 34, 41, 42, 49, 52, 58, 59}},
    {1601, {72, 73, 77, 78, 79, 81, 82, 85, 91}}, // Junks
    {1701, {24, 25, 26, 27, 28, 29, 37, 39, 42, 43, 44}},
    {1901, {22, 24, 26, 29, 30, 31, 32, 33, 34, 35, 36, 37, 40, 43, 49, 50, 53,
            62, 63, 77, 78, 80, 83, 84, 86, 92, 93, 95, 96, 97}},
    {2001, {3,  4,  6,  7,  8,  9,  10, 11, 12, 15, 16, 17, 18, 19, 28, 29, 30, 31, 33, 34, 35, 36, 37, 38, 42,
            43, 46, 48, 49, 54, 55, 65, 67, 68, 69, 73, 74, 75, 77, 78, 81, 86, 94, 95, 96}},
    {2301, {7, 8, 9, 11, 13, 14, 15, 16, 43, 46, 51, 52}},
    {2401, {9, 10, 14, 15, 16, 18, 19, 22, 28}},
};

constexpr const MetalTextures* findMetalTextures(int index) {
    for (const MetalTextures& textures : METAL_TEXTURES) {
        if (index >= 0 && textures.id == MAPS[index].id) {
            return &textures;
        }
    }
    return nullptr;
}

constexpr bool hasMetal(int index) { return findMetalTextures(index) != nullptr; }

// Those of the ground and the walls have names, the same on all maps.
constexpr std::string_view METAL_PREFIXES[] = {
    "conpane", "ctrl_clndr", "ctwlk", "elv_swth", "enkintou", "houhouhou", "m14_tori", "ma14_Circle",
    "ma15_", "ma163_", "ma17_", "ma1901_", "ma20_", "shin", "sokumen",
};
// But not these: "soto", outside, is rusty
constexpr std::string_view NO_METAL_PARTS[] = {"_soto", "ma163_grayW01_03", "ma163_grayW02_03", "ma1901_kabe_05"};

// `name` is that of the first texture of a surface.
constexpr bool isOfMetal(int index, std::string_view name) {
    const MetalTextures* textures = findMetalTextures(index);
    if (textures == nullptr) {
        return false;
    }
    if (name.size() == 7 && name.substr(0, 4) == "test") {
        int number = 0;
        for (const char digit : name.substr(4)) {
            if (digit < '0' || digit > '9') {
                return false;
            }
            number = number * 10 + (digit - '0');
        }
        for (const int metal : textures->numbers) {
            if (metal == number) {
                return true;
            }
        }
        return false;
    }
    for (const std::string_view part : NO_METAL_PARTS) {
        if (name.find(part) != std::string_view::npos) {
            return false;
        }
    }
    for (const std::string_view prefix : METAL_PREFIXES) {
        if (name.substr(0, prefix.size()) == prefix) {
            return true;
        }
    }
    return false;
}

// How much of the depth of surface_relief a surface gets. Wood gets lumpy, and the straight edges of metal bend, also
// those of the rusty metal that most of the scenery of these maps is of.
constexpr float getReliefDepth(int index, bool isOfMetal) {
    const int id = index >= 0 ? MAPS[index].id : 0;
    const bool isMetalMap = id == 1401 || id == 1501 || id == 1701 || id == 1901 || id == 2001 || id == 2301;
    return isOfMetal || isMetalMap ? 0.36f : id == 701 ? 0.35f : 1.0f;
}

// The one that is loaded: an index into MAPS, or -1. The game sets it, any thread may read it.
inline std::atomic<int> s_current{-1};

// How much of Colony 6 is rebuilt, from 0 to 1. The game sets it, any thread may read it.
inline std::atomic<float> s_rebuilt{0.0f};

} // namespace maps
} // namespace monado
