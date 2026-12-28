#pragma once

#include "monado/lamp_view.hpp"
#include "monolib/scn/DepthView.hpp"

// The light of a map's lamps on its scenery. Only a host has it: it needs a copy of the picture.
namespace ml {

struct SceneryLampHost {
    // Sets `distance` and `angle` to the factors of a GXLightObj.
    void (*getFactors)(const void* light, monado::Lamp& lamp);
    // Lights everything that is in the picture so far. Changes nothing of GX.
    void (*draw)(const DepthView& picture, const monado::LampView& view);
};

// Null for a host without it.
inline const SceneryLampHost* gpSceneryLampHost = nullptr;

} // namespace ml
