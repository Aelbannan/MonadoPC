#include "SlimeRig.hpp"

#include <algorithm>
#include <cmath>

namespace monado {
namespace friendly_slime {

namespace {

// What is the same in assets/arachnophobia/build.py
constexpr float BEND_FROM = 0.12f, BEND_OVER = 0.5f;
constexpr float DROPS[3] = {0.25f, 0.05f, 0.0f}; // of each hat
constexpr float STEM = 0.10f;                    // from the top of the body to the leaves
constexpr float LEAF_LIFT = 0.62f;

// How much of the tip's way something at that height goes with it.
float getBend(float y) {
    const float bend = std::max((y - BEND_FROM) / BEND_OVER, 0.0f);
    return bend * bend;
}

BoneMatrix getFoot(const SlimeMotion& motion, int i) {
    const Foot& foot = motion.feet[static_cast<size_t>(i)];
    // Its toes point outwards a little
    const Vec3 outwards{i == 0 ? 0.24f : -0.24f, 0.0f, 0.0f};
    const float isHanging = std::max(motion.airborne, motion.knockedOut);
    const Vec3 up = normalize(mix({0.0f, 1.0f, 0.0f}, motion.bodyTurn.y, isHanging), {0.0f, 1.0f, 0.0f});
    const Vec3 ahead = normalize(mix(foot.ahead, motion.bodyTurn.z, isHanging) + outwards, {0.0f, 0.0f, 1.0f});
    Axes axes;
    axes.x = normalize(cross(up, ahead), {1.0f, 0.0f, 0.0f});
    const Vec3 flat = cross(axes.x, up);
    const float c = std::cos(foot.pitch), s = std::sin(foot.pitch);
    axes.z = flat * c + up * s;
    axes.y = up * c - flat * s;
    const float flatness = 0.22f * foot.squash;
    BoneMatrix bone;
    bone.origin = foot.place + axes.y * (SOLE * (1.0f - flatness)) + axes.z * 0.035f;
    bone.axes = {axes.x * (1.0f + 0.5f * flatness), axes.y * (1.0f - flatness), axes.z * (1.0f + 0.4f * flatness)};
    return bone;
}

} // namespace

std::array<BoneMatrix, BONE_COUNT> getBones(const SlimeMotion& motion, Hat hat) {
    std::array<BoneMatrix, BONE_COUNT> bones;
    const Axes& turn = motion.bodyTurn;
    const float wide = 1.0f / std::sqrt(motion.stretch);
    // A lunge pulls its front along, more than its back
    const float ahead = wide * (1.0f + 1.1f * motion.lunge);

    BoneMatrix& body = bones[BONE_BODY];
    body.axes = {turn.x * wide, turn.y * motion.stretch, turn.z * ahead};
    body.origin = motion.body + turn.z * (0.4f * motion.lunge * 0.5f * BODY_WIDTH);

    // Everything goes sideways by how high it is. With weights that grow with the height too, the body bends
    BoneMatrix& tip = bones[BONE_TIP];
    tip.axes = body.axes;
    tip.axes.y += turn.x * (motion.tip.x / BEND_OVER) + turn.z * (motion.tip.z / BEND_OVER);
    tip.origin = body.toModel({0.0f, BEND_FROM, 0.0f});

    bones[BONE_FACE] = body;
    bones[BONE_FACE_TIP] = tip;

    for (int i = 0; i < 2; i++) {
        const float side = i == 0 ? 1.0f : -1.0f;
        bones[static_cast<size_t>(BONE_FOOT_L + i)] = getFoot(motion, i);
        const Vec3 hand = Vec3{0.50f * side, -0.10f, 0.17f} + motion.hands[static_cast<size_t>(i)];
        bones[static_cast<size_t>(BONE_HAND_L + i)] = {turn, motion.body + turn.rotate(hand)};
    }

    // It sits on the top of the bent body
    const float height = BODY_HEIGHT + DROPS[static_cast<int>(hat)], below = 0.9f * BODY_HEIGHT;
    const Vec3 top{motion.tip.x * getBend(height), height * motion.stretch, motion.tip.z * getBend(height)};
    const Vec3 beside{motion.tip.x * getBend(below), below * motion.stretch, motion.tip.z * getBend(below)};
    BoneMatrix& hatBone = bones[BONE_HAT];
    Axes& axes = hatBone.axes;
    axes.y = normalize(turn.rotate(top - beside), turn.y);
    axes.x = normalize(cross(axes.y, turn.z), turn.x);
    axes.z = cross(axes.x, axes.y);
    hatBone.origin = motion.body + turn.rotate(top);

    for (int i = 0; i < 2; i++) {
        const float side = i == 0 ? 1.0f : -1.0f;
        // They flutter with the drop below them
        const float lift = 0.05f * std::sin(motion.age * 2.1f + side) + 1.3f * side * motion.tip.x;
        const Vec3 way = normalize({side * 0.82f, 0.0f, 0.57f}, {});
        const auto getAxes = [&way](float angle) {
            Axes a;
            a.x = way * std::cos(angle) + Vec3{0.0f, std::sin(angle), 0.0f};
            a.y = Vec3{0.0f, std::cos(angle), 0.0f} - way * std::sin(angle);
            a.z = cross(a.x, a.y);
            return a;
        };
        const Axes rest = getAxes(LEAF_LIFT), now = getAxes(LEAF_LIFT + lift);
        const auto move = [&](const Vec3& v) { return axes.rotate(now.rotate(rest.rotateBack(v))); };
        BoneMatrix& leaf = bones[static_cast<size_t>(BONE_LEAF_L + i)];
        leaf.axes = {move({1.0f, 0.0f, 0.0f}), move({0.0f, 1.0f, 0.0f}), move({0.0f, 0.0f, 1.0f})};
        leaf.origin = hatBone.toModel({0.0f, STEM, 0.0f});
    }
    return bones;
}

} // namespace friendly_slime
} // namespace monado
