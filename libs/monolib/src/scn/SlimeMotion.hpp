#pragma once

// How the friendly slime moves. It follows the torso and the front legs of the enemy that it stands for, so that its
// attacks have the same timing, but like something soft: with springs, and with two feet of its own that stay where they
// are on the ground until they take a step.
//
// All places are in the space of the model, in units in which every enemy is about as large: y is up from the ground and z
// is ahead. The model turns and moves in the world, which `Pose::toWorld` tells.

#include <array>

namespace monado {
namespace friendly_slime {

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3& operator+=(Vec3& a, const Vec3& b) { return a = a + b; }
inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float length(const Vec3& v);
Vec3 normalize(const Vec3& v, const Vec3& fallback);
Vec3 mix(const Vec3& a, const Vec3& b, float t);
// 0 up to `from`, 1 from `to` on, and smooth between them. `from` may be the larger one.
float smoothstep(float from, float to, float x);

// Three axes with a length of 1.
struct Axes {
    Vec3 x{1.0f, 0.0f, 0.0f}, y{0.0f, 1.0f, 0.0f}, z{0.0f, 0.0f, 1.0f};
    Vec3 rotate(const Vec3& v) const { return x * v.x + y * v.y + z * v.z; }
    Vec3 rotateBack(const Vec3& v) const { return {dot(v, x), dot(v, y), dot(v, z)}; }
};
// A turn as its axis, as long as the angle, and back.
Axes toAxes(const Vec3& turn);
Vec3 toTurn(const Axes& axes);

struct Place {
    Vec3 origin;
    Axes axes;
    float scale = 1.0f;
    Vec3 toWorld(const Vec3& p) const { return origin + axes.rotate(p) * scale; }
    Vec3 fromWorld(const Vec3& p) const { return axes.rotateBack(p - origin) * (1.0f / scale); }
};

// What the enemy does now.
struct Pose {
    Place place;
    Vec3 torso;    // how far it is from where it is at rest
    Axes torsoTurn; // from how it is at rest
    std::array<Vec3, 2> hands; // the left and the right one, from the torso
};

template <typename T>
struct Spring {
    T value{}, speed{};
    // `rate` is how fast it follows, and with a `damping` below 1 it swings past the target.
    void follow(const T& target, float rate, float damping, float dt) {
        speed = speed + ((target - value) * (rate * rate) - speed * (2.0f * damping * rate)) * dt;
        value = value + speed * dt;
    }
};

inline constexpr float LEG = 0.25f;           // from the ground to the bottom of the body
inline constexpr float BODY_WIDTH = 0.45f;    // from the middle to the side
inline constexpr float BODY_HEIGHT = 0.375f;  // from the middle to the top, without the drop
inline constexpr float MIDDLE = LEG + 0.31f; // of the body while it stands
inline constexpr float SOLE = 0.075f;         // from the ground to the middle of a foot

struct Foot {
    Vec3 place;      // where it is, in the space of the model
    Vec3 planted;    // where it stands, in the world
    Vec3 plantedAhead{0.0f, 0.0f, 1.0f};
    Vec3 liftedAt;   // where the step has begun, in the space of the model
    Vec3 ahead{0.0f, 0.0f, 1.0f};
    float step = -1.0f; // how much of its step is done, negative while it stands
    float pitch = 0.0f; // its toes are up
    float squash = 0.0f;
};

class SlimeMotion {
public:
    // Moves on to `time`, in seconds. Does nothing if it is there already. Starts anew after a gap or a jump.
    void update(const Pose& pose, float time);

    // What to draw
    Vec3 body;              // the middle of the body
    Axes bodyTurn;
    float stretch = 1.0f;   // of its height; its width makes up for that
    float lunge = 0.0f;     // stretched ahead
    Vec3 tip;               // how far the drop on its head hangs behind
    std::array<Foot, 2> feet; // the left one is first
    std::array<Vec3, 2> hands; // from where they are at rest, in the space of the body
    float mood = 0.0f;      // 1 is determined
    float shout = 0.0f;     // 1 is a wide open mouth
    float knockedOut = 0.0f;
    float blink = 0.0f;     // 1 is closed
    float airborne = 0.0f;
    float age = 0.0f;       // seconds since the start

private:
    void start(const Pose& pose, float time);
    void advance(const Pose& pose, const Vec3& velocity, float turning, float dt);
    void walk(const Pose& pose, const Vec3& velocity, float turning, float dt);

    bool mIsStarted = false;
    float mTime = 0.0f;
    Pose mLast;
    Vec3 mVelocity; // on the ground
    float mTurning = 0.0f;
    float mPhase = 0.0f;
    float mGait = 0.0f; // how much it walks
    std::array<Vec3, 2> mRestHands;
    Spring<Vec3> mBody, mTurn, mTip;
    std::array<Spring<Vec3>, 2> mHands;
    Spring<float> mStretch, mLunge;
};

} // namespace friendly_slime
} // namespace monado
