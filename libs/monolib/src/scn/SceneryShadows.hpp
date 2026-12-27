#pragma once

#include "monolib/scn/DepthView.hpp"

class CScn;

// PC version. Shadows of the scenery around the party, onto what is drawn so far. Nothing happens while the setting is
// off, or indoors. Leaves the projection, the viewport and the scissor of GX changed.
void drawSceneryShadows(CScn* scene, const ml::DepthView& picture);
