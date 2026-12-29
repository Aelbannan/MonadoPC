#include "monolib/vm/yvm2.h"
#include "monolib/vm/yvm_debug.h"
#include "monolib/vm/yvm_util.h"
#include "monolib/vm/yvm_opcode_data.h"
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>
#include <revolution/OS.h>

//TODO: this entire file still needs major cleanup

//Opcode data: name, parameter byte count and change of the stack pointer per opcode
VMCOpcode vmcOpcodes[VMC_MAX] = {
    {"NOP", 0, 0},
    {"CONST_0", 0, 1},
    {"CONST_1", 0, 1},
    {"CONST_2", 0, 1},
    {"CONST_3", 0, 1},
    {"CONST_4", 0, 1},
    {"CONST_I", 1, 1},
    {"CONST_I_W", 2, 1},
    {"POOL_INT", 1, 1},
    {"POOL_INT_W", 2, 1},
    {"POOL_FIXED", 1, 1},
    {"POOL_FIXED_W", 2, 1},
    {"POOL_STR", 1, 1},
    {"POOL_STR_W", 2, 1},
    {"LD", 1, 1},
    {"ST", 1, -1},
    {"LD_ARG", 1, 1},
    {"ST_ARG", 1, -1},
    {"ST_ARG_OMIT", 1, -1},
    {"LD_0", 0, 1},
    {"LD_1", 0, 1},
    {"LD_2", 0, 1},
    {"LD_3", 0, 1},
    {"ST_0", 0, -1},
    {"ST_1", 0, -1},
    {"ST_2", 0, -1},
    {"ST_3", 0, -1},
    {"LD_ARG_0", 0, 1},
    {"LD_ARG_1", 0, 1},
    {"LD_ARG_2", 0, 1},
    {"LD_ARG_3", 0, 1},
    {"ST_ARG_0", 0, -1},
    {"ST_ARG_1", 0, -1},
    {"ST_ARG_2", 0, -1},
    {"ST_ARG_3", 0, -1},
    {"LD_STATIC", 1, 1},
    {"LD_STATIC_W", 2, 1},
    {"ST_STATIC", 1, -1},
    {"ST_STATIC_W", 2, -1},
    {"LD_AR", 0, -1},
    {"ST_AR", 0, -3},
    {"LD_NIL", 0, 1},
    {"LD_TRUE", 0, 1},
    {"LD_FALSE", 0, 1},
    {"LD_FUNC", 1, 1},
    {"LD_FUNC_W", 2, 1},
    {"LD_PLUGIN", 1, 1},
    {"LD_PLUGIN_W", 2, 1},
    {"LD_FUNC_FAR", 1, 1},
    {"LD_FUNC_FAR_W", 2, 1},
    {"MINUS", 0, 0},
    {"NOT", 0, -1},
    {"L_NOT", 0, -1},
    {"ADD", 0, -1},
    {"SUB", 0, -1},
    {"MUL", 0, -1},
    {"DIV", 0, -1},
    {"MOD", 0, -1},
    {"OR", 0, -1},
    {"AND", 0, -1},
    {"R_SHIFT", 0, -1},
    {"L_SHIFT", 0, -1},
    {"EQ", 0, -1},
    {"NE", 0, -1},
    {"GT", 0, -1},
    {"LT", 0, -1},
    {"GE", 0, -1},
    {"LE", 0, -1},
    {"L_OR", 0, -1},
    {"L_AND", 0, -1},
    {"JMP", 2, 0},
    {"JPF", 2, -1},
    {"CALL", 1, 0},
    {"CALL_W", 2, 0},
    {"CALL_IND", 0, 0},
    {"RET", 0, 0},
    {"NEXT", 0, 0},
    {"PLUGIN", 1, 0},
    {"PLUGIN_W", 2, 0},
    {"CALL_FAR", 1, 0},
    {"CALL_FAR_W", 2, 0},
    {"GET_OC", 1, 0},
    {"GET_OC_W", 2, 0},
    {"GETTER", 1, 0},
    {"GETTER_W", 2, 0},
    {"SETTER", 1, -1},
    {"SETTER_W", 2, -1},
    {"SEND", 1, 0},
    {"SEND_W", 2, 0},
    {"TYPEOF", 0, 0},
    {"SIZEOF", 0, 0},
    {"SWITCH", 1, 0},
    {"INC", 0, 0},
    {"DEC", 0, 0},
    {"EXIT", 0, 0},
    {"BP", 0, 0},
};

//VM type names
const char* vmTypeNames[VM_MAX_TYPE] = {
    "nil", "true", "false", "int", "fixed", "string", "array", "function", "plugin", "OC", "sys"
};


VMState vmState;

void vmInit(){
    //Clear the vm state struct
    memset(&vmState, 0, sizeof(VMState));
}

//Checks to see if the header of the sb file is valid
BOOL vmSbChk(const SBHeader* pHeader){
    if(pHeader == NULL) return FALSE;

    //Check the magic value
    const char* magic = pHeader->magic;
    if(magic[0] != 'S' || magic[1] != 'B' || magic[2] != ' ' || magic[3] != ' '){
        return FALSE;
    }

    //Check the version
    return pHeader->version >= SB_MIN_VERSION;
}

//Finds the package entry that matches the given script data pointer
VMPackage* vmPackageSearch(SBHeader* pData){
    VMPackage* curPackage = vmState.packages;

    for(int i = 0; i < MAX_PACKAGES; i++){
        //If the current slot has a matching script data pointer, we found a match
        if(curPackage->scriptDataPtr == pData){
            return &vmState.packages[i];
        }
        curPackage++;
    }

    return NULL;
}


int vmPackageSearchIdx(SBHeader* data){
    for(int i = 0; i < MAX_PACKAGES; i++){
        if(vmState.packages[i].scriptDataPtr == data){
            return i;
        }
    }

    return -1;
}

//Registers the given script data as a new package in the list of packages
BOOL vmPackageRegist(SBHeader* data){
    //Check if the package has already been registered
    if (vmPackageSearch(data) != NULL) {
        return TRUE;
    }

    //If not found, look for an empty slot to register the package in
    VMPackage* curPackage = vmState.packages;
    for(int i = 0; i < MAX_PACKAGES; i++){
        //If the current slot is empty (script data pointer is null), use it to register this script
        if (curPackage->scriptDataPtr == NULL) {
            curPackage->scriptDataPtr = data;
            return TRUE;
        }
        curPackage++;
    }

    //No available slot was found
    return FALSE;
}

//Makes a variable of its initial value in the file and resolves what it refers to.
static void vmDecodeValue(SBHeader* data, VMArg* pArg, const SBValue* pValue){
    u32 value = sbGet32(pValue->value);

    pArg->type = pValue->type;
    pArg->unk1 = pValue->unk1;
    pArg->aux = sbGet16(pValue->aux);
    pArg->value.pointerVal = NULL; //all bytes of the union
    pArg->value.uintVal = value;

    switch(pArg->type){
        case VM_TYPE_STRING: {
            pArg->value.pointerVal = vmStringPoolGet(data, value);
            break;
        }
        case VM_TYPE_PLUGIN: {
            const PluginImportEntry* pluginImports = getSectionEntriesPtr(sbSection(data, data->pluginImportsOfs));
            pArg->aux = sbGet16(pluginImports[value].plugin);
            pArg->value.uintVal = sbGet16(pluginImports[value].func);
            break;
        }
        case VM_TYPE_FUNCTION: {
            if (pArg->aux == 0) {
                pArg->aux = vmPackageSearchIdx(data);
            } else {
                const FunctionImportEntry* funcImports = getSectionEntriesPtr(sbSection(data, data->functionImportsOfs));
                pArg->aux = sbGet16(funcImports[value].package);
                pArg->value.uintVal = sbGet16(funcImports[value].func);
            }
            break;
        }
    }
}

/*
Static variables of the scripts. Retail has them in the file, which only works while a VMArg is as large as a
value in the file. Like there, they belong to the loaded file: they stay when it is unlinked or the VM is
initialised again, and start anew when the buffer gets another file.
*/
typedef struct VMStatics{
    struct VMStatics* next;
    SBHeader* scriptData;
    u32 capacity; //entries of vars
    VMArg* vars;
} VMStatics;

static VMStatics* sStatics;

static VMStatics* vmStaticsSearch(SBHeader* data){
    for(VMStatics* it = sStatics; it != NULL; it = it->next){
        if(it->scriptData == data) return it;
    }
    return NULL;
}

//Sets the static variables of a script to their initial values.
static VMArg* vmStaticsInit(SBHeader* data){
    SBSectionHeader* section = sbSection(data, data->staticVarsOfs);
    const SBValue* values = getSectionEntriesPtr(section);
    u32 count = sbGet32(section->entries);
    VMStatics* statics = vmStaticsSearch(data);

    if(statics == NULL){
        statics = calloc(1, sizeof(VMStatics));
        if(statics == NULL) return NULL;
        statics->scriptData = data;
        statics->next = sStatics;
        sStatics = statics;
    }

    if(statics->vars == NULL || statics->capacity < count){
        free(statics->vars);
        //One more, so that a script without static variables has a table too
        statics->vars = calloc(count + 1, sizeof(VMArg));
        statics->capacity = statics->vars != NULL ? count : 0;
        if(statics->vars == NULL) return NULL;
    }

    for(u32 i = 0; i < count; i++){
        vmDecodeValue(data, &statics->vars[i], &values[i]);
    }

    return statics->vars;
}

static VMArg* vmStaticsGet(SBHeader* data){
    VMStatics* statics = vmStaticsSearch(data);
    return statics != NULL ? statics->vars : vmStaticsInit(data);
}

void encodeScrambleSub(u8* pData, int length);

