#pragma once

#include <types.h>

// A host compiles the pipeline of a draw with a new GX state in the background, and leaves such draws out until it is
// done. That can take seconds on a busy machine, which is fine for one object of a scene, but not for a picture that
// is all there is on the screen.
namespace ml {

typedef void (*SetDrawsBlockingFn)(bool blocking);

// Set by the host's GX. The headless one draws nothing and has none.
inline SetDrawsBlockingFn gpHostSetDrawsBlocking = nullptr;

// While it lives, draws wait for their pipelines.
class CBlockingDraws {
public:
    CBlockingDraws() { set(true); }
    ~CBlockingDraws() { set(false); }
    CBlockingDraws(const CBlockingDraws&) = delete;
    CBlockingDraws& operator=(const CBlockingDraws&) = delete;

private:
    static void set(bool blocking) {
        if (gpHostSetDrawsBlocking != nullptr) {
            gpHostSetDrawsBlocking(blocking);
        }
    }
};

} // namespace ml
