// Scatter billboards (grass and the like) of an MPF map resource: places them on the ground
// around the viewpoint, a few grid squares a frame, and writes them out as display lists.

#include "monolib/mpfsys/MPFDrawDisplayList.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"
#include "monolib/mpfsys/GrassScale.hpp"
#include "monolib/mpfsys/GrassShape.hpp"
#include "monolib/mpfsys/RootShade.hpp"
#include "monolib/coli/ColiQueryState.hpp"  // the passes and corner tables borrow its work area
#include "monolib/math/Utility.hpp"

#include <nw4r/math/math_types.h>
#include <nw4r/math/math_arithmetic.h>
#include <nw4r/ut/ut_Color.h>
#include <revolution/GX.h>
#include <revolution/os/OSCache.h>
#include <revolution/os/OSFastCast.h>

#include <stdlib.h>
#include <string.h>
#include <vector>
#include "monolib/util/FastCastGQR5.hpp"
#include "monado/config.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace mpfsys {

namespace {

constexpr u32 kMaxQuadsPerSlice = 8192; // 32768 vertices, 49152 tri indices (fits u16 GX_QUADS & Aurora u16 numIndices)
constexpr u32 kMaxScatterWorkers = 4;

struct ScatterSlice {
    u16 item = 0;
    std::vector<ml::CVec3> positions;
    std::vector<MPFDrawCol> colors;
    std::vector<u8> dl;
    u32 dlSize = 0;
    u32 builtQuads = 0;
    u32 builtTexKey = 0;
    u32 savedPadOffset = 0;
    u32 savedPadLen = 0;
    u8 savedPad[32] = {};
};

struct ScatterChunk {
    std::vector<ScatterSlice> opaque;
    u32 opaqueCount = 0;
    std::vector<ScatterSlice> translucent;
    u32 translucentCount = 0;
};

struct ScatterFrame {
    ScatterChunk chunks[kMaxScatterWorkers];
    u32 chunkCount = 0;
};

struct ScatterRing {
    const MPFDrawCfg* key = nullptr;
    u32 active = 0;
    u64 lastUsedEpoch = 0;
    ScatterFrame frames[4];
};

std::vector<std::unique_ptr<ScatterRing>> sScatterRings;
u64 sScatterEpoch = 1;

ScatterRing& getScatterRing(const MPFDrawCfg* cfg) {
    for (std::unique_ptr<ScatterRing>& ring : sScatterRings) {
        if (ring->key == cfg) {
            ring->lastUsedEpoch = sScatterEpoch;
            return *ring;
        }
    }
    // Reuse a detached ring once at least 4 frames have passed (guaranteed drained from Aurora's FIFO).
    for (std::unique_ptr<ScatterRing>& ring : sScatterRings) {
        if (ring->key == nullptr && sScatterEpoch - ring->lastUsedEpoch >= 4) {
            ring->key = cfg;
            ring->active = 0;
            ring->lastUsedEpoch = sScatterEpoch;
            return *ring;
        }
    }
    // Bounded LRU eviction: only evict a single ring idle for at least 4 frames (never an in-flight ring).
    if (sScatterRings.size() >= 16) {
        ScatterRing* oldest = nullptr;
        for (std::unique_ptr<ScatterRing>& ring : sScatterRings) {
            if (sScatterEpoch - ring->lastUsedEpoch >= 4 &&
                (oldest == nullptr || ring->lastUsedEpoch < oldest->lastUsedEpoch)) {
                oldest = ring.get();
            }
        }
        if (oldest != nullptr) {
            oldest->key = cfg;
            oldest->active = 0;
            oldest->lastUsedEpoch = sScatterEpoch;
            return *oldest;
        }
    }
    auto ring = std::make_unique<ScatterRing>();
    ring->key = cfg;
    ring->lastUsedEpoch = sScatterEpoch;
    ScatterRing& ref = *ring;
    sScatterRings.push_back(std::move(ring));
    return ref;
}

ScatterSlice& nextSlice(std::vector<ScatterSlice>& slices, u32& count, u16 item) {
    if (count >= slices.size()) {
        slices.emplace_back();
    }
    ScatterSlice& slice = slices[count++];
    slice.item = item;
    slice.positions.clear();
    slice.colors.clear();
    slice.dlSize = 0;
    return slice;
}

void buildScatterDL(ScatterSlice& slice, const u8 (&texCoord)[4]) {
    const u32 quadCount = static_cast<u32>(slice.colors.size());
    if (quadCount == 0) {
        slice.dlSize = 0;
        return;
    }
    const u32 vtxCount = quadCount * 4;
    const u32 rawSize = 3 + vtxCount * 5;
    const u32 alignedSize = (rawSize + 31u) & ~31u;
    const u32 texKey = static_cast<u32>(texCoord[0]) | (static_cast<u32>(texCoord[1]) << 8) |
                       (static_cast<u32>(texCoord[2]) << 16) | (static_cast<u32>(texCoord[3]) << 24);
    if (slice.builtTexKey != texKey) {
        slice.builtQuads = 0;
        slice.savedPadLen = 0;
        slice.builtTexKey = texKey;
    } else if (slice.savedPadLen > 0) {
        std::memcpy(slice.dl.data() + slice.savedPadOffset, slice.savedPad, slice.savedPadLen);
        slice.savedPadLen = 0;
    }
    if (slice.dl.size() < alignedSize) {
        slice.dl.resize(alignedSize);
    }
    u8* base = slice.dl.data();
    base[0] = 0x81; // GX_QUADS | GX_VTXFMT1
    base[1] = static_cast<u8>(vtxCount >> 8);
    base[2] = static_cast<u8>(vtxCount & 0xFF);
    if (quadCount > slice.builtQuads) {
        u8* dst = base + 3 + slice.builtQuads * 20;
        const u8 tc0 = texCoord[0], tc1 = texCoord[1], tc2 = texCoord[2], tc3 = texCoord[3];
        for (u32 q = slice.builtQuads; q < quadCount; q++) {
            const u32 v = q * 4;
            const u8 qHi = static_cast<u8>(q >> 8);
            const u8 qLo = static_cast<u8>(q & 0xFF);

            const u32 v0 = v;
            dst[0] = static_cast<u8>(v0 >> 8);
            dst[1] = static_cast<u8>(v0 & 0xFF);
            dst[2] = qHi;
            dst[3] = qLo;
            dst[4] = tc0;

            const u32 v1 = v + 1;
            dst[5] = static_cast<u8>(v1 >> 8);
            dst[6] = static_cast<u8>(v1 & 0xFF);
            dst[7] = qHi;
            dst[8] = qLo;
            dst[9] = tc1;

            const u32 v2 = v + 2;
            dst[10] = static_cast<u8>(v2 >> 8);
            dst[11] = static_cast<u8>(v2 & 0xFF);
            dst[12] = qHi;
            dst[13] = qLo;
            dst[14] = tc2;

            const u32 v3 = v + 3;
            dst[15] = static_cast<u8>(v3 >> 8);
            dst[16] = static_cast<u8>(v3 & 0xFF);
            dst[17] = qHi;
            dst[18] = qLo;
            dst[19] = tc3;

            dst += 20;
        }
        slice.builtQuads = quadCount;
    }
    if (alignedSize > rawSize) {
        slice.savedPadOffset = rawSize;
        slice.savedPadLen = alignedSize - rawSize;
        std::memcpy(slice.savedPad, base + rawSize, slice.savedPadLen);
        std::memset(base + rawSize, 0, slice.savedPadLen);
    }
    slice.dlSize = alignedSize;
}

void drawScatterFrame(const MPFDrawItem* items, const ScatterFrame& frame, bool translucent,
                      const RootShade& rootShade) {
    bool boundDesc = false;
    s32 lastItem = -1;
    for (u32 c = 0; c < frame.chunkCount; c++) {
        const ScatterChunk& chunk = frame.chunks[c];
        const auto& slices = translucent ? chunk.translucent : chunk.opaque;
        const u32 count = translucent ? chunk.translucentCount : chunk.opaqueCount;
        for (u32 i = 0; i < count; i++) {
            const ScatterSlice& slice = slices[i];
            if (slice.dlSize == 0) {
                continue;
            }
            if (!boundDesc) {
                GXSetVtxDesc(GX_VA_POS, GX_INDEX16);
                GXSetVtxDesc(GX_VA_CLR0, GX_INDEX16);
                MpfGfxMode = -1;
                boundDesc = true;
            }
            if (lastItem != static_cast<s32>(slice.item)) {
                const MPFDrawItem& item = items[slice.item];
                rootShade.setTexCoords(item.texCoord);
                MpfDrawState::bindTexture(item.texIndex, item.lodBias);
                MpfDrawState::setFogIndex(item.fogIndex);
                if (item.flags & MPFDrawItem::FLAG_AMBIENT) {
                    MpfDrawState::applyAmbient();
                } else {
                    MpfDrawState::resetAmbient();
                }
                lastItem = static_cast<s32>(slice.item);
            }
            ml::setVertexArray(GX_VA_POS, slice.positions.data(),
                               static_cast<u32>(slice.positions.size() * sizeof(ml::CVec3)), sizeof(Vec), true);
            ml::setVertexArray(GX_VA_CLR0, slice.colors.data(),
                               static_cast<u32>(slice.colors.size() * sizeof(MPFDrawCol)), sizeof(MPFDrawCol));
            GXCallDisplayList(slice.dl.data(), slice.dlSize);
        }
    }
}

struct ScatterItemCorners {
    ml::CVec3 corners[66]; // 2 roots + up to 32 tip pairs
    s32 variantCount = 8;
    s32 variantMask = 0;
    f32 fadeScale = 1.0f;
    f32 fadeEndSq = 0.0f;
    f32 fadeStartSq = 0.0f;
    f32 fadeStart = 0.0f;
    f32 nearRange = 0.0f;
    bool canBeOpaque = true;
};

struct ScatterJobContext {
    const MPFDrawItem* items = nullptr;
    const ScatterItemCorners* itemCorners = nullptr;
    const GrassShape* shape = nullptr;
    MPFDrawSlot* const* slots = nullptr;
    u32 chunkStarts[kMaxScatterWorkers + 1] = {};
    ScatterFrame* frame = nullptr;
    f32 viewPosX = 0.0f, viewPosY = 0.0f, viewPosZ = 0.0f;
    f32 viewAxisX = 0.0f, viewAxisY = 0.0f, viewAxisZ = 0.0f;
    f32 invAxisLenSq = 1.0f;
    f32 heightScale = 1.0f;
};

void processScatterChunk(const ScatterJobContext& job, u32 chunkIdx, GrassShape::SlotContext& slotCtx) {
    ScatterChunk& chunk = job.frame->chunks[chunkIdx];
    chunk.opaqueCount = 0;
    chunk.translucentCount = 0;

    const u32 slotBegin = job.chunkStarts[chunkIdx];
    const u32 slotEnd = job.chunkStarts[chunkIdx + 1];
    if (slotBegin >= slotEnd) {
        return;
    }

    const MPFDrawItem* items = job.items;
    const GrassShape* shape = job.shape;
    const f32 viewPosX = job.viewPosX, viewPosY = job.viewPosY, viewPosZ = job.viewPosZ;
    const f32 viewAxisX = job.viewAxisX, viewAxisY = job.viewAxisY, viewAxisZ = job.viewAxisZ;
    const f32 invAxisLenSq = job.invAxisLenSq;
    const f32 heightScale = job.heightScale;

    s32 currentItem = -1;
    ScatterSlice* opaque = nullptr;
    ScatterSlice* translucent = nullptr;

    for (u32 sIdx = slotBegin; sIdx < slotEnd; sIdx++) {
        MPFDrawSlot* slot = job.slots[sIdx];
        const u8 itemIndex = slot->item;
        const MPFDrawItem& item = items[itemIndex];
        const ScatterItemCorners& ic = job.itemCorners[itemIndex];

        if (currentItem != itemIndex) {
            if (opaque != nullptr) {
                buildScatterDL(*opaque, items[currentItem].texCoord);
                opaque = nullptr;
            }
            if (translucent != nullptr) {
                buildScatterDL(*translucent, items[currentItem].texCoord);
                translucent = nullptr;
            }
            currentItem = itemIndex;
        }

        const bool isFadeOut = (slot->flags & MPFDrawSlot::FLAG_FADE_OUT) != 0;
        const f32 rangeSq = slot->range * slot->range;
        const f32 nearRange = ic.nearRange;
        const f32 fadeScale = ic.fadeScale;
        const f32 fadeEndSq = ic.fadeEndSq;
        const f32 fadeStartSq = ic.fadeStartSq;
        const f32 fadeStart = ic.fadeStart;
        const bool canBeOpaque = ic.canBeOpaque;
        const s32 variantCount = ic.variantCount;
        const s32 variantMask = ic.variantMask;
        const ml::CVec3* corners = ic.corners;
        const s32 count = slot->count;
        MPFDrawSprite* sprite = &slot->sprites[0];

        if (shape != nullptr) {
            shape->initSlotContext(item, *slot, slotCtx);
        }
        bool allFadedIn = !isFadeOut;

        for (s32 i = 0; i < count; i++, sprite++) {
            const f32 dx = sprite->pos.x - viewPosX;
            const f32 dy = sprite->pos.y - viewPosY;
            const f32 dz = sprite->pos.z - viewPosZ;
            const f32 distSq = dx * dx + dy * dy + dz * dz;
            s32 alpha;
            bool isNear = false;
            if (isFadeOut) {
                if (sprite->fade == 0) {
                    continue;
                }
                f32 depth = viewAxisX * dx + viewAxisY * dy + viewAxisZ * dz;
                if (depth <= 0.0f) {
                    sprite->fade = 0;
                    continue;
                }
                depth *= invAxisLenSq;
                const f32 radius = depth * heightScale + nearRange;
                const f32 sx = dx - viewAxisX * depth;
                const f32 sy = dy - viewAxisY * depth;
                const f32 sz = dz - viewAxisZ * depth;
                if (sx * sx + sy * sy + sz * sz >= radius * radius) {
                    sprite->fade = 0;
                    continue;
                }
                sprite->fade--;
                alpha = sprite->fade * 17;
                slot->flags |= MPFDrawSlot::FLAG_FADING;
            } else {
                if (rangeSq > distSq) {
                    if (nearRange < distSq) {
                        f32 depth = viewAxisX * dx + viewAxisY * dy + viewAxisZ * dz;
                        if (depth <= 0.0f) {
                            sprite->fade = 15;
                            continue;
                        }
                        depth *= invAxisLenSq;
                        const f32 radius = depth * heightScale + nearRange;
                        const f32 sx = dx - viewAxisX * depth;
                        const f32 sy = dy - viewAxisY * depth;
                        const f32 sz = dz - viewAxisZ * depth;
                        if (sx * sx + sy * sy + sz * sz >= radius * radius) {
                            sprite->fade = 15;
                            continue;
                        }
                    }
                    if (sprite->fade < 15) {
                        sprite->fade++;
                        alpha = sprite->fade * 17;
                        if (sprite->fade < 15) {
                            allFadedIn = false;
                        }
                    } else {
                        alpha = 0xFF;
                    }
                    if (distSq < fadeEndSq) {
                        if (!(distSq > fadeStartSq)) {
                            continue;
                        }
                        alpha = static_cast<s32>(255.0f * (fadeScale * (nw4r::math::FSqrt(distSq) - fadeStart)));
                        isNear = true;
                    }
                } else {
                    allFadedIn = false;
                    if (sprite->fade == 0) {
                        continue;
                    }
                    f32 depth = viewAxisX * dx + viewAxisY * dy + viewAxisZ * dz;
                    if (depth <= 0.0f) {
                        sprite->fade = 0;
                        continue;
                    }
                    depth *= invAxisLenSq;
                    const f32 radius = depth * heightScale + nearRange;
                    const f32 sx = dx - viewAxisX * depth;
                    const f32 sy = dy - viewAxisY * depth;
                    const f32 sz = dz - viewAxisZ * depth;
                    if (sx * sx + sy * sy + sz * sz >= radius * radius) {
                        sprite->fade = 0;
                        continue;
                    }
                    sprite->fade--;
                    alpha = sprite->fade * 17;
                }
            }

            f32 growth = 1.0f;
            if (shape != nullptr && canBeOpaque) {
                growth = sprite->fade * (1.0f / 15.0f) * shape->getGrowth(distSq, slotCtx);
                if (growth < 0.02f) {
                    continue;
                }
                if (!isNear) {
                    alpha = 0xFF;
                }
            }

            const bool isOpaqueQuad = (alpha == 0xFF && canBeOpaque);
            ScatterSlice* slice;
            if (isOpaqueQuad) {
                if (opaque == nullptr) {
                    opaque = &nextSlice(chunk.opaque, chunk.opaqueCount, itemIndex);
                }
                slice = opaque;
            } else {
                if (translucent == nullptr) {
                    translucent = &nextSlice(chunk.translucent, chunk.translucentCount, itemIndex);
                }
                slice = translucent;
            }

            s32 red = sprite->color.r;
            s32 green = sprite->color.g;
            s32 blue = sprite->color.b;
            const s32 seed = blue + red + (green + i);
            const s32 variant = (variantMask & (seed % variantCount * 2)) + 2;
            const size_t posBase = slice->positions.size();
            if (posBase + 4 > slice->positions.capacity()) {
                slice->positions.reserve(std::max<size_t>(slice->positions.capacity() * 2, posBase + 1024));
                slice->colors.reserve(std::max<size_t>(slice->colors.capacity() * 2, (posBase >> 2) + 256));
            }
            slice->positions.resize(posBase + 4);
            ml::CVec3* outQuad = slice->positions.data() + posBase;
            if (shape != nullptr) {
                const f32 light = shape->shapeToQuad(sprite->pos, growth, slotCtx, corners[0], corners[1],
                                                     corners[variant], corners[variant + 1], (seed & 1) != 0, outQuad);
                red = std::min(static_cast<s32>(red * light), 0xFF);
                green = std::min(static_cast<s32>(green * light), 0xFF);
                blue = std::min(static_cast<s32>(blue * light), 0xFF);
            } else if (seed & 1) {
                nw4r::math::VEC3Add(outQuad[3], sprite->pos, corners[0]);
                nw4r::math::VEC3Add(outQuad[0], sprite->pos, corners[1]);
                nw4r::math::VEC3Add(outQuad[2], sprite->pos, corners[variant]);
                nw4r::math::VEC3Add(outQuad[1], sprite->pos, corners[variant + 1]);
            } else {
                nw4r::math::VEC3Add(outQuad[0], sprite->pos, corners[0]);
                nw4r::math::VEC3Add(outQuad[3], sprite->pos, corners[1]);
                nw4r::math::VEC3Add(outQuad[1], sprite->pos, corners[variant]);
                nw4r::math::VEC3Add(outQuad[2], sprite->pos, corners[variant + 1]);
            }
            nw4r::ut::Color color ALIGN(4) =
                (((alpha >> 2) << 8) | ((blue >> 2) << 14)) | (((red >> 2) << 26) | ((green >> 2) << 20));
            slice->colors.push_back({color.r, color.g, color.b});

            if (slice->colors.size() >= kMaxQuadsPerSlice) {
                buildScatterDL(*slice, items[currentItem].texCoord);
                if (isOpaqueQuad) {
                    opaque = nullptr;
                } else {
                    translucent = nullptr;
                }
            }
        }
        if (!isFadeOut) {
            if (allFadedIn) {
                slot->flags |= MPFDrawSlot::FLAG_ALL_FADED_IN;
            } else {
                slot->flags &= (u8)~MPFDrawSlot::FLAG_ALL_FADED_IN;
            }
        }
    }

    if (opaque != nullptr) {
        buildScatterDL(*opaque, items[currentItem].texCoord);
    }
    if (translucent != nullptr) {
        buildScatterDL(*translucent, items[currentItem].texCoord);
    }
}

class ScatterWorkerPool {
public:
    static ScatterWorkerPool& instance() {
        static ScatterWorkerPool pool;
        return pool;
    }

