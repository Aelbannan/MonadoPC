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
const f32 kGustDirLen = 1.0012492197f; // hypot(kGustX, kGustZ)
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

inline f32 smooth(f32 x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// Inline single-precision minimax sin approximation (< 7e-7 max error for |x| <= 10, < 6e-5 up to |x| = 1e3).
// Avoids 4 CRT DLL calls per grass clump; falls back to std::sin for |x| > 1e6.
inline f32 fastSin(f32 x) {
    if (std::fabs(x) > 1e6f) {
        return std::sin(x);
    }
    constexpr f32 kInvTwoPi = 0.15915494309189533577f;
    constexpr f32 kTwoPi = 6.28318530717958647692f;
    constexpr f32 kHalfPi = 1.57079632679489661923f;
    const f32 k = static_cast<f32>(static_cast<s32>(x * kInvTwoPi + (x >= 0.0f ? 0.5f : -0.5f)));
    x -= k * kTwoPi;
    if (x > kHalfPi) {
        x = kPi - x;
    } else if (x < -kHalfPi) {
        x = -kPi - x;
    }
    const f32 x2 = x * x;
    return x * (1.0f + x2 * (-0.166666597f + x2 * (0.008332978f + x2 * (-0.000198074f + x2 * 0.0000026019f))));
}

// Different bits for every place
inline u32 getHash(const ml::CVec3& pos) {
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
    mLevelView = getLevelView();
    mGustStrength = sMpfsysDrawState->mGustStrength;
    mIsWindy = mGustStrength > 0.001f;
    mGustTimeOffset = sMpfsysDrawState->mGustTime * kGustSpeed;
    mGustLightScale = kGustLight * std::min(2.0f * mGustStrength, 1.0f);
    const f32 viewSq = sMpfViewAxis.x * sMpfViewAxis.x + sMpfViewAxis.z * sMpfViewAxis.z;
    mViewAwayScale = viewSq > 1e-6f ? (1.0f - kMaxAway) * mLevelView / viewSq : 0.0f;

    const f32 max = kMaxTurn * mLevelView;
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
    mPathsMinX = 1e30f;
    mPathsMaxX = -1e30f;
    mPathsMinZ = 1e30f;
    mPathsMaxZ = -1e30f;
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
        const f32 reach = kClumpReach + std::clamp(1.2f * model->mBound.mRadius, 0.6f, 4.0f);
        const u32 groupBegin = static_cast<u32>(mPaths.size());
        f32 wMinX = feet.x - reach, wMaxX = feet.x + reach;
        f32 wMinZ = feet.z - reach, wMaxZ = feet.z + reach;
        PathPiece piece = {feet, feet, 0.0f, 1.0f, 0.0f, 1.0f, share, share, reach, walker++,
                           wMinX, wMaxX, wMinZ, wMaxZ};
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
                piece.minX = std::min(piece.from.x, piece.to.x) - reach;
                piece.maxX = std::max(piece.from.x, piece.to.x) + reach;
                piece.minZ = std::min(piece.from.z, piece.to.z) - reach;
                piece.maxZ = std::max(piece.from.z, piece.to.z) + reach;
                wMinX = std::min(wMinX, piece.minX);
                wMaxX = std::max(wMaxX, piece.maxX);
                wMinZ = std::min(wMinZ, piece.minZ);
                wMaxZ = std::max(wMaxZ, piece.maxZ);
                mPaths.push_back(piece);
            }
        }
        mWalkers.push_back({wMinX, wMaxX, wMinZ, wMaxZ, groupBegin, static_cast<u32>(mPaths.size())});
        mPathsMinX = std::min(mPathsMinX, wMinX);
        mPathsMaxX = std::max(mPathsMaxX, wMaxX);
        mPathsMinZ = std::min(mPathsMinZ, wMinZ);
        mPathsMaxZ = std::max(mPathsMaxZ, wMaxZ);
    }
}

f32 GrassShape::getGrowth(f32 distSq) const {
    if (distSq <= mGrowStartSq) {
        return 1.0f;
    }
    return smooth((mRange - std::sqrt(distSq)) * mInvGrowSpan);
}

// Fronts that follow each other, crooked and stronger in some places than in others.
f32 GrassShape::getGust(const ml::CVec3& pos) const {
    const f32 along = pos.x * kGustX + pos.z * kGustZ - mGustTimeOffset;
    const f32 across = pos.z * kGustX - pos.x * kGustZ;
    const f32 front = 0.5f + 0.5f * fastSin(along * 0.27f + 1.3f * fastSin(across * 0.09f) + 0.7f * fastSin(across * 0.23f));
    const f32 place = 0.65f + 0.35f * fastSin(along * 0.061f + across * 0.11f);
    return front * front * place;
}

