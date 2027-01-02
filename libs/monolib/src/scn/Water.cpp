// PC version. See Water.hpp.

#include <types.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <queue>
#include <utility>
#include <tuple>
#include <vector>
#include "Water.hpp"
#include "CLightEnv.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "CScnItemLight.hpp"
#include "CScnItemModelNw4r.hpp"
#include "CScnLightMan.hpp"
#include "CharacterShadows.hpp"
#include "SceneryShadows.hpp"
#include "monado/config.hpp"
#include "monolib/coli/CColiMoverState.hpp"
#include "monolib/scn/ScnColi.hpp"
#include "monolib/lod/CTaskLOD.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/scn/MapMesh.hpp"
#include "monolib/scn/ModelLighting.hpp"
#include "monolib/scn/MovingSunMath.hpp"
#include "monolib/scn/PaintedDistance.hpp"
#include "monolib/scn/WaterHost.hpp"
#include "monolib/work/PicturePair.hpp"
#include <nw4r/g3d/g3d_draw.h>
#include <nw4r/g3d/g3d_init.h>

namespace better_water {

namespace {

using namespace nw4r;

// Most lakes and seas have the same material: these waves, over each other this many times. A second sheet in the same
// place makes them brighter, with fewer.
const char WAVES[] = "wave_plus";
constexpr u32 SURFACE_LAYERS = 5;
constexpr u32 GLEAM_LAYERS = 2;
constexpr f32 MIN_FLATNESS = 0.966f; // cosine of the steepest water that is a surface. The rest are waterfalls
constexpr f32 MIN_RIVER_FLATNESS = 0.80f; // the same of rivers, which have ramps down to the lakes
constexpr f32 SHORE_WIDTH = 12.0f; // in meters

// Of some of the water of a map. See WaterView for most of it.
struct Look {
    int map; // MapInfo::id, or one that is not in there because only cutscenes use it
    const char* materials[2] = {}; // of the water, if it is not the usual one
    const char* falls[2] = {};     // materials of waterfalls that land in the water of the map
    const char* hidden[2] = {};    // materials that this water takes the place of, besides the second sheet
    const char* lodWater = nullptr; // texture of the water, if it is one of the things in LOD::LODManager
    const char* lodFalls[2] = {};   // the same of the waterfalls
    const char* lodHidden[3] = {};  // the same of what this water takes the place of, besides that
    const char* lodSpray[2] = {};   // the same of the spray of the falls. What of it lies on the water is hidden
    f32 shallow[3], deep[3], skyColor[3] = {1.0f, 1.0f, 1.0f};
    f32 murk, skyTint, glints = 0.35f;
    f32 mirror = 0.85f; // how clear full reflections are, 0 for a faint wash to 1
    f32 grayness = 0.0f; // see monado::WaterView
    f32 foam = 1.0f; // how much of it is at the edges and around things, 0 to 1
    f32 surfTime = 6.4f;   // in seconds, for a wave that runs up the beach and back. WATER_PERIOD is a multiple of it
    f32 surfReach = 0.0f;  // 0 for none
    f32 dazzle = 0.0f;     // see monado::WaterView
    f32 surfRun = 0.0f;    // how far it runs up at most, in meters along the ground. 0 for no end
    bool isRiver = false;  // it runs downhill, so there is no one level for the map of its banks
    bool flows = false;    // with the current of the game that carries swimmers
    f32 stir = 0.0f;       // see monado::WaterView
    f32 wind = 0.65f;      // the way the waves run, as an angle from x to z
    f32 floorEnd = 0.0f;   // how deep the ground is where it ends, in meters. 0 if it does not
    bool isWider = false;  // see addShores
    const char* surf = nullptr; // texture of the surf of the game, of the things in LOD::LODManager. This one takes its
                                // place
    f32 highest = 1e6f; // what is above has the look of the next row, or stays as it is, see getLookAt
};
const Look kLooks[] = {
    {.map = 101, // Colony 9
     .shallow = {0.29f, 0.55f, 0.64f},
     .deep = {0.106f, 0.30f, 0.45f},
     .skyColor = {0.92f, 1.01f, 1.13f},
     .murk = 1.0f,
     .skyTint = 0.15f,
     .surfTime = 16.0f,
     .surfReach = 0.26f,
     .isWider = true,
     .surf = "test009"},
    {.map = 102, // Colony 9 at the end of the story, at the sea
     .shallow = {0.29f, 0.55f, 0.64f},
     .deep = {0.106f, 0.30f, 0.45f},
     .skyColor = {0.92f, 1.01f, 1.13f},
     .murk = 1.0f,
     .skyTint = 0.15f},
    {.map = 201, // Tephra Cave
     .materials = {"si_mizu"},
     .falls = {"s_taki"},
     .shallow = {0.55f, 1.16f, 0.98f},
     .deep = {0.10f, 0.58f, 0.62f},
     .skyColor = {1.31f, 1.03f, 0.94f},
     .murk = 0.80f,
     .skyTint = 0.60f,
     .foam = 0.3f},
    {.map = 201, // its springs
     .materials = {"m2_1f_water"},
     .shallow = {0.17f, 0.99f, 1.20f},
     .deep = {0.043f, 0.58f, 0.85f},
     .skyColor = {0.92f, 1.28f, 1.41f},
     .murk = 1.30f,
     .skyTint = 0.60f,
     .foam = 0.2f},
    {.map = 301, // Bionis' Leg
     .falls = {"taki01"},
     .shallow = {0.40f, 0.62f, 0.70f},
     .deep = {0.16f, 0.34f, 0.46f},
     .skyColor = {1.12f, 1.08f, 1.04f},
     .murk = 1.85f,
     .skyTint = 0.22f,
     .grayness = 0.25f,
     .foam = 0.65f,
     .flows = true},
    {.map = 301, // its marsh
     .materials = {"numa_water03"},
     .shallow = {0.45f, 0.46f, 0.40f},
     .deep = {0.20f, 0.21f, 0.19f},
     .skyColor = {0.85f, 0.82f, 0.72f},
     .murk = 1.00f,
     .skyTint = 0.50f,
     .foam = 0.0f},
    {.map = 301, // its river
     .materials = {"mizu03_cl"},
     .hidden = {"mizu03_cl2"},
     .shallow = {0.44f, 0.58f, 0.68f},
     .deep = {0.26f, 0.38f, 0.48f},
     .skyColor = {1.10f, 1.08f, 1.05f},
     .murk = 1.55f,
     .skyTint = 0.25f,
     .grayness = 0.45f,
     .foam = 0.65f,
     .isRiver = true,
     .flows = true,
     .stir = 1.2f},
    {.map = 401, // Colony 6
     .materials = {"ma0401_water01"},
     .shallow = {0.66f, 0.74f, 0.80f},
     .deep = {0.36f, 0.42f, 0.47f},
     .skyColor = {1.20f, 1.12f, 1.05f},
     .murk = 1.30f,
     .skyTint = 0.35f,
     .foam = 0.4f,
     .flows = true},
    {.map = 401, // its river
     .materials = {"M_Tnk_river1"},
     .hidden = {"ma0401_water04"},
     .shallow = {0.48f, 0.58f, 0.69f},
     .deep = {0.18f, 0.27f, 0.39f},
     .skyColor = {1.10f, 1.08f, 1.05f},
     .murk = 1.30f,
     .skyTint = 0.35f,
     .foam = 0.6f,
     .isRiver = true,
     .flows = true,
     .stir = 1.0f},
    {.map = 402, // Ether Mine
     .materials = {"v_mizu"},
     .shallow = {0.55f, 0.99f, 1.48f},
     .deep = {0.14f, 0.33f, 0.78f},
     .skyColor = {1.50f, 1.50f, 1.40f},
     .murk = 0.80f,
     .skyTint = 0.60f,
     .foam = 0.4f},
    {.map = 501, // Satorl Marsh
     .materials = {"m5010_mizu_test_02"},
     .falls = {"m5010_mizu03_cl_01", "m5010_mizu03_cl_04a"},
     .shallow = {0.72f, 0.69f, 0.69f},
     .deep = {0.38f, 0.40f, 0.46f},
     .skyColor = {1.46f, 1.35f, 1.29f},
     .murk = 2.50f,
     .skyTint = 0.15f,
     .glints = 0.0f, // it lies in fog
     .grayness = 1.0f, // as its rivers
     .foam = 0.0f,
     .flows = true},
    {.map = 501, // its rivers
     .materials = {"m5010_z_rivar_03"},
     .hidden = {"m5010_z_s_mizu03_cl_03"},
     .shallow = {0.72f, 0.69f, 0.69f},
     .deep = {0.38f, 0.40f, 0.46f},
     .skyColor = {1.46f, 1.35f, 1.29f},
     .murk = 2.50f,
     .skyTint = 0.15f,
     .glints = 0.0f,
     .grayness = 1.0f,
     .foam = 0.6f,
     .isRiver = true,
     .flows = true,
     .stir = 1.2f},
    {.map = 601, // Makna Forest, its river
     .materials = {"Z_watar_renba"},
     .shallow = {0.73f, 0.76f, 0.45f},
     .deep = {0.35f, 0.40f, 0.23f},
     .skyColor = {1.10f, 1.16f, 1.08f},
     .murk = 1.60f,
     .skyTint = 0.50f,
     .foam = 0.2f,
     .flows = true},
    {.map = 601, // the stream above it
     .materials = {"mizu_no_test_kansei_lambert355"},
     .shallow = {0.66f, 0.62f, 0.45f},
     .deep = {0.33f, 0.31f, 0.20f},
     .skyColor = {1.10f, 1.10f, 1.05f},
     .murk = 1.50f,
     .skyTint = 0.35f,
     .foam = 0.3f,
     .isRiver = true,
     .flows = true,
     .stir = 0.3f},
    {.map = 601, // the Sparkling Pool
     .materials = {"mizu_kirei"},
     .hidden = {"lambert349", "mizu_kirei_0"},
     .shallow = {0.79f, 1.00f, 1.02f},
     .deep = {0.18f, 0.53f, 0.65f},
     .skyColor = {1.49f, 1.03f, 0.96f},
     .murk = 0.80f,
     .skyTint = 0.50f,
     .glints = 0.6f,
     .foam = 0.4f},
    {.map = 601, // the lake and the river below the Great Makna Falls
     .lodWater = "test013",
     .lodFalls = {"test020", "test021"},
     .lodHidden = {"test012", "test016", "test022"},
     .lodSpray = {"test018"},
     .shallow = {0.74f, 0.82f, 0.64f},
     .deep = {0.38f, 0.47f, 0.39f},
     .skyColor = {1.10f, 1.10f, 1.05f},
     .murk = 1.70f,
     .skyTint = 0.35f,
     .foam = 0.4f,
     .flows = true,
     .stir = 1.8f},
    {.map = 701, // Frontier Village, inside. Its ceiling is the ground of the lake above
     .materials = {"water02_IN"},
     .shallow = {0.64f, 1.70f, 1.70f},
     .deep = {0.18f, 1.33f, 1.36f},
     .skyColor = {1.44f, 1.35f, 1.33f},
     .murk = 0.60f,
     .skyTint = 0.60f,
     .foam = 0.4f,
     .highest = 100.0f},
    {.map = 701, // the reservoir below it
     .shallow = {0.42f, 0.47f, 0.47f},
     .deep = {0.22f, 0.25f, 0.25f},
     .skyColor = {0.65f, 0.63f, 0.60f},
     .murk = 0.90f,
     .skyTint = 0.30f,
     .foam = 0.4f,
     .highest = 100.0f},
    {.map = 701, // the lake above it
     .shallow = {0.88f, 0.95f, 0.95f},
     .deep = {0.55f, 0.61f, 0.62f},
     .skyColor = {1.15f, 1.05f, 0.98f},
     .murk = 0.90f,
     .skyTint = 0.35f,
     .foam = 0.4f},
    {.map = 1001, // Eryth Sea
     .shallow = {0.45f, 1.35f, 1.30f},
     .deep = {0.08f, 1.00f, 1.08f},
     .murk = 2.2f,
     .skyTint = 0.35f,
     .mirror = 0.5f,
     .surfTime = 4.0f,
     .surfReach = 0.40f,
     .dazzle = 0.6f,
     .floorEnd = 1.0f,
     .isWider = true,
     .surf = "test016"},
    {.map = 1101, // Alcamoth, its Great Hall
     .materials = {"mizu_situnai_slow_bMaterial"},
     .hidden = {"v_mizu_hayai_situnai"},
     .shallow = {0.46f, 1.03f, 1.07f},
     .deep = {0.20f, 0.67f, 0.75f},
     .skyColor = {1.01f, 1.02f, 1.04f},
     .murk = 0.60f,
     .skyTint = 0.60f,
     .foam = 0.4f},
    {.map = 1301, // Valak Mountain
     .materials = {"m13_water"},
     .shallow = {0.40f, 0.54f, 0.64f},
     .deep = {0.14f, 0.23f, 0.31f},
     .skyColor = {0.92f, 1.00f, 1.08f},
     .murk = 0.90f,
     .skyTint = 0.30f,
     .glints = 0.12f,
     .foam = 0.4f},
    {.map = 1301, // the lake in its cave
     .materials = {"wat_naka"},
     .shallow = {0.40f, 0.58f, 0.66f},
     .deep = {0.075f, 0.175f, 0.26f},
     .skyColor = {0.38f, 0.44f, 0.51f},
     .murk = 0.90f,
     .skyTint = 0.15f,
     .foam = 0.4f},
    {.map = 1601, // Fallen Arm, the pool of the Hidden Machina Village
     .materials = {"water02"},
     .shallow = {0.50f, 0.84f, 0.96f},
     .deep = {0.26f, 0.60f, 0.78f},
     .skyColor = {1.05f, 1.12f, 1.18f},
     .murk = 0.13f, // so that the sunken village shows
     .skyTint = 0.30f,
     .mirror = 0.0f, // its dark ceiling would hide it too
     .foam = 0.5f},
    {.map = 1601, // the sea around it
     .hidden = {"nami_bb"},
     .shallow = {0.55f, 1.12f, 1.12f},
     .deep = {0.17f, 0.78f, 0.95f},
     .skyColor = {1.12f, 1.06f, 1.02f},
     .murk = 1.40f,
     .skyTint = 0.30f,
     .mirror = 0.5f,
     .surfReach = 0.35f,
     .surfRun = 3.5f, // the beach is almost flat
     .wind = 1.40f, // towards the beach
     .isWider = true},
    {.map = 1701, // Mechonis Field. It hurts to swim in it
     .shallow = {0.42f, 0.32f, 0.42f},
     .deep = {0.14f, 0.10f, 0.17f},
     .skyColor = {0.97f, 0.82f, 1.06f},
     .murk = 40.0f, // it hides who swims in it
     .skyTint = 0.40f,
     .glints = 0.3f,
     .foam = 0.3f},
    {.map = 2101, // Bionis' Interior, glowing emerald-teal acid & ether pools
     .materials = {"m5010_mizu_DOKU", "ether"},
     .shallow = {0.18f, 1.15f, 0.72f},
     .deep = {0.04f, 0.62f, 0.42f},
     .skyColor = {0.65f, 1.25f, 0.95f},
     .murk = 1.00f,
     .skyTint = 0.45f,
     .glints = 0.20f,
     .mirror = 0.45f,
     .foam = 0.50f},
    {.map = 2101, // Bionis' Interior, secondary ether pools
     .materials = {"ether1", "etherB"},
     .shallow = {0.18f, 1.15f, 0.72f},
     .deep = {0.04f, 0.62f, 0.42f},
     .skyColor = {0.65f, 1.25f, 0.95f},
     .murk = 1.00f,
     .skyTint = 0.45f,
     .glints = 0.20f,
     .mirror = 0.45f,
     .foam = 0.50f},
};

CScnItemModelNw4r* s_map = nullptr;
int s_mapId = 0;
u32 s_thingsSerial = 0; // LOD::LODManager::mFileSerial of the file that build() has read
struct alignas(32) ListPart { // the size of a display list is a multiple of it
    u8 bytes[32];
};
struct Surface {
    const g3d::ResMatData* material;
    const g3d::ResShpData* shape;
    bool isOpaque;              // the game draws it together with the ground
    std::vector<ListPart> rest; // display list of those triangles of the shape that are none, like waterfalls
};
std::vector<Surface> s_surfaces;
std::vector<const g3d::ResMatData*> s_gleams, s_hidden;

using map_mesh::Point;
struct Triangle {
    Point corners[3];
};
struct Area { // some triangles that follow each other
    const Look* look;
    int fog; // which one of the scene its material has
    std::vector<Triangle> triangles;
    f32 minX, minZ, maxX, maxZ;
};
constexpr size_t AREA_TRIANGLES = 16;
std::vector<Area> s_areas;
std::vector<Point> s_mouths; // corners where rivers go on as a lake, see addRiversToLakes
struct WaterCell {
    math::VEC3 center;
    math::VEC3 halfExtent;
};
struct Kind { // the points of s_points with the same look follow each other
    const Look* look;
    u32 firstPoint, pointCount;
    std::vector<WaterCell> cells;
};
std::vector<Kind> s_kinds;
std::vector<monado::WaterFall> s_falls;
std::vector<monado::WaterInflow> s_inflows; // see addInflows
std::vector<monado::WaterPoint> s_points; // three for each triangle of all surfaces and their shores, see Kind
u64 s_pointsRevision = 0; // bumped whenever s_points is rebuilt or updated in place (e.g. addFlows)

void rebuildKindCells(Kind& kind) {
    constexpr u32 POINTS_PER_CELL = 48; // 16 triangles
    kind.cells.clear();
    const f32 padXZ = std::max(kind.look->surfRun, 2.0f);
    const f32 padY = std::max(kind.look->surfReach, 1.0f);
    const u32 end = kind.firstPoint + kind.pointCount;
    for (u32 i = kind.firstPoint; i < end; i += POINTS_PER_CELL) {
        const u32 chunkEnd = std::min(i + POINTS_PER_CELL, end);
        f32 minX = std::numeric_limits<f32>::max(), minY = minX, minZ = minX;
        f32 maxX = -minX, maxY = -minX, maxZ = -minX;
        for (u32 k = i; k < chunkEnd; k++) {
            const monado::WaterPoint& pt = s_points[k];
            minX = std::min(minX, pt.x);
            minY = std::min(minY, pt.y);
            minZ = std::min(minZ, pt.z);
            maxX = std::max(maxX, pt.x);
            maxY = std::max(maxY, pt.y);
            maxZ = std::max(maxZ, pt.z);
        }
        kind.cells.push_back({math::VEC3(0.5f * (minX + maxX), 0.5f * (minY + maxY), 0.5f * (minZ + maxZ)),
                              math::VEC3(0.5f * (maxX - minX) + padXZ, 0.5f * (maxY - minY) + padY,
                                         0.5f * (maxZ - minZ) + padXZ)});
    }
}

// Water that carries away who swims in it, and the water next to it that does not. From the collision of the map.
struct Current {
    ml::CVec3 corners[3];
    f32 x, z; // in meters a second
    int volume;  // that it is a face of, see CColiVolume::idFlags. Below falls they lie on the others, with a stronger current.
                 // -1 for none
    bool isAdded = false; // one of a river that the game has none for, see addStreams
};
std::vector<Current> s_currents;
u32 s_currentsSerial = 0; // sColiFileSerial of the collision they are from, 0 for none
struct Flow { // of one kind of water, in the picture of one player
    const Look* look;
    f32 left, top; // of the picture, in pixels
    f64 time; // when it was drawn last, see s_age
    f64 far; // how far it has flowed
    ml::CVec3 eye; // of the camera
    std::shared_ptr<const monado::WallMap> walls;
};
std::vector<Flow> s_flows;
struct Pace {
    f32 speed; // in meters a second
    f32 turn;  // the angle of the first of the WAYS
};
std::map<const Look*, Pace> s_paces; // see addFlows
bool s_hasFlows = false; // whether addFlows is done for these s_points and s_currents,
std::vector<bool> s_flowsWithout; // without these of them, see isOff
constexpr f64 FLOW_PACE = 2.5; // of the pattern on the water, compared to who swims in it
constexpr f32 SLOWEST = 0.05f; // in meters a second. What is slower stands still
constexpr f32 FASTEST = 2.5f;  // in meters a second. Above falls the game pulls swimmers with up to 11
struct Walls { // that come out of the water at one level
    f32 level;
    std::vector<monado::WallLine> lines; // with the rock on their right side, seen from the start
    std::vector<monado::WaterFall> sprays; // see addSprays
    size_t sprayedLines = 0; // how many of the lines have theirs in there already
};
std::vector<Walls> s_walls;
f64 s_age = 0.0; // of the map, in seconds

f64 s_time = 0.0; // in seconds
f32 s_step = 0.0f; // of the last update

bool s_rains = false;
f32 s_rain = 0.0f;             // how much of it there is by now, 0 to 1
constexpr f32 RAIN_TIME = 3.0f; // in seconds, for it to come or go

bool s_isMirroring = false;  // while that picture is drawn
bool s_isBuilt = false;      // whether build() has looked for the water of the map. Not before it is asked for
bool s_isOpaquePass = false; // while the game draws what is not transparent
bool s_hasOpaque = false;    // any of s_surfaces

// For the scene that is being drawn
enum class State { NotDrawn, Drawn, Failed };
State s_state = State::NotDrawn;
CScn* s_scene = nullptr;
ml::DepthView s_picture;

u32 countWaveLayers(g3d::ResMat material) {
    u32 layers = 0;
    for (u32 i = 0; i < material.GetNumResTexPlttInfo(); i++) {
        const char* name = material.GetResTexPlttInfo(i).GetName();
        layers += name != nullptr && std::strncmp(name, WAVES, sizeof(WAVES) - 1) == 0;
    }
    return layers;
}

bool isChosen() { return monado::config::getBetterWater(); }

template <size_t N>
std::vector<const char*> getNames(const char* const (&names)[N]) {
    std::vector<const char*> found;
    std::copy_if(std::begin(names), std::end(names), std::back_inserter(found), [](const char* name) { return name != nullptr; });
    return found;
}

const char* getName(const g3d::ResMat& material) { return material.ofs_to_ptr<char>(material.ref().name); }

bool hasName(const char* const (&names)[2], const char* name) {
    return std::any_of(std::begin(names), std::end(names),
                       [name](const char* other) { return other != nullptr && name != nullptr && std::strcmp(other, name) == 0; });
}

// That of the surfaces with this material, null if they are none.
const Look* findLook(const g3d::ResMat& material) {
    const Look* usual = nullptr;
    for (const Look& look : kLooks) {
        if (look.map == s_mapId) {
            if (hasName(look.materials, getName(material))) {
                return &look;
            }
            if (look.materials[0] == nullptr && look.lodWater == nullptr && usual == nullptr) {
                usual = &look;
            }
        }
    }
    return countWaveLayers(material) >= SURFACE_LAYERS ? usual : nullptr;
}

// The same material can have another look higher up, which is in the next row then.
const Look* getLookAt(const Look* look, f32 height) {
    while (height > look->highest) {
        const Look* next = look + 1;
        if (next == std::end(kLooks) || next->map != look->map || next->materials[0] != look->materials[0]) {
            return nullptr;
        }
        look = next;
    }
    return look;
}

bool isHidden(const g3d::ResMat& material) {
    return std::any_of(std::begin(kLooks), std::end(kLooks), [&](const Look& look) {
        return look.map == s_mapId && hasName(look.hidden, getName(material));
    });
}

void addTriangle(const Look* look, int fog, const Triangle& triangle) {
    if (s_areas.empty() || s_areas.back().look != look || s_areas.back().fog != fog ||
        s_areas.back().triangles.size() >= AREA_TRIANGLES) {
        const Point& first = triangle.corners[0];
        s_areas.push_back({look, fog, {}, first.x, first.z, first.x, first.z});
    }
    Area& area = s_areas.back();
    area.triangles.push_back(triangle);
    for (const Point& point : triangle.corners) {
        area.minX = std::min(area.minX, point.x);
        area.minZ = std::min(area.minZ, point.z);
        area.maxX = std::max(area.maxX, point.x);
        area.maxZ = std::max(area.maxZ, point.z);
    }
}

// 1 if it lies, 0 if it stands. Negative if it has no area.
f32 getFlatness(const Triangle& triangle) {
    const auto& [a, b, c] = triangle.corners;
    const Point ab = {b.x - a.x, b.y - a.y, b.z - a.z}, ac = {c.x - a.x, c.y - a.y, c.z - a.z};
    const f32 x = ab.y * ac.z - ab.z * ac.y, y = ab.z * ac.x - ab.x * ac.z, z = ab.x * ac.y - ab.y * ac.x;
    const f32 length = std::hypot(x, y, z);
    return length < 1e-6f ? -1.0f : std::fabs(y) / length;
}

// Adds the triangles of a shape that are water to s_areas, and to `surface` the others. False if there are none.
bool addSurface(const g3d::ResMdl& model, const g3d::ResShp& shape, const Look* look, Surface& surface) {
    math::MTX34 matrix;
    if (!map_mesh::findMatrix(model, shape, &matrix)) {
        return false;
    }
    std::vector<const u8*> data;
    u32 size = 0;
    const std::vector<map_mesh::Vertex> vertices = map_mesh::readTriangles(shape, &data, &size);
    const std::vector<Point> positions = map_mesh::readPositions(model, shape, matrix);
    std::vector<std::pair<const Look*, Triangle>> triangles;
    std::vector<const u8*> rest;
    for (size_t i = 0; i + 2 < vertices.size(); i += 3) {
        Triangle triangle;
        for (int k = 0; k < 3; k++) {
            if (vertices[i + k].position >= positions.size()) {
                return false;
            }
            triangle.corners[k] = positions[vertices[i + k].position];
        }
        const auto& [a, b, c] = triangle.corners;
        const f32 flatness = getFlatness(triangle);
        if (flatness < 0.0f) {
            continue;
        }
        const Look* own = getLookAt(look, std::max({a.y, b.y, c.y}));
        if (own != nullptr && flatness >= (own->isRiver ? MIN_RIVER_FLATNESS : MIN_FLATNESS)) {
            triangles.push_back({own, triangle});
        } else {
            rest.insert(rest.end(), {data[i], data[i + 1], data[i + 2]});
        }
    }
    if (triangles.empty() || rest.size() > 0xFFFF) {
        return false;
    }
    const int fog = g3d::ResMat(const_cast<g3d::ResMatData*>(surface.material)).GetResMatMisc().GetFogIdx();
    for (const auto& [own, triangle] : triangles) {
        addTriangle(own, fog, triangle);
    }
    if (!rest.empty()) {
        std::vector<u8> list = {GX_TRIANGLES | GX_VTXFMT0, (u8)(rest.size() >> 8), (u8)rest.size()};
        for (const u8* vertex : rest) {
            list.insert(list.end(), vertex, vertex + size);
        }
        surface.rest.resize((list.size() + sizeof(ListPart) - 1) / sizeof(ListPart)); // with zeros, which do nothing
        std::memcpy(surface.rest.data(), list.data(), list.size());
    }
    return true;
}

// Makes the surfaces wider that need it. Those of the game end a few meters before the beach, where a texture hides
// their edge.
void addShores(const Look* look) {
    using Corner = std::pair<s32, s32>; // in centimeters
    const auto getCorner = [](const Point& point) {
        return Corner(std::lround(point.x * 100.0f), std::lround(point.z * 100.0f));
    };
    struct Edge {
        Point start, end, opposite;
        u32 triangles;
    };
    std::map<std::pair<Corner, Corner>, Edge> edges;
    for (const Area& area : s_areas) {
        for (const Triangle& triangle : area.triangles) {
            for (int i = 0; i < 3 && area.look == look; i++) {
                const Point &start = triangle.corners[i], &end = triangle.corners[(i + 1) % 3];
                const Corner a = getCorner(start), b = getCorner(end);
                edges.try_emplace({std::min(a, b), std::max(a, b)}, Edge{start, end, triangle.corners[(i + 2) % 3], 0})
                    .first->second.triangles++;
            }
        }
    }
    for (const auto& [key, edge] : edges) {
        const Point &a = edge.start, &b = edge.end, &c = edge.opposite;
        const f32 length = std::hypot(b.x - a.x, b.z - a.z);
        if (edge.triangles != 1 || length < 0.01f) {
            continue;
        }
        const f32 alongX = (b.x - a.x) / length * SHORE_WIDTH, alongZ = (b.z - a.z) / length * SHORE_WIDTH;
        const bool isLeft = alongX * (c.z - a.z) - alongZ * (c.x - a.x) > 0.0f; // the triangle
        const f32 outX = isLeft ? alongZ : -alongZ, outZ = isLeft ? -alongX : alongX;
        // Longer at both ends, for the corners
        const monado::WaterPoint innerA = {a.x - alongX, a.y, a.z - alongZ, 1.0f, 0, {0, 0}, 0};
        const monado::WaterPoint innerB = {b.x + alongX, b.y, b.z + alongZ, 1.0f, 0, {0, 0}, 0};
        const monado::WaterPoint outerA = {innerA.x + outX, a.y, innerA.z + outZ, 1.0f, 0, {0, 0}, 0};
        const monado::WaterPoint outerB = {innerB.x + outX, b.y, innerB.z + outZ, 1.0f, 0, {0, 0}, 0};
        s_points.insert(s_points.end(), {innerA, innerB, outerA, outerA, innerB, outerB});
    }
}

// Where a river ends in a lake, the last of it lies at the level of that. It gets the look of the lake, or a line would
// show between them.
void addRiversToLakes() {
    constexpr f32 NEAR = 5.0f; // in meters
    std::vector<std::tuple<const Look*, int, Triangle>> found;
    for (Area& area : s_areas) {
        if (!area.look->isRiver) {
            continue;
        }
        const Area* lake = nullptr;
        const auto isInLake = [&](const Triangle& triangle) {
            const auto& [a, b, c] = triangle.corners;
            const auto [low, high] = std::minmax({a.y, b.y, c.y});
            const auto [minX, maxX] = std::minmax({a.x, b.x, c.x});
            const auto [minZ, maxZ] = std::minmax({a.z, b.z, c.z});
            const auto other = std::find_if(s_areas.begin(), s_areas.end(), [&](const Area& o) {
                return !o.look->isRiver && o.minX < maxX + NEAR && o.maxX > minX - NEAR && o.minZ < maxZ + NEAR && o.maxZ > minZ - NEAR &&
                       std::fabs(o.triangles[0].corners[0].y - low) < 0.1f && high - low < 0.1f;
            });
            lake = other != s_areas.end() ? &*other : nullptr;
            return lake != nullptr;
        };
        const auto end = std::remove_if(area.triangles.begin(), area.triangles.end(), [&](const Triangle& triangle) {
            if (isInLake(triangle)) {
                found.push_back({lake->look, lake->fog, triangle});
                s_mouths.insert(s_mouths.end(), std::begin(triangle.corners), std::end(triangle.corners));
                return true;
            }
            return false;
        });
        area.triangles.erase(end, area.triangles.end());
    }
    const auto end = std::remove_if(s_areas.begin(), s_areas.end(), [](const Area& area) { return area.triangles.empty(); });
    s_areas.erase(end, s_areas.end());
    for (const auto& [look, fog, triangle] : found) {
        addTriangle(look, fog, triangle);
    }
}

// The point of a triangle that is closest in x and z, with its height there.
Point findClosest(const Triangle& triangle, const ml::CVec3& place) {
    const auto& [a, b, c] = triangle.corners;
    const f32 area = (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
    if (std::fabs(area) > 1e-6f) {
        const f32 v = ((place.x - a.x) * (c.z - a.z) - (place.z - a.z) * (c.x - a.x)) / area;
        const f32 w = ((b.x - a.x) * (place.z - a.z) - (b.z - a.z) * (place.x - a.x)) / area;
        if (v >= 0.0f && w >= 0.0f && v + w <= 1.0f) {
            return {place.x, a.y + v * (b.y - a.y) + w * (c.y - a.y), place.z};
        }
    }
    Point closest = a;
    f32 distance = std::numeric_limits<f32>::max();
    for (int i = 0; i < 3; i++) {
        const Point &start = triangle.corners[i], &end = triangle.corners[(i + 1) % 3];
        const f32 x = end.x - start.x, z = end.z - start.z;
        const f32 part = std::clamp(((place.x - start.x) * x + (place.z - start.z) * z) / std::max(x * x + z * z, 1e-6f),
                                    0.0f, 1.0f);
        const Point point = {start.x + part * x, start.y + part * (end.y - start.y), start.z + part * z};
        const f32 toPoint = std::hypot(point.x - place.x, point.z - place.z);
        if (toPoint < distance) {
            distance = toPoint;
            closest = point;
        }
    }
    return closest;
}

struct Closest {
    const Look* look;
    int fog;
    f32 level;
    f32 toSide; // how far away it is, without the height
};

// The surface that is closest, with its height there, of those with this look or of all. There must be one.
Closest findSurface(const ml::CVec3& place, const Look* look = nullptr) {
    Closest closest = {};
    f32 distance = std::numeric_limits<f32>::max();
    for (const Area& area : s_areas) {
        if (look != nullptr && area.look != look) {
            continue;
        }
        const f32 x = std::max({area.minX - place.x, place.x - area.maxX, 0.0f});
        const f32 z = std::max({area.minZ - place.z, place.z - area.maxZ, 0.0f});
        if (x * x + z * z >= distance) {
            continue;
        }
        for (const Triangle& triangle : area.triangles) {
            const Point point = findClosest(triangle, place);
            const f32 toX = point.x - place.x, toY = point.y - place.y, toZ = point.z - place.z;
            const f32 toPoint = toX * toX + toY * toY + toZ * toZ;
            if (toPoint < distance) {
                distance = toPoint;
                closest = {area.look, area.fog, point.y, std::hypot(toX, toZ)};
            }
        }
    }
    return closest;
}

// Adds the stretches of a side of a river where no more water lies behind it. Its parts, and the lakes that it runs into,
// do not always share their corners, or lie on each other.
void addBanks(const Point& a, const Point& b, const Point& opposite, std::vector<std::pair<Point, Point>>& banks) {
    constexpr f32 STRETCH = 1.0f, BEHIND = 0.25f, SAME = 0.25f; // in meters
    const f32 x = b.x - a.x, z = b.z - a.z, length = std::hypot(x, z);
    if (length < 0.01f) {
        return;
    }
    const f32 out = ((opposite.x - a.x) * z - (opposite.z - a.z) * x > 0.0f ? -BEHIND : BEHIND) / length;
    const int count = std::max((int)std::ceil(length / STRETCH), 1);
    const auto getPoint = [&](f32 share) { return Point{a.x + share * x, a.y + share * (b.y - a.y), a.z + share * z}; };
    int first = -1; // of the stretches in a row that are a bank
    for (int i = 0; i <= count; i++) {
        bool isBank = false;
        if (i < count) {
            const Point middle = getPoint((i + 0.5f) / count);
            const Closest behind = findSurface({middle.x + out * z, middle.y, middle.z - out * x});
            isBank = behind.toSide > 0.5f * BEHIND || std::fabs(behind.level - middle.y) > SAME;
        }
        if (isBank && first < 0) {
            first = i;
        } else if (!isBank && first >= 0) {
            banks.push_back({getPoint((f32)first / count), getPoint((f32)i / count)});
            first = -1;
        }
    }
}

// Of WaterPoint.
int8_t toByte(f32 part) { return (int8_t)std::lround(127.0f * std::clamp(part, -1.0f, 1.0f)); }

// The triangles of a river, in small pieces that know how far they are from its edge.
void addRiver(const Look* look) {
    constexpr f32 PIECE = 1.5f, FARTHEST = 4.0f, LONG = 2000.0f; // in meters
    // For all the water of a map. These are 3 of the 8 MB that Aurora has for the corners of a frame at first,
    // and twice as many with two players. It only makes more room between frames, and too many in one end the game
    constexpr size_t MOST_POINTS = 150000;
    using Corner = std::array<s32, 3>; // in centimeters
    using Side = std::pair<Point, Point>;
    const auto getCorner = [](const Point& p) {
        return Corner{(s32)std::lround(p.x * 100.0f), (s32)std::lround(p.y * 100.0f), (s32)std::lround(p.z * 100.0f)};
    };
    struct Edge {
        Point a, b, opposite;
        u32 triangles; // that have it
    };
    std::map<std::pair<Corner, Corner>, Edge> sides;
    for (const Area& area : s_areas) {
        for (const Triangle& triangle : area.triangles) {
            for (int i = 0; i < 3 && area.look == look; i++) {
                const Point &a = triangle.corners[i], &b = triangle.corners[(i + 1) % 3];
                const Corner first = getCorner(a), second = getCorner(b);
                sides.try_emplace({std::min(first, second), std::max(first, second)}, Edge{a, b, triangle.corners[(i + 2) % 3], 0})
                    .first->second.triangles++;
            }
        }
    }
    // How steep it is, evened out at the corners, so that the triangles do not show
    std::map<Corner, std::pair<f32, f32>> falling; // with the area
    for (const Area& area : s_areas) {
        if (area.look != look) {
            continue;
        }
        for (const Triangle& triangle : area.triangles) {
            const auto& [a, b, c] = triangle.corners;
            const f32 size = std::fabs((b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x));
            const f32 flatness = std::clamp(getFlatness(triangle), 0.01f, 1.0f);
            for (int i = 0; i < 3; i++) {
                auto& [sum, total] = falling[getCorner(triangle.corners[i])];
                sum += size * std::sqrt(1.0f - flatness * flatness) / flatness;
                total += size;
            }
        }
    }
    struct Piece {
        Triangle triangle;
        std::array<f32, 3> steep;
    };
    std::vector<Side> edges;
    for (const auto& [key, side] : sides) {
        const auto isMouth = [](const Point& p) {
            return std::any_of(s_mouths.begin(), s_mouths.end(), [&](const Point& m) {
                return std::hypot(m.x - p.x, m.y - p.y, m.z - p.z) < 0.02f;
            });
        };
        if (side.triangles == 1 && !(isMouth(side.a) && isMouth(side.b))) {
            addBanks(side.a, side.b, side.opposite, edges);
        }
    }
    // Coarser where there is much of it
    f32 banks = 0.0f;
    for (const auto& [a, b] : edges) {
        banks += std::hypot(b.x - a.x, b.z - a.z);
    }
    const f32 most = banks > LONG ? 2.0f * PIECE : PIECE;
    for (const Area& area : s_areas) {
        for (const Triangle& whole : area.triangles) {
            if (area.look != look) {
                continue;
            }
            const auto [minX, maxX] = std::minmax({whole.corners[0].x, whole.corners[1].x, whole.corners[2].x});
            const auto [minZ, maxZ] = std::minmax({whole.corners[0].z, whole.corners[1].z, whole.corners[2].z});
            std::vector<Side> near;
            for (const Side& side : edges) {
                if (std::max(side.first.x, side.second.x) > minX - FARTHEST && std::min(side.first.x, side.second.x) < maxX + FARTHEST &&
                    std::max(side.first.z, side.second.z) > minZ - FARTHEST && std::min(side.first.z, side.second.z) < maxZ + FARTHEST) {
                    near.push_back(side);
                }
            }
            Piece first = {whole, {}};
            for (int i = 0; i < 3; i++) {
                const auto& [sum, total] = falling[getCorner(whole.corners[i])];
                first.steep[i] = sum / std::max(total, 1e-6f);
            }
            std::vector<Piece> pieces = {first};
            while (!pieces.empty()) {
                const Piece piece = pieces.back();
                pieces.pop_back();
                int longest = 0;
                f32 length = 0.0f;
                for (int i = 0; i < 3; i++) {
                    const Point &a = piece.triangle.corners[i], &b = piece.triangle.corners[(i + 1) % 3];
                    if (std::hypot(b.x - a.x, b.z - a.z) > length) {
                        length = std::hypot(b.x - a.x, b.z - a.z);
                        longest = i;
                    }
                }
                // Further than that from every edge, one piece is as good as many
                const auto& corners = piece.triangle.corners;
                const f32 x = (corners[0].x + corners[1].x + corners[2].x) / 3.0f, z = (corners[0].z + corners[1].z + corners[2].z) / 3.0f;
                const bool isNear = std::any_of(near.begin(), near.end(), [&](const Side& side) {
                    return monado::WallLine{side.first.x, side.first.z, side.second.x, side.second.z}.getDistance(x, z) < FARTHEST + 0.67f * length; // no corner is further from the middle
                });
                if (length > most && isNear && s_points.size() < MOST_POINTS) {
                    const Point &a = corners[longest], &b = corners[(longest + 1) % 3], &c = corners[(longest + 2) % 3];
                    const f32 atA = piece.steep[longest], atB = piece.steep[(longest + 1) % 3], atC = piece.steep[(longest + 2) % 3];
                    const Point middle = {0.5f * (a.x + b.x), 0.5f * (a.y + b.y), 0.5f * (a.z + b.z)};
                    pieces.push_back({{{a, middle, c}}, {atA, 0.5f * (atA + atB), atC}});
                    pieces.push_back({{{middle, b, c}}, {0.5f * (atA + atB), atB, atC}});
                    continue;
                }
                for (int i = 0; i < 3; i++) {
                    const Point& point = piece.triangle.corners[i];
                    f32 distance = FARTHEST;
                    for (const Side& side : near) {
                        distance = std::min(distance, monado::WallLine{side.first.x, side.first.z, side.second.x, side.second.z}.getDistance(point.x, point.z));
                    }
                    s_points.push_back({point.x, point.y, point.z, -std::max(distance, 0.001f), toByte(piece.steep[i]), {0, 0}, 0});
                }
            }
        }
    }
}

// Finds the lines at which the waterfalls of the map meet the water. Needs its surfaces.
void addFalls(const g3d::ResMdl& model, const LOD::LODManager* things) {
    struct Cut { // of a triangle
        Point start, end;
        int group;
        const Look* look; // of the water
    };
    std::vector<Cut> cuts;
    struct Corner {
        Point point;
        f32 alpha;
    };
    std::vector<Corner> all; // of the waterfalls, three for each triangle
    map_mesh::forEachDraw(model, "DrawXlu", [&](u32 materialId, u32 shapeId) {
        const char* name = getName(model.GetResMat((int)materialId));
        const bool isFall = std::any_of(std::begin(kLooks), std::end(kLooks), [name](const Look& look) {
            return look.map == s_mapId && hasName(look.falls, name);
        });
        const g3d::ResShp shape = model.GetResShp((int)shapeId);
        math::MTX34 matrix;
        if (!isFall || !map_mesh::findMatrix(model, shape, &matrix)) {
            return;
        }
        const std::vector<map_mesh::Vertex> vertices = map_mesh::readTriangles(shape);
        const std::vector<Point> positions = map_mesh::readPositions(model, shape, matrix);
        const std::vector<f32> alphas = map_mesh::readAlphas(model, shape);
        for (const map_mesh::Vertex& vertex : vertices) {
            if (vertex.position >= positions.size() || vertex.color >= alphas.size()) {
                return;
            }
        }
        for (const map_mesh::Vertex& vertex : vertices) {
            all.push_back({positions[vertex.position], alphas[vertex.color]});
        }
    });
    for (const Look& look : kLooks) {
        if (things != nullptr && look.map == s_mapId && look.lodFalls[0] != nullptr) {
            for (const auto& [place, alpha] : things->readTriangles(getNames(look.lodFalls))) {
                all.push_back({{place.x, place.y, place.z}, alpha});
            }
        }
    }
    for (size_t i = 0; i + 2 < all.size(); i += 3) {
        const Point corners[3] = {all[i].point, all[i + 1].point, all[i + 2].point};
        const auto [low, high] = std::minmax({corners[0].y, corners[1].y, corners[2].y});
        const ml::CVec3 middle((corners[0].x + corners[1].x + corners[2].x) / 3.0f, low,
                               (corners[0].z + corners[1].z + corners[2].z) / 3.0f);
        const Closest surface = findSurface(middle);
        if (surface.look == nullptr || surface.toSide > 4.0f) {
            continue; // it lands elsewhere
        }
        const f32 level = surface.level;
        // Some end a bit above it
        const f32 cut = std::max(level, low + 0.01f);
        if (low >= level + 1.0f || high <= cut) {
            continue;
        }
        Point ends[2];
        int count = 0;
        for (int k = 0; k < 3; k++) {
            const Point &a = corners[k], &b = corners[(k + 1) % 3];
            if ((a.y < cut) != (b.y < cut) && count < 2) {
                const f32 part = (cut - a.y) / (b.y - a.y);
                ends[count++] = {a.x + part * (b.x - a.x), level, a.z + part * (b.z - a.z)};
            }
        }
        cuts.push_back({ends[0], ends[1], (int)cuts.size(), surface.look});
    }
    // Those that touch are one fall. Most have several layers close to each other
    constexpr f32 CLOSE = 8.0f;
    const auto areClose = [](const Point& a, const Point& b) {
        return std::hypot(a.x - b.x, a.z - b.z) < CLOSE && std::fabs(a.y - b.y) < 0.5f;
    };
    for (bool isChanged = true; isChanged;) {
        isChanged = false;
        for (Cut& a : cuts) {
            for (const Cut& b : cuts) {
                if (b.group < a.group && (areClose(a.start, b.start) || areClose(a.start, b.end) ||
                                          areClose(a.end, b.start) || areClose(a.end, b.end))) {
                    a.group = b.group;
                    isChanged = true;
                }
            }
        }
    }
    // Whole walls of them are several, for they are not straight
    constexpr f32 LONGEST = 100.0f, PART = 80.0f;
    const int firstPart = (int)cuts.size(); // the groups so far have the numbers below
    int nextGroup = firstPart;
    for (int group = 0; group < firstPart; group++) {
        Point start = {}, end = {};
        f32 length = 0.0f;
        for (const Cut& a : cuts) {
            for (const Cut& b : cuts) {
                const f32 toEnd = std::hypot(b.end.x - a.start.x, b.end.z - a.start.z);
                if (a.group == group && b.group == group && toEnd > length) {
                    length = toEnd;
                    start = a.start;
                    end = b.end;
                }
            }
        }
        if (length <= LONGEST) {
            continue;
        }
        const int parts = (int)std::ceil(length / PART);
        for (Cut& cut : cuts) {
            if (cut.group == group) {
                const f32 toX = 0.5f * (cut.start.x + cut.end.x) - start.x, toZ = 0.5f * (cut.start.z + cut.end.z) - start.z;
                const f32 along = (toX * (end.x - start.x) + toZ * (end.z - start.z)) / (length * length);
                cut.group = nextGroup + std::clamp((int)(along * (f32)parts), 0, parts - 1);
            }
        }
        nextGroup += parts;
    }
    for (int group = 0; group < nextGroup; group++) {
        std::vector<Point> points;
        const Look* look = nullptr; // of the water
        for (const Cut& cut : cuts) {
            if (cut.group == group) {
                look = cut.look;
                points.insert(points.end(), {cut.start, cut.end});
            }
        }
        if (points.empty()) {
            continue;
        }
        // The longest way through them, and how far the others are from it
        monado::WaterFall fall = {};
        f32 length = 0.0f;
        for (const Point& a : points) {
            for (const Point& b : points) {
                if (std::hypot(b.x - a.x, b.z - a.z) > length) {
                    length = std::hypot(b.x - a.x, b.z - a.z);
                    fall.line[0] = a.x, fall.line[1] = a.z, fall.line[2] = b.x, fall.line[3] = b.z;
                }
            }
        }
        if (length < 0.5f) {
            continue;
        }
        const f32 x = (fall.line[2] - fall.line[0]) / length, z = (fall.line[3] - fall.line[1]) / length;
        f32 left = 0.0f, right = 0.0f;
        for (const Point& point : points) {
            const f32 side = (point.x - fall.line[0]) * z - (point.z - fall.line[1]) * x;
            left = std::min(left, side);
            right = std::max(right, side);
        }
        const f32 middle = 0.5f * (left + right);
        for (int end = 0; end < 2; end++) {
            fall.line[2 * end] += middle * z;
            fall.line[2 * end + 1] -= middle * x;
        }
        fall.width = 0.5f * (right - left);
        fall.level = points[0].y;
        for (const auto& [point, alpha] : all) {
            const f32 along = std::clamp((point.x - fall.line[0]) * x + (point.z - fall.line[1]) * z, 0.0f, length);
            if (std::hypot(point.x - fall.line[0] - along * x, point.z - fall.line[1] - along * z) < fall.width + 12.0f) {
                fall.height = std::max(fall.height, point.y - fall.level);
            }
        }
        if (fall.height < 3.0f) {
            continue; // the upper edge of one
        }
        // Its sides are transparent. Only what shows a bit higher up stirs the water
        const f32 height = fall.level + std::min(8.0f, 0.3f * fall.height);
        struct Piece { // of the fall at that height
            f32 along[2], solid[2];
        };
        std::vector<Piece> pieces;
        f32 strongest = 0.0f;
        for (size_t i = 0; i + 2 < all.size(); i += 3) {
            Piece piece;
            int count = 0;
            for (int k = 0; k < 3; k++) {
                const Corner &a = all[i + k], &b = all[i + (k + 1) % 3];
                if ((a.point.y < height) == (b.point.y < height) || count == 2) {
                    continue;
                }
                const f32 part = (height - a.point.y) / (b.point.y - a.point.y);
                const f32 toX = a.point.x + part * (b.point.x - a.point.x) - fall.line[0];
                const f32 toZ = a.point.z + part * (b.point.z - a.point.z) - fall.line[1];
                const f32 along = toX * x + toZ * z;
                if (std::fabs(toX * z - toZ * x) < fall.width + 12.0f && along > -4.0f && along < length + 4.0f) {
                    piece.along[count] = along;
                    piece.solid[count++] = a.alpha + part * (b.alpha - a.alpha);
                }
            }
            if (count == 2) {
                pieces.push_back(piece);
                strongest = std::max({strongest, piece.solid[0], piece.solid[1]});
            }
        }
        const f32 seen = 0.5f * strongest;
        f32 first = length, last = 0.0f;
        for (const auto& [along, solid] : pieces) {
            for (int k = 0; k < 2; k++) {
                if (solid[k] < seen && solid[1 - k] < seen) {
                    break;
                }
                const f32 part = solid[k] < seen ? (seen - solid[k]) / (solid[1 - k] - solid[k]) : 0.0f;
                const f32 end = along[k] + part * (along[1 - k] - along[k]);
                first = std::min(first, end);
                last = std::max(last, end);
            }
        }
        if (strongest <= 0.0f || last - first < 0.5f) {
            continue;
        }
        const f32 startX = fall.line[0], startZ = fall.line[1];
        fall.line[0] = startX + first * x;
        fall.line[1] = startZ + first * z;
        fall.line[2] = startX + last * x;
        fall.line[3] = startZ + last * z;
        fall.seed = (f32)s_falls.size();
        std::copy(std::begin(look->shallow), std::end(look->shallow), fall.color);
        s_falls.push_back(fall);
    }
}

// Calls it with the feet of each character that stands or swims in the water, and with how much it swims, from 0 to 1.
// Not for those that are all under water.
template <typename Function>
void forEachSwimmer(CScn* scene, Function function) {
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        const CScnItemModel* model = static_cast<CScnItemModel*>(*it);
        // What has a round shadow walks or swims
        if (model->mPolyShadow == nullptr || isCarried(model) || !isInScene(model)) {
            continue;
        }
        const ml::CVec3& hips = model->mBound.mCenter;
        const f32 level = findSurface(hips).level;
        const ml::CVec3 feet = getFeet(model);
        // Up to where a wave can reach them on the beach
        if (feet.y < level + 0.5f && hips.y + model->mBound.mRadius > level) {
            function(feet, std::clamp((level - hips.y) / 0.3f, 0.0f, 1.0f));
        }
    }
}

// Towards the sun, and its color. None at night, and in the shade of rain clouds it is as dark as the rest.
void findSunLight(monado::WaterView& view) {
    const f32 hour = (f32)s_scene->mLgtCtrl->mTime / 3600.0f;
    const f32 day = std::clamp(std::min(hour - moving_sun::SUNRISE, moving_sun::SUNSET - hour) / 0.5f, 0.0f, 1.0f);
    const CLightEnv& env = s_scene->mLightMan->mLight->mEnv;
    f32 brightest = 0.0f;
    for (u32 i = 0; i < env.mSlotMax[CLightEnv::SLOT_SUNLIT_MAP]; i++) {
        const CLight& light = env.mSlotPtrs[CLightEnv::SLOT_SUNLIT_MAP][i];
        const f32 brightness = (light.mColor.r + light.mColor.g + light.mColor.b) * light.mIntensity;
        if (light.isEnabled() && light.mType == CLight::TYPE_DIRECTIONAL && brightness > brightest) {
            brightest = brightness;
            const character_shadows::Vector toSun = character_shadows::normalize({light.mDir.x, light.mDir.y, light.mDir.z});
            view.toSun[0] = toSun.x;
            view.toSun[1] = toSun.y;
            view.toSun[2] = toSun.z;
            view.sunLight[0] = light.mColor.r * light.mIntensity * day;
            view.sunLight[1] = light.mColor.g * light.mIntensity * day;
            view.sunLight[2] = light.mColor.b * light.mIntensity * day;
        }
    }
}

// What is the same for all water that is in the picture.
monado::WaterView getView() {
    monado::WaterView view = {};
    std::memcpy(view.toView, s_scene->getCameraMtxInv(-1)->m, sizeof(view.toView));
    const ml::CVec3 eye = s_scene->getCameraMtx(-1)->getTranslation();
    view.eye[0] = eye.x;
    view.eye[1] = eye.y;
    view.eye[2] = eye.z;
    const f64 time = std::fmod(s_time + ml::picture_pair::gShift * s_step, (f64)monado::WATER_PERIOD);
    view.time = (f32)(time < 0.0 ? time + monado::WATER_PERIOD : time);
    const ml::CCol4& light = s_scene->mLightMan->mLight->mEnv.mSlotColors[CLightEnv::SLOT_SUNLESS_MAP];
    view.light[0] = light.r;
    view.light[1] = light.g;
    view.light[2] = light.b;
    view.rain = s_rain;
    view.hazeFog = ml::getHazeFog(s_scene);
    if (!s_scene->mLgtCtrl->isIndoor()) {
        findSunLight(view);
    }
    // The closest ones, if there are too many
    std::vector<std::pair<f32, std::array<f32, 4>>> swimmers;
    forEachSwimmer(s_scene, [&](const ml::CVec3& feet, f32 swims) {
        const f32 x = feet.x - eye.x, z = feet.z - eye.z;
        swimmers.push_back({x * x + z * z, {feet.x, feet.z, swims, feet.y}});
    });
    view.swimmerCount = std::min<int>(swimmers.size(), monado::WATER_SWIMMERS);
    std::partial_sort(swimmers.begin(), swimmers.begin() + view.swimmerCount, swimmers.end());
    for (int i = 0; i < view.swimmerCount; i++) {
        std::copy(swimmers[i].second.begin(), swimmers[i].second.end(), view.swimmers[i]);
    }
    // The closest ones, if there are too many
    std::vector<monado::WaterFall> falls = s_falls;
    std::sort(falls.begin(), falls.end(), [&](const monado::WaterFall& a, const monado::WaterFall& b) {
        const auto getDistance = [&](const monado::WaterFall& fall) {
            return std::hypot(0.5f * (fall.line[0] + fall.line[2]) - eye.x, 0.5f * (fall.line[1] + fall.line[3]) - eye.z);
        };
        return getDistance(a) < getDistance(b);
    });
    view.fallCount = std::min<int>(falls.size(), monado::WATER_FALLS);
    std::copy_n(falls.begin(), view.fallCount, view.falls);
    std::vector<monado::WaterInflow> inflows = s_inflows;
    std::sort(inflows.begin(), inflows.end(), [&](const monado::WaterInflow& a, const monado::WaterInflow& b) {
        const auto getDistance = [&](const monado::WaterInflow& inflow) {
            return std::hypot(0.5f * (inflow.line[0] + inflow.line[2]) - eye.x, 0.5f * (inflow.line[1] + inflow.line[3]) - eye.z);
        };
        return getDistance(a) < getDistance(b);
    });
    view.inflowCount = std::min<int>(inflows.size(), monado::WATER_INFLOWS);
    std::copy_n(inflows.begin(), view.inflowCount, view.inflows);
    return view;
}

// How far a place is from a triangle, seen from above.
f32 getSideDistance(const ml::CVec3 (&corners)[3], f32 x, f32 z) {
    f32 closest = std::numeric_limits<f32>::max();
    int left = 0, right = 0;
    for (int i = 0; i < 3; i++) {
        const ml::CVec3 &a = corners[i], &b = corners[(i + 1) % 3];
        const f32 sideX = b.x - a.x, sideZ = b.z - a.z;
        const f32 part = std::clamp(((x - a.x) * sideX + (z - a.z) * sideZ) / std::max(sideX * sideX + sideZ * sideZ, 1e-4f), 0.0f, 1.0f);
        closest = std::min(closest, std::hypot(a.x + part * sideX - x, a.z + part * sideZ - z));
        ((x - a.x) * sideZ - (z - a.z) * sideX >= 0.0f ? left : right)++;
    }
    return left == 3 || right == 3 ? 0.0f : closest;
}

constexpr f32 MOUTH_WIDTH = 60.0f; // in meters. Different mouths of rivers are further apart in all maps

bool isSameMouth(const monado::WaterInflow& a, const monado::WaterInflow& b) {
    const auto getMiddle = [](const monado::WaterInflow& i, int k) { return 0.5f * (i.line[k] + i.line[k + 2]); };
    return std::hypot(getMiddle(a, 0) - getMiddle(b, 0), getMiddle(a, 1) - getMiddle(b, 1)) < MOUTH_WIDTH && std::fabs(a.level - b.level) < 0.5f;
}

// The story does that to some.
bool isOff(const Current& current) {
    return current.volume >= 0 && sColiDisabledVolumes[(current.volume >> 5) & 0x7F] & (1u << (current.volume & 0x1F));
}

bool isAtLevel(const Current& current, f32 level) {
    const auto [low, high] = std::minmax({current.corners[0].y, current.corners[1].y, current.corners[2].y});
    return low < level + 3.0f && high > level - 3.0f;
}

// The current of the water at a level that is closest to a place, evened out over a few meters. That of a
// river leaves out what stands still, or it would stop where it runs into a lake.
std::pair<f32, f32> getCurrent(f32 x, f32 z, f32 level, bool isRiver) {
    f32 sumX = 0.0f, sumZ = 0.0f, total = 0.0f;
    for (const Current& current : s_currents) {
        const bool isStill = current.x == 0.0f && current.z == 0.0f;
        if (isAtLevel(current, level) && !isOff(current) && !(isRiver && isStill) && (isRiver || !current.isAdded)) {
            const f32 away = getSideDistance(current.corners, x, z) + 3.0f;
            const f32 share = (current.volume >= 0 ? 30.0f : 1.0f) / (away * away * away * away);
            sumX += share * current.x;
            sumZ += share * current.z;
            total += share;
        }
    }
    return total > 0.0f ? std::pair(sumX / total, sumZ / total) : std::pair(0.0f, 0.0f);
}

bool hasFaces() {
    const CColiMoverState& collision = sColiMoverState;
    return collision.mStaticFaces != nullptr && collision.mVerts != nullptr && collision.mCategoryFlags != nullptr;
}

// The placed volumes of the collision.
template <typename F>
void forEachVolume(const F& use) {
    const CColiMoverState& collision = sColiMoverState;
    if (collision.mVolumeRefs == nullptr || collision.mVolumes == nullptr || collision.mMeshes == nullptr) {
        return;
    }
    for (u32 i = 0; i < collision.mVolumeRefCount; i++) {
        const CColiVolumeRef& ref = collision.mVolumeRefs[i];
        if (ref.type == 0) {
            use(collision.mVolumes[ref.index]);
        }
    }
}

ml::CVec3 getCorner(const CColiFace& face, int index, const ml::FileMtx34* matrix) {
    const ml::CVec3 corner = sColiMoverState.mVerts[face.vertIdx[index]];
    if (matrix == nullptr) {
        return corner;
    }
    const auto row = [&](int r) {
        return matrix->m[r][0] * corner.x + matrix->m[r][1] * corner.y + matrix->m[r][2] * corner.z + matrix->m[r][3];
    };
    return ml::CVec3(row(0), row(1), row(2));
}

// From the collision of the map. The froth and the flow of the one before are gone with them.
void readCurrents() {
    s_currents.clear();
    s_walls.clear();
    s_flows.clear();
    s_hasFlows = false;
    const CColiMoverState& collision = sColiMoverState;
    if (!hasFaces() || collision.mScrolls == nullptr) {
        return;
    }
    const auto add = [&](const CColiFace& face, const CColiVolume* volume) {
        if (!(collision.mCategoryFlags[face.category] & SCN_COLI_WATER)) {
            return;
        }
        Current current = {};
        for (int i = 0; i < 3; i++) {
            current.corners[i] = getCorner(face, i, volume != nullptr ? &volume->mtx : nullptr);
        }
        if (face.scrollIdx != 0) { // in meters a frame, of 30 in a second
            current.x = 30.0f * collision.mScrolls[2 * (face.scrollIdx - 1)];
            current.z = 30.0f * collision.mScrolls[2 * (face.scrollIdx - 1) + 1];
        }
        current.volume = volume != nullptr ? (u16)volume->idFlags : -1;
        s_currents.push_back(current);
    };
    for (u32 i = 0; i < collision.mFaceCount; i++) {
        add(collision.mStaticFaces[i], nullptr);
    }
    forEachVolume([&](const CColiVolume& volume) {
        const CColiMesh& mesh = collision.mMeshes[volume.meshIndex];
        for (int k = 0; k < mesh.faceCount; k++) {
            const CColiFace& face = collision.getFaces(&mesh)[k];
            if (face.scrollIdx != 0) {
                add(face, &volume);
            }
        }
    });
    if (std::none_of(s_currents.begin(), s_currents.end(), [](const Current& c) { return c.x != 0.0f || c.z != 0.0f; })) {
        s_currents.clear();
    }
}

// Currents for the parts of a river where the game has none, along the river to or from where it has some.
void addStreams(const Look* look) {
    constexpr f32 AHEAD = 25.0f, SPEED = 1.0f; // in meters, and meters a second
    using Corner = std::array<s32, 3>; // in units of 2 cm
    struct Part {
        const Triangle* triangle;
        Point middle;
        f32 toCurrent = std::numeric_limits<f32>::max(); // along the river
        int next = -1; // the part on the way there
        int river = -1; // those of one river touch each other
    };
    struct River {
        f32 heightWith = 0.0f, heightWithout = 0.0f; // sums
        int with = 0, without = 0; // current, how many parts
    };
    std::vector<Part> parts;
    std::map<Corner, std::vector<int>> corners; // the parts that have it
    std::priority_queue<std::pair<f32, int>, std::vector<std::pair<f32, int>>, std::greater<>> waiting;
    for (const Area& area : s_areas) {
        for (const Triangle& triangle : area.triangles) {
            if (area.look != look) {
                continue;
            }
            const auto& [a, b, c] = triangle.corners;
            Part part = {&triangle, {(a.x + b.x + c.x) / 3.0f, (a.y + b.y + c.y) / 3.0f, (a.z + b.z + c.z) / 3.0f}};
            const auto [x, z] = getCurrent(part.middle.x, part.middle.z, part.middle.y, true);
            const int index = (int)parts.size();
            if (std::hypot(x, z) > SLOWEST) {
                part.toCurrent = 0.0f;
                waiting.push({0.0f, index});
            }
            for (const Point& p : triangle.corners) {
                corners[{(s32)std::lround(p.x * 50.0f), (s32)std::lround(p.y * 50.0f), (s32)std::lround(p.z * 50.0f)}].push_back(index);
            }
            parts.push_back(part);
        }
    }
    if (waiting.empty() || waiting.size() == parts.size()) {
        return;
    }
    std::vector<std::vector<int>> neighbors(parts.size());
    for (const auto& [corner, all] : corners) {
        for (const int part : all) {
            neighbors[part].insert(neighbors[part].end(), all.begin(), all.end());
        }
    }
    std::vector<River> rivers;
    for (int first = 0; first < (int)parts.size(); first++) {
        if (parts[first].river >= 0) {
            continue;
        }
        River river;
        parts[first].river = (int)rivers.size();
        std::vector<int> found = {first};
        while (!found.empty()) {
            const int index = found.back();
            found.pop_back();
            const bool isWith = parts[index].toCurrent == 0.0f;
            (isWith ? river.heightWith : river.heightWithout) += parts[index].middle.y;
            (isWith ? river.with : river.without)++;
            for (const int other : neighbors[index]) {
                if (parts[other].river < 0) {
                    parts[other].river = (int)rivers.size();
                    found.push_back(other);
                }
            }
        }
        rivers.push_back(river);
    }
    while (!waiting.empty()) {
        const auto [distance, index] = waiting.top();
        waiting.pop();
        if (distance > parts[index].toCurrent) {
            continue;
        }
        for (const int other : neighbors[index]) {
            const Point &a = parts[index].middle, &b = parts[other].middle;
            const f32 further = distance + std::hypot(b.x - a.x, b.z - a.z);
            if (further < parts[other].toCurrent) {
                parts[other].toCurrent = further;
                parts[other].next = index;
                waiting.push({further, other});
            }
        }
    }
    std::vector<Current> added;
    for (const Part& part : parts) {
        if (part.next < 0) {
            continue;
        }
        const River& river = rivers[part.river]; // it flows downhill
        const f32 down = river.heightWithout * river.with >= river.heightWith * river.without ? SPEED : -SPEED;
        int ahead = part.next; // some way on, or each triangle would have a way of its own
        while (parts[ahead].next >= 0 && part.toCurrent - parts[ahead].toCurrent < AHEAD) {
            ahead = parts[ahead].next;
        }
        const f32 x = parts[ahead].middle.x - part.middle.x, z = parts[ahead].middle.z - part.middle.z;
        const f32 length = std::max(std::hypot(x, z), 0.01f);
        Current current = {{}, down * x / length, down * z / length, -1, true};
        for (int i = 0; i < 3; i++) {
            const Point& corner = part.triangle->corners[i];
            current.corners[i] = ml::CVec3(corner.x, corner.y, corner.z);
        }
        added.push_back(current);
    }
    s_currents.insert(s_currents.end(), added.begin(), added.end());
}

// Of the rivers, or of one of them.
const monado::WaterPoint* findRiverPoint(f32 x, f32 z, f32 level, const Look* look = nullptr) {
    const monado::WaterPoint* closest = nullptr;
    f32 distance = std::numeric_limits<f32>::max();
    for (const Kind& kind : s_kinds) {
        for (u32 i = kind.firstPoint; i < kind.firstPoint + kind.pointCount && kind.look->isRiver && (look == nullptr || kind.look == look); i++) {
            const monado::WaterPoint& point = s_points[i];
            const f32 away = std::hypot(point.x - x, point.y - level, point.z - z);
            if (away < distance) {
                distance = away;
                closest = &point;
            }
        }
    }
    return closest;
}

// Cuts the triangles of a lake into smaller ones where it flows, for their corners to have the way of each bend.
void cutLake(Kind& kind) {
    constexpr size_t MOST = 40000; // points
    using Piece = std::array<monado::WaterPoint, 3>;
    std::vector<monado::WaterPoint> points;
    std::vector<Piece> pieces;
    f32 smallest = 16.0f; // in meters
    for (u32 i = kind.firstPoint; i < kind.firstPoint + kind.pointCount; i += 3) {
        if (points.size() > MOST && points.size() > kind.pointCount) { // in larger ones then, but the same everywhere
            smallest *= 1.5f;
            points.clear();
            i = kind.firstPoint;
        }
        pieces.push_back({s_points[i], s_points[i + 1], s_points[i + 2]});
        while (!pieces.empty()) {
            const Piece piece = pieces.back();
            pieces.pop_back();
            int longest = 0;
            f32 length = 0.0f;
            for (int k = 0; k < 3; k++) {
                const f32 side = std::hypot(piece[(k + 1) % 3].x - piece[k].x, piece[(k + 1) % 3].z - piece[k].z);
                if (side > length) {
                    length = side;
                    longest = k;
                }
            }
            if (length > smallest) {
                f32 away = std::numeric_limits<f32>::max();
                for (const Current& current : s_currents) {
                    if ((current.x != 0.0f || current.z != 0.0f) && !current.isAdded && isAtLevel(current, piece[0].y)) {
                        away = std::min(away, getSideDistance(current.corners, (piece[0].x + piece[1].x + piece[2].x) / 3.0f, (piece[0].z + piece[1].z + piece[2].z) / 3.0f));
                    }
                }
                if (length > smallest + 0.5f * std::max(away - length, 0.0f)) {
                    const monado::WaterPoint &a = piece[longest], &b = piece[(longest + 1) % 3], &c = piece[(longest + 2) % 3];
                    monado::WaterPoint middle = a;
                    middle.x = 0.5f * (a.x + b.x);
                    middle.y = 0.5f * (a.y + b.y);
                    middle.z = 0.5f * (a.z + b.z);
                    middle.added = 0.5f * (a.added + b.added);
                    pieces.push_back({a, middle, c});
                    pieces.push_back({middle, b, c});
                    continue;
                }
            }
            points.insert(points.end(), piece.begin(), piece.end());
        }
    }
    const u32 more = (u32)points.size() - kind.pointCount;
    s_points.erase(s_points.begin() + kind.firstPoint, s_points.begin() + kind.firstPoint + kind.pointCount);
    s_points.insert(s_points.begin() + kind.firstPoint, points.begin(), points.end());
    for (Kind& other : s_kinds) {
        other.firstPoint += other.firstPoint > kind.firstPoint ? more : 0;
    }
    kind.pointCount += more;
}

// Gives the points of the water, and the lines at which rivers run into lakes, the way that they flow.
void addFlows() {
    constexpr f32 CELL = 3.0f; // in meters
    constexpr f32 WAY = 6.28318531f / 16.0f; // between two of the WAYS in the shader
    constexpr int STEPS = 32;
    constexpr int SMOOTH = 10; // times
    s_paces.clear();
    s_currents.erase(std::remove_if(s_currents.begin(), s_currents.end(), [](const Current& current) { return current.isAdded; }), s_currents.end());
    if (s_currents.empty()) {
        return;
    }
    using Place = std::pair<int, int>;
    struct Way {
        f32 x = 0.0f, z = 0.0f, speed = 0.0f;
    };
    const auto getWay = [](f32 x, f32 z, f32 level, bool isRiver) {
        const auto [wayX, wayZ] = getCurrent(x, z, level, isRiver);
        const f32 speed = std::hypot(wayX, wayZ);
        return speed > 0.0f ? Way{wayX / speed, wayZ / speed, std::min(speed, FASTEST)} : Way{};
    };
    for (Kind& kind : s_kinds) {
        if (!kind.look->flows) {
            continue;
        }
        const bool isRiver = kind.look->isRiver;
        if (isRiver) {
            addStreams(kind.look);
        } else {
            cutLake(kind);
        }
        std::vector<Way> ways(kind.pointCount); // of its points
        std::map<std::tuple<f32, f32, f32>, Way> known; // the points of a river are close together: from a grid
        std::map<Place, Way> grid;
        for (u32 i = kind.firstPoint; i < kind.firstPoint + kind.pointCount && isRiver; i++) {
            const monado::WaterPoint& point = s_points[i];
            const int left = (int)std::floor(point.x / CELL), top = (int)std::floor(point.z / CELL);
            for (int k = 0; k < 4; k++) {
                const auto [cell, isNew] = grid.try_emplace({left + k % 2, top + k / 2});
                if (isNew) {
                    cell->second = getWay(CELL * (left + k % 2), CELL * (top + k / 2), point.y, true);
                }
            }
        }
        // Some currents turn at once, from one triangle to the next. The two patterns there would meet in a line
        for (int pass = 0; pass < SMOOTH; pass++) {
            const std::map<Place, Way> before = grid;
            for (auto& [cell, way] : grid) {
                way = {};
                int count = 0;
                for (int k = 0; k < 9; k++) {
                    const auto near = before.find({cell.first + k % 3 - 1, cell.second + k / 3 - 1});
                    if (near != before.end()) {
                        way.x += near->second.x;
                        way.z += near->second.z;
                        way.speed += near->second.speed;
                        count++;
                    }
                }
                way = {way.x / count, way.z / count, way.speed / count};
            }
        }
        std::array<int, STEPS> pointsAt = {}; // by where their way lies between two of the WAYS
        for (u32 i = 0; i < kind.pointCount; i++) {
            monado::WaterPoint& point = s_points[kind.firstPoint + i];
            const auto [found, isNew] = known.try_emplace({point.x, point.y, point.z});
            Way& way = found->second;
            if (isNew && !isRiver) {
                way = getWay(point.x, point.z, point.y, false);
            } else if (isNew) {
                const f32 x = point.x / CELL, z = point.z / CELL;
                const int left = (int)std::floor(x), top = (int)std::floor(z);
                for (int k = 0; k < 4; k++) {
                    const auto cell = grid.find({left + k % 2, top + k / 2});
                    const f32 share = (k % 2 ? x - left : 1.0f - (x - left)) * (k / 2 ? z - top : 1.0f - (z - top));
                    way.x += share * cell->second.x;
                    way.z += share * cell->second.z;
                    way.speed += share * cell->second.speed;
                }
            }
            const f32 length = std::hypot(way.x, way.z);
            point.flow[0] = point.flow[1] = 0;
            if (length > 0.01f && way.speed > SLOWEST) {
                point.flow[0] = toByte(way.x / length);
                point.flow[1] = toByte(way.z / length);
                const f32 between = std::atan2(way.z, way.x) / WAY;
                pointsAt[std::min((int)(STEPS * (between - std::floor(between))), STEPS - 1)]++;
                ways[i] = way;
            }
        }
        // The shader draws two patterns where the water flows between two of the ways: turned so that most of it has one
        Pace& pace = s_paces[kind.look];
        int fewest = std::numeric_limits<int>::max();
        for (int turn = 0; turn < STEPS; turn++) {
            int between = 0;
            for (int i = 0; i < STEPS; i++) {
                const int away = (i - turn + STEPS) % STEPS; // STEPS / 2 is in the middle between two
                between += pointsAt[i] * std::max(STEPS / 4 - std::abs(away - STEPS / 2), 0);
            }
            if (between < fewest) {
                fewest = between;
                pace.turn = WAY * (turn + 0.5f) / STEPS;
            }
        }
        // All of a river has its mean speed, but each river another one. In a lake all currents have the same
        std::map<Place, Place> touching; // to one with more of the same river
        const auto getRiver = [&](Place place) {
            for (auto next = touching.find(place); next->second != place; next = touching.find(place)) {
                place = next->second = touching.find(next->second)->second;
            }
            return place;
        };
        const auto getPlace = [&](u32 i) {
            const monado::WaterPoint& point = s_points[kind.firstPoint + i];
            return isRiver ? Place((int)std::floor(point.x / CELL), (int)std::floor(point.z / CELL)) : Place(0, 0);
        };
        for (u32 i = 0; i < kind.pointCount; i++) {
            const Place place = getPlace(i);
            touching.try_emplace(place, place);
            if (i % 3 != 0) { // of the same triangle
                const Place first = getRiver(getPlace(i - i % 3)), own = getRiver(place);
                touching[own] = first;
            }
        }
        for (const auto& [place, next] : touching) {
            for (int k = 0; k < 9; k++) {
                const Place other = {place.first + k % 3 - 1, place.second + k / 3 - 1};
                if (touching.count(other) != 0) {
                    const Place first = getRiver(other), own = getRiver(place);
                    touching.find(own)->second = first;
                }
            }
        }
        std::map<Place, std::pair<f32, int>> speeds; // the sum, and of how many points
        for (u32 i = 0; i < kind.pointCount; i++) {
            if (ways[i].speed > 0.0f) {
                auto& [sum, count] = speeds[getRiver(getPlace(i))];
                sum += ways[i].speed;
                count++;
            }
        }
        for (const auto& [river, speed] : speeds) {
            pace.speed = std::max(pace.speed, speed.first / speed.second);
        }
        for (u32 i = 0; i < kind.pointCount; i++) {
            const auto speed = speeds.find(getRiver(getPlace(i)));
            const f32 own = !isRiver ? ways[i].speed : speed != speeds.end() ? speed->second.first / speed->second.second : 0.0f;
            s_points[kind.firstPoint + i].pace = toByte(own / std::max(pace.speed, SLOWEST));
        }
    }
    // The same for all parts of a mouth
    const auto getMiddle = [](const f32 (&line)[4], int k) { return 0.5f * (line[k] + line[k + 2]); };
    for (monado::WaterInflow& inflow : s_inflows) {
        f32 x = 0.0f, z = 0.0f;
        for (const monado::WaterInflow& other : s_inflows) {
            if (isSameMouth(inflow, other)) {
                const auto [wayX, wayZ] = getCurrent(getMiddle(other.line, 0), getMiddle(other.line, 1), other.level, true);
                const f32 length = std::hypot(other.line[2] - other.line[0], other.line[3] - other.line[1]);
                x += length * wayX;
                z += length * wayZ;
            }
        }
        const f32 speed = std::hypot(x, z);
        const monado::WaterPoint* river = findRiverPoint(getMiddle(inflow.line, 0), getMiddle(inflow.line, 1), inflow.level);
        const f32 pace = river != nullptr ? river->pace / 127.0f : 0.0f;
        inflow.flow[0] = speed > 0.0f ? pace * x / speed : 0.0f;
        inflow.flow[1] = speed > 0.0f ? pace * z / speed : 0.0f;
    }
    // The shader moves the foam below a ramp along (-z, x) of its line
    for (monado::WaterFall& fall : s_falls) {
        for (const monado::WaterInflow& inflow : s_inflows) {
            const f32 x = fall.line[2] - fall.line[0], z = fall.line[3] - fall.line[1];
            if (fall.height > 0.0f && fall.height < 1.0f && std::fabs(fall.level - inflow.level) < 0.5f &&
                std::hypot(getMiddle(fall.line, 0) - getMiddle(inflow.line, 0), getMiddle(fall.line, 1) - getMiddle(inflow.line, 1)) < MOUTH_WIDTH) {
                if (-z * inflow.flow[0] + x * inflow.flow[1] < 0.0f) {
                    std::swap(fall.line[0], fall.line[2]);
                    std::swap(fall.line[1], fall.line[3]);
                }
                fall.pace = std::hypot(inflow.flow[0], inflow.flow[1]);
                break;
            }
        }
    }
    // Rebuild per-kind spatial bounds since cutLake() may have subdivided s_points, and bump revision so the host
    // re-uploads updated flow/pace attributes.
    for (Kind& kind : s_kinds) {
        rebuildKindCells(kind);
    }
    ++s_pointsRevision;
}

// Where the collision of the map comes out of the water.
const std::vector<monado::WallLine>& getWalls(f32 level) {
    static const std::vector<monado::WallLine> NONE;
    const auto known = std::find_if(s_walls.begin(), s_walls.end(), [&](const Walls& w) { return std::abs(w.level - level) < 0.1f; });
    if (known != s_walls.end()) {
        return known->lines;
    }
    const CColiMoverState& collision = sColiMoverState;
    if (s_currentsSerial != sColiFileSerial || !hasFaces()) {
        return NONE;
    }
    std::vector<monado::WallLine>& lines = s_walls.emplace_back(Walls{level, {}, {}}).lines;
    const auto add = [&](const CColiFace& face, const ml::FileMtx34* matrix) {
        ml::CVec3 corners[3];
        for (int i = 0; i < 3; i++) {
            corners[i] = getCorner(face, i, matrix);
        }
        const auto isAbove = [&](int i) { return corners[i % 3].y > level; };
        if ((isAbove(0) == isAbove(1) && isAbove(1) == isAbove(2)) || (collision.mCategoryFlags[face.category] & SCN_COLI_WATER)) {
            return;
        }
        f32 ends[4];
        int count = 0;
        for (int i = 0; i < 3; i++) {
            if (isAbove(i) != isAbove(i + 1)) {
                const ml::CVec3 &a = corners[i], &b = corners[(i + 1) % 3];
                const f32 part = (level - a.y) / (b.y - a.y);
                ends[count++] = a.x + part * (b.x - a.x);
                ends[count++] = a.z + part * (b.z - a.z);
            }
        }
        const ml::CVec3 ab = corners[1] - corners[0], ac = corners[2] - corners[0];
        const f32 outX = ab.y * ac.z - ab.z * ac.y, outZ = ab.x * ac.y - ab.y * ac.x;
        if (outX * (ends[3] - ends[1]) - outZ * (ends[2] - ends[0]) < 0.0f) {
            std::swap(ends[0], ends[2]);
            std::swap(ends[1], ends[3]);
        }
        lines.push_back({ends[0], ends[1], ends[2], ends[3]});
    };
    for (u32 i = 0; i < collision.mFaceCount; i++) {
        add(collision.mStaticFaces[i], nullptr);
    }
    forEachVolume([&](const CColiVolume& volume) {
        const CColiMesh& mesh = collision.mMeshes[volume.meshIndex];
        for (int k = 0; k < mesh.faceCount; k++) {
            add(collision.getFaces(&mesh)[k], &volume.mtx);
        }
    });
    return lines;
}

// Spray where the current runs against rocks, the closest of them.
void addSprays(monado::WaterView& view, const Look* look, f32 level) {
    constexpr f32 APART = 1.6f, FARTHEST = 45.0f; // in meters
    getWalls(level);
    const auto walls = std::find_if(s_walls.begin(), s_walls.end(), [&](const Walls& w) { return std::abs(w.level - level) < 0.1f; });
    if (walls == s_walls.end()) {
        return;
    }
    int looked = 0; // all at once would take as long as three frames
    while (walls->sprayedLines < walls->lines.size() && looked < 100) {
        const monado::WallLine& line = walls->lines[walls->sprayedLines++];
        looked++;
        const f32 x = line.bx - line.ax, z = line.bz - line.az, length = std::hypot(x, z);
        if (length < 0.05f) {
            continue;
        }
        const f32 outX = z / length, outZ = -x / length;
        const int count = std::max((int)(length / APART), 1);
        looked += count;
        for (int i = 0; i < count; i++) {
            const f32 part = (i + 0.5f) / count, atX = line.ax + part * x, atZ = line.az + part * z;
            const auto [flowX, flowZ] = getCurrent(atX, atZ, level, false);
            const f32 against = -(flowX * outX + flowZ * outZ);
            const bool isNew = std::none_of(walls->sprays.begin(), walls->sprays.end(), [&](const monado::WaterFall& other) {
                return std::hypot(other.line[0] - atX, other.line[1] - atZ) < 0.8f * APART;
            });
            if (against < 0.3f || !isNew) {
                continue;
            }
            monado::WaterFall spray = {{atX, atZ, outX, outZ}, std::clamp(0.75f * against, 0.45f, 1.2f), level, -1.0f, (f32)(walls->sprays.size() % 512), {}, 0.0f};
            std::copy(std::begin(look->shallow), std::end(look->shallow), spray.color);
            walls->sprays.push_back(spray);
        }
    }
    std::vector<std::pair<f32, const monado::WaterFall*>> close;
    for (const monado::WaterFall& spray : walls->sprays) {
        const f32 distance = std::hypot(spray.line[0] - view.eye[0], spray.line[1] - view.eye[2]);
        if (distance < FARTHEST) {
            close.push_back({distance, &spray});
        }
    }
    std::sort(close.begin(), close.end());
    for (size_t i = 0; i < close.size() && view.fallCount < monado::WATER_FALLS; i++) {
        view.falls[view.fallCount++] = *close[i].second;
    }
}

// Lets the water flow on since the picture before.
void setCurrent(monado::WaterView& view, const Look* look) {
    const auto pace = s_paces.find(look);
    if (s_currents.empty() || pace == s_paces.end() || s_currentsSerial != sColiFileSerial) {
        return;
    }
    const f64 now = s_age + ml::picture_pair::gShift * s_step;
    auto flow = std::find_if(s_flows.begin(), s_flows.end(),
                             [&](const Flow& other) { return other.look == look && other.left == s_picture.x && other.top == s_picture.y; });
    if (flow == s_flows.end()) {
        flow = s_flows.insert(flow, {look, s_picture.x, s_picture.y, now, 0.0, {}, {}});
    }
    const f64 passed = std::clamp(now - flow->time, 0.0, 0.5);
    flow->time = std::max(flow->time, now); // the second picture of an update is ahead of a paused one after it
    flow->eye = ml::CVec3(view.eye[0], view.level, view.eye[2]);
    // Not by the current at the camera: far away it would flow another way, or stand still
    flow->far += passed * FLOW_PACE * pace->second.speed;
    if (flow->far > 65536.0) { // once in hours. The shader has only floats
        flow->far = 0.0;
    }
    view.current[0] = pace->second.speed;
    view.current[1] = pace->second.turn;
    view.carried = flow->far;
    if (look->stir <= 0.0f || look->isRiver) {
        return;
    }
    // A new one after a while on the way, long before its edge is close
    const f32 half = 0.5f * monado::WallMap::SIZE * monado::WallMap::CELL;
    if (flow->walls == nullptr || std::abs(flow->walls->level - view.level) > 0.1f ||
        std::abs(flow->walls->x + half - view.eye[0]) > 40.0f || std::abs(flow->walls->z + half - view.eye[2]) > 40.0f) {
        flow->walls = std::make_shared<monado::WallMap>(
            monado::WallMap::create(getWalls(view.level), view.eye[0], view.eye[2], view.level));
    }
    view.walls = flow->walls;
}

void setLook(monado::WaterView& view, const Closest& surface) {
    const Look* look = surface.look;
    std::copy(std::begin(look->shallow), std::end(look->shallow), view.shallow);
    std::copy(std::begin(look->deep), std::end(look->deep), view.deep);
    view.murk = look->murk;
    view.grayness = look->grayness;
    view.skyTint = look->skyTint;
    view.glints = look->glints;
    view.mirror = look->mirror;
    view.stir = look->stir;
    view.isRiver = look->isRiver;
    view.reflections = monado::config::getFullReflections() ? 1.0f : 0.0f;
    view.dazzle = look->dazzle;
    view.wind = look->wind;
    view.floorEnd = look->floorEnd;
    view.surfRun = look->surfRun;
    view.foam = look->foam;
    view.surfRate = std::round(monado::WATER_PERIOD / look->surfTime) / monado::WATER_PERIOD; // exact, or it would drift
    view.surfReach = look->surfReach;
    std::copy(std::begin(look->skyColor), std::end(look->skyColor), view.skyColor);
    view.level = surface.level;
    g3d::Fog fog = getScnG3dRoot(s_scene)->GetFog(surface.fog);
    if (fog.IsValid()) {
        GXFogType type;
        GXColor color;
        fog.GetFog(&type, &view.fogStart, &view.fogEnd, nullptr, nullptr, &color);
        // Valak Mountain's starts far behind the camera. The game's water, in thin layers, shows little of that
        view.fogStart = std::max(view.fogStart, 0.0f);
        view.fogType = type;
        view.fogColor[0] = color.r / 255.0f;
        view.fogColor[1] = color.g / 255.0f;
        view.fogColor[2] = color.b / 255.0f;
    }
}

bool getCameraFrustum(g3d::ShapeCullFrustum& frustum, math::MTX34& toView) {
    const CScnItemCamera* cam = s_scene->findCamera(-1);
    if (cam == nullptr) {
        return false;
    }
    frustum.setFromProjection(cam->mProjMtx2.mtx);
    PSMTXCopy(s_scene->getCameraMtxInv(-1)->mtx, toView.m);
    return true;
}

bool isKindVisible(const Kind& kind, const g3d::ShapeCullFrustum& frustum, const math::MTX34& toView) {
    for (const WaterCell& cell : kind.cells) {
        if (frustum.intersectsAabb(toView, cell.center, cell.halfExtent)) {
            return true;
        }
    }
    return false;
}

bool isAnyWaterVisible(const g3d::ShapeCullFrustum& frustum, const math::MTX34& toView) {
    for (const Kind& kind : s_kinds) {
        if (isKindVisible(kind, frustum, toView)) {
            return true;
        }
    }
    for (const monado::WaterFall& fall : s_falls) {
        f32 minPos[3], maxPos[3];
        monado::getWaterFallMistBounds(fall, minPos, maxPos);
        const math::VEC3 center(0.5f * (minPos[0] + maxPos[0]), 0.5f * (minPos[1] + maxPos[1]),
                                0.5f * (minPos[2] + maxPos[2]));
        const math::VEC3 halfExtent(0.5f * (maxPos[0] - minPos[0]), 0.5f * (maxPos[1] - minPos[1]),
                                    0.5f * (maxPos[2] - minPos[2]));
        if (frustum.intersectsAabb(toView, center, halfExtent)) {
            return true;
        }
    }
    return false;
}

bool draw() {
    g3d::ShapeCullFrustum frustum;
    math::MTX34 toView;
    if (getCameraFrustum(frustum, toView) && !isAnyWaterVisible(frustum, toView)) {
        return true;
    }
    monado::WaterView common = getView();
    const ml::CVec3 eye = s_scene->getCameraMtx(-1)->getTranslation();
    const Look* closest = findSurface(eye).look;
    if (closest->stir > 0.0f && !closest->isRiver && !s_currents.empty() && s_currentsSerial == sColiFileSerial) {
        addSprays(common, closest, findSurface(eye, closest).level);
    }
    std::vector<monado::WaterView> views;
    for (const Kind& kind : s_kinds) {
        monado::WaterView view = common;
        view.firstPoint = kind.firstPoint;
        view.pointCount = kind.pointCount;
        view.isMirrored = kind.look == closest;
        setLook(view, findSurface(eye, kind.look));
        setCurrent(view, kind.look);
        views.push_back(view);
    }
    // They have no depth among each other. Seen from above, the higher one is in front
    std::sort(views.begin(), views.end(),
              [](const monado::WaterView& a, const monado::WaterView& b) { return a.level < b.level; });
    return ml::gpHostDrawWater(s_picture, views.data(), (u32)views.size(), s_points.data(), (u32)s_points.size(),
                               s_pointsRevision);
}

bool contains(const std::vector<const g3d::ResMatData*>& materials, const g3d::ResMat& material) {
    return std::find(materials.begin(), materials.end(), material.ptr()) != materials.end();
}

const Surface* findSurfaceOf(const g3d::ResShp& shape) {
    const auto found = std::find_if(s_surfaces.begin(), s_surfaces.end(),
                                    [&](const Surface& surface) { return surface.shape == shape.ptr(); });
    return found != s_surfaces.end() ? &*found : nullptr;
}

// The things of the map, not those of a cutscene. Null without any.
LOD::LODManager* getThings() { return CTaskLOD::spInstance != nullptr ? &CTaskLOD::spInstance->mManager : nullptr; }

// Those of its elements that are part of the water in the picture
std::vector<const char*> getWaterTextures() {
    std::vector<const char*> textures;
    if (const char* surf = findSurface(s_scene->getCameraMtx(-1)->getTranslation()).look->surf) {
        textures.push_back(surf);
    }
    for (const Kind& kind : s_kinds) {
        if (kind.look->lodWater != nullptr) {
            textures.push_back(kind.look->lodWater);
            const std::vector<const char*> others = getNames(kind.look->lodHidden);
            textures.insert(textures.end(), others.begin(), others.end());
        }
    }
    return textures;
}

void drawOnce() {
    if (s_state == State::NotDrawn) {
        s_state = draw() ? State::Drawn : State::Failed;
        LOD::LODManager* things = getThings();
        if (s_state == State::Drawn && things != nullptr) {
            // Its surf is part of it. The game would draw its own after the map
            things->mIsShortened = true;
            things->mHiddenTextures = getWaterTextures();
        }
    }
}

// For nw4r::g3d::gpDrawInPlaceOf. All surfaces are drawn at the first one of them, or before anything transparent of
// the map if the game draws them as part of the ground.
bool drawInPlaceOf(g3d::ResMat material, const g3d::ResShp shape) {
    const Surface* surface = findSurfaceOf(shape);
    const bool isExtra = contains(s_gleams, material) || contains(s_hidden, material);
    if (s_isOpaquePass) {
        return surface != nullptr && surface->isOpaque && surface->rest.empty();
    }
    if (s_isMirroring) {
        return isExtra || (surface != nullptr && surface->rest.empty()); // water does not mirror itself
    }
    if (surface != nullptr || (s_hasOpaque && material.GetParent().ptr() == s_map->getResMdl().ptr())) {
        drawOnce();
    }
    return s_state == State::Drawn && (isExtra || (surface != nullptr && surface->rest.empty()));
}

// For nw4r::g3d::gpGetDisplayListInPlaceOf.
const void* getDisplayListInPlaceOf(const g3d::ResShp& shape, u32* size) {
    if (!s_isOpaquePass && !s_isMirroring && s_state != State::Drawn) {
        return nullptr;
    }
    const Surface* surface = findSurfaceOf(shape);
    if (surface == nullptr || surface->rest.empty()) {
        return nullptr;
    }
    *size = (u32)(surface->rest.size() * sizeof(ListPart));
    return surface->rest.data();
}

// Draws the scenery as the water mirrors it, for the next draw().
void drawMirror() {
    if (!(monado::config::getFullReflections()) || ml::gpHostBeginMirror == nullptr) {
        return;
    }
    const ml::CMat34& camera = *s_scene->getCameraMtx(-1);
    const ml::CVec3 eye = camera.getTranslation();
    const Closest surface = findSurface(eye);
    const f32 level = surface.level;
    if (eye.y - level < 0.2f) {
        return;
    }
    // Skip planar reflection rendering when the reflected water kind is completely outside the camera frustum.
    g3d::ShapeCullFrustum frustum;
    math::MTX34 camToView;
    if (getCameraFrustum(frustum, camToView)) {
        const auto kindIt = std::find_if(s_kinds.begin(), s_kinds.end(),
                                         [&](const Kind& k) { return k.look == surface.look; });
        if (kindIt == s_kinds.end() || !isKindVisible(*kindIt, frustum, camToView)) {
            return;
        }
    }
    // The camera turned over at the surface, and its picture from left to right
    const ml::CMat34& toView = *s_scene->getCameraMtxInv(-1);
    ml::CMat34 view = toView;
    for (int row = 0; row < 3; row++) {
        const f32 sign = row == 0 ? -1.0f : 1.0f;
        view.m[row][0] = sign * toView.m[row][0];
        view.m[row][1] = -sign * toView.m[row][1];
        view.m[row][2] = sign * toView.m[row][2];
        view.m[row][3] = sign * (toView.m[row][3] + 2.0f * level * toView.m[row][1]);
    }
    // The height over the surface is up.x * x + up.y * y + up.z * z + height in the view space
    const f32 up[3] = {view.m[0][1], view.m[1][1], view.m[2][1]};
    const f32 height = level - eye.y;
    const f32 slantX = 1.0f / s_picture.scaleX, slantY = 1.0f / s_picture.scaleY;
    const f32 highest = std::fabs(up[0]) * slantX + std::fabs(up[1]) * slantY - up[2]; // for each meter of distance
    if (highest <= 0.001f) {
        return; // all of it is below the surface
    }
    monado::WaterMirror mirror = {};
    std::memcpy(mirror.toMirror, view.m, sizeof(mirror.toMirror));
    mirror.heightScale = 0.99f / highest;
    mirror.projection[0][0] = s_picture.scaleX;
    mirror.projection[1][1] = s_picture.scaleY;
    // The depth of GX is 0 far away and -1 where it begins, which is the surface here
    for (int i = 0; i < 3; i++) {
        mirror.projection[2][i] = mirror.heightScale * up[i];
    }
    mirror.projection[2][2] += 1.0f;
    mirror.projection[2][3] = mirror.heightScale * height;
    mirror.projection[3][2] = -1.0f;
    if (!ml::gpHostBeginMirror(s_picture, mirror)) {
        return;
    }
    s_isMirroring = true;
    GXInvalidateVtxCache();
    g3d::G3dReset();
    {
        const g3d::ScopedShapeCull shapeCull(mirror.projection);
        constexpr f32 FAR = 20000.0f;
        LOD::LODManager::ShadowRange range = {0.0f, FAR, 0.0f, slantX, slantY, {up[0], up[1], up[2], height}, true};
        u32 matrix = 0;
        CScnItemList* list = s_scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
        for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
            CScnItemModelNw4r* model = static_cast<CScnItemModelNw4r*>(static_cast<CScnItemModel*>(*it));
            ml::CVec3 center = model->mBound.mCenter;
            PSMTXMultVec(view.mtx, center, center);
            if (isInScene(model) && range.contains(center, model->mBound.mRadius) &&
                drawFromView(model, view, matrix, ViewUse::REFLECTION)) {
                matrix += getMatrixSpace(model);
            }
        }
        if (CTaskLOD::spInstance != nullptr && CTaskLOD::spInstance->mpActiveManager != nullptr) {
            g3d::G3dReset();
            math::MTX34 mirrorMtx, cameraMtx;
            PSMTXInverse(view.mtx, mirrorMtx);
            PSMTXCopy(camera.mtx, cameraMtx);
            range.minCaster = 0.5f;
            ml::setModelLighting(ml::LitDraws::SCENERY);
            CTaskLOD::spInstance->mpActiveManager->drawShadowCasters(mirrorMtx, cameraMtx, range);
            ml::setModelLighting(ml::LitDraws::OTHER);
        }
    }
    s_isMirroring = false;
    ml::gpHostEndMirror();
    GXInvalidateVtxCache();
    g3d::G3dReset();
}

// Finds the lines at which rivers run into lakes: the sides of their triangles that lie in the surface of one.
void addInflows() {
    constexpr f32 BEHIND = 0.25f, NEAR = 0.1f, SAME = 0.15f; // in meters
    struct Side {
        Point a, b, opposite;
        const Look* look;
        f32 steep;
        int triangles; // that have it
    };
    using Corner = std::array<s32, 3>; // in units of 2 cm
    const auto getCorner = [](const Point& p) {
        return Corner{(s32)std::lround(p.x * 50.0f), (s32)std::lround(p.y * 50.0f), (s32)std::lround(p.z * 50.0f)};
    };
    std::map<std::pair<Corner, Corner>, Side> sides;
    for (const Area& area : s_areas) {
        for (const Triangle& triangle : area.triangles) {
            for (int i = 0; i < 3 && area.look->isRiver; i++) {
                const Point &a = triangle.corners[i], &b = triangle.corners[(i + 1) % 3], &c = triangle.corners[(i + 2) % 3];
                const f32 flatness = std::clamp(getFlatness(triangle), 0.01f, 1.0f);
                const Side side = {a, b, c, area.look, std::sqrt(1.0f - flatness * flatness) / flatness, 0};
                const Corner first = getCorner(a), second = getCorner(b);
                sides.try_emplace({std::min(first, second), std::max(first, second)}, side).first->second.triangles++;
            }
        }
    }
    for (const auto& [key, side] : sides) {
        const Point &a = side.a, &b = side.b;
        const f32 x = b.x - a.x, z = b.z - a.z, length = std::hypot(x, z);
        if (side.triangles != 1 || std::fabs(a.y - b.y) > SAME || length < 0.1f) {
            continue;
        }
        const f32 sign = (side.opposite.x - a.x) * z - (side.opposite.z - a.z) * x > 0.0f ? -1.0f : 1.0f; // away from the river
        const ml::CVec3 middle(0.5f * (a.x + b.x), 0.5f * (a.y + b.y), 0.5f * (a.z + b.z));
        // A little behind it, or the banks next to a mouth would be some too
        const ml::CVec3 behind(middle.x + BEHIND * sign * z / length, middle.y, middle.z - BEHIND * sign * x / length);
        const bool isInLake = std::any_of(std::begin(kLooks), std::end(kLooks), [&](const Look& look) {
            const Closest lake = look.map == s_mapId && !look.isRiver ? findSurface(behind, &look) : Closest{};
            return lake.look != nullptr && lake.toSide < NEAR && std::fabs(lake.level - middle.y) < SAME;
        });
        if (!isInLake) {
            continue;
        }
        s_inflows.push_back({{a.x, a.z, b.x, b.z}, middle.y, side.steep, {}});
    }
    // The same for all parts of a mouth, or the white water would have breaks between them
    const std::vector<monado::WaterInflow> parts = s_inflows;
    for (monado::WaterInflow& inflow : s_inflows) {
        f32 steep = 0.0f, all = 0.0f;
        for (const monado::WaterInflow& other : parts) {
            if (isSameMouth(other, inflow)) {
                const f32 length = std::hypot(other.line[2] - other.line[0], other.line[3] - other.line[1]);
                steep += length * other.steep;
                all += length;
            }
        }
        inflow.steep = steep / all; // it is one of them, so there is a length
    }
}

// Where a steep river runs into a lake, the water gets a little of what is below waterfalls: foam, low waves and thin mist.
void addRapids() {
    constexpr f32 STEEP = 0.2f;
    const auto getMiddle = [](const f32 (&line)[4], int k) { return 0.5f * (line[k] + line[k + 2]); };
    std::vector<monado::WaterFall> rapids;
    for (const monado::WaterInflow& inflow : s_inflows) {
        if (inflow.steep < STEEP) {
            continue;
        }
        const auto same = std::find_if(rapids.begin(), rapids.end(), [&](const monado::WaterFall& other) {
            return std::hypot(getMiddle(other.line, 0) - getMiddle(inflow.line, 0), getMiddle(other.line, 1) - getMiddle(inflow.line, 1)) < MOUTH_WIDTH &&
                   std::fabs(other.level - inflow.level) < 0.5f;
        });
        if (same == rapids.end()) {
            // Lower than any waterfall: the shader makes less of it
            monado::WaterFall fall = {{inflow.line[0], inflow.line[1], inflow.line[2], inflow.line[3]}, 0.4f, inflow.level, 0.5f, 0.0f, {}, 0.0f};
            f32 closest = std::numeric_limits<f32>::max(); // of the lakes
            for (const Look& look : kLooks) {
                const Closest lake = look.map == s_mapId && !look.isRiver ? findSurface({inflow.line[0], inflow.level, inflow.line[1]}, &look) : Closest{};
                const f32 away = std::hypot(lake.toSide, lake.level - inflow.level);
                if (lake.look != nullptr && away < closest) {
                    closest = away;
                    std::copy(std::begin(look.shallow), std::end(look.shallow), fall.color);
                }
            }
            rapids.push_back(fall);
            continue;
        }
        // One line for the whole mouth, between the two corners that are the furthest apart
        const f32 x[] = {same->line[0], same->line[2], inflow.line[0], inflow.line[2]};
        const f32 z[] = {same->line[1], same->line[3], inflow.line[1], inflow.line[3]};
        f32 longest = 0.0f;
        for (int i = 0; i < 4; i++) {
            for (int k = i + 1; k < 4; k++) {
                const f32 length = std::hypot(x[k] - x[i], z[k] - z[i]);
                if (length > longest) {
                    longest = length;
                    same->line[0] = x[i], same->line[1] = z[i], same->line[2] = x[k], same->line[3] = z[k];
                }
            }
        }
    }
    for (monado::WaterFall& fall : rapids) {
        fall.seed = (f32)s_falls.size();
        s_falls.push_back(fall);
    }
}

// Finds the water and the waterfalls of the map. Those among the things in `things` too, if it is not null.
void build(LOD::LODManager* things) {
    s_surfaces.clear();
    s_gleams.clear();
    s_hidden.clear();
    s_points.clear();
    s_areas.clear();
    s_mouths.clear();
    s_kinds.clear();
    s_falls.clear();
    s_inflows.clear();
    s_hasOpaque = false;
    s_hasFlows = false;
    s_isBuilt = isChosen(); // or update() does it, once it is
    if (s_map == nullptr || !s_isBuilt) {
        return;
    }
    const g3d::ResMdl model = s_map->getResMdl();
    if (!model.IsValid()) {
        return;
    }
    for (const bool isOpaque : {true, false}) {
        map_mesh::forEachDraw(model, isOpaque ? "DrawOpa" : "DrawXlu", [&](u32 materialId, u32 shapeId) {
            const g3d::ResMat material = model.GetResMat((int)materialId);
            const g3d::ResShp shape = model.GetResShp((int)shapeId);
            const Look* look = findLook(material);
            Surface surface = {material.ptr(), shape.ptr(), isOpaque, {}};
            if (look != nullptr && addSurface(model, shape, look, surface)) {
                s_surfaces.push_back(std::move(surface));
                s_hasOpaque |= isOpaque;
            } else if (isHidden(material)) {
                s_hidden.push_back(material.ptr());
            } else if (!isOpaque && countWaveLayers(material) == GLEAM_LAYERS) {
                s_gleams.push_back(material.ptr());
            }
        });
    }
    for (const Look& look : kLooks) {
        if (things != nullptr && look.map == s_mapId && look.lodWater != nullptr) {
            const std::vector<LOD::LODManager::Corner> corners = things->readTriangles({look.lodWater});
            for (size_t i = 0; i + 2 < corners.size(); i += 3) {
                Triangle triangle;
                for (int k = 0; k < 3; k++) {
                    const ml::CVec3& place = corners[i + k].place;
                    triangle.corners[k] = {place.x, place.y, place.z};
                }
                if (getFlatness(triangle) >= MIN_FLATNESS) {
                    addTriangle(&look, 0, triangle);
                }
            }
        }
    }
    for (const Look& look : kLooks) {
        if (things != nullptr && look.map == s_mapId && look.lodSpray[0] != nullptr) {
            things->shorten(getNames(look.lodSpray), [](const ml::CVec3 (&places)[3]) {
                Triangle triangle;
                for (int k = 0; k < 3; k++) {
                    triangle.corners[k] = {places[k].x, places[k].y, places[k].z};
                }
                const ml::CVec3 middle = (places[0] + places[1] + places[2]) * (1.0f / 3.0f);
                const Closest surface = findSurface(middle);
                return getFlatness(triangle) >= MIN_FLATNESS && surface.look != nullptr &&
                       std::fabs(surface.level - middle.y) < 2.0f;
            });
        }
    }
    addRiversToLakes();
    addInflows();
    addFalls(model, things);
    addRapids();
    for (const Look& look : kLooks) {
        if (look.map != s_mapId) {
            continue;
        }
        const u32 first = (u32)s_points.size();
        if (look.isWider) {
            addShores(&look); // before the others, which overlap them
        }
        if (look.isRiver) {
            addRiver(&look);
        }
        for (const Area& area : s_areas) {
            for (const Triangle& triangle : area.triangles) {
                for (int i = 0; i < 3 && area.look == &look && !look.isRiver; i++) {
                    const Point& point = triangle.corners[i];
                    s_points.push_back({point.x, point.y, point.z, 0.0f, 0, {0, 0}, 0});
                }
            }
        }
        if (s_points.size() > first) {
            Kind kind = {&look, first, (u32)s_points.size() - first, {}};
            rebuildKindCells(kind);
            s_kinds.push_back(std::move(kind));
        }
    }
    ++s_pointsRevision;
}

// Whether some of the water of the map is among the things of LOD::LODManager.
bool hasLodWater() {
    return std::any_of(std::begin(kLooks), std::end(kLooks),
                       [](const Look& look) { return look.map == s_mapId && look.lodWater != nullptr; });
}

// Whether the water of the scene is replaced.
bool isOn(CScn* scene) {
    // A cutscene with things of its own hides those of the map, and that water with them
    if (hasLodWater() && (getThings() == nullptr || CTaskLOD::spInstance->mpActiveManager != getThings())) {
        return false;
    }
    return !s_kinds.empty() && isInScene(s_map) && scene->mHasDepthEffects && ml::gpHostDrawWater != nullptr &&
           isChosen();
}

} // namespace

