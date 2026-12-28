#pragma once

#include <vector>
#include "monolib/math/CCol3.hpp"
#include "monolib/math/CVec3.hpp"

class CScnItemModel;

namespace scenery_lamps {

// Something that glows without being a part of the map. Characters cast shadows in its light.
struct Glow {
    const void* key; // the same for as long as it is there
    const CScnItemModel* object; // what it is in, casts no shadow. Null if that is a part of the map
    ml::CVec3 place;
    ml::CCol3 color; // may be more than 1
    f32 radius;
    f32 falloff; // with the square of the distance
};
// All of them, until the next call. For the maps with lamps.
void setGlows(const std::vector<Glow>& glows);

} // namespace scenery_lamps