    u32 maxWorkers() const { return mNumWorkers; }

    void run(const ScatterJobContext& job, u32 numChunks) {
        if (numChunks <= 1 || mThreads.empty()) {
            processScatterChunk(job, 0, mMainScratch);
            return;
        }
        const u32 bgCount = numChunks - 1;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mJob = &job;
            mActiveBg = bgCount;
            mRemaining.store(bgCount, std::memory_order_release);
            mGen++;
        }
        mWorkCv.notify_all();
        processScatterChunk(job, 0, mMainScratch);
        if (mRemaining.load(std::memory_order_acquire) != 0) {
            std::unique_lock<std::mutex> lock(mMutex);
            mDoneCv.wait(lock, [&] { return mRemaining.load(std::memory_order_acquire) == 0; });
        }
    }

    ~ScatterWorkerPool() {
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mStop = true;
            mGen++;
        }
        mWorkCv.notify_all();
        for (std::thread& t : mThreads) {
            if (t.joinable()) {
                t.join();
            }
        }
    }

private:
    ScatterWorkerPool() {
        const unsigned hw = std::thread::hardware_concurrency();
        mNumWorkers = std::clamp<u32>(hw > 0 ? hw : 1u, 1u, kMaxScatterWorkers);
        const u32 bgThreads = mNumWorkers - 1;
        mThreads.reserve(bgThreads);
        for (u32 idx = 1; idx <= bgThreads; idx++) {
            mThreads.emplace_back([this, idx] { workerLoop(idx); });
        }
    }

    void workerLoop(u32 workerIdx) {
        GrassShape::SlotContext scratch;
        u64 seenGen = 0;
        while (true) {
            const ScatterJobContext* job = nullptr;
            bool runTask = false;
            {
                std::unique_lock<std::mutex> lock(mMutex);
                mWorkCv.wait(lock, [&] { return mGen != seenGen; });
                seenGen = mGen;
                if (mStop) {
                    return;
                }
                if (workerIdx <= mActiveBg) {
                    job = mJob;
                    runTask = true;
                }
            }
            if (runTask) {
                processScatterChunk(*job, workerIdx, scratch);
                if (mRemaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                    std::lock_guard<std::mutex> lock(mMutex);
                    mDoneCv.notify_one();
                }
            }
        }
    }

    u32 mNumWorkers = 1;
    std::vector<std::thread> mThreads;
    GrassShape::SlotContext mMainScratch;
    std::mutex mMutex;
    std::condition_variable mWorkCv;
    std::condition_variable mDoneCv;
    const ScatterJobContext* mJob = nullptr;
    u64 mGen = 0;
    u32 mActiveBg = 0;
    std::atomic<u32> mRemaining{0};
    bool mStop = false;
};

} // namespace

