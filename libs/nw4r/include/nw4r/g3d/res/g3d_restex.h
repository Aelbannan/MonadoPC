#ifndef NW4R_G3D_RES_RES_TEX_H
#define NW4R_G3D_RES_RES_TEX_H
#include <nw4r/types_nw4r.h>

#include <nw4r/g3d/res/g3d_rescommon.h>

#include <revolution/GX.h>

namespace nw4r {
namespace g3d {

class ResFile;

struct ResTexData {
    enum Flag {
        FLAG_CIFMT = (1 << 0),
    };

    ResBlockHeaderData header; // at 0x0
    be_u32 revision;           // at 0x8
    be_s32 toResFileData;      // at 0xC
    be_s32 toTexData;          // at 0x10
    be_s32 name;               // at 0x14
    be_u32 flag;               // at 0x18
    be_u16 width;              // at 0x1C
    be_u16 height;             // at 0x1E
    union {
        ut::ResEnum<GXTexFmt> fmt;
        ut::ResEnum<GXCITexFmt> cifmt;
    };                    // at 0x20
    be_u32 mipmap_level;  // at 0x24
    be_f32 min_lod;       // at 0x28
    be_f32 max_lod;       // at 0x2C
    be_s32 original_path; // at 0x30
    be_s32 toResUserData; // at 0x34
};
static_assert(sizeof(ResTexData) == 0x38);

} // namespace g3d
} // namespace nw4r

#include <nw4r/g3d/res/g3d_restex_ac.h>

#endif
