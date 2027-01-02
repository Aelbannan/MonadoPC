#pragma once

#include "monolib/math/CCol3.hpp"
#include "monolib/math/CVec3.hpp"
#include "monolib/scn/DepthView.hpp"
#include "monolib/scn/SceneryGlows.hpp"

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
// Finds the lamps for the `draw` of this frame. False if none is in the picture: then it needs no takePicture().
bool find(CScn* scene, const ml::DepthView& picture);
// Takes what is drawn so far, which should be only the scenery, for `draw`.
void takePicture();
// Adds the light of the lamps to that. Needed after every `find`: it also ends the shadows of lamps that are gone.
void draw(CScn* scene, const ml::DepthView& picture);
// Draws the characters near the strongest lamps into their shadow maps, before `draw` of the same frame. Leaves as much
// of GX changed as drawShadowMap.
void drawCharacterMaps(CScn* scene);
// Draws one of the shadow maps of the strongest lamps, for the next frames. Only one: they hardly change, and all of them
// in each frame would be a lot of drawing. Leaves the projection, the viewport and the scissor of GX changed.
void drawShadowMap(CScn* scene);

// The light of all glowing things near a place that the game has no lights for, together: its color there and the
// direction to it. False if there is none.
bool getGlowLight(const ml::CVec3& place, int second, ml::CCol3* color, ml::CVec3* toLight);

// How close a place is to a lamp, 0 to 1, as the scenery around it gets darker.
f32 getLampCloseness(const ml::CVec3& place);

// Soft omnidirectional ambient bounce from nearby lit lamps and glowing surfaces, for model cohesion.
// On outdoor maps, scaled by night share so daytime lighting is unaffected.
ml::CCol3 getAmbientBounce(const ml::CVec3& place, bool isIndoors, int second);

// How bright the strongest lamp with shadows shines on that place, on the scale of the colors of lights. 0 if there is none.
f32 getShadowLampLight(const ml::CVec3& place);

} // namespace scenery_lamps
