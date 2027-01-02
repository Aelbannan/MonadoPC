#pragma once

#include <types.h>

// Owner header for kyoshin/cf/CPartyGauge.cpp.
namespace cf {

class CfObject;

// The points of the party gauge, 0 to 300, and the time until they fall again.
class CPartyGauge {
public:
    CPartyGauge();

    void tickDecay();
    s32 addClamped(s32 delta, const CfObject* earner = nullptr); // PC version: who earned it, if known
    s32 setClamped(s32 value);
    s32 setGauge(s32 newVal);

    s32 gaugeValue;   // +0x00: party gauge, 0 to 300 // name-guess: gaugeValue
    f32 tickAccum;    // +0x04: accumulated scaled frame time until next tick // name-guess: tickAccum
};

}
