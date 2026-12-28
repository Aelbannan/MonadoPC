// PC version. See monolib/scn/DisplayMotion.hpp.

#include <types.h>
#include "monolib/scn/DisplayMotion.hpp"
#include "monolib/effect/EffectMotion.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCameraNw4r.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "monolib/work/PicturePair.hpp"
#include "CScnItemModelNw4r.hpp"
#include <nw4r/g3d/g3d_calcworld.h>
#include <algorithm>
#include <cmath>
#include <vector>

using namespace ml::picture_pair;
using nw4r::math::MTX34;

namespace {

// Of a camera that draws
struct CameraMotion {
    CScnItemCamera* camera = nullptr;
    ml::CMat34 oldest;
    ml::CMat34 previous;
    ml::CMat34 current;
    u32 update = 0;
    f32 speed = 0.0f;
    f32 turn = 0.0f;
    bool isValid = false;       // `previous` is of the same shot
    bool isOldestValid = false; // and so is `oldest`
};
// Menus have scenes of their own, which are drawn over the one of the game
std::vector<CameraMotion> sCameras;

CameraMotion* findMotion(const CScnItemCamera* camera) {
    const auto it = std::find_if(sCameras.begin(), sCameras.end(),
                                 [&](const CameraMotion& motion) { return motion.camera == camera; });
    return it != sCameras.end() ? &*it : nullptr;
}

// Of a camera that has moved on in the last update, and not been put elsewhere
const CameraMotion* findValidMotion(const CScnItemCamera* camera) {
    const CameraMotion* motion = findMotion(camera);
    return motion != nullptr && motion->update == gUpdateCount && motion->isValid ? motion : nullptr;
}

bool sIsActive = false;
CScnItemCamera* sDrawnCamera = nullptr; // while things are moved on

// What the game gets back when the scene, or a half of it, is drawn
struct {
    CScnItemCameraNw4r* camera = nullptr;
    ml::CMat34 matrix;
    ml::CMat34 inverse;
    CScnViewPlane localPlanes[6];
    CScnViewPlane planes[6];
    nw4r::math::FRUSTUM frustum;
} sSaved;

// The angle between two rotations, in radians
f32 getTurn(const f32 (&a)[3][4], const f32 (&b)[3][4]) {
    f32 trace = 0.0f;
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            trace += a[row][column] * b[row][column];
        }
    }
    return std::acos(std::clamp(0.5f * (trace - 1.0f), -1.0f, 1.0f));
}

void shift(f32 (&out)[3][4], const f32 (&current)[3][4], const f32 (&previous)[3][4]) {
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 4; column++) {
            out[row][column] = current[row][column] + gShift * (current[row][column] - previous[row][column]);
        }
    }
}

// Makes the rotation one again that neither scales nor bends. Fails if nothing is left of it.
bool normalizeRotation(f32 (&m)[3][4]) {
    const auto normalize = [&](int column) {
        const f32 length = std::sqrt(m[0][column] * m[0][column] + m[1][column] * m[1][column] +
                                     m[2][column] * m[2][column]);
        if (!(length > 0.01f)) {
            return false;
        }
        for (int row = 0; row < 3; row++) {
            m[row][column] /= length;
        }
        return true;
    };
    if (!normalize(2)) {
        return false;
    }
    const f32 dot = m[0][1] * m[0][2] + m[1][1] * m[1][2] + m[2][1] * m[2][2];
    for (int row = 0; row < 3; row++) {
        m[row][1] -= dot * m[row][2];
    }
    if (!normalize(1)) {
        return false;
    }
    for (int row = 0; row < 3; row++) {
        const int a = (row + 1) % 3, b = (row + 2) % 3;
        m[row][0] = m[a][1] * m[b][2] - m[b][1] * m[a][2];
    }
    return true;
}

