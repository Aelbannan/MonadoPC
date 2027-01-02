#include <types.h>
#include <revolution/GX.h>
#include <revolution/MTX.h>
#include "monolib/lod/LODMemMan.hpp"
#include "monolib/lod/LODManager.hpp"
#include "monolib/lod/LODGXState.hpp"
#include "LODElemDraw.hpp"
#include "LODObjectDraw.hpp"
#include "CurvedObjects.hpp"
#include "monolib/scn/CScnColiHandle.hpp"
#include <unordered_map>

using namespace LOD;

namespace {

struct CachedLodArraySizes {
    u32 posOffset = 0, nrmOffset = 0, clrOffset = 0, texOffset = 0;
    u32 posSize = 0, nrmSize = 0, clrSize = 0, texSize = 0;
    const LodStateRec* stateRecords = nullptr;
    bool hasBillboards = false;
    bool hasAlphaTest = false;
    bool hasFadeCmds = false;
};

std::unordered_map<const LodDrawObject*, CachedLodArraySizes> sLodArraySizeCache;

const CachedLodArraySizes& getCachedArraySizes(LodDrawObject* obj) {
    auto it = sLodArraySizeCache.find(obj);
    if (it != sLodArraySizeCache.end() && it->second.posOffset == obj->mPosOffset &&
        it->second.nrmOffset == obj->mNrmOffset && it->second.clrOffset == obj->mClrOffset &&
        it->second.texOffset == obj->mTexOffset && it->second.stateRecords == LodStateRecords) {
        return it->second;
    }
    if (sLodArraySizeCache.size() >= 1024) {
        sLodArraySizeCache.clear();
    }
    CachedLodArraySizes& info = sLodArraySizeCache[obj];
    info.posOffset = obj->mPosOffset;
    info.nrmOffset = obj->mNrmOffset;
    info.clrOffset = obj->mClrOffset;
    info.texOffset = obj->mTexOffset;
    info.stateRecords = LodStateRecords;
    info.posSize = obj->mPosOffset != 0 ? obj->getArraySize(obj->mPosOffset) : 0;
    info.nrmSize = obj->mNrmOffset != 0 ? obj->getArraySize(obj->mNrmOffset) : 0;
    info.clrSize = obj->mClrOffset != 0 ? obj->getArraySize(obj->mClrOffset) : 0;
    info.texSize = obj->mTexOffset != 0 ? obj->getArraySize(obj->mTexOffset) : 0;
    info.hasBillboards = false;
    info.hasAlphaTest = false;
    info.hasFadeCmds = false;
    const u16 count0 = obj->mCommandCounts[0];
    if (count0 != 0) {
        u8* cmd = obj->getData<u8>(obj->mCommandOffsets[0]);
        for (u16 i = 0; i < count0; i++) {
            switch (reinterpret_cast<LodCommand*>(cmd)->mType) {
            case 0: {
                const auto* batch = reinterpret_cast<const LodNodeBatchCommand*>(cmd);
                if (LodStateRecords != nullptr) {
                    const LodStateRec& rec = LodStateRecords[batch->mStateIndex];
                    if (rec.mAlphaCompare != 0 || (rec.mFlags & LodStateRec::FLAG_ALPHA_CURVE) != 0) {
                        info.hasAlphaTest = true;
                    }
                } else {
                    info.hasAlphaTest = true;
                }
                if ((batch->mFlags & (LOD_COMMAND_TIME_RANGE | LOD_COMMAND_NEAR_FADE | LOD_COMMAND_NOT_WEATHER_A |
                                      LOD_COMMAND_NOT_WEATHER_B | LOD_COMMAND_WEATHER_A | LOD_COMMAND_WEATHER_B |
                                      LOD_COMMAND_GROUP)) != 0) {
                    info.hasFadeCmds = true;
                }
                cmd += sizeof(LodNodeBatchCommand);
                break;
            }
            case 3: {
                const auto* batch = reinterpret_cast<const LodSwingBatchCommand*>(cmd);
                if (LodStateRecords != nullptr) {
                    const LodStateRec& rec = LodStateRecords[batch->mStateIndex];
                    if (rec.mAlphaCompare != 0 || (rec.mFlags & LodStateRec::FLAG_ALPHA_CURVE) != 0) {
                        info.hasAlphaTest = true;
                    }
                } else {
                    info.hasAlphaTest = true;
                }
                if ((batch->mFlags & (LOD_COMMAND_TIME_RANGE | LOD_COMMAND_NEAR_FADE | LOD_COMMAND_NOT_WEATHER_A |
                                      LOD_COMMAND_NOT_WEATHER_B | LOD_COMMAND_WEATHER_A | LOD_COMMAND_WEATHER_B |
                                      LOD_COMMAND_GROUP)) != 0) {
                    info.hasFadeCmds = true;
                }
                cmd += sizeof(LodSwingBatchCommand);
                break;
            }
            case 1:
            case 2:
                info.hasBillboards = true;
                cmd += sizeof(LodNodeBillboardCommand) +
                       reinterpret_cast<LodBillboardCommand*>(cmd)->mCount * sizeof(LodBillboardRec);
                break;
            default:
                info.hasBillboards = true;
                cmd += sizeof(LodSwingBillboardCommand) +
                       reinterpret_cast<LodBillboardCommand*>(cmd)->mCount * sizeof(LodBillboardRec);
                break;
            }
        }
    }
    return info;
}

} // namespace

