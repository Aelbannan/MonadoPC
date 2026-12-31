#pragma once

#include <types.h>

#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/IActParamEvent.hpp"
#include "monolib/math.hpp"

#include <vector>

class CEventFile;
class CFileHandle;
class CScn;
class CScnItemAnim;
class CScnItemModel;
class CView;
class IWorkEvent;

// PC version: shows an enemy as it stands around, in a rectangle of a page. It has a scene and a view of its own, which cuts off
// what does not fit. The page forwards its file events.
class CModelDispEnemy : public IActParamEvent {
public:
    void open(CScn* menuScene);
    void close();
    // `resource` is that of BTL_enelist, null for none. The file is read when it has been the same for some frames
    void show(const char* resource);
    bool attach(CEventFile* event); // whether it was the file of this
    // Once a frame. The rectangle is in units of the layouts, with y downwards from the middle of the page
    void update(IWorkEvent* page, f32 x, f32 y, f32 width, f32 height, u8 alpha);
    void hide(); // until the next update
    bool isShown() const;

private:
    void place(f32 x, f32 y, f32 width, f32 height);
    void read(IWorkEvent* page);
    void build();
    bool pointCamera();
    void release();

    CScn* mScene = nullptr;
    CView* mView = nullptr;
    CFileHandle* mFile = nullptr;
    u8* mData = nullptr; // an archive with the model and its motions
    CScnItemModel* mModel = nullptr;
    CScnItemAnim* mMotion = nullptr;
    cf::CActParamAnimGame mActParam;
    std::vector<u32> mBones; // nodes that the picture has to show
    ml::CVec3 mLow, mHigh; // where they have been, in the axes of the camera
    f32 mCameraDistance = 0.0f, mCameraRight = 0.0f, mCameraUp = 0.0f; // distance 0: not placed yet
    u32 mWanted = 0, mLoaded = 0; // tokens of the file
    int mFramesWanted = 0;
    f32 mTransparency = 1.0f; // 1: invisible
    f32 mAspect = 1.0f; // of the rectangle on the screen
};
