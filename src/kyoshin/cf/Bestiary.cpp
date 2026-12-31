// See Bestiary.hpp.

#include "kyoshin/cf/Bestiary.hpp"

#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CItem.hpp"
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/cf/TimeAttack.hpp"
#include "kyoshin/cf/object/CActorParam.hpp"
#include "kyoshin/plugin/ocBdat.hpp"
#include "monado/maps.hpp"
#include "monado/profiles.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CFileHandle.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CEventFile.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace cf {
namespace bestiary {

namespace {

using monado::bestiary::Item;
using monado::bestiary::Kind;

constexpr int kGroups = 5; // of enemies in a row of poplist: ene1ID to ene5ID
constexpr int kProceduralCave = 2501; // has the enemies of another map, and no file

monado::bestiary::State sState;
std::vector<Enemy> sEnemies;

int getByte(const BdatHeader* table, const char* column, int row) { return getBdatStringColumnValue(table, column, row).b; }
int getHalf(const BdatHeader* table, const char* column, int row) { return getBdatStringColumnValue(table, column, row).h; }

bool hasRow(const BdatHeader* table, int row) {
    const int first = static_cast<int>(CBdat::getRowBase(table));
    return row != 0 && row >= first && row < first + static_cast<int>(CBdat::getMaxRow(table));
}

BdatHeader* findTable(u8* file, const char* name, int map) {
    char text[32];
    std::snprintf(text, sizeof(text), "%s%04d", name, map);
    return CBdat::findTable(reinterpret_cast<BdatNameIndexHdr*>(file), text);
}

enum ItemKind { KIND_EQUIP, KIND_WEAPON, KIND_CRYSTAL, KIND_ARTS, KIND_UNIQUE_WEAPON, KIND_UNIQUE_EQUIP };

// The columns "<name>1" and "<name>1Per" to those of `count`, and the chance of all of them in "<name>_per"
Kind readKind(const BdatHeader* table, int row, ItemKind kind) {
    constexpr struct {
        const char* name;
        int count;
    } kColumns[] = {{"equip", 4}, {"wpn", 4}, {"crystal", 2}, {"arts", 8}, {"uni_wpn", 8}, {"uni_equip", 8}};
    char column[24];
    std::snprintf(column, sizeof(column), "%s_per", kColumns[kind].name);
    Kind result;
    result.percent = getByte(table, column, row);
    for (int i = 1; i <= kColumns[kind].count; i++) {
        std::snprintf(column, sizeof(column), "%s%d", kColumns[kind].name, i);
        const int id = getHalf(table, column, row);
        std::snprintf(column, sizeof(column), "%s%dPer", kColumns[kind].name, i);
        // All but crystals are rows of the same table
        result.items.push_back({id, kind == KIND_CRYSTAL ? 1 : 0, static_cast<double>(getByte(table, column, row))});
    }
    return result;
}

// In the order in which CItemFour tries the kinds
std::vector<Drop> readPair(const BdatHeader* table, int row, std::initializer_list<ItemKind> kinds) {
    std::vector<Kind> list;
    for (const ItemKind kind : kinds) {
        list.push_back(readKind(table, row, kind));
    }
    std::vector<Drop> drops;
    for (const Item& item : monado::bestiary::getPairChances(monado::bestiary::getDrawChances(list))) {
        drops.push_back({item.id, item.kind == 1, item.chance});
    }
    std::stable_sort(drops.begin(), drops.end(), [](const Drop& a, const Drop& b) { return a.chance > b.chance; });
    return drops;
}

// Those of a normal chest, or the one that is in all others
std::vector<Drop> readMaterials(const BdatHeader* table, int row, bool isNormalChest, bool isUnique) {
    const int ids[] = {getHalf(table, "materia1", row), getHalf(table, "materia2", row)};
    const int percent = getByte(table, "materia1Per", row);
    const auto chances = isNormalChest ? monado::bestiary::getMaterialChances(percent, getByte(table, "materia2Per", row), ids[0] != 0, ids[1] != 0)
                                       : monado::bestiary::getOneMaterialChances(percent, ids[0] != 0, ids[1] != 0, isUnique);
    std::vector<Drop> drops;
    for (int i = 0; i < 2; i++) {
        if (chances[i] > 0.0) {
            drops.push_back({ids[i], false, chances[i]});
        }
    }
    return drops;
}

// As in CfObjectEne::loadRow and CfObjectActor::notifyEntryUpdated
Spikes readSpikes(const BdatHeader* table, int row) {
    Spikes spikes;
    spikes.status = getByte(table, "spike_elem", row);
    if (spikes.status != 0) {
        spikes.type = getByte(table, "spike_type", row);
        spikes.range = getByte(table, "spike_range", row);
        spikes.damage = getByte(table, "spike_dmg", row) * 10;
        spikes.inflicted = getByte(table, "spike_state", row);
        spikes.isOnlyToppled = (getBdatStringColumnValue(table, "flag", row).w & CActorParam::ACTOR_FLAG_SPIKES) != 0;
    }
    return spikes;
}

bool isSame(const Enemy& a, const Enemy& b) {
    const auto areChancesSame = [](const monado::bestiary::ChestChances& x, const monado::bestiary::ChestChances& y) {
        return x.normal == y.normal && x.rare == y.rare && x.superRare == y.superRare;
    };
    return a.map == b.map && a.isUnique == b.isUnique && a.isPlaced == b.isPlaced && std::strcmp(getName(a), getName(b)) == 0 &&
           a.spikes == b.spikes && areChancesSame(a.alone, b.alone) && areChancesSame(a.inGroup, b.inGroup) &&
           a.normal == b.normal && a.rare == b.rare && a.superRare == b.superRare && a.hasMaterial == b.hasMaterial;
}

// `file` has been decoded
void addEnemies(std::vector<Enemy>& enemies, u8* file, int map) {
    const BdatHeader* table = findTable(file, "BTL_enelist", map);
    const BdatHeader* places = findTable(file, "poplist", map);
    const BdatHeader* normal = findTable(file, "drop_nmllist", map);
    const BdatHeader* rare = findTable(file, "drop_rarlist", map);
    const BdatHeader* superRare = findTable(file, "drop_sprlist", map);
    const int first = static_cast<int>(CBdat::getRowBase(table)), count = static_cast<int>(CBdat::getMaxRow(table));
    std::vector<Enemy> found(static_cast<size_t>(count));
    for (int i = 0; i < count; i++) {
        const int row = first + i;
        Enemy& enemy = found[static_cast<size_t>(i)];
        enemy.rows = {static_cast<u16>(row)};
        enemy.map = map;
        enemy.isUnique = getByte(table, "named", row) == 2;
        enemy.spikes = readSpikes(table, row);
        const int lists[] = {getByte(table, "drop_nml", row), getByte(table, "drop_rar", row), getByte(table, "drop_spr", row)};
        // As in CItemFour::rollEnemyBox
        std::vector<Drop> material;
        if (hasRow(normal, lists[0])) {
            enemy.normal = readMaterials(normal, lists[0], true, enemy.isUnique);
            material = readMaterials(normal, lists[0], false, enemy.isUnique);
            enemy.hasMaterial = !material.empty();
        }
        if (hasRow(rare, lists[1])) {
            enemy.rare = readPair(rare, lists[1], {KIND_EQUIP, KIND_WEAPON, KIND_CRYSTAL, KIND_ARTS});
            if (!enemy.rare.empty()) enemy.rare.insert(enemy.rare.begin(), material.begin(), material.end());
        }
        if (hasRow(superRare, lists[2])) {
            enemy.superRare = readPair(superRare, lists[2], {KIND_ARTS, KIND_WEAPON, KIND_UNIQUE_WEAPON, KIND_UNIQUE_EQUIP});
        }
        for (const bool isGroup : {false, true}) {
            (isGroup ? enemy.inGroup : enemy.alone) = monado::bestiary::getChestChances(
                getByte(table, "drop_nml_per", row), getByte(table, "drop_rar_per", row), getByte(table, "drop_spr_per", row),
                !enemy.normal.empty(), !enemy.rare.empty(), !enemy.superRare.empty(), isGroup);
        }
    }

    const int firstPlace = static_cast<int>(CBdat::getRowBase(places)), placeCount = static_cast<int>(CBdat::getMaxRow(places));
    for (int place = firstPlace; place < firstPlace + placeCount; place++) {
        for (int group = 1; group <= kGroups; group++) {
            char column[16];
            std::snprintf(column, sizeof(column), "ene%dID", group);
            const int row = getHalf(places, column, place);
            if (!hasRow(table, row)) {
                continue;
            }
            Enemy& enemy = found[static_cast<size_t>(row - first)];
            std::snprintf(column, sizeof(column), "ene%dLv", group);
            const int level = std::max(getByte(table, "lv", row) + getBdatStringColumnValue(places, column, place).sb, 1);
            enemy.lowestLevel = enemy.isPlaced ? std::min(enemy.lowestLevel, level) : level;
            enemy.highestLevel = std::max(enemy.highestLevel, level);
            enemy.isPlaced = true;
            // Only the first group has it, as in CfPopManager
            if (const int flag = group == 1 ? getByte(places, "NAMED_FLG", place) : 0) {
                enemy.namedFlags.push_back(static_cast<u16>(flag));
            }
        }
    }

    const auto begin = static_cast<std::ptrdiff_t>(enemies.size());
    for (Enemy& enemy : found) {
        const char* name = getName(enemy);
        if (name == nullptr || *name == '\0') {
            continue;
        }
        if (!enemy.isPlaced) {
            enemy.lowestLevel = enemy.highestLevel = getByte(table, "lv", enemy.rows[0]);
        }
        const auto same = std::find_if(enemies.begin() + begin, enemies.end(), [&](const Enemy& other) { return isSame(enemy, other); });
        if (same == enemies.end()) {
            enemies.push_back(std::move(enemy));
            continue;
        }
        same->rows.push_back(enemy.rows[0]);
        same->namedFlags.insert(same->namedFlags.end(), enemy.namedFlags.begin(), enemy.namedFlags.end());
        same->lowestLevel = std::min(same->lowestLevel, enemy.lowestLevel);
        same->highestLevel = std::max(same->highestLevel, enemy.highestLevel);
    }
    std::stable_sort(enemies.begin() + begin, enemies.end(),
                     [](const Enemy& a, const Enemy& b) { return a.lowestLevel < b.lowestLevel; });
}

} // namespace

bool isEnabled() { return monado::profiles::isEnhanced(); }

const monado::bestiary::State& getState() { return sState; }
void setState(const monado::bestiary::State& state) { sState = state; }

void recordDefeat(u32 row) {
    if (isEnabled() && !time_attack::isActive()) { // a challenge leaves nothing behind
        monado::bestiary::add(sState, static_cast<int>(row));
    }
}

const std::vector<Enemy>& Catalogue::getEnemies() { return sEnemies; }

bool Catalogue::isLoaded() const { return !sEnemies.empty(); }

void Catalogue::load(IWorkEvent* page) {
    mPage = page;
    mMap = 0;
    mEnemies.clear();
    readNext();
}

void Catalogue::readNext() {
    while (mMap < monado::maps::MAP_COUNT && monado::maps::MAPS[mMap].id == kProceduralCave) {
        mMap++;
    }
    if (isLoaded()) { // the page of another player was faster
        mEnemies.clear();
    } else if (mMap == monado::maps::MAP_COUNT) {
        sEnemies = std::move(mEnemies);
    } else {
        ml::FixStr<64> path;
        path.format("mapbdat/jp/bdat_ma%04d.bin", monado::maps::MAPS[mMap].id);
        mFile = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), path.c_str(), mPage, 0, 0);
    }
}

