#pragma once

#include <types.h>
#include "monolib/scn/DepthView.hpp"

class CScn;
class CScnItemModel;
namespace ml {
struct CMat34;
}

// PC version. Shadows of the scenery around the party, onto what is drawn so far. Nothing happens while the setting is
// off, or indoors. Leaves the projection, the viewport and the scissor of GX changed.
// Whether drawSceneryShadows has something to do.
bool hasSceneryShadows(CScn* scene);
void drawSceneryShadows(CScn* scene, const ml::DepthView& picture);

// Unlike isDrawnInScene, also for what is behind the camera or hidden by something else in the picture.
bool isInScene(const CScnItemModel* model);

// Draws the scenery that can cast shadows into a shadow map with that view, no more than `width` to each side and `depth`
// to the front and back. `minCaster` is the radius of the smallest things. The caller sets the projection.
void drawSceneryCasters(CScn* scene, const ml::CMat34& view, const ml::CMat34& camera, f32 width, f32 depth,
                        f32 minCaster);
