// See BakedShading.hpp.

#include "kyoshin/cf/BakedShading.hpp"

#include "kyoshin/cf/BakedShadingMath.hpp"
#include "monado/config.hpp"
#include "monolib/mpfsys/MPFDrawDisplayList.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"
#include "monolib/scn/ScnColi.hpp"

#include <nw4r/g3d.h>

namespace cf {
namespace baked_shading {
namespace {

using namespace nw4r;

// One color of the files.
struct Entry {
    u8* data;
    u32 raw; // as on the disc
    Format format;
    Color change; // to the brightness of the surface
    bool isIndoors;
};

struct {
    void* map = nullptr;
    int index = -1; // in maps::MAPS
    MpfFileHeader* mpf = nullptr;
    u32 mpfSize = 0;

    int percent[2] = {100, 100}; // that the colors have now, outdoors and indoors
    bool prepared = false;
    std::vector<Entry> entries;
} s_state;

void addEntry(u8* data, Format format, const Color& change, bool isIndoors) {
    s_state.entries.push_back({data, readRaw(data, format), format, change, isIndoors});
}

// ---------------------------------------------------------------------------
// The model of the map
// ---------------------------------------------------------------------------

struct Vertex {
    u16 position, color;
};

// The vertices of the triangles of a shape, three for each. Empty if it is not made of triangles with
// indexed positions and colors.
std::vector<Vertex> readTriangles(const g3d::ResShp& shape) {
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
    const u32 colorType = low >> 13 & 3;
    const u32 positionOffset = stride;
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

    const g3d::ResTagDL tag = shape.GetPrimDLTag();
    const u8* data = tag.GetDL();
    const u8* const end = data + tag.GetCmdSize();
    std::vector<Vertex> vertices;
    while (data < end) {
        const u8 opcode = *data;
        if (opcode == 0) {
            data++;
            continue;
        }
        if (opcode >= 0x20 && opcode < 0x40) { // loads a matrix
            data += 5;
            continue;
        }
        if (opcode < 0x80 || opcode >= 0xC0 || end - data < 3) {
            break;
        }
        const u32 count = data[1] << 8 | data[2];
        data += 3;
        if ((u32)(end - data) < count * stride) {
            break;
        }
        const auto read = [&](u32 type, u32 offset) -> u16 {
            return type == GX_INDEX8 ? data[offset] : (u16)(data[offset] << 8 | data[offset + 1]);
        };
        vertices.clear();
        for (u32 i = 0; i < count; i++, data += stride) {
            vertices.push_back({read(positionType, positionOffset), read(colorType, colorOffset)});
        }
        const auto add = [&](u32 a, u32 b, u32 c) {
            triangles.insert(triangles.end(), {vertices[a], vertices[b], vertices[c]});
        };
        switch (opcode & 0xF8) {
        case GX_TRIANGLES:
            for (u32 i = 0; i + 2 < count; i += 3) {
                add(i, i + 1, i + 2);
            }
            break;
        case GX_TRIANGLESTRIP:
            for (u32 i = 0; i + 2 < count; i++) {
                add(i, i + 1, i + 2);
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

// Where the positions of a shape are in the world, for the pose of the file. Empty if they have
// another format, or no node of their own.
std::vector<Point> readPositions(const g3d::ResMdl& model, const g3d::ResShp& shape) {
    std::vector<Point> points;
    const int index = shape.ref().idVtxPosition;
    const int matrixId = shape.ref().curMtxIdx;
    if (index < 0 || matrixId < 0 || matrixId >= (int)model.GetResMdlInfo().GetNumPosNrmMtx()) {
        return points;
    }
    const int nodeId = model.GetResMdlInfo().GetNodeIDFromMtxID((u32)matrixId);
    if (nodeId < 0) {
        return points;
    }
    const math::MTX34 matrix = model.GetResNode(nodeId).ref().modelMtx;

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
        f32 v[3];
        for (int k = 0; k < 3; k++) {
            v[k] = type == GX_F32 ? (f32) reinterpret_cast<const be_f32*>(data)[k]
                                  : (f32)(s16) reinterpret_cast<const be_s16*>(data)[k] * scale;
        }
        const auto row = [&](int r) {
            return matrix.m[r][0] * v[0] + matrix.m[r][1] * v[1] + matrix.m[r][2] * v[2] + matrix.m[r][3];
        };
        points.push_back({row(0), row(1), row(2)});
    }
    return points;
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

// Glows, skies and the like are not lit: their colors are no shade.
bool isLitByVertexColor(const g3d::ResMdl& model, u32 material) {
    GXBool enabled;
    GXColorSrc source;
    model.GetResMat(material).GetResMatChan().GXGetChanCtrl(GX_COLOR0, &enabled, nullptr, &source,
                                                            nullptr, nullptr, nullptr);
    return enabled && source == GX_SRC_VTX;
}

struct Surface {
    std::vector<u32> shapes;
    bool isShaded = true; // for all of its shapes
};

// A surface whose colors change, with its triangles in the ground.
struct ShadedSurface {
    u8* data;
    std::vector<Color> colors;
    size_t firstTriangle, endTriangle;
    bool isIndoors = false;
};

// Until finishSurfaces the triangles have their colors in the place of the changes.
void readModel(const g3d::ResMdl& model, std::vector<Triangle>& ground, std::vector<ShadedSurface>& shaded,
               SurfaceBrightness& brightness) {
    // The shapes that share colors are one surface
    std::vector<Surface> surfaces(model.GetResVtxClrNumEntries());
    const auto addShape = [&](u32 shape, bool isShaded) {
        const int colors = model.GetResShp(shape).ref().idVtxColor[0];
        if (colors >= 0 && colors < (int)surfaces.size()) {
            surfaces[colors].shapes.push_back(shape);
            surfaces[colors].isShaded &= isShaded;
        }
    };
    forEachDraw(model, "DrawOpa", [&](u32 material, u32 shape) {
        addShape(shape, isLitByVertexColor(model, material));
    });
    forEachDraw(model, "DrawXlu", [&](u32, u32 shape) { addShape(shape, false); });

    for (u32 index = 0; index < surfaces.size(); index++) {
        const Surface& surface = surfaces[index];
        const g3d::ResVtxClr resource = model.GetResVtxClr(index);
        const GXCompType type = resource.ref().tp;
        if (surface.shapes.empty() || !surface.isShaded || type != GX_RGBA6) {
            continue;
        }
        u8* data = const_cast<u8*>(static_cast<const u8*>(resource.GetData()));
        std::vector<Color> colors;
        for (u32 i = 0; i < resource.GetNumVtxClr(); i++) {
            colors.push_back(decode(readRaw(data + i * 3, Format::RGBA6), Format::RGBA6));
        }

        // The average brightness of its area
        f32 sum = 0.0f;
        f32 area = 0.0f;
        const size_t first = ground.size();
        for (u32 id : surface.shapes) {
            const g3d::ResShp shape = model.GetResShp(id);
            const std::vector<Point> points = readPositions(model, shape);
            const std::vector<Vertex> vertices = readTriangles(shape);
            for (size_t i = 0; i + 2 < vertices.size(); i += 3) {
                Triangle triangle;
                bool isValid = true;
                for (int k = 0; k < 3; k++) {
                    const Vertex& vertex = vertices[i + k];
                    isValid &= vertex.position < points.size() && vertex.color < colors.size();
                    if (isValid) {
                        triangle.corners[k] = points[vertex.position];
                        triangle.changes[k] = colors[vertex.color]; // the change is known below
                    }
                }
                if (!isValid) {
                    continue;
                }
                const f32 size = getArea(triangle.corners);
                sum += getBrightness(triangle.changes[0] + triangle.changes[1] + triangle.changes[2]) * (size / 3.0f);
                area += size;
                ground.push_back(triangle);
            }
        }
        if (area <= 0.0f) {
            ground.resize(first);
            continue;
        }
        const u32 id = brightness.addSurface(sum / area);
        for (size_t i = first; i < ground.size(); i++) {
            for (int k = 0; k < 3; k++) {
                brightness.addCorner(id, ground[i].corners[k], ground[i].changes[k]);
            }
        }
        shaded.push_back({data, std::move(colors), first, ground.size()});
    }
}

// The game marks the ground that is indoors for the light. Nearly every surface has only one kind of ground
// under it. What has none, like the hills far away, counts as most others do.
void findIndoors(std::vector<ShadedSurface>& shaded, const std::vector<Triangle>& ground) {
    const size_t kMaxSamples = 64; // of each surface
    std::vector<ShadedSurface*> unknown;
    size_t indoorSurfaces = 0;
    for (ShadedSurface& surface : shaded) {
        const size_t step = (surface.endTriangle - surface.firstTriangle) / kMaxSamples + 1;
        f32 known = 0.0f, indoors = 0.0f;
        for (size_t i = surface.firstTriangle; i < surface.endTriangle; i += step) {
            const Point(&p)[3] = ground[i].corners;
            const ml::CVec3 above((p[0].x + p[1].x + p[2].x) / 3.0f, (p[0].y + p[1].y + p[2].y) / 3.0f + 1.0f,
                                  (p[0].z + p[1].z + p[2].z) / 3.0f);
            // Like CScnEnvLgtCtrlResList::updateFilters does it for the camera
            if (ScnColi_QueryVertical(&above, -20.0f, 0.0f, SCN_COLI_SKIP_ALL | SCN_COLI_CLIMB, 0, 0)) {
                const f32 area = getArea(p);
                known += area;
                indoors += ScnColi_IsIndoor() ? area : 0.0f;
            }
        }
        if (known == 0.0f) {
            unknown.push_back(&surface);
        }
        surface.isIndoors = indoors > known * 0.5f;
        indoorSurfaces += surface.isIndoors;
    }
    for (ShadedSurface* surface : unknown) {
        surface->isIndoors = indoorSurfaces * 2 > shaded.size() - unknown.size();
    }
}

void finishSurfaces(const std::vector<ShadedSurface>& shaded, const std::vector<f32>& targets,
                    std::vector<Triangle>& ground) {
    for (size_t index = 0; index < shaded.size(); index++) {
        const ShadedSurface& surface = shaded[index];
        for (size_t i = surface.firstTriangle; i < surface.endTriangle; i++) {
            ground[i].isIndoors = surface.isIndoors;
            for (Color& color : ground[i].changes) {
                color = getChangeTo(targets[index], color);
            }
        }
        for (size_t i = 0; i < surface.colors.size(); i++) {
            addEntry(surface.data + i * 3, Format::RGBA6, getChangeTo(targets[index], surface.colors[i]),
                     surface.isIndoors);
        }
    }
}

// ---------------------------------------------------------------------------
// The plants
// ---------------------------------------------------------------------------

struct Plant {
    u8* color;
    Format format;
};

bool isInFile(u32 offset, u32 count, u32 size) {
    return offset <= s_state.mpfSize && count <= (s_state.mpfSize - offset) / size;
}

// Plants that have a place in the file.
void readElements(const MpfFileHeader& mpf, std::vector<Plant>& plants, std::vector<Point>& points) {
    if (!isInFile(mpf.ofsElementTables, 1, sizeof(MpfElementTables))) {
        return;
    }
    const MpfElementTables* tables = mpf.getData<MpfElementTables>(mpf.ofsElementTables);
    // The next table follows the positions
    const u32 begin = tables->ofsPositions, end = tables->ofsRuns;
    const u32 count = end > begin ? (end - begin) / sizeof(ml::FileVec3) : 0;
    if (tables->ofsColors == 0 || !isInFile(begin, count, sizeof(ml::FileVec3)) ||
        !isInFile(tables->ofsColors, count, 2)) {
        return;
    }
    const ml::FileVec3* positions = mpf.getData<ml::FileVec3>(begin);
    u8* colors = mpf.getData<u8>(tables->ofsColors);
    for (u32 i = 0; i < count; i++) {
        plants.push_back({colors + i * 2, Format::RGB565});
        points.push_back({positions[i].x, positions[i].y, positions[i].z});
    }
}

// The ground that plants are scattered on, which has a copy of its colors for them.
void readScatterGround(const MpfFileHeader& mpf, std::vector<Plant>& plants, std::vector<Point>& points) {
    if (mpf.ofsBillboards == 0 || !isInFile(mpf.ofsBillboards, 1, sizeof(MPFDrawHeader))) {
        return;
    }
    const MPFDrawHeader* header = mpf.getData<MPFDrawHeader>(mpf.ofsBillboards);
    // The vertices follow the faces
    const u32 begin = header->faceOffset, end = header->vertexOffset;
    const u32 count = end > begin ? (end - begin) / sizeof(MPFDrawFace) : 0;
    if (header->itemCount == 0 || !isInFile(begin, count, sizeof(MPFDrawFace))) {
        return;
    }
    const MPFDrawFace* faces = mpf.getData<MPFDrawFace>(begin);
    const MPFDrawVert* vertices = mpf.getData<MPFDrawVert>(header->vertexOffset);
    const MPFDrawPlane* planes = mpf.getData<MPFDrawPlane>(header->planeOffset);
    u8* colors = mpf.getData<u8>(header->colorOffset);

    std::vector<bool> isDone(0x10000);
    for (u32 i = 0; i < count; i++) {
        const MPFDrawFace& face = faces[i];
        const u32 vertexIds[3] = {face.vertex0, face.vertex1, face.vertex2};
        const u32 colorIds[3] = {face.color0, face.color1, face.color2};
        const u32 lastVertex = std::max({vertexIds[0], vertexIds[1], vertexIds[2]});
        const u32 lastColor = std::max({colorIds[0], colorIds[1], colorIds[2]});
        if (!isInFile(header->vertexOffset, lastVertex + 1, sizeof(MPFDrawVert)) ||
            !isInFile(header->colorOffset, lastColor + 1, sizeof(MPFDrawCol)) ||
            !isInFile(header->planeOffset, face.plane + 1u, sizeof(MPFDrawPlane))) {
            continue;
        }
        const f32 x[3] = {vertices[vertexIds[0]].x, vertices[vertexIds[1]].x, vertices[vertexIds[2]].x};
        const f32 z[3] = {vertices[vertexIds[0]].z, vertices[vertexIds[1]].z, vertices[vertexIds[2]].z};
        const MPFDrawPlane& plane = planes[face.plane];
        const f32 slopeX = (f32)(s16)plane.slopeX / 16384.0f;
        const f32 slopeZ = (f32)(s16)plane.slopeZ / 16384.0f;
        for (int k = 0; k < 3; k++) {
            if (isDone[colorIds[k]]) {
                continue;
            }
            isDone[colorIds[k]] = true;
            // Slightly inside of the triangle, so that it cannot be next to the ground
            const f32 px = x[k] * 0.98f + (x[0] + x[1] + x[2]) * (0.02f / 3.0f);
            const f32 pz = z[k] * 0.98f + (z[0] + z[1] + z[2]) * (0.02f / 3.0f);
            const f32 py = slopeX * (x[0] - px) + slopeZ * (z[0] - pz) + plane.height;
            plants.push_back({colors + colorIds[k] * sizeof(MPFDrawCol), Format::RGB8});
            points.push_back({px, py, pz});
        }
    }
}

// Finds what each color changes by. Only with the colors of the disc in the files.
void prepare() {
    s_state.prepared = true;
    std::vector<Triangle> ground;
    std::vector<ShadedSurface> shaded;
    SurfaceBrightness brightness;
    const g3d::ResFile file(s_state.map);
    for (u32 i = 0; i < file.GetResMdlNumEntries(); i++) {
        readModel(file.GetResMdl(i), ground, shaded, brightness);
    }
    findIndoors(shaded, ground);
    finishSurfaces(shaded, brightness.solve(), ground);
    if (s_state.mpf == nullptr) {
        return;
    }
    std::vector<Plant> plants;
    std::vector<Point> points;
    readElements(*s_state.mpf, plants, points);
    readScatterGround(*s_state.mpf, plants, points);
    GroundQuery query(points);
    for (const Triangle& triangle : ground) {
        query.add(triangle);
    }
    for (u32 i = 0; i < plants.size(); i++) {
        if (query.isFound(i)) {
            addEntry(plants[i].color, plants[i].format, query.getChange(i), query.isIndoors(i));
        }
    }
}

} // namespace

void setMap(u32 mapId, u32 areaId, void* map, MpfFileHeader* mpf, u32 mpfSize) {
    s_state = {};
    s_state.map = map;
    s_state.mpf = mpf;
    s_state.mpfSize = mpfSize;
    s_state.index = monado::maps::find((int)(mapId * 100 + areaId));
    monado::maps::s_current = s_state.index;
}

bool update(const void* map) {
    const int percent[2] = {monado::config::getBakedShading(s_state.index, false),
                            monado::config::getBakedShading(s_state.index, true)};
    if (std::equal(percent, percent + 2, s_state.percent) || map == nullptr || map != s_state.map) {
        return false;
    }
    if (!s_state.prepared) {
        prepare();
    }
    for (const Entry& entry : s_state.entries) {
        const int left = percent[entry.isIndoors];
        const f32 share = (f32)(100 - left) / 100.0f;
        const u32 raw = left == 100 ? entry.raw : addColor(entry.raw, entry.format, entry.change * share);
        writeRaw(entry.data, entry.format, raw);
    }
    std::copy(percent, percent + 2, s_state.percent);
    return true;
}

void releaseMap(const void* map) {
    if (map != nullptr && map == s_state.map) {
        s_state = {};
        monado::maps::s_current = -1;
    }
}

} // namespace baked_shading
} // namespace cf
