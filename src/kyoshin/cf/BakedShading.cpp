// See BakedShading.hpp.

#include "kyoshin/cf/BakedShading.hpp"

#include "kyoshin/cf/BakedShadingMath.hpp"
#include "monado/config.hpp"
#include "monolib/mpfsys/MPFDrawDisplayList.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"
#include "monolib/scn/ScnColi.hpp"

#include <nw4r/g3d.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <set>

namespace cf {
namespace baked_shading {
namespace {

using namespace nw4r;

// One color of the files.
struct Entry {
    u8* data;
    u32 raw; // as on the disc
    Format format;
    Color change;       // to the brightness of the surface
    Color sunlitChange; // the same with real sunlight
    bool isIndoors;
};

// The lights of a map that a material can have. See CLightEnv::Slot.
enum LightSet : s8 {
    LIGHTS_NO_SUN = 1, // most of the ground outdoors, which has its sun painted
    LIGHTS_SUN = 2,
    LIGHTS_INDOORS = 3
};

// A normal of the map's model that points into its surface. The Wii never lights the ground with these.
struct WrongNormal {
    u8* data;
    u32 size;
    std::array<u8, 12> raw, turned; // as on the disc, and the other way around
};

struct {
    void* map = nullptr;
    int index = -1; // in maps::MAPS
    MpfFileHeader* mpf = nullptr;
    u32 mpfSize = 0;

