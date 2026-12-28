#pragma once

#include <types.h>
#include "kyoshin/KyoshinHeap.hpp"
#include "kyoshin/cf/Players.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/util/FixStr.hpp"
#include "monolib/vm/yvm2.h"
#include "monolib/work/CEventFile.hpp"
#include "monolib/work/IWorkEvent.hpp"

class CFileHandle;

namespace cf {

// Forward declarations
class CfScriptManager;

// A script: its file, its thread and its state. Size 0x58.
class CfScript : public IWorkEvent {
    friend class CfScriptManager;
public:
    // name-guess: bits of mFlags.
    enum Flag {
        FLAG_REQUESTED = 0x1,
        FLAG_READ = 0x2, // the file is in memory
        FLAG_MAY_START = 0x4,
        FLAG_RUNNING = 0x8,
        FLAG_READ_FAILED = 0x10,
        FLAG_UPDATED = 0x20
    };

    CfScript() {
        mName[0] = '\0';
        mNameLen = 0;
        mFileHandle = nullptr;
        mFlags = 0;
        mVmContext = nullptr;
        mStep = 0;
    }
    virtual ~CfScript() {
        if (this != nullptr) {
            // Cleanup if needed
        }
    }

    // The file has been read.
    virtual bool OnFileEvent(CEventFile* event);

    char mName[0x40];      // 0x04 - 0x43

    // 0x44: name length
    u32 mNameLen;          // 0x44

    // 0x48: file handle for pending load
    CFileHandle* mFileHandle; // 0x48

    u32 mFlags;            // 0x4C Flag

    // 0x50: VM context/thread
    u8* mVmContext;        // 0x50 VM context/thread buffer

    // 0x54: step, the index into sWaitHandlers. name-guess
    s16 mStep;             // 0x54

    // 0x56: script index (u16)
    u16 mIndex;            // 0x56

    // State function while the slot is loading (mStep 0), and afterwards (1).
    void waitLoad();
    void update();
    bool load(const char* name);
};

typedef void (cf::CfScript::*CfScriptPMF)();

// Manages an array of up to 3 CfScript objects. PC version: one more for each other player.
// The array is embedded at offset 0. Singleton accessed via getInstance().
class CfScriptManager {
public:
    // name-guess
    enum Slot {
        SLOT_MAP,
        SLOT_AREA,
        SLOT_EVENT,
        SLOT_MORE_AREAS, // PC version: for the towns of the other players (town_scripts)
        SLOT_COUNT = SLOT_MORE_AREAS + players::kMaxCount - 1
    };

    CfScriptManager() { init(); }
    static CfScriptManager* getInstance();
    void init();

    CfScript mScripts[SLOT_COUNT]; // 0x00, 0x58, 0xB0
    // PC version: which one has the script of the leader's area, SLOT_AREA or one of SLOT_MORE_AREAS
    int mAreaSlot;

    // Load a script into one of the slots.
    bool loadSlot0(const char* name) {
        return mScripts[0].load(name);
    }
    bool loadSlot1(const char* name) {
        CfScript* script = &mScripts[mAreaSlot];
        return script->load(name);
    }
    bool loadSlot2(const char* name) {
        CfScript* script = &mScripts[2];
        return script->load(name);
    }

    // Set "ready" flag on each slot
    void setFlag0() {
        mScripts[0].mFlags |= CfScript::FLAG_MAY_START;
    }
    void setFlag1() {
        mScripts[mAreaSlot].mFlags |= CfScript::FLAG_MAY_START;
    }
    void setFlag2() {
        mScripts[2].mFlags |= CfScript::FLAG_MAY_START;
    }

    // Sleep VM thread for slot 2 if flag set
    void sleepSlot2() {
        CfScript& script = mScripts[2];
        if (script.mFlags & CfScript::FLAG_UPDATED) {
            if (script.mVmContext != nullptr) {
                vmThreadSleepAll(script.mVmContext);
            }
        }
    }

    // Reset/cleanup functions for each slot
    void clearSlot0() {
        CfScript& script = mScripts[0];

        if (script.mFileHandle != nullptr) {
            CDeviceFile::cancel(script.mFileHandle);
            script.mFileHandle = nullptr;
        }

        if (script.mFlags & CfScript::FLAG_RUNNING) {
            if (script.mVmContext != nullptr) {
                vmUnlink(script.mVmContext);
            }
        }

        script.mStep = 0;
        script.mFlags = 0;
        script.mName[0] = '\0';
        script.mNameLen = 0;
    }
    void clearSlot1() { clearSlot(mAreaSlot); }
    void clearSlot2() {
        CfScript& script = mScripts[2];

        if (script.mFileHandle != nullptr) {
            CDeviceFile::cancel(script.mFileHandle);
            script.mFileHandle = nullptr;
        }

        if (script.mFlags & CfScript::FLAG_RUNNING) {
            if (script.mVmContext != nullptr) {
                vmUnlink(script.mVmContext);
            }
        }

        script.mStep = 0;
        script.mFlags = 0;
        script.mName[0] = '\0';
        script.mNameLen = 0;
    }

    // Main update and exec
    void updateScript();
    void resetScripts();
    u32 testFlags(int index, int mask) {
        CfScript& script = mScripts[index];
        u32 result = script.mFlags & mask;
        return result != 0;
    }

    // PC version: any slot by its number.
    static bool isAreaSlot(int slot) { return slot == SLOT_AREA || slot >= SLOT_MORE_AREAS; }
    static int getAreaSlot() { return getInstance()->mAreaSlot; }
    static void setAreaSlot(int slot) { getInstance()->mAreaSlot = slot; }
    static void startSlot(int slot, const char* name);
    static void clearSlot(int slot);
    // The slot with its file at this address, or -1.
    static int findSlot(const void* script);

    // The same for the single instance, which all users outside this file go through. name-guess, all of them: slot 0
    // holds the script of the map, slot 1 the one of the area (day or night), slot 2 the one of the running event.
    static void initPath(int);
    static void initInstance();
    static void updateInstance();
    static void resetInstance();
    static bool loadMapScript(const char* name);
    static bool loadAreaScript(const char* name);
    static bool loadEventScript(const char* name);
    static void startMapScript();
    static void startAreaScript();
    static void startEventScript();
    static void sleepEventScript();
    static void clearMapScript();
    static void clearAreaScript();
    static void clearEventScript();
    static u32 testEventFlags(int mask);
    // name, or without one the number of the map and the area with an f behind.
    static void makeName(ml::FixStr<64>* dest, int mapId, int areaId, const char* name);

    static ml::FixStr<64> sPathBuffer;
    static const char* spDirPointer;
    static CfScriptPMF sWaitHandlers[2];
};

} // namespace cf


