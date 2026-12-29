#pragma once

class CScn;

// PC version. Draws one side of what the closest model of metal reflects, see monolib/scn/Surroundings.hpp. Leaves the
// projection, the viewport and the scissor of GX changed.
void drawSurroundings(CScn* scene);
