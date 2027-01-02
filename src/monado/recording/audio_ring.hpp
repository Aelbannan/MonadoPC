#pragma once

// Lock-free single-producer, single-consumer ring buffer for audio blocks sent from the real-time
// audio thread to the video recording encoder thread. Pre-allocated so takeSound() never allocates
// or locks a mutex on the audio thread.

#include "encoder.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace monado {
namespace recording {

// AX_SAMPLES_PER_FRAME is 96 (3 ms at 32 kHz); 256 gives ample headroom without wasting memory.
constexpr int kMaxAudioBlockFrames = 256;
// Power of two. 2048 blocks of 3 ms is ~6.1 seconds of audio (~2 MB pre-allocated).
constexpr size_t kSoundRingCapacity = 2048;

struct SoundBlock {
    int64_t time = 0; // nanoseconds since the start of the recording
    int rate = 0;
    int frames = 0;
    int16_t samples[kMaxAudioBlockFrames * kAudioChannels];
};

class SoundRingBuffer {
public:
    static_assert((kSoundRingCapacity & (kSoundRingCapacity - 1)) == 0,
                  "kSoundRingCapacity must be a power of two");

    void prepare() {
        if (mBlocks.size() != kSoundRingCapacity) {
            mBlocks.resize(kSoundRingCapacity);
        }
    }

    // Only call when neither producer nor consumer is running.
    void reset() {
        mRead.store(0, std::memory_order_relaxed);
        mWrite.store(0, std::memory_order_relaxed);
        mDropped.store(0, std::memory_order_relaxed);
    }

    // Producer (real-time audio thread): lock-free, allocation-free.
    // Returns false if one or more chunks were dropped because the ring was full.
    bool push(const int16_t* samples, int frames, int rate, int64_t time) {
        if (frames <= 0 || samples == nullptr || mBlocks.size() != kSoundRingCapacity) {
            return true;
        }
        bool ok = true;
        int offset = 0;
        while (offset < frames) {
            const int chunk = frames - offset > kMaxAudioBlockFrames ? kMaxAudioBlockFrames : frames - offset;
            const size_t write = mWrite.load(std::memory_order_relaxed);
            const size_t next = (write + 1) & kMask;
            if (next == mRead.load(std::memory_order_acquire)) {
                mDropped.fetch_add(1, std::memory_order_relaxed);
                ok = false;
                break;
            }
            SoundBlock& slot = mBlocks[write];
            slot.time = rate > 0 ? time + (int64_t{offset} * 1000000000) / rate : time;
            slot.rate = rate;
            slot.frames = chunk;
            std::memcpy(slot.samples, samples + static_cast<size_t>(offset) * kAudioChannels,
                        static_cast<size_t>(chunk) * kAudioChannels * sizeof(int16_t));
            mWrite.store(next, std::memory_order_release);
            offset += chunk;
        }
        return ok;
    }

    // Consumer (encoder thread): lock-free, allocation-free.
    bool pop(SoundBlock& out) {
        const size_t read = mRead.load(std::memory_order_relaxed);
        if (read == mWrite.load(std::memory_order_acquire)) {
            return false;
        }
        const SoundBlock& slot = mBlocks[read];
        out.time = slot.time;
        out.rate = slot.rate;
        out.frames = slot.frames;
        std::memcpy(out.samples, slot.samples,
                    static_cast<size_t>(slot.frames) * kAudioChannels * sizeof(int16_t));
        mRead.store((read + 1) & kMask, std::memory_order_release);
        return true;
    }

    bool empty() const {
        return mRead.load(std::memory_order_acquire) == mWrite.load(std::memory_order_acquire);
    }

    uint32_t dropped() const { return mDropped.load(std::memory_order_relaxed); }

private:
    static constexpr size_t kMask = kSoundRingCapacity - 1;

    std::vector<SoundBlock> mBlocks;
    std::atomic<size_t> mWrite{0};
    std::atomic<size_t> mRead{0};
    std::atomic<uint32_t> mDropped{0};
};

} // namespace recording
} // namespace monado
