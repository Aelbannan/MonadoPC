#include "monolib/lib/CLibLayout.hpp"

#include "kyoshin/menu/ChanceArtMark.hpp"

#include <nw4r/lyt/lyt_texMap.h>

#include <algorithm>
#include <cmath>

namespace chance_art_mark {
namespace {

constexpr int kSize = 64;
alignas(32) u8 sTexels[kSize * kSize * 4]; // GX_TF_RGBA8: tiles of 4x4, first alpha and red, then green and blue

// How far the point is outside of the "!" in the middle of the badge: a bar that gets narrower towards the dot below it
float getDistance(float x, float y) {
    const float along = std::clamp((y - 18.5f) / 15.0f, 0.0f, 1.0f);
    const float bar = std::hypot(x - 32.0f, y - (18.5f + 15.0f * along)) - (5.0f - 1.8f * along);
    const float dot = std::hypot(x - 32.0f, y - 45.5f) - 4.2f;
    return std::min(bar, dot);
}

void draw() {
    for (int y = 0; y < kSize; y++) {
        for (int x = 0; x < kSize; x++) {
            const float radius = std::hypot(x + 0.5f - 32.0f, y + 0.5f - 32.0f);
            const float disc = std::clamp(27.5f - radius, 0.0f, 1.0f); // the rest is the white edge
            const float blue = disc * std::clamp(0.5f + getDistance(x + 0.5f, y + 0.5f), 0.0f, 1.0f);
            const float alpha = std::clamp(31.0f - radius, 0.0f, 1.0f);
            const auto mix = [&](float color) { return static_cast<u8>(255.0f + (color - 255.0f) * blue + 0.5f); };
            const int tile = (y / 4) * (kSize / 4) + x / 4;
            const int texel = (y % 4) * 4 + x % 4;
            u8* out = sTexels + tile * 64 + texel * 2;
            out[0] = static_cast<u8>(alpha * 255.0f + 0.5f);
            out[1] = mix(20.0f);
            out[32] = mix(120.0f);
            out[33] = mix(255.0f);
        }
    }
}

} // namespace

nw4r::lyt::Picture* create(float size) {
    static const bool isDrawn = (draw(), true);
    static_cast<void>(isDrawn);

    nw4r::lyt::TexMap texture;
    texture.SetImage(sTexels);
    texture.SetSize(kSize, kSize);
    texture.SetTexelFormat(GX_TF_RGBA8);
    auto* picture = new (CLibLayout::getAllocHandle()) nw4r::lyt::Picture(texture);
    picture->SetScale(nw4r::math::VEC2(size / kSize, size / kSize));
    picture->SetVisible(false);
    return picture;
}

} // namespace chance_art_mark