void GrassShape::initSlotContext(const MPFDrawItem& item, const MPFDrawSlot& slot, SlotContext& ctx) const {
    ctx.height = item.height;
    ctx.sizeSpread = item.heightSpread != 0.0f ? 0.5f * kSizeSpread : kSizeSpread;
    ctx.pushShare = item.density <= kMaxFlowerDensity ? kFlowerPush : 1.0f;
    ctx.range = slot.range;
    ctx.growStart = (1.0f - kGrowShare) * ctx.range;
    ctx.growStartSq = ctx.growStart * ctx.growStart;
    ctx.invGrowSpan = ctx.range > ctx.growStart ? 1.0f / (ctx.range - ctx.growStart) : 0.0f;
    ctx.canLean = (item.flags & MPFDrawItem::FLAG_SWAYS) && !(item.flags & MPFDrawItem::FLAG_FLIP) && ctx.height > 0.0f;
    ctx.nearPaths.clear();
    ctx.nearWalkers.clear();
    if (!ctx.canLean || mWalkers.empty()) {
        return;
    }
    const f32 square = slot.flags & MPFDrawSlot::FLAG_RADIUS_40 ? 40.0f
                       : slot.flags & MPFDrawSlot::FLAG_RADIUS_20 ? 20.0f : 10.0f;
    const f32 slotPad = 1.5f * square;
    if (mPathsMinX >= slot.pos.x + slotPad || mPathsMaxX <= slot.pos.x - slotPad ||
        mPathsMinZ >= slot.pos.z + slotPad || mPathsMaxZ <= slot.pos.z - slotPad) {
        return;
    }
    for (const WalkerBounds& w : mWalkers) {
        if (w.minX >= slot.pos.x + slotPad || w.maxX <= slot.pos.x - slotPad ||
            w.minZ >= slot.pos.z + slotPad || w.maxZ <= slot.pos.z - slotPad) {
            continue;
        }
        const u32 groupBegin = static_cast<u32>(ctx.nearPaths.size());
        f32 nMinX = 1e30f, nMaxX = -1e30f, nMinZ = 1e30f, nMaxZ = -1e30f;
        for (u32 idx = w.begin; idx < w.end; idx++) {
            const PathPiece& piece = mPaths[idx];
            if (piece.minX < slot.pos.x + slotPad && piece.maxX > slot.pos.x - slotPad &&
                piece.minZ < slot.pos.z + slotPad && piece.maxZ > slot.pos.z - slotPad) {
                ctx.nearPaths.push_back(piece);
                nMinX = std::min(nMinX, piece.minX);
                nMaxX = std::max(nMaxX, piece.maxX);
                nMinZ = std::min(nMinZ, piece.minZ);
                nMaxZ = std::max(nMaxZ, piece.maxZ);
            }
        }
        if (ctx.nearPaths.size() > groupBegin) {
            ctx.nearWalkers.push_back({nMinX, nMaxX, nMinZ, nMaxZ, groupBegin, static_cast<u32>(ctx.nearPaths.size())});
        }
    }
}

f32 GrassShape::getGrowth(f32 distSq, const SlotContext& ctx) const {
    if (distSq <= ctx.growStartSq) {
        return 1.0f;
    }
    return smooth((ctx.range - std::sqrt(distSq)) * ctx.invGrowSpan);
}

