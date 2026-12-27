#pragma once

// Pipelines that draw a shader over the whole picture. Only for the files that see Aurora's headers.

#include <aurora/gfx.hpp>

#include <array>

namespace monado {
namespace host {

inline wgpu::ShaderModule createShader(const wgpu::Device& device, const char* code) {
    wgpu::ShaderSourceWGSL source;
    source.code = code;
    wgpu::ShaderModuleDescriptor descriptor;
    descriptor.nextInChain = &source;
    return device.CreateShaderModule(&descriptor);
}

// For the passes with the layout of `context`. The vertex shader is `vs`. Colors are premultiplied, the
// frame buffer keeps its alpha, and depth is neither tested nor changed.
inline wgpu::RenderPipeline createOverlayPipeline(const aurora::gfx::DrawContext& context,
                                                  const char* label, const char* code,
                                                  const char* fragmentEntryPoint) {
    const wgpu::ShaderModule shader = createShader(context.device, code);

    wgpu::BlendState blend;
    blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One,
                   wgpu::BlendFactor::OneMinusSrcAlpha};
    blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::Zero, wgpu::BlendFactor::One};

    std::array<wgpu::ColorTargetState, aurora::gfx::MaxColorAttachments> targets{};
    for (uint32_t i = 0; i < context.layout.colorAttachmentCount; i++) {
        targets[i].format = context.layout.colorAttachments[i].format;
        targets[i].writeMask = wgpu::ColorWriteMask::None;
    }
    wgpu::ColorTargetState& scene = targets[aurora::gfx::SceneColorAttachmentIndex];
    scene.blend = &blend;
    scene.writeMask =
        wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green | wgpu::ColorWriteMask::Blue;

    wgpu::FragmentState fragment;
    fragment.module = shader;
    fragment.entryPoint = fragmentEntryPoint;
    fragment.targetCount = context.layout.colorAttachmentCount;
    fragment.targets = targets.data();

    wgpu::DepthStencilState depth;
    depth.format = context.layout.depthStencilFormat;
    depth.depthWriteEnabled = wgpu::OptionalBool::False;
    depth.depthCompare = wgpu::CompareFunction::Always;

    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.label = label;
    descriptor.vertex.module = shader;
    descriptor.vertex.entryPoint = "vs";
    descriptor.fragment = &fragment;
    if (depth.format != wgpu::TextureFormat::Undefined) {
        descriptor.depthStencil = &depth;
    }
    descriptor.multisample.count = context.layout.sampleCount;
    return context.device.CreateRenderPipeline(&descriptor);
}

} // namespace host
} // namespace monado
