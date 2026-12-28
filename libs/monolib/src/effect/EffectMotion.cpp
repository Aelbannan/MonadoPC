// PC version. See monolib/effect/EffectMotion.hpp.

#include <types.h>
#include <revolution/GX.h>
#include "monolib/effect/EffectMotion.hpp"
#include "monolib/core/CEffectPool.hpp"
#include "monolib/core/CLytBind.hpp"
#include "monolib/core/CSchedule.hpp"
#include "monolib/effect/CEffectObj.hpp"
#include "monolib/effect/EffectNode.hpp"
#include "monolib/effect/EffectRoot.hpp"
#include "monolib/scn/DisplayMotion.hpp"
#include "monolib/work/PicturePair.hpp"
#include "../scn/CScnEffectActNw4r.hpp"
#include "../scn/CScnItemModelNw4r.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

using namespace ml::picture_pair;
using nw4r::math::MTX34;

namespace {

// What an effect node looked like in the last two updates
struct NodeMotion {
    MTX34 previous, current;
    // The joint that the effect hangs on
    MTX34 previousJoint, currentJoint;
    ml::CVec4 previousScroll, currentScroll;
    ml::CVec4 scrollStep; // in the update before
    ml::CCol4 previousColor, currentColor;
    // Of those that blur, zoom or warp the view. What their size says is not in the matrix
    ml::CVec3 previousSize, currentSize;
    u32 update = 0;       // that `current` is from
    f32 speed = 0.0f;
    bool isKnown = false; // `current` is of the node that is in the pool now
    bool isValid = false; // and `previous` is where it came from
    bool hasJoint = false;
    bool hadJoint = false;
    bool isShifted = false;
    bool wasVisible = false; // before it was
};
// By the index in the pool
std::vector<NodeMotion> sNodes;

const MTX34* findJoint(const EffectNode* node) {
    const CLytBind& bind = node->mOwner->mSourceBind;
    const IEffectAct* act = bind.mType == CLytBind::BIND_ACT_JOINT      ? node->mSchedule->mAct
                            : bind.mType == CLytBind::BIND_TARGET_JOINT ? node->mSchedule->mTargetAct
                                                                        : nullptr;
    // The joint is of the act before until the bind is refreshed
    return act != nullptr && bind.mPlayer.mAct == act ? bind.mPlayer.mMtx : nullptr;
}

template <typename Function>
void forEachNode(Function function) {
    // The pool goes with the effect system
    if (!gEffectSystem.mFlags.mHasScene) {
        return;
    }
    if (sNodes.size() != SchedNode_CountTotal()) {
        sNodes.assign(SchedNode_CountTotal(), NodeMotion());
    }
    for (u32 i = 0; i < sNodes.size(); i++) {
        EffectNode* node = SchedNode_FetchByIndex(i);
        if (node != nullptr && node->flags.mPlaced) {
            function(*node, sNodes[i]);
        }
    }
}

void recordNode(EffectNode& node, NodeMotion& motion) {
    if (motion.isKnown && motion.update == gUpdateCount) {
        return;
    }
    const bool follows = motion.isKnown && motion.update + 1 == gUpdateCount;
    if (follows) {
        const ml::CVec4 &a = motion.currentScroll, &b = motion.previousScroll;
        motion.scrollStep = motion.isValid ? ml::CVec4(a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w) : ml::CVec4::zero;
    }
    motion.previous = motion.current;
    motion.previousJoint = motion.currentJoint;
    motion.previousScroll = motion.currentScroll;
    motion.previousColor = motion.currentColor;
    motion.previousSize = motion.currentSize;
    motion.hadJoint = motion.hasJoint;

    motion.current = *node.mNodeMtx;
    motion.currentScroll = node.mTexScroll.mScroll;
    motion.currentColor = node.mCurColor;
    motion.currentSize = node.mSize.mVec;
    if (node.mAct != nullptr) {
        static_cast<CScnEffectActNw4r*>(node.mAct)->mModel->mMotion.isEffect = true;
    }
    const MTX34* joint = findJoint(&node);
    motion.hasJoint = joint != nullptr;
    if (joint != nullptr) {
        motion.currentJoint = *joint;
    }
    motion.update = gUpdateCount;
    motion.isKnown = true;
    motion.isValid = false;
    if (follows) {
        const f32 speed = display_motion::getStep(motion.current, motion.previous);
        // On the screen it is in pixels
        const f32 scale = node.mOwner->mObjFlags.mScreenSpace ? 0.02f : 1.0f;
        motion.isValid = !display_motion::isJump(scale * speed, scale * motion.speed);
        motion.speed = speed;
    } else {
        motion.speed = 0.0f;
    }
}

// Moves a node with the joint it hangs on, if it does move with that: what swings goes round, and does
// not go on in a straight line.
bool shiftWithJoint(MTX34& out, const EffectNode& node, const NodeMotion& motion) {
    const MTX34* joint = findJoint(&node);
    MTX34 toJoint, toPreviousJoint;
    if (joint == nullptr || !motion.hasJoint || !motion.hadJoint ||
        !PSMTXInverse(motion.currentJoint.m, toJoint.m) ||
        !PSMTXInverse(motion.previousJoint.m, toPreviousJoint.m)) {
        return false;
    }
    MTX34 local, previousLocal, shifted;
    PSMTXConcat(toJoint.m, motion.current.m, local.m);
    PSMTXConcat(toPreviousJoint.m, motion.previous.m, previousLocal.m);
    // How far the previous place on the joint is from the current one now
    MTX34 carried;
    PSMTXConcat(motion.currentJoint.m, previousLocal.m, carried.m);
    if (display_motion::getStep(motion.current, carried) >= 0.5f * display_motion::getStep(motion.current, motion.previous)) {
        return false;
    }
    display_motion::shiftResized(shifted, local, previousLocal);
    PSMTXConcat(joint->m, shifted.m, out.m);
    // Most only take over the place of the joint, and none its size
    MTX34 free;
    display_motion::shiftResized(free, motion.current, motion.previous);
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            out.m[row][column] = free.m[row][column];
        }
    }
    return true;
}

