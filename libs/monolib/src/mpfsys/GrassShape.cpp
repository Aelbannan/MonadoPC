// See GrassShape.hpp.
#include "monolib/mpfsys/GrassShape.hpp"

#include "monolib/math/Utility.hpp"
#include "monolib/mpfsys/GrassScale.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "../scn/CScnItemModel.hpp"
#include "../scn/CharacterShadows.hpp"
#include "../scn/SceneryShadows.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mpfsys {

namespace {

const f32 kPi = 3.14159265f;
const f32 kMaxTurn = 25.0f * kPi / 180.0f;
const f32 kGrowShare = 0.25f;     // of the range, at its end
const f32 kSizeSpread = 0.22f;    // of a clump, to both sides
const f32 kGustLight = 0.12f;
const f32 kGustSpeed = 0.2f;      // in the units of the game, about a meter each, for each update of 1/30 s
const f32 kGustX = 0.83f, kGustZ = 0.56f; // where the gusts go
const f32 kMaxLean = 0.85f;       // of the tips to the side, in heights of the clump
const f32 kMaxPush = 0.75f;       // the same, of what characters do
const f32 kPartWidth = 0.2f;      // from where a path parts to where the push to its side is full
const f32 kPartSpread = 0.35f;    // how far from the middle of the path that can be, so that few clumps stay between the sides
const f32 kDropShare = 0.6f;      // how much of the height that leaning takes they really lose, so that they do not look flat
const f32 kMaxAway = 0.3f;        // what is left of a push away from the camera or to it, which looks like falling over
const f32 kPushCore = 1.6f;       // the push is full in the inner 3/8 of the reach
const f32 kClumpReach = 0.6f;     // the clumps are wide, and make way before a character is at their middle
const f32 kRiseTime = 45.0f;      // until the grass stands again behind a character, in updates of 1/30 s
const f32 kStepLength = 0.6f;     // between the places that a path is kept as
const f32 kTurnShare = 1.0f;      // how fast the direction of a path follows, for each meter
const f32 kMinSpeed = 0.02f;      // for each update. Who moves less only breathes, and goes nowhere
const f32 kMaxSpeed = 3.0f;       // for each update. Who moves farther was put there, and leaves no path
// Of the plants in fixed places: how far gusts and characters push them compared to grass, and what they grow in
const f32 kPlantGust = 0.5f, kPlantPush = 0.16f;
// They are wide, and characters touch their leaves far from the middle: they react from farther away than grass does, and
// the push is full in the inner half of that
const f32 kPlantReach = 0.8f, kPlantPushCore = 2.0f;
// The maps scatter flowers and stalks between the grass, but far fewer: 4 or 5 where the grass has 10 to 13
const u8 kMaxFlowerDensity = 7;
const f32 kFlowerPush = 0.22f;
const f32 kPlantGrowShare = 0.15f;
const f32 kMaxWalkerDistance = 40.0f; // from the camera, on the Wii's grass_distance

f32 smooth(f32 x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// Different bits for every place
u32 getHash(const ml::CVec3& pos) {
    u32 x, z;
    std::memcpy(&x, &pos.x, sizeof(x));
    std::memcpy(&z, &pos.z, sizeof(z));
    u32 hash = x * 0x9E3779B1u ^ z * 0x85EBCA77u;
    hash = (hash ^ hash >> 15) * 0x2C1B3C6Du;
    return hash ^ hash >> 13;
}

// From -1 to 1
f32 toSpread(u32 bits) { return (bits & 0xFF) / 127.5f - 1.0f; }

// Those with a round shadow are the characters
bool isWalker(const CScnItemModel* model) {
    return model->mPolyShadow != nullptr && isInScene(model) && !isCarried(model);
}

// Of a model that is put together from two, only the inner one moves
const ml::CAttrTransform& getTransform(const CScnItemModel* model) { return *const_cast<CScnItemModel*>(model)->getTransform(); }

// CScnItemModel::mPos is at the hips, and stays behind while the model is out of view
ml::CVec3 getFeet(const CScnItemModel* model) {
    const ml::CVec3& root = getTransform(model).mPrevPos;
    if (model->mFlags.test(SCN_MODEL_CULLED)) {
        return root;
    }
    const f32 x = model->mPos.x - root.x, z = model->mPos.z - root.z, radius = model->mBound.mRadius;
    // An animation can take the model far away from its root, as in cutscenes
    const bool isAtRoot = x * x + z * z < 4.0f * radius * radius;
    return ml::CVec3(model->mPos.x, isAtRoot ? root.y : model->mPos.y - 1.5f * radius, model->mPos.z);
}

// Where a character has been, the oldest place first
struct Path {
    struct Step {
        ml::CVec3 pos;
        f32 time;
        f32 aheadX, aheadZ;
    };
    const CScnItemModel* model; // only to compare
    ml::CVec3 last;
    f32 lastTime;
    f32 aheadX, aheadZ; // where it goes, or went last
    std::vector<Step> steps;
};

// For all views, on the clock of the gusts
std::vector<Path> sPaths;
f32 sPathTime = -1.0f;
const MpfDrawState* sPathState = nullptr; // whose clock it is: each map has its own

const Path* findPath(const CScnItemModel* model) {
    const auto it = std::find_if(sPaths.begin(), sPaths.end(), [&](const Path& path) { return path.model == model; });
    return it != sPaths.end() ? &*it : nullptr;
}

f32 getDistanceSq(const ml::CVec3& a, const ml::CVec3& b) {
    const f32 x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z;
}

// Ahead is where the model looks.
void face(Path& path) {
    const ml::CMat34& matrix = getTransform(path.model).mLocalMat;
    const f32 x = matrix.m[0][2], z = matrix.m[2][2], length = std::sqrt(x * x + z * z);
    if (length > 1e-3f) {
        path.aheadX = x / length;
        path.aheadZ = z / length;
    }
}

// Once for each update, also when several views or pictures show it.
void updatePaths(CScnItemList* list) {
    const f32 now = sMpfsysDrawState->mGustTime;
    const bool isSameClock = sMpfsysDrawState == sPathState;
    if (isSameClock && now == sPathTime) {
        return;
    }
    const f32 passed = now - sPathTime;
    sPathTime = now;
    sPathState = sMpfsysDrawState;
    // The setting can have been off for a while
    if (!isSameClock || passed < 0.0f || passed > kRiseTime) {
        sPaths.clear();
    }
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        const CScnItemModel* model = static_cast<const CScnItemModel*>(*it);
        if (!isWalker(model)) {
            continue;
        }
        const ml::CVec3 feet = getFeet(model);
        Path* path = const_cast<Path*>(findPath(model));
        if (path == nullptr) {
            path = &sPaths.emplace_back(Path{model, feet, now, 0.0f, 1.0f, {}});
            face(*path);
        }
        const f32 maxMove = kMaxSpeed * std::max(passed, 1.0f);
        if (getDistanceSq(path->last, feet) > maxMove * maxMove) {
            path->steps.clear();
            face(*path);
        } else if (getDistanceSq(path->last, feet) > kMinSpeed * kMinSpeed * passed * passed) {
            // Slowly, so that the grass does not jump when the character turns
            const f32 x = path->aheadX + kTurnShare * (feet.x - path->last.x), z = path->aheadZ + kTurnShare * (feet.z - path->last.z);
            const f32 length = std::sqrt(x * x + z * z);
            if (length > 1e-3f) {
                path->aheadX = x / length;
                path->aheadZ = z / length;
            }
        }
        path->last = feet;
        path->lastTime = now;
        std::vector<Path::Step>& steps = path->steps;
        if (steps.empty() || getDistanceSq(steps.back().pos, feet) >= kStepLength * kStepLength) {
            steps.push_back({feet, now, path->aheadX, path->aheadZ});
        }
        // The first one that is too old still ends a piece
        while (steps.size() > 1 && now - steps[1].time >= kRiseTime) {
            steps.erase(steps.begin());
        }
    }
    sPaths.erase(std::remove_if(sPaths.begin(), sPaths.end(), [&](const Path& path) { return path.lastTime != now; }),
                 sPaths.end());
}

} // namespace

