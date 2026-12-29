#pragma once

#include <types.h>

// The Wii lights models at their vertices, and cuts off what gets brighter than white: the materials of characters
// multiply light and texture by 4. A host can do both better.
namespace ml {

// What the next draws are.
enum class LitDraws {
    OTHER,
    MODEL,   // with lights of its own
    SCENERY, // with the lights of the scene
};

// Before such draws, and with OTHER after them.
typedef void (*SetModelLightingFn)(LitDraws draws);

// Set by the host's GX. It decides by the settings whether there is anything to do.
inline SetModelLightingFn gpHostSetModelLighting = nullptr;

inline void setModelLighting(LitDraws draws) {
    if (gpHostSetModelLighting != nullptr) {
        gpHostSetModelLighting(draws);
    }
}

} // namespace ml
