// Unity project import, audio: the AudioSource part (its sound file, loudness, pitch, looping, whether it plays at
// the start, and the distance its sound starts to fade at).
//
// Written from: the observable layout of Unity's text files (an AudioSource document's `m_audioClip` reference and
// its `m_Volume`, `m_Pitch`, `Loop`, `m_PlayOnAwake` and `MinDistance` fields). No Unity code or tool was used.

#include "UnityFilesInternal.hpp"

#include "okay/Components/AudioSource.hpp"

namespace okay::unityfiles::detail {

bool ConvertAudioSource(Ctx& c, GameObject& go, const Document& d) {
    const Node& b = d.body;
    auto* a = AddFrom<AudioSource>(go, b);
    const std::string g = b["m_audioClip"]["guid"].Str();
    if (c.index && !g.empty()) {
        const std::string clip = c.index->PathOf(g);
        UseAsset(c, clip);
        a->clipPath = OutPath(c, clip);
    }
    a->volume = (float)b["m_Volume"].Num(1);
    a->pitch = (float)b["m_Pitch"].Num(1);
    a->loop = On(b["Loop"], false);
    a->playOnAwake = On(b["m_PlayOnAwake"]);
    a->minDistance = (float)b["MinDistance"].Num(1);
    return true;
}

}  // namespace okay::unityfiles::detail
