// See blur_chain.hpp.

#include "blur_chain.hpp"
#include "overlay_pipeline.hpp"

#include <algorithm>
#include <string>

namespace monado {
namespace host {

const char* const BLUR_FUNCTION = R"(
fn blur(source: texture_2d<f32>, linear: sampler, uv: vec2f) -> vec3f {
    let pixel = 1.0 / vec2f(textureDimensions(source));
    var sum = vec3f(0.0);
    for (var y = -1; y <= 1; y++) {
        for (var x = -1; x <= 1; x++) {
            let weight = f32((2 - abs(x)) * (2 - abs(y)));
            sum += textureSampleLevel(source, linear, uv + vec2f(f32(x), f32(y)) * pixel, 0.0).rgb * weight;
        }
    }
    return sum / 16.0;
}
)";

namespace {

constexpr const char* kShader = R"(
@group(0) @binding(0) var linear: sampler;
@group(0) @binding(1) var source: texture_2d<f32>;
@group(0) @binding(2) var smaller: texture_2d<f32>;

const GLOW_SPREAD = 0.68; // the share of the wider glow in each size
const SPREAD_ROWS = 352u; // larger sizes add no glow of their own: it would be narrower the higher the resolution is

@vertex fn vs(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

fn sampleSource(uv: vec2f) -> vec3f {
    return textureSampleLevel(source, linear, uv, 0.0).rgb;
}

// After Marius Bjorge, "Bandwidth-efficient rendering", 2015
@fragment fn shrink(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = 1.0 / vec2f(textureDimensions(source));
    let uv = position.xy * 2.0 * pixel;
    let sum = 4.0 * sampleSource(uv) + sampleSource(uv + vec2f(-pixel.x, -pixel.y)) +
              sampleSource(uv + vec2f(pixel.x, -pixel.y)) + sampleSource(uv + vec2f(-pixel.x, pixel.y)) +
              sampleSource(uv + pixel);
    return vec4f(sum / 8.0, 1.0);
}

@fragment fn grow(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let uv = position.xy / vec2f(textureDimensions(source));
    let spread = select(GLOW_SPREAD, 1.0, textureDimensions(source).y > SPREAD_ROWS);
    return vec4f(mix(sampleSource(uv), blur(smaller, linear, uv), spread), 1.0);
}
)";

} // namespace

wgpu::TextureView createBlurTexture(const wgpu::Device& device, const char* label, uint32_t width, uint32_t height) {
    wgpu::TextureDescriptor descriptor;
    descriptor.label = label;
    descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    descriptor.size = {width, height, 1};
    descriptor.format = BlurChain::FORMAT;
    return device.CreateTexture(&descriptor).CreateView();
}

wgpu::Sampler createLinearSampler(const wgpu::Device& device) {
    wgpu::SamplerDescriptor sampler;
    sampler.magFilter = wgpu::FilterMode::Linear;
    sampler.minFilter = wgpu::FilterMode::Linear;
    return device.CreateSampler(&sampler);
}

BlurChain::Size BlurChain::getLargestSize(uint32_t width, uint32_t height) const {
    Size size = {std::max(1u, (width * mLeastRows + height / 2) / height), mLeastRows};
    for (size_t i = 1; i < MAX_SIZES && size.height * 4 <= height; i++) {
        size = {size.width * 2, size.height * 2};
    }
    return size;
}

BlurChain::Textures& BlurChain::getTextures(const wgpu::Device& device, uint32_t width, uint32_t height) {
    mUses++;
    Textures* oldest = &mTextures[0];
    for (Textures& textures : mTextures) {
        if (textures.width == width && textures.height == height) {
            textures.lastUse = mUses;
            return textures;
        }
        if (textures.lastUse < oldest->lastUse) {
            oldest = &textures;
        }
    }
    // While the size of the window changes, those of before are not needed any more
    constexpr uint64_t KEPT_USES = 8;
    for (Textures& textures : mTextures) {
        if (textures.lastUse + KEPT_USES < mUses) {
            textures = {};
        }
    }
    Textures& textures = *oldest;
    textures = {};
    textures.width = width;
    textures.height = height;
    textures.lastUse = mUses;
    for (Size size = getLargestSize(width, height);; size = {size.width / 2, size.height / 2}) {
        const bool isSmallest = size.height == mLeastRows;
        const size_t i = textures.sizeCount++;
        textures.shrunk[i] = createBlurTexture(device, mLabel, size.width, size.height);
        textures.grown[i] = isSmallest ? textures.shrunk[i] : createBlurTexture(device, mLabel, size.width, size.height);
        if (isSmallest) {
            return textures;
        }
    }
}

void BlurChain::drawStep(const wgpu::Device& device, const wgpu::CommandEncoder& encoder,
                         const wgpu::RenderPipeline& pipeline, const wgpu::TextureView& source,
                         const wgpu::TextureView& smaller, const wgpu::TextureView& target) {
    std::array<wgpu::BindGroupEntry, 3> entries;
    entries[0].binding = 0;
    entries[0].sampler = mSampler;
    entries[1].binding = 1;
    entries[1].textureView = source;
    entries[2].binding = 2;
    entries[2].textureView = smaller;
    wgpu::BindGroupDescriptor descriptor;
    descriptor.layout = pipeline.GetBindGroupLayout(0); // from the shader: only with what the entry point uses
    descriptor.entryCount = smaller != nullptr ? 3 : 2;
    descriptor.entries = entries.data();
    host::drawStep(encoder, mLabel, pipeline, device.CreateBindGroup(&descriptor), target);
}

BlurChain::Result BlurChain::blur(const wgpu::Device& device, const wgpu::CommandEncoder& encoder, uint32_t width,
                                  uint32_t height, const std::function<void(const wgpu::TextureView&)>& drawFirst) {
    if (mShrinkPipeline == nullptr) {
        const std::string code = std::string(BLUR_FUNCTION) + kShader;
        const wgpu::ShaderModule shader = createShader(device, code.c_str());
        mShrinkPipeline = createStepPipeline(device, mLabel, shader, "shrink", FORMAT);
        mGrowPipeline = createStepPipeline(device, mLabel, shader, "grow", FORMAT);
        mSampler = createLinearSampler(device);
    }
    Textures& textures = getTextures(device, width, height);
    const size_t last = textures.sizeCount - 1;
    drawFirst(textures.shrunk[0]);
    for (size_t i = 1; i <= last; i++) {
        drawStep(device, encoder, mShrinkPipeline, textures.shrunk[i - 1], nullptr, textures.shrunk[i]);
    }
    for (size_t i = last; i-- > 0;) {
        drawStep(device, encoder, mGrowPipeline, textures.shrunk[i], textures.grown[i + 1], textures.grown[i]);
    }
    return {textures.grown[0], textures.shrunk[last]};
}

void BlurChain::reset() {
    mShrinkPipeline = nullptr;
    mGrowPipeline = nullptr;
    mSampler = nullptr;
    mTextures = {};
}

} // namespace host
} // namespace monado
