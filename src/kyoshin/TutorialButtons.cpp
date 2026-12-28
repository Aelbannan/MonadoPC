#include "kyoshin/TutorialButtons.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "monado/button_prompts.hpp"
#include "monolib/device/CDeviceSC.hpp"

#include <cstdio>
#include <iterator>

namespace {

constexpr u8 kNoButton = 255; // only cover more of the painted one

struct PaintedButton {
    u8 tutorial, page; // the page counts from 1, as in the names of the files
    u8 button;         // number of its picture, mf00_com00_btn*.tpl
    // In the pixels of the painted picture
    s16 x, y, width, height;                     // where the new one goes
    s16 oldX, oldY, oldWidth, oldHeight;         // the painted one
    s16 backX, backY;                            // a pixel with the color around it
};

// Of the English pictures: kClassic for cttrl_i*.tpl, kNunchuk for rttrl_i*.tpl. The port has no other languages.
#include "kyoshin/TutorialButtonsTables.inc"

constexpr int kPictureWidth = 640;
constexpr int kPictureHeight = 308;

void drawQuad(const nw4r::lyt::Pane& pane, nw4r::lyt::Material& material, nw4r::ut::Color color, u8 alpha, f32 x, f32 y, f32 width, f32 height,
              const nw4r::lyt::detail::TexCoord& coords) {
    const f32 scaleX = pane.GetSize().width / kPictureWidth;
    const f32 scaleY = pane.GetSize().height / kPictureHeight;
    nw4r::math::VEC2 base = pane.GetVtxPos();
    base.x += x * scaleX;
    base.y -= y * scaleY;

    nw4r::ut::Color colors[4] = {color, color, color, color};
    const bool usesColors = material.SetupGX(nw4r::lyt::detail::IsModulateVertexColor(colors, alpha), alpha);
    nw4r::lyt::detail::SetVertexFormat(usesColors, 1);
    nw4r::lyt::detail::DrawQuad(base, nw4r::lyt::Size(width * scaleX, height * scaleY), 1, &coords,
                                usesColors ? colors : nullptr, alpha);
}

} // namespace

CTutorialButtons::CTutorialButtons() : mTutorialId(0), mPage(0), mIsClassic(false) {
    mbUserAllocated = true; // the layout leaves it alone
}

void CTutorialButtons::setPage(u8 tutorialId, s8 page, bool isClassic) {
    mTutorialId = tutorialId;
    mPage = page;
    mIsClassic = isClassic;
}

bool CTutorialButtons::IsOutsideView(const nw4r::lyt::DrawInfo&) const {
    return false; // it has no size of its own
}

void CTutorialButtons::DrawSelf(const nw4r::lyt::DrawInfo& rInfo) {
    if (!monado::gButtonsReplaced || CDeviceSC::getLanguage() != SC_LANG_EN) {
        return;
    }
    nw4r::lyt::Pane* picture = GetParent();
    nw4r::lyt::Material* material = picture->GetMaterial();
    nw4r::lyt::ArcResourceAccessor* pictures = CUICfManager::getArcResourceAccessor();
    if (material == nullptr || pictures == nullptr) {
        return;
    }
    const u8 alpha = picture->GetGlbAlpha();
    if (alpha == 0) {
        return; // the background is drawn opaque
    }
    const nw4r::lyt::TexMap painted = material->GetTexture(0);
    picture->LoadMtx(rInfo);

    const PaintedButton* const begin = mIsClassic ? std::begin(kClassic) : std::begin(kNunchuk);
    const PaintedButton* const end = mIsClassic ? std::end(kClassic) : std::end(kNunchuk);
    for (const PaintedButton* it = begin; it != end; ++it) {
        const PaintedButton& button = *it;
        if (button.tutorial != mTutorialId || button.page != mPage + 1) {
            continue;
        }
        TPLPalette* palette = nullptr;
        if (button.button != kNoButton) {
            char name[0x20];
            std::snprintf(name, sizeof(name), "mf00_com00_btn%02d.tpl", button.button);
            palette = static_cast<TPLPalette*>(
                pictures->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, name, nullptr));
            if (palette == nullptr) {
                continue; // better the painted one than none
            }
        }

        // The background, from a single pixel of the picture. What is behind the picture is black: while it fades in,
        // darkening the color is the same as blending, but does not let the painted button through.
        const nw4r::math::VEC2 back((button.backX + 0.5f) / kPictureWidth, (button.backY + 0.5f) / kPictureHeight);
        const nw4r::lyt::detail::TexCoord backCoords = {back, back, back, back};
        drawQuad(*picture, *material, nw4r::ut::Color(alpha, alpha, alpha, 255), 255, button.oldX, button.oldY,
                 button.oldWidth, button.oldHeight, backCoords);
        if (palette == nullptr) {
            continue;
        }

        const nw4r::lyt::TexMap texture(palette, 0);
        material->SetTexture(0, texture);
        const nw4r::lyt::detail::TexCoord whole = {nw4r::math::VEC2(0.0f, 0.0f), nw4r::math::VEC2(1.0f, 0.0f),
                                                   nw4r::math::VEC2(0.0f, 1.0f), nw4r::math::VEC2(1.0f, 1.0f)};
        drawQuad(*picture, *material, 0xFFFFFFFF, alpha, button.x, button.y, button.width, button.height, whole);
        material->SetTexture(0, painted);
    }
}