//Tries to load the given script file, and returns true/false depending on if loading was successful.
BOOL vmLink(u8* pData){
    SBHeader* header = (SBHeader*)pData;
    const char* name;
    int i;
    int count;

    //Check that the header is valid
    if (!vmSbChk(header)) {
        //If not, this isn't a valid SB file
        return FALSE;
    }

    //Try to register this script as a new package
    if(!vmPackageRegist(header)) return FALSE;

    //Check if the file has already been loaded
    if (header->vmFlags & SB_FLAG_LOADED) return TRUE;
    //If not, mark that this file has been loaded by setting the corresponding flag
    header->vmFlags |= SB_FLAG_LOADED;

    //Retail converts the section offsets in the header to pointers here. They stay offsets (sbSection).

    //Descramble the script data if encrypted
    if(header->flags & SB_FLAG_ENCRYPTED){
        encodeScramble(pData);
    }

    //Load plugin imports
    SBSectionHeader* section = sbSection(header, header->pluginImportsOfs);
    PluginImportEntry* pluginImports = getSectionEntriesPtr(section);
    count = sbGet32(section->entries);

    for(i = 0; i < count; i++){
        //Search for the plugin entry
        name = vmIdPoolGet(header, sbGet16(pluginImports[i].plugin));
        const char* funcName = vmIdPoolGet(header, sbGet16(pluginImports[i].func));
        u32 index = vmPluginSearch(name, funcName);

        if(index == -1) return FALSE;

        sbPut16(&pluginImports[i].plugin, index >> 16);
        sbPut16(&pluginImports[i].func, index & 0xFFFF);
    }

    //Load OC imports
    section = sbSection(header, header->ocImportsOfs);
    OCImportEntry* ocImports = getSectionEntriesPtr(section);
    count = sbGet32(section->entries);

    for(i = 0; i < count; i++){
        //Search for the OC entry
        name = vmIdPoolGet(header, sbGet16(ocImports[i].oc));
        u32 index = vmOCSearch(name);

        if(index == -1) return FALSE;

        sbPut16(&ocImports[i].oc, (u16)index);
    }

    //Load function imports
    section = sbSection(header, header->functionImportsOfs);
    FunctionImportEntry* funcImports = getSectionEntriesPtr(section);
    count = sbGet32(section->entries);

    for(i = 0; i < count; i++){
        const char* packageName = vmIdPoolGet(header, sbGet16(funcImports[i].package));
        const char* funcName = vmIdPoolGet(header, sbGet16(funcImports[i].func));

        //Search for the function import in the loaded files
        u32 index = vmFuncFarSearch(packageName, funcName);

        //If no matching function was found, return
        if(index == -1) return FALSE;

        sbPut16(&funcImports[i].package, index >> 16);
        sbPut16(&funcImports[i].func, index & 0xFFFF);
    }

    //Load static var data
    if(vmStaticsInit(header) == NULL) return FALSE;

    //Retail also resolves the values of the local pool here. vmc_call_entry does it when it copies them.

    //Resolve system attribute 1 to a package index (retail inlines vmSysAtrSearch)
    //System attribute 1 names the package
    const char* packageName = vmSysAtrSearch(header, 1);

    VMPackage* package = vmPackageSearch(header);
    package->name = packageName;

    return TRUE;
}

BOOL vmUnlink(u8* pData){
    SBHeader* header = (SBHeader*)pData;
    //This could just use vmPackageSearchIdx instead... 
    VMPackage* package = vmPackageSearch(header);
    if(package != NULL){
        int index = vmPackageSearchIdx(header);
        VMState* state = &vmState;

        for(int i = 0; i < MAX_THREADS; i++){
            if(state->threads[i].startPackage == index){
                state->threads[i].scriptData = NULL;
            }
        }

        package->scriptDataPtr = NULL;
        package->name = NULL;
        return TRUE;
    }

    return FALSE;
}

void vmStart(u8* pData){
    SBHeader* header = (SBHeader*)pData;
    vmThreadCreate(header, sbGet32(sbSection(header, header->codeOfs)->entries));
}

/* Updates the thread pointer list to have pointers to currently active threads while maintaining
the order from the main thread list. */
void vmSchedule(){
    int i;
    int total = 0;

    //Search for non empty thread slots, and save pointers to each in the pointer list in order
    for(i = 0; i < MAX_THREADS; i++){
        if (vmState.threads[i].scriptData != NULL) {
            vmState.threadList[total++] = &vmState.threads[i];
        }
    }

    //Set all remaining entries to null
    for(i = total; i < MAX_THREADS; i++){
        vmState.threadList[i] = NULL;
    }

}

//Executes a single instruction on the given thread.
int vmCodeExec(VMThread* pThread){
    //Set this thread as the active thread
    vmState.activeThread = pThread;

    int pc = pThread->reg.pc;
    u8 code = pThread->codeData[pc];
    //Call the corresponding opcode handler function
    OpcodeFunc func = vmcOpcodeFuncs[code];
    int result = func(pThread, code);

    if (result == VMC_RESULT_WAIT) {
        pThread->flags |= VM_THREAD_WAITING;
        pThread->reg.pc = pc;
    }else {
        pThread->flags &= ~VM_THREAD_WAITING;
        vmWkIdxSet(pThread, 0);
    }

    if (pThread->scriptData == NULL) {
      result = VMC_RESULT_EXIT;
    }

    return result;
}

//Finds a thread based on its ID.
VMThread* vmThreadSearch(u32 id){
    for(int i = 0; i < MAX_THREADS; i++){
        if (vmState.threads[i].scriptData != NULL && id == vmState.threads[i].id) {
            return &vmState.threads[i];
        }
    }

    return NULL;
}

//Removes a thread based on its ID.
void vmThreadRemove(u32 id){
    VMThread* threadToRemove = vmThreadSearch(id);

    if (threadToRemove != NULL) {
        threadToRemove->scriptData = NULL;
    }
}

void vmThreadExec(VMThread* pThread){
    int result = 0;

    //Set this thread as the active thread
    vmState.activeThread = pThread;

    do{
        int pc = pThread->reg.pc;
        u8 code = pThread->codeData[pc];
        //Call the corresponding opcode handler function
        result = vmcOpcodeFuncs[code](pThread, code);

        if (result == VMC_RESULT_WAIT) {
            pThread->flags |= VM_THREAD_WAITING;
            pThread->reg.pc = pc;
        }else {
            pThread->flags &= ~VM_THREAD_WAITING;
            vmWkIdxSet(pThread, 0);
        }

        if (pThread->scriptData == NULL) {
          result = VMC_RESULT_EXIT;
        }
    }while(result == VMC_RESULT_CONTINUE && (pThread->flags & VM_THREAD_ASLEEP) == 0);

    if(result == VMC_RESULT_EXIT) vmThreadRemove(pThread->id); //Search for the thread we already have... :)
}

bool vmThreadIsAwake(VMThread* pThread){
    return (pThread->flags & VM_THREAD_ASLEEP) == 0;
}

//PC version
static BOOL (*vmExecBegin)(VMThread*) = NULL;
static void (*vmExecEnd)(VMThread*) = NULL;
static void (*vmExecSplit)(u32 id, u32 newId) = NULL;

void vmExecHookSet(BOOL (*begin)(VMThread*), void (*end)(VMThread*), void (*split)(u32 id, u32 newId)){
    vmExecSplit = split;
    vmExecBegin = begin;
    vmExecEnd = end;
}

void vmExec(){
    //Update the thread pointer list
    vmSchedule();

    //Clear the active thread pointer
    vmState.activeThread = NULL;

    //Update all active threads using the updated pointer list
    for(int i = 0; i < MAX_THREADS; i++){
        VMThread* thread = vmState.threadList[i];

        if (thread != NULL && thread->scriptData != NULL && vmThreadIsAwake(thread)) {
            if (vmExecBegin != NULL && !vmExecBegin(thread)) continue; //PC version
            vmThreadExec(thread);
            if (vmExecEnd != NULL) vmExecEnd(thread);
        }
    }
}

BOOL vmPluginModuleSearch(const char* name){
    for(int i = 0; i < MAX_PLUGINS; i++){
        char* pluginName = vmState.plugins[i].name;
        //A plugin is already registered if its name matches
        if(pluginName != NULL && strcmp(pluginName, name) == 0){
            return TRUE;
        }
    }

    return FALSE;
}

BOOL vmPluginRegist(const char* name, PluginFuncData* plugin_funcs){
    if(vmPluginModuleSearch(name)){
        //If the plugin has already been registered, return early
        return TRUE;
    }

    for(int i = 0; i < MAX_PLUGINS; i++){
        if(vmState.plugins[i].name == NULL){
            vmState.plugins[i].name = (char*)name;
            vmState.plugins[i].funcs = plugin_funcs;
            return TRUE;
        }
    }

    return FALSE;
}

// Number of arguments: the last entry of the stack.

u8 vmArgCntGet(VMThread* pThread){
    return (pThread->stack + pThread->reg.sp)[-1].value.uintVal;
}

//Not official
void vmArgCntSet(VMThread* pThread, u32 value){
    (pThread->stack + pThread->reg.sp)[-1].value.uintVal = value;
}

VMArg* vmArgPtrGet(VMThread* pThread, int index){
    if(vmArgCntGet(pThread) < index || index == 0){
        vmHalt();
    }

    return (VMArg*)&pThread->stack[pThread->reg.sp - 1 - index];
}

BOOL vmArgOmitChk(VMThread* pThread, int index){
    int count = vmArgCntGet(pThread);

    if(index == 0){
        vmHalt();
    }

    if(count < index){
        return TRUE;
    }

    return pThread->stack[(pThread->reg.sp - 1) - index].type == VM_TYPE_NIL;
}

BOOL vmArgBoolGet(u32 index, VMArg* pArg){
    int type = pArg->type;

    if(type != VM_TYPE_TRUE && type != VM_TYPE_FALSE){
        vmArgErr();
    }

    return type != VM_TYPE_FALSE;
}

int vmArgIntGet(u32 index, VMArg* pArg){
    int type = pArg->type;
    int result;

    if(type == VM_TYPE_FIXED){
        //Convert from fixed to int
        result = FIXED_TO_INT(pArg->value.intVal);
    }else{
        if(type != VM_TYPE_INT){
            vmArgErr();
        }

        result = pArg->value.intVal;
    }

    return result;
}

int vmArgFixedGet(u32 index, VMArg* pArg){
    int type = pArg->type;
    int result;

    if(type == VM_TYPE_INT){
        //Convert from int to fixed
        result = INT_TO_FIXED(pArg->value.intVal);
    }else{
        if(type != VM_TYPE_FIXED){
            vmArgErr();
        }

        result = pArg->value.intVal;
    }

    return result;
}

