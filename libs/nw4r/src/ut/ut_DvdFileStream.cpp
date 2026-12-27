#include <nw4r/ut.h>

namespace nw4r {
namespace ut {

NW4R_UT_RTTI_DEF_DERIVED(DvdFileStream, FileStream);

void DvdFileStream::Initialize_() {
    mCloseOnDestroyFlg = false;
    mCloseEnableFlg = false;
    mAvailable = false;
    mPriority = 2;
    mIsBusy = false;
    mCancelCallback = NULL;
    mCancelArg = NULL;
    mIsCanceling = false;
    mFileInfo.stream = this;
}

DvdFileStream::DvdFileStream(s32 entrynum) {
    Initialize_();
    Open(entrynum);
}

DvdFileStream::DvdFileStream(const DVDFileInfo* pInfo, bool close) {
    Initialize_();
    Open(pInfo, close);
}

DvdFileStream::~DvdFileStream() {
    if (mCloseOnDestroyFlg) {
        Close();
    }
}

bool DvdFileStream::Open(s32 entrynum) {
    if (mCloseOnDestroyFlg) {
        Close();
    }
    if (DVDFastOpen(entrynum, &mFileInfo.dvdInfo)) {
        mFilePosition.SetFileSize(mFileInfo.dvdInfo.size);
        mFilePosition.Seek(0, SEEK_ORIGIN_BEG);
        mCloseOnDestroyFlg = true;
        mCloseEnableFlg = true;
        mAvailable = true;
        return true;
    }
    return false;
}

bool DvdFileStream::Open(const DVDFileInfo* pInfo, bool close) {
    if (mCloseOnDestroyFlg) {
        Close();
    }
    mFileInfo.dvdInfo = *pInfo;
    mFilePosition.SetFileSize(mFileInfo.dvdInfo.size);
    mFilePosition.Seek(0, SEEK_ORIGIN_BEG);
    mCloseOnDestroyFlg = false;
    mCloseEnableFlg = close;
    mAvailable = true;
    return true;
}

void DvdFileStream::Close() {
    if (mCloseEnableFlg && mAvailable) {
        DVDClose(&mFileInfo.dvdInfo);
        mAvailable = false;
    }
}

u32 DvdFileStream::AdjustReadLength_(u32 len) {
    u32 offset = mFilePosition.Tell();
    u32 fileSize = mFilePosition.GetFileSize();
    // The position stops at the size of the file, which need not be a multiple of 32.
    if (offset >= fileSize) {
        return 0;
    }
    u32 alignedSize = RoundUp(fileSize, 32);
    u32 remain = alignedSize - offset;
    return len > remain ? remain : len;
}

s32 DvdFileStream::Read(void* pDst, u32 size) {
    size = AdjustReadLength_(size);
    if (size == 0) {
        return 0;
    }
    s32 result = DVDReadPrio(&mFileInfo.dvdInfo, pDst, static_cast<s32>(size),
                             static_cast<s32>(mFilePosition.Tell()), mPriority);
    if (result > 0) {
        mFilePosition.Skip(result);
    }
    return result;
}

bool DvdFileStream::ReadAsync(void* pDst, u32 size, StreamCallback pCallback,
                              void* pCallbackArg) {
    s32 result = Read(pDst, size);
    if (pCallback != NULL) {
        pCallback(result, this, pCallbackArg);
    }
    return result >= 0;
}

s32 DvdFileStream::Peek(void* pDst, u32 size) {
    size = AdjustReadLength_(size);
    if (size == 0) {
        return 0;
    }
    return DVDReadPrio(&mFileInfo.dvdInfo, pDst, static_cast<s32>(size),
                       static_cast<s32>(mFilePosition.Tell()), mPriority);
}

bool DvdFileStream::PeekAsync(void* pDst, u32 size, StreamCallback pCallback,
                              void* pCallbackArg) {
    s32 result = Peek(pDst, size);
    if (pCallback != NULL) {
        pCallback(result, this, pCallbackArg);
    }
    return result >= 0;
}

void DvdFileStream::Seek(s32 offset, u32 origin) {
    mFilePosition.Seek(offset, origin);
}

void DvdFileStream::Cancel() {
    if (mIsBusy) {
        DVDCancel(&mFileInfo.dvdInfo.block);
        mIsBusy = false;
    }
}

bool DvdFileStream::CancelAsync(StreamCallback pCallback, void* pCallbackArg) {
    Cancel();
    if (pCallback != NULL) {
        pCallback(0, this, pCallbackArg);
    }
    return true;
}

void DvdFileStream::DvdAsyncCallback_(s32 result, DVDFileInfo* pInfo) {
    DvdFileStreamInfo* info = reinterpret_cast<DvdFileStreamInfo*>(pInfo);
    DvdFileStream* self = info->stream;
    self->mIsBusy = false;
    if (self->mCallback != NULL) {
        self->mCallback(result, self, self->mArg);
    }
}

void DvdFileStream::DvdCBAsyncCallback_(s32 result, DVDCommandBlock* pBlock) {
    DvdFileStreamInfo* info = reinterpret_cast<DvdFileStreamInfo*>(pBlock);
    DvdFileStream* self = info->stream;
    self->mIsCanceling = false;
    if (self->mCancelCallback != NULL) {
        self->mCancelCallback(result, self, self->mCancelArg);
    }
}

} // namespace ut
} // namespace nw4r
