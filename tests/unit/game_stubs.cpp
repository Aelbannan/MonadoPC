// What the sources of test_fs_and_formats need from files of the game that it does not have. It only hands pack headers
// to a CPackItem and reads with DvdFileStream, which need none of it: a call ends the test.

#include <types.h>

#include "monolib/device/CDeviceClock.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CWorkControl.hpp"
#include "monolib/work/CWorkThread.hpp"
#include "monolib/work/CWorkUtil.hpp"

#include <criware/cri_adxf.h>
#include <nw4r/ut.h>

#include <cstdio>
#include <cstdlib>

#define UNEXPECTED_CALL()                                            \
    do {                                                             \
        std::printf("unexpected call of %s\n", __func__);            \
        std::fflush(stdout);                                         \
        std::abort();                                                \
    } while (false)

void CDeviceFile::substLangPath(char*) { UNEXPECTED_CALL(); }
void CDeviceFile::setLangOverride(u8) { UNEXPECTED_CALL(); }
void CDeviceFile::clearLangOverride() { UNEXPECTED_CALL(); }
void CDeviceFile::addHandleFallback(CFileHandle*, unsigned long) { UNEXPECTED_CALL(); }
void CDeviceFile::cancel(CFileHandle*) { UNEXPECTED_CALL(); }
CFileHandle* CDeviceFile::readFile(mtl::ALLOC_HANDLE, const char*, IWorkEvent*, int, int) { UNEXPECTED_CALL(); }

CDeviceClock* CDeviceClock::getInstance() { UNEXPECTED_CALL(); }
bool CDeviceClock::isInitialized() { UNEXPECTED_CALL(); }
CWorkControl* CWorkControl::getInstance() { UNEXPECTED_CALL(); }
// The game has these in CGame.cpp
void CWorkThread::wkRender() { UNEXPECTED_CALL(); }
void CWorkThread::wkRenderAfter() { UNEXPECTED_CALL(); }
bool CWorkThread::wkStandbyExceptionRetry(WORK_ID) { UNEXPECTED_CALL(); }
void CWorkUtil::dispTree(const CWorkThread*, int) { UNEXPECTED_CALL(); }

// And these in snd_McsSoundArchive.cpp. DvdFileStream has its own.
u32 nw4r::ut::IOStream::GetBufferAlign() const { UNEXPECTED_CALL(); }
u32 nw4r::ut::IOStream::GetSizeAlign() const { UNEXPECTED_CALL(); }
u32 nw4r::ut::IOStream::GetOffsetAlign() const { UNEXPECTED_CALL(); }

extern "C" {
s32 ADXF_LoadPartitionNw(s32, const char*, void*, ADXF_PTINFO*) { UNEXPECTED_CALL(); }
s32 ADXF_GetPtStat(s32) { UNEXPECTED_CALL(); }
}
