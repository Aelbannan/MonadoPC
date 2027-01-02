// See recorder.hpp.

#include "recorder.hpp"

#include "../audio/audio_output.hpp"
#include "../util/crash_report.hpp"
#include "audio_ring.hpp"
#include "timeline.hpp"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_error.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace monado {
namespace recording {
namespace {

using Clock = std::chrono::steady_clock;

struct Picture {
    VideoFrame frame;
    void (*release)(uint32_t slot);
    uint32_t slot;
};

struct Shared {
    std::mutex mutex;
    std::condition_variable wake; // of the encoder's thread
    std::condition_variable changed; // for the functions that wait for it
    // Protected by the mutex
    Status status;
    std::deque<Picture> pictures;
    bool stopping = false;
    bool held = false; // endTime is set, only late pictures still come
    int64_t endTime = 0;
    std::string failure; // from fail()
    uint32_t pending = 0; // pictures that are not released yet

    SoundRingBuffer soundRing; // lock-free SPSC between audio thread and encoder thread
    std::atomic<bool> ready{false}; // the encoder waits for pictures
    std::atomic<bool> acceptingAudio{false}; // false once stopping/held/idle
    std::atomic<int> audioInFlight{0}; // active takeSound() invocations
    std::atomic<int64_t> startTime{0}; // of the clock, or 0 before the first picture
    std::atomic<uint32_t> session{0};
};

// Never destroyed: the audio thread still uses it while the process exits.
Shared& shared() {
    static Shared& s = *new Shared;
    return s;
}

// Only for the thread that runs the window
std::thread s_thread;
TimeSource s_timeSource = TimeSource::Clock;
std::optional<uint32_t> s_firstFrame; // with TimeSource::Frames
int64_t s_lastPlaced = -1;            // likewise
VideoTimeline s_videoTimeline;

int64_t getNow() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

// On the real-time audio thread: lock-free and allocation-free.
void takeSound(const int16_t* samples, int frames, int rate, int64_t delay) {
    Shared& s = shared();
    s.audioInFlight.fetch_add(1, std::memory_order_seq_cst);
    struct InFlightGuard {
        std::atomic<int>& count;
        ~InFlightGuard() { count.fetch_sub(1, std::memory_order_release); }
    } guard{s.audioInFlight};

    if (!s.ready.load(std::memory_order_acquire) || !s.acceptingAudio.load(std::memory_order_seq_cst)) {
        return;
    }
    const int64_t start = s.startTime.load(std::memory_order_acquire);
    if (start == 0) {
        return;
    }
    const int64_t time = getNow() + delay - start;
    if (time < 0) {
        return;
    }
    s.soundRing.push(samples, frames, rate, time);
    s.wake.notify_one();
}

// Unregisters the audio tap and waits until any in-flight takeSound() callback has exited.
void stopAudioTap(Shared& s) {
    s.acceptingAudio.store(false, std::memory_order_seq_cst);
    audio::setOutputTap(nullptr);
    while (s.audioInFlight.load(std::memory_order_seq_cst) > 0) {
        std::this_thread::yield();
    }
}

// Brings the sound of the game to the rate of the encoder and in time with the pictures.
class SoundConverter {
public:
    ~SoundConverter() { SDL_DestroyAudioStream(mStream); }

    bool add(Encoder& encoder, const SoundBlock& sound, std::string& error) {
        if (mStream == nullptr) {
            const SDL_AudioSpec from = {SDL_AUDIO_S16, kAudioChannels, sound.rate};
            const SDL_AudioSpec to = {SDL_AUDIO_S16, kAudioChannels, kAudioRate};
            mStream = SDL_CreateAudioStream(&from, &to);
            if (mStream == nullptr) {
                error = SDL_GetError();
                return false;
            }
            mTimeline.emplace(sound.rate);
        }
        const AudioTimeline::Step step = mTimeline->place(sound.time, sound.frames);
        if (step.skip) {
            return true;
        }
        SDL_SetAudioStreamFrequencyRatio(mStream, static_cast<float>(step.speed));
        // In pieces: a stopped game can leave a long gap
        std::vector<int16_t> silence;
        for (int left = step.silence; left > 0; left -= sound.rate) {
            silence.assign(static_cast<size_t>(std::min(left, sound.rate)) * kAudioChannels, 0);
            if (!put(silence.data(), silence.size(), error) || !take(encoder, error)) {
                return false;
            }
        }
        return put(sound.samples, static_cast<size_t>(sound.frames) * kAudioChannels, error) && take(encoder, error);
    }

