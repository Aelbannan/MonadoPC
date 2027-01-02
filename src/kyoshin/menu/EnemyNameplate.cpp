// See EnemyNameplate.hpp.

#include "kyoshin/menu/EnemyNameplate.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CVision.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/object/CActorParam.hpp"
#include "kyoshin/cf/object/CfObject.hpp"
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectEne.hpp"
#include "kyoshin/cf/object/CfObjectObj.hpp"
#include "kyoshin/cf/object/CfObjectPc.hpp"
#include "kyoshin/menu/CMenuEnemyState.hpp"
#include "kyoshin/menu/CMenuVision.hpp"
#include "kyoshin/menu/StatusIcons.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/scn/SplitScreen.hpp"

#include <revolution/GX.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <vector>

namespace enemy_nameplate {
namespace {

// Draws the TexMap 0 currently bound on a named Picture pane of an existing nw4r::lyt::Layout,
// fitted inside (boxX, boxY, boxW, boxH) while preserving the texture's native aspect ratio.
void drawPaneTextureFit(const nw4r::lyt::Layout* layout, const char* paneName,
                        f32 boxX, f32 boxY, f32 boxW, f32 boxH, u8 alpha) {
    if (layout == nullptr) return;
    nw4r::lyt::Pane* pane = layout->GetRootPane()->FindPaneByName(paneName, true);
    if (pane == nullptr || !pane->IsVisible()) return;
    nw4r::lyt::Material* mat = pane->GetMaterial();
    if (mat == nullptr || mat->GetTextureNum() == 0) return;

    const nw4r::lyt::TexMap& map = mat->GetTexMapAry()[0];
    const nw4r::lyt::Size texSize = map.GetSize();
    if (texSize.width <= 0.0f || texSize.height <= 0.0f) return;

    const f32 fit = std::min(boxW / texSize.width, boxH / texSize.height);
    const f32 width = texSize.width * fit;
    const f32 height = texSize.height * fit;
    const f32 x = boxX + (boxW - width) * 0.5f;
    const f32 y = boxY + (boxH - height) * 0.5f;
    page_drawing::drawPicture(map, x, y, width, height, alpha);
}

using page_drawing::Align;
using page_drawing::Style;
using page_drawing::getCommonPicture;

// From left to right. Both ends fade out over `soft`
void drawBand(f32 left, f32 right, f32 y, f32 height, f32 soft, u32 topColor, u32 bottomColor, u8 alpha) {
    page_drawing::setupPlainColor();
    nw4r::lyt::detail::SetVertexFormat(true, 0);
    const f32 xs[] = {left, left + soft, right - soft, right};
    GXBegin(GX_QUADS, GX_VTXFMT0, 12);
    for (int i = 0; i < 3; i++) {
        const auto color = [&](u32 full, int edge) {
            return page_drawing::fade(edge == 0 || edge == 3 ? full & 0xFFFFFF00u : full, alpha);
        };
        GXPosition2f32(xs[i], y);
        GXColor1u32(color(topColor, i));
        GXPosition2f32(xs[i + 1], y);
        GXColor1u32(color(topColor, i + 1));
        GXPosition2f32(xs[i + 1], y + height);
        GXColor1u32(color(bottomColor, i + 1));
        GXPosition2f32(xs[i], y + height);
        GXColor1u32(color(bottomColor, i));
    }
    GXEnd();
}

void drawGradient(f32 x, f32 y, f32 width, f32 height, u32 leftColor, u32 rightColor, u8 alpha) {
    if (width <= 0.0f) return;
    page_drawing::setupPlainColor();
    nw4r::lyt::detail::SetVertexFormat(true, 0);
    const nw4r::ut::Color left = page_drawing::fade(leftColor, alpha), right = page_drawing::fade(rightColor, alpha);
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition2f32(x, y);
    GXColor1u32(left);
    GXPosition2f32(x + width, y);
    GXColor1u32(right);
    GXPosition2f32(x + width, y + height);
    GXColor1u32(right);
    GXPosition2f32(x, y + height);
    GXColor1u32(left);
    GXEnd();
}

u32 mix(u32 from, u32 to, f32 part) {
    u32 result = 0;
    for (const int shift : {24, 16, 8, 0}) {
        const f32 a = static_cast<f32>(from >> shift & 0xFF), b = static_cast<f32>(to >> shift & 0xFF);
        result |= static_cast<u32>(a + (b - a) * part + 0.5f) << shift;
    }
    return result;
}

f32 getWidth(const wchar_t* text, f32 height, const nw4r::ut::Font* font) {
    if (font == nullptr) font = CDeviceFont::getFontInfo(1)->getFont();
    nw4r::ut::TextWriterBase<wchar_t> writer;
    writer.SetFont(*font);
    const f32 scale = height / static_cast<f32>(font->GetHeight());
    writer.SetScale(scale, scale);
    return writer.CalcStringWidth(text, static_cast<int>(std::wcslen(text)));
}

// With a soft dark edge, for a bright background
void drawShadedText(const wchar_t* text, f32 x, f32 y, f32 height, u32 color, u8 alpha, Align align, const nw4r::ut::Font* font) {
    const Style shade = page_drawing::inColor(0x120C08FF);
    const struct { f32 x, y; int part; } kShades[] = {{0.9f, 1.0f, 2}, {-0.6f, 0.5f, 4}, {0.5f, -0.6f, 4}};
    for (const auto& at : kShades) {
        page_drawing::drawText(text, x + at.x, y + at.y, height, shade, static_cast<u8>(alpha / at.part), align, font);
    }
    // Twice, as the font is a thin one
    page_drawing::drawText(text, x - 0.2f, y, height, page_drawing::inColor(color), alpha, align, font);
    page_drawing::drawText(text, x + 0.25f, y, height, page_drawing::inColor(color), alpha, align, font);
}

// By the same steps as the marker of the target
u32 getBannerColor(cf::CfObjectActor* enemy) {
    constexpr u32 kRed = 0x8E2A20CC, kYellow = 0x7E6A1CD4, kNeutral = 0x4A3A32D0, kBlue = 0x24508ED4, kBlack = 0x15151AD0;
    if (CMenuEnemyState::isLevelHidden(enemy)) return kRed;
    cf::CfObjectPc* pc = getCfObjectPc(cf::CfGameManager::getPlayer(CSplitScreen::getHalf()));
    if (pc == nullptr) return kNeutral;
    const s32 difference = static_cast<s32>(enemy->getLevel()) - static_cast<s32>(pc->getLevel());
    return difference >= 6 ? kRed : difference >= 3 ? kYellow : difference <= -6 ? kBlack : difference <= -3 ? kBlue : kNeutral;
}

// The art that an enemy is using now, whose name takes the place of its own
const char* getArtName(cf::CfObjectActor* enemy) {
    if (!enemy->hasActorStatus(cf::ACTOR_STATE_ARTS) && !enemy->hasActorStatus(cf::ACTOR_STATE_ATTACK)) return nullptr;
    const cf::CAttackParam* art = enemy->getMove()->mArts;
    const bool isUsed = art != nullptr && (art->mFlags & cf::CAttackParam::ARTS_FLAG_IS_ARTS) != 0 && art->mCastLeft == 0.0f;
    return isUsed ? art->mName.c_str() : nullptr;
}

constexpr f32 kBannerMiddle = kBannerTop + 10.0f;  // of the texts
constexpr f32 kGaugeY = kBannerTop + kBannerHeight - 5.2f, kGaugeHeight = 3.2f;
constexpr f32 kGaugeLeft = -kBannerHalfWidth + 12.0f, kGaugeWidth = 2.0f * (kBannerHalfWidth - 12.0f);

} // namespace

Nameplate::Nameplate(IWorkEvent* menu) : mPane({0.0f, 0.0f}, [this](u8 alpha) { drawSelf(alpha); }), mLayout(mPane) {
    mLayout.setSize({-320.0f, 224.0f, 320.0f, -224.0f});
    mFont.load(menu);
}

Nameplate::~Nameplate() { mFont.release(); }

bool Nameplate::draw(cf::CfObject* target, const nw4r::lyt::Layout* info, nw4r::lyt::DrawInfo* drawInfo) {
    mTarget = target;
    mInfo = info;
    mDrewMark = false;
    mPane.SetTranslate(nw4r::math::VEC3(0.0f, CSplitScreen::isDrawing() ? -kSplitDrop : 0.0f, 0.0f));
    drawLayout(&mLayout, drawInfo, 0, 1, OutsideArea::Show);
    mTarget = nullptr;
    mInfo = nullptr;
    return mDrewMark;
}

void Nameplate::drawSelf(u8 alpha) {
    cf::CfObjectActor* actor = getObjectActor(mTarget);
    if (actor == nullptr) return;
    const cf::CfObjectEne* enemy = getObjectEne(mTarget);
    const int frame = enemy != nullptr ? BdatGetU8Direct(cf::CfBdat::spCurBtlEneListFileData, "frame", enemy->mDataIndex) : 0;
    drawBanner(getBannerColor(actor), frame, alpha);
    drawGauge(actor, alpha);
    drawTexts(actor, alpha);
    drawSenses(actor, alpha);
    drawStatuses(actor, alpha);
}

void Nameplate::drawBanner(u32 color, int frame, u8 alpha) {
    const bool hasOrnament = frame == 1 || frame == 2;
    // The one behind the level in the original, 96 wide, which fades out over its left third
    TPLPalette* banner = getCommonPicture("mf80_tginf00_bsgr01.tpl");
    const f32 half = kBannerHalfWidth + (hasOrnament ? 2.0f : 14.0f), soft = hasOrnament ? 12.0f : 44.0f;
    constexpr f32 kSolid = 0.4f;
    const Style style = {color & 0xFFFFFF00u, color | 0xFFu, 0xFFFFFFFF, 0xFFFFFFFF};
    const u8 bannerAlpha = static_cast<u8>(alpha * (color & 0xFF) / 255);
    page_drawing::drawPicture(banner, -half, kBannerTop, soft, kBannerHeight, bannerAlpha, style, {0.0f, 0.5f, kSolid, 0.5f});
    page_drawing::drawPicture(banner, soft - half, kBannerTop, 2.0f * (half - soft), kBannerHeight, bannerAlpha, style, {kSolid, 0.5f, 0.9f, 0.5f});
    page_drawing::drawPicture(banner, half - soft, kBannerTop, soft, kBannerHeight, bannerAlpha, style, {kSolid, 0.5f, 0.0f, 0.5f});
    drawBand(-half, half, kBannerTop, kBannerHeight * 0.5f, soft, 0xFFF0DC2C, 0xFFF0DC00, alpha);
    drawBand(-half, half, kBannerTop + kBannerHeight * 0.5f, kBannerHeight * 0.5f, soft, 0x00000000, 0x00000058, alpha);
    if (!hasOrnament) return;

    // Silver for a unique monster, gold for a boss
    TPLPalette* ornament = getCommonPicture(frame == 1 ? "mf80_info00_tgmk01.tpl" : "mf80_info00_tgmk02.tpl");
    const Style metal = frame == 1 ? Style{0x1C181400, 0xF6F2EAFF, 0xFFFFFFFF, 0xFFFFFFFF} : Style{0x2A1A0800, 0xF8DC9CFF, 0xFFFFFFFF, 0xFFFFFFFF};
    const f32 width = frame == 1 ? 21.0f : 24.5f, height = frame == 1 ? 50.0f : 51.0f;
    const f32 x = kBannerHalfWidth + (frame == 1 ? -4.0f : -5.0f), y = kBannerTop + (kBannerHeight - height) * 0.5f;
    page_drawing::drawPicture(ornament, -x - width, y, width, height, alpha, metal);
    page_drawing::drawPicture(ornament, x, y, width, height, alpha, metal, {1.0f, 0.0f, 0.0f, 1.0f});
}

void Nameplate::drawTexts(cf::CfObjectActor* actor, u8 alpha) {
    constexpr f32 kNameHeight = 21.0f, kLevelHeight = 16.5f, kLabelHeight = 12.5f, kLevelX = -kBannerHalfWidth + 20.0f;
    constexpr f32 kNameWidth = 184.0f;
    const nw4r::ut::Font* font = mFont.getFor(L"Lv 0123456789?");
    wchar_t level[8] = L"???";
    if (!CMenuEnemyState::isLevelHidden(actor)) {
        std::swprintf(level, 8, L"%u", static_cast<unsigned>(actor->getLevel()));
    }
    drawShadedText(L"Lv", kLevelX, kBannerMiddle + 1.0f, kLabelHeight, 0xD8CCB8FF, alpha, Align::Left, font);
    drawShadedText(level, kLevelX + getWidth(L"Lv", kLabelHeight, font) + 3.0f, kBannerMiddle, kLevelHeight, 0xFAF6EEFF, alpha, Align::Left, font);

    const char* art = getArtName(actor);
    wchar_t name[96] = {};
    Utf8ToWcsCopyFix(art != nullptr ? art : actor->getObjectName(), name, 96);
    font = mFont.getFor(name);
    const f32 width = getWidth(name, kNameHeight, font);
    const f32 height = width > kNameWidth ? kNameHeight * kNameWidth / width : kNameHeight;
    drawShadedText(name, 0.0f, kBannerMiddle, height, art != nullptr ? 0xFF6450FF : 0xFAF6EEFF, alpha, Align::Center, font);
}

void Nameplate::drawSenses(cf::CfObjectActor* actor, u8 alpha) {
    const char* name = nullptr;
    switch (*actor->getDetects()) {
    case cf::CActorParam::DETECT_SIGHT: name = "mf80_tginf00_enmk00.tpl"; break;
    case cf::CActorParam::DETECT_SOUND: name = "mf80_tginf00_enmk01.tpl"; break;
    case cf::CActorParam::DETECT_ARTS: name = "mf80_tginf00_enmk02.tpl"; break;
    }
    constexpr f32 kX = kBannerHalfWidth - 34.0f, kWidth = 16.0f, kHeight = 13.3f, kDotsWidth = 15.0f, kDotsHeight = 5.0f;
    if (name != nullptr) {
        page_drawing::drawPicture(getCommonPicture(name), kX - kWidth * 0.5f, kBannerMiddle - kHeight * 0.5f, kWidth, kHeight, alpha);
    }
    if (name == nullptr && !actor->isAssist()) return;
    // Bright when it helps others in a battle, as in the original, else only a decoration
    const u8 dotsAlpha = actor->isAssist() ? alpha : static_cast<u8>(alpha / 4);
    TPLPalette* dots = getCommonPicture("mf80_tginf00_enmk03.tpl");
    page_drawing::drawPicture(dots, kX + 7.0f, kBannerMiddle - kDotsHeight * 0.5f, kDotsWidth, kDotsHeight, dotsAlpha);
    page_drawing::drawPicture(dots, kX - 7.0f - kDotsWidth, kBannerMiddle - kDotsHeight * 0.5f, kDotsWidth, kDotsHeight, dotsAlpha,
                              page_drawing::kPlain, {1.0f, 0.0f, 0.0f, 1.0f});
}

void Nameplate::drawGauge(cf::CfObjectActor* actor, u8 alpha) {
    page_drawing::drawRect(kGaugeLeft - 0.6f, kGaugeY - 0.6f, kGaugeWidth + 1.2f, kGaugeHeight + 1.2f, 0x0C080670, alpha);
    page_drawing::drawRect(kGaugeLeft, kGaugeY, kGaugeWidth, kGaugeHeight, 0xC8AC8030, alpha);

    constexpr u32 kStart = 0xEE6A4CFF, kEnd = 0xFFD860FF;
    const f32 maxHp = actor->getMaxHp();
    const f32 now = getRatioAfter(actor->getHp(), maxHp, 0.0f);
    f32 left = now;
    const cf::CVisionSub* vision = cf::CBattleManager::getInstance()->getActiveVision();
    // The same conditions as in CMenuEnemyState::updateVisionDamage
    const bool isForeseen = vision != nullptr && (vision->mFlags & cf::CVisionSub::VISION_FATAL) == 0 &&
                            vision->mTargetId != 0 && vision->mTargetId == actor->getObjectId();
    if (isForeseen) {
        left = getRatioAfter(actor->getHp(), maxHp, static_cast<f32>(const_cast<cf::CVisionSub*>(vision)->getVisionDamage()));
        page_drawing::drawRect(kGaugeLeft, kGaugeY, kGaugeWidth * now, kGaugeHeight, 0xD81610FF, alpha);
    }
    left = std::min(left, now); // a heal is not shown
    drawGradient(kGaugeLeft, kGaugeY, kGaugeWidth * left, kGaugeHeight, kStart, mix(0xFFA850FF, kEnd, left), alpha);
    drawGradient(kGaugeLeft, kGaugeY, kGaugeWidth * left, kGaugeHeight * 0.4f, 0xFFFFFF50, 0xFFFFFF70, alpha);
    if (left > 0.0f) {
        constexpr f32 kGlint = 11.0f;
        const f32 tip = kGaugeLeft + kGaugeWidth * left, y = kGaugeY + kGaugeHeight * 0.5f;
        page_drawing::drawPicture(getCommonPicture("mf00_reg00_winef01.tpl"), tip - kGlint * 0.5f, y - kGlint * 0.5f, kGlint, kGlint, alpha,
                                  {0xFFD86000, 0xFFF4C8FF, 0xFFFFFFFF, 0xFFFFFFFF});
    }
    if (isForeseen && (vision->mFlags & cf::CVisionSub::VISION_TARGET_DIES) != 0) { // it dies
        page_drawing::drawPicture(getCommonPicture("mf71_btl80_ftr_mk00.tpl"), kGaugeLeft + kGaugeWidth - 6.0f, kGaugeY - 6.0f, 13.0f, 13.0f, alpha);
    }
}

void Nameplate::drawStatuses(cf::CfObjectActor* actor, u8 alpha) {
    const StatusRowLayout layout = getStatusRowLayout(CSplitScreen::isDrawing());
    if (status_icons::isDetailed()) {
        status_icons::drawNameplateRow(status_icons::getRows(actor), -layout.edge, layout.edge, layout.y,
                                       layout.iconSize, alpha, layout.iconPlaces);
    } else {
        drawPaneTextureFit(mInfo, "pic_status_g", -layout.edge, layout.y, layout.iconSize, layout.iconSize, alpha);
        drawPaneTextureFit(mInfo, "pic_status_b", layout.edge - layout.iconSize, layout.y, layout.iconSize, layout.iconSize, alpha);
    }

    const status_icons::Mark mark = status_icons::getMark(actor);
    if (mark.step == status_icons::Step::None && !mark.unstoppable) return;

    // Centered above the banner, between the buff and debuff rows
    nw4r::math::MTX34 mtx;
    PSMTXCopy(mPane.GetGlobalMtx(), mtx);
    mtx._03 -= mtx._01 * layout.markY;
    mtx._13 -= mtx._11 * layout.markY;
    mtx._00 *= layout.markScale;
    mtx._11 *= -layout.markScale; // y downwards, as in page_drawing::Pane
    GXLoadPosMtxImm(mtx, GX_PNMTX0);
    status_icons::drawMark(mark, alpha);
    mDrewMark = true;
}

namespace {

// Changes panes until the end of the drawing: the same layouts are the large display when the setting is off, and their
// animations go on
class PaneChanges {
public:
    explicit PaneChanges(const nw4r::lyt::Layout* layout) : mRoot(layout->GetRootPane()) {}
    ~PaneChanges() {
        for (auto it = mOld.rbegin(); it != mOld.rend(); ++it) {
            it->pane->SetTranslate(it->translate);
            it->pane->SetScale(it->scale);
            it->pane->SetSize(it->size);
            if (it->hasColors) {
                it->pane->SetVtxColor(nw4r::lyt::VERTEXCOLOR_RT, it->rightTop);
                it->pane->SetVtxColor(nw4r::lyt::VERTEXCOLOR_RB, it->rightBottom);
            }
        }
        for (const auto& saved : mStraightEnds) saved.picture->SetTexCoord(0, saved.coords);
    }
    PaneChanges(const PaneChanges&) = delete;
    PaneChanges& operator=(const PaneChanges&) = delete;

