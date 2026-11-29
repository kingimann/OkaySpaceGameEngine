// AudioFeed: tops a queue-mode sound device up from the game loop (see okay/Audio/AudioFeed.hpp for the why).
// Written for this repo from the AudioDevice contract in okay/Platform/Platform.hpp.
#include "okay/Audio/AudioFeed.hpp"
#include "okay/Audio/AudioMixer.hpp"
#include "okay/Platform/Platform.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace okay {

void AudioFeed::NoteFrame(double dtSeconds) {
    if (!(dtSeconds > 0.0)) return;   // also drops NaN
    // A load hitch longer than the ceiling cannot be covered anyway; do not let it pin the lead at the ceiling longer.
    const double dt = std::min(dtSeconds, kMaxLeadSeconds);
    const double decay = std::exp2(-dtSeconds / kHoldHalfLifeSeconds);
    m_heldSeconds = std::max(dt, m_heldSeconds * decay);
}

int AudioFeed::TargetFrames(int rate, int periodFrames) const {
    if (rate <= 0) return 0;
    const double period = periodFrames > 0 ? (double)periodFrames / rate : 0.0;
    double lead = std::max(kMinLeadSeconds, kFrameMargin * m_heldSeconds + period);
    lead = std::min(lead, kMaxLeadSeconds);
    return (int)std::ceil(lead * rate);
}

int AudioFeed::FramesToAdd(int queuedFrames, int rate, int periodFrames) const {
    return std::max(0, TargetFrames(rate, periodFrames) - std::max(0, queuedFrames));
}

int AudioFeed::Pump(Scene& scene, platform::AudioDevice& dev) {
    using namespace std::chrono;
    const double now = duration<double>(steady_clock::now().time_since_epoch()).count();
    return Pump(scene, dev, now);
}

int AudioFeed::Pump(Scene& scene, platform::AudioDevice& dev, double nowSeconds) {
    if (m_lastSeconds >= 0.0) NoteFrame(nowSeconds - m_lastSeconds);
    m_lastSeconds = nowSeconds;

    const platform::AudioSpec& s = dev.Spec();
    if (s.freq <= 0 || s.channels <= 0) return 0;
    const bool f32 = s.format == platform::SampleFormat::F32;
    const int ch = s.channels;
    const int bytesPerFrame = platform::BytesPerSample(s.format) * ch;
    const int queued = (int)(dev.QueuedBytes() / (uint32_t)bytesPerFrame);
    const int n = FramesToAdd(queued, s.freq, s.frames);
    if (n <= 0) return 0;

    m_stereo.resize((size_t)n * 2);
    AudioMixer::RenderStereo(scene, m_stereo.data(), n);
    m_out.resize((size_t)n * (size_t)bytesPerFrame);
    for (int i = 0; i < n; ++i) {
        const float l = m_stereo[2 * (size_t)i], r = m_stereo[2 * (size_t)i + 1];
        for (int c = 0; c < ch; ++c) {
            const float v = ch == 1 ? 0.5f * (l + r) : c == 0 ? l : c == 1 ? r : 0.0f;
            unsigned char* dst = m_out.data() + ((size_t)i * ch + c) * (f32 ? 4 : 2);
            if (f32) std::memcpy(dst, &v, 4);
            else {
                const int16_t q = (int16_t)std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f);
                std::memcpy(dst, &q, 2);
            }
        }
    }
    dev.Queue(m_out.data(), (uint32_t)m_out.size());
    return n;
}

} // namespace okay