// Splits a matrix into its axes with a length of 1, and their lengths. What is flat gets a third axis.
bool takeSize(MTX34& m, f32 (&size)[3]) {
    int flat = -1;
    for (int column = 0; column < 3; column++) {
        size[column] = std::sqrt(m.m[0][column] * m.m[0][column] + m.m[1][column] * m.m[1][column] +
                                 m.m[2][column] * m.m[2][column]);
        if (size[column] < 1e-6f) {
            if (flat >= 0) {
                return false;
            }
            flat = column;
            continue;
        }
        for (int row = 0; row < 3; row++) {
            m.m[row][column] /= size[column];
        }
    }
    if (flat >= 0) {
        const int u = (flat + 1) % 3, v = (flat + 2) % 3;
        for (int row = 0; row < 3; row++) {
            const int a = (row + 1) % 3, b = (row + 2) % 3;
            m.m[row][flat] = m.m[a][u] * m.m[b][v] - m.m[b][u] * m.m[a][v];
        }
    }
    return true;
}

void recordCamera(CScnItemCamera* camera) {
    // Those of closed menus
    sCameras.erase(std::remove_if(sCameras.begin(), sCameras.end(),
                                  [](const CameraMotion& motion) { return motion.update + 1 < gUpdateCount; }),
                   sCameras.end());
    CameraMotion* known = findMotion(camera);
    const bool follows = known != nullptr;
    if (follows && known->update == gUpdateCount) {
        return;
    }
    CameraMotion& motion = follows ? *known : sCameras.emplace_back();
    motion.oldest = motion.previous;
    motion.previous = motion.current;
    const bool wasValid = motion.isValid;
    motion.current = camera->mTransform.mLocalMat;
    motion.camera = camera;
    motion.update = gUpdateCount;
    motion.isValid = motion.isOldestValid = false;
    if (follows) {
        const f32 speed = display_motion::getStep(*motion.current, *motion.previous);
        const f32 turn = getTurn(motion.current.m, motion.previous.m);
        // A cut to somewhere else, or to another direction
        motion.isValid = !display_motion::isJump(speed, motion.speed) && turn < 0.2f + 3.0f * motion.turn &&
                         turn < 1.0f;
        motion.isOldestValid = motion.isValid && wasValid;
        // Even after a cut: what starts fast goes on from there
        motion.speed = speed;
        motion.turn = turn;
    }
}

void shiftCamera(const CameraMotion& motion) {
    CScnItemCameraNw4r* camera = static_cast<CScnItemCameraNw4r*>(motion.camera);
    ml::CAttrTransform& transform = camera->mTransform;
    sSaved.camera = camera;
    sSaved.matrix = transform.mLocalMat;
    sSaved.inverse = transform.mLocalMatInv;
    std::copy(camera->mLocalPlanes, camera->mLocalPlanes + 6, sSaved.localPlanes);
    std::copy(camera->mPlanes, camera->mPlanes + 6, sSaved.planes);
    sSaved.frustum = camera->mFrustum;

    shift(transform.mLocalMat.m, motion.current.m, motion.previous.m);
    // It speeds up and slows down smoothly. Characters do not, and would only overshoot more
    if (gShift > 0.0f && motion.isOldestValid) {
        const f32 weight = 0.5f * gShift * (gShift + 1.0f);
        for (int row = 0; row < 3; row++) {
            for (int column = 0; column < 4; column++) {
                transform.mLocalMat.m[row][column] +=
                    weight * (motion.current.m[row][column] - 2.0f * motion.previous.m[row][column] +
                              motion.oldest.m[row][column]);
            }
        }
    }
    normalizeRotation(transform.mLocalMat.m);
    transform.mLocalMat.invert(&transform.mLocalMatInv);
}

void restoreCamera() {
    CScnItemCameraNw4r* camera = sSaved.camera;
    if (camera == nullptr) {
        return;
    }
    camera->mTransform.mLocalMat = sSaved.matrix;
    camera->mTransform.mLocalMatInv = sSaved.inverse;
    std::copy(sSaved.localPlanes, sSaved.localPlanes + 6, camera->mLocalPlanes);
    std::copy(sSaved.planes, sSaved.planes + 6, camera->mPlanes);
    camera->mFrustum = sSaved.frustum;
    sSaved.camera = nullptr;
}