// Cleared bits for the squares that are placed already. A longer range has more of them than the work area holds.
static u32* getPlacedBits(s32 count) {
    static std::vector<u32> bits;
    const u32 words = (count >> 5) + 1;
    u32* placed = Coli_GetWorkArea();
    if (words * sizeof(u32) > sizeof(sColiWorkArea)) {
        if (bits.size() < words) {
            bits.resize(words);
        }
        placed = bits.data();
    }
    DCZeroRange(placed, words * sizeof(u32));
    return placed;
}

// Squares that are placed in one frame at most. More of them come into range at once when it is longer.
static inline s32 getSquaresPerFrame() {
    return 20 * sGrassScale.distance * sGrassScale.distance;
}

MPFDrawDisplayList* MPFDrawDisplayList::getInstance() {
    static MPFDrawDisplayList sInstance;
    return &sInstance;
}

// Ages the slots: blocks that went out of use are freed (and merged with a free block in
// front), once their billboards have faded out.
void MPFDrawDisplayList::updateSlotChain(u32 mask) {
    MPFDrawSlot* slot = MpfSlotChainHead;
    MPFDrawSlot* prev = nullptr;
    while (slot != nullptr) {
        u8 flags = slot->flags;
        if (flags & MPFDrawSlot::FLAG_STALE) {
            if (flags & MPFDrawSlot::FLAG_FADE_OUT) {
                if (!(flags & MPFDrawSlot::FLAG_FADING) || mInitialFade != 0) {
                    slot->flags = 0;
                    if (prev && !(prev->flags & MPFDrawSlot::FLAG_USED)) {
                        prev->next = slot->next;
                        prev->size += slot->size;
                        slot = prev;
                    }
                } else {
                    slot->flags = flags & (u8)~MPFDrawSlot::FLAG_FADING;
                }
            } else {
                if (flags & MPFDrawSlot::FLAG_USED) {
                    if (mask & (1 << slot->item)) {
                        slot->flags = flags & (u8)~(MPFDrawSlot::FLAG_FADE_OUT | MPFDrawSlot::FLAG_FADING);
                    } else {
                        slot->flags = (flags | MPFDrawSlot::FLAG_FADE_OUT) & (u8)~MPFDrawSlot::FLAG_ALL_FADED_IN;
                    }
                } else {
                    slot->flags = (flags | MPFDrawSlot::FLAG_FADE_OUT) & (u8)~MPFDrawSlot::FLAG_ALL_FADED_IN;
                }
            }
        } else {
            if (flags & MPFDrawSlot::FLAG_USED) {
                slot->flags = flags & (u8)~(MPFDrawSlot::FLAG_FADE_OUT | MPFDrawSlot::FLAG_FADING);
            }
            slot->flags |= MPFDrawSlot::FLAG_STALE;
        }
        prev = slot;
        slot = slot->next;
    }
}

// Chains the used, non-empty slots, sorted by item.
void MPFDrawDisplayList::collectActiveSlots() {
    MPFDrawSlot* heads[16];
    MPFDrawSlot* tails[16];
    MPFDrawSlot* slot = MpfSlotChainHead;
    memset(heads, 0, sizeof(heads));

    while (slot != nullptr) {
        if ((slot->flags & MPFDrawSlot::FLAG_USED) != 0 && slot->count != 0) {
            u32 item = slot->item;
            if (heads[item] == nullptr) {
                heads[item] = slot;
            } else {
                tails[item]->chainNext = slot;
            }
            tails[item] = slot;
        }
        slot = slot->next;
    }

    mSlotHead = nullptr;
    MPFDrawSlot* prev = nullptr;
    for (u32 i = 0; i < 16; i++) {
        if (heads[i] != nullptr) {
            if (mSlotHead == nullptr) {
                mSlotHead = heads[i];
            }
            if (prev != nullptr) {
                prev->chainNext = heads[i];
            }
            prev = tails[i];
            prev->chainNext = nullptr;
        }
    }
}

// Takes the first free block with room for count billboards; remembers the smallest free
// block when none is large enough.
MPFDrawSlot* MPFDrawDisplayList::allocateDrawSlot(u32 count, s32 item, s32 part, const s32 gridX,
                                                  const s32 gridZ, f32 x, f32 z) {
    u32 size;
    MPFDrawSlot* best;
    MPFDrawSlot* slot;
    u32 needed;

    mBestSlot = nullptr;
    needed = MPFDrawSlot::getSizeFor(count);
    while (mFirstFree != nullptr && (mFirstFree->flags & MPFDrawSlot::FLAG_USED)) {
        mFirstFree = mFirstFree->next;
    }
    slot = mFirstFree;
    while (slot != nullptr) {
        if ((slot->flags & MPFDrawSlot::FLAG_USED) == 0) {
            size = slot->size;
            if (size >= needed) {
                slot->count = 0;
                slot->item = item;
                slot->part = part;
                slot->gridX = gridX;
                slot->gridZ = gridZ;
                slot->pos.x = x;
                slot->pos.z = z;
                slot->pos.y = 1e+05f;
                slot->maxY = -1e+05f;
                // The free block can be larger than 16 bits count when the buffer is.
                u32 capacity = count + ((slot->size - needed) >> 4);
                slot->capacity = capacity < 0xFFFF ? capacity : 0xFFFF;
                return slot;
            }
            best = mBestSlot;
            if (best == nullptr) {
                mBestSlot = slot;
            } else if (best->size > size) {
                mBestSlot = slot;
            }
        }
        slot = slot->next;
    }
    return nullptr;
}

// Closes a filled slot: what its billboards left over becomes a free block of its own.
void MPFDrawDisplayList::closeSlot(MPFDrawSlot* slot) {
    u32 used = MPFDrawSlot::getSizeFor(slot->count);
    if (slot->size >= used + MPFDrawSlot::getSizeFor(16)) {
        MPFDrawSlot* rest = (MPFDrawSlot*)((u8*)slot + used);
        memset(rest, 0, offsetof(MPFDrawSlot, sprites));
        rest->size = slot->size - used;
        if (slot->next != nullptr) {
            rest->next = slot->next;
        } else {
            rest->next = nullptr;
        }
        slot->next = rest;
        slot->size = used;
    }
    slot->flags = MPFDrawSlot::FLAG_USED;
    if (MpfStateFlags & MPF_STATE_SQUARES_20) {
        slot->flags |= MPFDrawSlot::FLAG_RADIUS_20;
    } else if (MpfStateFlags & MPF_STATE_SQUARES_40) {
        slot->flags |= MPFDrawSlot::FLAG_RADIUS_40;
    }
}

