#pragma once

// Sets of graphics settings that the player picks with one button. Their values are in a table at the top of
// src/monado/config/graphics_presets.cpp.

#include "config.hpp"

namespace monado {
namespace config {

constexpr int GRAPHICS_PRESET_COUNT = 4;

const char* getGraphicsPresetName(int preset);
// Leaves the settings alone that are not in the table. False if the table has a mistake.
bool applyGraphicsPreset(Config& config, int preset);
// Which preset has the values of `config`, or -1. Nothing else remembers what the player picked: when a preset gets
// other values, they keep the ones that they have.
int findGraphicsPreset(const Config& config);
// Like change(), for all settings of the preset.
bool changeToGraphicsPreset(int preset);

} // namespace config
} // namespace monado
