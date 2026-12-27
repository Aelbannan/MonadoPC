#pragma once

#include <types.h>

// The Wii lights models at their vertices, and cuts off what gets brighter than white: the materials of characters
// multiply light and texture by 4. A host can do both better.
namespace ml {

// Before the draws of a model with lights of its own (true), and after them (false).
typedef void (*SetModelLightingFn)(bool isModel);

// Set by the host's GX. It decides by the settings whether there is anything to do.
inline SetModelLightingFn gpHostSetModelLighting = nullptr;

inline void setModelLighting(bool isModel) {
    if (gpHostSetModelLighting != nullptr) {
        gpHostSetModelLighting(isModel);
    }
}

} // namespace ml
