#pragma once

#include "monado/lamp_view.hpp"
#include "monolib/scn/DepthView.hpp"

// The light of a map's lamps on its scenery. Only a host has it: it needs a copy of the picture.
namespace ml {

struct SceneryLampHost {
    // Sets `distance` and `angle` to the factors of a GXLightObj.
    void (*getFactors)(const void* light, monado::Lamp& lamp);
    // Whether `draw` would light anything in that picture. Of the view it only needs the lamps.
    bool (*areInView)(const DepthView& picture, const monado::LampView& view);
    // Takes the picture that the next `draw` lights. False if there is none.
    bool (*takePicture)();
    // Lights everything that was in the picture then. Changes nothing of GX.
    void (*draw)(const DepthView& picture, const monado::LampView& view);
    // What is drawn between these goes into a shadow map, for every `draw` after it. If the first returns false, the
    // second must not be called. The caller sets the projection, and afterwards everything of GX that it needs.
    bool (*beginShadow)();
    void (*endShadow)(uint32_t layer);
};

// Null for a host without it.
inline const SceneryLampHost* gpSceneryLampHost = nullptr;

} // namespace ml