f32 getLevelView() { return 1.0f - smooth((ml::math::abs(sMpfViewAxis.y) - 0.2f) / 0.5f); }

GrassShape::GrassShape() {
    const f32 max = kMaxTurn * getLevelView();
    for (u32 i = 0; i < mTurns.size(); i++) {
        const f32 angle = max * (2.0f * i / (mTurns.size() - 1) - 1.0f);
        mTurns[i] = {std::sin(angle), std::cos(angle)};
    }
    findPaths();
}

void GrassShape::findPaths() {
    const f32 maxDistance = kMaxWalkerDistance * sGrassScale.distance;
    CScnItemList* list = sMpfsysDrawState->mScene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    updatePaths(list);
    u32 walker = 0;
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        // Also those out of view, as the grass around them can be in it
        const CScnItemModel* model = static_cast<const CScnItemModel*>(*it);
        const f32 share = 1.0f - std::clamp(model->mTransparency, 0.0f, 1.0f);
        if (!isWalker(model) || share == 0.0f) {
            continue;
        }
        const ml::CVec3 feet = getFeet(model);
        const f32 x = feet.x - sMpfViewPos.x, z = feet.z - sMpfViewPos.z;
        if (x * x + z * z >= maxDistance * maxDistance) {
            continue;
        }
        PathPiece piece = {feet, feet, 0.0f, 1.0f, 0.0f, 1.0f, share, share,
                           kClumpReach + std::clamp(1.2f * model->mBound.mRadius, 0.6f, 4.0f), walker++};
        const Path* path = findPath(model);
        if (path != nullptr) {
            piece.fromAheadX = piece.toAheadX = path->aheadX;
            piece.fromAheadZ = piece.toAheadZ = path->aheadZ;
        }
        // The place itself has the full push on all sides. The path alone does not: behind who stands still it fades out
        mPaths.push_back(piece);
        if (path != nullptr) {
            const auto getShare = [&](f32 time) { return share * (1.0f - smooth((sPathTime - time) / kRiseTime)); };
            for (size_t i = 0; i < path->steps.size(); i++) {
                const Path::Step& step = path->steps[i];
                piece.from = step.pos;
                piece.fromShare = getShare(step.time);
                const bool isLast = i + 1 == path->steps.size();
                piece.to = isLast ? feet : path->steps[i + 1].pos;
                piece.fromAheadX = step.aheadX;
                piece.fromAheadZ = step.aheadZ;
                piece.toAheadX = isLast ? path->aheadX : path->steps[i + 1].aheadX;
                piece.toAheadZ = isLast ? path->aheadZ : path->steps[i + 1].aheadZ;
                piece.toShare = isLast ? share : getShare(path->steps[i + 1].time);
                mPaths.push_back(piece);
            }
        }
    }
}

