#pragma once

// PC version, for shorter loads and jumps to another map.

namespace monado {
namespace fast_loading {

// The setting fast_loading: whether the game does not wait for the screen in this frame. A load takes a fixed number of
// frames, mostly to go from one file to the next, and files are read much faster than on the Wii. Only while nothing but
// black or the loading screen is there: fades, events and movies keep their speed. Only for the thread that runs the game.
// (kyoshin/CTaskGame.cpp)
bool isOn();

} // namespace fast_loading
} // namespace monado
