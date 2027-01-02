#pragma once

#include <types.h>
#include <revolution/GX.h>                  // GXLightObj members
#include <nw4r/g3d/res/g3d_resfile.h>
#include <nw4r/g3d/res/g3d_resmat.h>
#include <nw4r/math/math_types.h>
#include "monolib/math/CCol4.hpp"
#include "monolib/lod/LODMemMan.hpp"
#include "monolib/lod/LODSwing.hpp"

#include <functional>
#include <map>
#include <vector>

class CLight;
class CScn;
class CScnItem;

namespace nw4r {
namespace g3d {
class ScnMdl;
class ScnProc;
class ScnGroup;
}
}

struct LodStateRec;

namespace LOD {

struct LodDrawObject;

/** A model that is placed as an element. */
struct LODModelSlot {
    // name-guess
    enum Flag {
        FLAG_USED = 0x1,    // asked for in this frame
        FLAG_REMOVED = 0x4  // out of the scene, destroyed in the next frame
    };

    /* 0x00 */ nw4r::g3d::ScnMdl* mObject; // g3d model (showModelInSlot)
    /* 0x04 */ s32 mId;                    // -1 while the slot is free
    /* 0x08 */ u16 field_0x08;             // (only ever cleared)
    /* 0x0A */ u16 mFlags;                 // Flag
};

/** A block in use. */
struct LODBlockSlot {
    // name-guess
    enum Flag {
        FLAG_USED = 0x1  // asked for in this frame
    };

    /* 0x00 */ nw4r::g3d::ResFile mResFile; // textures of the block
    /* 0x04 */ LODBlockHeader* mBlock;      // loaded block
    /* 0x08 */ s16 mId;                     // block index (-1 while the slot is free)
    /* 0x0A */ u16 mFlags;                  // Flag
};

/** The lights of one slot of CLightEnv (see sLodLightGroupTable). */
struct LODLightGroup {
    /* 0x000 */ GXLightObj mLightObjs[8];
    /* 0x200 */ ml::CCol4  mLightColors[8];   // light colours, scaled by their intensity
    /* 0x280 */ s32        mLightCount;
    /* 0x284 */ u32        mScaledMask;      // lights that LODElemDesc::mLightScale scales: all but point and spot lights
    /* 0x288 */ u32        mLightMask;      // GXLightID of all lights
};

/**
 * Models, blocks and lights of an LODManager: the models that are placed as elements,
 * with the scene group that holds them, the blocks in use, and the lights that shine on
 * the map.
 */
class LODG3dMgr {
public:
    static const int MAX_SLOTS = 64; // PC version: 16 on the Wii, see map_distance

    LODG3dMgr() {
        mGroup = nullptr;
        for (int i = 0; i < MAX_SLOTS; i++) mBlocks[i].mBlock = nullptr;
        for (int i = 0; i < MAX_SLOTS; i++) mSlots[i].mObject = nullptr;
    }

    void removeUnused(LODMemMan* memMan);
    void destroyAllG3dObjects();
    void removeFromScene(CScn* scene);
    void setup(nw4r::g3d::ResFileData* resFile, CScn* scene);
    void clearLights();
    void resetLightColor();
    void setLightScale(s16 value);
    void initLightScales();
    void loadLights(int group);
    void addLight(CLight* light, const f32 viewMtx[3][4], int group);


    int showModel(CScn* scene, u32 mdlIdx, u32 elem, const LODElemDesc* desc);
    s16 findBlock(s32 id) const;
    s32 acquireBlock(LODMemMan* memMan, s32 id, s32* outSlot);
    int showModelInSlot(CScn* scene, nw4r::g3d::ResFile* resFile, u32 id,
                        int mdlIdx, const LODElemDesc* desc);