const char* vmArgStringGet(u32 index, VMArg* pArg){
    int type = pArg->type;

    if(type != VM_TYPE_STRING){
        vmArgErr();
    }

    return (const char*)pArg->value.pointerVal;
}

u32 vmArgFunctionGet(u32 index, VMArg* pArg){
    int type = pArg->type;

    if(type != VM_TYPE_FUNCTION){
        vmArgErr();
    }

    return (pArg->aux << 16) | (pArg->value.uintVal & 0xFFFF);
}

VMArg* vmArgArrayGet(u32 index, VMArg* pArg){
    int type = pArg->type;

    if(type != VM_TYPE_ARRAY){
        vmArgErr();
    }

    return pArg;
}

static BOOL getArray(VMThread* pThread, VMArg* pArg, int index, void** pArray);
static BOOL setArray(VMThread* pThread, VMArg* pArg, int index, VMArg* value);

VMArg* vmArrayGet(VMThread* pThread, VMArg* pArg, int index){
    void* array;
    if(!getArray(pThread, pArg, index, &array)) vmHalt();
    return array;
}

void vmArraySet(VMThread* pThread, VMArg* pArg, int index, VMArg* value){
    if(!setArray(pThread, pArg, index, value)) vmHalt();
}

VMArg* vmArgOCGet(u32 index, VMArg* pArg){
    int type = pArg->type;

    if(type != VM_TYPE_OC){
        vmArgErr();
    }

    return pArg;
}

void vmPush(VMThread* pThread, VMArg* pArg){
    VMArg* top = &pThread->stack[pThread->reg.sp++];
    copyArg(top, pArg);
}

void vmRetValSet(VMThread* pThread, VMArg* pArg){
    vmPush(pThread, pArg);
}

void vmWaitModeSet(VMThread* pThread){
    pThread->waitMode = TRUE;
}

u32 vmWkIdxGet(VMThread* pThread){
    return pThread->wkIdx;
}

void vmWkIdxSet(VMThread* pThread, u32 index){
    pThread->wkIdx = index;
}

u32* vmWkGet(VMThread* pThread, u32 index){
    return &pThread->work[index];
}

void vmPluginExceptionThrow(VMThread* pThread){
    vmExceptionThrow(pThread, VM_EXCEPTION_PLUGIN);
}

void vmBuiltinOCRegist(OCData* pOC){
    if(pOC->selectors != NULL){
        //Set the name length for each entry
        for(OCSelector* it = pOC->selectors; it->name != NULL; it++){
            it->nameLength = strlen(it->name);
        }
    }

    vmState.builtinOC = pOC;
}

BOOL vmOCRegist(OCData* pOC){
    u32 index = vmOCSearch(pOC->name);

    if(index != -1) return TRUE;

    for(int i = 0; i < MAX_OCS; i++){
        if(vmState.ocs[i].data == NULL){
            vmState.ocs[i].data = pOC;

            if(pOC->properties != NULL){
                //Set the name length for each entry
                for(OCProperty* it = pOC->properties; it->name != NULL; it++){
                    it->nameLength = strlen(it->name);
                }
            }

            if(pOC->selectors != NULL){
                //Set the name length for each entry
                for(OCSelector* it = pOC->selectors; it->name != NULL; it++){
                    it->nameLength = strlen(it->name);
                }
            }

            return TRUE;
        }
    }

    return FALSE;
}

void vmOCExceptionThrow(VMThread* pThread){
    VMArg* arg = &pThread->stack[pThread->reg.sp];
    saveArg(pThread, arg, 0);
    vmExceptionThrow(pThread, VM_EXCEPTION_OC);
}

VMArg* vmOCPropertyGet(VMThread* pThread){
    return &pThread->stack[pThread->reg.sp - 1];
}

/*
void vmThreadNumGet(){
}
*/

void vmThreadSleepAll(u8* pScriptData){
    for(int i = 0; i < MAX_THREADS; i++){
        if(vmState.threads[i].scriptData == (SBHeader*)pScriptData){
            setThreadSleepFlag(&vmState.threads[i], TRUE);
        }
    }
}

//unused
void vmThreadWakeupAll(u8* pScriptData){
    for(int i = 0; i < MAX_THREADS; i++){
        if(vmState.threads[i].scriptData == (SBHeader*)pScriptData){
            setThreadSleepFlag(&vmState.threads[i], FALSE);
        }
    }
}

//unused
BOOL vmThreadIsFinish(u8* pScriptData){
    for(int i = 0; i < MAX_THREADS; i++){
        if(vmState.threads[i].scriptData == (SBHeader*)pScriptData){
            return FALSE;
        }
    }

    return TRUE;
}

//Makes a sleeping thread for a function (package in the upper half, index in the lower) and returns its id.
BOOL vmThreadGetOC(VMThread* pThread, int funcRef, u32* outId){
#pragma unused(pThread)

    int packageIndex = funcRef >> 16;
    int funcIndex = funcRef & 0xFFFF;

    VMThread* thread = vmThreadCreate(vmState.packages[packageIndex].scriptDataPtr, funcIndex);
    if(thread != NULL){
        setThreadSleepFlag(thread, TRUE);
        *outId = thread->id;
        return TRUE;
    }

    return FALSE;
}

// Finds a thread by ID.
VMThread* vmThreadSearchImpl(u32 id){
    for(int i = 0; i < MAX_THREADS; i++){
        if (vmState.threads[i].scriptData != NULL && id == vmState.threads[i].id) {
            return &vmState.threads[i];
        }
    }
    return NULL;
}

void vmThreadStart(VMThread* pThread, u32 threadId){
    //Search for the thread slot with the matching ID
    VMThread* thread = vmThreadSearchImpl(threadId);
    u8 argCount = vmArgCntGet(pThread);
    u32 total = argCount + 1;

    memcpy(&thread->stack[thread->reg.sp], &pThread->stack[pThread->reg.sp - total], total * sizeof(VMArg));

    thread->reg.sp += total;
    vmArgCntSet(thread, argCount);
    vmc_call_entry(thread, thread->startFunc, thread->package, 0);

    setThreadSleepFlag(thread, FALSE);
}

BOOL vmThreadEnd(u32 threadId){
    VMThread* thread = vmThreadSearch(threadId);

    if(thread != NULL){
        thread->scriptData = NULL;
        return TRUE;
    }

    return FALSE;
}

BOOL vmThreadIsAlive(u32 threadId){
    if(vmThreadSearch(threadId) != NULL) return TRUE;
    return FALSE;
}

BOOL vmThreadSleep(u32 threadId){
    VMThread* thread = vmThreadSearch(threadId);
    if(thread != NULL){
        setThreadSleepFlag(thread, TRUE);
        return TRUE;
    }

    return FALSE;
}

BOOL vmThreadWakeup(u32 threadId){
    VMThread* thread = vmThreadSearch(threadId);
    if(thread != NULL){
        setThreadSleepFlag(thread, FALSE);
        return TRUE;
    }

    return FALSE;
}

/* NOTE: In XCX, both of these functions have bounds checks for the stack pointer, but they aren't present here.
It's possible they did exist, but were debug only. */

VMArg* vmStackPrevGet(VMThread* pThread){
    return &pThread->stack[--pThread->reg.sp];
}

VMArg* vmStackNextGet(VMThread* pThread){
    return &pThread->stack[pThread->reg.sp++];
}

//Rotates each group of 4 bytes by 2 bits to the right
//aaaaaaaa bbbbbbbb cccccccc dddddddd -> ddaaaaaa aabbbbbb bbcccccc ccdddddd
void encodeScrambleSub(u8* pData, int length) {
    for(int i = 0; i < length; i += 4){
        u8 bytes[4];
        u8 low[4];
        for(int j = 0; j < 4; j++) bytes[j] = pData[j];
        for(int j = 0; j < 4; j++) {
            low[j] = bytes[j] & 3;
            bytes[j] >>= 2;
        }
        for(int j = 0; j < 4; j++) bytes[(j + 1) % 4] |= low[j] << 6;
        for(int j = 0; j < 4; j++) pData[j] = bytes[j];
        pData += 4;
    }
}

//Descrambles the data behind the entries of a section, up to the start of the next one.
static void encodeScrambleSection(SBHeader* header, SBu32 sectionOfs, SBu32 nextOfs){
    SBSectionHeader* section = sbSection(header, sectionOfs);
    u8* data = (u8*)getSectionEntriesPtr(section) + sbGet32(section->entries) * sbGet32(section->offsetSize);
    int size = (int)((u8*)sbSection(header, nextOfs) - data);
    encodeScrambleSub(data, (size/4)*4);
}

void encodeScramble(u8* pData){
    SBHeader* header = (SBHeader*)pData;

    encodeScrambleSection(header, header->idPoolOfs, header->intPoolOfs);
    encodeScrambleSection(header, header->stringPoolOfs, header->functionPoolOfs);
}

//Reads a big endian value of the given length from the thread's code.
u32 vmDataGet(VMThread* pThread, int startIndex, int length){
    //BUG: This code assumes the length is at least 1. Why??
    u32 result = pThread->codeData[startIndex];

    for(int i = 1; i < length; i++){
        result <<= 8;
        result |= pThread->codeData[++startIndex];
    }

    return result;
}

void vmExceptionProc(VMThread* pThread){
    int pc = pThread->reg.exceptionPc;
    vmDataGet(pThread, pc + 1, vmcOpcodes[pThread->codeData[pThread->reg.exceptionPc]].paramSize);
    pThread->reg.pc = pThread->reg.exceptionPc;
    vmHalt();
}

void vmExceptionThrow(VMThread* pThread, u32 exception){
    pThread->reg.exception = exception;
    pThread->reg.exceptionPc = pThread->reg.pc;
    vmExceptionProc(pThread);
}

void* poolEntryOfsGet(const SBSectionHeader* section, u32 no){
    return (u8*)getSectionEntriesPtr(section) + sbGet32(section->offsetSize) * no;
}

//The entry holds the offset of its data, in 2 or 4 bytes.
void* poolEntryGet(const SBSectionHeader* section, u32 no){
    void* entry = poolEntryOfsGet(section, no);
    u32 result;

    if (sbGet32(section->offsetSize) == 2) {
        result = sbGet16(*(SBu16*)entry);
    } else {
        result = sbGet32(*(SBu32*)entry);
    }

    return (u8*)getSectionEntriesPtr(section) + result;
}

