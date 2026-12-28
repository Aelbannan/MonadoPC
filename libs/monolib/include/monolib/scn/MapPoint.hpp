#pragma once

#include <types.h>

namespace map_mesh {

// A place or a direction in the world. Apart from MapMesh.hpp, which needs the game's files.
struct Point {
    f32 x, y, z;
};

} // namespace map_mesh
