#pragma once

// Only for the files that see Aurora's headers.

#include "../../../include/monado/shadow_view.hpp"

#include <aurora/gfx.hpp>
#include <dolphin/gx.h>

namespace monado {
namespace host {

// What GX draws next goes into a shadow map, until gfx::resolve_pass.
inline bool beginShadowMap(const char* name, uint32_t size = SHADOW_MAP_SIZE) {
    if (!aurora::gfx::create_pass(size, size)) {
        return false;
    }
    aurora::gfx::name_pass(name);
    GXSetViewport(0.0f, 0.0f, static_cast<float>(size), static_cast<float>(size), 0.0f, 1.0f);
    // Not the scissor: the pass starts with all of it, and the registers of GX cannot hold this size
    return true;
}

} // namespace host
} // namespace monado
