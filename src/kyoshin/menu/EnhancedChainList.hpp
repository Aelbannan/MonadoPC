#pragma once

// PC version (Enhanced mode): the list under the chain counter with the chance that the chain goes on after this turn, what
// has raised or lowered it, and what the last art has earned for the party gauge (EnhancedChainRules.hpp). That stays until the next
// art begins, and the list goes away soon after the chain. CMenuPTGauge has it drawn.

#include "kyoshin/cf/chain/EnhancedChainRules.hpp"

#include <types.h>

#include <vector>

namespace enhanced_chain_list {

struct Row {
    cf::enhanced_chain::Source source;
    s32 points;
    int age = 0; // frames
};

void clear();
void setChance(s32 chance, std::vector<Row> bonuses); // a chance of -1 is not shown
void clearGains();
void addGain(cf::enhanced_chain::Source source, s32 points);

const wchar_t* getLabel(cf::enhanced_chain::Source source);
s32 getChance();
const std::vector<Row>& getBonuses();
const std::vector<Row>& getGains();

// During the whole chain, also before the first row. Messages in this place wait meanwhile.
bool isOpen();

void update(); // once per frame of the logic
void draw();

} // namespace enhanced_chain_list
