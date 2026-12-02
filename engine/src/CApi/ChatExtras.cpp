// Engine C interface, Messages extras (okay/CApi/okay.h, "Messages extras"): what the conversation list needs to show "typing..."
// and the Sent / Delivered / Seen mark of my last message without opening each conversation, and the playing of a voice message
// ("[Voice] m:ss <url>", the launcher's own kind) through the engine's audio. All new calls, added beside Social.cpp's; each goes
// to code that already exists: okay::Messages (PeerTyping, PeerStateOf: what the open conversation's own look uses), the
// account's chat files (Storage ReadPublic: the same way Social.cpp fetches a chat picture), okay::wav::LoadForPlayback (the
// engine's own WAV reader) and the platform backend's audio device (the queue mode the launcher plays voice notes with).
// Our own code; the voice player is one clip at a time.
#include "AccountState.hpp"

#include "okay/Audio/WavPlayback.hpp"
#include "okay/Core/StringId.hpp"
#include "okay/Platform/Messages.hpp"
#include "okay/Platform/Platform.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using okay::capi::Fail;
using okay::capi::Guard;

namespace {

// ---- the voice player: one clip at a time ----------------------------------------------------------------------------------
struct VoicePlayer {
    std::unique_ptr<okay::platform::AudioDevice> dev;
    std::string path;                 // the clip loaded
    std::vector<std::uint8_t> bytes;  // what was queued
    bool paused = false;
    int audioState = 0;               // 0 untried, 1 started, -1 not available
    void Stop() {
        dev.reset();
        path.clear();
        bytes.clear();
        paused = false;
    }
};
VoicePlayer& Player() {
    static VoicePlayer p;
    return p;
}

}  // namespace

int okay_account_chat_last(okay_account* a, const char* key, int64_t* id, int64_t* when, int* mine) {
    if (!a || !key) return 0;
    for (const okay::capi::ChatRow& r : a->chats) {
        if (r.key != key) continue;
        if (id) *id = r.lastId;
        if (when) *when = r.when;
        // the list's last line starts with "You" when I sent it (Social.cpp's LastLine)
        if (mine) *mine = r.line.rfind("You: ", 0) == 0 ? 1 : 0;
        return r.lastId > 0 ? 1 : 0;
    }
    return 0;
}

