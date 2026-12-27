#pragma once

#include "monolib/scn/DepthView.hpp"

class CScn;
class CScnItemModel;

// PC version. Shadows with the real shape of the characters, onto what is drawn so far. Nothing happens while the
// setting is off. Leaves the projection, the viewport and the scissor of GX changed.
void drawCharacterShadows(CScn* scene, const ml::DepthView& picture);
// How much of the model's shadow that has drawn, from 0 to 1. The rest is for its round one.
f32 getRealShadowShare(const CScnItemModel* model);
