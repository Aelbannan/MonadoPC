#pragma once

// The bones of the friendly slime's model (assets/arachnophobia), and where its motion puts them.

#include "SlimeMotion.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace monado {
namespace friendly_slime {

// friendly_slime.brres, as it is in the program.
struct ModelFile {
    const uint8_t* data;
    size_t size;
};
ModelFile getModelFile();

enum class Hat { DROP, LEAVES, CROWN };

enum Bone : int {
    BONE_ROOT,
    BONE_BODY,
    BONE_TIP, // what hangs behind at the top
    BONE_FACE,
    BONE_FACE_TIP,
    BONE_FOOT_L,
    BONE_FOOT_R,
    BONE_HAND_L,
    BONE_HAND_R,
    BONE_HAT,
    BONE_LEAF_L,
    BONE_LEAF_R,
    BONE_COUNT
};
inline constexpr const char* BONE_NAMES[BONE_COUNT] = {"root",   "body",   "tip",    "face", "face_tip", "foot_L",
                                                       "foot_R", "hand_L", "hand_R", "hat",  "leaf_L",   "leaf_R"};
// Nodes that only show something: which hat an enemy has, in the order of Hat.
inline constexpr const char* HAT_NODE_NAMES[3] = {"show_drop", "show_leaves", "show_crown"};

// Where a bone is, in the space that SlimeMotion moves in. The axes are as long as the scale.
struct BoneMatrix {
    Axes axes;
    Vec3 origin;
    Vec3 toModel(const Vec3& p) const { return origin + axes.rotate(p); }
};

std::array<BoneMatrix, BONE_COUNT> getBones(const SlimeMotion& motion, Hat hat);

} // namespace friendly_slime
} // namespace monado
