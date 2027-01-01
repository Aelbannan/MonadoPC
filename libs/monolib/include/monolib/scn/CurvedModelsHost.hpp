#pragma once

#include <types.h>

#include <vector>

// Curved triangles, which only a host can draw. See CurvedTriangles.hpp.
namespace ml {

struct CurvedModelsHost {
    // Adds a draw to a display list: for each triangle three vertices in the format, 18 half floats, and the word
    // `corners`, as in Aurora's AuroraCurve. `moves` has two words for each AuroraCurveMove.
    void (*append)(std::vector<u8>& list, u32 format, const std::vector<u8>& vertices, const std::vector<u32>& curves,
                   const std::vector<u32>& moves, u32 count);
    // How far the edges of the next ones leave a straight line on the screen, as a share of the picture's height. The
    // host splits them into as many parts as it takes to hide that they are not really round. False if one is enough:
    // then they look like straight ones.
    bool (*setBulge)(f32 share);
    // The same for a list with regions of its own: a command, whose last byte is the number that findSteps() gives.
    void (*appendSteps)(std::vector<u8>& list);
    u8 (*findSteps)(f32 share);
};

// Null for a host without them.
inline const CurvedModelsHost* gpCurvedModelsHost = nullptr;

} // namespace ml
