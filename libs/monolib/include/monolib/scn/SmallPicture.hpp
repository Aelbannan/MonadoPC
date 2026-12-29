#pragma once

#include <types.h>

namespace ml {

// PC version. A picture of its own for steps that only need a small part of the frame buffer. The Wii draws them into a
// corner of that and copies them from there. Many graphics cards store and load all of the frame buffer for each such
// copy, which takes long at a high resolution. Only a host has these, null without one.
// The size is in pixels of the game, and gets as many real ones as in the frame buffer. False if there is none; then the
// second must not be called.
inline bool (*gpHostBeginSmallPicture)(u16 width, u16 height) = nullptr;
inline void (*gpHostEndSmallPicture)() = nullptr;

// Everything goes there while this exists, if `isOn`. Its top left is at 0, 0. It starts black, with a pixel projection.
class SmallPicture {
public:
    SmallPicture(u16 width, u16 height);
    ~SmallPicture();
    SmallPicture(const SmallPicture&) = delete;
    SmallPicture& operator=(const SmallPicture&) = delete;

    const bool isOn;
};

} // namespace ml