u32 poolEntryGetU32(const SBSectionHeader* section, u32 no){
    const SBu32* entries = getSectionEntriesPtr(section);
    return sbGet32(entries[no]);
}

const char* vmIdPoolGet(SBHeader* data, u32 no){
    return poolEntryGet(sbSection(data, data->idPoolOfs), no);
}

int vmIntPoolGet(SBHeader* data, u32 no){
    return poolEntryGetU32(sbSection(data, data->intPoolOfs), no);
}

int vmFixedPoolGet(SBHeader* data, u32 no){
    return poolEntryGetU32(sbSection(data, data->fixedPoolOfs), no);
}

void* vmStringPoolGet(SBHeader* data, u32 no){
    return poolEntryGet(sbSection(data, data->stringPoolOfs), no);
}

void* vmLocalPoolGet(SBHeader* data, u32 no){
    return poolEntryGet(sbSection(data, data->localPoolOfs), no);
}

void* vmFunctionPoolGet(SBHeader* data, u32 no){
    return NULL;
}

const SBu16* vmSysAtrPoolGet(SBHeader* data, u32 no){
    return poolEntryOfsGet(sbSection(data, data->sysAtrPoolOfs), no);
}

//unused
const SBu16* vmUsrAtrPoolGet(SBHeader* data, u32 no){
    return poolEntryOfsGet(sbSection(data, data->usrAtrPoolOfs), no);
}

const char* vmSysAtrSearch(SBHeader* data, u32 no){
    u16 idNo = sbGet16(*vmSysAtrPoolGet(data, no));
    if (idNo == 0xFFFF) return NULL;
    else return vmIdPoolGet(data, idNo);
}

u32 vmPluginSearch(const char* pPluginName, const char* pFuncName){
    for(int i = 0; i < MAX_PLUGINS; i++){
        const char* name = vmState.plugins[i].name;
        if (name != NULL && strcmp(name, pPluginName) == 0) {
            for(int j = 0; vmState.plugins[i].funcs[j].name != NULL; j++) {
                if (strcmp(vmState.plugins[i].funcs[j].name, pFuncName) == 0) {
                    return (i << 16) | j;
                }
            }
        }
    }

    return -1;
}

u32 vmOCSearch(const char* name){
    VMState* state = &vmState;

    for(int i = 0; i < MAX_OCS; i++) {
        OCData* data = state->ocs[i].data;
        if (data != NULL && strcmp(data->name, name) == 0){
            return i;
        }
    }

    return -1;
}

u32 vmPropertySearch(OCData* pOC, const char* pName){
    int length = strlen(pName);

    if(pOC->properties != NULL){
        u32 i = 0;

        while(pOC->properties[i].name != NULL){
            OCProperty* entry = &pOC->properties[i];

            if(length == entry->nameLength && strcmp(pName, entry->name) == 0){
                return i;
            }
            i++;
        }
    }

    return -1;
}

u32 vmSelectorSearch(OCData* pOC, const char* pName){
    int length = strlen(pName);

    if (pOC->selectors != NULL) {
        int i = 0;

        while(pOC->selectors[i].name != NULL){
            if (length == pOC->selectors[i].nameLength && strcmp(pName, pOC->selectors[i].name) == 0) {
                return i;
            }
            i++;
        }
    }

    return -1;
}

//Searches for a function in a specific package/file. If successful, the package index and function
//name are returned (lower 16 bits: function pool index, upper: package index). If not, -1 is returned.
u32 vmFuncFarSearch(const char* pPackageName, const char* pFuncName){
    FunctionPoolEntry* entries;
    int i;
    int j;
    for(i = 0; i < MAX_PACKAGES; i++){
        const char* name = vmState.packages[i].name;
        SBHeader* header = vmState.packages[i].scriptDataPtr;
        //Check if the package name matches
        if(header != NULL && name != NULL && strcmp(name, pPackageName) == 0){
            SBSectionHeader* funcPool = sbSection(header, header->functionPoolOfs);
            entries = getSectionEntriesPtr(funcPool);

            //Check all functions in the package's function pool for a match
            for(j = 0; j < (int)sbGet32(funcPool->entries); j++){
                const char* funcName = vmIdPoolGet(header, sbGet16(entries->nameId));

                if(strcmp(funcName, pFuncName) == 0){
                    return (i << 16) | j;
                }

                entries++;
            }

            return -1;
        }
    }

    return -1;
}

VMThread* vmThreadCreate(SBHeader* pData, u32 funcIndex){
    //Search for an empty slot
    for(int i = 0; i < MAX_THREADS; i++){
        if(vmState.threads[i].scriptData == NULL){

            VMThread* thread = &vmState.threads[i];

            //Add the pointer to this thread in the first empty slot in the pointer list
            for(int j = 0; j < MAX_THREADS; j++) {
                if (vmState.threadList[j] == NULL) {
                    vmState.threadList[j] = thread;
                    break;
                }
            }

            //Initialize registers
            FunctionPoolEntry* funcs = getSectionEntriesPtr(sbSection(pData, pData->functionPoolOfs));
            thread->reg.pc = sbGet32(funcs[funcIndex].pc);
            thread->reg.sp = 0;
            thread->reg.fp = 0;
            thread->reg.exception = VM_EXCEPTION_NONE;
            thread->reg.exceptionPc = 0;
        
            int packageIdx = vmPackageSearchIdx(pData);

            thread->startPackage = packageIdx;
            thread->startFunc = funcIndex;
            thread->package = packageIdx;
            thread->scriptData = pData;
            thread->codeData = getSectionEntriesPtr(sbSection(pData, pData->codeOfs));
            thread->staticVarsEntries = vmStaticsGet(pData);
            thread->stack = vmState.threadStacks[i];
            thread->stackSize = MAX_STACK_ENTRIES;
            thread->id = vmState.nextThreadId++;
            thread->flags = 0;
            thread->waitMode = FALSE;
            thread->wkIdx = 0;
        
            memset(thread->work, 0, sizeof(thread->work));
            thread->wantsSplit = FALSE;
            thread->endFp = 0;
        
            return thread;
        }
    }

    //No empty slot was found
    return NULL;
}

/* PC version: for a selector that returns true, asked for by a loop in the form `if (x.selector()) function(...)`.
This thread calls the function and ends when it returns, while a copy of the thread goes on with the loop as if the
answer had been false. So the loop does not stand still for as long as the function takes. Without a free thread, or
where the script has another form, everything stays as it is (vmThreadIsSplit). */
void vmThreadSplit(VMThread* pThread){
    pThread->wantsSplit = TRUE;
}

BOOL vmThreadIsSplit(VMThread* pThread){
    return pThread->endFp != 0;
}

//Whether the next instruction skips a single call, and nothing else that has an effect, when the value on the stack
//is false.
static BOOL isBeforeCall(VMThread* pThread){
    int pc = pThread->reg.pc;
    if(pThread->codeData[pc] != VMC_OP_JPF) return FALSE;

    int end = pc + (s16)vmDataGet(pThread, pc + 1, vmcOpcodes[VMC_OP_JPF].paramSize);
    pc += vmcOpcodes[VMC_OP_JPF].paramSize + 1;
    while(pc < end){
        u8 code = pThread->codeData[pc];
        if(code >= VMC_MAX || code == VMC_OP_SWITCH || code == VMC_OP_JMP) return FALSE;
        pc += vmcOpcodes[code].paramSize + 1;
        if(code == VMC_OP_CALL || code == VMC_OP_CALL_W) return pc == end;
    }
    return FALSE;
}

static void splitThread(VMThread* pThread){
    pThread->wantsSplit = FALSE;
    if(pThread->endFp != 0 || pThread->reg.fp == 0 || pThread->reg.exception != VM_EXCEPTION_NONE ||
       pThread->stack[pThread->reg.sp - 1].type != VM_TYPE_TRUE || !isBeforeCall(pThread)){
        return;
    }

    VMThread* loop = vmThreadCreate(vmState.packages[pThread->startPackage].scriptDataPtr, pThread->startFunc);
    if(loop == NULL) return;

    VMArg* stack = loop->stack;
    u32 id = loop->id;
    memcpy(stack, pThread->stack, pThread->reg.sp * sizeof(VMArg));
    *loop = *pThread;
    loop->stack = stack;
    //Scripts and the like know the loop by its id
    loop->id = pThread->id;
    pThread->id = id;
    if(vmExecSplit != NULL) vmExecSplit(loop->id, id);
    loop->flags = 0;
    stack[loop->reg.sp - 1].type = VM_TYPE_FALSE;

    pThread->endFp = pThread->reg.fp;
}

void incrementPc(VMThread* pThread, u8 code){
    //Increment PC by the number of bytes for the parameter plus 1 for the opcode byte
    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
}


//Opcode functions

