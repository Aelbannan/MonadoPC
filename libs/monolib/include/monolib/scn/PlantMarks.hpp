#pragma once

// Billboards face the camera, so shadows that find the direction of a surface in the depth buffer would change with it.
// Those of the maps are drawn a second time instead, only into the alpha of the frame buffer, which the game does not
// use. There the shadows take them for a part of the ground. Only a host has such shadows.
namespace ml {

struct PlantMarkHost {
    // Clears the alpha. If it returns false, the other must not be called.
    bool (*begin)();
    // The next copy of the depth buffer for shadows has the marks with it.
    void (*end)();
    // After the shadows of a scene, which may not have needed the marks: they are not for the next scene.
    void (*forget)();
};

// Null for a host without them.
inline const PlantMarkHost* gpPlantMarkHost = nullptr;

} // namespace ml
