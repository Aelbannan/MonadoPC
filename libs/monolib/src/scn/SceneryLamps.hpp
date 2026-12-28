#pragma once

#include "monolib/scn/DepthView.hpp"

class CScn;
class CScnItemModelNw4r;

// PC version. On the Wii the lamps of a map only light the characters and objects near them; the scenery has painted
// light instead.
namespace scenery_lamps {

// Draw priority of what the lamps light: the map and its parts. All else has a higher one, and gets the light of the
// lamps from the game.
enum { PRIORITY_SCENERY = 64 };

// The map whose lamps these are, null before it is freed. It gets PRIORITY_SCENERY.
void setMap(CScnItemModelNw4r* map);
// Whether the scene has any. False while the setting is off, and while a cutscene shows another map in the place of
// this one: that keeps its painted light.
bool areOn(CScn* scene);
// Lights what is drawn so far, which should be only the scenery.
void draw(CScn* scene, const ml::DepthView& picture);

} // namespace scenery_lamps
