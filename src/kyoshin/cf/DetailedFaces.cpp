// See DetailedFaces.hpp.

#include "kyoshin/cf/DetailedFaces.hpp"

#include "kyoshin/ResToken.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "libs/monolib/src/scn/CScnItemModelNw4r.hpp"
#include "monado/config.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CFileHandle.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CEventFile.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <cstring>

namespace cf {
namespace detailed_faces {
namespace {

constexpr u32 kHeadPart = 1;
constexpr u32 kFacePart = 9;
// Ahead of what is read in the background (4), so that the face does not change long after the character appeared
constexpr int kReadPriority = 3;

// The file of one character. It stays in memory once read: models all over the game use it, and all of them together
// are about 1 MB.
class FaceFile : public IWorkEvent {
public:
    // Null until it has been read, or if the character has none.
    nw4r::g3d::ResFileData* get(u32 character) {
        if (mData == nullptr && mRequest == nullptr && mTriesLeft > 0) {
            mTriesLeft--;
            ml::FixStr<64> path(true);
            formatToken(path, packPcToken(character, 1, kFacePart), 1, 1);
            if (CDeviceFile::getFileSize(path.c_str(), 1) > 0) {
                mRequest = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), path.c_str(), this, 0, 0);
                CDeviceFile::setHandleTailAlloc(mRequest);
                CDeviceFile::tryUpdateJobPriority(mRequest, kReadPriority);
            } else {
                mTriesLeft = 0; // there is none
            }
        }
        return mData;
    }

    bool OnFileEvent(CEventFile* event) override {
        if (mRequest != nullptr && event->mFileHandle == mRequest) {
            if (event->mResult == CBM_DONE) {
                mData = reinterpret_cast<nw4r::g3d::ResFileData*>(mRequest->getData());
            }
            mRequest = nullptr;
        }
        return false;
    }

private:
    int mTriesLeft = 3; // a read can fail when memory is short
    CFileHandle* mRequest = nullptr;
    nw4r::g3d::ResFileData* mData = nullptr;
};

FaceFile s_files[CHARA_FIORA_MECHON + 1];

// The character whose head this is, by the name of the model: "pc", then two digits each for the character, the outfit
// and the part. 0 if it is something else.
u32 getHeadCharacter(CScnItemModelNw4r* model) {
    const char* name = model->getName();
    if (std::strlen(name) != 8 || std::strncmp(name, "pc", 2) != 0) {
        return 0;
    }
    const auto readNumber = [name](int at) { return static_cast<u32>((name[at] - '0') * 10 + name[at + 1] - '0'); };
    const u32 character = readNumber(2);
    return readNumber(6) == kHeadPart && character < ARRAY_SIZE(s_files) ? character : 0;
}

// How far the upper lids turn until the eyes are closed.
float getUpperLidDegrees(u32 character) { return character == CHARA_REYN ? 37.0f : 30.0f; }

} // namespace

void update(CScnItemModel* head) {
    auto* model = static_cast<CScnItemModelNw4r*>(head);
    if (model == nullptr) {
        return;
    }
    // A coupled model takes over the drawing of the head, but not of a face
    const bool wanted = monado::config::getDetailedFaces() && model->mCoupled == nullptr;
    if (wanted == (model->mDetailedFace != nullptr)) {
        return;
    }
    if (!wanted) {
        model->detachDetailedFace();
        return;
    }
    const u32 character = getHeadCharacter(model);
    if (character == 0) {
        return;
    }
    if (nw4r::g3d::ResFileData* face = s_files[character].get(character)) {
        model->attachDetailedFace(face, getUpperLidDegrees(character));
    }
}

} // namespace detailed_faces
} // namespace cf
