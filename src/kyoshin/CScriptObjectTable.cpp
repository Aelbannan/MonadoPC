#include "kyoshin/CScriptObjectTable.hpp"
#include "kyoshin/cf/object/CfObject.hpp"

CScriptObjectTable sScriptObjectTable;
s8 sScriptObjectTableInit;

CScriptObjectTable* CScriptObjectTable::getInstance() {
    if (sScriptObjectTableInit == 0) {
        sScriptObjectTableInit = 1;
    }
    return &sScriptObjectTable;
}

void CScriptObjectTable::clear() {
    CScriptObjectBucket* bucket = buckets;
    for (int i = 0; i < 16; i++, bucket++) {
        for (int j = 0; j < 46; j++) {
            bucket->slots[j].mObjectId = 0;
            bucket->slots[j].mObject = nullptr;
        }
    }
    mCachedId = 0;
    mCachedObject = nullptr;
}

// The original takes the id as a signed number here.
u32 CScriptObjectTable::insert(cf::CfObject* obj) {
    u32 id = obj->getObjectId();
    for (int i = 0; i < 46; i++) {
        CScriptObjectSlot* slot = &buckets[id % 16].slots[i];
        if (slot->mObjectId == 0) {
            slot->mObjectId = id;
            slot->mObject = obj;
            return id;
        }
    }
    return id;
}

// Holds the object without a place in the buckets. The next one takes its place.
u32 CScriptObjectTable::cacheEntry(cf::CfObject* obj) {
    u32 id = obj->getObjectId();
    mCachedId = id;
    mCachedObject = obj;
    return id;
}

void CScriptObjectTable::remove(cf::CfObject* obj) {
    u32 id = obj->getObjectId();
    if (mCachedObject == obj || mCachedId == (s32)id) {
        mCachedId = 0;
        mCachedObject = nullptr;
    }
    for (int i = 0; i < 46; i++) {
        CScriptObjectSlot* slot = &buckets[id % 16].slots[i];
        if (slot->mObjectId == id) {
            slot->mObjectId = 0;
            slot->mObject = nullptr;
        }
    }
}

// An object that is not in the table is looked for with findObjectById.
cf::CfObject* CScriptObjectTable::lookup(int id) {
    if (mCachedId == id) {
        return mCachedObject;
    }
    u32 uid = (u32)id;
    for (int j = 0; j < 46; j++) {
        CScriptObjectSlot* slot = &buckets[uid % 16].slots[j];
        if (slot->mObjectId == uid) {
            return slot->mObject;
        }
    }
    cf::CfObject* object = findObjectById(id);
    if (object) {
        return object;
    }
    return nullptr;
}