    bool finish(Encoder& encoder, std::string& error) {
        if (mStream == nullptr) {
            return true;
        }
        SDL_FlushAudioStream(mStream);
        return take(encoder, error, true);
    }

private:
    // Enough for the encoder not to be called for every 3 ms
    static constexpr int kBlockFrames = 1024;

    bool put(const int16_t* samples, size_t count, std::string& error) {
        if (!SDL_PutAudioStreamData(mStream, samples, static_cast<int>(count * sizeof(int16_t)))) {
            error = SDL_GetError();
            return false;
        }
        return true;
    }

    bool take(Encoder& encoder, std::string& error, bool all = false) {
        int16_t block[kBlockFrames * kAudioChannels];
        const int frameBytes = kAudioChannels * static_cast<int>(sizeof(int16_t));
        while (SDL_GetAudioStreamAvailable(mStream) >= (all ? frameBytes : static_cast<int>(sizeof(block)))) {
            const int bytes = SDL_GetAudioStreamData(mStream, block, sizeof(block));
            if (bytes <= 0) {
                error = SDL_GetError();
                return false;
            }
            if (!encoder.addAudio(block, static_cast<uint32_t>(bytes / frameBytes), error)) {
                return false;
            }
        }
        return true;
    }

    SDL_AudioStream* mStream = nullptr;
    std::optional<AudioTimeline> mTimeline;
};

void release(const Picture& picture) {
    picture.release(picture.slot);
    Shared& s = shared();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.pending--;
    }
    s.changed.notify_all();
}

// Until stop() or an error. The result is the error, or empty.
std::string encode(const Options& options) {
    Shared& s = shared();
    std::string error;
    const std::unique_ptr<Encoder> encoder = createEncoder();
    if (encoder == nullptr) {
        return "there is no encoder for this system";
    }
    std::error_code ignored; // the encoder reports what it cannot write
    std::filesystem::remove(std::filesystem::u8path(options.path), ignored);
    if (!encoder->start(options.path, options.settings, error)) {
        return error;
    }
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.ready.store(true, std::memory_order_release);
    }
    s.changed.notify_all();

    SoundConverter converter;
    SoundBlock sound;
    int64_t lastPicture = -1;
    for (;;) {
        std::deque<Picture> pictures;
        {
            std::unique_lock<std::mutex> lock(s.mutex);
            // Bounded wait prevents any lost-wakeup race since takeSound() pushes lock-free.
            s.wake.wait_for(lock, std::chrono::milliseconds(10),
                            [&] { return s.stopping || !s.pictures.empty() || !s.soundRing.empty(); });
            pictures.swap(s.pictures);
            if (pictures.empty() && s.soundRing.empty()) {
                if (s.stopping) {
                    break; // stopping, and nothing is left
                }
                continue;
            }
        }
        for (const Picture& picture : pictures) {
            if (error.empty()) {
                if (encoder->addVideo(picture.frame, error)) {
                    lastPicture = picture.frame.time;
                    std::lock_guard<std::mutex> lock(s.mutex);
                    s.status.pictures++;
                } else if (error.empty()) {
                    error = "the encoder does not take a picture";
                }
            }
            release(picture);
        }
        while (s.soundRing.pop(sound)) {
            if (error.empty()) {
                converter.add(*encoder, sound, error);
            }
        }
        if (!error.empty()) {
            return error;
        }
    }
    int64_t endTime;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!s.failure.empty()) {
            return s.failure;
        }
        if (lastPicture < 0) {
            return "the game did not draw a picture";
        }
        // The last one can be placed a little later than now
        endTime = std::max(s.endTime, lastPicture + RETRACE_PERIOD_NS);
        s.status.seconds = static_cast<double>(endTime) / 1e9;
    }
    if (converter.finish(*encoder, error)) {
        encoder->finish(endTime, error);
    }
    return error;
}