inline void MPFDrawDisplayList::setSpriteColor(const MPFDrawCol* color) {
    mSprite->color.r = color->r;
    mSprite->color.g = color->g;
    mSprite->color.b = color->b;
}

inline void MPFDrawDisplayList::setSpriteColor(const ml::CVec3& color) {
    mSprite->color.r = (u8)color.x;
    mSprite->color.g = (u8)color.y;
    mSprite->color.b = (u8)color.z;
}

// Whether the current billboard stands on a ground triangle; sets its height and the ground
// colour under it.
bool MPFDrawDisplayList::standsOnFace(const MPFDrawFace* entry) {
    if (!(entry->itemMask & mItemMask)) {
        return false;
    }

    const MPFDrawVert* v0 = &mVerts[entry->vertex0];
    const MPFDrawVert* v1 = &mVerts[entry->vertex1];
    const MPFDrawVert* v2 = &mVerts[entry->vertex2];

    f32 x0 = v0->x - mSprite->pos.x;
    f32 z0 = v0->z - mSprite->pos.z;
    f32 x1 = v1->x - mSprite->pos.x;
    f32 z1 = v1->z - mSprite->pos.z;
    f32 x2 = v2->x - mSprite->pos.x;
    f32 z2 = v2->z - mSprite->pos.z;

    f32 cross0 = z0 * x1 - x0 * z1;
    f32 cross1 = z1 * x2 - x1 * z2;
    f32 cross2 = z2 * x0 - x2 * z0;

    if (cross0 * cross1 >= 0.0f && cross0 * cross2 >= 0.0f && cross2 * cross1 >= 0.0f) {
        MPFDrawPlane* plane = &mPlanes[entry->plane];
        f32 slopeX;
        f32 slopeZ;
        s16 fixedX = plane->slopeX;
        s16 fixedZ = plane->slopeZ;
        slopeX = GQR5_S16ToF32(&fixedX);
        slopeZ = GQR5_S16ToF32(&fixedZ);
        mSprite->pos.y = slopeZ * z0 + (slopeX * x0 + plane->height);

        const MPFDrawCol* col0 = &mCols[entry->color0];
        const MPFDrawCol* col1 = &mCols[entry->color1];
        const MPFDrawCol* col2 = &mCols[entry->color2];
        // Its elements are cast for VEC3Scale like in CVec3's own members: retail passes them
        // without the call that the conversion operator would add.
        ml::CVec3 crossColor[2];
        ml::CVec3 color0(col0->r, col0->g, col0->b);
        ml::CVec3 color1(col1->r, col1->g, col1->b);
        ml::CVec3 color2(col2->r, col2->g, col2->b);

        // The line through the billboard along z crosses two edges: take the colours there
        // and mix those. An end point straight below or above settles it at once.
        ml::CVec3 part;
        ml::CVec3 color;
        color = ml::CVec3::zero;
        f32 crossZ[2];
        s32 crossings = 0;

        if (x0 * x1 <= 0.0f) {
            if (x0 * x1 >= -0.001f) {
                f32 dist0 = ml::math::abs(z0);
                f32 dist1 = ml::math::abs(z1);
                f32 sum = dist0 + dist1;
                if (sum) {
                    f32 scale = 1.0f / sum;
                    nw4r::math::VEC3Scale(color, color0, 1.0f - dist0 * scale);
                    nw4r::math::VEC3Scale(part, color1, 1.0f - dist1 * scale);
                    nw4r::math::VEC3Add(color, color, part);
                    setSpriteColor(color);
                } else {
                    setSpriteColor(col0);
                }
                return true;
            }
            f32 dist0 = ml::math::abs(x0);
            f32 dist1 = ml::math::abs(x1);
            f32 scale = 1.0f / (dist0 + dist1);
            nw4r::math::VEC3Scale((nw4r::math::VEC3*)&crossColor[crossings], color0, 1.0f - dist0 * scale);
            nw4r::math::VEC3Scale(part, color1, 1.0f - dist1 * scale);
            nw4r::math::VEC3Add((nw4r::math::VEC3*)&crossColor[crossings], (const nw4r::math::VEC3*)&crossColor[crossings], part);
            crossZ[crossings] = dist0 * scale * (v1->z - v0->z) + v0->z;
            crossings++;
        }

        if (x1 * x2 < 0.0f) {
            if (x1 * x2 >= -0.001f) {
                f32 dist1 = ml::math::abs(z1);
                f32 dist2 = ml::math::abs(z2);
                f32 sum = dist1 + dist2;
                if (sum) {
                    f32 scale = 1.0f / sum;
                    nw4r::math::VEC3Scale(color, color1, 1.0f - dist1 * scale);
                    nw4r::math::VEC3Scale(part, color2, 1.0f - dist2 * scale);
                    nw4r::math::VEC3Add(color, color, part);
                    setSpriteColor(color);
                } else {
                    setSpriteColor(col1);
                }
                return true;
            }
            f32 dist1 = ml::math::abs(x1);
            f32 dist2 = ml::math::abs(x2);
            f32 scale = 1.0f / (dist1 + dist2);
            nw4r::math::VEC3Scale((nw4r::math::VEC3*)&crossColor[crossings], color1, 1.0f - dist1 * scale);
            nw4r::math::VEC3Scale(part, color2, 1.0f - dist2 * scale);
            nw4r::math::VEC3Add((nw4r::math::VEC3*)&crossColor[crossings], (const nw4r::math::VEC3*)&crossColor[crossings], part);
            crossZ[crossings] = dist1 * scale * (v2->z - v1->z) + v1->z;
            crossings++;
        }

        if (crossings < 2) {
            if (x1 * x2 <= 0.001f && x1 * x2 >= -0.001f) {
                f32 dist2 = ml::math::abs(z2);
                f32 dist0 = ml::math::abs(z0);
                f32 sum = dist2 + dist0;
                if (sum) {
                    f32 scale = 1.0f / sum;
                    nw4r::math::VEC3Scale(color, color2, 1.0f - dist2 * scale);
                    nw4r::math::VEC3Scale(part, color0, 1.0f - dist0 * scale);
                    nw4r::math::VEC3Add(color, color, part);
                    setSpriteColor(color);
                } else {
                    setSpriteColor(col2);
                }
                return true;
            }
            f32 dist2 = ml::math::abs(x2);
            f32 dist0 = ml::math::abs(x0);
            f32 scale = 1.0f / (dist2 + dist0);
            nw4r::math::VEC3Scale((nw4r::math::VEC3*)&crossColor[crossings], color2, 1.0f - dist2 * scale);
            nw4r::math::VEC3Scale(part, color0, 1.0f - dist0 * scale);
            nw4r::math::VEC3Add((nw4r::math::VEC3*)&crossColor[crossings], (const nw4r::math::VEC3*)&crossColor[crossings], part);
            crossZ[crossings] = dist2 * scale * (v0->z - v2->z) + v2->z;
            crossings++;
        }

        f32 dist0 = ml::math::abs(crossZ[0] - mSprite->pos.z);
        f32 dist1 = ml::math::abs(crossZ[1] - mSprite->pos.z);
        f32 scale = 1.0f / (dist0 + dist1);
        nw4r::math::VEC3Scale(color, crossColor[0], 1.0f - dist0 * scale);
        nw4r::math::VEC3Scale(part, crossColor[1], 1.0f - dist1 * scale);
        nw4r::math::VEC3Add(color, color, part);
        setSpriteColor(color);
        return true;
    }
    return false;
}

// Finds the ground under the current billboard through the cell tree and places it there. Returns true when there is no
// room left for billboards.
bool MPFDrawDisplayList::findGround() {
    MPFDrawHeader* node;
    MPFDrawSprite* sprite = mSprite;
    node = mHeader;

    if (node->minX > sprite->pos.x || node->maxX < sprite->pos.x) return false;
    if (node->minZ > sprite->pos.z || node->maxZ < sprite->pos.z) return false;

    MPFDrawCell* cell = mCells;
    while (true) {
        if (!(cell->itemMask & mItemMask)) break;
        s32 ix = (s32)((sprite->pos.x - mCellVerts[cell->origin].x) * mCellVerts[cell->scale].x);
        s32 iz = (s32)((sprite->pos.z - mCellVerts[cell->origin].z) * mCellVerts[cell->scale].z);
        if (ix < 0 || ix >= cell->countX) return false;
        if (iz < 0 || iz >= cell->countZ) return false;

        u32 value = mCellGrid[cell->gridOffset + ix * cell->countZ + iz];
        if (value != 0) {
            if (value & MPFDrawCell::GRID_LEAF) {
                // Retail leaves the bit in: a 32-bit address drops it.
                value &= ~MPFDrawCell::GRID_LEAF;
                s32 count = mCellIndex[value];
                const monado::be_u16* index = &mCellIndex[value];
                index++;
                s32 i = 0;
                while (i < count) {
                    if (standsOnFace(&mFaces[*index])) {
                        if (nextSprite()) return true;
                    }
                    i++;
                    index++;
                }
                return false;
            }
            cell = &mCells[value];
            continue;
        }
        return false;
    }
    return false;
}