void findBones(ModelMotion& motion, nw4r::g3d::ResMdl mdl) {
    // The nodes are stored with the parents first
    for (u32 i = 0; i < mdl.GetResNodeNumEntries(); i++) {
        const nw4r::g3d::ResNode node = mdl.GetResNode(i);
        const nw4r::g3d::ResNode parent = node.GetParentNode();
        motion.bones.push_back({node.GetMtxID(), parent.IsValid() ? static_cast<s32>(parent.GetMtxID()) : -1});
    }
}

void recordModel(CScnItemModelNw4r* model) {
    ModelMotion& motion = model->mMotion;
    // A hidden model keeps its old matrices
    if (motion.update == gUpdateCount || model->mFlags.test(SCN_MODEL_TAKEN_OUT) ||
        !model->mFlags.test(SCN_MODEL_MTX_READY)) {
        return;
    }
    if (motion.bones.empty()) {
        findBones(motion, model->getResMdl());
    }
    const MTX34* matrices = model->mScnMdl->GetWldMtxArray();
    const u32 count = model->getResMdl().GetResMdlInfo().GetNumPosNrmMtx();
    const bool follows = motion.update + 1 == gUpdateCount && motion.current.size() == count;
    motion.previous.swap(motion.current);
    motion.current.assign(matrices, matrices + count);
    motion.update = gUpdateCount;
    motion.isValid = false;
    if (follows && count != 0) {
        const f32 speed = display_motion::getStep(motion.current[0], motion.previous[0]);
        motion.isValid = !display_motion::isJump(speed, motion.speed);
        motion.speed = speed;
    } else {
        motion.speed = 0.0f;
    }
}

void shiftModel(CScnItemModelNw4r* model) {
    ModelMotion& motion = model->mMotion;
    if (!motion.isValid || motion.update != gUpdateCount) {
        return;
    }
    MTX34* matrices = model->mScnMdl->GetWldMtxArray();
    motion.isShifted = true;
    // Shock waves and the like also grow
    const auto shiftBone = motion.isEffect ? display_motion::shiftResized : display_motion::shiftRigid;
    for (const ModelMotion::Bone& bone : motion.bones) {
        const MTX34& current = motion.current[bone.matrix];
        const MTX34& previous = motion.previous[bone.matrix];
        MTX34& out = matrices[bone.matrix];
        MTX34 toParent, toPreviousParent;
        // Relative to the parent, which leaves the bones as long as they are and their joints closed
        if (bone.parent >= 0 && PSMTXInverse(motion.current[bone.parent].m, toParent.m) &&
            PSMTXInverse(motion.previous[bone.parent].m, toPreviousParent.m)) {
            MTX34 local, previousLocal, shifted;
            PSMTXConcat(toParent.m, current.m, local.m);
            PSMTXConcat(toPreviousParent.m, previous.m, previousLocal.m);
            shiftBone(shifted, local, previousLocal);
            PSMTXConcat(matrices[bone.parent].m, shifted.m, out.m);
        } else {
            shiftBone(out, current, previous);
        }
    }
    // What is moved by several bones
    nw4r::g3d::ScnMdl* mdl = model->mScnMdl;
    if (mdl->GetByteCodeMix() != nullptr) {
        nw4r::g3d::CalcSkinning(matrices, mdl->GetWldMtxAttribArray(), mdl->GetResMdl(), mdl->GetByteCodeMix());
    }
}

template <typename Function>
void forEachModel(CScn* scene, Function function) {
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        function(static_cast<CScnItemModelNw4r*>(*it));
    }
}

} // namespace

f32 display_motion::getStep(const MTX34& a, const MTX34& b) {
    const f32 x = a.m[0][3] - b.m[0][3], y = a.m[1][3] - b.m[1][3], z = a.m[2][3] - b.m[2][3];
    return std::sqrt(x * x + y * y + z * z);
}

// Leaves the size and shape alone: what turns would grow and bend if it were only moved on in a straight line.
void display_motion::shiftRigid(MTX34& out, const MTX34& current, const MTX34& previous) {
    MTX34 shifted, inverse, turn;
    ::shift(shifted.m, current.m, previous.m);
    out = current;
    if (PSMTXInverse(current.m, inverse.m)) {
        PSMTXConcat(shifted.m, inverse.m, turn.m);
        if (normalizeRotation(turn.m)) {
            PSMTXConcat(turn.m, current.m, out.m);
        }
    }
    for (int row = 0; row < 3; row++) {
        out.m[row][3] = shifted.m[row][3];
    }
}

