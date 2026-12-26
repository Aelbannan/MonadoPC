#pragma once

#include "monolib/scn/ScnColi.hpp"
#include "kyoshin/CamShake.hpp" // CamShakeParams
#include <types.h>
#include "kyoshin/cf/CfGameManagerData.hpp"

#include "kyoshin/action/CActParamData.hpp"
#include "kyoshin/cf/CfMapItemManager.hpp"
#include <string.h>
#include "kyoshin/cf/CtrlMoveBase.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/IActParamEvent.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"

// Action event that starts an effect (CfObjectImplMove::onEffect).
struct ActParamEffectRec {
    ActParamRecHead mHead;
    monado::be_u16 mFrame;                   // 0x08 frame it fires at, 0 = the end of the animation
    u8 mMode;                     // 0x0a 0 = common effect, 1 = effect of the object, 2 = map effect
    u8 _pad0B;
    monado::be_u16 mEffectId;                // 0x0c
    u8 mTypeFlags;                // 0x0e low 7 bits: what it is attached to, bit 7: fixed scale
    u8 mCount;                    // 0x0f frame step of the effect, 0 = as it is
};

// Action event that shakes the camera (CfObjectImplMove::onCamShake).
struct ActParamCamShakeRec {
    ActParamRecHead mHead;
    monado::be_u16 mFrame;                   // 0x08 frame it fires at, 0 = the end of the animation
    u8 _pad0A[2];
    monado::be_f32 mShake[sizeof(CamShakeParams) / sizeof(float)]; // 0x0c shake next to the camera (CamShakeParams)
    monado::be_f32 mRange;                   // 0x40 0 = by the size of the model

    CamShakeParams getShake() const {
        float values[sizeof(CamShakeParams) / sizeof(float)];
        for (size_t i = 0; i < sizeof(values) / sizeof(float); i++) {
            values[i] = mShake[i];
        }
        CamShakeParams shake;
        memcpy(&shake, values, sizeof(shake));
        return shake;
    }
};
static_assert(offsetof(ActParamCamShakeRec, mRange) == 0x40);

// Action event that plays a sound (CfObjectImplMove::onSound).
struct ActParamSoundRec {
    ActParamRecHead mHead;
    monado::be_u16 mFrame;                   // 0x08 frame it fires at, 0 = the end of the animation
    u8 mode;                      // 0x0a 0 = plain, 1 = linked, 2 = played by the object
    u8 volume;                    // 0x0b (percent)
    monado::be_u16 relayId;                  // 0x0c
    monado::be_u16 soundId;                  // 0x0e
    monado::be_u16 range;                    // 0x10 (0 = default 30)
    char boneName[1];             // 0x12 (NUL-terminated)
};
static_assert(offsetof(ActParamEffectRec, mCount) == 0x0F);
static_assert(offsetof(ActParamSoundRec, boneName) == 0x12);
