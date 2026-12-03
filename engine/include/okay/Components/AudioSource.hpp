#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Audio/AudioClip.hpp"
#include "okay/Audio/AudioStream.hpp"
#include "okay/Core/Subtitles.hpp"
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace okay {

/// Mixer group a source plays through. Each group has its own volume and mute
/// on AudioMixer, under the master volume (settings menus: music / effects / ...).
enum class AudioGroup { SFX = 0, Music, UI, Voice, Count };

/// How a spatial source fades between minDistance and maxDistance.
enum class AudioRolloff {
    Linear = 0,   ///< straight line from full (min) to silent (max)
    Inverse,      ///< min / distance, like real sound; faded to silence near max
    Logarithmic,  ///< loud close up, long quiet tail; silent at max
};

/// Plays an AudioClip (mono or stereo, fully in memory) or, with `stream`, a file
/// decoded in small pieces as it plays (AudioStream: long music). The AudioMixer
/// reads active sources and advances their playhead while mixing.
///
/// Stereo placement: a stereo 2D source keeps its left and right channels and
/// `pan` acts as a balance (pan right turns the left channel down, the right
/// stays; the centre leaves both alone). A 3D (`spatial`) source is a point in
/// space, so a stereo clip is first averaged to mono and then positioned by
/// distance and direction.
class AudioSource : public Behaviour {
public:
    AudioClip clip;
    /// The sound this source plays from memory: `clip` when it holds samples, otherwise the shared clip set by
    /// UseSharedClip (loading a scene's files shares one decoded copy between sources on the same file).
    /// Read this, not `clip`, when the sound might have come from a file.
    const AudioClip& Clip() const { return (clip.samples.empty() && m_shared) ? *m_shared : clip; }
    /// Use one decoded clip shared with other sources (no copy of the samples). Clears `clip` and any stream.
    /// Setting `clip` yourself afterwards wins over the shared clip.
    void UseSharedClip(std::shared_ptr<const AudioClip> c) { m_stream = nullptr; clip = AudioClip(); m_shared = std::move(c); m_pos = 0.0; }
    /// True when the in-memory sound is a shared clip (not this source's own copy).
    bool UsesSharedClip() const { return clip.samples.empty() && m_shared && !m_shared->samples.empty(); }
    /// Optional WAV file to load into `clip` (the windowed runtime loads it,
    /// resampled to the output rate). Empty means use whatever `clip` holds.
    std::string clipPath;
    /// Play `clipPath` as a stream (decoded in small pieces while it plays, a fixed
    /// small amount of memory for any length) instead of loading the whole file
    /// when the scene starts. For long music and ambience; Loop, Pitch, Pan and 3D
    /// all still work. Takes effect when the file is loaded (Play, or the
    /// Load button); short effects are better left off (they start instantly).
    bool stream = false;
    float volume = 1.0f;
    /// Playback speed and pitch together: 2 is an octave up and twice as fast.
    float pitch = 1.0f;
    /// Stereo position: -1 left, 0 centre, 1 right. Adds to the 3D pan.
    float pan = 0.0f;
    AudioGroup group = AudioGroup::SFX;
    bool  loop = false;
    bool  playOnAwake = false;
    /// Shown as a sound caption ("[door slams]") when this source plays, and only
    /// while the player's sound captions are on. Empty means no caption.
    std::string caption;
    /// 3D positional audio: when true, the mixer fades the source by its
    /// distance to the listener (AudioMixer::SetListener) and pans it to the
    /// side it is on. Full volume within minDistance, silent past maxDistance.
    bool  spatial = false;
    float minDistance = 1.0f;
    float maxDistance = 25.0f;
    AudioRolloff rolloff = AudioRolloff::Linear;
    /// Low-pass cutoff in Hz: lower is more muffled (behind a wall, underwater).
    /// kLowPassOff or above leaves the sound untouched.
    float lowPass = kLowPassOff;
    static constexpr float kLowPassOff = 22000.0f;
    /// Pitch follows speed: on, the pitch rises when this sound or the listener
    /// is moving closer and falls when they move apart. Off (the default) leaves
    /// `pitch` as the only pitch. `dopplerScale` 1 matches real speed, 0 is no
    /// shift, higher exaggerates it. Only 3D sources use it.
    bool  doppler = false;
    float dopplerScale = 1.0f;
    /// A solid wall between this and the listener makes the sound quieter
    /// (`occlusionVolume`, 1 = no quieter) and muffled (`occlusionLowPass` Hz).
    /// Off (the default) ignores the walls. Triggers do not count. 3D only.
    bool  occlude = false;
    float occlusionVolume = 0.25f;
    float occlusionLowPass = 800.0f;
    /// Far sounds get muffled, along a curve that stays bright up close and
    /// reaches `distanceLowPassHz` at maxDistance. Off (the default) keeps the
    /// tone the same at every distance. 3D only.
    bool  distanceLowPass = false;
    float distanceLowPassHz = 2000.0f;

    bool  IsPlaying() const { return m_playing; }
    /// Paused with Pause(): the clip and its one-shots are frozen until Resume() (or Stop/Play).
    bool  IsPaused() const { return m_paused; }
    /// Seconds left in the clip at the current pitch (0 when stopped).
    float RemainingSeconds() const {
        if (!m_playing || pitch <= 0.0f) return 0.0f;
        if (IsStreaming()) {
            const std::int64_t total = m_stream->TotalFrames();
            if (total <= 0 || m_stream->SampleRate() <= 0) return 0.0f;
            const double at = loop ? std::fmod(m_pos, static_cast<double>(total)) : m_pos;
            const double left = static_cast<double>(total) - at;
            return left > 0.0 ? static_cast<float>(left / m_stream->SampleRate() / pitch) : 0.0f;
        }
        const AudioClip& c = Clip();
        if (c.sampleRate <= 0) return 0.0f;
        const double left = static_cast<double>(c.FrameCount()) - m_pos;
        return left > 0.0 ? static_cast<float>(left / c.sampleRate / pitch) : 0.0f;
    }
    /// The playhead in sample frames of the clip or stream (not wrapped when a stream loops).
    std::size_t Playhead() const { return static_cast<std::size_t>(m_pos); }

    /// True when there is something to play: a loaded clip or an open stream.
    bool HasAudio() const { return !Clip().samples.empty() || m_stream != nullptr; }
    /// True when the source plays from a stream (it has one and no clip in memory).
    bool IsStreaming() const { return Clip().samples.empty() && m_stream != nullptr; }
    /// Length of the clip or stream in seconds (0 when unknown or empty).
    float Duration() const { return IsStreaming() ? m_stream->Duration() : Clip().Duration(); }
    /// Playhead in seconds of the sound itself (the pitch does not scale it).
    float Time() const {
        const int rate = IsStreaming() ? m_stream->SampleRate() : Clip().sampleRate;
        if (rate <= 0) return 0.0f;
        double at = m_pos;
        if (IsStreaming() && loop && m_stream->TotalFrames() > 0) at = std::fmod(at, static_cast<double>(m_stream->TotalFrames()));
        return static_cast<float>(at / rate);
    }
    /// Jump to `seconds` into the clip or stream (clamped to its length; a stream
    /// refills from there, so the next buffer is already the new position).
    void Seek(float seconds) {
        const int rate = IsStreaming() ? m_stream->SampleRate() : Clip().sampleRate;
        if (rate <= 0) return;
        double frame = static_cast<double>(seconds) * rate;
        if (frame < 0.0) frame = 0.0;
        if (IsStreaming()) {
            m_stream->loop = loop;
            m_stream->Seek(static_cast<std::int64_t>(frame));
            m_pos = static_cast<double>(m_stream->HeadFrame());
        } else {
            const double len = static_cast<double>(Clip().FrameCount());
            m_pos = frame < len ? frame : len;
        }
    }
    /// Use `s` as this source's sound (clears the in-memory clip).
    void UseStream(std::shared_ptr<AudioStream> s) { m_stream = std::move(s); clip = AudioClip(); m_shared.reset(); m_pos = 0.0; }
    /// Open `path` as a stream and use it. False (with `*error`) when it cannot be read.
    bool OpenStream(const std::string& path, std::string* error = nullptr) {
        auto s = AudioStream::OpenFile(path, error);
        if (!s) return false;
        UseStream(std::move(s));
        return true;
    }
    const std::shared_ptr<AudioStream>& Stream() const { return m_stream; }
    /// One-shots still sounding (PlayOneShot), not counting the main clip.
    std::size_t ActiveOneShots() const { return m_shots.size(); }

    void Play()  {
        m_paused = false;
        m_playing = true; m_pos = 0.0; RewindStream(); m_fade = 1.0f; m_fadeTarget = 1.0f; m_fadeStop = false;
        if (!caption.empty()) CaptionManager::Main().Sound(caption, Duration());
    }
    void Stop()  { m_playing = false; m_paused = false; m_pos = 0.0; m_shots.clear(); m_fade = 1.0f; m_fadeTarget = 1.0f; m_fadeStop = false; }

    /// Start from silence and rise to full volume over `seconds` (restarts the
    /// clip unless it is already playing).
    void FadeIn(float seconds) {
        if (m_paused) Resume();   // a paused clip continues where it was
        if (!m_playing) { m_playing = true; m_pos = 0.0; RewindStream(); }
        m_fade = 0.0f; m_fadeStop = false;
        FadeTo(1.0f, seconds);
    }
    /// Fall to silence over `seconds`, then stop (or keep playing silently when
    /// `stopAtEnd` is false, e.g. to fade back in later).
    void FadeOut(float seconds, bool stopAtEnd = true) { m_fadeStop = stopAtEnd; FadeTo(0.0f, seconds); }
    /// Move the fade level (a multiplier on volume, 0..1) to `level` over `seconds`.
    void FadeTo(float level, float seconds) {
        m_fadeTarget = level < 0.0f ? 0.0f : (level > 1.0f ? 1.0f : level);
        const float span = m_fadeTarget > m_fade ? m_fadeTarget - m_fade : m_fade - m_fadeTarget;
        m_fadeRate = seconds > 0.0f ? span / seconds : 0.0f;
        if (seconds <= 0.0f) m_fade = m_fadeTarget;
    }
    float FadeLevel() const { return m_fade; }
    bool  IsFading() const { return m_fade != m_fadeTarget; }
    /// Freeze the clip and its one-shots where they are (nothing to freeze: nothing happens). #888 finding 148: this
    /// used to stop only the clip, let one-shots play on, and Resume() restarted clips that had been stopped.
    void Pause() {
        if (m_paused || (!m_playing && m_shots.empty())) return;
        m_paused = true;
        m_resumeClip = m_playing;
        m_playing = false;
    }
    /// Continue what Pause() froze; nothing else (a stopped or finished clip stays stopped).
    void Resume() {
        if (!m_paused) return;
        m_paused = false;
        m_playing = m_resumeClip;
    }

    /// Play `shot` once on top of whatever this source is playing, with this
    /// source's group, pitch, pan and 3D settings. Overlapping calls each get
    /// their own voice (footsteps, gunshots); the oldest is dropped past
    /// kMaxOneShots.
    void PlayOneShot(const AudioClip& shot, float volumeScale = 1.0f) {
        if (shot.samples.empty()) return;
        if (m_shots.size() >= kMaxOneShots) m_shots.erase(m_shots.begin());
        m_shots.push_back({std::make_shared<const AudioClip>(shot), 0.0, volumeScale});
    }
    /// Play this source's own clip as a one-shot.
    void PlayOneShot(float volumeScale = 1.0f) {
        if (UsesSharedClip()) {   // the shared clip is already immutable and counted: no copy
            if (m_shots.size() >= kMaxOneShots) m_shots.erase(m_shots.begin());
            m_shots.push_back({m_shared, 0.0, volumeScale});
        } else PlayOneShot(clip, volumeScale);
    }

    void Awake() override { if (playOnAwake) Play(); }

    static constexpr std::size_t kMaxOneShots = 16;

private:
    friend struct AudioMixer;
    struct Shot { std::shared_ptr<const AudioClip> clip; double pos; float volume; };
    bool m_playing = false;
    bool m_paused = false;      // Pause(): the mixer skips the clip and the one-shots
    bool m_resumeClip = false;  // whether the clip was playing when it was paused
    double m_pos = 0.0;   // in clip samples; fractional when pitched or resampled
    float m_fade = 1.0f, m_fadeTarget = 1.0f, m_fadeRate = 0.0f;   // fade level, its target, change per second
    bool  m_fadeStop = false;   // stop once a fade reaches silence
    float m_lowPassState = 0.0f, m_lowPassStateR = 0.0f;   // one-pole filter memory, left and right
    Vec3  m_spatialPos{};          // last mixed world position, for doppler
    bool  m_hasSpatialPos = false;
    float m_occlusion = 0.0f;      // 0 clear .. 1 fully behind a wall, smoothed
    std::shared_ptr<const AudioClip> m_shared;   // see UseSharedClip
    std::shared_ptr<AudioStream> m_stream;   // the streamed sound, when `clip` is empty
    void RewindStream() { if (IsStreaming()) { m_stream->loop = loop; m_stream->Seek(0); } }
    std::vector<Shot> m_shots;
};

} // namespace okay