// Whether any ground lies in the current bounds.
bool MPFDrawDisplayList::hasGround(MPFDrawCell* cell) {
    if (!(cell->itemMask & mItemMask)) {
        return false;
    }

    const MPFDrawVert* origin = &mCellVerts[cell->origin];
    const MPFDrawVert* scale = &mCellVerts[cell->scale];
    s32 countZ = cell->countZ;
    s32 lastX = cell->countX - 1;
    s32 lastZ = countZ - 1;

    // The start cell also counts when the bounds only touch it.
    f32 pos = scale->x * (mBoundsMinX - origin->x);
    s32 startX = (s32)pos;
    if (pos - (f32)startX <= 0.2f) startX--;
    if (startX > lastX) return false;
    if (startX < 0) startX = 0;

    pos = scale->z * (mBoundsMinZ - origin->z);
    s32 startZ = (s32)pos;
    if (pos - (f32)startZ <= 0.2f) startZ--;
    if (startZ > lastZ) return false;
    if (startZ < 0) startZ = 0;

    pos = scale->x * (mBoundsMaxX - origin->x);
    s32 endX = (s32)pos;
    if (pos - (f32)endX >= 0.8f) endX++;
    if (endX < 0) return false;
    if (endX > lastX) endX = lastX;

    pos = scale->z * (mBoundsMaxZ - origin->z);
    s32 endZ = (s32)pos;
    if (pos - (f32)endZ >= 0.8f) endZ++;
    if (endZ < 0) return false;
    if (endZ > lastZ) endZ = lastZ;

    for (s32 x = startX; x <= endX; x++) {
        for (s32 z = startZ; z <= endZ; z++) {
            u32 value = mCellGrid[cell->gridOffset + (z + x * countZ)];
            if (value != 0) {
                if (value & MPFDrawCell::GRID_LEAF) return true;
                if (hasGround(&mCells[value])) return true;
            }
        }
    }
    return false;
}

// Finishes the current billboard and moves on to the next one of the slot, or to a
// continuation slot when it is full. Returns true when there is no room left.
bool MPFDrawDisplayList::nextSprite() {
    s32 n;
    s32 rnd;
    s32 off;
    s32 r;
    s32 g;
    s32 b;
    f32 range;

    mSprite->fade = (u8)mInitialFade;

    if (mItem->colorJitter != 0) {
        n = mItem->colorJitter;
        rnd = n << 1;
        off = n << 2;
        r = mSprite->color.r + (rand() % rnd) * 4 - off;
        g = mSprite->color.g + (rand() % rnd) * 4 - off;
        b = mSprite->color.b + (rand() % rnd) * 4 - off;
        if (r > 0xff) r = 0xff;
        else if (r < 0) r = 0;
        if (g > 0xff) g = 0xff;
        else if (g < 0) g = 0;
        if (b > 0xff) b = 0xff;
        else if (b < 0) b = 0;
        mSprite->color.r = (u8)r;
        mSprite->color.g = (u8)g;
        mSprite->color.b = (u8)b;
    }

    if (mCurSlot->pos.y >= mSprite->pos.y) mCurSlot->pos.y = mSprite->pos.y;
    if (mCurSlot->maxY <= mSprite->pos.y) mCurSlot->maxY = mSprite->pos.y;

    mCurSlot->count++;
    if ((u32)mCurSlot->capacity <= (u32)mCurSlot->count) {
        closeSlot(mCurSlot);
        range = mCurSlot->range;
        off = mCurSlot->item;
        // A tenth continuation would count as the next level. Nothing needs their exact number.
        const s32 part = mCurSlot->part % 10 < 9 ? mCurSlot->part + 1 : mCurSlot->part;
        MPFDrawSlot* slot = allocateDrawSlot(0x20, off, part, mCurSlot->gridX, mCurSlot->gridZ,
                                             mCurSlot->pos.x, mCurSlot->pos.z);
        mCurSlot = slot;
        if (slot != nullptr) {
            f32 x = mSprite->pos.x;
            f32 z = mSprite->pos.z;
            mSprite = &slot->sprites[0];
            slot->item = (u8)off;
            mCurSlot->range = range;
            mSprite->pos.x = x;
            mSprite->pos.z = z;
        } else {
            return true;
        }
    } else {
        mSprite[1].pos.x = mSprite->pos.x;
        mSprite[1].pos.z = mSprite->pos.z;
        mSprite = &mSprite[1];
    }
    return false;
}

// The items are placed in turn, one a frame.
inline void MPFDrawDisplayList::nextItem() {
    s32 next = sMpfsysDrawState->mItemIndex;
    next++;
    if (mHeader->itemCount <= next) {
        next = 0;
    }
    sMpfsysDrawState->mItemIndex = next;
}

// Whether there is ground in a grid square.
inline bool MPFDrawDisplayList::probeSquare(f32 x, f32 z, f32 size) {
    if (mHeader->minX > x + size) return false;
    if (mHeader->maxX < x) return false;
    if (mHeader->minZ > z + size) return false;
    if (mHeader->maxZ < z) return false;
    mBoundsMinX = x;
    mBoundsMinZ = z;
    mBoundsMaxX = x + size;
    mBoundsMaxZ = z + size;
    return hasGround(mCells);
}

// Moves an empty slot to the smallest free block.
inline void MPFDrawDisplayList::useBestSlot() {
    if (mBestSlot != nullptr) {
        mBestSlot->count = 0;
        mBestSlot->capacity = 0;
        mBestSlot->item = mCurSlot->item;
        mBestSlot->part = mCurSlot->part;
        mBestSlot->gridX = mCurSlot->gridX;
        mBestSlot->gridZ = mCurSlot->gridZ;
        mBestSlot->pos.x = mCurSlot->pos.x;
        mBestSlot->pos.z = mCurSlot->pos.z;
        mBestSlot->pos.y = mCurSlot->pos.y;
        mBestSlot->maxY = mCurSlot->maxY;
        mBestSlot->range = mCurSlot->range;
        mCurSlot = mBestSlot;
    }
}

// The next update goes through all squares again.
static inline void forgetViewPos(Vec* viewPos) { // name-guess
    viewPos->x = -10000.0f;
    viewPos->z = -10000.0f;
}

// Takes over what was placed in the current slot. An empty slot stays only as the first part,
// in the smallest free block.
inline void MPFDrawDisplayList::finishSlot() { // name-guess
    if (mCurSlot->count == 0) {
        if (mCurSlot->part % 10 == 0) {
            useBestSlot();
            closeSlot(mCurSlot);
        }
    } else {
        closeSlot(mCurSlot);
    }
}

// Places an item on the grid squares that came into range. Returns true when the viewpoint
// is still on the same square, so that nothing has changed.
bool MPFDrawDisplayList::placeSparseItem(s32 index, s32 density, f32 range) {
    Vec* viewPos = &sMpfsysDrawState->mItemViewPos[index];
    s32 x = (s32)sMpfViewPos.x;
    s32 z = (s32)sMpfViewPos.z;
    s32 oldX = (s32)viewPos->x;
    s32 oldZ = (s32)viewPos->z;
    viewPos->x = sMpfViewPos.x;
    viewPos->z = sMpfViewPos.z;

    // Sparse items use larger squares.
    s32 gridX;
    s32 gridZ;
    s32 squareSize;
    s32 step = 1;
    MpfStateFlags &= ~(MPF_STATE_SQUARES_20 | MPF_STATE_SQUARES_40);
    if (density < 3) {
        density = density + 1;
        MpfStateFlags |= MPF_STATE_SQUARES_40;
        step = 4;
        squareSize = 40;
    } else if (density < 6) {
        density = (density - 2) * 2;
        MpfStateFlags |= MPF_STATE_SQUARES_20;
        step = 2;
        squareSize = 20;
    } else {
        density -= 2;
        squareSize = 10;
    }

    x -= x % squareSize;
    z -= z % squareSize;
    oldX -= oldX % squareSize;
    oldZ -= oldZ % squareSize;
    if (x == oldX && z == oldZ) {
        nextItem();
        return true;
    }
    density = sGrassScale.scaleSide(density);

    f32 size = squareSize;
    f32 diagonal = nw4r::math::FSqrt(size * size + size * size);
    diagonal *= 2.0f;
    s32 count = density * density;
    s32 squares = ((s32)(range / size) + 4) * 2;
    f32 limit = (range + diagonal) * (range + diagonal);
    f32 baseX = x - squareSize * (squares >> 1);
    f32 baseZ = z - squareSize * (squares >> 1);
    gridX = x / 10 + 10000;
    gridZ = z / 10 + 10000;
    gridX -= (squares * step) >> 1;
    gridZ -= (squares * step) >> 1;

    // Mark the squares that are placed already.
    u32* placed = getPlacedBits(squares * squares);
    for (MPFDrawSlot* slot = MpfSlotChainHead; slot != nullptr; slot = slot->next) {
        if ((slot->flags & MPFDrawSlot::FLAG_USED) && slot->item == index) {
            f32 reachSq = (slot->range + diagonal) * (slot->range + diagonal);
            f32 dx = slot->pos.x - sMpfViewPos.x;
            f32 dz = slot->pos.z - sMpfViewPos.z;
            if (dx * dx + dz * dz <= reachSq) {
                slot->flags &= ~MPFDrawSlot::FLAG_STALE;
                s32 bit = (slot->gridX - gridX) / step * squares + (slot->gridZ - gridZ) / step;
                placed[bit >> 5] |= 1 << (bit & 31);
            }
        }
    }

    f32 interval = size / density;
    f32 offset = size - 0.5f * interval;
    s32 made = 0;
    for (s32 i = 0; i < squares; i++) {
        f32 squareX = i * size + baseX;
        f32 centerX = 0.5f * size + squareX - sMpfViewPos.x;
        for (s32 j = 0; j < squares; j++) {
            s32 bit = j + i * squares;
            if (placed[bit >> 5] & (1 << (bit & 31))) {
                continue;
            }
            f32 squareZ = j * size + baseZ;
            f32 centerZ = 0.5f * size + squareZ - sMpfViewPos.z;
            if (centerX * centerX + centerZ * centerZ > limit) {
                continue;
            }

            mCurSlot = allocateDrawSlot(count, index, 0, gridX + i * step, gridZ + j * step, squareX, squareZ);
            if (mCurSlot != nullptr) {
                mSprite = &mCurSlot->sprites[0];
                mCurSlot->range = range;
                if (!probeSquare(squareX, squareZ, size)) {
                    useBestSlot();
                    closeSlot(mCurSlot);
                    made++;
                    if (made > getSquaresPerFrame() && mInitialFade == 0) {
                        forgetViewPos(viewPos);
                        return false;
                    }
                } else {
                    switch (mItem->scatter) {
                    case MPFDrawItem::SCATTER_GRID:
                    default:
                        for (s32 k = 0; k < count; k++) {
                            mSprite->pos.x = interval * (k % density) + squareX - offset;
                            mSprite->pos.z = interval * (k / density) + squareZ - offset;
                            if (findGround()) break;
                        }
                        break;
                    case MPFDrawItem::SCATTER_JITTER:
                        for (s32 k = 0; k < count; k++) {
                            mSprite->pos.x = interval * (k % density) + squareX - offset - 0.25f * interval +
                                            0.01f * (0.5f * interval) * (rand() % 100);
                            mSprite->pos.z = interval * (k / density) + squareZ - offset - 0.25f * interval +
                                            0.01f * (0.5f * interval) * (rand() % 100);
                            if (findGround()) break;
                        }
                        break;
                    case MPFDrawItem::SCATTER_RANDOM:
                        for (s32 k = 0; k < count; k++) {
                            mSprite->pos.x = 0.01f * interval * (rand() % (density * 100)) + squareX - offset;
                            mSprite->pos.z = 0.01f * interval * (rand() % (density * 100)) + squareZ - offset;
                            if (findGround()) break;
                        }
                        break;
                    }

                    if (mCurSlot != nullptr) {
                        finishSlot();
                        made++;
                    } else {
                        forgetViewPos(viewPos);
                        nextItem();
                        return false;
                    }
                    if (made > getSquaresPerFrame() && mInitialFade == 0) {
                        forgetViewPos(viewPos);
                        return false;
                    }
                }
            } else {
                forgetViewPos(viewPos);
                nextItem();
                return false;
            }
        }
    }
    nextItem();
    return false;
}

