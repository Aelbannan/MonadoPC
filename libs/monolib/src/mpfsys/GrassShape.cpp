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
// Of the plants in fixed places: how far they lean compared to grass, and what they grow in
const f32 kPlantShare = 0.5f;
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

} // namespace

f32 getLevelView() { return 1.0f - smooth((ml::math::abs(sMpfViewAxis.y) - 0.2f) / 0.5f); }

GrassShape::GrassShape() {
    const f32 max = kMaxTurn * getLevelView();
    for (u32 i = 0; i < mTurns.size(); i++) {
        const f32 angle = max * (2.0f * i / (mTurns.size() - 1) - 1.0f);
        mTurns[i] = {std::sin(angle), std::cos(angle)};
    }
    findWalkers();
}

void GrassShape::findWalkers() {
    const f32 maxDistance = kMaxWalkerDistance * sGrassScale.distance;
    CScnItemList* list = sMpfsysDrawState->mScene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        const CScnItemModel* model = static_cast<const CScnItemModel*>(*it);
        // Those with a round shadow are the characters. Also those out of view, as the grass around them can be in it
        const f32 share = 1.0f - std::clamp(model->mTransparency, 0.0f, 1.0f);
        if (model->mPolyShadow == nullptr || !isInScene(model) || isCarried(model) || share == 0.0f) {
            continue;
        }
        const f32 x = model->mPos.x - sMpfViewPos.x, z = model->mPos.z - sMpfViewPos.z;
        if (x * x + z * z < maxDistance * maxDistance) {
            mWalkers.push_back({model->mPos, std::clamp(0.7f * model->mBound.mRadius, 0.6f, 4.0f), share});
        }
    }
}

void GrassShape::setSlot(const MPFDrawItem& item, const MPFDrawSlot& slot) {
    mHeight = item.height;
    // Some have different heights already
    mSizeSpread = item.heightSpread != 0.0f ? 0.5f * kSizeSpread : kSizeSpread;
    mRange = slot.range;
    mGrowStart = (1.0f - kGrowShare) * mRange;
    mCanLean = (item.flags & MPFDrawItem::FLAG_SWAYS) && !(item.flags & MPFDrawItem::FLAG_FLIP) && mHeight > 0.0f;
    mNearWalkers.clear();
    if (!mCanLean) {
        return;
    }
    const f32 square = slot.flags & MPFDrawSlot::FLAG_RADIUS_40 ? 40.0f
                       : slot.flags & MPFDrawSlot::FLAG_RADIUS_20 ? 20.0f : 10.0f;
    for (const Walker& walker : mWalkers) {
        // The clumps are up to a square away from the place of the slot in x and z
        const f32 far = 1.5f * square + walker.reach;
        if (std::abs(walker.feet.x - slot.pos.x) < far && std::abs(walker.feet.z - slot.pos.z) < far) {
            mNearWalkers.push_back(walker);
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
    const Lean lean = getLean(pos, mNearWalkers, 1.0f);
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

// `share` is less for stiffer plants.
GrassShape::Lean GrassShape::getLean(const ml::CVec3& pos, const std::vector<Walker>& walkers, f32 share) const {
    const f32 strength = sMpfsysDrawState->mGustStrength;
    const bool isWindy = strength > 0.001f;
    if (!mCanLean || (!isWindy && walkers.empty())) {
        return {};
    }
    const f32 gust = isWindy ? getGust(pos) : 0.0f;
    f32 x = kGustX * gust * strength, z = kGustZ * gust * strength;
    for (const Walker& walker : walkers) {
        const f32 awayX = pos.x - walker.feet.x, awayZ = pos.z - walker.feet.z;
        const f32 distanceSq = awayX * awayX + awayZ * awayZ;
        // Not for who is in the air above it, or on a bridge
        const f32 rise = walker.feet.y - pos.y;
        if (distanceSq >= walker.reach * walker.reach || distanceSq < 1e-6f || rise > mHeight || rise < -1.5f) {
            continue;
        }
        const f32 distance = std::sqrt(distanceSq);
        const f32 push = walker.share * kMaxLean * smooth(1.0f - distance / walker.reach) * (1.0f - std::max(rise, 0.0f) / mHeight);
        x += awayX / distance * push;
        z += awayZ / distance * push;
    }
    const f32 length = std::sqrt(x * x + z * z);
    const f32 limit = share * (length > kMaxLean ? kMaxLean / length : 1.0f);
    const f32 kept = length * limit;
    // The blades keep their length
    return {x * limit, z * limit, std::sqrt(1.0f - kept * kept),
            1.0f + kGustLight * std::min(2.0f * strength, 1.0f) * (gust - 0.3f)};
}

void GrassShape::setPlants(f32 height, bool canLean, f32 range) {
    mHeight = height;
    mCanLean = canLean && height > 0.0f;
    mRange = range;
    mGrowStart = std::max(range - std::max(kPlantGrowShare * range, 3.0f), 0.0f);
}

GrassShape::Lean GrassShape::getPlantLean(const ml::CVec3& pos) const { return getLean(pos, mWalkers, kPlantShare); }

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