    void move(const char* name, f32 right, f32 up) {
        change(name, [&](nw4r::lyt::Pane& pane) {
            const nw4r::math::VEC3 old = pane.GetTranslate();
            pane.SetTranslate(nw4r::math::VEC3(old.x + right, old.y + up, old.z));
        });
    }
    void scale(const char* name, f32 x, f32 y) {
        change(name, [&](nw4r::lyt::Pane& pane) {
            const nw4r::math::VEC2 old = pane.GetScale();
            pane.SetScale(nw4r::math::VEC2(old.x * x, old.y * y));
        });
    }
    // The middle and the right part of a plate, whose left part is `first` wide. The pictures at their ends keep their shape
    void resizePlate(const char* middle, const char* end, f32 first, f32 middleWidth, f32 endWidth, bool fadesOut) {
        change(middle, [&](nw4r::lyt::Pane& pane) { pane.SetSize({middleWidth, pane.GetSize().height}); });
        change(end, [&](nw4r::lyt::Pane& pane) {
            pane.SetTranslate(nw4r::math::VEC3(first * 0.5f + middleWidth, 0.0f, 0.0f));
            pane.SetSize({endWidth, pane.GetSize().height});
            if (fadesOut) {
                for (const u32 corner : {nw4r::lyt::VERTEXCOLOR_RT, nw4r::lyt::VERTEXCOLOR_RB}) {
                    nw4r::ut::Color color = pane.GetVtxColor(corner);
                    color.a = 0;
                    pane.SetVtxColor(corner, color);
                }
            }
        }, true);
    }
    // The end of the plate of the art is slanted in the original. Here it fades out like those of the damage and the time,
    // which show this part of the same picture
    void straightenEnd(const char* name) {
        if (auto* picture = nw4r::ut::DynamicCast<nw4r::lyt::Picture*>(mRoot->FindPaneByName(name, true))) {
            if (const nw4r::lyt::detail::TexCoord* old = picture->GetTexCoord(0)) {
                SavedTexCoord saved;
                saved.picture = picture;
                for (int c = 0; c < nw4r::lyt::VERTEXCOLOR_MAX; c++) saved.coords[c] = (*old)[c];
                mStraightEnds.push_back(saved);
                nw4r::lyt::detail::TexCoord coords;
                for (int c = 0; c < nw4r::lyt::VERTEXCOLOR_MAX; c++) coords[c] = (*old)[c];
                coords[nw4r::lyt::VERTEXCOLOR_RT].x = 0.6f;
                coords[nw4r::lyt::VERTEXCOLOR_RB].x = 0.6f;
                picture->SetTexCoord(0, coords);
            }
        }
    }

private:
    struct SavedTexCoord {
        nw4r::lyt::Picture* picture;
        nw4r::lyt::detail::TexCoord coords;
    };