void GrassShape::setSlot(const MPFDrawItem& item, const MPFDrawSlot& slot) {
    mHeight = item.height;
    // Some have different heights already
    mSizeSpread = item.heightSpread != 0.0f ? 0.5f * kSizeSpread : kSizeSpread;
    mPushShare = item.density <= kMaxFlowerDensity ? kFlowerPush : 1.0f;
    mRange = slot.range;
    mGrowStart = (1.0f - kGrowShare) * mRange;
    mCanLean = (item.flags & MPFDrawItem::FLAG_SWAYS) && !(item.flags & MPFDrawItem::FLAG_FLIP) && mHeight > 0.0f;
    mNearPaths.clear();
    if (!mCanLean) {
        return;
    }
    const f32 square = slot.flags & MPFDrawSlot::FLAG_RADIUS_40 ? 40.0f
                       : slot.flags & MPFDrawSlot::FLAG_RADIUS_20 ? 20.0f : 10.0f;
    for (const PathPiece& piece : mPaths) {
        // The clumps are up to a square away from the place of the slot in x and z
        const f32 far = 1.5f * square + piece.reach;
        if (std::min(piece.from.x, piece.to.x) < slot.pos.x + far && std::max(piece.from.x, piece.to.x) > slot.pos.x - far &&
            std::min(piece.from.z, piece.to.z) < slot.pos.z + far && std::max(piece.from.z, piece.to.z) > slot.pos.z - far) {
            mNearPaths.push_back(piece);
        }
    }
}

f32 GrassShape::getGrowth(f32 distSq) const {
    if (distSq <= mGrowStart * mGrowStart) {
        return 1.0f;
    }
    return smooth((mRange - std::sqrt(distSq)) / (mRange - mGrowStart));
}

