#pragma once

#include <types.h>
#include <cstring>
#include "monado/maps.hpp"

// The Wii lights models at their vertices, and cuts off what gets brighter than white: the materials of characters
// multiply light and texture by 4. A host can do both better.
namespace ml {

// What the next draws are.
enum class LitDraws {
    OTHER,
    MODEL,   // with lights of its own
    METAL_MODEL, // the same, and of metal
    GLOWING_METAL_MODEL, // the same, with lines on which energy runs along
    SCENERY, // with the lights of the scene
    METAL_SCENERY, // the same, and of metal
};

// Before such draws, and with OTHER after them.
typedef void (*SetModelLightingFn)(LitDraws draws);

// Set by the host's GX. It decides by the settings whether there is anything to do.
inline SetModelLightingFn gpHostSetModelLighting = nullptr;

inline LitDraws gLitDraws = LitDraws::OTHER; // what the draws are now

inline void setModelLighting(LitDraws draws) {
    gLitDraws = draws;
    if (gpHostSetModelLighting != nullptr) {
        gpHostSetModelLighting(draws);
    }
}

// Before each material of scenery, with the name of its first texture or null: that one is of the surface itself, the
// others are light and dirt on it. Does nothing for other draws.
inline void setSceneryTexture(const char* name) {
    if (gLitDraws != LitDraws::SCENERY && gLitDraws != LitDraws::METAL_SCENERY) {
        return;
    }
    const bool isOfMetal = name != nullptr && monado::maps::isOfMetal(monado::maps::s_current, name);
    const LitDraws draws = isOfMetal ? LitDraws::METAL_SCENERY : LitDraws::SCENERY;
    if (draws != gLitDraws) {
        setModelLighting(draws);
    }
}

// Before each material of a model. `getTexture` gives the name of its texture with a number. Does nothing unless the model
// is of metal: only Mechon with a face have such lines, and the light on them is a texture of its own.
template <typename T>
inline void setModelTextures(u32 count, const T& getTexture) {
    if (gLitDraws != LitDraws::METAL_MODEL && gLitDraws != LitDraws::GLOWING_METAL_MODEL) {
        return;
    }
    LitDraws draws = LitDraws::METAL_MODEL;
    for (u32 i = 0; i < count; i++) {
        const char* name = getTexture(i);
        if (name != nullptr && std::strstr(name, "_glow") != nullptr) {
            draws = LitDraws::GLOWING_METAL_MODEL;
        }
    }
    if (draws != gLitDraws) {
        setModelLighting(draws);
    }
}

// Which way is up for the camera, before the scene is drawn: walls are treated differently from the ground.
typedef void (*SetViewUpFn)(f32 x, f32 y, f32 z);

inline SetViewUpFn gpHostSetViewUp = nullptr;

// Before a METAL_MODEL: what is in this ball in view space is of something else. A radius of 0 for none.
inline void (*gpHostSetDullBall)(f32 x, f32 y, f32 z, f32 radius) = nullptr;

} // namespace ml
