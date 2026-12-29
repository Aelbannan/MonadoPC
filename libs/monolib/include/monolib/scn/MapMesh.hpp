#pragma once

// PC version. Reads the shapes in the model of a map: their triangles and where these are.

#include <nw4r/g3d.h>

#include <vector>

#include "monolib/scn/MapPoint.hpp"

namespace map_mesh {

using namespace nw4r;

struct Vertex {
    u16 position, normal, color;
};
inline const u16 kNoNormal = 0xFFFF;

// The vertices of the triangles of a shape, three for each. Empty if it is not made of triangles with
// indexed positions and colors. Also gives where the file has each of them, and in how many bytes.
inline std::vector<Vertex> readTriangles(const g3d::ResShp& shape, std::vector<const u8*>* data = nullptr,
                                         u32* size = nullptr) {
    std::vector<Vertex> triangles;

    const u8* descriptor = shape.GetResShpPrePrim().ref().dl.vtxDescv;
    const u32 low = *reinterpret_cast<const be_u32*>(descriptor + 2);
    const u32 high = *reinterpret_cast<const be_u32*>(descriptor + GX_CP_CMD_SZ + 2);
    const u32 sizes[] = {0, 0, 1, 2}; // by GXAttrType; direct ones are not supported

    u32 stride = 0;
    for (int i = 0; i < 9; i++) {
        stride += low >> i & 1; // matrix indices
    }
    const u32 positionType = low >> 9 & 3;
    const u32 normalType = low >> 11 & 3;
    const u32 colorType = low >> 13 & 3;
    const u32 positionOffset = stride;
    const u32 normalOffset = positionOffset + sizes[positionType];
    u32 colorOffset = 0;
    for (int shift = 9; shift <= 15; shift += 2) {
        if (shift == 13) {
            colorOffset = stride;
        }
        if ((low >> shift & 3) == GX_DIRECT) {
            return triangles;
        }
        stride += sizes[low >> shift & 3];
    }
    for (int shift = 0; shift < 16; shift += 2) {
        if ((high >> shift & 3) == GX_DIRECT) {
            return triangles;
        }
        stride += sizes[high >> shift & 3];
    }
    if (positionType < GX_INDEX8 || colorType < GX_INDEX8) {
        return triangles;
    }

    if (size != nullptr) {
        *size = stride;
    }
    const g3d::ResTagDL tag = shape.GetPrimDLTag();
    const u8* next = tag.GetDL();
    const u8* const end = next + tag.GetCmdSize();
    std::vector<Vertex> vertices;
    while (next < end) {
        const u8 opcode = *next;
        if (opcode == 0) {
            next++;
            continue;
        }
        if (opcode >= 0x20 && opcode < 0x40) { // loads a matrix
            next += 5;
            continue;
        }
        if (opcode < 0x80 || opcode >= 0xC0 || end - next < 3) {
            break;
        }
        const u32 count = next[1] << 8 | next[2];
        next += 3;
        if ((u32)(end - next) < count * stride) {
            break;
        }
        const auto read = [&](u32 type, u32 offset) -> u16 {
            return type == GX_INDEX8 ? next[offset] : (u16)(next[offset] << 8 | next[offset + 1]);
        };
        vertices.clear();
        const u8* const first = next;
        for (u32 i = 0; i < count; i++, next += stride) {
            vertices.push_back({read(positionType, positionOffset),
                                normalType != GX_NONE ? read(normalType, normalOffset) : kNoNormal,
                                read(colorType, colorOffset)});
        }
        const auto add = [&](u32 a, u32 b, u32 c) {
            triangles.insert(triangles.end(), {vertices[a], vertices[b], vertices[c]});
            if (data != nullptr) {
                data->insert(data->end(), {first + a * stride, first + b * stride, first + c * stride});
            }
        };
        switch (opcode & 0xF8) {
        case GX_TRIANGLES:
            for (u32 i = 0; i + 2 < count; i += 3) {
                add(i, i + 1, i + 2);
            }
            break;
        case GX_TRIANGLESTRIP:
            for (u32 i = 0; i + 2 < count; i++) {
                add(i, i + 1 + i % 2, i + 2 - i % 2); // every other one is the other way around
            }
            break;
        case GX_TRIANGLEFAN:
            for (u32 i = 1; i + 1 < count; i++) {
                add(0, i, i + 1);
            }
            break;
        case GX_QUADS:
            for (u32 i = 0; i + 3 < count; i += 4) {
                add(i, i + 1, i + 2);
                add(i, i + 2, i + 3);
            }
            break;
        }
    }
    return triangles;
}

// Where a shape is in the world, for the pose of the file. False if it has no node of its own.
inline bool findMatrix(const g3d::ResMdl& model, const g3d::ResShp& shape, math::MTX34* matrix) {
    const int matrixId = shape.ref().curMtxIdx;
    if (matrixId < 0 || matrixId >= (int)model.GetResMdlInfo().GetNumPosNrmMtx()) {
        return false;
    }
    const int nodeId = model.GetResMdlInfo().GetNodeIDFromMtxID((u32)matrixId);
    if (nodeId < 0) {
        return false;
    }
    *matrix = model.GetResNode(nodeId).ref().modelMtx;
    return true;
}

inline f32 readNumber(const u8* data, GXCompType type, int index) {
    switch (type) {
    case GX_F32:
        return (f32) reinterpret_cast<const be_f32*>(data)[index];
    case GX_S16:
        return (f32)(s16) reinterpret_cast<const be_s16*>(data)[index];
    default: // GX_S8
        return (f32) reinterpret_cast<const s8*>(data)[index];
    }
}

// The positions of a shape in the world. Empty if they have another format.
inline std::vector<Point> readPositions(const g3d::ResMdl& model, const g3d::ResShp& shape, const math::MTX34& matrix) {
    std::vector<Point> points;
    const int index = shape.ref().idVtxPosition;
    if (index < 0) {
        return points;
    }
    const g3d::ResVtxPos positions = model.GetResVtxPos(index);
    const g3d::ResVtxPosData& info = positions.ref();
    const GXCompType type = info.tp;
    if ((type != GX_F32 && type != GX_S16) || info.cmpcnt != GX_POS_XYZ) {
        return points;
    }
    const f32 scale = type == GX_S16 ? 1.0f / (f32)(1 << info.frac) : 1.0f;
    const u8* data = static_cast<const u8*>(positions.GetData());
    points.reserve(positions.GetNumVtxPos());
    for (u32 i = 0; i < positions.GetNumVtxPos(); i++, data += info.stride) {
        const f32 x = readNumber(data, type, 0) * scale, y = readNumber(data, type, 1) * scale,
                  z = readNumber(data, type, 2) * scale;
        const auto row = [&](int r) {
            return matrix.m[r][0] * x + matrix.m[r][1] * y + matrix.m[r][2] * z + matrix.m[r][3];
        };
        points.push_back({row(0), row(1), row(2)});
    }
    return points;
}

// How solid the colors of a shape are, from 0 to 1. Empty if it has none.
inline std::vector<f32> readAlphas(const g3d::ResMdl& model, const g3d::ResShp& shape) {
    std::vector<f32> alphas;
    const int index = shape.ref().idVtxColor[0];
    if (index < 0) {
        return alphas;
    }
    const g3d::ResVtxClr colors = model.GetResVtxClr(index);
    const g3d::ResVtxClrData& info = colors.ref();
    const GXCompType type = info.tp;
    if (type != GX_RGBA4 && type != GX_RGBA6 && type != GX_RGBA8) {
        alphas.assign(colors.GetNumVtxClr(), 1.0f);
        return alphas;
    }
    const u8* last = static_cast<const u8*>(colors.GetData()) + (type == GX_RGBA4 ? 1 : type == GX_RGBA6 ? 2 : 3);
    for (u32 i = 0; i < colors.GetNumVtxClr(); i++, last += info.stride) {
        alphas.push_back(type == GX_RGBA4 ? (*last & 15) / 15.0f : type == GX_RGBA6 ? (*last & 63) / 63.0f : *last / 255.0f);
    }
    return alphas;
}

// Every shape with its material, in the order of a drawing list of the model.
template <typename Function>
void forEachDraw(const g3d::ResMdl& model, const char* list, Function function) {
    const u8* code = model.GetResByteCode(list);
    if (code == nullptr) {
        return;
    }
    for (; *code != g3d::ResByteCodeData::END; code += sizeof(g3d::ResByteCodeData::DrawParams)) {
        const auto* draw = reinterpret_cast<const g3d::ResByteCodeData::DrawParams*>(code);
        function((u32)(draw->matIdHi << 8 | draw->matIdLo), (u32)(draw->shpIdHi << 8 | draw->shpIdLo));
    }
}

} // namespace map_mesh
