#pragma once

#include <types.h>

// The Wii lights models at their vertices, and cuts off what gets brighter than white: the materials of characters
// multiply light and texture by 4. A host can do both better.
namespace ml {

// What the next draws are.
enum class LitDraws {
    OTHER,
    MODEL,   // with lights of its own
    METAL_MODEL, // the same, and of metal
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

// Which way is up for the camera, before the scene is drawn: walls are treated differently from the ground.
typedef void (*SetViewUpFn)(f32 x, f32 y, f32 z);

inline SetViewUpFn gpHostSetViewUp = nullptr;

// Before a METAL_MODEL: what is in this ball in view space is of something else. A radius of 0 for none.
inline void (*gpHostSetDullBall)(f32 x, f32 y, f32 z, f32 radius) = nullptr;

} // namespace ml