f32 GrassShape::shapeToQuad(const ml::CVec3& pos, f32 growth, const SlotContext& ctx, const ml::CVec3& r0,
                            const ml::CVec3& r1, const ml::CVec3& t0, const ml::CVec3& t1, bool flipOrder,
                            ml::CVec3* outQuad) const {
    const u32 hash = getHash(pos);
    const f32 size = 1.0f + ctx.sizeSpread * toSpread(hash >> 8);
    const f32 tall = size * growth * (1.0f + 0.5f * ctx.sizeSpread * toSpread(hash >> 16));
    const Turn& turn = mTurns[hash >> 27];
    const f32 c = turn.cos, s = turn.sin;

    const f32 r0x = r0.x * size, r0y = r0.y * size, r0z = r0.z * size;
    const f32 r1x = r1.x * size, r1y = r1.y * size, r1z = r1.z * size;
    const f32 t0x = r0x + (t0.x - r0.x) * tall, t0y = r0y + (t0.y - r0.y) * tall, t0z = r0z + (t0.z - r0.z) * tall;
    const f32 t1x = r1x + (t1.x - r1.x) * tall, t1y = r1y + (t1.y - r1.y) * tall, t1z = r1z + (t1.z - r1.z) * tall;

    const f32 rotR0x = c * r0x + s * r0z, rotR0z = c * r0z - s * r0x;
    const f32 rotR1x = c * r1x + s * r1z, rotR1z = c * r1z - s * r1x;
    f32 rotT0x = c * t0x + s * t0z, rotT0y = t0y, rotT0z = c * t0z - s * t0x;
    f32 rotT1x = c * t1x + s * t1z, rotT1y = t1y, rotT1z = c * t1z - s * t1x;

    const Lean lean =
        getLean(pos, ctx.nearPaths, ctx.nearWalkers, {1.0f, ctx.pushShare, 0.0f, kPushCore}, ctx.canLean, ctx.height);
    if (!lean.isNone()) {
        const f32 reach = ctx.height * tall;
        const f32 lx = lean.x * reach, lz = lean.z * reach;
        rotT0x += lx;
        rotT0y = r0y + (rotT0y - r0y) * lean.drop;
        rotT0z += lz;
        rotT1x += lx;
        rotT1y = r1y + (rotT1y - r1y) * lean.drop;
        rotT1z += lz;
    }

    const f32 px = pos.x, py = pos.y, pz = pos.z;
    if (flipOrder) {
        outQuad[3].set(px + rotR0x, py + r0y, pz + rotR0z);
        outQuad[0].set(px + rotR1x, py + r1y, pz + rotR1z);
        outQuad[2].set(px + rotT0x, py + rotT0y, pz + rotT0z);
        outQuad[1].set(px + rotT1x, py + rotT1y, pz + rotT1z);
    } else {
        outQuad[0].set(px + rotR0x, py + r0y, pz + rotR0z);
        outQuad[3].set(px + rotR1x, py + r1y, pz + rotR1z);
        outQuad[1].set(px + rotT0x, py + rotT0y, pz + rotT0z);
        outQuad[2].set(px + rotT1x, py + rotT1y, pz + rotT1z);
    }
    return lean.light;
}

GrassShape::Push GrassShape::getPush(const ml::CVec3& pos, const std::vector<PathPiece>& paths,
                                     const std::vector<WalkerBounds>& walkers, const Softness& softness,
                                     f32 height) const {
    Push push;
    const f32 offset = getHash(pos) & 1 ? kPartSpread : -kPartSpread;
    const f32 extraReach = softness.reach;
    bool anyHit = false;
    for (const WalkerBounds& w : walkers) {
        if (w.minX - extraReach >= pos.x || w.maxX + extraReach <= pos.x ||
            w.minZ - extraReach >= pos.z || w.maxZ + extraReach <= pos.z) {
            continue;
        }
        // As strong as the strongest piece of each character, so that a path has the same effect however many it has. The
        // direction is that of the strongest ones together: where a path turns, the grass must not jump to the other side
        f32 best = 0.0f, sumX = 0.0f, sumZ = 0.0f, weights = 0.0f;
        for (u32 i = w.begin; i < w.end; i++) {
            const PathPiece& piece = paths[i];
            if (piece.minX - extraReach >= pos.x || piece.maxX + extraReach <= pos.x ||
                piece.minZ - extraReach >= pos.z || piece.maxZ + extraReach <= pos.z) {
                continue;
            }
            const f32 reach = piece.reach + extraReach;
            const f32 alongX = piece.to.x - piece.from.x, alongZ = piece.to.z - piece.from.z;
            const f32 lengthSq = alongX * alongX + alongZ * alongZ;
            const f32 t = lengthSq < 1e-6f ? 1.0f : std::clamp(
                ((pos.x - piece.from.x) * alongX + (pos.z - piece.from.z) * alongZ) / lengthSq, 0.0f, 1.0f);
            const f32 awayX = pos.x - piece.from.x - t * alongX, awayZ = pos.z - piece.from.z - t * alongZ;
            const f32 distanceSq = awayX * awayX + awayZ * awayZ;
            // Not for who is in the air above it, or on a bridge
            const f32 rise = piece.from.y + t * (piece.to.y - piece.from.y) - pos.y;
            if (distanceSq >= reach * reach || rise > height || rise < -1.5f) {
                continue;
            }
            const f32 strength = (piece.fromShare + t * (piece.toShare - piece.fromShare)) *
                                 smooth(softness.core * (1.0f - std::sqrt(distanceSq) / reach)) * (1.0f - std::max(rise, 0.0f) / height);
            if (strength <= 0.0f) {
                continue;
            }
            // To the left or right of where the character goes
            const f32 aheadX = piece.fromAheadX + t * (piece.toAheadX - piece.fromAheadX);
            const f32 aheadZ = piece.fromAheadZ + t * (piece.toAheadZ - piece.fromAheadZ);
            const f32 side = awayX * aheadZ - awayZ * aheadX + offset;
            const f32 part = std::copysign(smooth(std::abs(side) / kPartWidth), side);
            const f32 w2 = strength * strength;
            const f32 weight = w2 * w2;
            best = std::max(best, strength);
            sumX += weight * aheadZ * part;
            sumZ -= weight * aheadX * part;
            weights += weight;
        }
        if (weights > 0.0f) {
            const f32 factor = best * kMaxPush / weights;
            push.x += sumX * factor;
            push.z += sumZ * factor;
            anyHit = true;
        }
    }
    // The billboards are flat: on the screen, only a push to the left or right looks like bending
    if (anyHit && mViewAwayScale > 0.0f) {
        const f32 away = mViewAwayScale * (push.x * sMpfViewAxis.x + push.z * sMpfViewAxis.z);
        push.x -= away * sMpfViewAxis.x;
        push.z -= away * sMpfViewAxis.z;
    }
    return push;
}

