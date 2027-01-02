#include "monolib/lib/CLibLayout.hpp"

#include "kyoshin/menu/ArtCancelMark.hpp"

#include <nw4r/lyt/lyt_texMap.h>

#include <algorithm>
#include <cmath>

namespace art_cancel_mark {
namespace {

constexpr int kRingSize = 128;
alignas(32) u8 sRingTexels[kRingSize * kRingSize * 4]; // GX_TF_RGBA8 (4x4 tiles)

constexpr int kFlashSize = 64;
alignas(32) u8 sFlashTexels[kFlashSize * kFlashSize * 4]; // GX_TF_RGBA8 (4x4 tiles)

void writeRgba8Texel(u8* buf, int width, int x, int y, u8 r, u8 g, u8 b, u8 a) {
    const int tile = (y / 4) * (width / 4) + x / 4;
    const int texel = (y % 4) * 4 + x % 4;
    u8* out = buf + tile * 64 + texel * 2;
    out[0] = a;
    out[1] = r;
    out[32] = g;
    out[33] = b;
}

void drawRingTexture() {
    constexpr float kHalf = kRingSize * 0.5f;
    constexpr float kRingRadius = 46.0f;
    for (int y = 0; y < kRingSize; ++y) {
        for (int x = 0; x < kRingSize; ++x) {
            const float r = std::hypot(x + 0.5f - kHalf, y + 0.5f - kHalf);
            const float dist = std::fabs(r - kRingRadius);

            // Crisp white-cyan core + saturated cyan body + smooth outer halo.
            const float core = std::clamp(1.0f - std::max(0.0f, dist - 1.2f) / 2.2f, 0.0f, 1.0f);
            const float body = std::clamp(1.0f - std::max(0.0f, dist - 2.6f) / 3.4f, 0.0f, 1.0f);
            const float halo = std::clamp(1.0f - dist / 12.5f, 0.0f, 1.0f);
            const float edgeFade = std::clamp((kHalf - 2.0f - r) / 4.0f, 0.0f, 1.0f);

            const float alpha = std::clamp(std::max(body, halo * halo * 0.55f) * edgeFade, 0.0f, 1.0f);
            const float cr = 20.0f + (225.0f - 20.0f) * core;
            const float cg = 215.0f + (254.0f - 215.0f) * core;
            const float cb = 255.0f;

            writeRgba8Texel(sRingTexels, kRingSize, x, y,
                            static_cast<u8>(cr + 0.5f),
                            static_cast<u8>(cg + 0.5f),
                            static_cast<u8>(cb + 0.5f),
                            static_cast<u8>(alpha * 255.0f + 0.5f));
        }
    }
}

void drawFlashTexture() {
    constexpr float kHalf = kFlashSize * 0.5f;
    constexpr float kMaxRadius = 29.0f;
    for (int y = 0; y < kFlashSize; ++y) {
        for (int x = 0; x < kFlashSize; ++x) {
            const float r = std::hypot(x + 0.5f - kHalf, y + 0.5f - kHalf);
            const float norm = std::clamp(1.0f - r / kMaxRadius, 0.0f, 1.0f);
            const float alpha = norm * norm;
            const float core = norm * norm * norm;

            const float cr = 45.0f + (230.0f - 45.0f) * core;
            const float cg = 230.0f + (255.0f - 230.0f) * core;
            const float cb = 255.0f;

            writeRgba8Texel(sFlashTexels, kFlashSize, x, y,
                            static_cast<u8>(cr + 0.5f),
                            static_cast<u8>(cg + 0.5f),
                            static_cast<u8>(cb + 0.5f),
                            static_cast<u8>(alpha * 255.0f + 0.5f));
        }
    }
}

} // namespace

nw4r::lyt::Picture* createRing(float size) {
    static const bool isDrawn = (drawRingTexture(), true);
    static_cast<void>(isDrawn);

    nw4r::lyt::TexMap texture;
    texture.SetImage(sRingTexels);
    texture.SetSize(kRingSize, kRingSize);
    texture.SetTexelFormat(GX_TF_RGBA8);
    auto* picture = new (CLibLayout::getAllocHandle()) nw4r::lyt::Picture(texture);
    picture->SetScale(nw4r::math::VEC2(size / kRingSize, size / kRingSize));
    picture->SetVisible(false);
    return picture;
}

nw4r::lyt::Picture* createFlash(float size) {
    static const bool isDrawn = (drawFlashTexture(), true);
    static_cast<void>(isDrawn);

    nw4r::lyt::TexMap texture;
    texture.SetImage(sFlashTexels);
    texture.SetSize(kFlashSize, kFlashSize);
    texture.SetTexelFormat(GX_TF_RGBA8);
    auto* picture = new (CLibLayout::getAllocHandle()) nw4r::lyt::Picture(texture);
    picture->SetScale(nw4r::math::VEC2(size / kFlashSize, size / kFlashSize));
    picture->SetVisible(false);
    return picture;
}

} // namespace art_cancel_mark
