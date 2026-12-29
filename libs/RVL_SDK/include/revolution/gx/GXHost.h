#ifndef RVL_SDK_GX_HOST_H
#define RVL_SDK_GX_HOST_H
/**
 * PC port: host names of the GX and VI symbols that Aurora also defines, but
 * with another signature, another object size or another behavior. The names
 * have C linkage, so without this the linker would silently bind the game to a
 * function with the wrong ABI.
 *
 * Every other GX function is called by its own name. ReplicaMonado_headless defines
 * the host names in src/monado/gfx_headless, ReplicaMonado in
 * src/monado/gfx_aurora; src/monado/gfx_common has what they share.
 */
#ifndef __MWERKS__

// Aurora's GXTexObj has 64 bytes and its GXTlutObj 40, against 32 and 12 here,
// where both are also embedded in game classes and in .brres materials.
#define GXInitTexObj monado_GXInitTexObj
#define GXInitTexObjCI monado_GXInitTexObjCI
#define GXInitTexObjLOD monado_GXInitTexObjLOD
#define GXInitTexObjFilter monado_GXInitTexObjFilter
#define GXInitTexObjTlut monado_GXInitTexObjTlut
#define GXInitTexObjWrapMode monado_GXInitTexObjWrapMode
#define GXInitTexObjUserData monado_GXInitTexObjUserData
#define GXGetTexObjUserData monado_GXGetTexObjUserData
#define GXGetTexObjLODAll monado_GXGetTexObjLODAll
#define GXGetTexObjWidth monado_GXGetTexObjWidth
#define GXGetTexObjHeight monado_GXGetTexObjHeight
#define GXGetTexObjFmt monado_GXGetTexObjFmt
#define GXGetTexObjMipMap monado_GXGetTexObjMipMap
#define GXGetTexObjWrapS monado_GXGetTexObjWrapS
#define GXGetTexObjWrapT monado_GXGetTexObjWrapT
#define GXGetTexObjTlut monado_GXGetTexObjTlut
#define GXLoadTexObj monado_GXLoadTexObj
#define GXInitTlutObj monado_GXInitTlutObj
#define GXLoadTlut monado_GXLoadTlut
#define GXInvalidateTexAll monado_GXInvalidateTexAll

// Aurora: (attr, base, u32 size, stride, bool littleEndian)
#define GXSetArray monado_GXSetArray
// Aurora: the color comes last
#define GXSetFog monado_GXSetFog
// Aurora: returns the FIFO instead of copying it
#define GXGetCPUFifo monado_GXGetCPUFifo
#define GXGetGPFifo monado_GXGetGPFifo

// Aurora insists on GXEnd, which is optional on the Wii
#define GXBegin monado_GXBegin
// Aurora ignores the tokens and FIFO breakpoints
#define GXEnableBreakPt monado_GXEnableBreakPt
#define GXSetDrawSync monado_GXSetDrawSync
#define GXReadDrawSync monado_GXReadDrawSync
// The VI implementation has to know about these
#define GXCopyDisp monado_GXCopyDisp

// Aurora has these four render modes, two of them with other contents
#define GXNtsc480Int monado_GXNtsc480Int
#define GXNtsc480IntDf monado_GXNtsc480IntDf
#define GXPal528IntDf monado_GXPal528IntDf
#define GXMpal480IntDf monado_GXMpal480IntDf

// Aurora's VI has stubs under these names
#define VIInit monado_VIInit
#define VIConfigure monado_VIConfigure
#define VIConfigurePan monado_VIConfigurePan
#define VIFlush monado_VIFlush
#define VIGetTvFormat monado_VIGetTvFormat

#include <types.h>

#ifdef __cplusplus
extern "C" {
#endif

// Append to the graphics FIFO. The values are in host byte order.
void monadoGXWrite8(u8 value);
void monadoGXWrite16(u16 value);
void monadoGXWrite32(u32 value);

#ifdef __cplusplus
}

/**
 * The write-gather pipe: an assignment to a member appends to the FIFO. There
 * is no member for pointers, because the FIFO takes 32-bit addresses.
 */
struct MonadoWGPipe {
    struct Port8 {
        void operator=(int value) const { monadoGXWrite8(static_cast<u8>(value)); }
    };
    struct Port16 {
        void operator=(int value) const { monadoGXWrite16(static_cast<u16>(value)); }
    };
    struct Port32 {
        void operator=(u32 value) const { monadoGXWrite32(value); }
    };
    struct PortFloat {
        void operator=(float value) const {
            u32 bits;
            __builtin_memcpy(&bits, &value, sizeof(bits));
            monadoGXWrite32(bits);
        }
    };

    Port8 c, uc;
    Port16 s, us;
    Port32 i, ui;
    PortFloat f;
};

static const MonadoWGPipe WGPIPE = {};
#endif

#endif
#endif