int vmc_nop(VMThread* pThread, u8 code){
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_const(VMThread* pThread, u8 code){
    VMArg* arg = vmStackNextGet(pThread);
    arg->type = VM_TYPE_INT;
    int index = code - VMC_OP_CONST_0;
    arg->value.intVal = index;
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_const_i(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    u32 result = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    VMArg* arg = vmStackNextGet(pThread);
    arg->type = VM_TYPE_INT;
    arg->value.intVal = (int)result;

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_pool_int(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int no = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    int val = vmIntPoolGet((SBHeader*)pThread->scriptData, no);

    VMArg* arg = vmStackNextGet(pThread);
    arg->type = VM_TYPE_INT;
    arg->value.intVal = val;

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_pool_fixed(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int no = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    int val = vmFixedPoolGet((SBHeader*)pThread->scriptData, no);

    VMArg* arg = vmStackNextGet(pThread);
    arg->type = VM_TYPE_FIXED;
    arg->value.intVal = val;

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_pool_string(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int no = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    void* val = vmStringPoolGet(pThread->scriptData, no);
    VMArg* arg = vmStackNextGet(pThread);

    arg->type = VM_TYPE_STRING;
    arg->aux = strlen((const char*)val);
    arg->value.pointerVal = val;

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_ld(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    //Push a copy of the local variable onto the stack
    copyArg(vmStackNextGet(pThread), &pThread->stack[pThread->reg.fp + val]);

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_st(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    //Pop the top of the stack into the local variable
    copyArg(&pThread->stack[pThread->reg.fp + val], vmStackPrevGet(pThread));

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_arg(VMThread* pThread, u8 code){
    //Push a copy of the argument onto the stack. The arguments lie below the frame, the first one
    //under the argument count and the two entries of the caller's frame.
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    vmPush(pThread, &pThread->stack[pThread->reg.fp - (val + 4)]);

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_st_arg(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    //Pop the top of the stack into the argument slot
    copyArg(&pThread->stack[pThread->reg.fp - (val + 4)], vmStackPrevGet(pThread));

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_st_arg_omit(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    int offset = -(val + 4);
    u8 type = pThread->stack[pThread->reg.fp + offset].type;
    VMArg* arg = vmStackPrevGet(pThread);

    //Only an omitted argument takes the default value
    if(type == VM_TYPE_NIL){
        copyArg(&pThread->stack[pThread->reg.fp + offset], arg);
    }

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_const(VMThread* pThread, u8 code){
    int offset = code - VMC_OP_LD_0;
    vmPush(pThread, &pThread->stack[pThread->reg.fp + offset]);
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_st_const(VMThread* pThread, u8 code){
    int offset = code - VMC_OP_ST_0;
    copyArg(&pThread->stack[pThread->reg.fp + offset], vmStackPrevGet(pThread));

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_arg_const(VMThread* pThread, u8 code){
    int offset = code - VMC_OP_LD_ARG_0 + 4;
    offset = -offset;
    vmPush(pThread, &pThread->stack[pThread->reg.fp + offset]);

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_st_arg_const(VMThread* pThread, u8 code){
    int offset = code - VMC_OP_ST_ARG_0 + 4;
    offset = -offset;
    copyArg(&pThread->stack[pThread->reg.fp + offset], vmStackPrevGet(pThread));

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

// Opcode handlers.

int vmc_ld_static(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    //Push a copy of the static var onto the stack
    copyArg(vmStackNextGet(pThread), &pThread->staticVarsEntries[val]);

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_st_static(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    //Pop the top of the stack into the static var
    copyArg(&pThread->staticVarsEntries[val], vmStackPrevGet(pThread));

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

static BOOL getArray(VMThread* pThread, VMArg* pArg, int index, void** pArray){
    if(pArg->type != VM_TYPE_ARRAY){
        saveArg(pThread, pArg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_INVALID_ARRAY);
        return FALSE;
    }

    if(index < 0 || index >= pArg->aux){
        saveArg(pThread, pArg, 0);
        pThread->exceptionArgs[1].type = VM_TYPE_INT;
        pThread->exceptionArgs[1].value.intVal = index;
        vmExceptionThrow(pThread, VM_EXCEPTION_INDEX_OOB);
        return FALSE;
    }

    u32 ref = pArg->value.uintVal;

    if(ref & VM_ARRAY_ON_STACK){
        ref &= ~VM_ARRAY_ON_STACK;
        *pArray = &pThread->stack[ref + index];
    }else{
        *pArray = &pThread->staticVarsEntries[ref + index];
    }

    return TRUE;
}

int vmc_ld_ar(VMThread* pThread, u8 code){
    VMArg* indexArg = vmStackPrevGet(pThread);
    VMArg* arrayArg = vmStackPrevGet(pThread);
    VMArg* arg;

    if(!getArray(pThread,arrayArg, indexArg->value.uintVal, (void**)&arg)){
        return VMC_RESULT_CONTINUE;
    }

    vmPush(pThread, arg);
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

static BOOL setArray(VMThread* pThread, VMArg* pArg, int index, VMArg* value){
    if(pArg->type != VM_TYPE_ARRAY){
        saveArg(pThread, pArg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_INVALID_ARRAY);
        return FALSE;
    }

    if(index < 0 || index >= pArg->aux){
        saveArg(pThread, pArg, 0);
        pThread->exceptionArgs[1].type = VM_TYPE_INT;
        pThread->exceptionArgs[1].value.intVal = index;
        vmExceptionThrow(pThread, VM_EXCEPTION_INDEX_OOB);
        return FALSE;
    }

    u32 ref = pArg->value.uintVal;

    if(ref & VM_ARRAY_ON_STACK){
        ref &= ~VM_ARRAY_ON_STACK;

        VMArg* arg = &pThread->stack[ref + index];
        if(arg->type == VM_TYPE_ARRAY){
            saveArg(pThread, pArg, 0);
            pThread->exceptionArgs[1].type = VM_TYPE_INT;
            pThread->exceptionArgs[1].value.intVal = index;
            vmExceptionThrow(pThread, VM_EXCEPTION_INDEX_OOB);
            return FALSE;
        }

        copyArg(arg, value);

    }else{
        VMArg* arg = &pThread->staticVarsEntries[ref + index];
        if(arg->type == VM_TYPE_ARRAY){
            saveArg(pThread, pArg, 0);
            pThread->exceptionArgs[1].type = VM_TYPE_INT;
            pThread->exceptionArgs[1].value.intVal = index;
            vmExceptionThrow(pThread, VM_EXCEPTION_INDEX_OOB);
            return FALSE;
        }

        copyArg(arg, value);
    }

    return TRUE;
}

int vmc_st_ar(VMThread* pThread, u8 code){
    VMArg* indexArg = vmStackPrevGet(pThread);
    VMArg* arrayArg = vmStackPrevGet(pThread);
    VMArg* value = vmStackPrevGet(pThread);
    
    if (!setArray(pThread, arrayArg, indexArg->value.uintVal, value)) {
        return VMC_RESULT_CONTINUE;
    }

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_nil(VMThread* pThread, u8 code){
    int sp = pThread->reg.sp++;
    pThread->stack[sp].type = VM_TYPE_NIL;
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_true(VMThread* pThread, u8 code){
    int sp = pThread->reg.sp++;
    pThread->stack[sp].type = VM_TYPE_TRUE;
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_false(VMThread* pThread, u8 code){
    int sp = pThread->reg.sp++;
    pThread->stack[sp].type = VM_TYPE_FALSE;
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_func(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int func = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    VMArg* arg = vmStackNextGet(pThread);
    arg->type = VM_TYPE_FUNCTION;
    s16 package = pThread->package;
    arg->aux = package;
    arg->value.intVal = func;

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_plugin(VMThread* pThread, u8 code){
    SBHeader* header = (SBHeader*)pThread->scriptData;
    SBSectionHeader* pluginImports = sbSection(header, header->pluginImportsOfs);
    PluginImportEntry* entryBase = (PluginImportEntry*)poolEntryOfsGet(pluginImports, 0);
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    VMArg* arg = vmStackNextGet(pThread);
    arg->type = VM_TYPE_PLUGIN;
    arg->aux = sbGet16(entryBase[val].plugin);
    arg->value.intVal = sbGet16(entryBase[val].func);

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_ld_func_far(VMThread* pThread, u8 code){
    FunctionImportEntry* entries = getSectionEntriesPtr(sbSection(pThread->scriptData, pThread->scriptData->functionImportsOfs));
    int pc = pThread->reg.pc;
    int val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    VMArg* arg = vmStackNextGet(pThread);
    arg->type = VM_TYPE_FUNCTION;
    arg->aux = sbGet16(entries[val].package);
    arg->value.intVal = sbGet16(entries[val].func);

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_minus(VMThread* pThread, u8 code){
    VMArg* arg = &pThread->stack[pThread->reg.sp + -1];
    int argType = arg->type;

    //Why not merge the two cases?
    switch(argType){
        case VM_TYPE_INT:
            arg->value.intVal = -arg->value.intVal;
            break;
        case VM_TYPE_FIXED:
            arg->value.intVal = -arg->value.intVal;
            break;
        default:
            saveArg(pThread, arg, 0);
            vmExceptionThrow(pThread, VM_EXCEPTION_MATH_INVALID_ARG);
            return VMC_RESULT_CONTINUE;
    }

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_not(VMThread* pThread, u8 code){
    VMArg* arg = &pThread->stack[pThread->reg.sp - 1];

    if((int)arg->type == VM_TYPE_INT){
        arg->value.intVal = ~arg->value.intVal;
    }else{
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_MATH_INVALID_ARG);
        return VMC_RESULT_CONTINUE;
    }

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_l_not(VMThread* pThread, u8 code){
    VMArg* arg = &pThread->stack[pThread->reg.sp - 1];
    
    switch(arg->type){
        case VM_TYPE_TRUE:
            arg->type = VM_TYPE_FALSE;
            break;
        case VM_TYPE_FALSE:
            arg->type = VM_TYPE_TRUE;
            break;
        default:
            saveArg(pThread, arg, 0);
            vmExceptionThrow(pThread, VM_EXCEPTION_MATH_INVALID_ARG);
            return VMC_RESULT_CONTINUE;
    }

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

BOOL vmc_op_nil(int code, VMArg* pArg1, VMArg* pArg2, VMArg* pResult){
    int type1 = pArg1->type;
    int type2 = pArg2->type;
    BOOL result = FALSE;

    switch(code){
        case VMC_OP_EQ:
            if(type1 == type2) result = TRUE;
            break;
        case VMC_OP_NE:
            if(type1 != type2) result = TRUE;
            break;
        default:
            return FALSE;
    }

    pResult->type = !result + VM_TYPE_TRUE;

    return TRUE;
}

BOOL vmc_op_bool(int code, VMArg* pArg1, VMArg* pArg2, VMArg* pResult){
    int type1 = pArg1->type;
    int type2 = pArg2->type;
    BOOL result = FALSE;

    switch(code){
        case VMC_OP_EQ:
            if(type1 == type2) result = TRUE;
            break;
        case VMC_OP_NE:
            if(type1 != type2) result = TRUE;
            break;
        case VMC_OP_L_OR:
            if(type1 == VM_TYPE_TRUE || type2 == VM_TYPE_TRUE) result = TRUE;
            break;
        case VMC_OP_L_AND:
            if(type1 == VM_TYPE_TRUE && type2 == VM_TYPE_TRUE) result = TRUE;
            break;
        default:
            return FALSE;
    }

    if(!result) pResult->type = VM_TYPE_FALSE;
    else pResult->type = VM_TYPE_TRUE;

    return TRUE;
}

BOOL vmc_op_int(int code, VMArg* pArg1, VMArg* pArg2, VMArg* pResult){
    int arg1 = pArg1->value.intVal;
    int arg2 = pArg2->value.intVal;

    if(code < VMC_OP_EQ){
        //Arithmetic operations
        int result;
        
        switch((int)code){
            case VMC_OP_ADD:
                result = arg1 + arg2;
                break;
            case VMC_OP_SUB:
                result = arg1 - arg2;
                break;
            case VMC_OP_MUL:
                result = arg1*arg2;
                break;
            case VMC_OP_DIV:
                //Check for division by zero
                if(arg2 == 0) return FALSE;
                result = arg1/arg2;
                break;
            case VMC_OP_MOD:
                if(arg2 == 0) return FALSE;
                result = arg1 % arg2;
                break;
            case VMC_OP_OR:
                result = arg1 | arg2;
                break;
            case VMC_OP_AND:
                result = arg1 & arg2;
                break;
            case VMC_OP_R_SHIFT:
                result = arg1 >> arg2;
                break;
            case VMC_OP_L_SHIFT:
                result = arg1 << arg2;
                break;
            default:
                return FALSE;
        }

        pResult->type = VM_TYPE_INT;
        pResult->value.intVal = result;
    }else{
        //Logic operations
        BOOL result = FALSE;

        switch((int)code){
            case VMC_OP_EQ:
                if(arg1 == arg2) result = TRUE;
                break;
            case VMC_OP_NE:
                if(arg1 != arg2) result = TRUE;
                break;
            case VMC_OP_GT:
                if(arg1 > arg2) result = TRUE;
                break;
            case VMC_OP_LT:
                if(arg1 < arg2) result = TRUE;
                break;
            case VMC_OP_GE:
                if(arg1 >= arg2) result = TRUE;
                break;
            case VMC_OP_LE:
                if(arg1 <= arg2) result = TRUE;
                break;
            default:
                return FALSE;
        }

        if(!result) pResult->type = VM_TYPE_FALSE;
        else pResult->type = VM_TYPE_TRUE;
    }

    return TRUE;
}

BOOL vmc_op_fixed(int code, VMArg* pArg1, VMArg* pArg2, VMArg* pResult){
    int arg1 = pArg1->value.intVal;
    int arg2 = pArg2->value.intVal;

    if(code < VMC_OP_EQ){
        //Arithmetic operations
        int result;
        
        switch((int)code){
            case VMC_OP_ADD:
                result = arg1 + arg2;
                break;
            case VMC_OP_SUB:
                result = arg1 - arg2;
                break;
            case VMC_OP_MUL:
                result = arg1*arg2;
                result = FIXED_TO_INT(result);
                break;
            case VMC_OP_DIV:
                //Check for division by zero
                if(arg2 == 0) return FALSE;
                result = INT_TO_FIXED(arg1)/arg2;
                break;
            default:
                return FALSE;
        }

        pResult->type = VM_TYPE_FIXED;
        pResult->value.intVal = result;
    }else{
        //Logic operations
        BOOL result = FALSE;

        switch((int)code){
            case VMC_OP_EQ:
                if(arg1 == arg2) result = TRUE;
                break;
            case VMC_OP_NE:
                if(arg1 != arg2) result = TRUE;
                //BUG: Someone forgot to add break here! (thankfully still works anyway since arg1 > arg2 can't be true if arg1 == arg2)
            #if defined(BUGFIX)
                break;
            #endif
            case VMC_OP_GT:
                if(arg1 > arg2) result = TRUE;
                break;
            case VMC_OP_LT:
                if(arg1 < arg2) result = TRUE;
                break;
            case VMC_OP_GE:
                if(arg1 >= arg2) result = TRUE;
                break;
            case VMC_OP_LE:
                if(arg1 <= arg2) result = TRUE;
                break;
            default:
                return FALSE;
        }

        if(!result) pResult->type = VM_TYPE_FALSE;
        else pResult->type = VM_TYPE_TRUE;
    }

    return TRUE;
}

BOOL vmc_op_string(int code, VMArg* pArg1, VMArg* pArg2, VMArg* pResult){
    const char* arg1 = pArg1->value.pointerVal;
    const char* arg2 = pArg2->value.pointerVal;
    BOOL result = FALSE;

    switch(code){
        case VMC_OP_EQ:
            if(strcmp(arg1, arg2) == 0) result = TRUE;
            break;
        case VMC_OP_NE:
            if(strcmp(arg1, arg2) != 0) result = TRUE;
            break;
        default:
            return FALSE;
    }

    pResult->type = !result + VM_TYPE_TRUE;

    return TRUE;
}

int vmc_calc(VMThread* pThread, u8 code){
    VMArg* arg1 = vmStackPrevGet(pThread);
    VMArg* arg2 = vmStackPrevGet(pThread);
    int arg1Type = arg1->type;
    int arg2Type = arg2->type;

    VMArg result;
    BOOL success = FALSE;

    //Determine what operation to do based on the argument types
    switch(arg1Type){
        case VM_TYPE_TRUE:
        case VM_TYPE_FALSE:
            if(arg2Type == VM_TYPE_TRUE || arg2Type == VM_TYPE_FALSE){
              success = vmc_op_bool(code,arg1,arg2,&result);
            }
            break;
        case VM_TYPE_INT:
            if(arg2Type == VM_TYPE_INT){
                success = vmc_op_int(code,arg1,arg2,&result);
            }else if(arg2Type == VM_TYPE_FIXED){
                int newVal = INT_TO_FIXED(arg1->value.intVal);
                arg1->type = VM_TYPE_FIXED;
                arg1->value.intVal = newVal;
                success = vmc_op_fixed(code,arg1,arg2,&result);
            }else if(arg2Type == VM_TYPE_NIL){
                success = vmc_op_nil(code, arg1, arg2, &result);
            }
            break;
        case VM_TYPE_FIXED:
          if (arg2Type == VM_TYPE_FIXED) {
            success = vmc_op_fixed(code,arg1,arg2,&result);
          }else if(arg2Type == VM_TYPE_INT){
            int newVal = INT_TO_FIXED(arg2->value.intVal);
            arg2->type = VM_TYPE_FIXED;
            arg2->value.intVal = newVal;
            success = vmc_op_fixed(code,arg1, arg2,&result);
          }else if(arg2Type == VM_TYPE_NIL){
            success = vmc_op_nil(code, arg1, arg2, &result);
          }
          break;
        case VM_TYPE_STRING:
          if(arg2Type == VM_TYPE_STRING){
            success = vmc_op_string(code, arg1, arg2, &result);
          }else if(arg2Type == VM_TYPE_NIL){
            success = vmc_op_nil(code, arg1, arg2, &result);
          }
        break;
        default:
            if(arg1Type == VM_TYPE_NIL || arg2Type == VM_TYPE_NIL){
                success = vmc_op_nil(code, arg1, arg2, &result);
            }
            break;
    }

    //If an error happened, throw an exception
    if (success == FALSE) {
        if((code == VMC_OP_DIV || code == VMC_OP_MOD)
        && ((arg2Type == VM_TYPE_INT && arg2->value.intVal == 0) || (arg2Type == VM_TYPE_FIXED && arg2->value.intVal == 0))){
            //Division by zero
            vmExceptionThrow(pThread, VM_EXCEPTION_DIV_BY_ZERO);
        }else{
            //Invalid argument
            saveArg(pThread, arg1, 0);
            saveArg(pThread, arg2, 1);
            vmExceptionThrow(pThread, VM_EXCEPTION_CALC_INVALID_ARG);
        }

        return FALSE;
    }

    vmPush(pThread, &result);
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_jmp(VMThread* pThread, u8 code){

    int pc = pThread->reg.pc;
    int newPc = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    
    //Sign extend to 32 bits if negative
    if ((newPc & 0x8000) != 0) {
      newPc |= 0xFFFF0000;
    }

    pThread->reg.pc += newPc;
    return VMC_RESULT_CONTINUE;
}

int vmc_jpf(VMThread* pThread, u8 code){
    VMArg* arg = vmStackPrevGet(pThread);

    if(arg->type == VM_TYPE_FALSE){
        int pc = pThread->reg.pc;
        int newPC = vmDataGet(pThread, pc + 1,(int)vmcOpcodes[code].paramSize);

        //Sign extend to 32 bits
        //TODO: probably a macro/inline
        if((newPC & 0x8000) != 0){
            newPC |= 0xFFFF0000;
        }
        pThread->reg.pc += newPC;
    }else if (arg->type == VM_TYPE_TRUE){
        incrementPc(pThread, code);
    }else{
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_JPF_INVALID_ARG);
        return VMC_RESULT_CONTINUE;
    }

    return VMC_RESULT_CONTINUE;
}

int vmc_call(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    u32 val = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    //Tail call: retail ends with b vmc_call_entry
    return vmc_call_entry(pThread, val, pThread->package, pThread->reg.pc + vmcOpcodes[code].paramSize + 1);
}

int vmc_call_entry(VMThread* pThread, u32 funcIndex, s16 retPackage, u32 retPc){
    FunctionPoolEntry* func = &((FunctionPoolEntry*)getSectionEntriesPtr(sbSection(pThread->scriptData, pThread->scriptData->functionPoolOfs)))[funcIndex];
    int i;
    //Bits 0-7: passed arguments, bits 8-15: expected return values
    u32 argCnt = (pThread->stack + pThread->reg.sp)[-1].value.uintVal;

    if((int)((argCnt >> 8) & 0xFF) > sbGet16(func->retCount)){
        vmExceptionThrow(pThread, VM_EXCEPTION_RETVAL_COUNT);
        return VMC_RESULT_CONTINUE;
    }

    int passed = argCnt & 0xFF;
    int argCount = sbGet16(func->argCount);
    int omitted = argCount - passed;

    if(omitted > 0){

        //Move the passed arguments up and fill the omitted ones with nil
        for(i = 0; i < argCount + 1; i++){
            if(i < passed + 1){
                copyArg(&pThread->stack[omitted + (pThread->reg.sp - 1 - i)], &pThread->stack[pThread->reg.sp - 1 - i]);
            }else{
                pThread->stack[omitted + (pThread->reg.sp - 1 - i)].type = VM_TYPE_NIL;
            }
        }

        pThread->reg.sp += omitted;
        vmArgCntSet(pThread, (argCnt & 0xFF00) | (argCount & 0xFF));
    }

    //Push the caller's frame
    VMArg* frame = vmStackNextGet(pThread);
    frame->type = VM_TYPE_SYS;
    frame->aux = 0;
    frame->value.intVal = pThread->reg.fp;

    VMArg* ret = vmStackNextGet(pThread);
    ret->type = VM_TYPE_SYS;
    ret->aux = retPackage;
    ret->value.uintVal = retPc;

    pThread->reg.fp = pThread->reg.sp;
    pThread->reg.pc = sbGet32(func->pc);

    u16 localPool = sbGet16(func->localPool);

    if(localPool != 0xFFFF){
        const LocalPoolEntry* locals = vmLocalPoolGet(pThread->scriptData, localPool);
        const SBValue* values = getLocalValues(locals);
        int count = sbGet32(locals->count);
        pThread->reg.sp += count;

        for(int i = 0; i < count; i++){
            VMArg* local = &pThread->stack[pThread->reg.fp + i];
            vmDecodeValue(pThread->scriptData, local, &values[i]);

            //Array locals are relative to the frame
            if(local->type == VM_TYPE_ARRAY){
                local->value.uintVal += pThread->reg.fp + VM_ARRAY_ON_STACK;
            }
        }
    }

    return VMC_RESULT_CONTINUE;
}

int vmc_call_far_entry(VMThread* pThread, u16 package, u16 funcIndex, int retPc){
    s16 retPackage = pThread->package;
    pThread->package = package;
    pThread->scriptData = vmState.packages[package].scriptDataPtr;
    pThread->codeData = getSectionEntriesPtr(sbSection(pThread->scriptData, pThread->scriptData->codeOfs));
    pThread->staticVarsEntries = vmStaticsGet(pThread->scriptData);
    return vmc_call_entry(pThread, funcIndex, retPackage, retPc);
}

int vmc_plugin_sub(VMThread* pThread, u8 code, int argCnt, int result){
    if(pThread->reg.exception != 0){
        return VMC_RESULT_CONTINUE;
    }

    if(pThread->waitMode == FALSE){
        if(result > 1 || ((argCnt >> 8) & 0xFF) > result){
            vmExceptionThrow(pThread, VM_EXCEPTION_RETVAL_COUNT);
            return VMC_RESULT_CONTINUE;
        }

        int topIdx = pThread->reg.sp - 1;
        pThread->reg.sp -= result + (argCnt & 0xFF) + 1;

        if(((argCnt >> 8) & 0xFF) != 0){
            vmPush(pThread, &pThread->stack[topIdx]);
        }

        pThread->reg.pc += vmcOpcodes[code].paramSize + 1;

        return VMC_RESULT_CONTINUE;

    }

    return VMC_RESULT_WAIT;
}

int vmc_plugin_entry(VMThread* pThread, u8 code, u16 pluginIdx, int funcIdx){
    //Bits 0-7: passed arguments, bits 8-15: expected return values
    int argCnt = (pThread->stack + pThread->reg.sp)[-1].value.intVal;

    pThread->waitMode = FALSE;
    int result = vmState.plugins[pluginIdx].funcs[funcIdx].func(pThread);
    return vmc_plugin_sub(pThread, code, argCnt, result);
}

int vmc_call_ind(VMThread* pThread, u8 code){
    //Pop the callee off the stack
    VMArg* arg = vmStackPrevGet(pThread);

    switch((int)arg->type){
    case VM_TYPE_FUNCTION: {
        s16 retPackage = pThread->package;
        u16 package = arg->aux;

        if(retPackage != package){
            //Far call: switch the thread over to the target package first
            int func = arg->value.intVal;
            int retPc = pThread->reg.pc + 1;
            pThread->package = package;
            pThread->scriptData = vmState.packages[package].scriptDataPtr;
            pThread->codeData = getSectionEntriesPtr(sbSection(pThread->scriptData, pThread->scriptData->codeOfs));
            pThread->staticVarsEntries = vmStaticsGet(pThread->scriptData);
            return vmc_call_entry(pThread, func, retPackage, retPc);
        }
        return vmc_call_entry(pThread, arg->value.intVal, retPackage, pThread->reg.pc + 1);
    }

    case VM_TYPE_PLUGIN: {
        return vmc_plugin_entry(pThread, code, arg->aux, arg->value.intVal);
    }

    default:
    saveArg(pThread, arg, 0);
    vmExceptionThrow(pThread, VM_EXCEPTION_CALLIND_INVALID_ARG);
    return VMC_RESULT_CONTINUE;
    }
}

int vmc_ret(VMThread* pThread, u8 code){
    int fp = pThread->reg.fp;
    VMArg* infoArg = &pThread->stack[fp - 3];
    u32 argWord = infoArg->value.uintVal;
    int topIdx = pThread->reg.sp - 1;
    pThread->reg.sp = fp - ((argWord & 0xFF) + 3);

    VMArg* returnArg = &pThread->stack[fp - 1];
    VMArg* framePtrArg = &pThread->stack[fp - 2];
    pThread->reg.pc = returnArg->value.intVal;
    int retPackage = returnArg->aux;
    pThread->reg.fp = framePtrArg->value.intVal;

    if(((argWord >> 8) & 0xFF) != 0){
        vmPush(pThread, &pThread->stack[topIdx]);
    }

    if(retPackage != pThread->package){
        pThread->package = retPackage;
        pThread->scriptData = vmState.packages[retPackage].scriptDataPtr;
        pThread->codeData = getSectionEntriesPtr(sbSection(pThread->scriptData, pThread->scriptData->codeOfs));
        pThread->staticVarsEntries = vmStaticsGet(pThread->scriptData);
    }

    if(pThread->endFp != 0 && pThread->reg.fp == pThread->endFp) return VMC_RESULT_EXIT; //PC version

    return VMC_RESULT_CONTINUE;
}

int vmc_next(VMThread* pThread, u8 code){
    incrementPc(pThread, code);
    return VMC_RESULT_NEXT;
}

int vmc_plugin(VMThread* pThread, u8 code){
    PluginImportEntry* entries = getSectionEntriesPtr(sbSection(pThread->scriptData, pThread->scriptData->pluginImportsOfs));
    int pc = pThread->reg.pc;
    int no = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    return vmc_plugin_entry(pThread, code, sbGet16(entries[no].plugin), sbGet16(entries[no].func));
}

int vmc_call_far(VMThread* pThread, u8 code){
    SBSectionHeader* funcImports = sbSection(pThread->scriptData, pThread->scriptData->functionImportsOfs);
    int pc = pThread->reg.pc;
    FunctionImportEntry* funcImport = getSectionEntriesPtr(funcImports);
    int importIdx = vmDataGet(pThread,pc + 1,vmcOpcodes[code].paramSize);
    int address = pThread->reg.pc + vmcOpcodes[code].paramSize + 1;
    return vmc_call_far_entry(pThread, sbGet16(funcImport[importIdx].package), sbGet16(funcImport[importIdx].func), address);
}

int vmc_get_oc(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    u32 no = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    OCImportEntry* entries = getSectionEntriesPtr(sbSection(pThread->scriptData, pThread->scriptData->ocImportsOfs));
    u32 argCnt = (pThread->stack + pThread->reg.sp)[-1].value.uintVal;
    pThread->waitMode = FALSE;
    u16 oc = sbGet16(entries[no].oc);
    int ret = vmState.ocs[oc].data->ctor(pThread, NULL, oc);
    return vmc_plugin_sub(pThread, code, argCnt, ret);
}

int vmc_getter(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int no = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    VMArg* arg = vmStackPrevGet(pThread);

    if (arg->type != VM_TYPE_OC) {
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_INVALID_OC);
        return VMC_RESULT_CONTINUE;
    }

    OCData* ocData = vmState.ocs[arg->aux].data;
    const char* name = vmIdPoolGet(pThread->scriptData, no);

    int propertyIndex = vmPropertySearch(ocData, name);

    if (propertyIndex < 0) {
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_INVALID_PROPERTY);
        return VMC_RESULT_CONTINUE;
    }

    OCGetSetFunc func = ocData->properties[propertyIndex].getFunc;
    if(func != NULL){
        func(pThread, (uintptr_t)arg->value.pointerVal, ocData);
    }else{
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread,VM_EXCEPTION_INVALID_GETSET_FUNC);
        return VMC_RESULT_CONTINUE;
    }

    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

int vmc_setter(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int no = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);

    VMArg* arg = vmStackPrevGet(pThread);

    if (arg->type != VM_TYPE_OC) {
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_INVALID_OC);
        return VMC_RESULT_CONTINUE;
    }

    OCData* ocData = vmState.ocs[arg->aux].data;
    const char* name = vmIdPoolGet(pThread->scriptData, no);

    int propertyIndex = vmPropertySearch(ocData, name);

    if (propertyIndex < 0) {
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_INVALID_PROPERTY);
        return VMC_RESULT_CONTINUE;
    }

    OCGetSetFunc func = ocData->properties[propertyIndex].setFunc;

    if(func != NULL){
        func(pThread, (uintptr_t)arg->value.pointerVal, ocData);
    }else{
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread,VM_EXCEPTION_INVALID_GETSET_FUNC);
        return VMC_RESULT_CONTINUE;
    }

    pThread->reg.sp--;
    pThread->reg.pc += vmcOpcodes[code].paramSize + 1;
    return VMC_RESULT_CONTINUE;
}

//SEND dispatches through a 3-arg selector entry (thread, stack arg, target OC)
typedef int (*OCSelectorSendFunc)(VMThread* pThread, uintptr_t val, OCData* ocData);

int vmc_send(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    int no = vmDataGet(pThread, pc + 1, vmcOpcodes[code].paramSize);
    VMArg* arg = vmStackPrevGet(pThread);

    if (arg->type != VM_TYPE_OC) {
      saveArg(pThread, arg, 0);
      vmExceptionThrow(pThread,VM_EXCEPTION_INVALID_OC);
      return VMC_RESULT_CONTINUE;
    }

    u32 argCnt = arg[-1].value.uintVal;
    int selector;
    OCData* ocData = vmState.ocs[arg->aux].data;
    OCSelectorSendFunc func;
    const char* name = vmIdPoolGet(pThread->scriptData, no);
    selector = vmSelectorSearch(ocData, name);

    if(selector < 0){
        //Fall back to the builtin OC's selectors
        OCData* builtin = vmState.builtinOC;
        if(builtin != NULL){
            name = vmIdPoolGet(pThread->scriptData, no);
            selector = vmSelectorSearch(builtin, name);
            if(selector >= 0) func = (OCSelectorSendFunc)builtin->selectors[selector].func;
        }

        if(selector < 0){
            saveArg(pThread, arg, 0);
            vmExceptionThrow(pThread, VM_EXCEPTION_SEND_ERROR);
            return VMC_RESULT_CONTINUE;
        }
    }else{
        func = (OCSelectorSendFunc)ocData->selectors[selector].func;
    }

    pThread->waitMode = FALSE;
    int ret = func(pThread, (uintptr_t)arg->value.pointerVal, ocData);
    int result = vmc_plugin_sub(pThread, code, argCnt, ret);

    if(result == VMC_RESULT_WAIT) pThread->reg.sp++;
    else if(pThread->wantsSplit) splitThread(pThread); //PC version

    return result;
}

int vmc_typeof(VMThread* pThread, u8 code){
    VMArg* arg = &pThread->stack[pThread->reg.sp - 1];
    const char* typeName = vmTypeNames[arg->type];

    arg->type = VM_TYPE_STRING;
    arg->aux = strlen(typeName);
    arg->value.pointerVal = (void*)typeName;
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_sizeof(VMThread* pThread, u8 code){
    VMArg* arg = &pThread->stack[pThread->reg.sp - 1];

    int size;
    if(arg->type != VM_TYPE_ARRAY) size = 1;
    else size = arg->aux;

    arg->type = VM_TYPE_INT;
    arg->value.intVal = size;
    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_switch(VMThread* pThread, u8 code){
    int pc = pThread->reg.pc;
    //The parameter is the number of cases, sorted by value
    int endIndex = vmDataGet(pThread,pc + 1,vmcOpcodes[code].paramSize);
    //Pop the switched value off the stack
    int midCaseNum;
    int i = 0;
    int midIndex;
    int caseNum = vmStackPrevGet(pThread)->value.intVal;
    int paramsOffset = pThread->reg.pc + 6;

    //Do a binary search to quickly find the right case
    while(i < endIndex){
        midIndex = (i + endIndex)/2;
        midCaseNum = vmDataGet(pThread,paramsOffset + (midIndex * 8),4);

        if(caseNum > midCaseNum){
            //Keep right half
            i = midIndex + 1;
        }else if(caseNum < midCaseNum){
            //Keep left half
            endIndex = midIndex;
        }else{
            //The case was found, jump to it
            pThread->reg.pc += vmDataGet(pThread,paramsOffset + (midIndex * 8) + 4,4);
            return VMC_RESULT_CONTINUE;
        }
    }

    //No case was found
    pThread->reg.pc += vmDataGet(pThread,paramsOffset - 4,4);
    return VMC_RESULT_CONTINUE;
}

int vmc_inc(VMThread* pThread, u8 code){
    VMArg* arg = &pThread->stack[pThread->reg.sp - 1];

    if((int)arg->type == VM_TYPE_INT){
        arg->value.intVal++;
    }else{
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_MATH_INVALID_ARG);
        return VMC_RESULT_CONTINUE;
    }

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_dec(VMThread* pThread, u8 code){
    VMArg* arg = &pThread->stack[pThread->reg.sp - 1];

    if((int)arg->type == VM_TYPE_INT){
        arg->value.intVal--;
    }else{
        saveArg(pThread, arg, 0);
        vmExceptionThrow(pThread, VM_EXCEPTION_MATH_INVALID_ARG);
        return VMC_RESULT_CONTINUE;
    }

    incrementPc(pThread, code);
    return VMC_RESULT_CONTINUE;
}

int vmc_exit(VMThread* pThread, u8 code){
    return VMC_RESULT_EXIT;
}

int vmc_bp(VMThread* pThread, u8 code){
    return VMC_RESULT_WAIT;
}

#pragma dont_inline on  // noinline-ok: retail keeps vmHalt/vmArgErr out of line; -ipa off loses 5 fns + extab, -inline noauto loses 30
//Necessary to prevent inlining
/* This function is meant to print various information on the current state of the VM,
then halt. However, all of this is stubbed for release, so this function does nothing. */
void vmHalt(){
    //Get the currently running thread
    VMThread* thread = vmState.activeThread;

    //Print instruction at current address
    vmCodePut(thread, thread->codeData[thread->reg.pc]);
    /* Do something with stack/package/thread info (print/dump to file?). Not even XCX has anything
    for these functions, so there's sadly no way of knowing what they might've done... */
    vmStackDump(thread);
    vmPackageDump();
    vmThreadDump();

    /* BUG: As explained above, whatever code that would've handled halting was removed.
    In XC3D and XCX, it does properly halt: XC3D calls nn::dbg::Panic (possibly through a
    custom panic function that got inlined), while XC3D just has a while(true) loop. Given
    how similar XCX's yvm code is, it's likely they did that here too. */

#if defined(BUGFIX)
    //Loop forever
    while(true){}
#endif
}

//Error function called when an invalid argument is found
void vmArgErr(){
    //Get the currently running thread
    VMThread* thread = vmState.activeThread;
    u8 op = thread->codeData[thread->reg.pc];

    switch(op){
        case VMC_OP_PLUGIN:
        case VMC_OP_PLUGIN_W:
            vmPluginExceptionThrow(thread);
        break;
        default:
            vmOCExceptionThrow(thread);
        break;
    }

    vmExceptionProc(thread);
}
#pragma dont_inline off  // noinline-ok: closes the block above

/* TODO: this is placed here b/c the opcode functions are static and having a bunch
of forward declarations isn't ideal, but having all of this down here also isn't the best. Maybe
there's a better solution? */

//Opcode handler function table
OpcodeFunc vmcOpcodeFuncs[VMC_MAX] = {
    vmc_nop, //NOP
    vmc_const, //CONST_0
    vmc_const, //CONST_1
    vmc_const, //CONST_2
    vmc_const, //CONST_3
    vmc_const, //CONST_4
    vmc_const_i, //CONST_I
    vmc_const_i, //CONST_I_W
    vmc_pool_int, //POOL_INT
    vmc_pool_int, //POOL_INT_W
    vmc_pool_fixed, //POOL_FIXED
    vmc_pool_fixed, //POOL_FIXED_W
    vmc_pool_string, //POOL_STR
    vmc_pool_string, //POOL_STR_W
    vmc_ld, //LD
    vmc_st, //ST
    vmc_ld_arg, //LD_ARG
    vmc_st_arg, //ST_ARG
    vmc_st_arg_omit, //ST_ARG_OMIT
    vmc_ld_const, //LD_0
    vmc_ld_const, //LD_1
    vmc_ld_const, //LD_2
    vmc_ld_const, //LD_3
    vmc_st_const, //ST_0
    vmc_st_const, //ST_1
    vmc_st_const, //ST_2
    vmc_st_const, //ST_3
    vmc_ld_arg_const, //LD_ARG_0
    vmc_ld_arg_const, //LD_ARG_1
    vmc_ld_arg_const, //LD_ARG_2
    vmc_ld_arg_const, //LD_ARG_3
    vmc_st_arg_const, //ST_ARG_0
    vmc_st_arg_const, //ST_ARG_1
    vmc_st_arg_const, //ST_ARG_2
    vmc_st_arg_const, //ST_ARG_3
    vmc_ld_static, //LD_STATIC
    vmc_ld_static, //LD_STATIC_W
    vmc_st_static, //ST_STATIC
    vmc_st_static, //ST_STATIC_W
    vmc_ld_ar, //LD_AR
    vmc_st_ar, //ST_AR
    vmc_ld_nil, //LD_NIL
    vmc_ld_true, //LD_TRUE
    vmc_ld_false, //LD_FALSE
    vmc_ld_func, //LD_FUNC
    vmc_ld_func, //LD_FUNC_W
    vmc_ld_plugin, //LD_PLUGIN
    vmc_ld_plugin, //LD_PLUGIN_W
    vmc_ld_func_far, //LD_FUNC_FAR
    vmc_ld_func_far, //LD_FUNC_FAR_W
    vmc_minus, //MINUS
    vmc_not, //NOT
    vmc_l_not, //L_NOT
    vmc_calc, //ADD
    vmc_calc, //SUB
    vmc_calc, //MUL
    vmc_calc, //DIV
    vmc_calc, //MOD
    vmc_calc, //OR
    vmc_calc, //AND
    vmc_calc, //R_SHIFT
    vmc_calc, //L_SHIFT
    vmc_calc, //EQ
    vmc_calc, //NE
    vmc_calc, //GT
    vmc_calc, //LT
    vmc_calc, //GE
    vmc_calc, //LE
    vmc_calc, //L_OR
    vmc_calc, //L_AND
    vmc_jmp, //JMP
    vmc_jpf, //JPF
    vmc_call, //CALL
    vmc_call, //CALL_W
    vmc_call_ind, //CALL_IND
    vmc_ret, //RET
    vmc_next, //NEXT
    vmc_plugin, //PLUGIN
    vmc_plugin, //PLUGIN_W
    vmc_call_far, //CALL_FAR
    vmc_call_far, //CALL_FAR_W
    vmc_get_oc, //GET_OC
    vmc_get_oc, //GET_OC_W
    vmc_getter, //GETTER
    vmc_getter, //GETTER_W
    vmc_setter, //SETTER
    vmc_setter, //SETTER_W
    vmc_send, //SEND
    vmc_send, //SEND_W
    vmc_typeof, //TYPEOF
    vmc_sizeof, //SIZEOF
    vmc_switch, //SWITCH
    vmc_inc, //INC
    vmc_dec, //DEC
    vmc_exit, //EXIT
    vmc_bp //BP
};
