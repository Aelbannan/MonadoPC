// The times of pictures and sound in a video: src/monado/recording/timeline.hpp

#include "../../src/monado/recording/audio_ring.hpp"
#include "../../src/monado/recording/timeline.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

using namespace monado::recording;

namespace {

constexpr double PERIOD = monado::RETRACE_PERIOD;

// Pictures that come `every` so many retraces, a few milliseconds early or late, still get even times.
void testPicturesAreEven(int every, double phase) {
    VideoTimeline timeline;
    CHECK(timeline.place(0) == 0);
    int64_t last = 0;
    std::srand(1);
    for (int i = 1; i < 20000; i++) {
        const double jitter = (std::rand() / static_cast<double>(RAND_MAX) - 0.5) * 6e6;
        const auto time = timeline.place(std::llround((i * every + phase) * PERIOD + jitter));
        CHECK(time.has_value());
        if (i > 1) {
            CHECK(std::abs(static_cast<double>(*time - last) - every * PERIOD) < 2.0);
        }
        last = *time;
    }
}

// Too many pictures are left out, and the rest stay in time and in order.
void testFastGame() {
    VideoTimeline timeline;
    int64_t last = -1;
    int kept = 0;
    for (int i = 0; i < 2000; i++) {
        const int64_t now = std::llround(i * PERIOD / 4);
        if (const auto time = timeline.place(now)) {
            CHECK(*time > last);
            CHECK(std::abs(static_cast<double>(*time - now)) < PERIOD);
            last = *time;
            kept++;
        }
    }
    CHECK(kept >= 499 && kept <= 502);
}

void testPause() {
    VideoTimeline timeline;
    timeline.place(0);
    timeline.place(std::llround(PERIOD));
    const auto time = timeline.place(5000000000);
    CHECK(time && std::abs(static_cast<double>(*time - 5000000000)) < PERIOD);
}

// How far the sound is off after an hour with a device that is too fast or slow by `drift`.
void testSoundDrift(double drift) {
    AudioTimeline timeline(32000);
    double played = 0.0;
    double worst = 0.0;
    for (int i = 0; i < 1200000; i++) {
        const double now = i * 0.003 * (1.0 + drift);
        const AudioTimeline::Step step = timeline.place(std::llround(now * 1e9), 96);
        CHECK(!step.skip && step.silence == 0);
        CHECK(std::abs(step.speed - 1.0) <= 0.002);
        worst = std::max(worst, std::abs(played - now));
        played += 96 / (32000 * step.speed);
    }
    CHECK(worst < 0.02);
}

void testSoundGap() {
    AudioTimeline timeline(32000);
    AudioTimeline::Step step = timeline.place(50000000, 96); // begins after the pictures
    CHECK(step.silence == 1600 && !step.skip);
    step = timeline.place(2053000000, 96); // 2 s without sound
    CHECK(std::abs(step.silence - 64000) <= 1);
    CHECK(timeline.place(1000000000, 96).skip); // cannot go back
    step = timeline.place(2056000000, 96);
    CHECK(step.silence == 0 && !step.skip);
}

void testSoundRingBuffer() {
    SoundRingBuffer ring;
    ring.prepare();
    CHECK(ring.empty());
    CHECK(ring.dropped() == 0);

    // Push and pop basic block, verifying sample contents and timestamps.
    int16_t in[96 * kAudioChannels];
    for (int i = 0; i < 96 * kAudioChannels; i++) {
        in[i] = static_cast<int16_t>(i - 50);
    }
    CHECK(ring.push(in, 96, 32000, 123456));
    CHECK(!ring.empty());
    SoundBlock out;
    CHECK(ring.pop(out));
    CHECK(ring.empty());
    CHECK(out.time == 123456 && out.rate == 32000 && out.frames == 96);
    for (int i = 0; i < 96 * kAudioChannels; i++) {
        CHECK_NOTE(out.samples[i] == in[i], "sample " + std::to_string(i));
    }

    // Large push splits into kMaxAudioBlockFrames chunks with monotonically advancing timestamps.
    const int bigFrames = kMaxAudioBlockFrames * 2 + 10;
    std::vector<int16_t> big(static_cast<size_t>(bigFrames) * kAudioChannels);
    for (size_t i = 0; i < big.size(); i++) {
        big[i] = static_cast<int16_t>(i & 0x7FFF);
    }
    CHECK(ring.push(big.data(), bigFrames, 32000, 1000000));
    int totalFrames = 0;
    int64_t prevTime = -1;
    while (ring.pop(out)) {
        CHECK(out.time > prevTime);
        prevTime = out.time;
        totalFrames += out.frames;
    }
    CHECK(totalFrames == bigFrames);

    // Filling past capacity tracks dropped blocks without crashing or corrupting earlier data.
    ring.reset();
    const size_t maxUsable = kSoundRingCapacity - 1;
    for (size_t i = 0; i < maxUsable; i++) {
        in[0] = static_cast<int16_t>(i);
        CHECK(ring.push(in, 96, 32000, static_cast<int64_t>(i) * 3000000));
    }
    CHECK(ring.dropped() == 0);
    CHECK(!ring.push(in, 96, 32000, 999999999));
    CHECK(!ring.push(in, 96, 32000, 999999999));
    CHECK(ring.dropped() == 2);

    // Wrap-around after draining works cleanly.
    size_t popped = 0;
    while (ring.pop(out)) {
        CHECK_NOTE(out.samples[0] == static_cast<int16_t>(popped), "wrap " + std::to_string(popped));
        popped++;
    }
    CHECK(popped == maxUsable);
    CHECK(ring.push(in, 96, 32000, 42));
    CHECK(ring.pop(out) && out.time == 42);

    ring.reset();
    CHECK(ring.empty() && ring.dropped() == 0);
}

} // namespace

int main() {
    testPicturesAreEven(1, 0.0);
    testPicturesAreEven(1, 0.5);
    testPicturesAreEven(2, 0.0);
    testPicturesAreEven(2, 0.5);
    testFastGame();
    testPause();
    testSoundDrift(0.0);
    testSoundDrift(0.0002);
    testSoundDrift(-0.0002);
    testSoundGap();
    testSoundRingBuffer();
    return test::finish("test_recording_timeline");
}