    int percent[2] = {100, 100}; // that the colors have now, outdoors and indoors
    bool prepared = false;
    bool isSunny = false; // whether these have LIGHTS_SUN instead of LIGHTS_NO_SUN
    std::vector<s8*> sunnyMaterials;
    std::vector<WrongNormal> wrongNormals; // turned while isSunny
    std::vector<Entry> entries;
} s_state;

void addEntry(u8* data, Format format, const Color& change, const Color& sunlitChange, bool isIndoors) {
    s_state.entries.push_back({data, readRaw(data, format), format, change, sunlitChange, isIndoors});
}

// ---------------------------------------------------------------------------
// The model of the map
// ---------------------------------------------------------------------------

struct Vertex {
    u16 position, normal, color;
};
const u16 kNoNormal = 0xFFFF;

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
            vertices.push_back({read(positionType, positionOffset),
                                normalType != GX_NONE ? read(normalType, normalOffset) : kNoNormal,
                                read(colorType, colorOffset)});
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
bool findMatrix(const g3d::ResMdl& model, const g3d::ResShp& shape, math::MTX34* matrix) {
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

f32 readNumber(const u8* data, GXCompType type, int index) {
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
std::vector<Point> readPositions(const g3d::ResMdl& model, const g3d::ResShp& shape, const math::MTX34& matrix) {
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

// The index of an array of normals, and that of a normal in it
using NormalId = std::pair<int, u32>;

// The normals of a shape in the world, with the wrong ones turned. Empty if it has none, or in another format.
std::vector<Point> readNormals(const g3d::ResMdl& model, const g3d::ResShp& shape, const math::MTX34& matrix,
                               const std::set<NormalId>& wrong) {
    std::vector<Point> normals;
    const int index = shape.ref().idVtxNormal;
    if (index < 0) {
        return normals;
    }
    const g3d::ResVtxNrm resource = model.GetResVtxNrm(index);
    const g3d::ResVtxNrmData& info = resource.ref();
    const GXCompType type = info.tp;
    if ((type != GX_F32 && type != GX_S16 && type != GX_S8) || info.cmpcnt != GX_NRM_XYZ) {
        return normals;
    }
    const u8* data = static_cast<const u8*>(resource.GetData());
    normals.reserve(info.numNrm);
    for (u32 i = 0; i < info.numNrm; i++, data += info.stride) {
        const f32 x = readNumber(data, type, 0), y = readNumber(data, type, 1), z = readNumber(data, type, 2);
        const auto row = [&](int r) { return matrix.m[r][0] * x + matrix.m[r][1] * y + matrix.m[r][2] * z; };
        const Point n = {row(0), row(1), row(2)};
        const f32 size = std::max(std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z), 1e-6f);
        const f32 length = wrong.count({index, i}) != 0 ? -size : size;
        normals.push_back({n.x / length, n.y / length, n.z / length});
    }
    return normals;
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

s8* getLightSet(const g3d::ResMdl& model, u32 material) {
    const g3d::ResMatMisc misc = model.GetResMat(material).GetResMatMisc();
    return const_cast<s8*>(&misc.ref().light_set_idx);
}

// The normals that most of their triangles show the back of, by the side that these are drawn from.
std::set<NormalId> findWrongNormals(const g3d::ResMdl& model) {
    struct Areas {
        f32 right = 0.0f, wrong = 0.0f;
    };
    std::map<NormalId, Areas> areas;
    forEachDraw(model, "DrawOpa", [&](u32 material, u32 id) {
        const GXCullMode cull = model.GetResMat(material).GetResGenMode().GXGetCullMode();
        const g3d::ResShp shape = model.GetResShp(id);
        math::MTX34 matrix;
        if ((cull != GX_CULL_BACK && cull != GX_CULL_FRONT) || !isLitByVertexColor(model, material) ||
            !findMatrix(model, shape, &matrix)) {
            return;
        }
        const std::vector<Point> normals = readNormals(model, shape, matrix, {});
        const std::vector<Point> points = readPositions(model, shape, matrix);
        const std::vector<Vertex> vertices = readTriangles(shape);
        for (size_t i = 0; i + 2 < vertices.size() && !normals.empty(); i += 3) {
            const Vertex* corners = &vertices[i];
            if (std::any_of(corners, corners + 3, [&](const Vertex& v) { return v.position >= points.size(); })) {
                continue;
            }
            const Point triangle[3] = {points[corners[0].position], points[corners[1].position],
                                       points[corners[2].position]};
            const Point front = getFront(triangle);
            for (int k = 0; k < 3; k++) {
                if (corners[k].normal < normals.size()) {
                    const Point& n = normals[corners[k].normal];
                    const f32 along = (front.x * n.x + front.y * n.y + front.z * n.z) * (cull == GX_CULL_BACK ? 1 : -1);
                    Areas& sum = areas[{shape.ref().idVtxNormal, corners[k].normal}];
                    (along >= 0.0f ? sum.right : sum.wrong) += std::abs(along);
                }
            }
        }
    });
    std::set<NormalId> wrong;
    for (const auto& [id, sum] : areas) {
        if (sum.wrong > 2.0f * sum.right) { // some belong to both kinds
            wrong.insert(id);
        }
    }
    return wrong;
}

void addWrongNormal(const g3d::ResMdl& model, const NormalId& id) {
    const g3d::ResVtxNrm resource = model.GetResVtxNrm(id.first);
    const GXCompType type = resource.ref().tp;
    WrongNormal normal = {};
    normal.data = const_cast<u8*>(static_cast<const u8*>(resource.GetData())) + id.second * resource.ref().stride;
    normal.size = type == GX_F32 ? 12 : type == GX_S16 ? 6 : 3;
    std::memcpy(normal.raw.data(), normal.data, normal.size);
    for (int i = 0; i < 3; i++) {
        const f32 value = -readNumber(normal.raw.data(), type, i);
        if (type == GX_F32) {
            const be_f32 turned = value;
            std::memcpy(&normal.turned[i * 4], &turned, 4);
        } else if (type == GX_S16) {
            const be_s16 turned = (s16)std::min(value, 32767.0f);
            std::memcpy(&normal.turned[i * 2], &turned, 2);
        } else {
            normal.turned[i] = (u8)(s8)std::min(value, 127.0f);
        }
    }
    s_state.wrongNormals.push_back(normal);
}

struct Surface {
    std::vector<u32> shapes;
    std::vector<u32> materials; // of these
    bool isShaded = true; // for all of its shapes
};

// A surface whose colors change, with its triangles in the ground.
struct ShadedSurface {
    u8* data;
    std::vector<Color> colors;
    size_t firstTriangle, endTriangle;
    f32 average;                      // brightness of its area
    f32 sunlight = 0.0f;              // average of its area if it was all in the sun, see getSunlight
    std::vector<s8*> sunlessMaterials; // the light sets of those with LIGHTS_NO_SUN
    bool isIndoors = false;

    bool canBeSunny() const { return !isIndoors && !sunlessMaterials.empty(); }
};

// Until finishSurfaces the triangles have their colors in the place of the changes. In that of the sunlit ones is
// the sunlight. `otherMaterials` gets the light sets of the materials whose surfaces keep their paint.
void readModel(const g3d::ResMdl& model, std::vector<Triangle>& ground, std::vector<ShadedSurface>& shaded,
               std::set<const s8*>& otherMaterials, SurfaceBrightness& brightness) {
    const std::set<NormalId> wrongNormals = findWrongNormals(model);
    for (const NormalId& id : wrongNormals) {
        addWrongNormal(model, id);
    }
    // The shapes that share colors are one surface
    std::vector<Surface> surfaces(model.GetResVtxClrNumEntries());
    const auto addShape = [&](u32 material, u32 shape, bool isShaded) {
        const int colors = model.GetResShp(shape).ref().idVtxColor[0];
        if (colors >= 0 && colors < (int)surfaces.size()) {
            surfaces[colors].shapes.push_back(shape);
            surfaces[colors].materials.push_back(material);
            surfaces[colors].isShaded &= isShaded;
        }
    };
    forEachDraw(model, "DrawOpa", [&](u32 material, u32 shape) {
        addShape(material, shape, isLitByVertexColor(model, material));
    });
    forEachDraw(model, "DrawXlu", [&](u32 material, u32 shape) { addShape(material, shape, false); });

    for (u32 index = 0; index < surfaces.size(); index++) {
        const Surface& surface = surfaces[index];
        const g3d::ResVtxClr resource = model.GetResVtxClr(index);
        const GXCompType type = resource.ref().tp;
        if (surface.shapes.empty() || !surface.isShaded || type != GX_RGBA6) {
            for (u32 material : surface.materials) {
                otherMaterials.insert(getLightSet(model, material));
            }
            continue;
        }
        u8* data = const_cast<u8*>(static_cast<const u8*>(resource.GetData()));
        std::vector<Color> colors;
        for (u32 i = 0; i < resource.GetNumVtxClr(); i++) {
            colors.push_back(decode(readRaw(data + i * 3, Format::RGBA6), Format::RGBA6));
        }

        f32 sum = 0.0f, sunlight = 0.0f, area = 0.0f;
        const size_t first = ground.size();
        for (u32 id : surface.shapes) {
            const g3d::ResShp shape = model.GetResShp(id);
            math::MTX34 matrix;
            if (!findMatrix(model, shape, &matrix)) {
                continue;
            }
            const std::vector<Point> points = readPositions(model, shape, matrix);
            const std::vector<Point> normals = readNormals(model, shape, matrix, wrongNormals);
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
                        const Point up = {0.0f, 1.0f, 0.0f};
                        triangle.sunlitChanges[k].r =
                            getSunlight(vertex.normal < normals.size() ? normals[vertex.normal] : up);
                    }
                }
                if (!isValid) {
                    continue;
                }
                const f32 size = getArea(triangle.corners);
                sum += getBrightness(triangle.changes[0] + triangle.changes[1] + triangle.changes[2]) * (size / 3.0f);
                const Color(&light)[3] = triangle.sunlitChanges;
                sunlight += (light[0].r + light[1].r + light[2].r) * (size / 3.0f);
                area += size;
                ground.push_back(triangle);
            }
        }
        if (area <= 0.0f) {
            ground.resize(first);
            continue;
        }
        const u32 id = brightness.addSurface();
        for (size_t i = first; i < ground.size(); i++) {
            for (int k = 0; k < 3; k++) {
                brightness.addCorner(id, ground[i].corners[k], ground[i].changes[k]);
            }
        }
        ShadedSurface result = {data, std::move(colors), first, ground.size(), sum / area, sunlight / area};
        result.isIndoors = true;
        for (u32 material : surface.materials) {
            s8* const lights = getLightSet(model, material);
            result.isIndoors &= *lights == LIGHTS_INDOORS;
            if (*lights == LIGHTS_NO_SUN) {
                result.sunlessMaterials.push_back(lights);
            }
        }
        shaded.push_back(std::move(result));
    }
}

// Those with the lights for indoors already are known. The game also marks the ground that is indoors, for the light
// of the characters. Nearly every surface has only one kind of ground under it. What has none, like the hills far
// away, counts as most others do.
void findIndoors(std::vector<ShadedSurface>& shaded, const std::vector<Triangle>& ground) {
    const size_t kMaxSamples = 64; // of each surface
    std::vector<ShadedSurface*> unknown;
    size_t indoorSurfaces = 0;
    for (ShadedSurface& surface : shaded) {
        if (surface.isIndoors) {
            indoorSurfaces++;
            continue;
        }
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

// A material that also draws something with its paint cannot have the sun, which would come on top of that.
void leaveOutShared(std::vector<ShadedSurface>& shaded, std::set<const s8*>& otherMaterials) {
    for (const ShadedSurface& surface : shaded) {
        if (surface.isIndoors) {
            otherMaterials.insert(surface.sunlessMaterials.begin(), surface.sunlessMaterials.end());
        }
    }
    for (ShadedSurface& surface : shaded) {
        std::vector<s8*>& materials = surface.sunlessMaterials;
        materials.erase(std::remove_if(materials.begin(), materials.end(),
                                       [&](const s8* lights) { return otherMaterials.count(lights) != 0; }),
                        materials.end());
    }
}

void finishSurfaces(const std::vector<ShadedSurface>& shaded, const SurfaceBrightness& brightness,
                    std::vector<Triangle>& ground) {
    std::vector<f32> averages, sunlitAverages;
    for (const ShadedSurface& surface : shaded) {
        averages.push_back(surface.average);
        // The painting has the light of the sun in it already
        const f32 painted = surface.canBeSunny() ? 1.0f + surface.sunlight * SUNNY_PART : 1.0f;
        sunlitAverages.push_back(surface.average / painted);
    }
    const std::vector<f32> levels = brightness.solve(averages), sunlitLevels = brightness.solve(sunlitAverages);
    for (size_t index = 0; index < shaded.size(); index++) {
        const ShadedSurface& surface = shaded[index];
        const f32 level = levels[index], sunlitLevel = sunlitLevels[index];
        for (size_t i = surface.firstTriangle; i < surface.endTriangle; i++) {
            Triangle& triangle = ground[i];
            triangle.isIndoors = surface.isIndoors;
            for (int k = 0; k < 3; k++) {
                // For the plants on it, which the sun does not shine on itself
                const f32 light = surface.canBeSunny() ? 1.0f + triangle.sunlitChanges[k].r : 1.0f;
                triangle.sunlitChanges[k] = getChangeTo(sunlitLevel * light, triangle.changes[k]);
                triangle.changes[k] = getChangeTo(level, triangle.changes[k]);
            }
        }
        for (size_t i = 0; i < surface.colors.size(); i++) {
            addEntry(surface.data + i * 3, Format::RGBA6, getChangeTo(level, surface.colors[i]),
                     getChangeTo(sunlitLevel, surface.colors[i]), surface.isIndoors);
        }
        if (surface.canBeSunny()) {
            s_state.sunnyMaterials.insert(s_state.sunnyMaterials.end(), surface.sunlessMaterials.begin(),
                                          surface.sunlessMaterials.end());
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
    std::set<const s8*> otherMaterials;
    SurfaceBrightness brightness;
    const g3d::ResFile file(s_state.map);
    for (u32 i = 0; i < file.GetResMdlNumEntries(); i++) {
        readModel(file.GetResMdl(i), ground, shaded, otherMaterials, brightness);
    }
    findIndoors(shaded, ground);
    leaveOutShared(shaded, otherMaterials);
    finishSurfaces(shaded, brightness, ground);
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
            addEntry(plants[i].color, plants[i].format, query.getChange(i), query.getSunlitChange(i),
                     query.isIndoors(i));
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
    // Instead of the painted one, not on top of it
    const bool isSunny = percent[0] == 0 && monado::config::getSceneryShadows(s_state.index);
    if ((std::equal(percent, percent + 2, s_state.percent) && isSunny == s_state.isSunny) || map == nullptr || map != s_state.map) {
        return false;
    }
    if (!s_state.prepared) {
        prepare();
    }
    for (const Entry& entry : s_state.entries) {
        const int left = percent[entry.isIndoors];
        const f32 share = (f32)(100 - left) / 100.0f;
        const u32 raw = left == 100 ? entry.raw : addColor(entry.raw, entry.format, (isSunny && !entry.isIndoors ? entry.sunlitChange : entry.change) * share);
        writeRaw(entry.data, entry.format, raw);
    }
    for (s8* lights : s_state.sunnyMaterials) {
        *lights = isSunny ? LIGHTS_SUN : LIGHTS_NO_SUN;
    }
    for (const WrongNormal& normal : s_state.wrongNormals) {
        std::memcpy(normal.data, isSunny ? normal.turned.data() : normal.raw.data(), normal.size);
    }
    s_state.isSunny = isSunny;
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