// Fronts that follow each other, crooked and stronger in some places than in others.
f32 GrassShape::getGust(const ml::CVec3& pos) const {
    const f32 along = pos.x * kGustX + pos.z * kGustZ - sMpfsysDrawState->mGustTime * kGustSpeed;
    const f32 across = pos.z * kGustX - pos.x * kGustZ;
    const f32 front = 0.5f + 0.5f * std::sin(along * 0.27f + 1.3f * std::sin(across * 0.09f) + 0.7f * std::sin(across * 0.23f));
    const f32 place = 0.65f + 0.35f * std::sin(along * 0.061f + across * 0.11f);
    return front * front * place;
}

f32 GrassShape::shape(const ml::CVec3& pos, f32 growth, ml::CVec3 (&corners)[4]) const {
    const u32 hash = getHash(pos);
    const f32 size = 1.0f + mSizeSpread * toSpread(hash >> 8);
    const f32 tall = size * growth * (1.0f + 0.5f * mSizeSpread * toSpread(hash >> 16));
    const Turn& turn = mTurns[hash >> 27];
    for (int i = 0; i < 2; i++) {
        ml::CVec3& root = corners[i];
        ml::CVec3& tip = corners[i + 2];
        const ml::CVec3 up((tip.x - root.x) * tall, (tip.y - root.y) * tall, (tip.z - root.z) * tall);
        root.set(root.x * size, root.y * size, root.z * size);
        tip.set(root.x + up.x, root.y + up.y, root.z + up.z);
    }
    for (ml::CVec3& corner : corners) {
        corner.set(turn.cos * corner.x + turn.sin * corner.z, corner.y, turn.cos * corner.z - turn.sin * corner.x);
    }
    const Lean lean = getLean(pos, mNearPaths, {1.0f, mPushShare, 0.0f, kPushCore});
    if (!lean.isNone()) {
        const f32 reach = mHeight * tall;
        for (int i = 0; i < 2; i++) {
            const ml::CVec3& root = corners[i];
            ml::CVec3& tip = corners[i + 2];
            tip.set(tip.x + lean.x * reach, root.y + (tip.y - root.y) * lean.drop, tip.z + lean.z * reach);
        }
    }
    return lean.light;
}

GrassShape::Push GrassShape::getPush(const ml::CVec3& pos, const std::vector<PathPiece>& paths, const Softness& softness) const {
    Push push;
    const f32 offset = getHash(pos) & 1 ? kPartSpread : -kPartSpread;
    for (size_t i = 0; i < paths.size();) {
        // As strong as the strongest piece of each character, so that a path has the same effect however many it has. The
        // direction is that of the strongest ones together: where a path turns, the grass must not jump to the other side
        const u32 walker = paths[i].walker;
        f32 best = 0.0f, sumX = 0.0f, sumZ = 0.0f, weights = 0.0f;
        for (; i < paths.size() && paths[i].walker == walker; i++) {
            const PathPiece& piece = paths[i];
            const f32 reach = piece.reach + softness.reach;
            // Most are far away
            if (std::min(piece.from.x, piece.to.x) - reach >= pos.x || std::max(piece.from.x, piece.to.x) + reach <= pos.x ||
                std::min(piece.from.z, piece.to.z) - reach >= pos.z || std::max(piece.from.z, piece.to.z) + reach <= pos.z) {
                continue;
            }
            const f32 alongX = piece.to.x - piece.from.x, alongZ = piece.to.z - piece.from.z;
            const f32 lengthSq = alongX * alongX + alongZ * alongZ;
            const f32 t = lengthSq < 1e-6f ? 1.0f : std::clamp(
                ((pos.x - piece.from.x) * alongX + (pos.z - piece.from.z) * alongZ) / lengthSq, 0.0f, 1.0f);
            const f32 awayX = pos.x - piece.from.x - t * alongX, awayZ = pos.z - piece.from.z - t * alongZ;
            const f32 distanceSq = awayX * awayX + awayZ * awayZ;
            // Not for who is in the air above it, or on a bridge
            const f32 rise = piece.from.y + t * (piece.to.y - piece.from.y) - pos.y;
            if (distanceSq >= reach * reach || rise > mHeight || rise < -1.5f) {
                continue;
            }
            const f32 strength = (piece.fromShare + t * (piece.toShare - piece.fromShare)) *
                                 smooth(softness.core * (1.0f - std::sqrt(distanceSq) / reach)) * (1.0f - std::max(rise, 0.0f) / mHeight);
            if (strength <= 0.0f) {
                continue;
            }
            // To the left or right of where the character goes
            const f32 aheadX = piece.fromAheadX + t * (piece.toAheadX - piece.fromAheadX);
            const f32 aheadZ = piece.fromAheadZ + t * (piece.toAheadZ - piece.fromAheadZ);
            const f32 side = awayX * aheadZ - awayZ * aheadX + offset;
            const f32 part = std::copysign(smooth(std::abs(side) / kPartWidth), side);
            const f32 weight = strength * strength * strength * strength;
            best = std::max(best, strength);
            sumX += weight * aheadZ * part;
            sumZ -= weight * aheadX * part;
            weights += weight;
        }
        if (weights > 0.0f) {
            push.x += sumX / weights * best * kMaxPush;
            push.z += sumZ / weights * best * kMaxPush;
        }
    }
    // The billboards are flat: on the screen, only a push to the left or right looks like bending
    const f32 viewSq = sMpfViewAxis.x * sMpfViewAxis.x + sMpfViewAxis.z * sMpfViewAxis.z;
    if (viewSq > 1e-6f) {
        const f32 away = (1.0f - kMaxAway) * getLevelView() * (push.x * sMpfViewAxis.x + push.z * sMpfViewAxis.z) / viewSq;
        push.x -= away * sMpfViewAxis.x;
        push.z -= away * sMpfViewAxis.z;
    }
    return push;
}

