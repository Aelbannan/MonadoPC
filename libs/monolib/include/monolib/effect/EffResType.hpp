#pragma once

#include <types.h>
#include <monado/endian.hpp>

// Halfword of the effect resource tables, which stay in memory in big endian: it converts when it is read. The alignment is inferred from the functions that read them
// (CEffectObj::update and init, EffectNode::init, stepAnims and stepPos, EffectRoot::addSchedReq).
typedef monado::be_u16 EffResU16;
