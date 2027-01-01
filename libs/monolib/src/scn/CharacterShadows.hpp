#pragma once

#include <functional>
#include "monolib/math/CMat34.hpp"
#include "monolib/scn/CharacterShadowsMath.hpp"
#include "monolib/scn/DepthView.hpp"

class CScn;
class CScnItemModel;
class CScnItemModelNw4r;
class CLight;

// PC version. Shadows with the real shape of the characters, onto what is drawn so far. Nothing happens while the
// setting is off. Leaves the projection, the viewport and the scissor of GX changed.
void drawCharacterShadows(CScn* scene, const ml::DepthView& picture);
// How much of the model's shadow that has drawn, from 0 to 1. The rest is for its round one.
f32 getRealShadowShare(const CScnItemModel* model);

// What the shadows of the scenery (SceneryShadows.hpp) and the reflections of water (Water.hpp) need too:

enum class ViewUse { SHADOW, OPAQUE_SHADOW /* without what is half transparent */, REFLECTION };
// Draws it into a shadow map or a reflection with that view. Several take matrices one after the other, getMatrixSpace() each, and GX
// has to be done with them before the next map. False if there is no room.
bool drawFromView(CScnItemModelNw4r* model, const ml::CMat34& view, u32 firstMatrix, ViewUse use);
u32 getMatrixSpace(const CScnItemModelNw4r* model);
bool isDrawnInScene(const CScnItemModel* model);
bool isCarried(const CScnItemModel* model);

// The place of its feet. CScnItemModel::mPos is at the hips, and stays behind while the model is out of view.
ml::CVec3 getFeet(const CScnItemModel* model);
// Calls it for each model that this one carries.
void forEachCarried(const CScnItemModel* model, const std::function<void(CScnItemModel*)>& function);
// The direction towards a directional light, for its shadows. See limitSlant.
character_shadows::Vector getShadowDirection(const CScn* scene, const CLight& light);
// The direction towards the brightest directional light that the game shines on the model, and how bright that is. False
// if there is none.
bool findShadowLight(const CScnItemModel* model, character_shadows::Vector* toLight, f32* brightness = nullptr);
