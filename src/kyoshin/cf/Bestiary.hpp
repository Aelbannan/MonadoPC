#pragma once

#include <types.h>

#include "monado/bestiary.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <memory>
#include <string>
#include <vector>

class CFileHandle;

namespace cf {

// PC version: the Bestiary of Enhanced profiles, a page of the main menu (CMenuBestiary) with what the tables of the game
// have about each enemy that has been beaten. Which ones those are is part of the save (enhanced_save.hpp).
namespace bestiary {

bool isEnabled();

const monado::bestiary::State& getState();
void setState(const monado::bestiary::State& state);

// An enemy was beaten. `row` is that of BTL_enelist.
void recordDefeat(u32 row);

struct Drop {
    int item = 0; // row of ITM_itemlist, for a crystal of ITM_dropcrystallist
    bool isCrystal = false;
    double chance = 0.0; // of being in such a chest

    bool operator==(const Drop& other) const { return item == other.item && isCrystal == other.isCrystal && chance == other.chance; }
};

struct Spikes {
    int status = 0; // a BattleStatus, 0: none
    int type = 0; // 1: against those who attack, 2: an aura against those who are near, 3: both
    int range = 0; // in meters
    int damage = 0;
    int inflicted = 0; // row of BTL_bufflist
    bool isOnlyToppled = false;

    bool operator==(const Spikes& other) const {
        return status == other.status && type == other.type && range == other.range && damage == other.damage &&
               inflicted == other.inflicted && isOnlyToppled == other.isOnlyToppled;
    }
};

// Those of a map that share a name and everything below but the level
struct Enemy {
    std::vector<u16> rows; // of BTL_enelist
    std::vector<u16> namedFlags; // NAMED_FLG of the places where they are
    int map = 0; // as in monado::maps::MAPS
    int lowestLevel = 0, highestLevel = 0;
    bool isUnique = false;
    bool isPlaced = false; // on the map, and not only brought there by a script
    Spikes spikes;
    monado::bestiary::ChestChances alone, inGroup;
    std::vector<Drop> normal, rare, superRare;
    bool hasMaterial = false; // rare and super rare chests have one as well, and the latter also a rare item
};

// The enemies of all maps, by map and level. The game only has the tables of the map that it is on, so this reads those of
// the others once, one after the other. It is the same for every save.
class Catalogue {
public:
    void load(IWorkEvent* page);
    bool attach(CEventFile* event); // whether it was a file of this
    bool isLoaded() const;
    void release();
    static const std::vector<Enemy>& getEnemies(); // empty until one is loaded

private:
    void readNext();

    IWorkEvent* mPage = nullptr;
    CFileHandle* mFile = nullptr;
    int mMap = 0; // place in monado::maps::MAPS
    std::vector<Enemy> mEnemies;
};

bool isUnlocked(const Enemy& enemy);
// Unique monsters that were beaten before there was a bestiary: the game remembers those itself.
void recordNamedDefeats();

const char* getName(const Enemy& enemy);
const char* getResource(const Enemy& enemy); // the name of its model

struct Gem {
    const char* name = "";
    int element = 0; // a cf::Element
};
// How the game shows an item. The pictures are rows of SYS_filelist, 0: none
struct ItemLook {
    std::string name;
    u16 plate = 0, icon = 0; // the picture and what is behind it
    std::vector<Gem> gems; // of a crystal: many differ only in those
};
ItemLook getItemLook(const Enemy& enemy, const Drop& drop);

} // namespace bestiary
} // namespace cf