// Same for dense items: every square is split into levels, and the farther a square is the
// fewer of them are placed.
bool MPFDrawDisplayList::placeDenseItem(s32 index, s32 density, f32 range) {
    Vec* viewPos = &sMpfsysDrawState->mItemViewPos[index];
    s32 x = (s32)sMpfViewPos.x;
    s32 z = (s32)sMpfViewPos.z;
    s32 oldX = (s32)viewPos->x;
    s32 oldZ = (s32)viewPos->z;
    viewPos->x = sMpfViewPos.x;
    viewPos->z = sMpfViewPos.z;

    f32 dx;
    f32 dz;
    f32 size = 10.0f;
    f32 diagonal = nw4r::math::FSqrt(10.0f * 10.0f + 10.0f * 10.0f);
    x -= x % 10;
    z -= z % 10;
    oldX -= oldX % 10;
    oldZ -= oldZ % 10;
    if (x == oldX && z == oldZ) {
        nextItem();
        return true;
    }

    MpfStateFlags &= ~(MPF_STATE_SQUARES_20 | MPF_STATE_SQUARES_40);
    // The levels follow from the density of the file, so that a higher one is not thinned out sooner.
    const s32 fileDensity = density;
    density = sGrassScale.scaleSide(density);
    s32 first;
    s32 count = density * density;
    s32 squares = ((s32)(range / size) + 1) * 2;
    f32 viewX = x;
    f32 viewZ = z;
    f32 baseX = 0.5f * size + (f32)(x - (squares >> 1) * 10);
    f32 baseZ = 0.5f * size + (f32)(z - (squares >> 1) * 10);
    s32 gridX = x / 10 + 10000;
    s32 gridZ = z / 10 + 10000;
    f32 interval = size / density;
    f32 offset = size - 0.5f * interval;
    gridX -= squares >> 1;
    gridZ -= squares >> 1;
    f32 excess = range - 30.0f;

    s32 levels;
    if (excess <= 30.0f) {
        levels = 2;
    } else if (excess <= 70.0f) {
        if (fileDensity > 8) {
            levels = 4;
        } else {
            levels = 3;
        }
    } else if (range <= 100.0f) {
        if (fileDensity > 8) {
            levels = 5;
        } else {
            levels = 4;
        }
    } else {
        levels = fileDensity > 6 ? 5 : 4;
    }
    f32 levelStep = 0.0f;
    if (levels >= 3) {
        levelStep = 0.5f * excess / (levels - 2);
    }

    // Mark the levels that are placed already.
    u32* placed = getPlacedBits(squares * squares * levels);
    for (MPFDrawSlot* slot = MpfSlotChainHead; slot != nullptr; slot = slot->next) {
        if ((slot->flags & MPFDrawSlot::FLAG_USED) && slot->item == index) {
            s32 col = slot->gridX - gridX;
            s32 row = slot->gridZ - gridZ;
            if (col >= 0 && row >= 0 && col < squares && row < squares) {
                if (slot->flags & MPFDrawSlot::FLAG_ALL_LEVELS) {
                    s32 square = row + col * squares;
                    for (s32 level = 0; level < levels; level++) {
                        s32 bit = square + squares * (level * squares);
                        placed[bit >> 5] |= 1 << (bit & 31);
                    }
                } else if (slot->part / 10 < levels) {
                    s32 line = (col + slot->part / 10 * squares) * squares;
                    s32 bit = line + row;
                    placed[bit >> 5] |= 1 << (bit & 31);
                }
                f32 reachSq = (slot->range + diagonal) * (slot->range + diagonal);
                dx = slot->pos.x - viewX;
                dz = slot->pos.z - viewZ;
                if (dx * dx + dz * dz <= reachSq) {
                    slot->flags &= ~MPFDrawSlot::FLAG_STALE;
                }
            }
        }
    }

    s32 made = 0;
    for (s32 i = 0; i < squares; i++) {
        f32 squareX = i * size + baseX;
        dx = squareX - viewX;
        for (s32 j = 0; j < squares; j++) {
            f32 squareZ = j * size + baseZ;
            dz = squareZ - viewZ;
            for (s32 level = 0; level < levels; level++) {
                s32 line = (i + level * squares) * squares;
                s32 bit = line + j;
                if (placed[bit >> 5] & (1 << (bit & 31))) {
                    continue;
                }

                f32 levelRange;
                if (level == 0) {
                    levelRange = range;
                } else if (level == levels - 1) {
                    levelRange = 30.0f;
                } else {
                    levelRange = range - 0.5f * excess - levelStep * (level - 1);
                }
                f32 reachSq = (levelRange + diagonal) * (levelRange + diagonal);
                if (dx * dx + dz * dz > reachSq) {
                    break;
                }

                // Every level takes half of what the one below left.
                s32 num = count;
                if (level == levels - 1) {
                    s32 part = count >> 1;
                    for (s32 k = 1; k < levels; k++) {
                        part >>= 1;
                        num -= part;
                    }
                    first = count - num;
                } else {
                    first = 0;
                    for (s32 k = level; k < levels; k++) {
                        num >>= 1;
                        first += num;
                    }
                    first -= num + (count >> 1);
                }

                mCurSlot = allocateDrawSlot(num, index, level * 10, gridX + i, gridZ + j, squareX, squareZ);
                if (mCurSlot != nullptr) {
                    mCurSlot->range = levelRange;
                    if (level == 0 && !probeSquare(squareX, squareZ, size)) {
                        useBestSlot();
                        closeSlot(mCurSlot);
                        made++;
                        mCurSlot->flags |= MPFDrawSlot::FLAG_ALL_LEVELS;
                        if (made > getSquaresPerFrame() && mInitialFade == 0) {
                            forgetViewPos(viewPos);
                            return false;
                        }
                        break;
                    }

                    mSprite = &mCurSlot->sprites[0];
                    switch (mItem->scatter) {
                    case MPFDrawItem::SCATTER_GRID:
                    default:
                        for (s32 k = 0; k < num; k++) {
                            s32 step = density * ((density >> 1) + 1) + 1;
                            s32 spot = (gridX + i + gridZ + j + step * (k + first)) % count;
                            mSprite->pos.x = interval * (spot % density) + squareX - offset;
                            mSprite->pos.z = interval * (spot / density) + squareZ - offset;
                            if (findGround()) break;
                        }
                        break;
                    case MPFDrawItem::SCATTER_JITTER:
                        for (s32 k = 0; k < num; k++) {
                            s32 step = density * ((density >> 1) + 1) + 1;
                            s32 spot = (gridX + i + gridZ + j + step * (k + first)) % count;
                            mSprite->pos.x = interval * (spot % density) + squareX - offset - 0.25f * interval +
                                            0.01f * (0.5f * interval) * (rand() % 100);
                            mSprite->pos.z = interval * (spot / density) + squareZ - offset - 0.25f * interval +
                                            0.01f * (0.5f * interval) * (rand() % 100);
                            if (findGround()) break;
                        }
                        break;
                    case MPFDrawItem::SCATTER_RANDOM:
                        for (s32 k = 0; k < num; k++) {
                            mSprite->pos.x = 0.01f * interval * (rand() % (density * 100)) + squareX - offset;
                            mSprite->pos.z = 0.01f * interval * (rand() % (density * 100)) + squareZ - offset;
                            if (findGround()) break;
                        }
                        break;
                    }

                    if (mCurSlot != nullptr) {
                        finishSlot();
                        made++;
                    } else {
                        forgetViewPos(viewPos);
                        nextItem();
                        return false;
                    }
                }
            }
            if (made > getSquaresPerFrame() && mInitialFade == 0) {
                forgetViewPos(viewPos);
                return false;
            }
        }
    }
    nextItem();
    return false;
}

