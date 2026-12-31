#pragma once

// Arachnophobia mode for spider- and ant-like enemies (Arachnos, Arachno Queens, Antols, Antol Kings).
// Active only in Enhanced profiles when monado::config::getArachnophobiaMode() != Off.
// Pure standard-library header (no nw4r/GX dependencies) so unit tests can include it directly.
//
// Two active modes:
//   - HideLegs: collapses leg bone matrices into the torso (JUsp) in a temporary copy right before
//     CalcView, leaving WldMtxArray untouched so hitboxes and attack VFX keep working normally.
//   - FriendlySlime: replaces the model with a painterly slime on two short legs, see friendly_slime.hpp.

#include "monado/config.hpp"
#include "monado/profiles.hpp"

#include <cstring>

namespace monado {
namespace arachnophobia {

enum class TargetKind { None, Arachno, Antol, ArachnoQueen, AntolKing };

struct TargetInfo {
    TargetKind kind = TargetKind::None;
    int variant = 0; // 0-based within kind
    bool isTarget() const { return kind != TargetKind::None; }
};

// Single source of truth for which models are affected and which look/variant they map to:
//   en050101..en050104 -> Arachno (variants 0..3)
//   en050111..en050113 -> Antol (variants 0..2)
//   en050201..en050202 -> ArachnoQueen (variants 0..1)
//   en050211           -> AntolKing (variant 0)
inline TargetInfo classifyTarget(const char* name) {
    if (name == nullptr || std::strlen(name) < 8) {
        return {};
    }
    if (std::strncmp(name, "en050", 5) != 0) {
        return {};
    }
    const char family = name[5];
    const char group = name[6];
    const char index = name[7];
    if (family == '1') {
        if (group == '0' && index >= '1' && index <= '4') {
            return {TargetKind::Arachno, index - '1'};
        }
        if (group == '1' && index >= '1' && index <= '3') {
            return {TargetKind::Antol, index - '1'};
        }
    } else if (family == '2') {
        if (group == '0' && index >= '1' && index <= '2') {
            return {TargetKind::ArachnoQueen, index - '1'};
        }
        if (group == '1' && index == '1') {
            return {TargetKind::AntolKing, 0};
        }
    }
    return {};
}

inline bool isTargetModel(const char* name) {
    return classifyTarget(name).isTarget();
}

inline config::ArachnophobiaMode getActiveMode(const char* modelName) {
    const config::ArachnophobiaMode mode = config::getArachnophobiaMode();
    if (mode == config::ArachnophobiaMode::Off) {
        return config::ArachnophobiaMode::Off;
    }
    if (!profiles::isEnhanced() || !isTargetModel(modelName)) {
        return config::ArachnophobiaMode::Off;
    }
    return mode;
}

inline bool isReplacementMode(config::ArachnophobiaMode mode) {
    return mode == config::ArachnophobiaMode::FriendlySlime;
}

inline bool isLegNodeName(const char* name) {
    if (name == nullptr) {
        return false;
    }
    return std::strncmp(name, "JUam_", 5) == 0 || std::strncmp(name, "JUel_", 5) == 0 ||
           std::strncmp(name, "JUhd_", 5) == 0 || std::strncmp(name, "JUtg_", 5) == 0 ||
           std::strncmp(name, "JUlg_", 5) == 0 || std::strncmp(name, "JUft_", 5) == 0 ||
           std::strncmp(name, "EXam", 4) == 0 || std::strncmp(name, "EXel_", 5) == 0;
}

} // namespace arachnophobia
} // namespace monado
