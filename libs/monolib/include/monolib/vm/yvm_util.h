#pragma once

#include "monolib/vm/yvm_types.h"

//Utility functions/macros

//Q20.12 fixed point macros (20 integer bits, 12 fraction bits)
#define FIXED_TO_INT(x) ((x) >> 12)
#define INT_TO_FIXED(x) ((x) << 12)

//Utility pointer functions

//Section of a script file. `ofs` is a field of its header.
static inline SBSectionHeader* sbSection(const SBHeader* header, SBu32 ofs){
    return (SBSectionHeader*)((u8*)header + sbGet32(ofs));
}

static inline void* getSectionEntriesPtr(const SBSectionHeader* header){
    return (u8*)header + sbGet32(header->entriesOffset);
}

static inline SBValue* getLocalValues(const LocalPoolEntry* entry){
    return (SBValue*)((u8*)entry + sbGet32(entry->offset));
}

//Copies member by member, not as a struct: retail does it in this order.
static inline void copyArg(VMArg* lhs, const VMArg* rhs){
    lhs->type = rhs->type;
    lhs->unk1 = rhs->unk1;
#ifdef __MWERKS__
    *(u32*)&lhs->aux = *(const u32*)&rhs->aux;
    *(u16*)((u8*)lhs + 6) = *(const u16*)((const u8*)rhs + 6);
#else
    //The words above assume an 8-byte VMArg; with 64-bit pointers it is larger.
    lhs->aux = rhs->aux;
    lhs->value = rhs->value;
#endif
}

static inline void saveArg(VMThread* pThread, VMArg* pArg, int index){
    copyArg(&pThread->exceptionArgs[index], pArg);
}

static inline void setThreadSleepFlag(VMThread* pThread, BOOL state){
    if(state == TRUE) pThread->flags |= VM_THREAD_ASLEEP;
    else pThread->flags &= ~VM_THREAD_ASLEEP;
}