bool LOD::LODObjectDraw::objectHasBillboards(LodDrawObject* obj) {
    return obj != nullptr && getCachedArraySizes(obj).hasBillboards;
}

void LOD::LODObjectDraw::clearArraySizeCache() {
    sLodArraySizeCache.clear();
}

// Builds the matrix of every node of a draw object in LodNodeMtxs; a node
// that names a parent (1-based) is placed in the parent's space.
static inline void buildNodeMatrices(const LodDrawObject* obj) { // name-guess
    LodNode* rec = LodCurrentObject->getData<LodNode>(obj->mRecordOffset);
    for (int i = 0; i < obj->mRecordCount; i++, rec++) {
        ColiLodBuildRecordMatrix(&LodNodeMtxs[i], rec);
        if (rec->mParent != 0) {
            ml::CMat34::mul(LodNodeMtxs[i], LodNodeMtxs[i], LodNodeMtxs[rec->mParent - 1]);
        }
    }
    LodNodeMtxFrame = sLodFrame;
}

// Uploads the position and normal matrix of every node that is drawn with.
static inline void loadNodeMatrices(const LodDrawObject* obj, bool skipNrmMtx) { // name-guess
    LodNode* rec = LodCurrentObject->getData<LodNode>(obj->mRecordOffset);
    for (int i = 0; i < obj->mRecordCount; i++, rec++) {
        if (rec->mFlags & LodNode::FLAG_DRAWN) {
            ml::CMat34 work;
            ml::CMat34::mul(work, LodNodeMtxs[i], LodElemMtx);
            ml::CMat34::mul(work, work, sLodViewMtx);
            GXLoadPosMtxImm(work.mtx, rec->mMtxSlot + 3);
            if (!skipNrmMtx) {
                ml::CMat34& inv = LodInvNodeMtxs[i];
                PSMTXInverse(work.mtx, inv.mtx);
                PSMTXTranspose(inv.mtx, work.mtx);
                GXLoadNrmMtxImm(work.mtx, rec->mMtxSlot + 3);
            }
        }
    }
}

// For an array with nothing of the draw object behind it: the size of the file is not known here. The same as
// kMaxVertexArraySize of the host's GX.
static const u32 LOD_MAX_ARRAY_SIZE = 256 * 1024;

u32 LOD::LodDrawObject::getArraySize(u32 offset) {
    u32 end = 0xFFFFFFFF;
    auto limit = [&](u32 other) {
        if (other > offset && other < end) {
            end = other;
        }
    };
    limit(mPosOffset);
    limit(mNrmOffset);
    limit(mTexOffset);
    limit(mClrOffset);
    if (mRecordCount != 0) {
        limit(mRecordOffset);
    }
    for (int chain = 0; chain < 3; chain++) {
        if (mCommandCounts[chain] != 0) {
            limit(mCommandOffsets[chain]);
        }
        u8* cmd = getData<u8>(mCommandOffsets[chain]);
        for (int i = 0; i < mCommandCounts[chain]; i++) {
            // By LodCommand::mType, as in sLodDrawCommandTable.
            switch (reinterpret_cast<LodCommand*>(cmd)->mType) {
            case 0:
                limit(reinterpret_cast<LodBatchCommand*>(cmd)->mDisplayListOffset);
                cmd += sizeof(LodNodeBatchCommand);
                break;
            case 3:
                limit(reinterpret_cast<LodBatchCommand*>(cmd)->mDisplayListOffset);
                cmd += sizeof(LodSwingBatchCommand);
                break;
            case 1:
            case 2:
                cmd += sizeof(LodNodeBillboardCommand) +
                       reinterpret_cast<LodBillboardCommand*>(cmd)->mCount * sizeof(LodBillboardRec);
                break;
            default:
                cmd += sizeof(LodSwingBillboardCommand) +
                       reinterpret_cast<LodBillboardCommand*>(cmd)->mCount * sizeof(LodBillboardRec);
                break;
            }
        }
    }
    return end != 0xFFFFFFFF ? end - offset : LOD_MAX_ARRAY_SIZE;
}

