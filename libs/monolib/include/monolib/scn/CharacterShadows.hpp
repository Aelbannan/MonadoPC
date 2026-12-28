#pragma once

#include "monado/shadow_view.hpp"
#include "monolib/scn/DepthView.hpp"

// Shadows with the real shape of the characters. Only a host has them: it needs the characters drawn as the light
// sees them, and compares that with the depth buffer of the picture.
namespace ml {

// There are two shadow maps. What is drawn after the first function goes into the one that looks towards the light,
// and has the far side of everything. What is drawn after the second goes into the opposite one: y and z are
// mirrored. The third ends it. If one returns false, the next must not be called. The caller sets the projection,
// and afterwards everything of GX that it needs.
struct ShadowMapHost {
    bool (*beginFar)();
    bool (*beginNear)();
    void (*end)(const DepthView& picture, const monado::ShadowView& view);
};

// Null for a host without them.
inline const ShadowMapHost* gpShadowMapHost = nullptr;

// The same for the scenery. Its maps are both seen from the light: first the near one, then the far one. Without
// beginFar the last far map stays. `end` returns whether there is one that can stay for the next picture. The shadows of
// the characters look into these maps too. `startScene` comes first in any case, so that they never get older ones.
struct SceneryShadowHost {
    void (*startScene)();
    bool (*beginNear)();
    bool (*beginFar)();
    bool (*end)(const DepthView& picture, const monado::SceneryShadowView& view);
};

inline const SceneryShadowHost* gpSceneryShadowHost = nullptr;

} // namespace ml
