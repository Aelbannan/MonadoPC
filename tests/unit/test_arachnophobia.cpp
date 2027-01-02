// Arachnophobia mode target matching, leg node classification, config/settings wiring, and SlimeMotion.

#include "monado/arachnophobia.hpp"
#include "monado/config.hpp"
#include "monado/profiles.hpp"
#include "monado/shared_settings.hpp"
#include "scn/SlimeMotion.hpp"
#include "test_support.hpp"

#include <cmath>
#include <cstring>
#include <string>

namespace {

// Pure target/leg classification tests directly against include/monado/arachnophobia.hpp.
void testTargetAndLegClassification() {
    using namespace monado::arachnophobia;

    // Arachnos en050101..04
    for (int i = 1; i <= 4; i++) {
        const std::string name = "en05010" + std::to_string(i);
        const TargetInfo info = classifyTarget(name.c_str());
        CHECK_NOTE(info.kind == TargetKind::Arachno && info.variant == i - 1, name);
        CHECK_NOTE(isTargetModel(name.c_str()), name);
    }
    // Antols en050111..13
    for (int i = 1; i <= 3; i++) {
        const std::string name = "en05011" + std::to_string(i);
        const TargetInfo info = classifyTarget(name.c_str());
        CHECK_NOTE(info.kind == TargetKind::Antol && info.variant == i - 1, name);
        CHECK_NOTE(isTargetModel(name.c_str()), name);
    }
    // Arachno Queens en050201..02 and Antol King en050211
    CHECK(classifyTarget("en050201").kind == TargetKind::ArachnoQueen);
    CHECK(classifyTarget("en050202").kind == TargetKind::ArachnoQueen);
    CHECK(classifyTarget("en050211").kind == TargetKind::AntolKing);

    // Must reject null, short prefixes (no OOB reads), non-listed suffixes, and unrelated models.
    for (const char* bad : {static_cast<const char*>(nullptr), "", "en0501", "en05010", "en0502", "en050105",
                            "en050114", "en050203", "en050212", "en050301", "pc010101"}) {
        CHECK_NOTE(!isTargetModel(bad), bad ? bad : "<null>");
    }

    // Leg bones vs torso/head/tail/VFX nodes
    for (const char* leg : {"JUam_L", "JUel_R", "JUhd_L", "JUtg_R", "JUlg_L", "JUft_R", "EXam_L", "EXamA_L", "EXel_R"}) {
        CHECK_NOTE(isLegNodeName(leg), leg);
    }
    for (const char* nonLeg : {static_cast<const char*>(nullptr), "", "JUsp", "JUtl", "JUhead", "EXer", "ep01"}) {
        CHECK_NOTE(!isLegNodeName(nonLeg), nonLeg ? nonLeg : "<null>");
    }
}

bool isFinite(float v) { return std::isfinite(v); }
bool isFinite(const monado::friendly_slime::Vec3& v) { return isFinite(v.x) && isFinite(v.y) && isFinite(v.z); }

void testConfigAndSharedSettings() {
    using namespace monado::config;
    Config cfg;
    CHECK(cfg.arachnophobiaMode == ArachnophobiaMode::Off);

    CHECK(applySetting(cfg, "arachnophobia_mode", "hide_legs"));
    CHECK(cfg.arachnophobiaMode == ArachnophobiaMode::HideLegs);

    CHECK(applySetting(cfg, "arachnophobia_mode", "friendly_slime"));
    CHECK(cfg.arachnophobiaMode == ArachnophobiaMode::FriendlySlime);

    CHECK(applySetting(cfg, "arachnophobia_mode", "off"));
    CHECK(cfg.arachnophobiaMode == ArachnophobiaMode::Off);

    // Removed/unknown values must be rejected without mutating state.
    CHECK(!applySetting(cfg, "arachnophobia_mode", "ether_orb"));
    CHECK(!applySetting(cfg, "arachnophobia_mode", "safe_blob"));
    CHECK(!applySetting(cfg, "arachnophobia_mode", "invalid"));
    CHECK(cfg.arachnophobiaMode == ArachnophobiaMode::Off);

    const std::string ini = toIni(cfg);
    CHECK(ini.find("arachnophobia_mode = off") != std::string::npos);

    const auto& setting = monado::shared_settings::find("arachnophobia_mode");
    CHECK(!setting.isOfEnhanced);
    CHECK(setting.vanilla == 0);
    CHECK(setting.choices.size() == 3);
    CHECK(std::strcmp(setting.choices[0], "Off") == 0);
    CHECK(std::strcmp(setting.choices[1], "Hide Legs") == 0);
    CHECK(std::strcmp(setting.choices[2], "Friendly Slime") == 0);
}

void testActiveModeAcrossProfiles() {
    using namespace monado::arachnophobia;
    using monado::config::ArachnophobiaMode;
    using monado::config::Config;

    for (const monado::profiles::Mode profileMode :
         {monado::profiles::Mode::Vanilla, monado::profiles::Mode::Enhanced}) {
        test::TempDir dir;
        monado::profiles::open(dir.path(), profileMode);
        const std::string tag = profileMode == monado::profiles::Mode::Vanilla ? "vanilla" : "enhanced";
        CHECK_NOTE(monado::profiles::isEnhanced() == (profileMode == monado::profiles::Mode::Enhanced), tag);

        Config cfg;
        cfg.arachnophobiaMode = ArachnophobiaMode::Off;
        monado::config::set(cfg);
        CHECK_NOTE(getActiveMode("en050101") == ArachnophobiaMode::Off, tag + "/off");

        cfg.arachnophobiaMode = ArachnophobiaMode::HideLegs;
        monado::config::set(cfg);
        CHECK_NOTE(getActiveMode("en050101") == ArachnophobiaMode::HideLegs, tag + "/hide_legs/arachno");
        CHECK_NOTE(getActiveMode("en050211") == ArachnophobiaMode::HideLegs, tag + "/hide_legs/antol_king");
        CHECK_NOTE(getActiveMode("pc010101") == ArachnophobiaMode::Off, tag + "/hide_legs/non_target");

        cfg.arachnophobiaMode = ArachnophobiaMode::FriendlySlime;
        monado::config::set(cfg);
        CHECK_NOTE(getActiveMode("en050101") == ArachnophobiaMode::FriendlySlime, tag + "/friendly_slime/arachno");
        CHECK_NOTE(getActiveMode("en050201") == ArachnophobiaMode::FriendlySlime, tag + "/friendly_slime/queen");
        CHECK_NOTE(getActiveMode("pc010101") == ArachnophobiaMode::Off, tag + "/friendly_slime/non_target");
    }

    monado::config::set(Config{});
}

void testAxesRoundTrip() {
    using namespace monado::friendly_slime;
    const Vec3 turns[] = {
        {0.0f, 0.0f, 0.0f},
        {0.4f, 0.0f, 0.0f},
        {0.0f, 0.9f, 0.0f},
        {0.25f, -0.5f, 0.35f},
    };
    for (const Vec3& t : turns) {
        const Axes a = toAxes(t);
        const Vec3 back = toTurn(a);
        CHECK(std::fabs(back.x - t.x) < 1e-3f);
        CHECK(std::fabs(back.y - t.y) < 1e-3f);
        CHECK(std::fabs(back.z - t.z) < 1e-3f);
    }
}

monado::friendly_slime::Pose makeStandingPose(float zPos, float torsoDy = 0.0f, float pitch = 0.0f) {
    using namespace monado::friendly_slime;
    Pose p;
    p.place.origin = {0.0f, 0.0f, zPos};
    p.place.axes = {};
    p.place.scale = 1.0f;
    p.torso = {0.0f, torsoDy, 0.0f};
    p.torsoTurn = toAxes({pitch, 0.0f, 0.0f});
    p.hands = {{{-0.5f, 0.0f, 0.3f}, {0.5f, 0.0f, 0.3f}}};
    return p;
}

void testSlimeMotionStandingAndIdempotentFrame() {
    using namespace monado::friendly_slime;
    SlimeMotion m;
    const Pose rest = makeStandingPose(0.0f);
    m.update(rest, 1.0f);

    CHECK(isFinite(m.body));
    CHECK(std::fabs(m.body.y - MIDDLE) < 0.05f);
    CHECK(std::fabs(m.feet[0].place.y) < 0.02f);
    CHECK(std::fabs(m.feet[1].place.y) < 0.02f);
    CHECK(m.knockedOut < 0.05f);

    // Drawing the same enemy twice in one frame (shadow pass + camera pass) must not advance state.
    const Vec3 bodyBefore = m.body;
    const float ageBefore = m.age;
    m.update(rest, 1.0f);
    CHECK(m.body.x == bodyBefore.x && m.body.y == bodyBefore.y && m.body.z == bodyBefore.z);
    CHECK(m.age == ageBefore);
}

void testSlimeMotionWalkingSteps() {
    using namespace monado::friendly_slime;
    SlimeMotion m;
    const float dt = 1.0f / 30.0f;
    float t = 0.0f;
    m.update(makeStandingPose(0.0f), t);

    bool leftLifted = false;
    bool rightLifted = false;
    float maxFootY = 0.0f;
    for (int i = 1; i <= 90; i++) {
        t = i * dt;
        const float z = t * 1.4f; // steady walk forward
        m.update(makeStandingPose(z), t);
        CHECK(isFinite(m.body));
        CHECK(isFinite(m.feet[0].place));
        CHECK(isFinite(m.feet[1].place));
        if (m.feet[0].step >= 0.0f) {
            leftLifted = true;
        }
        if (m.feet[1].step >= 0.0f) {
            rightLifted = true;
        }
        maxFootY = std::max(maxFootY, std::max(m.feet[0].place.y, m.feet[1].place.y));
    }

    CHECK(leftLifted);
    CHECK(rightLifted);
    CHECK(maxFootY > 0.03f);
    // Both planted feet should have moved forward with the slime (around z = 4.2).
    CHECK(m.feet[0].planted.z > 3.0f);
    CHECK(m.feet[1].planted.z > 3.0f);
}

void testSlimeMotionKnockoutAndReset() {
    using namespace monado::friendly_slime;
    SlimeMotion m;
    const float dt = 1.0f / 30.0f;
    m.update(makeStandingPose(0.0f), 0.0f);

    // Flip the torso onto its back (torsoTurn.y.y < -0.6).
    for (int i = 1; i <= 45; i++) {
        m.update(makeStandingPose(0.0f, -0.35f, 2.4f), i * dt);
    }
    CHECK(m.knockedOut > 0.5f);

    // A large time gap (e.g. enemy off-screen then re-entering) must reset cleanly without NaN/Inf.
    m.update(makeStandingPose(50.0f), 10.0f);
    CHECK(isFinite(m.body));
    CHECK(std::fabs(m.body.y - MIDDLE) < 0.05f);
    CHECK(std::fabs(m.feet[0].planted.z - 50.0f) < 1.0f);
}

} // namespace

int main() {
    testTargetAndLegClassification();
    testConfigAndSharedSettings();
    testActiveModeAcrossProfiles();
    testAxesRoundTrip();
    testSlimeMotionStandingAndIdempotentFrame();
    testSlimeMotionWalkingSteps();
    testSlimeMotionKnockoutAndReset();
    return test::finish("arachnophobia");
}
