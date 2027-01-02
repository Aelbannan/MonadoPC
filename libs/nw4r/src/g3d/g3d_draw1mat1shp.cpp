#include <nw4r/g3d.h>

#include <nw4r/ut.h>

#include <monolib/scn/ModelLighting.hpp>

#include <revolution/BASE.h>
#include <revolution/GX.h>

#include <cmath>

namespace nw4r {
namespace g3d {
namespace detail {

#ifdef TARGET_PC
namespace {
bool sDepthOnlyStateReady = false;
int sDepthOnlyCull = -1;
int sDepthOnlyZModeKey = -1;
} // namespace

void ResetDepthOnlyShadowState() {
    sDepthOnlyStateReady = false;
    sDepthOnlyCull = -1;
    sDepthOnlyZModeKey = -1;
}
#endif

void LoadMaterial(ResMat mat, u32 ctrl, Draw1Mat1ShpSwap *pSwap, G3DState::IndMtxOp *pIndMtxOp, bool bIgnoreMaterial) {
    if (!bIgnoreMaterial) {
        ResMatMisc misc;

        if (pSwap == NULL || !pSwap->misc.IsValid()) {
            misc = mat.GetResMatMisc();
        } else {
            misc = pSwap->misc;
        }

        int fogID = misc.GetFogIdx();
        G3DState::LoadFog(fogID);
        G3DState::LoadResMatMisc(misc);

        if (pSwap == NULL || !pSwap->tlutObj.IsValid()) {
            G3DState::LoadResTlutObj(mat.GetResTlutObj());
        } else {
            G3DState::LoadResTlutObj(pSwap->tlutObj);
        }

        if (pSwap == NULL || !pSwap->texObj.IsValid()) {
            G3DState::LoadResTexObj(mat.GetResTexObj());
        } else {
            G3DState::LoadResTexObj(pSwap->texObj);
        }

        if (pSwap == NULL || !pSwap->genMode.IsValid()) {
            G3DState::LoadResGenMode(mat.GetResGenMode());
        } else {
            G3DState::LoadResGenMode(pSwap->genMode);
        }

        if (pSwap == NULL || !pSwap->tev.IsValid()) {
            G3DState::LoadResTev(mat.GetResTev());
        } else {
            G3DState::LoadResTev(pSwap->tev);
        }

        if (pSwap == NULL || !pSwap->pix.IsValid()) {
            G3DState::LoadResMatPix(mat.GetResMatPix());
        } else {
            G3DState::LoadResMatPix(pSwap->pix);
        }

        if (pSwap == NULL || !pSwap->tevColor.IsValid()) {
            G3DState::LoadResMatTevColor(mat.GetResMatTevColor());
        } else {
            G3DState::LoadResMatTevColor(pSwap->tevColor);
        }

        if (pSwap == NULL || !pSwap->indMtxAndScale.IsValid()) {
            if (pIndMtxOp != NULL) {
                G3DState::LoadResMatIndMtxAndScale(mat.GetResMatIndMtxAndScale(), *pIndMtxOp);
            } else {
                G3DState::LoadResMatIndMtxAndScale(mat.GetResMatIndMtxAndScale());
            }
        } else {
            if (pIndMtxOp != NULL) {
                G3DState::LoadResMatIndMtxAndScale(pSwap->indMtxAndScale, *pIndMtxOp);
            } else {
                G3DState::LoadResMatIndMtxAndScale(pSwap->indMtxAndScale);
            }
        }

        u32 diffColorMask, diffAlphaMask;
        u32 specColorMask, specAlphaMask;

        GXColor ambColor;
        AmbLightObj ambLight;

        G3DState::LoadLightSet(
            misc.GetLightSetIdx(), &diffColorMask, &diffAlphaMask, &specColorMask, &specAlphaMask, &ambLight
        );

        ambColor.r = ambLight.r;
        ambColor.g = ambLight.g;
        ambColor.b = ambLight.b;
        ambColor.a = ambLight.a;

        if (pSwap == NULL || !pSwap->chan.IsValid()) {
            G3DState::LoadResMatChan(
                mat.GetResMatChan(), diffColorMask, diffAlphaMask, specColorMask, specAlphaMask, ambColor,
                (ctrl & DRAW1MAT1SHP_CTRL_FORCE_LIGHTOFF) ? true : false
            );
        } else {
            G3DState::LoadResMatChan(
                pSwap->chan, diffColorMask, diffAlphaMask, specColorMask, specAlphaMask, ambColor,
                (ctrl & DRAW1MAT1SHP_CTRL_FORCE_LIGHTOFF) ? true : false
            );
        }

        if (pSwap == NULL || !pSwap->texCoordGen.IsValid()) {
            G3DState::LoadResMatTexCoordGen(mat.GetResMatTexCoordGen());
        } else {
            G3DState::LoadResMatTexCoordGen(pSwap->texCoordGen);
        }

        if (pSwap == NULL || !pSwap->texSrt.IsValid()) {
            G3DState::LoadResTexSrt(mat.GetResTexSrt());
        } else {
            G3DState::LoadResTexSrt(pSwap->texSrt);
        }
    } else if (pIndMtxOp != NULL) {
        if (pSwap == NULL || !pSwap->indMtxAndScale.IsValid()) {
            G3DState::IndTexMtxInfo info;
            (*pIndMtxOp)(&info);
            info.FifoSend();
        } else {
            G3DState::LoadResMatIndMtxAndScale(pSwap->indMtxAndScale, *pIndMtxOp);
        }
    }
}

} // namespace detail

void Draw1Mat1ShpDirectly(
    ResMat mat, ResShp shp, const math::MTX34 *pViewPos, const math::MTX34 *pViewNrm, u32 ctrl, Draw1Mat1ShpSwap *pSwap,
    G3DState::IndMtxOp *pIndMtxOp
) {
    if (!(ctrl & DRAW1MAT1SHP_CTRL_NOPPCSYNC)) {
        ut::LC::QueueWait(0);
        PPCSync();
    }

    bool bIgnoreMaterial = false;
    bool bFur = false;
    ResMatFur fur;
    if (mat.IsValid()) {
        if (ctrl & DRAW1MAT1SHP_CTRL_IGNORE_MAT) {
            bIgnoreMaterial = true;
        }
        fur = mat.GetResMatFur();
        if (fur.IsValid()) {
            bFur = true;
        }
    } else {
        bIgnoreMaterial = true;
    }

    if (!bIgnoreMaterial) { // PC version
#ifdef TARGET_PC
        if (detail::IsDepthOnlyShadowPass() && !bFur && shp.IsValid() && shp.IsVisible() && mat.IsValid()) {
            const ResMatPix pix = (pSwap != NULL && pSwap->pix.IsValid()) ? pSwap->pix : mat.GetResMatPix();
            GXCompare comp0 = GX_ALWAYS, comp1 = GX_ALWAYS;
            u8 ref0 = 0, ref1 = 0;
            GXAlphaOp aop = GX_AOP_AND;
            GXBool zCompare = GX_TRUE, zUpdate = GX_TRUE;
            GXCompare zFunc = GX_LEQUAL;
            if (pix.IsValid() && pix.GXGetAlphaCompare(&comp0, &ref0, &aop, &comp1, &ref1) &&
                pix.GXGetZMode(&zCompare, &zFunc, &zUpdate)) {
                if (!zUpdate || (zCompare && zFunc == GX_NEVER)) {
                    return;
                }
                const bool alphaAlwaysPasses =
                    (comp0 == GX_ALWAYS && comp1 == GX_ALWAYS) ||
                    (aop == GX_AOP_OR && (comp0 == GX_ALWAYS || comp1 == GX_ALWAYS));
                if (alphaAlwaysPasses) {
                    const ResGenMode genMode =
                        (pSwap != NULL && pSwap->genMode.IsValid()) ? pSwap->genMode : mat.GetResGenMode();
                    const GXCullMode cullMode = (ctrl & DRAW1MAT1SHP_CTRL_CULL_FRONT)
                                                    ? GX_CULL_FRONT
                                                    : (genMode.IsValid() ? genMode.GXGetCullMode() : GX_CULL_BACK);
                    if (cullMode == GX_CULL_ALL) {
                        return;
                    }
                    if (!detail::sDepthOnlyStateReady) {
                        GXSetNumChans(0);
                        GXSetNumTexGens(0);
                        GXSetNumIndStages(0);
                        GXSetNumTevStages(1);
                        GXSetTevDirect(GX_TEVSTAGE0);
                        GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
                        GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ONE);
                        GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
                        GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
                        GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
                        GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
                        GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_NOOP);
                        GXSetZCompLoc(GX_TRUE);
                        GXSetFog(GX_FOG_NONE, GXColor{0, 0, 0, 0}, 0.0f, 1.0f, 0.1f, 1.0f);
                        fifo::GDResetCurrentMtx();
                        ResShp::BindDepthOnlyDummyArrays();
                        detail::sDepthOnlyStateReady = true;
                        detail::sDepthOnlyCull = -1;
                        detail::sDepthOnlyZModeKey = -1;
                    }
                    if (detail::sDepthOnlyCull != static_cast<int>(cullMode)) {
                        GXSetCullMode(cullMode);
                        detail::sDepthOnlyCull = static_cast<int>(cullMode);
                    }
                    const int zKey = (zCompare ? 1 : 0) | (static_cast<int>(zFunc) << 1);
                    if (detail::sDepthOnlyZModeKey != zKey) {
                        GXSetZMode(zCompare, zFunc, GX_TRUE);
                        detail::sDepthOnlyZModeKey = zKey;
                    }
                    if (!(ctrl & DRAW1MAT1SHP_CTRL_NOSWAPSHP)) {
                        shp.CallPrePrimitiveDisplayListPosOnly(false);
                        if (pSwap != NULL && pSwap->vtxPosTable != NULL) {
                            ResVtxPos(pSwap->vtxPosTable[shp.ref().idVtxPosition]).SetArray();
                        }
                    }
                    const int mtxId = shp.ref().curMtxIdx;
                    const bool envelope = (mtxId & ResShpData::ID_FLAG_ENVELOPE) != 0;
                    if (!envelope) {
                        if (pViewPos != NULL) {
                            GXLoadPosMtxImm(*pViewPos, GX_PNMTX0);
                        } else {
                            GXLoadPosMtxIndx(mtxId, GX_PNMTX0);
                        }
                    }
                    shp.CallPrimitiveDisplayList(false);
                    if (envelope) {
                        fifo::GDResetCurrentMtx();
                    }
                    return;
                }
            }
        }
        if (detail::sDepthOnlyStateReady) {
            detail::ResetDepthOnlyShadowState();
            G3DState::Invalidate(G3DState::INVALIDATE_ALL & ~G3DState::INVALIDATE_POSMTX);
        }
#endif
        ml::setSceneryTexture(mat.GetNumResTexPlttInfo() > 0 ? mat.GetResTexPlttInfo(0).GetName() : NULL);
        ml::setModelTextures(mat.GetNumResTexPlttInfo(),
                             [&](u32 i) { return mat.GetResTexPlttInfo(i).GetName(); });
    }

