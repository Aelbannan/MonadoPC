#pragma once

#include <types.h>
#include <monado/endian.hpp>
#include "monolib/math/CMat34.hpp"
#include "monolib/math/CVec3.hpp"

// Vectors and matrices in the files of a map (.lod, .mpf, .lgt). The files stay in memory as they are on the disc, in
// big endian: a value converts when it is read. Vertex arrays and display lists are read by the GX, not through these.
namespace ml {

struct FileVec3 {
    monado::be_f32 x;
    monado::be_f32 y;
    monado::be_f32 z;

    CVec3 get() const { return CVec3(x, y, z); }
    operator CVec3() const { return get(); }
};

struct FileMtx34 {
    monado::be_f32 m[3][4];

    CMat34 get() const {
        CMat34 mtx;
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 4; j++) {
                mtx.m[i][j] = m[i][j];
            }
        }
        return mtx;
    }
};

static_assert(sizeof(FileVec3) == 0xC);
static_assert(sizeof(FileMtx34) == 0x30);

} // namespace ml
