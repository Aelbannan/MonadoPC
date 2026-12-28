#pragma once

// Shadows from two depth maps of the scenery, seen from the light. See monolib/scn/CharacterShadows.hpp. Only for the
// files that see Aurora's headers.

#include "../../../include/monado/shadow_view.hpp"
#include "normalized_view.hpp"

#include <aurora/gfx.hpp>

namespace monado {
namespace scenery_shadows {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// What GX draws after these goes into the near and then the far shadow map, unless they return false. `scene` has the
// depth buffer of what is drawn so far. Without beginFar() the last far map with that number stays.
// startScene() is for every scene, also one without these shadows.
void startScene();
bool beginNear(const aurora::gfx::ResolvedTargets& scene);
bool beginFar();
// Darkens what was drawn before beginNear(). Returns whether there is a far map that can stay.
bool end(const host::NormalizedView& picture, const SceneryShadowView& view);

// For the shadows of the characters, which are only in what the scenery leaves of the light:

// As in the shader
struct MapUniforms {
    float toShadowMap[3][4];
    float depthRange;
    float pixelSize;
    float unused[2];
};
// Has findSceneryShadow() and its SceneryMap, which are the uniforms above.
extern const char* const kLookupShader;
// The maps of the scene that end() was called for last. Only once, and false if there are none.
bool takeLast(MapUniforms (&maps)[SCENERY_SHADOW_MAPS], wgpu::TextureView& nearMap, uint32_t& farMap);
// The far map with that number. On the render thread.
wgpu::TextureView getFarMapView(const wgpu::Device& device, uint32_t map);

} // namespace scenery_shadows
} // namespace monado