    /* 0x000 */ nw4r::g3d::ScnGroup* mGroup;   // holds the models
    /* 0x004 */ nw4r::g3d::ResFile mResFile;   // models of the file
    /* 0x008 */ LODBlockSlot mBlocks[MAX_SLOTS];   // 0x008..0x0C8
    /* 0x0C8 */ LODModelSlot mSlots[MAX_SLOTS];         // 0x0C8..0x188
    /* 0x188 */ LODLightGroup mLightGroups[3]; // 0x188..0x92C
    /* 0x92C */ GXLightObj mLight;             // only its colour is ever set
    /* 0x96C */ f32 mLightScale;               // of the element that is drawn
    /* 0x970 */ f32 mLoadedLightScale;         // scale the lights are loaded with
    /* 0x974 */ s32 mLoadedGroup;             // light group that is loaded, -1: none
};

/**
 * Draws the elements of a map LOD file. CTaskLOD holds one, and makes another
 * one while an event shows its own map. (name-guess, and all member names)
 */
class LODManager {
public:
    // name-guess: mFlags
    enum Flag {
        FLAG_ENABLED = 0x1,
        FLAG_DRAW = 0x2,
        FLAG_READY = 0x4,              // the file is set up
        FLAG_PAUSED = 0x8,             // neither animated nor drawn
        FLAG_NO_SWING = 0x10,          // only read
        FLAG_NO_HIDDEN_TEST = 0x20,    // no test against the collision; only read
        FLAG_RED_ONLY = 0x40,          // draws red in all colour channels
        FLAG_UPDATED = 0x80,           // update has run
        FLAG_WEATHER = 0x100,          // weather A or B is shown
        FLAG_FADE_IN = 0x200,          // fadeElements
        FLAG_FADE_OUT = 0x400,
        FLAG_PALETTE_MODEL = 0x800,    // has mPaletteModel
        FLAG_TEX_NAMES_FOUND = 0x1000,
        FLAG_TEX_NAMES = 0x2000,       // the file has texture names
        FLAG_CLOSED = 0x8000,          // the models are destroyed after another frame
        FLAG_DESTROY_MODELS = 0x10000
    };

    // name-guess: mDrawFlags
    enum DrawFlag {
        DRAW_ANY = 0x1,
        DRAW_OPAQUE = 0x2,       // draw chains in use
        DRAW_TRANSLUCENT = 0x4,
        DRAW_BLOOM = 0x8,
        DRAW_HIDDEN_TEST = 0x10  // test against the collision
    };

    LODManager();
    ~LODManager();

    void allocFileBuffer(u32 handle, u32 size);