GrassShape::Lean GrassShape::getLean(const ml::CVec3& pos, const std::vector<PathPiece>& paths, const Softness& softness) const {
    const f32 strength = sMpfsysDrawState->mGustStrength;
    const bool isWindy = strength > 0.001f;
    if (!mCanLean || (!isWindy && paths.empty())) {
        return {};
    }
    const f32 gust = isWindy ? getGust(pos) : 0.0f;
    const Push push = paths.empty() ? Push{} : getPush(pos, paths, softness);
    const f32 x = kGustX * gust * strength * softness.gust + push.x * softness.push;
    const f32 z = kGustZ * gust * strength * softness.gust + push.z * softness.push;
    const f32 length = std::sqrt(x * x + z * z);
    const f32 limit = length > kMaxLean ? kMaxLean / length : 1.0f;
    const f32 kept = length * limit;
    return {x * limit, z * limit, 1.0f - kDropShare * (1.0f - std::sqrt(1.0f - kept * kept)),
            1.0f + kGustLight * std::min(2.0f * strength, 1.0f) * (gust - 0.3f)};
}

void GrassShape::setPlants(f32 height, bool canLean, f32 range) {
    mHeight = height;
    mCanLean = canLean && height > 0.0f;
    mRange = range;
    mGrowStart = std::max(range - std::max(kPlantGrowShare * range, 3.0f), 0.0f);
}

GrassShape::Lean GrassShape::getPlantLean(const ml::CVec3& pos) const {
    return getLean(pos, mPaths, {kPlantGust, kPlantPush, kPlantReach, kPlantPushCore});
}

f32 GrassShape::getPlantGrowth(const ml::CVec3& pos) const {
    if (mRange <= 0.0f) {
        return 1.0f;
    }
    ml::CVec3 diff;
    nw4r::math::VEC3Sub(diff, pos, sMpfViewPos);
    return getGrowth(ml::CVec3::dot(diff, diff));
}

void GrassShape::shapeTip(const Lean& lean, f32 growth, const nw4r::math::VEC3& root, nw4r::math::VEC3& tip) const {
    const f32 reach = mHeight * growth;
    tip.x = root.x + (tip.x - root.x) * growth + lean.x * reach;
    tip.y = root.y + (tip.y - root.y) * growth * lean.drop;
    tip.z = root.z + (tip.z - root.z) * growth + lean.z * reach;
}

} // namespace mpfsys