void run(const Options& options) {
    monado::crash_report::installThreadStack();
    const std::string& path = options.path;
    const std::string error = encode(options);
    std::error_code ignored;
    const uintmax_t size = std::filesystem::file_size(std::filesystem::u8path(path), ignored);

    Shared& s = shared();
    s.ready.store(false, std::memory_order_release);
    stopAudioTap(s);
    std::deque<Picture> late;
    uint32_t dropped;
    uint32_t droppedAudio;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.stopping = true; // takes nothing more
        late.swap(s.pictures);
        dropped = s.status.dropped;
        droppedAudio = s.soundRing.dropped();
        s.status.droppedAudio = droppedAudio;
        s.status.savedPath = error.empty() ? path : "";
        s.status.error = error;
        s.status.fileSize = error.empty() && !ignored ? size : 0;
        s.status.ended++;
        s.status.state = State::Idle;
    }
    for (const Picture& picture : late) {
        release(picture);
    }
    s.changed.notify_all();
    if (error.empty()) {
        if (droppedAudio != 0) {
            std::printf("[recording] %s, %u pictures lost, %u audio blocks lost\n", path.c_str(), dropped,
                        droppedAudio);
        } else {
            std::printf("[recording] %s, %u pictures lost\n", path.c_str(), dropped);
        }
    } else {
        std::fprintf(stderr, "[recording] %s: %s\n", path.c_str(), error.c_str());
    }
}

} // namespace

bool isSupported() { return getEncoderLimits().maxWidth != 0; }

Status getStatus() {
    Shared& s = shared();
    const int64_t start = s.startTime.load(std::memory_order_acquire);
    std::lock_guard<std::mutex> lock(s.mutex);
    Status status = s.status;
    if (status.state != State::Idle) {
        status.droppedAudio = s.soundRing.dropped();
    }
    if (status.state == State::Recording && status.timeSource == TimeSource::Clock && start != 0) {
        status.seconds = static_cast<double>(getNow() - start) / 1e9;
    }
    return status;
}

bool start(const Options& options) {
    Shared& s = shared();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.status.state != State::Idle) {
            return false;
        }
    }
    if (s_thread.joinable()) {
        s_thread.join(); // it has ended, or is about to
    }
    stopAudioTap(s);
    s_videoTimeline = {};
    s_timeSource = options.timeSource;
    s_firstFrame.reset();
    s_lastPlaced = -1;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        const uint32_t ended = s.status.ended;
        s.status = {};
        s.status.ended = ended;
        s.status.state = State::Recording;
        s.status.timeSource = options.timeSource;
        s.status.path = options.path;
        s.status.width = options.settings.width;
        s.status.height = options.settings.height;
        s.soundRing.prepare();
        s.soundRing.reset();
        s.failure.clear();
        s.stopping = false;
        s.held = false;
        s.endTime = 0;
        s.startTime.store(0, std::memory_order_release);
        s.acceptingAudio.store(options.settings.audioBitRate != 0, std::memory_order_release);
        s.session.fetch_add(1, std::memory_order_acq_rel);
    }
    audio::setOutputTap(options.settings.audioBitRate != 0 ? &takeSound : nullptr);
    s_thread = std::thread(run, options);
    return true;
}

