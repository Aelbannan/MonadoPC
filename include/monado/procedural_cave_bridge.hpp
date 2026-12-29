#pragma once

// Plain-C++ bridge between the ImGui settings window (window thread, Aurora headers)
// and the procedural cave runtime/generator (game thread, Wii SDK headers).
// Must stay free of both Aurora and Wii SDK headers.

#include <cstdint>
#include <string>
#include <vector>

namespace monado {
namespace procedural_cave_bridge {

struct CaveMapLandmark {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint8_t category = 0; // 0 = Landmark, 2 = Area
    std::string name;
};

struct CaveMapPreview {
    uint32_t seed = 0;
    int gridW = 0;
    int gridD = 0;
    float originX = 0.0f;
    float originZ = 0.0f;
    float cellSize = 2.0f;
    float exitX = 0.0f;
    float exitZ = 0.0f;
    uint32_t roomCount = 0;
    uint32_t vertCount = 0;
    uint32_t triCount = 0;
    std::vector<uint8_t> open;
    std::vector<uint8_t> wallDist;
    std::vector<CaveMapLandmark> landmarks;
};

// Generates a lightweight map preview for the given seed (safe to call on the UI thread).
CaveMapPreview generatePreview(uint32_t seed);

// Called from the UI thread when the user clicks "Teleport to Procedural Cave".
void requestTeleport(uint32_t seed);

// Polled on the game thread each field frame; returns true and outputs the requested seed once.
bool consumeTeleport(uint32_t* outSeed);

} // namespace procedural_cave_bridge
} // namespace monado
