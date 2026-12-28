#pragma once

#include <types.h>
#include <revolution/MTX.h>
#include "monolib/math/CVec3.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"
#include <nw4r/g3d/res/g3d_resfile.h>

struct MPFDrawSlot;

class CScn;
class CView;
namespace ml { struct CMat34; }
struct MpfFileHeader;

namespace nw4r {
namespace g3d {
class ScnProc;
}
} // namespace nw4r

// The map part file of a field map: its resources, its draw buffer and its place in the
// scene. (name-guess)
class MpfMapPart {
public:
    MpfMapPart() : mFlags(0), mSlots(nullptr), mResFile(nullptr), mScnProc(nullptr) {
        clear();
    }
    ~MpfMapPart() { clear(); }

    // Releases everything.
    void clear();

    static MPFDrawSlot* spSharedBuffer; // draw buffer shared by all maps
    int attach(MpfFileHeader* desc, CScn* scn, CView* view);
    void update(ml::CMat34* viewMtx);
    void detach();
    // name-guess: (re)allocates the draw buffer.
    void allocBuffer(u32 slotSize, u32 listSize);
    // Lays the draw buffer out anew when the player has changed the amount of grass.
    void updateGrassScale();
    // Gives mSlots back if it is this map's own.
    void freeSlots();
    static void drawCallback(nw4r::g3d::ScnProc* proc, bool opa);
    // After the opaque pass of a scene: marks the plants in it for the shadows if those need it, see
    // monolib/scn/PlantMarks.hpp. (PC)
    static void markPlants(bool areNeeded);
    // After the shadows of the scene.
    static void forgetPlants();

    void setTimeScale(float value);
    void setWind(int wind);
    void showPart(int index);
    void hidePart(int index);
    void markDirty();
    void replant();
    static void createSharedBuffer();  // name-guess
    static void destroySharedBuffer(); // name-guess

    enum Flag {
        FLAG_LOADED = 0x1,  // mResFile is in use
        FLAG_BUFFER = 0x2,  // mSlots is allocated
        FLAG_VISIBLE = 0x4,
        FLAG_GREY = 0x8,
        FLAG_PLACE = 0x10, // the scatter billboards follow the viewpoint (name-guess)
        FLAG_OWN_SLOTS = 0x20 // mSlots is only for this map (PC)
    };

    ml::CVec3 mPos;                  // 0x00
    MpfFileHeader* mDesc;          // 0x0C
    u32 mFlags;                      // 0x10
    MPFDrawSlot* mSlots;             // 0x14 draw buffer: slots, marks and display lists
    u8* mDrawCfg;                    // 0x18 display lists (MPFDrawCfg)
    u32* mMarks;                     // 0x1C mark lists of MpfLayerDrawer
    nw4r::g3d::ResFile mResFile;     // 0x20
    mpfsys::MpfDrawState mDrawState;  // 0x24
    nw4r::g3d::ScnProc* mScnProc;    // 0x2E38
};
