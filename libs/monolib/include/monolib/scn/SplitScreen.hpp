#pragma once

#include <types.h>
#include "monolib/math/CRect16.hpp"
#include "monolib/work/PicturePair.hpp"

class CScn;
class CView;

namespace ml {

// Makes room for what is drawn for this many players, before it is. Null without a limit.
inline void (*gpHostReserveDrawBuffers)(u32 players) = nullptr;

// Exchanges the pictures of the buttons for those of the device that this player has. Null without the host.
inline void (*gpHostUseButtonsOf)(int player) = nullptr;

} // namespace ml

// PC version: the scene of the field drawn twice, side by side, for two players. Camera 0 of the scene shows the
// left half and camera SECOND_CAMERA the right one. While a half is drawn that camera is the current one, the
// view has the size of the half, and CamMan_ProjectToScreen gives a place in it as one around the middle of the
// screen, half as far to the sides; so a layout keeps its proportions when half its width covers the half.
//
// The callbacks of the scene (IScnRender) draw once per half when they say that they show something of the world,
// and otherwise once over both.
class CSplitScreen {
public:
    static constexpr int COUNT = 2;
    static constexpr int SECOND_CAMERA = 1;

    // Holds from here on. The game decides it once a frame, before the menus move.
    // The first time it only makes room for the pictures, and the screen is split from the next time on.
    static void setActive(bool isActive);
    static bool isActive() { return sIsActive; }

    // One picture, but of the second camera. Also decided once a frame; not while the screen is split.
    static void setSecondFull(bool isFull) { sIsSecondFull = isFull; }
    static bool isSecondFull() { return sIsSecondFull; }
    static void useSecondCamera(CScn* scene);

    // Whose buttons are shown in what is not in one of the halves: those of the player who has the controls.
    static void setController(int player) { useButtonsOf(sController = player); }

    // While something is drawn into a half: with the buttons of its player
    class ButtonScope {
    public:
        explicit ButtonScope(int half) { useButtonsOf(half); }
        ~ButtonScope() { useButtonsOf(sController); }
        ButtonScope(const ButtonScope&) = delete;
        ButtonScope& operator=(const ButtonScope&) = delete;
    };

    // Between the begin and the end of a half
    static bool isDrawing() { return sIsDrawing; }
    // 0 for the left half and also for the full picture
    static int getHalf() { return sHalf; }
    // Which player's view is being drawn, also in the full picture
    static int getViewer() { return sIsDrawing ? sHalf : sIsSecondFull ? 1 : 0; }
    // Whether what is drawn has been drawn before since the last update: in the other half, or in the first of two
    // pictures. What moves on with each frame has done so then.
    static bool isRepeat() { return sHalf != 0 || ml::picture_pair::isSecond(); }
    // The part of the screen that is being drawn
    static const ml::CRect16& getRect() { return sRect; }

    static bool isSplit(const CScn* scene);
    static void draw(CScn* scene, CView* view);
    // The models of a menu, all of its picture but smaller (CScn::mHalfScale) in the middle of its half
    static void drawInHalf(CScn* scene, CView* view);

private:
    static void drawHalf(CScn* scene);
    static void useButtonsOf(int player) {
        if (ml::gpHostUseButtonsOf != nullptr) {
            ml::gpHostUseButtonsOf(player);
        }
    }

    static inline bool sIsActive = false;
    static inline bool sIsSecondFull = false;
    static inline bool sIsDrawing = false;
    static inline int sHalf = 0;
    static inline int sController = 0;
    static inline ml::CRect16 sRect;
};