// Places what is due this frame and rebuilds the display lists. updateAll handles every item
// at once and skips the fades; without place, everything stays as it is.
void MPFDrawDisplayList::updateItems(MPFDrawHeader* node, s32 updateAll, s32 place) {
    mHeader = node;
    if (node->itemCount == 0) {
        return;
    }

    s32 count = 1;
    mCols = sMpfFile->getData<MPFDrawCol>(node->colorOffset);
    mCellVerts = sMpfFile->getData<MPFDrawVert>(node->cellVertexOffset);
    mCellGrid = sMpfFile->getData<monado::be_u32>(node->gridOffset);
    mCellIndex = sMpfFile->getData<monado::be_u16>(node->cellIndexOffset);
    mFaces = sMpfFile->getData<MPFDrawFace>(node->faceOffset);
    mCells = sMpfFile->getData<MPFDrawCell>(node->cellOffset);
    mVerts = sMpfFile->getData<MPFDrawVert>(node->vertexOffset);
    mPlanes = sMpfFile->getData<MPFDrawPlane>(node->planeOffset);

    if (updateAll != 0) {
        mInitialFade = 15;
        count = node->itemCount;
    } else {
        mInitialFade = 0;
    }

    OSSetGQR5(OS_GQR_TYPE_S16, 14);
    for (s32 i = 0; i < count; i++) {
        s32 current = sMpfsysDrawState->mItemIndex;
        u32 keepMask = 0;
        mFirstFree = MpfSlotChainHead; // updateSlotChain frees slots
        // Retail sets this once, so that the later passes of updateAll read past the items.
        mItem = sMpfFile->getData<MPFDrawItem>(node->itemOffset);
        for (s32 k = 0; k < mHeader->itemCount; k++) {
            if (current == k || updateAll != 0) {
                if (sMpfHiddenParts[mItem->mapPart >> 5] & (1 << (mItem->mapPart & 31))) {
                    nextItem();
                    keepMask |= 1 << k;
                } else if (place != 0) {
                    mItemMask = 1 << k;
                    // The file's own values decide how it is placed
                    const f32 range = mItem->range * sGrassScale.distance;
                    if (mItem->density >= 6 && mItem->range >= 40.0f) {
                        if (placeDenseItem(k, mItem->density - 2, range)) {
                            keepMask |= 1 << k;
                        }
                    } else {
                        if (placeSparseItem(k, mItem->density, range)) {
                            keepMask |= 1 << k;
                        }
                    }
                } else {
                    keepMask |= 1 << k;
                }
            } else {
                keepMask |= 1 << k;
            }
            mItem++;
        }
        updateSlotChain(keepMask);
        collectActiveSlots();
    }
    OSSetGQR5(OS_GQR_TYPE_S16, 0);

    MPFDrawCfg* cfg = (MPFDrawCfg*)MpfDispListBuffer;
    MPFDispEntry* entries = cfg->entries;
    mSrcArena = cfg->displayLists;
    if (cfg->flags & MPFDrawCfg::FLAG_FIRST) {
        cfg->flags &= ~MPFDrawCfg::FLAG_FIRST;
        cfg->flags |= MPFDrawCfg::FLAG_SECOND;
        entries += cfg->capacity;
        cfg->secondCount = 0;
        mDstArena = mSrcArena + mHeader->itemCount * 0x300;
        writeDispList(entries, &cfg->secondCount, cfg->capacity);
        DCStoreRange(entries, cfg->secondCount * sizeof(MPFDispEntry));
    } else {
        cfg->flags |= MPFDrawCfg::FLAG_FIRST | MPFDrawCfg::FLAG_FIRST_WRITTEN;
        cfg->firstCount = 0;
        mDstArena = mSrcArena + mHeader->itemCount * 0x900;
        writeDispList(entries, &cfg->firstCount, cfg->capacity);
        DCStoreRange(entries, cfg->firstCount * sizeof(MPFDispEntry));
    }
    DCStoreRange(mDstArena, mHeader->itemCount * 0x600);
}

void MPFDrawDisplayList::releaseCfg(const MPFDrawCfg* cfg) {
    if (cfg == nullptr) {
        return;
    }
    for (std::unique_ptr<ScatterRing>& ring : sScatterRings) {
        if (ring->key == cfg) {
            ring->key = nullptr;
        }
    }
}

void MPFDrawDisplayList::advanceScatterFrame() {
    ++sScatterEpoch;
    sScatterRings.erase(
        std::remove_if(sScatterRings.begin(), sScatterRings.end(),
                       [](const std::unique_ptr<ScatterRing>& ring) {
                           return ring->key == nullptr && sScatterEpoch - ring->lastUsedEpoch >= 4;
                       }),
        sScatterRings.end());
}

// Corner offsets of an item facing the view: the two at the ground, then a pair per top
// variant (see MpfVariantCount; 10 when only the height differs).
void MPFDrawDisplayList::calcCorners(MPFDrawItem* item, ml::CVec3* corners, s32* countOut, s32* maskOut) {
    ml::CVec3 right;
    ml::CVec3 left;
    ml::CVec3* top;

    if (item->flags & MPFDrawItem::FLAG_SWAYS) {
        corners[0].set(-item->halfWidth, 0.0f, 0.0f);
        corners[1].set(item->halfWidth, 0.0f, 0.0f);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, corners[0], corners[0]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, corners[1], corners[1]);

        MpfSwayChain* chain = sMpfsysDrawState->getChains(item->chainSet);
        top = &corners[2];
        if (item->heightSpread) {
            for (int i = 0; i < getVariantCount(); i++) {
                f32 y = item->height *
                        (i * (2.0f * item->heightSpread) * getVariantInvCount() + 1.0f - item->heightSpread);
                left.set(-item->halfWidth, y, 0.0f);
                right.set(item->halfWidth, y, 0.0f);
                PSMTXMultVec(sMpfCameraRotMatrix.mtx, left, left);
                PSMTXMultVec(sMpfCameraRotMatrix.mtx, right, right);
                PSMTXMultVec(chain->mTipMtx.mtx, left, top[0]);
                PSMTXMultVec(chain->mTipMtx.mtx, right, top[1]);
                top += 2;
                chain++;
            }
            *countOut = getVariantCount();
            if (item->flags & MPFDrawItem::FLAG_FLIP) {
                top = &corners[2];
                for (int i = 0; i < getVariantCount(); i++) {
                    top[0].y = -top[0].y;
                    top[1].y = -top[1].y;
                    top += 2;
                }
            }
        } else {
            left.set(-item->halfWidth, item->height, 0.0f);
            right.set(item->halfWidth, item->height, 0.0f);
            PSMTXMultVec(sMpfCameraRotMatrix.mtx, left, left);
            PSMTXMultVec(sMpfCameraRotMatrix.mtx, right, right);
            for (int i = 0; i < getVariantCount(); i++) {
                PSMTXMultVec(chain->mTipMtx.mtx, left, top[0]);
                PSMTXMultVec(chain->mTipMtx.mtx, right, top[1]);
                top += 2;
                chain++;
            }
            *countOut = getVariantCount();
            if (item->flags & MPFDrawItem::FLAG_FLIP) {
                top = &corners[2];
                for (int i = 0; i < getVariantCount(); i++) {
                    top[0].y = -top[0].y;
                    top[1].y = -top[1].y;
                    top += 2;
                }
            }
        }
        *maskOut = -1;
    } else if (item->heightSpread) {
        corners[0].set(-item->halfWidth, 0.0f, 0.0f);
        corners[1].set(item->halfWidth, 0.0f, 0.0f);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, corners[0], corners[0]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, corners[1], corners[1]);
        top = &corners[2];
        for (int i = 0; i < 10; i++) {
            f32 y = item->height * (0.1f * (i % 10 * (2.0f * item->heightSpread)) + 1.0f - item->heightSpread);
            left.set(-item->halfWidth, y, 0.0f);
            right.set(item->halfWidth, y, 0.0f);
            PSMTXMultVec(sMpfCameraRotMatrix.mtx, left, top[0]);
            PSMTXMultVec(sMpfCameraRotMatrix.mtx, right, top[1]);
            top += 2;
        }
        *countOut = 10;
        *maskOut = -1;
        if (item->flags & MPFDrawItem::FLAG_FLIP) {
            for (int i = 0; i < 20; i++) {
                corners[2 + i].y = -corners[2 + i].y;
            }
        }
    } else {
        *maskOut = 0;
        corners[0].set(-item->halfWidth, 0.0f, 0.0f);
        corners[1].set(item->halfWidth, 0.0f, 0.0f);
        corners[2].set(-item->halfWidth, item->height, 0.0f);
        corners[3].set(item->halfWidth, item->height, 0.0f);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, corners[0], corners[0]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, corners[1], corners[1]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, corners[2], corners[2]);
        PSMTXMultVec(sMpfCameraRotMatrix.mtx, corners[3], corners[3]);
        if (item->flags & MPFDrawItem::FLAG_FLIP) {
            corners[0].y = -corners[0].y;
            corners[1].y = -corners[1].y;
        }
    }
}

} // namespace mpfsys

// Whether any of the slot can be in front of the viewpoint.
bool MPFDrawSlot::isInFront() {
    ml::CVec3 diff;
    nw4r::math::VEC3Sub(diff, pos, sMpfViewPos);
    f32 depth = sMpfViewAxis.x * diff.x + sMpfViewAxis.z * diff.z;
    if (depth <= 0.0f) {
        f32 distSq = diff.x * diff.x + diff.z * diff.z;
        f32 radius;
        if (flags & FLAG_RADIUS_40) {
            radius = 40.0f;
        } else if (flags & FLAG_RADIUS_20) {
            radius = 20.0f;
        } else {
            radius = 10.0f;
        }
        radius *= 2.0f;
        if (distSq > radius * radius) {
            return false;
        }
    }
    return true;
}

