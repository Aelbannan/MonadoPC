#pragma once

#include "kyoshin/cf/Talks.hpp" // PC version
#include "monolib/work/CTTask.hpp"

class IUICf;

// Common task base of the in-game menus.
class IUICf : public CTTask<IUICf> {
public:
    IUICf() : mRemoveRequest(false), mCloseRequest(0) {}

    bool mRemoveRequest; // 0x54
    u8 mCloseRequest; // 0x55
    u32 mTalkId = 0; // PC version: for a screen of a shop, the talk it belongs to

    virtual void stepMove() { // PC version, as IUIWindow
        const cf::talks::WindowScope talk(mTalkId);
        if (!cf::talks::isHeld() && !cf::talks::isCovered()) {
            Move();
        }
    }
}; // size: 0x58