void setMap(CScnItemModelNw4r* map, int id) {
    s_map = map;
    s_mapId = id;
    s_rains = false; // until setRain says so
    s_rain = 0.0f;
    s_thingsSerial = 0;
    s_currents.clear();
    s_currentsSerial = 0;
    s_flows.clear();
    s_walls.clear();
    s_age = 0.0;
    build(nullptr); // the things of the map are loaded later, see update()
}

void setRain(bool rains, bool now) {
    s_rains = rains;
    if (now) {
        s_rain = rains ? 1.0f : 0.0f;
    }
}

void update() {
    if (s_map != nullptr) {
        LOD::LODManager* things = getThings();
        if (hasLodWater() && things != nullptr && s_thingsSerial != things->mFileSerial &&
            isChosen()) {
            s_thingsSerial = things->mFileSerial;
            build(things);
        } else if (isChosen() && !s_isBuilt) { // changed in the menu
            build(nullptr);
        }
        s_step = s_map->getAnimSpeed() * s_map->mParent->getFrameDelta() / 30.0f;
        s_rain = std::clamp(s_rain + (s_rains ? s_step : -s_step) / RAIN_TIME, 0.0f, 1.0f);
        s_age += s_step;
        s_time = std::fmod(s_time + s_step, (f64)monado::WATER_PERIOD);
        if (s_kinds.empty()) {
            return;
        }
        // The collision is loaded after the map
        if (s_currentsSerial != sColiFileSerial && sColiMoverState.mFile != nullptr && isChosen()) {
            s_currentsSerial = sColiFileSerial;
            readCurrents();
        }
        if (!s_isBuilt || s_currentsSerial != sColiFileSerial || !isChosen()) {
            return;
        }
        std::vector<bool> without;
        for (const Current& current : s_currents) {
            if (current.volume >= 0) {
                without.push_back(isOff(current));
            }
        }
        if (!s_hasFlows || without != s_flowsWithout) {
            s_hasFlows = true;
            s_flowsWithout = without;
            addFlows();
        }
    }
}

