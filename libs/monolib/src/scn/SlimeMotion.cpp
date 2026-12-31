#include "SlimeMotion.hpp"

#include <algorithm>
#include <cmath>

namespace monado {
namespace friendly_slime {

namespace {

constexpr float PI = 3.14159265f;
constexpr float MAX_STEP = 1.0f / 60.0f;
constexpr float STANCE = 0.2f; // from the middle to a foot
constexpr float STANCE_AHEAD = 0.07f;

float approach(float value, float target, float rate, float dt) {
    return value + (target - value) * (1.0f - std::exp(-rate * dt));
}

Vec3 clampLength(const Vec3& v, float max) {
    const float l = length(v);
    return l > max ? v * (max / l) : v;
}

float getSide(int foot) { return foot == 0 ? 1.0f : -1.0f; }

} // namespace

float length(const Vec3& v) { return std::sqrt(dot(v, v)); }

Vec3 normalize(const Vec3& v, const Vec3& fallback) {
    const float l = length(v);
    return l > 1e-6f ? v * (1.0f / l) : fallback;
}

Vec3 mix(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

float smoothstep(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

Axes toAxes(const Vec3& turn) {
    const float angle = length(turn);
    if (angle < 1e-5f) {
        return {};
    }
    const Vec3 k = turn * (1.0f / angle);
    const float c = std::cos(angle), s = std::sin(angle);
    const auto rotate = [&](const Vec3& v) { return v * c + cross(k, v) * s + k * (dot(k, v) * (1.0f - c)); };
    return {rotate({1.0f, 0.0f, 0.0f}), rotate({0.0f, 1.0f, 0.0f}), rotate({0.0f, 0.0f, 1.0f})};
}

Vec3 toTurn(const Axes& axes) {
    const Vec3 v{axes.y.z - axes.z.y, axes.z.x - axes.x.z, axes.x.y - axes.y.x}; // 2 sin(angle) * axis
    const float angle = std::acos(std::clamp(0.5f * (axes.x.x + axes.y.y + axes.z.z - 1.0f), -1.0f, 1.0f));
    const float l = length(v);
    // Half a turn has no axis here. The caller does not need it: it handles that as lying on the back
    return l > 1e-4f ? v * (angle / l) : Vec3{};
}

void SlimeMotion::start(const Pose& pose, float time) {
    const float oldAge = age;
    *this = {};
    age = oldAge;
    mIsStarted = true;
    mTime = time;
    mLast = pose;
    mRestHands = pose.hands;
    mBody.value = {pose.torso.x, MIDDLE + pose.torso.y, pose.torso.z};
    mStretch.value = 1.0f;
    for (int i = 0; i < 2; i++) {
        feet[i].place = {getSide(i) * STANCE + pose.torso.x, 0.0f, STANCE_AHEAD + pose.torso.z};
        feet[i].planted = pose.place.toWorld(feet[i].place);
        feet[i].plantedAhead = pose.place.axes.z;
    }
    advance(pose, {}, 0.0f, MAX_STEP);
}

void SlimeMotion::update(const Pose& pose, float time) {
    const float dt = time - mTime;
    if (mIsStarted && dt <= 0.0f && dt > -0.1f) {
        return; // the shadow, the mirror or the other half of a split screen
    }
    const Vec3 way = pose.place.origin - mLast.place.origin;
    if (!mIsStarted || dt < 0.0f || dt > 0.5f || length(way) > 2.5f * pose.place.scale) {
        start(pose, time);
        return;
    }
    const float perSecond = 1.0f / dt;
    Vec3 velocity = pose.place.axes.rotateBack(way) * (perSecond / pose.place.scale);
    velocity.y = 0.0f;
    const Vec3 lastAhead = pose.place.axes.rotateBack(mLast.place.axes.z);
    const float turning = -std::atan2(lastAhead.x, lastAhead.z) * perSecond;
    const int steps = std::clamp(static_cast<int>(std::ceil(dt / MAX_STEP - 0.01f)), 1, 30);
    for (int i = 1; i <= steps; i++) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        Pose between = pose;
        between.place.origin = mix(mLast.place.origin, pose.place.origin, t);
        between.torso = mix(mLast.torso, pose.torso, t);
        for (int k = 0; k < 2; k++) {
            between.hands[k] = mix(mLast.hands[k], pose.hands[k], t);
        }
        advance(between, velocity, turning, dt / static_cast<float>(steps));
    }
    mLast = pose;
    mTime = time;
}

void SlimeMotion::advance(const Pose& pose, const Vec3& velocity, float turning, float dt) {
    age += dt;
    const Vec3 lastVelocity = mVelocity;
    for (float Vec3::*axis : {&Vec3::x, &Vec3::z}) {
        mVelocity.*axis = approach(mVelocity.*axis, velocity.*axis, 14.0f, dt);
    }
    mTurning = approach(mTurning, turning, 12.0f, dt);

    // On its back instead of on its head, with its legs in the air
    const float overturned = smoothstep(0.1f, -0.6f, pose.torsoTurn.y.y);
    knockedOut = approach(knockedOut, overturned, 14.0f, dt);
    const float wasAirborne = airborne;
    airborne = smoothstep(0.15f, 0.38f, pose.torso.y) * (1.0f - overturned);

    walk(pose, velocity, turning, dt);

    // The torso of the enemy leads, and it wobbles after it
    const float sway = std::sin(2.0f * PI * mPhase);
    const float bob = std::fabs(sway);
    const float speed = length(mVelocity);
    Vec3 target{pose.torso.x, MIDDLE + pose.torso.y, pose.torso.z};
    target.y = std::max(target.y, MIDDLE - 0.15f);
    target.x -= 0.045f * sway * mGait;
    target.y += (0.055f * bob - 0.03f) * mGait;
    target.y += (0.82f * BODY_WIDTH - target.y) * overturned;
    const Vec3 lastBodySpeed = mBody.speed;
    mBody.follow(target, 24.0f, 0.62f, dt);

    Vec3 turn = clampLength(toTurn(pose.torsoTurn), 1.1f) * 1.1f;
    turn.y *= 0.4f; // its face stays where the enemy looks
    turn.x += std::clamp(0.10f * mVelocity.z, -0.2f, 0.28f);
    turn.z += 0.13f * sway * mGait - std::clamp(0.05f * mTurning, -0.15f, 0.15f);
    turn = mix(turn, {-1.45f, 0.0f, 0.22f}, overturned);
    mTurn.follow(turn, 17.0f, 0.55f, dt);

    // Longer on the way up, flat when it lands and before it jumps
    const float crouch = std::min(pose.torso.y, 0.0f);
    float tall = 1.0f + std::clamp(0.07f * mBody.speed.y, -0.16f, 0.24f) + 0.5f * crouch + 0.05f * (bob - 0.5f) * mGait +
                 0.012f * std::sin(age * 2.6f);
    tall += (0.86f - tall) * overturned;
    mStretch.follow(tall, 21.0f, 0.32f, dt);
    if (wasAirborne >= 0.5f && airborne < 0.5f) {
        mStretch.speed -= 4.5f;
    }
    mLunge.follow(std::clamp(0.045f * mBody.speed.z, -0.08f, 0.15f) * (1.0f - overturned), 20.0f, 0.5f, dt);

    // The drop on its head is left behind by whatever moves the body
    const Vec3 push = (mBody.speed - lastBodySpeed) + (mVelocity - lastVelocity);
    mTip.speed = mTip.speed - Vec3{push.x, 0.0f, push.z} * 0.55f;
    mTip.follow({-0.025f * mTurning, 0.0f, -0.045f * mVelocity.z}, 13.0f, 0.26f, dt);
    mTip.value = clampLength(mTip.value, 0.26f);

    // The hands swing with the front legs of the enemy
    float strongest = 0.0f;
    for (int i = 0; i < 2; i++) {
        mRestHands[i] = mix(mRestHands[i], pose.hands[i], 1.0f - std::exp(-0.25f * dt));
        const Vec3 moved = pose.hands[i] - mRestHands[i];
        strongest = std::max(strongest, length(moved));
        Vec3 swing = clampLength(moved * 0.65f, 0.36f);
        swing.x *= 0.6f;
        swing.z -= 0.09f * getSide(i) * sway * mGait; // against the foot of its side
        swing.y += 0.03f * mGait;
        if (overturned > 0.0f) {
            swing = mix(swing, {0.05f * getSide(i), 0.03f + 0.02f * std::sin(age * 3.0f), 0.05f}, overturned);
        }
        mHands[i].follow(swing, 26.0f, 0.6f, dt);
        hands[i] = mHands[i].value;
    }

    const float effort = std::max(smoothstep(0.32f, 0.6f, strongest), airborne) * (1.0f - overturned);
    shout = approach(shout, effort, effort > shout ? 22.0f : 6.0f, dt);
    const float alarm = std::max(effort, smoothstep(1.4f, 2.0f, speed));
    mood = approach(mood, alarm, alarm > mood ? 12.0f : 0.22f, dt);

    // Twice in a row now and then
    const float sinceBlink = std::fmod(age, 3.7f);
    const auto close = [&](float at) { return 1.0f - smoothstep(0.03f, 0.09f, std::fabs(sinceBlink - at)); };
    blink = std::max(close(1.0f), std::fmod(age, 11.1f) < 3.7f ? close(1.25f) : 0.0f);

    body = mBody.value;
    bodyTurn = toAxes(mTurn.value);
    stretch = std::clamp(mStretch.value, 0.74f, 1.3f);
    lunge = mLunge.value;
    tip = mTip.value;
}

void SlimeMotion::walk(const Pose& pose, const Vec3& velocity, float turning, float dt) {
    const float speed = length(mVelocity) + 0.28f * std::fabs(mTurning);
    // Where they belong. They only follow the torso where it goes for longer
    std::array<Vec3, 2> homes;
    float farthest = 0.0f;
    for (int i = 0; i < 2; i++) {
        homes[i] = {getSide(i) * STANCE + 0.8f * pose.torso.x, 0.0f, STANCE_AHEAD + 0.85f * pose.torso.z};
        if (feet[i].step < 0.0f) {
            farthest = std::max(farthest, length(pose.place.fromWorld(feet[i].planted) - homes[i]));
        }
    }
    const bool isStepping = feet[0].step >= 0.0f || feet[1].step >= 0.0f;
    const bool isWalking = speed > 0.25f || farthest > 0.17f || isStepping;
    // Two steps in each round
    const float reach = 0.62f + 0.16f * std::min(speed, 3.0f);
    const float rounds = isWalking ? std::clamp(speed / reach, 1.9f, 4.2f) : 0.0f;
    mGait = approach(mGait, isWalking && airborne < 0.5f ? smoothstep(0.1f, 1.2f, speed) : 0.0f, 9.0f, dt);
    if (rounds == 0.0f) {
        // The next step is one of the foot that has come farther off
        const float left = length(pose.place.fromWorld(feet[0].planted) - homes[0]);
        const float right = length(pose.place.fromWorld(feet[1].planted) - homes[1]);
        mPhase = left > right ? 0.0f : 0.5f;
    }
    const float lastPhase = mPhase;
    mPhase = std::fmod(mPhase + rounds * dt, 1.0f);

    for (int i = 0; i < 2; i++) {
        Foot& foot = feet[i];
        const float side = getSide(i);
        // Each has half of the round for its step, the left one the first
        const auto isIts = [&](float phase) { return (phase < 0.5f) == (i == 0); };
        const float share = (mPhase - (i == 0 ? 0.0f : 0.5f)) * 2.0f;
        foot.squash = approach(foot.squash, 0.0f, 12.0f, dt);

        if (airborne > 0.25f || knockedOut > 0.25f) {
            // They dangle from the body
            const float kick = std::sin(age * (knockedOut > 0.25f ? 7.0f : 16.0f) + side * 1.4f);
            const Axes& turn = bodyTurn;
            const Vec3 hanging = body + turn.rotate({side * 0.19f, -MIDDLE + 0.09f, 0.07f + 0.045f * kick});
            const float dangle = std::max(smoothstep(0.25f, 0.6f, airborne), smoothstep(0.25f, 0.6f, knockedOut));
            const Vec3 from = foot.step < 0.0f ? pose.place.fromWorld(foot.planted) : foot.place;
            foot.place = mix(from, hanging, std::max(dangle, 0.3f));
            foot.place.y = std::max(foot.place.y, 0.0f);
            foot.pitch = approach(foot.pitch, 0.25f * kick - 0.35f * airborne, 16.0f, dt);
            foot.ahead = {0.0f, 0.0f, 1.0f};
            foot.step = 0.0f;
            foot.liftedAt = foot.place;
            if (dangle < 1.0f || airborne < 1.0f) {
                foot.planted = pose.place.toWorld(foot.place);
            }
            continue;
        }
        if (foot.place.y > 0.0f && foot.step == 0.0f) {
            // Down again, with both of them at once
            foot.place.y = std::max(0.0f, foot.place.y - 4.0f * dt);
            foot.place = mix(foot.place, {homes[i].x, foot.place.y, homes[i].z}, 1.0f - std::exp(-18.0f * dt));
            foot.pitch = approach(foot.pitch, 0.0f, 16.0f, dt);
            if (foot.place.y == 0.0f) {
                foot.planted = pose.place.toWorld(foot.place);
                foot.plantedAhead = pose.place.axes.z;
                foot.squash = 1.0f;
                foot.step = -1.0f;
            }
            continue;
        }
        if (foot.step == 0.0f && foot.place.y == 0.0f) {
            foot.step = -1.0f;
        }
        const bool begins = isIts(mPhase) && (!isIts(lastPhase) || foot.step < 0.0f) && isWalking && share < 0.5f;
        if (foot.step < 0.0f && begins) {
            foot.liftedAt = pose.place.fromWorld(foot.planted);
            foot.step = 0.001f;
        }
        if (foot.step > 0.0f) {
            foot.step = isIts(mPhase) ? std::max(foot.step, share) : 1.0f;
            const float t = smoothstep(0.0f, 1.0f, foot.step);
            // It comes down as far ahead as it will be behind when it goes up again
            const float standing = 0.5f / std::max(rounds, 1.9f);
            Vec3 goal = homes[i] + clampLength(mVelocity * (0.5f * standing), 0.34f);
            goal.y = 0.0f;
            foot.place = mix(foot.liftedAt, goal, t);
            foot.place.y = (0.09f + 0.035f * std::min(speed, 2.0f)) * std::sin(PI * foot.step);
            // Its toes leave the ground last, and are up when it lands
            foot.pitch = -0.6f * std::sin(2.0f * PI * foot.step) * smoothstep(0.2f, 1.2f, speed);
            foot.ahead = normalize(mix(pose.place.axes.rotateBack(foot.plantedAhead), {0.0f, 0.0f, 1.0f}, t),
                                   {0.0f, 0.0f, 1.0f});
            if (foot.step >= 1.0f) {
                foot.step = -1.0f;
                foot.planted = pose.place.toWorld(goal);
                foot.plantedAhead = pose.place.axes.z;
                foot.squash = 1.0f;
                foot.pitch = 0.0f;
                mStretch.speed -= 0.55f * mGait;
            }
        } else {
            // It stands in the world, while the model moves on over it
            foot.place = pose.place.fromWorld(foot.planted);
            foot.place.y = 0.0f;
            foot.ahead = normalize(pose.place.axes.rotateBack(foot.plantedAhead), {0.0f, 0.0f, 1.0f});
            foot.pitch = 0.0f;
            const Vec3 off = foot.place - homes[i];
            if (length(off) > 0.55f) { // it can not keep up
                foot.place = homes[i] + clampLength(off, 0.55f);
                foot.planted = pose.place.toWorld(foot.place);
            }
        }
    }
}

} // namespace friendly_slime
} // namespace monado