void display_motion::shiftResized(MTX34& out, const MTX34& current, const MTX34& previous) {
    MTX34 axes = current, previousAxes = previous;
    f32 size[3], previousSize[3];
    if (!takeSize(axes, size) || !takeSize(previousAxes, previousSize) || getTurn(axes.m, previousAxes.m) > 1.6f) {
        // Too small to see, or it turns too fast to say which way
        axes = previousAxes = current;
        size[0] = size[1] = size[2] = 1.0f;
        std::copy(size, size + 3, previousSize);
        for (int row = 0; row < 3; row++) {
            previousAxes.m[row][3] = previous.m[row][3];
        }
    }
    shiftRigid(out, axes, previousAxes);
    for (int column = 0; column < 3; column++) {
        const f32 scale = std::max(0.0f, size[column] + gShift * (size[column] - previousSize[column]));
        for (int row = 0; row < 3; row++) {
            out.m[row][column] *= scale;
        }
    }
}

void display_motion::begin(CScn* scene, bool isSplit) {
    if (gPicture == Picture::Only) {
        return;
    }
    if (gPicture == Picture::First) {
        if (isSplit) {
            recordCamera(scene->findCamera(0));
            recordCamera(scene->findCamera(CSplitScreen::SECOND_CAMERA));
        } else {
            recordCamera(scene->findCamera(-1));
        }
        forEachModel(scene, recordModel);
        effect_motion::record();
    }
    // Nothing is known about how things move across a cut
    const bool canMove = isSplit ? findValidMotion(scene->findCamera(0)) != nullptr ||
                                       findValidMotion(scene->findCamera(CSplitScreen::SECOND_CAMERA)) != nullptr
                                 : findValidMotion(scene->findCamera(-1)) != nullptr;
    if (gShift == 0.0f || !canMove) {
        return;
    }
    sIsActive = true;
    if (!isSplit) {
        beginCamera(scene);
    }
    forEachModel(scene, shiftModel);
    effect_motion::shift();
}

void display_motion::beginCamera(CScn* scene) {
    if (!sIsActive) {
        return;
    }
    sDrawnCamera = scene->findCamera(-1);
    if (const CameraMotion* motion = findValidMotion(sDrawnCamera)) {
        shiftCamera(*motion);
    }
}

void display_motion::endCamera() {
    sDrawnCamera = nullptr;
    restoreCamera();
}

void display_motion::end(CScn* scene) {
    if (gPicture == Picture::Only) {
        return;
    }
    sIsActive = false;
    effect_motion::restore();
    endCamera();
    forEachModel(scene, [](CScnItemModelNw4r* model) {
        ModelMotion& motion = model->mMotion;
        if (motion.isShifted) {
            std::copy(motion.current.begin(), motion.current.end(), model->mScnMdl->GetWldMtxArray());
            motion.isShifted = false;
        }
    });
}

bool display_motion::isActive() { return sIsActive; }

static void swapCamera() {
    if (sSaved.camera != nullptr) {
        std::swap(sSaved.camera->mTransform.mLocalMat, sSaved.matrix);
        std::swap(sSaved.camera->mTransform.mLocalMatInv, sSaved.inverse);
    }
}

display_motion::CameraAtUpdate::CameraAtUpdate() { swapCamera(); }
display_motion::CameraAtUpdate::~CameraAtUpdate() { swapCamera(); }

bool display_motion::getScreenStep(ml::CVec3& step, const ml::CVec3& place, const ml::CVec3& previous) {
    CScnItemCamera* camera = sDrawnCamera;
    if (camera == nullptr) {
        return false;
    }
    ml::CVec3 before, after;
    if (!camera->projectToScreen(after, place + (place - previous) * gShift)) {
        return false;
    }
    const CameraAtUpdate atUpdate;
    const bool wasInView = camera->projectToScreen(before, place);
    step = after - before;
    return wasInView;
}