// Draws a draw object: sets up its matrices and vertex arrays, then runs the
// command stream of the current draw chain.
void LOD::LODObjectDraw::drawObject(LodDrawObject* obj,
                                                LODElemDesc* elem) {
    LodCurrentObject = obj;
    u16 count = obj->mCommandCounts[LodDrawChain];
    if (count == 0) {
        return;
    }

    if (elem->mFlags & LODElemDesc::FLAG_MOVING) {
        LodElemMtx = LodAnimElems[LodAnimIndices[LodElemIndex]].mMtx;
    } else {
        LodElemMtx.set(elem->mMtx[0], elem->mMtx[1], elem->mMtx[2], elem->mPos.x,
                          elem->mMtx[3], elem->mMtx[4], elem->mMtx[5], elem->mPos.y,
                          elem->mMtx[6], elem->mMtx[7], elem->mMtx[8], elem->mPos.z);
    }

    const CachedLodArraySizes& sizes = getCachedArraySizes(obj);
    const bool depthOnly = LODGXState::isDepthOnlyShadow();
    const bool skipNrm = depthOnly && !sizes.hasBillboards && !(obj->mFlags & LodDrawObject::FLAG_ENV_MAP);

    ml::CMat34 posMtx;
    ml::CMat34 nrmMtx;
    ml::CMat34::mul(posMtx, LodElemMtx, sLodViewMtx);
    GXLoadPosMtxImm(posMtx.mtx, GX_PNMTX1);
    if (!skipNrm) {
        PSMTXInverse(posMtx.mtx, LodInvElemMtx.mtx);
        if (!depthOnly) {
            PSMTXTranspose(LodInvElemMtx.mtx, nrmMtx.mtx);
            GXLoadNrmMtxImm(nrmMtx.mtx, GX_PNMTX1);
        }
    }

    if (obj->mFlags & LodDrawObject::FLAG_HAS_NODES) {
        // The node matrices depend only on the animation frame.
        if (LodStateFlags & LOD_STATE_NEW_OBJECT) {
            buildNodeMatrices(obj);
        } else {
            f32 frame = sLodFrame;
            if (LodNodeMtxFrame != frame) {
                buildNodeMatrices(obj);
            }
        }

        loadNodeMatrices(obj, skipNrm);
    }

    if (!depthOnly && (obj->mFlags & (LodDrawObject::FLAG_ENV_MAP | LodDrawObject::FLAG_PROJECTED))) {
        if (obj->mFlags & LodDrawObject::FLAG_ENV_MAP) {
            LODGXState::loadEnvMapTexMtx(nrmMtx.mtx);
        } else {
            LODGXState::loadProjectedTexMtx(posMtx.mtx);
        }
    }

    if (!depthOnly) {
        LODBillboard::setAmbientScale(elem->mAmbientScale);
        LodG3dMgr->setLightScale(elem->mLightScale);
    }

    const bool depthOnlyPosOnly = depthOnly && !sizes.hasBillboards && !sizes.hasAlphaTest && !sizes.hasFadeCmds &&
                                  (sLodDrawFlags & (LOD_DRAW_FADED | LOD_DRAW_ELEMENT_ALPHA)) == 0;
    if (depthOnlyPosOnly) {
        LODGXState::ensureDepthOnlyDummyArrays();
        if (LodStateFlags & LOD_STATE_NEW_OBJECT) {
            if (obj->mPosOffset != 0) {
                ml::setVertexArray(GX_VA_POS, obj->getData<u8>(obj->mPosOffset), sizes.posSize, 12);
            }
        } else if (LodStateFlags & LOD_STATE_ARRAYS) {
            LodStateFlags &= ~LOD_STATE_ARRAYS;
        }
    } else {
        if (depthOnly) {
            LODGXState::invalidateDepthOnlyDummyArrays();
        }
        if (LodStateFlags & LOD_STATE_NEW_OBJECT) {
            if (obj->mPosOffset != 0) {
                ml::setVertexArray(GX_VA_POS, obj->getData<u8>(obj->mPosOffset), sizes.posSize, 12);
            }
            if (obj->mNrmOffset != 0) {
                ml::setVertexArray(GX_VA_NRM, obj->getData<u8>(obj->mNrmOffset), sizes.nrmSize,
                                   LodNormalStride);
            }
            if (obj->mClrOffset != 0) {
                ml::setVertexArray(GX_VA_CLR0, obj->getData<u8>(obj->mClrOffset), sizes.clrSize, 4);
            }
            if (obj->mTexOffset != 0) {
                for (int i = 0; i < obj->mTexCount; i++) {
                    ml::setVertexArray((GXAttr)(GX_VA_TEX0 + i), obj->getData<u8>(obj->mTexOffset),
                                       sizes.texSize, 8);
                }
            }
        } else if (LodStateFlags & LOD_STATE_ARRAYS) {
            if (obj->mClrOffset != 0) {
                ml::setVertexArray(GX_VA_CLR0, obj->getData<u8>(obj->mClrOffset), sizes.clrSize, 4);
            }
            if (obj->mTexOffset != 0) {
                for (int i = 0; i < obj->mTexCount; i++) {
                    ml::setVertexArray((GXAttr)(GX_VA_TEX0 + i), obj->getData<u8>(obj->mTexOffset),
                                       sizes.texSize, 8);
                }
            }
            LodStateFlags &= ~LOD_STATE_ARRAYS;
        }
    }
    LodStateFlags &= ~LOD_STATE_SWING_MTX;

    // Each command returns the next one.
    LodCommand* cmd = obj->getData<LodCommand>(obj->mCommandOffsets[LodDrawChain]);
    for (int i = 0; i < count; i++) {
        cmd = sLodDrawCommandTable[cmd->mType](cmd);
    }
}

// True when a command of the current draw chain is shown at the current time of day.
s32 LOD::LODObjectDraw::isObjectShown(LodDrawObject* obj) {
    LodCurrentObject = obj;
    s32 n = obj->mCommandCounts[LodDrawChain];
    if (n != 0) {
        u8 flag = 0;
        LodCommand* cmd = obj->getData<LodCommand>(obj->mCommandOffsets[LodDrawChain]);
        for (s32 i = 0; i < n; i++) {
            cmd = sLodTestCommandTable[cmd->mType](cmd, &flag);
        }
        return flag;
    }
    return 0;
}