int okay_account_chat_status(okay_account* a, const char* peer_id, int64_t last_id, int64_t last_when, okay_chat_status* out) {
    return Guard([&] {
        if (!a || !peer_id || !*peer_id || !out) return Fail(OKAY_ERR_ARGUMENT, "no account, person or place for the answer");
        out->typing = 0;
        out->receipt = OKAY_RECEIPT_NONE;
        if (!a->svc->IsLoggedIn()) return Fail(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Messages m(*a->svc);
        if (m.TypingSupport() != okay::Messages::Support::Missing) out->typing = m.PeerTyping(peer_id) ? 1 : 0;
        if (last_id > 0) {   // my newest message: Seen when they read up to it, Delivered when their app was online after it
            const okay::Messages::PeerState st = m.PeerStateOf(peer_id, false);
            if (st.ok) {
                if (st.readId >= last_id) out->receipt = OKAY_RECEIPT_SEEN;
                else out->receipt = m.PeerStateOf(peer_id, true).lastSeen >= last_when ? OKAY_RECEIPT_DELIVERED : OKAY_RECEIPT_SENT;
            } else {
                out->receipt = OKAY_RECEIPT_SENT;
            }
        }
        return (int)OKAY_OK;
    });
}

int okay_account_voice_fetch(okay_account* a, const char* url, char* path_out, int cap) {
    return Guard([&] {
        if (!a || !url || !path_out || cap < 2) return Fail(OKAY_ERR_ARGUMENT, "no account, address or place for the path");
        path_out[0] = 0;
        // a clip is fetched only from this server's chat files (an address elsewhere would tell that site who listens)
        const auto storage = a->svc->Storage();
        const std::string prefix = storage.PublicUrl("chat", "");
        const std::string u = url;
        const unsigned long long h = okay::StringId::HashOf(u);   // a file name, not a secret
        char name[32];
        std::snprintf(name, sizeof name, "%016llx", h);
        const fs::path file = a->dir / "chat_voice" / (std::string(name) + ".wav");
        std::error_code ec;
        if (!fs::exists(file, ec)) {
            if (prefix.empty() || u.rfind(prefix, 0) != 0) return Fail(OKAY_ERR_REFUSED, "That voice message is not on this server.");
            const okay::backend::Response got = a->svc->Storage().ReadPublic("chat", u.substr(prefix.size()));
            if (!got.ok || got.body.empty() || got.body.size() > 26214400) return Fail(OKAY_ERR, "Could not load the voice message.");
            fs::create_directories(file.parent_path(), ec);
            std::ofstream o(file, std::ios::binary | std::ios::trunc);
            o.write(got.body.data(), (std::streamsize)got.body.size());
            if (!o) return Fail(OKAY_ERR, "Could not save the voice message on this device.");
        }
        const std::string s = file.string();
        if ((int)s.size() + 1 > cap) return Fail(OKAY_ERR_ARGUMENT, "the path does not fit");
        std::memcpy(path_out, s.c_str(), s.size() + 1);
        return (int)OKAY_OK;
    });
}

int okay_voice_play(const char* path) {
    return Guard([&] {
        if (!path || !*path) return Fail(OKAY_ERR_ARGUMENT, "no clip");
        VoicePlayer& p = Player();
        // a file that is not a sound is refused before the audio part is touched
        okay::wav::PlaybackClip clip;
        std::string err;
        if (!okay::wav::LoadForPlayback(path, clip, &err)) return Fail(OKAY_ERR, "Could not play this voice message.");
        okay::platform::Backend* backend = okay::platform::Default();
        if (!backend) return Fail(OKAY_ERR, "Audio isn't available here.");
        if (p.audioState == 0) {
            okay::platform::InitFlags f;
            f.video = false; f.audio = true; f.gamepad = false;
            p.audioState = backend->Init(f) ? 1 : -1;   // starts the audio part on top of what is already running
        }
        if (p.audioState != 1) return Fail(OKAY_ERR, "Audio isn't available here.");
        p.Stop();
        okay::platform::AudioSpec want;
        want.freq = clip.sampleRate;
        want.channels = std::max(1, clip.channels);
        want.frames = 256;
        want.format = clip.format == okay::wav::PlaybackFormat::F32 ? okay::platform::SampleFormat::F32 : okay::platform::SampleFormat::S16;
        p.dev = backend->OpenAudio(want, false, nullptr, nullptr);
        if (!p.dev) return Fail(OKAY_ERR, "There is no sound output.");
        p.path = path;
        p.bytes = std::move(clip.bytes);
        p.dev->Queue(p.bytes.data(), (std::uint32_t)p.bytes.size());
        p.dev->Pause(false);
        p.paused = false;
        return (int)OKAY_OK;
    });
}

int okay_voice_pause(int paused) {
    VoicePlayer& p = Player();
    if (!p.dev) return OKAY_ERR_NOT_FOUND;
    p.dev->Pause(paused != 0);
    p.paused = paused != 0;
    return OKAY_OK;
}

void okay_voice_stop(void) { Player().Stop(); }

int okay_voice_state(const char* path, float* position) {
    VoicePlayer& p = Player();
    if (position) *position = 0.0f;
    if (!path || !p.dev || p.path != path) return 0;
    if (!p.paused && p.dev->QueuedBytes() == 0) {   // played to its end
        p.Stop();
        if (position) *position = 1.0f;
        return 0;
    }
    const std::size_t total = p.bytes.size();
    const std::size_t left = std::min<std::size_t>(p.dev->QueuedBytes(), total);
    if (position) *position = total ? (float)(total - left) / (float)total : 0.0f;
    return p.paused ? 2 : 1;
}

int okay_utc_offset_seconds(void) {
    const std::time_t t = std::time(nullptr);
    std::tm local{}, utc{};
#ifdef _WIN32
    localtime_s(&local, &t);
    gmtime_s(&utc, &t);
#else
    localtime_r(&t, &local);
    gmtime_r(&t, &utc);
#endif
    int days = local.tm_yday - utc.tm_yday;
    if (days > 1) days = -1;    // the year turned between the two
    if (days < -1) days = 1;
    return days * 86400 + (local.tm_hour - utc.tm_hour) * 3600 + (local.tm_min - utc.tm_min) * 60;
}