GrassShape::Lean GrassShape::getLean(const ml::CVec3& pos, const std::vector<PathPiece>& paths,
                                     const std::vector<WalkerBounds>& walkers, const Softness& softness,
                                     bool canLean, f32 height) const {
    if (!canLean || (!mIsWindy && walkers.empty())) {
        return {};
    }
    const f32 gust = mIsWindy ? getGust(pos) : 0.0f;
    const f32 gustScale = gust * mGustStrength * softness.gust;
    const f32 light = 1.0f + mGustLightScale * (gust - 0.3f);
    if (walkers.empty()) {
        const f32 length = gustScale * kGustDirLen;
        const f32 limit = length > kMaxLean ? kMaxLean / length : 1.0f;
        const f32 kept = length * limit;
        const f32 scale = gustScale * limit;
        return {kGustX * scale, kGustZ * scale, 1.0f - kDropShare * (1.0f - std::sqrt(1.0f - kept * kept)), light};
    }
    const Push push = getPush(pos, paths, walkers, softness, height);
    const f32 x = kGustX * gustScale + push.x * softness.push;
    const f32 z = kGustZ * gustScale + push.z * softness.push;
    const f32 length = std::sqrt(x * x + z * z);
    const f32 limit = length > kMaxLean ? kMaxLean / length : 1.0f;
    const f32 kept = length * limit;
    return {x * limit, z * limit, 1.0f - kDropShare * (1.0f - std::sqrt(1.0f - kept * kept)), light};
}

void GrassShape::setPlants(f32 height, bool canLean, f32 range) {
    mHeight = height;
    mCanLean = canLean && height > 0.0f;
    mRange = range;
    mGrowStart = std::max(range - std::max(kPlantGrowShare * range, 3.0f), 0.0f);
    mGrowStartSq = mGrowStart * mGrowStart;
    mInvGrowSpan = mRange > mGrowStart ? 1.0f / (mRange - mGrowStart) : 0.0f;
}

GrassShape::Lean GrassShape::getPlantLean(const ml::CVec3& pos) const {
    if (!mCanLean) {
        return {};
    }
    const bool nearAny = !mWalkers.empty() &&
                         pos.x > mPathsMinX - kPlantReach && pos.x < mPathsMaxX + kPlantReach &&
                         pos.z > mPathsMinZ - kPlantReach && pos.z < mPathsMaxZ + kPlantReach;
    if (!nearAny) {
        if (!mIsWindy) {
            return {};
        }
        const f32 gust = getGust(pos);
        const f32 gustScale = gust * mGustStrength * kPlantGust;
        const f32 length = gustScale * kGustDirLen;
        const f32 limit = length > kMaxLean ? kMaxLean / length : 1.0f;
        const f32 kept = length * limit;
        const f32 scale = gustScale * limit;
        return {kGustX * scale, kGustZ * scale, 1.0f - kDropShare * (1.0f - std::sqrt(1.0f - kept * kept)),
                1.0f + mGustLightScale * (gust - 0.3f)};
    }
    return getLean(pos, mPaths, mWalkers, {kPlantGust, kPlantPush, kPlantReach, kPlantPushCore}, mCanLean, mHeight);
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
