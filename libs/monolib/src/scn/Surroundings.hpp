#pragma once

class CScn;

// PC version. Draws what the closest model of metal reflects (all sides when new, one side per picture after), see
// monolib/scn/Surroundings.hpp. Leaves the projection, the viewport and the scissor of GX changed.
void drawSurroundings(CScn* scene);