void hold(uint32_t frame) {
    Shared& s = shared();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.status.state != State::Recording || s.held) {
            return;
        }
        s.held = true;
        s.acceptingAudio.store(false, std::memory_order_seq_cst);
        const int64_t start = s.startTime.load(std::memory_order_acquire);
        if (s_timeSource == TimeSource::Frames) {
            s.endTime = s_firstFrame ? std::llround((frame - *s_firstFrame) * RETRACE_PERIOD) : 0;
        } else {
            s.endTime = start != 0 ? getNow() - start : 0;
        }
    }
    stopAudioTap(s);
}

void stop(uint32_t frame) {
    hold(frame);
    Shared& s = shared();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.status.state != State::Recording) {
            return;
        }
        s.acceptingAudio.store(false, std::memory_order_seq_cst);
        s.stopping = true;
        s.status.state = State::Saving;
    }
    s.wake.notify_one();
}

void shutdown(uint32_t frame) {
    stop(frame);
    if (s_thread.joinable()) {
        s_thread.join();
    }
}

void awaitStart() {
    Shared& s = shared();
    std::unique_lock<std::mutex> lock(s.mutex);
    s.changed.wait(lock, [&] { return s.status.state != State::Recording || s.ready.load(); });
}

void awaitEnd() {
    Shared& s = shared();
    std::unique_lock<std::mutex> lock(s.mutex);
    s.changed.wait(lock, [&] { return s.status.state != State::Saving; });
}

void awaitEncoder() {
    if (s_timeSource != TimeSource::Frames) {
        return;
    }
    // Leaves room for the pictures that the GPU still has. The encoder gives up by itself if it hangs.
    Shared& s = shared();
    std::unique_lock<std::mutex> lock(s.mutex);
    s.changed.wait(lock, [&] { return s.status.state != State::Recording || s.pending <= 1; });
}

void fail(const std::string& error) {
    Shared& s = shared();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.status.state != State::Recording) {
            return;
        }
        s.acceptingAudio.store(false, std::memory_order_seq_cst);
        s.failure = error;
        s.stopping = true;
        s.status.state = State::Saving;
    }
    stopAudioTap(s);
    s.wake.notify_one();
}

bool wantsVideo() {
    Shared& s = shared();
    if (!s.ready.load(std::memory_order_acquire)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(s.mutex);
    return s.status.state == State::Recording && !s.stopping && !s.held;
}

std::optional<int64_t> placeVideo(uint32_t frame) {
    if (!wantsVideo()) {
        return std::nullopt;
    }
    Shared& s = shared();
    if (s_timeSource == TimeSource::Frames) {
        s_firstFrame = s_firstFrame.value_or(frame);
        const int64_t time = std::llround((frame - *s_firstFrame) * RETRACE_PERIOD);
        if (time <= s_lastPlaced) {
            return std::nullopt; // a second picture before the retrace is not shown
        }
        s_lastPlaced = time;
        std::lock_guard<std::mutex> lock(s.mutex);
        s.status.seconds = static_cast<double>(time) / 1e9;
        return time;
    }
    const int64_t now = getNow();
    if (s.startTime.load(std::memory_order_acquire) == 0) {
        s.startTime.store(now, std::memory_order_release);
    }
    return s_videoTimeline.place(now - s.startTime.load(std::memory_order_acquire));
}

void noteDropped() {
    std::lock_guard<std::mutex> lock(shared().mutex);
    shared().status.dropped++;
}

uint32_t getSession() { return shared().session.load(std::memory_order_acquire); }

void addVideo(uint32_t session, const VideoFrame& frame, void (*release)(uint32_t slot), uint32_t slot) {
    Shared& s = shared();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (session == s.session.load(std::memory_order_acquire) && !s.stopping) {
            s.pictures.push_back({frame, release, slot});
            s.pending++;
            slot = UINT32_MAX;
        }
    }
    if (slot != UINT32_MAX) {
        release(slot);
    } else {
        s.wake.notify_one();
    }
}

} // namespace recording
} // namespace monado