// A texture that flows goes on. One that steps from picture to picture must not show what is between them.
f32 shiftScroll(f32 current, f32 previous, f32 lastStep) {
    const f32 step = current - previous;
    return std::fabs(step - lastStep) <= 0.1f * std::fabs(step) ? current + gShift * step : current;
}

f32 shiftColor(f32 current, f32 previous) {
    return std::clamp(current + gShift * (current - previous), std::min(0.0f, current), std::max(1.0f, current));
}

// Not past zero, which would turn it inside out
f32 shiftSize(f32 current, f32 previous) {
    return std::max(current + gShift * (current - previous), std::min(0.0f, current));
}

bool hasViewSize(const EffectNode& node) {
    const s32 type = node.mOwner->getType();
    return type == CEffectObj::TYPE_VIEW_BLUR || type == CEffectObj::TYPE_VIEW_ZOOM || type == CEffectObj::TYPE_VIEW_WARP;
}

// Sets what the nodes are drawn with. A model has got it from its node before.
class ColorSetter {
public:
    void set(EffectNode& node, const ml::CCol4& color) {
        if (node.mAct != nullptr && node.mCurColor.a != color.a) {
            // This is in its display lists, which Aurora may still read on its own thread
            if (!mIsDrawDone) {
                GXDrawDone();
                mIsDrawDone = true;
            }
            node.mAct->setTransparency(1.0f - color.a);
        }
        node.mCurColor = color;
    }

private:
    bool mIsDrawDone = false;
};

} // namespace

void effect_motion::forget(s32 poolIndex) {
    if (poolIndex >= 0 && poolIndex < static_cast<s32>(sNodes.size())) {
        sNodes[poolIndex] = NodeMotion();
    }
}

void effect_motion::record() { forEachNode(recordNode); }

void effect_motion::shift() {
    ColorSetter color;
    forEachNode([&](EffectNode& node, NodeMotion& motion) {
        if (!motion.isValid || motion.update != gUpdateCount) {
            return;
        }
        MTX34 shifted;
        if (!shiftWithJoint(shifted, node, motion)) {
            display_motion::shiftResized(shifted, motion.current, motion.previous);
        }
        node.mNodeMtx = shifted;
        const ml::CVec4 &a = motion.currentScroll, &b = motion.previousScroll, &last = motion.scrollStep;
        node.mTexScroll.mScroll = ml::CVec4(shiftScroll(a.x, b.x, last.x), shiftScroll(a.y, b.y, last.y),
                                            shiftScroll(a.z, b.z, last.z), shiftScroll(a.w, b.w, last.w));
        const ml::CCol4 &c = motion.currentColor, &d = motion.previousColor;
        color.set(node, ml::CCol4(shiftColor(c.r, d.r), shiftColor(c.g, d.g), shiftColor(c.b, d.b), shiftColor(c.a, d.a)));
        // One that has just faded out is still seen before that
        motion.wasVisible = node.flags.mVisible != 0;
        node.flags.mVisible = node.mCurColor.a != 0.0f ? 1 : 0;
        if (hasViewSize(node)) {
            const ml::CVec3 &e = motion.currentSize, &f = motion.previousSize;
            node.mSize.mVec = ml::CVec3(shiftSize(e.x, f.x), shiftSize(e.y, f.y), shiftSize(e.z, f.z));
        }
        motion.isShifted = true;
    });
}

void effect_motion::restore() {
    ColorSetter color;
    forEachNode([&](EffectNode& node, NodeMotion& motion) {
        if (motion.isShifted) {
            node.mNodeMtx = motion.current;
            node.mTexScroll.mScroll = motion.currentScroll;
            color.set(node, motion.currentColor);
            node.flags.mVisible = motion.wasVisible ? 1 : 0;
            node.mSize.mVec = motion.currentSize;
            motion.isShifted = false;
        }
    });
}
