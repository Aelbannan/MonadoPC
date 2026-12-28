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

// Whether scenery_lamps is made for the map: its lamps are where the painted light of the scenery comes from.
constexpr bool hasSceneryLamps(int index) { return index >= 0 && (MAPS[index].id == 402 || MAPS[index].id == 701); }

// How much darker it is inside the map together with its lamps, in percent, for them to stand out.
constexpr int getLampDarkness(int index) {
    return index < 0 ? 0 : MAPS[index].id == 402 ? 30 : MAPS[index].id == 701 ? 25 : 0;
}

// How much more light the lamps of the map give right next to them, in multiples of theirs. The game's reach far and are
// even, where the painted light has bright spots.
constexpr float getCloseLight(int index) {
    return index < 0 ? 0.0f : MAPS[index].id == 402 ? 5.0f : MAPS[index].id == 701 ? 2.0f : 0.0f;
}

// How much is left of the hue of the lamps on the scenery: their colors are made for characters, and the scenery is
// painted in them already. The painted light of the mine is close to white next to its lamps.
constexpr float getLampHue(int index) { return index >= 0 && MAPS[index].id == 402 ? 0.5f : 0.75f; }
constexpr float getCloseWhite(int index) { return index >= 0 && MAPS[index].id == 402 ? 0.8f : 0.3f; }

// Whether the sky shines into what the game has as indoors, so that it gets dark there at night.
constexpr bool isIndoorsOpen(int index) { return index >= 0 && MAPS[index].id == 701; }

// The one that is loaded: an index into MAPS, or -1. The game sets it, any thread may read it.
inline std::atomic<int> s_current{-1};

} // namespace maps
} // namespace monado
