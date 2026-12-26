#pragma once

//Types/defines for SB script files.

#include <types.h>

#ifdef __cplusplus
extern "C" {
#endif

//Minimum supported SB version
#define SB_MIN_VERSION 2

enum SBFlags{
    SB_FLAG_LOADED    = 1 << 0, //Stored in the runtime flag byte (offset 0x7)
    SB_FLAG_ENCRYPTED = 1 << 1  //Stored in the normal flag byte (offset 0x6)
};

/*
The structs below are the file as it is on the disc: big endian, and with offsets where retail puts
pointers at runtime (vmLink). They stay like that in memory, because a pointer does not fit the 4 bytes of
an offset on a 64-bit host. The fields are bytes, so that only sbGet/sbPut can read or write them.
*/
typedef struct SBu16{
    u8 bytes[2];
} SBu16;

typedef struct SBu32{
    u8 bytes[4];
} SBu32;

static inline u16 sbGet16(SBu16 field){
    return (u16)(field.bytes[0] << 8 | field.bytes[1]);
}

static inline u32 sbGet32(SBu32 field){
    return (u32)field.bytes[0] << 24 | (u32)field.bytes[1] << 16 | (u32)field.bytes[2] << 8 | field.bytes[3];
}

static inline void sbPut16(SBu16* field, u16 value){
    field->bytes[0] = (u8)(value >> 8);
    field->bytes[1] = (u8)value;
}

typedef struct SBSectionHeader{
    SBu32 entriesOffset;  //0x0
    SBu32 entries; //0x4
    SBu32 offsetSize;  //0x8
} SBSectionHeader;

//The section offsets are from the start of the file (sbSection)
typedef struct SBHeader{
    char magic[4];             //0x0
    u8 version;                //0x4
    u8 pad_05; //unused?
    u8 flags;                  //0x6
    /* Reserved by the VM as a place to store various flags during runtime. Only the first bit
    (for the loaded flag) gets used, however. */
    u8 vmFlags;                //0x7
    SBu32 codeOfs;            //0x8
    SBu32 idPoolOfs;          //0xC
    SBu32 intPoolOfs;         //0x10
    SBu32 fixedPoolOfs;       //0x14
    SBu32 stringPoolOfs;      //0x18
    SBu32 functionPoolOfs;    //0x1C
    SBu32 pluginImportsOfs;   //0x20
    SBu32 ocImportsOfs;       //0x24
    SBu32 functionImportsOfs; //0x28
    SBu32 staticVarsOfs;      //0x2C
    SBu32 localPoolOfs;       //0x30
    SBu32 sysAtrPoolOfs;      //0x34
    SBu32 usrAtrPoolOfs;      //0x38
    SBu32 debugSymbolsOfs;    //0x3C
} SBHeader;

//Section specific structs

//Function pool
typedef struct FunctionPoolEntry{
    SBu16 nameId;     //0x0
    SBu16 argCount;   //0x2: declared arguments
    SBu16 retCount;   //0x4: return values
    u8 pad_06[2];     //0x6
    SBu16 localPool;  //0x8: local pool id (0xFFFF = none)
    u8 pad_0A[2];     //0xA
    SBu32 pc;         //0xC: initial pc
    u8 pad_10[0x14 - 0x10];
} FunctionPoolEntry;

//Plugin imports
//Both are ids of names in the file. vmLink replaces them by the numbers of the plugin and of its function.
typedef struct PluginImportEntry{
    SBu16 plugin; //0x0
    SBu16 func;   //0x2
} PluginImportEntry;

//OC imports
typedef struct OCImportEntry{
    SBu16 oc; //0x0 id of the name, then number of the OC
} OCImportEntry;

//Function imports
//Name ids, then the numbers of the package and of its function.
typedef struct FunctionImportEntry{
    SBu16 package; //0x0
    SBu16 func;    //0x2
} FunctionImportEntry;

//Local pool
typedef struct LocalPoolEntry{
    SBu32 offset; //0x0 offset of the values from the entry
    SBu32 count;  //0x4
} LocalPoolEntry;

//Initial value of a static or local variable. vmDecodeValue makes a VMArg of it.
typedef struct SBValue{
    u8 type;     //0x0 VMTypes
    u8 unk1;     //0x1
    SBu16 aux;   //0x2
    SBu32 value; //0x4 number, index of a string or of an import
} SBValue;

#ifdef __cplusplus
#define SB_STATIC_ASSERT static_assert
#else
#define SB_STATIC_ASSERT _Static_assert
#endif
SB_STATIC_ASSERT(sizeof(SBSectionHeader) == 0xC, "SBSectionHeader");
SB_STATIC_ASSERT(sizeof(SBHeader) == 0x40, "SBHeader");
SB_STATIC_ASSERT(sizeof(FunctionPoolEntry) == 0x14, "FunctionPoolEntry");
SB_STATIC_ASSERT(sizeof(PluginImportEntry) == 4, "PluginImportEntry");
SB_STATIC_ASSERT(sizeof(OCImportEntry) == 2, "OCImportEntry");
SB_STATIC_ASSERT(sizeof(FunctionImportEntry) == 4, "FunctionImportEntry");
SB_STATIC_ASSERT(sizeof(LocalPoolEntry) == 8, "LocalPoolEntry");
SB_STATIC_ASSERT(sizeof(SBValue) == 8, "SBValue");
#undef SB_STATIC_ASSERT

#ifdef __cplusplus
}
#endif