// Display list drawn with the matrix of a node.
LodCommand* LOD::LODObjectDraw::drawNodeBatch(LodCommand* cmd) {
    LodNodeBatchCommand* batch = static_cast<LodNodeBatchCommand*>(cmd);
    LodCommand* next = batch + 1;
    if ((batch->mFlags & sLodHideFlags) != 0) {
        if ((batch->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
            if (applyLodTimeFade(batch->mStartMinute * 60,
                              batch->mEndMinute * 60,
                              batch->mFadeInMinutes * 60,
                              batch->mFadeOutMinutes * 60)) {
                return next;
            }
        } else {
            LOD::LODBillboard::clearFade();
        }
        if (applyLodWeatherFade(batch->mFlags)) {
            return next;
        }
        if ((batch->mFlags & LOD_COMMAND_GROUP) != 0) {
            if (applyLodGroupFade(batch->mGroup, batch->mGroupFadeFrames)) {
                return next;
            }
        }
    } else {
        LOD::LODBillboard::clearFade();
    }
    selectLodVtxLayout(batch->mVtxLayout);
    LOD::LODBillboard::applyState(batch->mStateIndex);
    LODGXState::setCurrentMtxCached(batch->mNodeMtx + 3);
    const u8* list = LodCurrentObject->getData<u8>(batch->mDisplayListOffset);
    if (LODManager::sDrawnShortened != nullptr) { // PC version
        const auto found = LODManager::sDrawnShortened->find(list);
        if (found != LODManager::sDrawnShortened->end()) {
            GXCallDisplayList(found->second.data(), (u32)(found->second.size() * sizeof(LODManager::ListPart)));
            return next;
        }
    }
    if (const std::vector<LODManager::ListPart>* curved = curved_objects::find(LodCurrentObject, *batch)) { // PC version
        GXCallDisplayList(curved->data(), (u32)(curved->size() * sizeof(LODManager::ListPart)));
        return next;
    }
    GXCallDisplayList(list, batch->mDisplayListSize);
    return next;
}

// Display list that swings.
LodCommand* LOD::LODObjectDraw::drawSwingBatch(LodCommand* cmd) {
    LodSwingBatchCommand* batch = static_cast<LodSwingBatchCommand*>(cmd);
    LodCommand* next = batch + 1;
    if ((batch->mFlags & sLodHideFlags) != 0) {
        if ((batch->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
            if (applyLodTimeFade(batch->mStartMinute * 60,
                              batch->mEndMinute * 60,
                              batch->mFadeInMinutes * 60,
                              batch->mFadeOutMinutes * 60)) {
                return next;
            }
        } else {
            LOD::LODBillboard::clearFade();
        }
        if (applyLodWeatherFade(batch->mFlags)) {
            return next;
        }
        if ((batch->mFlags & LOD_COMMAND_GROUP) != 0) {
            if (applyLodGroupFade(batch->mGroup, batch->mGroupFadeFrames)) {
                return next;
            }
        }
    } else {
        LOD::LODBillboard::clearFade();
    }
    loadLodSwingMtx(batch->mSwingSet >> 1, batch->mSwingChain, &batch->mMtx);
    selectLodVtxLayout(batch->mVtxLayout);
    LOD::LODBillboard::applyState(batch->mStateIndex);
    GXCallDisplayList(LodCurrentObject->getData<u8>(batch->mDisplayListOffset), batch->mDisplayListSize);
    sCachedCurrentMtx = -1;
    return next;
}


// By LodCommand::mType.
LodDrawCommandFn sLodDrawCommandTable[6] = {
    &LOD::LODObjectDraw::drawNodeBatch,
    &LOD::LODObjectDraw::drawNodeBillboards,
    &LOD::LODObjectDraw::drawUprightNodeBillboards,
    &LOD::LODObjectDraw::drawSwingBatch,
    &LOD::LODObjectDraw::drawSwingBillboards,
    &LOD::LODObjectDraw::drawUprightSwingBillboards,
};

LodTestCommandFn sLodTestCommandTable[6] = {
    &LOD::LODObjectDraw::testNodeBatch,
    &LOD::LODObjectDraw::testNodeBillboards,
    &LOD::LODObjectDraw::testNodeBillboards,
    &LOD::LODObjectDraw::testSwingBatch,
    &LOD::LODObjectDraw::testSwingBillboards,
    &LOD::LODObjectDraw::testSwingBillboards,
};

// By LodBillboardRec::mMoveType.
LodBillboardMoveFn sLodBillboardMoveTable[4] = {
    &LOD::LODObjectDraw::moveWithWanderPoint,
    &LOD::LODObjectDraw::swingUpperEdge,
    &LOD::LODObjectDraw::swingLowerEdge,
    nullptr,
};

// Camera to element.
ml::CMat34 LodInvElemMtx;

// Billboards that turn around both axes.
LodCommand* LOD::LODObjectDraw::drawNodeBillboards(LodCommand* cmd) {
    LodNodeBillboardCommand* bill = static_cast<LodNodeBillboardCommand*>(cmd);
    LodCommand* next = (LodCommand*)((u8*)bill + (bill->mCount * sizeof(LodBillboardRec) + sizeof(LodNodeBillboardCommand)));

    if ((bill->mFlags & sLodHideFlags) != 0) {
        if ((bill->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
            if (applyLodTimeFade(bill->mStartMinute * 60, bill->mEndMinute * 60,
                              bill->mFadeInMinutes * 60, bill->mFadeOutMinutes * 60)) {
                return next;
            }
        } else {
            LOD::LODBillboard::clearFade();
        }
        if (applyLodWeatherFade(bill->mFlags)) {
            return next;
        }
        if ((bill->mFlags & LOD_COMMAND_GROUP) != 0) {
            if (applyLodGroupFade(bill->mGroup, bill->mGroupFadeFrames)) {
                return next;
            }
        }
    } else {
        LOD::LODBillboard::clearFade();
    }

    LODGXState::setCurrentMtxCached((bill->mNodeMtx + 1) * 3);
    const nw4r::math::MTX34* mtx;
    if (bill->mNodeMtx != 0) {
        mtx = LodInvNodeMtxs[bill->mNodeMtx - 1];
    } else {
        mtx = LodInvElemMtx;
    }

    selectLodVtxLayout(bill->mVtxLayout);
    LOD::LODBillboard::applyState(bill->mStateIndex);
    s32 texCount = bill->mVtxLayout >> 8;
    bindLodVertexArrays(texCount);
    s32 count = bill->mCount;

    // The quad, and in the last element the offset of its upper edge.
    ml::CVec3 corner[5];
    ml::CVec3 axisX(1.0f, 0.0f, 0.0f);
    ml::CVec3 axisY(0.0f, 1.0f, 0.0f);
    ml::CVec3 viewPos(mtx->_03, mtx->_13, mtx->_23);
    nw4r::math::VEC3TransformNormal(axisX, mtx, axisX);
    nw4r::math::VEC3TransformNormal(axisY, mtx, axisY);
    axisX.normalizeSub();
    axisY.normalizeSub();
    ml::CVec3 pos;
    ml::CVec3 offset;

    LodBillboardRec* r = bill->getRecords();
    GXBegin(GX_QUADS, GX_VTXFMT0, count * 4);
    for (s32 i = 0; i < count; i++, r++) {
        nw4r::math::VEC3Scale(corner[0], axisX, r->mHalfWidth);
        nw4r::math::VEC3Scale(corner[4], axisY, r->mTop);
        nw4r::math::VEC3Scale(corner[1], axisY, r->mBottom);
        nw4r::math::VEC3Sub(corner[2], corner[1], corner[0]);
        nw4r::math::VEC3Add(corner[1], corner[1], corner[0]);
        nw4r::math::VEC3Sub(corner[3], corner[4], corner[0]);
        nw4r::math::VEC3Add(corner[0], corner[0], corner[4]);

        if ((r->mFlags & LodBillboardRec::FLAG_MOVES) != 0) {
            sLodBillboardMoveTable[r->mMoveType](&pos, corner, r, i);
        } else {
            pos.set(r->mPos.x, r->mPos.y, r->mPos.z);
        }
        if (r->mViewOffset) {
            // Move the quad towards the viewer.
            nw4r::math::VEC3Sub(offset, viewPos, pos);
            offset.normalizeSub();
            nw4r::math::VEC3Scale(offset, offset, r->mViewOffset);
            nw4r::math::VEC3Add(pos, pos, offset);
        }

        for (s32 k = 0; k < 4; k++) {
            GXPosition3f32(pos.x + corner[k].x, pos.y + corner[k].y, pos.z + corner[k].z);
            GXColor1u16(r->mColorIndices[k]);
            for (s32 t = 0; t < texCount; t++) {
                GXTexCoord1x8(r->mTexCoordIndices[k]);
            }
        }
    }
    return next;
}

// Billboards that stay upright.
LodCommand* LOD::LODObjectDraw::drawUprightNodeBillboards(LodCommand* cmd) {
    LodNodeBillboardCommand* bill = static_cast<LodNodeBillboardCommand*>(cmd);
    LodCommand* next = (LodCommand*)((u8*)bill + (bill->mCount * sizeof(LodBillboardRec) + sizeof(LodNodeBillboardCommand)));

    if ((bill->mFlags & sLodHideFlags) != 0) {
        if ((bill->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
            if (applyLodTimeFade(bill->mStartMinute * 60, bill->mEndMinute * 60,
                              bill->mFadeInMinutes * 60, bill->mFadeOutMinutes * 60)) {
                return next;
            }
        } else {
            LOD::LODBillboard::clearFade();
        }
        if (applyLodWeatherFade(bill->mFlags)) {
            return next;
        }
        if ((bill->mFlags & LOD_COMMAND_GROUP) != 0) {
            if (applyLodGroupFade(bill->mGroup, bill->mGroupFadeFrames)) {
                return next;
            }
        }
    } else {
        LOD::LODBillboard::clearFade();
    }

    LODGXState::setCurrentMtxCached((bill->mNodeMtx + 1) * 3);

    const nw4r::math::MTX34* mtx;
    if (bill->mNodeMtx != 0) {
        mtx = LodInvNodeMtxs[bill->mNodeMtx - 1];
    } else {
        mtx = LodInvElemMtx;
    }

    selectLodVtxLayout(bill->mVtxLayout);
    LOD::LODBillboard::applyState(bill->mStateIndex);
    s32 texCount = bill->mVtxLayout >> 8;
    bindLodVertexArrays(texCount);
    s32 count = bill->mCount;

    // The quad, and in the last element the offset of its upper edge.
    ml::CVec3 corner[5];
    ml::CVec3 axisX(1.0f, 0.0f, 0.0f);
    ml::CVec3 viewPos(mtx->_03, mtx->_13, mtx->_23);
    nw4r::math::VEC3TransformNormal(axisX, mtx, axisX);
    axisX.normalizeSub();
    ml::CVec3 pos;
    ml::CVec3 offset;

    LodBillboardRec* r = bill->getRecords();
    GXBegin(GX_QUADS, GX_VTXFMT0, count * 4);
    for (s32 i = 0; i < count; i++, r++) {
        nw4r::math::VEC3Scale(corner[0], axisX, r->mHalfWidth);
        corner[4].set(0.0f, r->mTop, 0.0f);
        corner[1].set(0.0f, r->mBottom, 0.0f);
        nw4r::math::VEC3Sub(corner[2], corner[1], corner[0]);
        nw4r::math::VEC3Add(corner[1], corner[1], corner[0]);
        nw4r::math::VEC3Sub(corner[3], corner[4], corner[0]);
        nw4r::math::VEC3Add(corner[0], corner[0], corner[4]);

        if ((r->mFlags & LodBillboardRec::FLAG_MOVES) != 0) {
            sLodBillboardMoveTable[r->mMoveType](&pos, corner, r, i);
        } else {
            pos.set(r->mPos.x, r->mPos.y, r->mPos.z);
        }
        if (r->mViewOffset) {
            // Move the quad towards the viewer.
            nw4r::math::VEC3Sub(offset, viewPos, pos);
            offset.normalizeSub();
            nw4r::math::VEC3Scale(offset, offset, r->mViewOffset);
            nw4r::math::VEC3Add(pos, pos, offset);
        }

        for (s32 k = 0; k < 4; k++) {
            GXPosition3f32(pos.x + corner[k].x, pos.y + corner[k].y, pos.z + corner[k].z);
            GXColor1u16(r->mColorIndices[k]);
            for (s32 t = 0; t < texCount; t++) {
                GXTexCoord1x8(r->mTexCoordIndices[k]);
            }
        }
    }
    return next;
}

// Swinging billboards that turn around both axes.
LodCommand* LOD::LODObjectDraw::drawSwingBillboards(LodCommand* cmd) {
    LodSwingBillboardCommand* bill = static_cast<LodSwingBillboardCommand*>(cmd);
    LodCommand* next = (LodCommand*)((u8*)bill + (bill->mCount * sizeof(LodBillboardRec) + sizeof(LodSwingBillboardCommand)));

    if ((bill->mFlags & sLodHideFlags) != 0) {
        if ((bill->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
            if (applyLodTimeFade(bill->mStartMinute * 60, bill->mEndMinute * 60,
                              bill->mFadeInMinutes * 60, bill->mFadeOutMinutes * 60)) {
                return next;
            }
        } else {
            LOD::LODBillboard::clearFade();
        }
        if (applyLodWeatherFade(bill->mFlags)) {
            return next;
        }
        if ((bill->mFlags & LOD_COMMAND_GROUP) != 0) {
            if (applyLodGroupFade(bill->mGroup, bill->mGroupFadeFrames)) {
                return next;
            }
        }
    } else {
        LOD::LODBillboard::clearFade();
    }

    loadLodSwingMtx(bill->mSwingSet >> 1, bill->mSwingChain, &bill->mMtx);
    selectLodVtxLayout(bill->mVtxLayout);
    LOD::LODBillboard::applyState(bill->mStateIndex);
    s32 texCount = bill->mVtxLayout >> 8;
    bindLodVertexArrays(texCount);
    s32 count = bill->mCount;

    // One set per billboard matrix.
    ml::CVec3 axesX[3];
    ml::CVec3 axesY[3];
    ml::CVec3 viewPos[3];
    // The quad, and in the last element the offset of its upper edge.
    ml::CVec3 corner[5];
    ml::CVec3 axisX(1.0f, 0.0f, 0.0f);
    ml::CVec3 axisY(0.0f, 1.0f, 0.0f);
    ml::CVec3 pos;
    ml::CVec3 offset;
    for (s32 i = 0; i < 3; i++) {
        const nw4r::math::MTX34* mtx = LodInvNodeMtxs[i];
        nw4r::math::VEC3TransformNormal(axesX[i], mtx, axisX);
        nw4r::math::VEC3TransformNormal(axesY[i], mtx, axisY);
        axesX[i].normalizeSub();
        axesY[i].normalizeSub();
        viewPos[i].x = mtx->_03;
        viewPos[i].y = mtx->_13;
        viewPos[i].z = mtx->_23;
    }

    LodBillboardRec* r = bill->getRecords();
    for (s32 i = 0; i < count; i++, r++) {
        const ml::CVec3& quadX = axesX[r->mMtxIndex];
        const ml::CVec3& quadY = axesY[r->mMtxIndex];
        LODGXState::setCurrentMtxCached(r->mMtxIndex * 3 + 6);
        GXBegin(GX_QUADS, GX_VTXFMT0, 4);
        nw4r::math::VEC3Scale(corner[0], quadX, r->mHalfWidth);
        nw4r::math::VEC3Scale(corner[4], quadY, r->mTop);
        nw4r::math::VEC3Scale(corner[1], quadY, r->mBottom);
        nw4r::math::VEC3Sub(corner[2], corner[1], corner[0]);
        nw4r::math::VEC3Add(corner[1], corner[1], corner[0]);
        nw4r::math::VEC3Sub(corner[3], corner[4], corner[0]);
        nw4r::math::VEC3Add(corner[0], corner[0], corner[4]);

        pos.set(r->mPos.x, r->mPos.y, r->mPos.z);
        if (r->mViewOffset) {
            // Move the quad towards the viewer.
            nw4r::math::VEC3Sub(offset, (const nw4r::math::VEC3*)&viewPos[r->mMtxIndex], pos);
            offset.normalizeSub();
            nw4r::math::VEC3Scale(offset, offset, r->mViewOffset);
            nw4r::math::VEC3Add(pos, pos, offset);
        }

        for (s32 k = 0; k < 4; k++) {
            GXPosition3f32(pos.x + corner[k].x, pos.y + corner[k].y, pos.z + corner[k].z);
            GXColor1u16(r->mColorIndices[k]);
            for (s32 t = 0; t < texCount; t++) {
                GXTexCoord1x8(r->mTexCoordIndices[k]);
            }
        }
    }
    return next;
}

// Swinging billboards that stay upright.
LodCommand* LOD::LODObjectDraw::drawUprightSwingBillboards(LodCommand* cmd) {
    LodSwingBillboardCommand* bill = static_cast<LodSwingBillboardCommand*>(cmd);
    LodCommand* next = (LodCommand*)((u8*)bill + (bill->mCount * sizeof(LodBillboardRec) + sizeof(LodSwingBillboardCommand)));

    if ((bill->mFlags & sLodHideFlags) != 0) {
        if ((bill->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
            if (applyLodTimeFade(bill->mStartMinute * 60, bill->mEndMinute * 60,
                              bill->mFadeInMinutes * 60, bill->mFadeOutMinutes * 60)) {
                return next;
            }
        } else {
            LOD::LODBillboard::clearFade();
        }
        if (applyLodWeatherFade(bill->mFlags)) {
            return next;
        }
        if ((bill->mFlags & LOD_COMMAND_GROUP) != 0) {
            if (applyLodGroupFade(bill->mGroup, bill->mGroupFadeFrames)) {
                return next;
            }
        }
    } else {
        LOD::LODBillboard::clearFade();
    }

    loadLodSwingMtx(bill->mSwingSet >> 1, bill->mSwingChain, &bill->mMtx);
    selectLodVtxLayout(bill->mVtxLayout);
    LOD::LODBillboard::applyState(bill->mStateIndex);
    s32 texCount = bill->mVtxLayout >> 8;
    bindLodVertexArrays(texCount);
    s32 count = bill->mCount;

    // One set per billboard matrix.
    ml::CVec3 axesX[3];
    ml::CVec3 viewPos[3];
    // The quad, and in the last element the offset of its upper edge.
    ml::CVec3 corner[5];
    ml::CVec3 axisX(1.0f, 0.0f, 0.0f);
    ml::CVec3 pos;
    ml::CVec3 offset;
    for (s32 i = 0; i < 3; i++) {
        const nw4r::math::MTX34* mtx = LodInvNodeMtxs[i];
        nw4r::math::VEC3TransformNormal(axesX[i], mtx, axisX);
        axesX[i].normalizeSub();
        viewPos[i].x = mtx->_03;
        viewPos[i].y = mtx->_13;
        viewPos[i].z = mtx->_23;
    }

    LodBillboardRec* r = bill->getRecords();
    for (s32 i = 0; i < count; i++, r++) {
        const ml::CVec3& quadX = axesX[r->mMtxIndex];
        LODGXState::setCurrentMtxCached(r->mMtxIndex * 3 + 6);
        GXBegin(GX_QUADS, GX_VTXFMT0, 4);
        nw4r::math::VEC3Scale(corner[0], quadX, r->mHalfWidth);
        corner[4].set(0.0f, r->mTop, 0.0f);
        corner[1].set(0.0f, r->mBottom, 0.0f);
        nw4r::math::VEC3Sub(corner[2], corner[1], corner[0]);
        nw4r::math::VEC3Add(corner[1], corner[1], corner[0]);
        nw4r::math::VEC3Sub(corner[3], corner[4], corner[0]);
        nw4r::math::VEC3Add(corner[0], corner[0], corner[4]);

        pos.set(r->mPos.x, r->mPos.y, r->mPos.z);
        if (r->mViewOffset) {
            // Move the quad towards the viewer.
            nw4r::math::VEC3Sub(offset, (const nw4r::math::VEC3*)&viewPos[r->mMtxIndex], pos);
            offset.normalizeSub();
            nw4r::math::VEC3Scale(offset, offset, r->mViewOffset);
            nw4r::math::VEC3Add(pos, pos, offset);
        }

        for (s32 k = 0; k < 4; k++) {
            GXPosition3f32(pos.x + corner[k].x, pos.y + corner[k].y, pos.z + corner[k].z);
            GXColor1u16(r->mColorIndices[k]);
            for (s32 t = 0; t < texCount; t++) {
                GXTexCoord1x8(r->mTexCoordIndices[k]);
            }
        }
    }
    return next;
}

LodCommand* LOD::LODObjectDraw::testNodeBatch(LodCommand* cmd, u8* visible) {
    LodNodeBatchCommand* batch = static_cast<LodNodeBatchCommand*>(cmd);
    LodCommand* next = batch + 1;
    if ((batch->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
        if (isLodTimeInRange(batch->mStartMinute * 60, batch->mEndMinute * 60)) {
            *visible = 1;
        }
        return next;
    }
    *visible = 1;
    return next;
}

LodCommand* LOD::LODObjectDraw::testSwingBatch(LodCommand* cmd, u8* visible) {
    LodSwingBatchCommand* batch = static_cast<LodSwingBatchCommand*>(cmd);
    LodCommand* next = batch + 1;
    if ((batch->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
        if (isLodTimeInRange(batch->mStartMinute * 60, batch->mEndMinute * 60)) {
            *visible = 1;
        }
        return next;
    }
    *visible = 1;
    return next;
}

LodCommand* LOD::LODObjectDraw::testNodeBillboards(LodCommand* cmd, u8* visible) {
    LodNodeBillboardCommand* bill = static_cast<LodNodeBillboardCommand*>(cmd);
    LodCommand* next = (LodCommand*)((u8*)bill + (bill->mCount * sizeof(LodBillboardRec) + sizeof(LodNodeBillboardCommand)));
    if ((bill->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
        if (isLodTimeInRange(bill->mStartMinute * 60, bill->mEndMinute * 60)) {
            *visible = 1;
        }
        return next;
    }
    *visible = 1;
    return next;
}

LodCommand* LOD::LODObjectDraw::testSwingBillboards(LodCommand* cmd, u8* visible) {
    LodSwingBillboardCommand* bill = static_cast<LodSwingBillboardCommand*>(cmd);
    LodCommand* next = (LodCommand*)((u8*)bill + (bill->mCount * sizeof(LodBillboardRec) + sizeof(LodSwingBillboardCommand)));
    if ((bill->mFlags & LOD_COMMAND_TIME_RANGE) != 0) {
        if (isLodTimeInRange(bill->mStartMinute * 60, bill->mEndMinute * 60)) {
            *visible = 1;
        }
        return next;
    }
    *visible = 1;
    return next;
}

// Billboard on a wandering point; a wide one wanders farther.
void LOD::LODObjectDraw::moveWithWanderPoint(ml::CVec3* pos, ml::CVec3* corner,
                                                LodBillboardRec* rec, s32 index) {
    const LODWanderPoint* point = &LodSwings->mWanderPoints[(index + LodElemIndex) & 7];
    nw4r::math::VEC3Scale(*pos, point->mPos, 1.0f / 3.0f * rec->mHalfWidth);
    *pos += rec->mPos;
}

// Billboard on a standing chain: its upper two corners turn with the end of the chain.
// The & 4 takes only two of the eight chains of a set.
void LOD::LODObjectDraw::swingUpperEdge(ml::CVec3* pos, ml::CVec3* corner,
                                                LodBillboardRec* rec, s32 index) {
    const LODSwingChain* chain = &LodSwings->mChains[(index + LodElemIndex) & 4];
    nw4r::math::VEC3TransformNormal(corner[0], chain->mTipMtx, corner[0]);
    nw4r::math::VEC3TransformNormal(corner[3], chain->mTipMtx, corner[3]);
    pos->set(rec->mPos.x, rec->mPos.y, rec->mPos.z);
}

// The same for the lower two corners, with a hanging chain.
void LOD::LODObjectDraw::swingLowerEdge(ml::CVec3* pos, ml::CVec3* corner,
                                                LodBillboardRec* rec, s32 index) {
    const LODSwingChain* chain = &LodSwings->mChains[((index + LodElemIndex) & 4) + 8];
    nw4r::math::VEC3TransformNormal(corner[1], chain->mTipMtx, corner[1]);
    nw4r::math::VEC3TransformNormal(corner[2], chain->mTipMtx, corner[2]);
    pos->set(rec->mPos.x, rec->mPos.y, rec->mPos.z);
}

// Builds the node matrices of a draw object and hands those of the moving nodes to
// the scene collision.
void LOD::LODObjectDraw::updateColiMatrices(u32 typeIndex, const LODElemDesc* elem,
                                                u8 moverIndex) {
    LodDrawObject* obj = (LodDrawObject*)((u8*)LodFile + LodTypeDescs[typeIndex].mData);
    LodCurrentObject = obj;

    buildNodeMatrices(obj);

    LodNode* rec = LodCurrentObject->getData<LodNode>(obj->mRecordOffset);
    ml::CMat34 work;
    work.set(elem->mMtx[0], elem->mMtx[1], elem->mMtx[2], elem->mPos.x,
             elem->mMtx[3], elem->mMtx[4], elem->mMtx[5], elem->mPos.y,
             elem->mMtx[6], elem->mMtx[7], elem->mMtx[8], elem->mPos.z);
    for (int i = 0; i < obj->mRecordCount; i++, rec++) {
        if (rec->mFlags & LodNode::FLAG_MOVES_COLI) {
            ml::CMat34::mul(work, LodNodeMtxs[i], work);
            getScnHandle()->setMoverMatrix(moverIndex, (const CColiMtx*)&work);
        }
    }
}