    void setupFile(LODFileHeader* file);
    bool openFile(LODFileHeader* file, CScn* scene);
    void clear();
    void releaseAll();
    void closeFile(int forgetFile);
    void update();
    void updateView(const nw4r::math::MTX34* viewMtx, f32 fovy);
    void beginElements(const nw4r::math::MTX34* viewMtx);
    void draw(const nw4r::math::MTX34* viewMtx, int opaque);
    // PC version. The transparent pass of draw() leaves out the elements with one of these textures
    std::vector<const char*> mHiddenTextures;
    // PC version. Called before that pass, if it is not null
    void (*mBeforeTranslucent)() = nullptr;
    bool isHidden(const LODElem& elem) const;
    // PC version. Corners of triangles in the world, three for each. `alpha` is that of their color, 0 to 1.
    struct Corner {
        ml::CVec3 place;
        f32 alpha;
    };
    // Those of all elements that have one of these textures, each at its finest. Not of elements that move, or in blocks.
    std::vector<Corner> readTriangles(const std::vector<const char*>& textures) const;
    // PC version. Makes copies of the display lists with one of these textures, without the triangles that `isLeftOut`
    // is true for. The transparent pass draws them while mIsShortened.
    void shorten(const std::vector<const char*>& textures,
                 const std::function<bool(const ml::CVec3 (&)[3])>& isLeftOut);
    struct alignas(32) ListPart { // the size of a display list is a multiple of it
        u8 bytes[32];
    };
    using ShortenedLists = std::map<const void*, std::vector<ListPart>>; // by the display list of the file
    ShortenedLists mShortened;
    bool mIsShortened = false;
    static inline const ShortenedLists* sDrawnShortened = nullptr; // of the manager that is drawing, if it uses them
    bool canRead() const { return mFile != nullptr && (mFlags & FLAG_READY) && mFile->mHasTexFile != 0; }
    bool hasTexture(const LodStateRec& state, const std::vector<const char*>& textures) const;
    LodDrawObject* findObject(int index, const std::vector<const char*>& textures) const;
    u32 mFileSerial = 0; // another one whenever a file is opened or closed
    // PC version. `lightMtx` is the matrix of the camera, in the world, and `range` half the size of what it sees.
    struct ShadowRange {
        f32 width, depth;
        f32 minCaster; // radius of the smallest elements
        // For a view in perspective: half of what it sees in a distance of 1, and `depth` is how far it sees
        f32 slantX = 0.0f, slantY = 0.0f;
        // Optional view-space clip plane (ax + by + cz + d >= 0 is kept), e.g. water surface for reflections.
        f32 clipPlane[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        bool hasClipPlane = false;

        bool contains(const ml::CVec3& place, f32 radius) const {
            if (radius < minCaster) {
                return false;
            }
            if (hasClipPlane &&
                clipPlane[0] * place.x + clipPlane[1] * place.y + clipPlane[2] * place.z + clipPlane[3] + radius <
                    0.0f) {
                return false;
            }
            if (slantX > 0.0f) {
                const f32 ahead = -place.z;
                return ahead > -radius && ahead < depth + radius &&
                       ml::math::abs(place.x) < ahead * slantX + radius * (1.0f + slantX) &&
                       ml::math::abs(place.y) < ahead * slantY + radius * (1.0f + slantY);
            }
            return ml::math::abs(place.x) < width + radius && ml::math::abs(place.y) < width + radius &&
                   ml::math::abs(place.z) < depth + radius;
        }
    };
    void drawShadowCasters(const nw4r::math::MTX34& lightMtx, const nw4r::math::MTX34& cameraMtx,
                           const ShadowRange& range, bool depthOnly = false);
    struct ShadowCaster {
        u16 elem, type;
        s16 block; // its slot, or -1
    };
    void findShadowCasters(const LODBoxElem* box, bool isRoot, const nw4r::math::MTX34& toLight,
                           const ShadowRange& range, std::vector<bool>& seen, std::vector<ShadowCaster>& casters) const;
    void setRunning(int running);
    void setPaletteModel(CScnItem* item);
    void setColiLeadFrames(float frames);
    void setTime(u32 hour, u32 minute, u32 second);
    void showElements(int id);
    void hideElements(int id);
    void setElementsVisible(int id, int visible);
    bool isElementVisible(int id);
    void setElementAlpha(int id, f32 value);
    void fadeElements(f32 frames, int id, int show);
    void setElementLoop(int id, int loop);
    void setElementFrame(int id, f32 frame);
    void setElementLastFrame(int id);
    f32 getElementFrame(int id);
    void setElementPlaying(int id, int playing);
    void setElementReverse(int id, int reverse);
    void setElementGroup(int id, int group);
    u16 getElementGroup(int id);
    void setElementEndFrame(int id, f32 frame);
    f32 getElementEndFrame(int id);
    void updateElement(int id);
    void setPlaySpeed(float speed);
    float getPlaySpeed();
    void setWeather(int enable, int weather, f32 fadeFrames);
    void setWind(int wind);
    void linkVisibleElements(LODBoxElem* root);
    void linkBox(LODBoxElem* box);
    void linkBoxElements(u16 count, const LODTypedElem* list);
    void linkAnimElements();
    void findNamedTextures();
    void unlinkElement(LODElem* elem);
    void linkElementToChains(LODElem* elem, u16 typeIndex, const ml::CVec3* delta);
    void joinTypeChains(int typeCount);
    void updateElementAnim(LODElem* elem);
    void updateAnimElements();
    void collectLights(const nw4r::math::MTX34* viewMtx);
    static void drawOpaqueProc(nw4r::g3d::ScnProc* proc, bool opa);
    static void drawTranslucentProc(nw4r::g3d::ScnProc* proc, bool opa);

public:
    /* 0x000 */ nw4r::g3d::ResFile mResFile;  // textures of the file
    /* 0x004 */ LODElem* mElems;
    /* 0x008 */ LODElem** mTypeChains;               // per type and draw chain: first and last element
    /* 0x00C */ LODAnimElem* mAnims;  // in the order of mAnimDescs
    /* 0x010 */ LODElem* mActiveHead;  // elements that are animated
    /* 0x014 */ LODElem* mActiveTail;
    /* 0x018 */ s32 mElemCount;
    /* 0x01C */ CScn* mScene;
    /* 0x020 */ ml::CVec3 mViewPos;  // camera position
    /* 0x02C */ ml::CVec3 mViewDir;  // camera direction
    /* 0x038 */ f32 mViewDirInvLenSq;  // 1 / (length of mViewDir)^2
    /* 0x03C */ LODElem* mFileChains[3];  // draw chains of the elements of the file
    /* 0x048 */ LODElem* mBlockChains[3];  // draw chains of the elements in blocks
    /* 0x054 */ LODElem* mFadeElems[2];  // elements whose bloom part fades (fadeElements)
    /* 0x05C */ LODFileHeader* mFile;
    /* 0x060 */ LODBoxElem* mBoxes;
    /* 0x064 */ u32* mSeenBits;  // elements already handled in this view
    /* 0x068 */ u32 mDrawFlags;  // DrawFlag
    /* 0x06C */ u32 mFlags;  // Flag
    /* 0x070 */ u32 mTypeFlags;  // flags of all types in view
    /* 0x074 */ f32 mConeSlope;  // view cone
    /* 0x078 */ f32 mConeRadiusScale;
    /* 0x07C */ f32 mPlaySpeed;
    /* 0x080 */ f32 mFrameStep;  // frames to advance
    /* 0x084 */ f32 mWeatherFadeSpeed;  // of mWeatherAlphas
    /* 0x088 */ f32 mFadeFrame;  // frames of the fade so far
    /* 0x08C */ f32 mFadeFrames;  // length of the fade
    /* 0x090 */ LODElemDesc* mElemDescs;
    /* 0x094 */ LODTypeDesc* mTypes;
    /* 0x098 */ LODColiRecord* mColiRecords;
    /* 0x09C */ LODAnimDesc* mAnimDescs;
    /* 0x0A0 */ monado::be_u16* mAnimIndices;              // LODAnimElem of each element
    /* 0x0A4 */ s32 mAnimDescCount;
    /* 0x0A8 */ nw4r::g3d::ScnProc* mOpaProc;
    /* 0x0AC */ nw4r::g3d::ScnProc* mXluProc;
    /* 0x0B0 */ nw4r::g3d::ResTexPlttInfo* mTexPlttInfos;  // per name of LODTexNameGroup
    /* 0x0B4 */ CScnItem* mPaletteModel;             // model whose textures replace the named ones (setPaletteModel)
    /* 0x0B8 */ u16 mHour;  // time of day
    /* 0x0BA */ u16 mMinute;
    /* 0x0BC */ u16 mSecond;
    /* 0x0BE */ s16 mWeather;  // index in mWeatherAlphas
    /* 0x0C0 */ f32 mWeatherAlphas[3];  // how far the weathers A and B are faded in (0..1), and either of them
    /* 0x0CC */ LODG3dMgr mG3dMgr;
    /* 0x0A44 */ LOD::LODMemMan mMemMan;
    /* 0x0ABC */ LOD::LODSwing mSwing;  // swinging and wandering points
    /* 0x1CDC */ f32 mColiLeadFrames;  // frames the collision is ahead of the drawing
};

} // namespace LOD
