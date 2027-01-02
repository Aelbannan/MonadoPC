#pragma once

// PC version (Enhanced mode): the list under the chain counter of what the last art of a chain has earned for the party
// gauge (ChainFuelRules.hpp). It stays until the next art begins, and goes away soon after the chain. CMenuPTGauge has it
// drawn.

#include "kyoshin/cf/chain/ChainFuelRules.hpp"

#include <types.h>

#include <vector>

namespace chain_fuel_list {

struct Row {
    cf::chain_fuel::Source source;
    s32 points;
    int age = 0; // frames
};

void clear();
void add(cf::chain_fuel::Source source, s32 points);
const wchar_t* getLabel(cf::chain_fuel::Source source);
const std::vector<Row>& getRows();

// During the whole chain, also before the first row. Messages in this place wait meanwhile.
bool isOpen();

void update(); // once per frame of the logic
void draw();

} // namespace chain_fuel_list
