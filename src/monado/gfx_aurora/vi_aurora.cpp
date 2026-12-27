// VI on an Aurora window: a virtual display that retraces 59.94 times a second.
//
// An Aurora frame is open whenever the game runs, because its graphics commands
// need one. Each retrace ends that frame, which shows the last GXCopyDisp in the
// window, handles the window's events, and opens the next one. Only the thread
// that called start() makes retraces happen, inside VI functions.
//
// MONADO_AURORA_FRAMES=N (N > 0) ends the process with exit code 0 after N Aurora
// frames, so that automated smoke tests terminate. It waits for a pending screenshot.
//
// MONADO_FAST_FORWARD=1 makes retraces happen without waiting for their time, for tests.
// So does the setting fps_mode = uncapped.
//
// With MONADO_HAS_TEST_RPC a client can also stop the game between two frames: see test_rpc.hpp.

// First: the SDK headers would include it inside extern "C"
#include <types.h>

#include <revolution/OS.h>
#include <revolution/VI.h>

#include <monado/config.hpp>

#include "../ui/monado_ui.hpp"
#include "aurora_host.hpp"
#include "input_aurora.hpp"
#include "screenshot.hpp"
#include "vi_aurora.hpp"

#ifdef MONADO_HAS_TEST_RPC
#include "../test_rpc/test_rpc.hpp"
#include <kyoshin/cf/TestJump.hpp>
#include <monolib/scn/CScnNw4r.hpp>
#include <monolib/scn/CScnRootNw4r.hpp>
#include <monolib/util/MemManager.hpp>
#include <kyoshin/cf/CfGameManager.hpp>
#include <kyoshin/cf/CfObjectManager.hpp>
#include <kyoshin/cf/object/CfObject.hpp>
#include <kyoshin/cf/CfGameManagerData.hpp>
#include "kyoshin/CTaskGame.hpp"
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace host = monado::aurora_host;

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::nanoseconds kRetracePeriod{1000000000LL * 1001 / 60000};

// After this many VIGetRetraceCount calls in a row the caller is taken to wait
// for a retrace in a loop, as CDeviceVI::endFrame does, and sleeps until then.
constexpr u32 kPollsBeforeSleep = 64;

// How many frames later than MONADO_AURORA_FRAMES the game may end for a screenshot.
constexpr u32 kMaxScreenshotFrames = 60;

// How long other threads wait for a retrace before they go on without one. They
// must not hang while the display thread is busy or waits for them to end.
constexpr std::chrono::milliseconds kMaxWait{17};

struct RetraceSignal {
    std::mutex mutex;
    std::condition_variable condition;
};

RetraceSignal& retraceSignal() {
    // Never destroyed: threads still wait on it while the process exits
    static RetraceSignal& signal = *new RetraceSignal;
    return signal;
}

std::atomic<std::thread::id> s_displayThread{};
std::atomic<s32> s_retraceCount{0};
std::atomic<VIRetraceCallback> s_preCallback{nullptr};
std::atomic<VIRetraceCallback> s_postCallback{nullptr};
std::atomic<VIScanMode> s_scanMode{VI_SCANMODE_PROG};
std::atomic<bool> s_black{false};

// Only for the display thread
Clock::time_point s_nextRetrace;
bool s_inRetrace = false;
bool s_copyPending = false;
u32 s_polls = 0;
u32 s_frames = 0;
u32 s_displayCopies = 0;

bool isDisplayThread() {
    return s_displayThread.load() == std::this_thread::get_id();
}

u32 frameLimit() {
    static const u32 limit = [] {
        const char* env = std::getenv("MONADO_AURORA_FRAMES");
        const long value = env != nullptr ? std::strtol(env, nullptr, 10) : 0;
        return value > 0 && value <= INT32_MAX ? static_cast<u32>(value) : 0;
    }();
    return limit;
}

bool isFastForward() {
    static const bool enabled = [] {
        const char* env = std::getenv("MONADO_FAST_FORWARD");
        return env != nullptr && env[0] == '1';
    }();
    return enabled || monado::config::get().fpsMode == monado::config::FpsMode::Uncapped;
}

