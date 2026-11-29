#pragma once
#include <vector>

namespace okay {

class Scene;
namespace platform { class AudioDevice; }

/// Keeps a queue-mode sound device fed with AudioMixer::RenderStereo from the game loop. The player (and so every
/// exported game) and the editor's Play mode both use this one feed, once per frame.
///
/// The mix runs on the game thread, so the queue must hold enough sound to last until the next frame. A fixed lead
/// (the old ~71 ms) runs dry whenever a frame takes longer than that (below about 14 fps the sound came in bursts).
/// So the feed remembers how long recent frames took (the slowest recent one, forgotten with a 1 s half-life) and
/// tops the queue up to 1.5 times that plus one device period, never less than ~71 ms (so 60 fps keeps its old low
/// latency) and never more than 0.5 s (the latency ceiling). Each top-up adds only what is missing, measured from the
/// device's own count of queued bytes, so frame-time drift against the sound card neither starves nor piles up audio.
/// Frames slower than the ceiling (under about 3 fps) still gap; that is the price of a bounded latency.
///
/// Written for this repo from the AudioDevice contract in okay/Platform/Platform.hpp (QueuedBytes / Queue).
class AudioFeed {
public:
    static constexpr double kMinLeadSeconds = 1.0 / 14.0;   ///< lead at normal frame rates (about 71 ms)
    static constexpr double kMaxLeadSeconds = 0.5;          ///< latency ceiling: the queue never holds more after a top-up
    static constexpr double kFrameMargin = 1.5;             ///< lead = this many slow frames + one device period
    static constexpr double kHoldHalfLifeSeconds = 1.0;     ///< how fast a slow frame is forgotten

    /// One frame took `dtSeconds` (time since the previous top-up). Pump calls it; tests may call it directly.
    void NoteFrame(double dtSeconds);
    /// The queue size (in frames of sound) a top-up aims for, for a device at `rate` Hz with `periodFrames` periods.
    int TargetFrames(int rate, int periodFrames) const;
    /// Frames to mix now when `queuedFrames` are still waiting (0 when the queue is already at or above the target).
    int FramesToAdd(int queuedFrames, int rate, int periodFrames) const;

    /// Measure the time since the last call, then mix the scene and queue what is missing on `dev` (float or 16-bit,
    /// any channel count: mono gets the average, extra channels get silence). Returns the frames queued.
    /// Set AudioMixer's listener before calling.
    int Pump(Scene& scene, platform::AudioDevice& dev);
    /// The same with the caller's clock (seconds, any origin; tests use it).
    int Pump(Scene& scene, platform::AudioDevice& dev, double nowSeconds);

    /// Forget the measured frame times (the editor calls it when Play stops; the queue itself is the caller's).
    void Reset() { m_heldSeconds = 0.0; m_lastSeconds = -1.0; }
    /// The slow-frame time the lead is built on (seconds).
    double HeldFrameSeconds() const { return m_heldSeconds; }

private:
    double m_heldSeconds = 0.0;
    double m_lastSeconds = -1.0;
    std::vector<float> m_stereo;
    std::vector<unsigned char> m_out;
};

} // namespace okay
