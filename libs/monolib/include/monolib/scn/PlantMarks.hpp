#pragma once

// Billboards face the camera, so shadows and the light of the lamps, which find the direction of a surface in the depth
// buffer, would change with it. Those of the maps are drawn a second time instead, only into the alpha of the frame
// buffer, which the game does not use. There they count as a part of the ground. Only a host has such shadows and lamps.
namespace ml {

// A mark also has how much of the light of the lamps the plant gets there, from 0 to 1: alphas above a half.
constexpr float getPlantMark(float light) { return 0.55f + 0.45f * light; }

// Plants are lighter than the ground, and would look like frost in all of its light. This is for the middle of one.
constexpr float PLANT_LIGHT = 0.6f;

// For plants without a mark for each height.
constexpr unsigned char getPlantMarkAlpha() {
    return static_cast<unsigned char>(getPlantMark(PLANT_LIGHT) * 255.0f + 0.5f);
}

struct PlantMarkHost {
    // Clears the alpha. If it returns false, the other must not be called.
    bool (*begin)();
    // The next copy of the depth buffer for shadows or lamps has the marks with it.
    void (*end)();
    // After the lamps, since what is drawn next can hide plants, and after the shadows of a scene. Neither may have
    // needed the marks.
    void (*forget)();
};

// Null for a host without them.
inline const PlantMarkHost* gpPlantMarkHost = nullptr;

} // namespace ml