[[noreturn]] void quit(const char* reason) {
    std::printf("[monado] %s: %u Aurora frames, %u display copies, %d retraces\n", reason, s_frames,
                s_displayCopies, s_retraceCount.load());
    host::shutdownAndExit(0);
}

#ifdef MONADO_HAS_TEST_RPC
monado::test_rpc::GameState getGameState() {
    monado::test_rpc::GameState state;
    if (const CTaskGame* game = CTaskGame::getInstance()) {
        state.running = true;
        state.bootFrames = game->mBootFrames;
        state.titleMenu = game->mMenuTitle != nullptr;
        state.missionRunning = game->mFlags.test(CTaskGame::FLAG_MISSION_RUNNING);
        if (state.missionRunning) {
            state.map = game->mMapId;
            state.mapArea = game->mMapSub;
            state.mission = game->mMissionName.c_str();
        }
    }
    state.fieldMap = gmMapId;
    state.fieldArea = gmAreaId;
    if (state.missionRunning) {
        const auto countReady = [](reslist<cf::CfObject*>& list) {
            uint32_t count = 0;
            for (cf::CfObject* object : list) {
                count += object->isReady() ? 1 : 0;
            }
            return count;
        };
        state.enemies = getEneObjList()->size();
        state.enemiesReady = countReady(*getEneObjList());
        state.npcsReady = countReady(*getNpcObjList());
        state.inBattle = cf::CfGameManager::isInBattle();
        const auto getFree = [](u32 handle) { return mtl::MemManager::getMaxAllocSize(handle) / 1024; };
        state.freeMemory[0] = getFree(mtl::MemManager::getHandleMEM1());
        state.freeMemory[1] = getFree(mtl::MemManager::getHandleMEM2());
        const auto* root = static_cast<CScnRootNw4r*>(CTaskGame::getInstance()->getScene()->getRoot());
        for (u32 i = 0; i < 4; i++) {
            state.freeMemory[2 + i] = getFree(root->getMemHandle(i));
        }
    }
    return state;
}

void startJump(const monado::test_rpc::Jump& jump) {
    cf::test_jump::request(jump.map, jump.area,
                           ml::CVec3(jump.position[0], jump.position[1], jump.position[2]), jump.yaw);
}

bool hasArrived(std::string& obstacle) {
    if (cf::test_jump::getState() == cf::test_jump::State::Arrived) {
        return true;
    }
    obstacle = cf::test_jump::getObstacle();
    if (obstacle.empty()) {
        obstacle = "the game";
    }
    return false;
}
#endif