bool Catalogue::attach(CEventFile* event) {
    if (mFile == nullptr || event->mFileHandle != mFile) {
        return false;
    }
    u8* data = event->mResult == CBM_DONE ? mFile->getData() : nullptr; // else it goes with the handle
    mFile = nullptr;
    if (data != nullptr) {
        CBdat::decodeEntries(reinterpret_cast<BdatNameIndexHdr*>(data));
        addEnemies(mEnemies, data, monado::maps::MAPS[mMap].id);
        mtl::MemManager::deallocate(data);
    }
    mMap++;
    readNext();
    return true;
}

void Catalogue::release() { closeFileHandle(&mFile); }

bool isUnlocked(const Enemy& enemy) {
    return std::any_of(enemy.rows.begin(), enemy.rows.end(), [](u16 row) { return monado::bestiary::has(sState, row); });
}

void recordNamedDefeats() {
    for (const Enemy& enemy : sEnemies) {
        if (std::any_of(enemy.namedFlags.begin(), enemy.namedFlags.end(), [](u16 flag) { return getGameFlag(flag + FLAG_NAMED) != 0; })) {
            monado::bestiary::add(sState, enemy.rows[0]);
        }
    }
}

const char* getName(const Enemy& enemy) { return getBdatStringColumnValue(CfBdat::getBtlEneList(), "name", enemy.rows[0]).str; }