std::vector<f32> getRiverCurrents() {
    std::vector<f32> currents;
    for (const Flow& flow : s_flows) {
        if (flow.look->isRiver && s_age - flow.time < 0.5) { // the others are not drawn any more
            const monado::WaterPoint* point = findRiverPoint(flow.eye.x, flow.eye.z, flow.eye.y, flow.look);
            const auto pace = s_paces.find(flow.look);
            if (point != nullptr && pace != s_paces.end()) {
                const f32 speed = pace->second.speed * (point->pace / 127.0f);
                currents.insert(currents.end(), {speed * (point->flow[0] / 127.0f), speed * (point->flow[1] / 127.0f)});
            }
        }
    }
    return currents;
}

OpaquePass::OpaquePass(CScn* scene) {
    if (s_hasOpaque && isOn(scene)) {
        s_isOpaquePass = true;
        g3d::gpDrawInPlaceOf = drawInPlaceOf;
        g3d::gpGetDisplayListInPlaceOf = getDisplayListInPlaceOf;
    }
}

OpaquePass::~OpaquePass() {
    s_isOpaquePass = false;
    g3d::gpDrawInPlaceOf = nullptr;
    g3d::gpGetDisplayListInPlaceOf = nullptr;
}

Replacement::Replacement(CScn* scene, const ml::DepthView& picture) {
    if (isOn(scene)) {
        s_scene = scene;
        s_picture = picture;
        s_state = State::NotDrawn;
        g3d::gpDrawInPlaceOf = drawInPlaceOf;
        g3d::gpGetDisplayListInPlaceOf = getDisplayListInPlaceOf;
        if (hasLodWater()) {
            getThings()->mBeforeTranslucent = drawOnce; // of the map, there may be none in the picture
        }
        drawMirror();
    }
}

Replacement::~Replacement() {
    if (g3d::gpDrawInPlaceOf != nullptr && s_hasOpaque) {
        drawOnce(); // if nothing transparent of the map was in the picture
    }
    if (g3d::gpDrawInPlaceOf != nullptr && s_state == State::Drawn && ml::gpHostDrawMist != nullptr) {
        ml::gpHostDrawMist();
    }
    g3d::gpDrawInPlaceOf = nullptr;
    g3d::gpGetDisplayListInPlaceOf = nullptr;
    if (LOD::LODManager* things = getThings()) {
        things->mHiddenTextures.clear();
        things->mIsShortened = false;
        things->mBeforeTranslucent = nullptr;
    }
    if (ml::gpHostForgetWaterPicture != nullptr) {
        ml::gpHostForgetWaterPicture();
    }
}

} // namespace better_water
