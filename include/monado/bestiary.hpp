#pragma once

// Bestiary of Enhanced profiles: which enemies have been beaten, as it is in the save (enhanced_save.hpp), and what the
// chances in the game's drop tables come to. The game itself draws in CItem.cpp (rollEnemyDrop, CItemFour::roll...).

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace monado {
namespace bestiary {

constexpr int kMaxRows = 4096; // of BTL_enelist, which has 2700. A row is one enemy on one map

using State = std::bitset<kMaxRows>;

inline bool isEmpty(const State& state) { return state.none(); }

inline void add(State& state, int row) {
    if (row > 0 && row < kMaxRows) {
        state.set(static_cast<size_t>(row));
    }
}

inline bool has(const State& state, int row) { return row > 0 && row < kMaxRows && state.test(static_cast<size_t>(row)); }

// The rows, in ascending order
inline std::string writeJson(const State& state) {
    std::string json = "[";
    for (int row = 0; row < kMaxRows; row++) {
        if (state.test(static_cast<size_t>(row))) {
            json += (json.size() > 1 ? "," : "") + std::to_string(row);
        }
    }
    return json + "]";
}

// `state` changes only on success
inline bool parseJson(const std::string& json, State& state) {
    if (json.size() < 2 || json.front() != '[' || json.back() != ']') {
        return false;
    }
    State result;
    const size_t end = json.size() - 1;
    for (size_t at = 1; at < end; at++) { // over the comma
        int row = 0;
        const size_t start = at;
        for (; at < end && json[at] >= '0' && json[at] <= '9'; at++) {
            row = row * 10 + (json[at] - '0');
            if (row >= kMaxRows) {
                return false;
            }
        }
        if (at == start || row == 0 || (at < end && (json[at] != ',' || at + 1 == end))) {
            return false;
        }
        result.set(static_cast<size_t>(row));
    }
    state = result;
    return true;
}

// All chances below are from 0 to 1.

inline double toChance(int percent) { return std::clamp(percent, 0, 100) / 100.0; }

struct ChestChances {
    double normal = 0.0, rare = 0.0, superRare = 0.0;
};

// The best chest is drawn first. For the last enemy of a group the chance of the super rare one is three times as high,
// and the rare one is certain. A list that is missing still takes its share, but leaves no chest. Without skills.
inline ChestChances getChestChances(int normal, int rare, int superRare, bool hasNormal, bool hasRare, bool hasSuperRare,
                                    bool isGroup) {
    const double best = toChance(isGroup ? superRare * 3 : superRare);
    const double second = isGroup && rare != 0 ? 1.0 : toChance(rare);
    return {hasNormal ? (1.0 - best) * (1.0 - second) * toChance(normal) : 0.0, hasRare ? (1.0 - best) * second : 0.0,
            hasSuperRare ? best : 0.0};
}

// Of the two materials in a normal chest: the second one is certain when the first is not drawn.
inline std::array<double, 2> getMaterialChances(int first, int second, bool hasFirst, bool hasSecond) {
    const double a = hasFirst ? toChance(first) : 0.0;
    return {a, hasSecond ? (1.0 - a) + a * toChance(second) : 0.0};
}

// Rare and super rare chests have one of the materials as well: the first one, but of a unique monster only with its chance.
inline std::array<double, 2> getOneMaterialChances(int first, bool hasFirst, bool hasSecond, bool isUnique) {
    const double a = !hasFirst ? 0.0 : isUnique ? toChance(first) : 1.0;
    return {a, hasSecond ? 1.0 - a : 0.0};
}

struct Item {
    int id = 0;
    int kind = 0; // items of different kinds are rows of different tables, and may have the same id
    double chance = 0.0; // here in percent, as in the table
};

struct Kind {
    int percent = 0;
    std::vector<Item> items; // in the order of the table
};

// One draw from a rare or super rare list: a kind, then an item of it, each the first of its row that is drawn. The kinds are
// tried up to 100 times, then it is the first one. When no item is drawn it begins anew. Items that stand there twice become one, and those that cannot come are left out.
inline std::vector<Item> getDrawChances(const std::vector<Kind>& kinds) {
    std::vector<Item> result;
    double miss = 1.0; // that a try draws no kind
    for (const Kind& kind : kinds) {
        miss *= 1.0 - toChance(kind.percent);
    }
    const double allMiss = std::pow(miss, 100.0), tries = miss < 1.0 ? (1.0 - allMiss) / (1.0 - miss) : 0.0;
    double left = 1.0, sum = 0.0;
    for (size_t i = 0; i < kinds.size(); i++) {
        const double chance = toChance(kinds[i].percent);
        double rest = left * chance * tries + (i == 0 ? allMiss : 0.0);
        left *= 1.0 - chance;
        for (const Item& item : kinds[i].items) {
            const double part = item.id != 0 ? rest * toChance(static_cast<int>(item.chance)) : 0.0;
            if (part <= 0.0) {
                continue;
            }
            rest -= part;
            sum += part;
            const auto same = std::find_if(result.begin(), result.end(),
                                           [&](const Item& other) { return other.id == item.id && other.kind == item.kind; });
            if (same != result.end()) {
                same->chance += part;
            } else {
                result.push_back({item.id, item.kind, part});
            }
        }
    }
    for (Item& item : result) {
        item.chance /= sum;
    }
    return result;
}

// From the chances of one draw to those of being in a chest with two. These never have the same id, whatever their kinds.
inline std::vector<Item> getPairChances(const std::vector<Item>& draw) {
    std::vector<Item> result = draw;
    for (size_t i = 0; i < draw.size(); i++) {
        for (const Item& first : draw) {
            if (first.id == draw[i].id) {
                continue;
            }
            double others = 0.0; // what can come after that one
            for (const Item& second : draw) {
                others += second.id != first.id ? second.chance : 0.0;
            }
            result[i].chance += first.chance * draw[i].chance / others;
        }
    }
    return result;
}

} // namespace bestiary
} // namespace monado
