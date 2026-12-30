#pragma once

// A soft and wide blur, for light that glows: a picture is shrunk again and again, and then blurred on its way back from
// the smallest to the largest. Each size adds a glow twice as wide as the one before, so together they fade out softly.
// Only for the files that see Aurora's headers, and there for the render thread.

#include <aurora/gfx.hpp>

#include <array>
#include <cstdint>
#include <functional>

namespace monado {
namespace host {

// A function for shaders: blur(source, linear, uv) smooths a picture while it is enlarged.
extern const char* const BLUR_FUNCTION;

class BlurChain {
public:
    struct Size {
        uint32_t width, height;
    };
    struct Result {
        wgpu::TextureView blurred;  // of the largest size
        wgpu::TextureView smallest; // of the picture before the blur
    };
    static constexpr wgpu::TextureFormat FORMAT = wgpu::TextureFormat::RGBA16Float;

    // The label is also the name for the timings. The smallest size has this many rows, whatever the resolution is: so
    // the glow is as wide in all of them. 11 times a power of two.
    constexpr BlurChain(const char* label, uint32_t leastRows) : mLabel(label), mLeastRows(leastRows) {}

    // Of the picture to start with: the smallest doubled as often as it stays within half of the viewport. Each pixel
    // then covers less than 4x4 of the viewport.
    Size getLargestSize(uint32_t width, uint32_t height) const;

    // `drawFirst` draws the picture to blur into a texture of the largest size.
    Result blur(const wgpu::Device& device, const wgpu::CommandEncoder& encoder, uint32_t width, uint32_t height,
                const std::function<void(const wgpu::TextureView&)>& drawFirst);

    void reset(); // for the shutdown

private:
    static constexpr size_t MAX_SIZES = 10;

    // The textures for viewports of one size
    struct Textures {
        uint32_t width = 0, height = 0; // of the viewport
        uint64_t lastUse = 0;
        size_t sizeCount = 0;
        std::array<wgpu::TextureView, MAX_SIZES> shrunk; // the largest first
        std::array<wgpu::TextureView, MAX_SIZES> grown;  // the last one is the same as in `shrunk`
    };

    Textures& getTextures(const wgpu::Device& device, uint32_t width, uint32_t height);
    void drawStep(const wgpu::Device& device, const wgpu::CommandEncoder& encoder, const wgpu::RenderPipeline& pipeline,
                  const wgpu::TextureView& source, const wgpu::TextureView& smaller, const wgpu::TextureView& target);

    const char* mLabel;
    uint32_t mLeastRows;
    wgpu::RenderPipeline mShrinkPipeline;
    wgpu::RenderPipeline mGrowPipeline;
    wgpu::Sampler mSampler;
    std::array<Textures, 4> mTextures; // for split views, which can differ in size
    uint64_t mUses = 0;
};

wgpu::TextureView createBlurTexture(const wgpu::Device& device, const char* label, uint32_t width, uint32_t height);
wgpu::Sampler createLinearSampler(const wgpu::Device& device);

} // namespace host
} // namespace monado
