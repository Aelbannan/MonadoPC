#pragma once

#include <types.h>
#include <vector>
#include "monolib/scn/DepthView.hpp"

class CScn;
class CScnItemModelNw4r;

// PC version. Draws the lakes, rivers and seas of a map anew, in the place of the game's scrolling textures. Only with
// better_water, see config::getBetterWater.
namespace better_water {

// The map whose water this is, null before it is freed. `id` is that of its files, 402 for ma0402.
void setMap(CScnItemModelNw4r* map, int id = 0);
// Whether it rains. Then drops make rings on the water. That comes and goes slowly, if not `now`.
void setRain(bool rains, bool now);
// Moves the waves on, once for each update of the game.
void update();
// The currents that the rivers are drawn with, along x and z in meters a second, one pair for each kind and picture.
std::vector<f32> getRiverCurrents();

// While one of these exists, the game draws the scenery without water that it has as part of the ground.
class OpaquePass {
public:
    explicit OpaquePass(CScn* scene);
    ~OpaquePass();
    OpaquePass(const OpaquePass&) = delete;
    OpaquePass& operator=(const OpaquePass&) = delete;
};

// While one of these exists, what the game draws of the water is replaced.
class Replacement {
public:
    Replacement(CScn* scene, const ml::DepthView& picture);
    ~Replacement();
    Replacement(const Replacement&) = delete;
    Replacement& operator=(const Replacement&) = delete;
};

} // namespace better_water
