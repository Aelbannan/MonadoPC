// See plant_marks.hpp.

#include "plant_marks.hpp"
#include "overlay_pipeline.hpp"

#include <array>

namespace monado {
namespace plant_marks {
namespace {

namespace gfx = aurora::gfx;

gfx::DrawTypeId s_drawType = gfx::InvalidDrawType;

// Only for the render thread, until shutdown
wgpu::RenderPipeline s_pipeline;
uint64_t s_layoutKey = 0;

constexpr const char* kShader = R"(
@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

@fragment fn clear() -> @location(0) vec4f {
    return vec4f(0.0);
}
)";

void drawClear(const gfx::DrawContext& context, const wgpu::RenderPassEncoder& pass, const void*, size_t, void*) {
    if (s_pipeline == nullptr || s_layoutKey != context.layout.key) {
        s_pipeline = host::createOverlayPipeline(context, "Clear plant marks", kShader, "clear",
                                                 host::OverlayTarget::Alpha);
        s_layoutKey = context.layout.key;
    }
    if (!host::setOverlayArea(context, pass, {.x = 0.0f, .y = 0.0f, .width = 1.0f, .height = 1.0f})) {
        return;
    }
    pass.SetPipeline(s_pipeline);
    pass.Draw(3);
}

} // namespace

void start() {
    gfx::DrawTypeDescriptor draw;
    draw.label = "Clear plant marks";
    draw.draw = &drawClear;
    s_drawType = gfx::register_draw_type(draw);
}

void shutdown() {
    gfx::unregister_draw_type(s_drawType);
    s_pipeline = nullptr;
}

void clear() { gfx::push_custom_draw(s_drawType, nullptr, 0); }

} // namespace plant_marks
} // namespace monado