void openFrame() {
    monado::input_aurora::update(s_frames);
    for (;;) {
        host::setVsyncAllowed(!isFastForward());
        if (!host::pollEvents()) {
            quit("window closed");
        }
        if (host::beginFrame()) {
            return;
        }
        // Nothing to draw to for now. The game stands still meanwhile.
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void closeFrame() {
    host::setBlack(s_black);
    host::endFrame();
    s_frames++;
    s_copyPending = false;
}

void retrace() {
    s_polls = 0;
    s_inRetrace = true;

    closeFrame();
    monado::screenshot::update();
    host::saveScreenshots();
    const bool awaitsScreenshot =
        monado::screenshot::isPending() && s_frames < frameLimit() + kMaxScreenshotFrames;
    if (frameLimit() != 0 && s_frames >= frameLimit() && !awaitsScreenshot) {
        quit("MONADO_AURORA_FRAMES reached");
    }
#ifdef MONADO_HAS_TEST_RPC
    if (!monado::test_rpc::onFrame(s_frames, s_displayCopies, s_black)) {
        monado::test_rpc::shutdown();
        quit("ended by the test RPC client or the window");
    }
#endif
    openFrame();

    // Missed retraces are dropped, not made up for
    s_nextRetrace += kRetracePeriod;
    const Clock::time_point now = Clock::now();
    // A fast game must not get ahead of the clock either: it would have to wait for all of that time
    // once the setting changes back
    if (s_nextRetrace < now || isFastForward()) {
        s_nextRetrace = now + kRetracePeriod;
    }

    // The callbacks run as interrupt handlers on the Wii
    const BOOL enabled = OSDisableInterrupts();
    s32 count;
    {
        std::lock_guard<std::mutex> lock(retraceSignal().mutex);
        count = ++s_retraceCount;
    }
    if (VIRetraceCallback callback = s_preCallback) {
        callback(static_cast<u32>(count));
    }
    if (VIRetraceCallback callback = s_postCallback) {
        callback(static_cast<u32>(count));
    }
    OSRestoreInterrupts(enabled);

    retraceSignal().condition.notify_all();
    s_inRetrace = false;
}

void waitAndRetrace() {
    if (!isFastForward()) {
        std::this_thread::sleep_until(s_nextRetrace);
    }
    retrace();
}

void awaitRetrace() {
    const s32 start = s_retraceCount;
    {
        RetraceSignal& signal = retraceSignal();
        std::unique_lock<std::mutex> lock(signal.mutex);
        signal.condition.wait_for(lock, kMaxWait, [&] { return s_retraceCount != start; });
    }
    // A thread that was suspended or cancelled meanwhile stops here
    OSRestoreInterrupts(OSDisableInterrupts());
}

} // namespace

void monado::vi_aurora::start() {
    s_displayThread = std::this_thread::get_id();
    s_nextRetrace = Clock::now() + kRetracePeriod;
#ifdef MONADO_HAS_TEST_RPC
    monado::test_rpc::setGame({&getGameState, &startJump, &hasArrived, &cf::test_jump::cancel});
#endif
    openFrame();
}

void monado::vi_aurora::stop() {
    closeFrame();
}

void monado::vi_aurora::beforeDisplayCopy() {
    host::setBlack(s_black);
    host::setScreenshotFrame(s_frames, frameLimit());
}

void monado::vi_aurora::noteDisplayCopy() {
    s_copyPending = true;
    s_displayCopies++;
    monado::ui::noteGameFrame();
}

extern "C" {

void VIInit(void) {}

VIRetraceCallback VISetPreRetraceCallback(VIRetraceCallback callback) {
    return s_preCallback.exchange(callback);
}

VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback callback) {
    return s_postCallback.exchange(callback);
}

void VIWaitForRetrace(void) {
    if (!isDisplayThread()) {
        awaitRetrace();
    } else if (!s_inRetrace) {
        waitAndRetrace();
    }
}

s32 VIGetRetraceCount(void) {
    if (isDisplayThread() && !s_inRetrace) {
        if (Clock::now() >= s_nextRetrace) {
            retrace();
        } else if (++s_polls >= kPollsBeforeSleep) {
            waitAndRetrace();
        }
    }
    return s_retraceCount;
}

void VIConfigure(const GXRenderModeObj* rmo) {
    s_scanMode = static_cast<VIScanMode>(VI_TVMODE_SCANMODE(rmo->viTVmode));
    host::configureVideo(rmo);
}

// Does not wait on the Wii. Here it does when the game has finished a frame, since
// it runs without waiting for retraces while it boots and would otherwise put any
// number of frames into one Aurora frame, whose buffers have a fixed size.
void VIFlush(void) {
    if (!isDisplayThread() || s_inRetrace) {
        return;
    }
    s_polls = 0;
    if (s_copyPending) {
        waitAndRetrace();
    } else if (Clock::now() >= s_nextRetrace) {
        retrace();
    }
}

// Aurora has one frame buffer, which the last GXCopyDisp went to.
void VISetNextFrameBuffer(void*) {}
// Any thread may call it. Takes effect with the next retrace, as on the Wii, where the frame buffer
// also keeps its picture meanwhile.
void VISetBlack(BOOL black) { s_black = black != FALSE; }

u32 VIGetNextField(void) {
    return static_cast<u32>(s_retraceCount + 1) & 1;
}

// Progressive until VIConfigure selects something else, to match the DTV status
VIScanMode VIGetScanMode(void) {
    return s_scanMode;
}

} // extern "C"
