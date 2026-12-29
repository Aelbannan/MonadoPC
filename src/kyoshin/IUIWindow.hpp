#pragma once

#include <types.h>
#include "kyoshin/cf/Talks.hpp" // PC version
#include "monolib/work/CTTask.hpp"

namespace nw4r {
namespace lyt {
class Layout;
}
} // namespace nw4r
struct CTagProcessor;

// The base of all windows. They are children of CUIWindowManager, which removes one when mRemoveRequest is set and
// asks a talk window to close with mCloseRequest.
class IUIWindow : public CTTask<IUIWindow> {
public:
    IUIWindow()
        : mLayout(nullptr), mField58(nullptr), mTagProc(nullptr), mSelectNum(-1), mRemoveRequest(false), mCloseRequest(0),
          mForceClose(0), mIsBlocking(true), mObjectId(0) {}

    virtual ~IUIWindow() {}
    s32 getSelectNum();
    // PC version: whether it can be in one half of the split screen (split_view::getTalkHalf). Otherwise what the game
    // waits for takes the whole screen.
    virtual bool fitsHalf() const { return false; }
    // PC version: with the talk it belongs to, and not while that waits
    virtual void stepMove() {
        const cf::talks::WindowScope talk(mTalkId);
        if (!cf::talks::isHeld() && !cf::talks::isCovered()) {
            Move();
        }
    }

    nw4r::lyt::Layout* mLayout; // 0x54 built in Init
    void* mField58;             // 0x58 nothing reads it
    CTagProcessor* mTagProc;    // 0x5C message tags, only in talk windows
    s32 mSelectNum;             // 0x60 picked choice, -1 until there is one
    bool mRemoveRequest;        // 0x64
    u8 mCloseRequest;           // 0x65
    u8 mForceClose;             // 0x66
    bool mIsBlocking;           // 0x67 counts for CUIWindowManager::isBlocking
    u32 mObjectId;              // 0x68
    u32 mTalkId = cf::talks::getId(); // PC version: the talk that has opened it, 0: none
    int mPlayer = -1; // PC version: the player whom a window beside somebody else's talk is for, -1: everybody
}; // size: 0x6C