const char* getResource(const Enemy& enemy) { return getBdatStringColumnValue(CfBdat::getBtlEneList(), "resource", enemy.rows[0]).str; }

// The pictures are those of CItemBoxGrid
ItemLook getItemLook(const Enemy& enemy, const Drop& drop) {
    ItemLook look;
    if (!drop.isCrystal) {
        const BdatHeader* items = CfBdat::spItmItemListFileData;
        look.name = BuildItemNameStr(static_cast<u32>(drop.item));
        look.plate = static_cast<u16>(getHalf(items, "icon_base", drop.item));
        look.icon = static_cast<u16>(getHalf(items, "icon", drop.item));
        return look;
    }
    constexpr u16 kFirstPlate = 0x144, kCrystalPlate = 0x155; // for a cylinder of fire, and for every crystal
    constexpr u16 kCrystal = 0x191, kCylinder = 0x19C; // of rank 1. That of rank 5 is the first
    const BdatHeader* table = CfBdat::spItmDropCrystalListFileData;
    const int rank = getByte(table, "rank", drop.item), cylinder = getByte(table, "cylinder", drop.item);
    ml::FixStr<64> name;
    buildCrystalName(name, ITEM_STATE_DROP, rank, enemy.rows[0], getByte(table, "atr_type", drop.item),
                     cylinder, getByte(table, "skill1", drop.item));
    look.name = name.c_str();
    look.icon = static_cast<u16>((cylinder != 0 ? kCylinder : kCrystal) + 1 - std::clamp(rank, 1, 5));
    for (const char* column : {"skill1", "skill2"}) {
        if (const int skill = getByte(table, column, drop.item)) {
            const BdatHeader* skills = CfBdat::spBtlSkillListFileData;
            look.gems.push_back({getBdatStringColumnValue(skills, "name", skill).str, getByte(skills, "atr_type", skill)});
        }
    }
    if (cylinder == 0) {
        look.plate = kCrystalPlate;
        return look;
    }
    const auto isElement = [](int element) { return element >= ELEMENT_FIRE && element <= ELEMENT_EARTH; };
    int element = getByte(table, "atr_type", drop.item);
    if (!isElement(element) && !look.gems.empty()) element = look.gems[0].element; // one of no single element
    if (isElement(element)) look.plate = static_cast<u16>(kFirstPlate + element - ELEMENT_FIRE);
    return look;
}

} // namespace bestiary
} // namespace cf
