#include <nw4r/snd.h>

namespace nw4r {
namespace snd {

SoundStartable::StartResult
SoundActor::detail_SetupSound(SoundHandle* pHandle, u32 id, bool hold,
                              const StartInfo* pStartInfo) {
    return mSoundArchivePlayer.detail_SetupSoundImpl(pHandle, id, NULL, this,
                                                     hold, pStartInfo);
}

} // namespace snd
} // namespace nw4r
