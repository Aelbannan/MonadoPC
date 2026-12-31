// Enhanced mode locked camera math & save serialization (include/monado/camera_lock.hpp).

#include "test_support.hpp"

#include "monado/camera_lock.hpp"
#include "monado/save/enhanced_save.hpp"

#include <cmath>
#include <vector>

namespace cam = monado::camera_lock;
namespace save = monado::save;

namespace {

void testNudge() {
    cam::Nudge n;
    CHECK(n.yaw == 0.0f && n.pitch == 0.0f && n.holdFrames == 0.0f);

    // Input accumulates and clamps to limits, resetting the hold timer.
    cam::updateNudge(n, 0.25f, -0.15f);
    CHECK(std::fabs(n.yaw - 0.25f) < 1e-5f);
    CHECK(std::fabs(n.pitch + 0.15f) < 1e-5f);
    CHECK(n.holdFrames == cam::kNudgeHoldFrames);

    cam::updateNudge(n, 5.0f, -5.0f);
    CHECK(std::fabs(n.yaw - cam::kMaxNudgeYaw) < 1e-5f);
    CHECK(std::fabs(n.pitch + cam::kMaxNudgePitch) < 1e-5f);

    // While holdFrames > 0, no input keeps the nudge steady.
    const float heldYaw = n.yaw;
    cam::updateNudge(n, 0.0f, 0.0f, 5.0f);
    CHECK(n.yaw == heldYaw);
    CHECK(n.holdFrames == cam::kNudgeHoldFrames - 5.0f);

    // Exhaust holdFrames, then verify exponential decay back to zero.
    cam::updateNudge(n, 0.0f, 0.0f, cam::kNudgeHoldFrames);
    CHECK(n.holdFrames == 0.0f);
    cam::updateNudge(n, 0.0f, 0.0f, 1.0f);
    CHECK(n.yaw < heldYaw && n.yaw > 0.0f);

    for (int i = 0; i < 120; ++i) {
        cam::updateNudge(n, 0.0f, 0.0f, 1.0f);
    }
    CHECK(n.yaw == 0.0f && n.pitch == 0.0f);

    // Faster recenterScale shortens the hold and decays faster than slower recenterScale.
    cam::Nudge fast, slow;
    cam::updateNudge(fast, 0.5f, 0.0f, 1.0f, 2.0f);
    cam::updateNudge(slow, 0.5f, 0.0f, 1.0f, 0.5f);
    CHECK(fast.holdFrames < slow.holdFrames);
    for (int i = 0; i < 20; ++i) {
        cam::updateNudge(fast, 0.0f, 0.0f, 1.0f, 2.0f);
        cam::updateNudge(slow, 0.0f, 0.0f, 1.0f, 0.5f);
    }
    CHECK(fast.yaw < slow.yaw);
}

void testLockedPitch() {
    const float defaultPitch = 0.1309f; // ~7.5 deg
    const float minPitch = -0.6981f;    // -40 deg
    const float maxPitch = 1.2217f;     // +70 deg

    // Level target -> default pitch.
    const float level = cam::computeLockedPitch(defaultPitch, 0.0f, 10.0f, minPitch, maxPitch);
    CHECK(std::fabs(level - defaultPitch) < 1e-5f);

    // Higher (flying) target -> smaller/more negative pitch (camera tilts up).
    const float high = cam::computeLockedPitch(defaultPitch, 8.0f, 8.0f, minPitch, maxPitch);
    CHECK(high < level);

    // Lower target -> larger/more positive pitch (camera tilts down).
    const float low = cam::computeLockedPitch(defaultPitch, -8.0f, 8.0f, minPitch, maxPitch);
    CHECK(low > level);

    // Extreme elevation clamps cleanly.
    const float veryHigh = cam::computeLockedPitch(defaultPitch, 100.0f, 1.0f, minPitch, maxPitch);
    const float veryLow = cam::computeLockedPitch(defaultPitch, -100.0f, 1.0f, minPitch, maxPitch);
    CHECK(veryHigh >= minPitch && veryLow <= maxPitch);
}

void testSavePersistence() {
    cam::State empty;
    CHECK(cam::isEmpty(empty));

    cam::State p1Only;
    p1Only.enabled = {true, false};
    CHECK(!cam::isEmpty(p1Only));

    cam::State p2Only;
    p2Only.enabled = {false, true};
    CHECK(!cam::isEmpty(p2Only));

    cam::State read;
    CHECK(save::parseCameraLockJson(save::writeCameraLockJson(p1Only), read));
    CHECK(read == p1Only);

    CHECK(save::parseCameraLockJson(save::writeCameraLockJson(p2Only), read));
    CHECK(read == p2Only);

    CHECK(!save::parseCameraLockJson("not-json", read));
    CHECK(!save::parseCameraLockJson("[-1,0]", read));

    // Full Enhanced save container round-trip with P2 only locked (coop persistence).
    std::vector<u8> image(save::enhanced::kImageSize, 0);
    image[12] = 0x00;
    image[13] = 0x07;
    image[14] = 0x00;
    image[15] = 0x02;
    static save::SaveExtras writeExtras;
    writeExtras = save::SaveExtras();
    writeExtras.cameraLock = p2Only;
    const std::string encoded = save::enhanced::encode(image.data(), writeExtras, "profile-coop");
    CHECK(!encoded.empty());

    std::vector<u8> outImage(save::enhanced::kImageSize, 0);
    static save::SaveExtras readExtras;
    readExtras = save::SaveExtras();
    CHECK(save::enhanced::decode(reinterpret_cast<const u8*>(encoded.data()), encoded.size(), outImage.data(),
                                 &readExtras) == save::enhanced::Status::Ok);
    CHECK(readExtras.cameraLock == p2Only);
}

} // namespace

int main() {
    testNudge();
    testLockedPitch();
    testSavePersistence();
    return test::finish("test_camera_lock");
}