namespace mpfsys {

// Writes the billboards in view as quads, batched per item and parallelized across worker threads.
void MPFDrawDisplayList::writeDispList(MPFDispEntry* /*entries*/, s32* counter, s32 /*limit*/) {
    MPFDrawCfg* cfg = (MPFDrawCfg*)MpfDispListBuffer;
    ScatterRing& ring = getScatterRing(cfg);
    ring.active = (ring.active + 1u) & 3u;
    ScatterFrame& frame = ring.frames[ring.active];
    frame.chunkCount = 0;
    *counter = 0;

    MPFDrawItem* items = (MPFDrawItem*)((u8*)sMpfFile + mHeader->itemOffset);
    const f32 minFadeEnd = sMpfsysDrawState->getNearFadeEnd();
    const f32 minFadeStart = sMpfsysDrawState->mNearFadeStart;

    const f32 viewPosX = sMpfViewPos.x, viewPosY = sMpfViewPos.y, viewPosZ = sMpfViewPos.z;
    const f32 viewAxisX = sMpfViewAxis.x, viewAxisY = sMpfViewAxis.y, viewAxisZ = sMpfViewAxis.z;
    const f32 invAxisLenSq = sMpfViewAxisInvLenSq;
    const f32 heightScale = sMpfViewHeightScale;
    const f32 coneRadiusMul = 1.0f + heightScale;

    static std::vector<MPFDrawSlot*> visibleSlots;
    visibleSlots.clear();
    u32 seenItemMask = 0;
    u32 totalSprites = 0;

    for (MPFDrawSlot* slot = mSlotHead; slot != nullptr; slot = slot->chainNext) {
        if (!slot->isInFront()) {
            continue;
        }
        const u8 itemIndex = slot->item;
        const MPFDrawItem& item = items[itemIndex];
        if (sMpfHiddenParts[item.mapPart >> 5] & (1 << (item.mapPart & 31))) {
            continue;
        }

        // Conservative slot-level view-cone rejection when all sprites in the slot are already steady at fade==15.
        if (!(slot->flags & MPFDrawSlot::FLAG_FADE_OUT) && (slot->flags & MPFDrawSlot::FLAG_ALL_FADED_IN)) {
            const f32 square = (slot->flags & MPFDrawSlot::FLAG_RADIUS_40) ? 40.0f
                               : (slot->flags & MPFDrawSlot::FLAG_RADIUS_20) ? 20.0f
                                                                             : 10.0f;
            const f32 halfSq = 0.5f * square;
            const f32 halfH = 0.5f * (slot->maxY - slot->pos.y);
            const f32 horizR = 0.85f * square;
            const f32 boundR = std::sqrt(horizR * horizR + halfH * halfH);
            const f32 scx = (slot->pos.x - halfSq) - viewPosX;
            const f32 scy = 0.5f * (slot->pos.y + slot->maxY) - viewPosY;
            const f32 scz = (slot->pos.z - halfSq) - viewPosZ;
            const f32 slotDistSq = scx * scx + scy * scy + scz * scz;
            const f32 safeRange = slot->range - boundR;
            if (safeRange > 0.0f && slotDistSq < safeRange * safeRange) {
                const f32 slotDepth = viewAxisX * scx + viewAxisY * scy + viewAxisZ * scz;
                if (slotDepth <= -boundR) {
                    continue;
                }
                const f32 t = slotDepth > 0.0f ? slotDepth * invAxisLenSq : 0.0f;
                const f32 coneR = t * heightScale + item.nearRange + boundR * coneRadiusMul;
                const f32 projSq = slotDepth * slotDepth * invAxisLenSq;
                if (slotDistSq - projSq >= coneR * coneR) {
                    continue;
                }
            }
        }

        visibleSlots.push_back(slot);
        seenItemMask |= (1u << itemIndex);
        totalSprites += slot->count;
    }

    if (visibleSlots.empty()) {
        return;
    }

    ScatterItemCorners itemCorners[16];
    const u32 itemCount = std::min<u32>(mHeader->itemCount, 16u);
    for (u32 idx = 0; idx < itemCount; idx++) {
        if (!(seenItemMask & (1u << idx))) {
            continue;
        }
        MPFDrawItem* item = &items[idx];
        ScatterItemCorners& ic = itemCorners[idx];
        calcCorners(item, ic.corners, &ic.variantCount, &ic.variantMask);
        f32 fadeEnd = item->fadeEnd;
        f32 fadeStart;
        if (minFadeEnd > fadeEnd) {
            fadeEnd = minFadeEnd;
            fadeStart = minFadeStart;
        } else {
            fadeStart = item->fadeStart;
        }
        ic.fadeScale = 1.0f / (fadeEnd - fadeStart);
        ic.fadeEndSq = fadeEnd * fadeEnd;
        ic.fadeStartSq = fadeStart * fadeStart;
        ic.fadeStart = fadeStart;
        ic.nearRange = item->nearRange;
        ic.canBeOpaque = !(item->flags & MPFDrawItem::FLAG_TRANSLUCENT);
    }

    std::optional<GrassShape> shape; // PC version
    if (monado::config::getBetterGrass()) {
        shape.emplace();
    }

    ScatterWorkerPool& pool = ScatterWorkerPool::instance();
    u32 numChunks = (totalSprites >= 2048 && visibleSlots.size() >= 4) ? pool.maxWorkers() : 1u;
    if (numChunks > visibleSlots.size()) {
        numChunks = static_cast<u32>(visibleSlots.size());
    }
    frame.chunkCount = numChunks;

    ScatterJobContext job;
    job.items = items;
    job.itemCorners = itemCorners;
    job.shape = shape ? &*shape : nullptr;
    job.slots = visibleSlots.data();
    job.frame = &frame;
    job.viewPosX = viewPosX;
    job.viewPosY = viewPosY;
    job.viewPosZ = viewPosZ;
    job.viewAxisX = viewAxisX;
    job.viewAxisY = viewAxisY;
    job.viewAxisZ = viewAxisZ;
    job.invAxisLenSq = invAxisLenSq;
    job.heightScale = heightScale;

    job.chunkStarts[0] = 0;
    if (numChunks == 1) {
        job.chunkStarts[1] = static_cast<u32>(visibleSlots.size());
    } else {
        const u32 targetPerChunk = (totalSprites + numChunks - 1) / numChunks;
        u32 curSprites = 0;
        u32 c = 1;
        for (u32 i = 0; i < visibleSlots.size() && c < numChunks; i++) {
            curSprites += visibleSlots[i]->count;
            if (curSprites >= targetPerChunk * c) {
                job.chunkStarts[c++] = i + 1;
            }
        }
        while (c <= numChunks) {
            job.chunkStarts[c++] = static_cast<u32>(visibleSlots.size());
        }
    }

    pool.run(job, numChunks);

    for (u32 c = 0; c < numChunks; c++) {
        if (frame.chunks[c].opaqueCount > 0 || frame.chunks[c].translucentCount > 0) {
            *counter = 1;
            break;
        }
    }
}

void MPFDrawDisplayList::drawOpaque(MPFDrawHeader* node) {
    mHeader = node;
    if (node->itemCount != 0) {
        drawOpaqueEntries();
    }
}

void MPFDrawDisplayList::drawTranslucent(MPFDrawHeader* node) {
    mHeader = node;
    if (node->itemCount != 0) {
        drawTranslucentEntries();
    }
}

// Draws the opaque entries of the current buffer.
void MPFDrawDisplayList::drawOpaqueEntries() {
    MPFDrawCfg* cfg = (MPFDrawCfg*)MpfDispListBuffer;
    MPFDrawItem* items = sMpfFile->getData<MPFDrawItem>(mHeader->itemOffset);
    s32 count;

    if (cfg->flags & MPFDrawCfg::FLAG_FIRST) {
        count = cfg->firstCount;
    } else {
        if (!(cfg->flags & MPFDrawCfg::FLAG_SECOND)) return;
        count = cfg->secondCount;
    }
    if (count == 0) return;

    ScatterRing& ring = getScatterRing(cfg);
    const ScatterFrame& frame = ring.frames[ring.active];
    if (frame.chunkCount == 0) return;

    MpfDrawState::setupGfxMode5();
    MpfDrawState::disableAlphaBlend();
    MpfDrawState::enableZWrite();
    const RootShade rootShade;
    drawScatterFrame(items, frame, false, rootShade);
}

// Draws the translucent entries of the current buffer.
void MPFDrawDisplayList::drawTranslucentEntries() {
    MPFDrawCfg* cfg = (MPFDrawCfg*)MpfDispListBuffer;
    MPFDrawItem* items = sMpfFile->getData<MPFDrawItem>(mHeader->itemOffset);
    s32 count;

    if (cfg->flags & MPFDrawCfg::FLAG_FIRST) {
        count = cfg->firstCount;
    } else {
        if (!(cfg->flags & MPFDrawCfg::FLAG_SECOND)) return;
        count = cfg->secondCount;
    }
    if (count == 0) return;

    ScatterRing& ring = getScatterRing(cfg);
    const ScatterFrame& frame = ring.frames[ring.active];
    if (frame.chunkCount == 0) return;

    MpfDrawState::setupGfxMode5();
    MpfDrawState::enableAlphaBlend();
    MpfDrawState::disableZWrite();
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_RASA, GX_CA_TEXA, GX_CA_ZERO);
    const RootShade rootShade;
    drawScatterFrame(items, frame, true, rootShade);
}

void MPFDrawDisplayList::drawPaired(void*, void*) {}

void MPFDrawDisplayList::draw(void*, void*) {}

} // namespace mpfsys