    struct Old {
        nw4r::lyt::Pane* pane;
        nw4r::math::VEC3 translate;
        nw4r::math::VEC2 scale;
        nw4r::lyt::Size size;
        bool hasColors;
        nw4r::ut::Color rightTop, rightBottom;
    };

    template <typename Change>
    void change(const char* name, const Change& apply, bool hasColors = false) {
        nw4r::lyt::Pane* pane = mRoot->FindPaneByName(name, true);
        if (pane == nullptr) return;
        mOld.push_back({pane, pane->GetTranslate(), pane->GetScale(), pane->GetSize(), hasColors, {}, {}});
        if (hasColors) {
            mOld.back().rightTop = pane->GetVtxColor(nw4r::lyt::VERTEXCOLOR_RT);
            mOld.back().rightBottom = pane->GetVtxColor(nw4r::lyt::VERTEXCOLOR_RB);
        }
        apply(*pane);
    }

    nw4r::lyt::Pane* mRoot;
    std::vector<Old> mOld;
    std::vector<SavedTexCoord> mStraightEnds;
};

} // namespace

void drawCompactVision(const CMenuVisionEntry entries[6], nw4r::lyt::DrawInfo* drawInfo, f32 drop) {
    using Tiles = VisionTiles;
    // The places of the tiles in the layout. An animation shifts them from there, which stays
    constexpr struct { const char* pane; f32 x, y; } kOriginal[6] = {
        {"nul_enemmy", -119.0f, 178.0f}, {"nul_action", 56.0f, 178.0f}, {"nul_target", 172.0f, 178.0f},
        {"nul_damage", 242.0f, 178.0f}, {"nul_timegage", 55.0f, 148.0f}, {"nul_time", 251.0f, 148.0f},
    };
    constexpr f32 kActionLeft = Tiles::getLeft(0) + Tiles::kPortraitStep, kDamageLeft = Tiles::getLeft(1) + Tiles::kPortraitStep;
    constexpr f32 kGaugeRight = Tiles::kTimeLeft + 12.0f;
    constexpr f32 kGaugeX = Tiles::getLeft(2) + 224.0f;
    // From the left ends of the plates to the middles of their panes, as in the layout
    constexpr f32 kPlaces[6] = {Tiles::getLeft(0) + 40.0f, kActionLeft + 155.0f, Tiles::getLeft(1) + 40.0f,
                                kDamageLeft + 50.0f, kGaugeX, Tiles::kTimeLeft + 68.0f};
    constexpr int kRows[6] = {0, 0, 1, 1, 2, 2};

    for (int i = 0; i < 6; i++) {
        if (entries[i].mState == CMenuVisionEntry::STATE_IDLE) continue;
        nw4r::lyt::Layout* layout = entries[i].mLayout;
        PaneChanges changes(layout);
        changes.scale("nul_proportion", Tiles::kScale, Tiles::kScale);
        changes.move("nul_proportion", 320.0f * (1.0f - Tiles::kScale), 224.0f - Tiles::kMargin - Tiles::kTop * Tiles::kScale - drop);
        changes.move(kOriginal[i].pane, kPlaces[i] - kOriginal[i].x, Tiles::getY(kRows[i]) - kOriginal[i].y);
        switch (i) {
        case 1: {
            constexpr f32 kEnd = 115.0f, kMiddle = Tiles::kRight - kActionLeft - 40.0f - kEnd;
            changes.resizePlate("pic_plate01_01", "pic_plate01_02", 40.0f, kMiddle, kEnd, true);
            changes.resizePlate("pic_plate01_b01", "pic_plate01_b02", 40.0f, kMiddle, kEnd, true);
            changes.straightenEnd("pic_plate01_02");
            changes.straightenEnd("pic_plate01_b02");
            // The name in the middle of what can be seen, smaller when it is long. Read from the text box so it keeps its
            // size while the vision leaves (after getActiveVision() becomes null).
            constexpr f32 kTextX = (kActionLeft + Tiles::kRight) * 0.5f - 2.0f, kTextWidth = Tiles::kRight - kActionLeft - 44.0f;
            changes.move("nul_actionfont", kTextX - kPlaces[i] + 36.0f, 0.0f);
            if (auto* textBox = nw4r::ut::DynamicCast<nw4r::lyt::TextBox*>(layout->GetRootPane()->FindPaneByName("txt_action_00", true))) {
                const wchar_t* name = textBox->GetString();
                if (name != nullptr && name[0] != L'\0') {
                    const f32 width = getWidth(name, 19.0f * 0.89f, nullptr);
                    if (width > kTextWidth) changes.scale("nul_actionfont", kTextWidth / width, kTextWidth / width);
                }
            }
            break;
        }
        case 3: {
            constexpr f32 kEnd = 115.0f, kMiddle = Tiles::kRight - kDamageLeft - 40.0f - kEnd;
            changes.resizePlate("pic_plate03_01", "pic_plate03_02", 40.0f, kMiddle, kEnd, true);
            changes.resizePlate("pic_plate03_b_01", "pic_plate03_b_02", 40.0f, kMiddle, kEnd, true);
            break;
        }
        case 4: {
            constexpr f32 kMiddle = kGaugeRight - Tiles::getLeft(2) - 52.0f, kBarX = (Tiles::getLeft(2) + kGaugeRight) * 0.5f;
            changes.resizePlate("pic_plate04_01", "pic_plate04_02", 26.0f, kMiddle, 26.0f, false);
            changes.resizePlate("pic_plate04_b_01", "pic_plate04_b_02", 26.0f, kMiddle, 26.0f, false);
            for (const char* gauge : {"nul_gage", "nul_gage_b"}) {
                changes.move(gauge, kBarX - kGaugeX + 44.0f, 0.0f);
                changes.scale(gauge, (kGaugeRight - Tiles::getLeft(2) - 50.0f) / 304.0f, 1.0f);
            }
            break;
        }
        case 5: {
            constexpr f32 kMiddle = 14.0f, kEnd = Tiles::kRight - Tiles::kTimeLeft - 26.0f - kMiddle;
            changes.resizePlate("pic_plate05_01", "pic_plate05_02", 26.0f, kMiddle, kEnd, true);
            changes.resizePlate("pic_plate05_b01", "pic_plate05_b02", 26.0f, kMiddle, kEnd, true);
            break;
        }
        }
        drawLayout(layout, drawInfo, 0, 1);
    }
}

} // namespace enemy_nameplate
