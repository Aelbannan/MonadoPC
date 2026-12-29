#pragma once

#include <atomic>
#include <iterator>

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
    {201, 50, 50, 0.0f, 0.75f, 0.3f, false, 1.0f, 1.0f, {}, 35}, // with glowing mushrooms and water, and several lamps on pale ground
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
    {2501, 50, 50, 0.0f, 0.75f, 0.3f, false, 1.0f, 1.0f, {}, 35},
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

// Whether most of the scenery is of metal.
constexpr bool isOfMetal(int index) {
    if (index < 0) {
        return false;
    }
    const int id = MAPS[index].id;
    return id == 1401 || id == 1501 || id == 1701 || id == 1901 || id == 2001 || id == 2301;
}

// How much of the depth of surface_relief the map gets. Wood gets lumpy, and the straight edges of metal bend.
constexpr float getReliefDepth(int index) {
    return isOfMetal(index) ? 0.36f : index >= 0 && MAPS[index].id == 701 ? 0.35f : 1.0f;
}

// The one that is loaded: an index into MAPS, or -1. The game sets it, any thread may read it.
inline std::atomic<int> s_current{-1};

// How much of Colony 6 is rebuilt, from 0 to 1. The game sets it, any thread may read it.
inline std::atomic<float> s_rebuilt{0.0f};

} // namespace maps
} // namespace monado