    detail::LoadMaterial(mat, ctrl, pSwap, pIndMtxOp, bIgnoreMaterial);

    if (shp.IsValid() && shp.IsVisible()) {
        if (bFur) {
            f32 rateBright, rateAlpha, rateSpec;
            f32 alphaCurve, specCurve;
            f32 rate, rateInv;

            GXColor rootColor, tipColor, kcolor2;

            u8 brightness;
            GXColorSrc matSrc[4];
            GXAttnFn attnFunc[4];
            GXColor matColor[2];

            bool bIndTexMtx[3];
            math::MTX34 itm[3];
            s8 scale_exp[3];

            const GXChannelID targetChan[4] = {GX_COLOR0, GX_ALPHA0, GX_COLOR1, GX_ALPHA1};

            alphaCurve = fur.ref().alphaCurve;
            specCurve = fur.ref().specCurve;

            const ResMatTevColor tevColor =
                (!pSwap || !pSwap->tevColor.IsValid()) ? mat.GetResMatTevColor() : pSwap->tevColor;

            tevColor.GXGetTevKColor(GX_KCOLOR0, &rootColor);
            tevColor.GXGetTevKColor(GX_KCOLOR1, &tipColor);
            tevColor.GXGetTevKColor(GX_KCOLOR2, &kcolor2);

            brightness = kcolor2.g;

            const ResMatChan chan = (!pSwap || !pSwap->chan.IsValid()) ? mat.GetResMatChan() : pSwap->chan;

            chan.GXGetChanMatColor(GX_COLOR0, &matColor[0]);
            chan.GXGetChanMatColor(GX_COLOR1, &matColor[1]);
            for (u8 chanIdx = 0; chanIdx < 4; chanIdx++) {
                chan.GXGetChanCtrl(targetChan[chanIdx], NULL, NULL, &matSrc[chanIdx], NULL, NULL, &attnFunc[chanIdx]);
            }

            ResMatMisc misc = (!pSwap || !pSwap->misc.IsValid()) ? mat.GetResMatMisc() : pSwap->misc;
            ResMatIndMtxAndScale indMtxAndScale =
                (!pSwap || !pSwap->indMtxAndScale.IsValid()) ? mat.GetResMatIndMtxAndScale() : pSwap->indMtxAndScale;

            for (u32 itmIdx = 0; itmIdx < 3; itmIdx++) {
                ResMatMiscData::IndirectMethod method;
                s8 ref_light;
                const GXIndTexMtxID id = static_cast<GXIndTexMtxID>(itmIdx + GX_ITM_0);
                misc.GetIndirectTexMtxCalcMethod(id, &method, &ref_light);
                if (method == ResMatMiscData::FUR) {
                    bIndTexMtx[itmIdx] = true;
                    indMtxAndScale.GXGetIndTexMtx(id, &itm[itmIdx], &scale_exp[itmIdx]);
                } else {
                    bIndTexMtx[itmIdx] = false;
                }
            }

            G3DState::LoadResShpPrePrimitive(shp);
            if (ctrl & DRAW1MAT1SHP_CTRL_CULL_FRONT) {
                fifo::GDSetCullMode(GX_CULL_FRONT);
                G3DState::Invalidate(G3DState::INVALIDATE_SHP);
            }

            ResVtxFurPos furPos = shp.GetResVtxFurPos();
            const u32 numLayer = furPos.ref().numLayer;
            for (u16 i = 0; i < numLayer; i++) {
                rate = fur.GetLyrRate(i);
                rateInv = 1.f - rate;
                rateAlpha = pow(rate, alphaCurve);
                rateSpec = pow(rate, specCurve);
                rateBright = pow(rate, 4.f);

                kcolor2.r = 255 * rate;
                kcolor2.g = brightness * rateBright;
                GXSetTevKColor(GX_KCOLOR2, kcolor2);

                for (u8 itmIdx = 0; itmIdx < 3; itmIdx++) {
                    if (bIndTexMtx[itmIdx]) {
                        f32 newItm[2][3] = {
                            {
                             itm[itmIdx]._00 * rate,
                             itm[itmIdx]._01 * rate,
                             itm[itmIdx]._02,
                             },
                            {
                             itm[itmIdx]._10 * rate,
                             itm[itmIdx]._11 * rate,
                             itm[itmIdx]._12,
                             }
                        };
                        GXSetIndTexMtx(static_cast<GXIndTexMtxID>(itmIdx + GX_ITM_0), newItm, scale_exp[itmIdx]);
                    }
                }

                GXColor diffColor = {
                    static_cast<u8>(rootColor.r * rateInv + tipColor.r * rate),
                    static_cast<u8>(rootColor.g * rateInv + tipColor.g * rate),
                    static_cast<u8>(rootColor.b * rateInv + tipColor.b * rate),
                    static_cast<u8>(rootColor.a * (1.f - rateAlpha) + tipColor.a * rateAlpha)
                };

                for (u8 colorIdx = 0; colorIdx < 2; colorIdx++) {
                    u8 chanIdx = colorIdx * 2;
                    GXColor newMatColor;

                    if (matSrc[chanIdx] == GX_SRC_REG || matSrc[chanIdx + 1] == GX_SRC_REG) {
                        if (attnFunc[chanIdx] == GX_AF_SPEC) {
                            newMatColor.r = matColor[colorIdx].r * rateSpec;
                            newMatColor.g = matColor[colorIdx].g * rateSpec;
                            newMatColor.b = matColor[colorIdx].b * rateSpec;
                        } else {
                            newMatColor.r = diffColor.r;
                            newMatColor.g = diffColor.g;
                            newMatColor.b = diffColor.b;
                        }
                        newMatColor.a = attnFunc[chanIdx + 1] == GX_AF_SPEC ? matColor[colorIdx].a : diffColor.a;

                        fifo::GDSetChanMatColor(targetChan[chanIdx], newMatColor);
                    }
                }
                furPos.SetArray(i);
                G3DState::LoadResShpPrimitive(shp, pViewPos, pViewNrm);
            }

        } else {
            if (!(ctrl & DRAW1MAT1SHP_CTRL_NOSWAPSHP)) {
                G3DState::LoadResShpPrePrimitive(shp);

                if (pSwap != NULL) {
                    if (pSwap->vtxPosTable != NULL) {
                        ResVtxPos(pSwap->vtxPosTable[shp.ref().idVtxPosition]).SetArray();
                    }

                    if (pSwap->vtxNrmTable != NULL) {
                        int idVtxNormal = shp.ref().idVtxNormal;

                        if (idVtxNormal >= 0) {
                            ResVtxNrm(pSwap->vtxNrmTable[idVtxNormal]).SetArray();
                        }
                    }

                    if (pSwap->vtxClrTable != NULL) {
                        int idVtxColor = shp.ref().idVtxColor[0];

                        if (idVtxColor >= 0) {
                            ResVtxClr(pSwap->vtxClrTable[idVtxColor]).SetArray(GX_VA_CLR0);
                        }

                        idVtxColor = shp.ref().idVtxColor[1];

                        if (idVtxColor >= 0) {
                            ResVtxClr(pSwap->vtxClrTable[idVtxColor]).SetArray(GX_VA_CLR1);
                        }
                    }
                }
            }
            if (ctrl & DRAW1MAT1SHP_CTRL_CULL_FRONT) {
                fifo::GDSetCullMode(GX_CULL_FRONT);
                G3DState::Invalidate(G3DState::INVALIDATE_SHP);
            }

            G3DState::LoadResShpPrimitive(shp, pViewPos, pViewNrm);
        }
    }
}

} // namespace g3d
} // namespace nw4r
