// AudioFeed (engine/src/Audio/AudioFeed.cpp): the shared top-up that keeps a queue-mode sound device fed from the game
// loop (player, exported games, editor Play mode). The bug it fixes: the old feed kept a fixed ~71 ms queued, so any
// frame slower than that (under about 14 fps) let the sound card run dry and the sound came in bursts.
//
// Checked here:
//   * the lead: ~71 ms at 60 fps, enough for 200 ms frames at 5 fps, never more than the 0.5 s ceiling, and it comes
//     back down once frames are fast again;
//   * a simulated device with an exact clock: at 5 fps (200 ms frames) the queue never runs dry after the first slow
//     frame and never holds more than the ceiling; the old fixed lead does run dry in the same simulation;
//   * 60 fps keeps the queue at about 71 ms; 16-bit mono and 6-channel devices get whole frames of the right size;
//   * the real null device (OKAY_AUDIO_DEVICE=null, drains at the real rate on its own thread) with real 200 ms sleeps.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Audio/AudioFeed.hpp"
#include "okay/Platform/Platform.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace okay;
namespace plat = okay::platform;

namespace {

void SetEnv(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1); else unsetenv(name);
#endif
}

/// A queue-mode device whose clock the test drives: Play(frames) takes that many frames off the front, like a sound card
/// would, and counts how many it wanted but did not have (an underrun).
class FakeDevice final : public plat::AudioDevice {
public:
    explicit FakeDevice(plat::AudioSpec s) : m_spec(s) {}
    const plat::AudioSpec& Spec() const override { return m_spec; }
    void Pause(bool) override {}
    bool Queue(const void* d, uint32_t n) override {
        const auto* b = static_cast<const uint8_t*>(d);
        m_q.insert(m_q.end(), b, b + n);
        lastQueuedBytes = n;
        return true;
    }
    uint32_t QueuedBytes() const override { return (uint32_t)m_q.size(); }
    void ClearQueued() override { m_q.clear(); }
    uint32_t Dequeue(void*, uint32_t) override { return 0; }

    int FrameBytes() const { return plat::BytesPerSample(m_spec.format) * m_spec.channels; }
    int QueuedFrames() const { return (int)m_q.size() / FrameBytes(); }
    /// Play `frames`; returns the frames that were missing (0 = no underrun).
    int Play(int frames) {
        const int have = QueuedFrames();
        const int take = std::min(have, frames);
        m_q.erase(m_q.begin(), m_q.begin() + (size_t)take * FrameBytes());
        return frames - take;
    }
    uint32_t lastQueuedBytes = 0;

private:
    plat::AudioSpec m_spec;
    std::vector<uint8_t> m_q;
};

plat::AudioSpec Spec(int freq, plat::SampleFormat f, int ch, int frames) {
    plat::AudioSpec s;
    s.freq = freq; s.format = f; s.channels = ch; s.frames = frames;
    return s;
}

struct SimResult { int underrunFrames = 0; int maxQueuedAfter = 0; int minQueuedAfter = 1 << 30; };

/// Run `count` frames of `dt` seconds through the feed on a fake device; underruns are counted from frame `warm` on.
SimResult Simulate(AudioFeed& feed, Scene& scene, FakeDevice& dev, double dt, int count, int warm, double& t) {
    SimResult r;
    const int rate = dev.Spec().freq;
    double owed = 0.0;
    for (int i = 0; i < count; ++i) {
        feed.Pump(scene, dev, t);
        r.maxQueuedAfter = std::max(r.maxQueuedAfter, dev.QueuedFrames());
        r.minQueuedAfter = std::min(r.minQueuedAfter, dev.QueuedFrames());
        // The frame takes dt; the sound card plays dt worth meanwhile.
        owed += dt * rate;
        const int play = (int)owed;
        owed -= play;
        const int missing = dev.Play(play);
        if (i >= warm) r.underrunFrames += missing;
        t += dt;
    }
    return r;
}

/// The old feed (fixed rate / 14 lead, at most 8192 frames a frame) in the same simulation, to show the test sees the bug.
int OldFeedUnderrun(int rate, double dt, int count) {
    int queued = 0, under = 0;
    double owed = 0.0;
    for (int i = 0; i < count; ++i) {
        const int n = std::min(rate / 14 - queued, 8192);
        if (n > 0) queued += n;
        owed += dt * rate;
        const int play = (int)owed;
        owed -= play;
        const int take = std::min(queued, play);
        queued -= take;
        if (i >= 1) under += play - take;
    }
    return under;
}

} // namespace

int main() {
    RUN_SUITE("audio_feed");
    AudioMixer::sampleRate = 48000;
    Scene scene;
    {
        auto* a = scene.CreateGameObject("tone")->AddComponent<AudioSource>();
        a->clip = AudioClip::Const(0.25f, 48000);
        a->loop = true;
        a->Play();
    }

    // ---- the lead ----
    {
        AudioFeed f;
        const int rate = 48000, period = 512;
        const int minFrames = (int)std::ceil(AudioFeed::kMinLeadSeconds * rate);
        CHECK(f.TargetFrames(rate, period) == minFrames);                  // nothing measured yet: the old ~71 ms
        for (int i = 0; i < 120; ++i) f.NoteFrame(1.0 / 60.0);
        CHECK(f.TargetFrames(rate, period) == minFrames);                  // 60 fps: still ~71 ms (latency unchanged)
        for (int i = 0; i < 5; ++i) f.NoteFrame(0.2);
        const int slow = f.TargetFrames(rate, period);
        CHECK(slow >= (int)(0.2 * rate) + period);                         // 5 fps: covers a whole frame plus a period
        CHECK(slow <= (int)std::ceil(AudioFeed::kMaxLeadSeconds * rate));
        f.NoteFrame(3.0);                                                  // a 3 s load hitch
        CHECK(f.TargetFrames(rate, period) == (int)std::ceil(AudioFeed::kMaxLeadSeconds * rate));   // capped
        for (int i = 0; i < 60 * 8; ++i) f.NoteFrame(1.0 / 60.0);          // 8 s of 60 fps
        CHECK(f.TargetFrames(rate, period) == minFrames);                  // back to low latency
        CHECK(f.FramesToAdd(minFrames + 100, rate, period) == 0);          // already full: nothing
        CHECK(f.FramesToAdd(-5, rate, period) == minFrames);               // nonsense counts are treated as empty
        f.NoteFrame(-1.0); f.NoteFrame(0.0);
        CHECK(f.TargetFrames(rate, period) == minFrames);                  // ignored
    }

    // ---- 5 fps on a simulated device: never dry, never over the ceiling ----
    {
        const int rate = 48000;
        FakeDevice dev(Spec(rate, plat::SampleFormat::F32, 2, 512));
        AudioFeed f;
        double t = 0.0;
        // Frame 0 knows nothing about the frame rate, so the first 200 ms frame gaps once; from then on it must not.
        const SimResult r = Simulate(f, scene, dev, 0.2, 50, 1, t);
        std::cout << "  5 fps: underrun frames after warm-up " << r.underrunFrames << ", queue after top-up "
                  << r.minQueuedAfter << ".." << r.maxQueuedAfter << " frames\n";
        CHECK(r.underrunFrames == 0);
        CHECK(r.maxQueuedAfter <= (int)std::ceil(AudioFeed::kMaxLeadSeconds * rate));
        CHECK(OldFeedUnderrun(rate, 0.2, 50) > 0);                         // the old fixed lead runs dry here
        std::cout << "  old feed at 5 fps: " << OldFeedUnderrun(rate, 0.2, 50) << " frames of silence\n";

        // Back to 60 fps: the lead falls back to ~71 ms within a few seconds and never runs dry on the way.
        const SimResult fast = Simulate(f, scene, dev, 1.0 / 60.0, 60 * 6, 0, t);
        CHECK(fast.underrunFrames == 0);
        const SimResult settled = Simulate(f, scene, dev, 1.0 / 60.0, 60, 0, t);
        CHECK(settled.underrunFrames == 0);
        CHECK(settled.maxQueuedAfter <= (int)std::ceil(AudioFeed::kMinLeadSeconds * rate));
        std::cout << "  60 fps after: queue after top-up up to " << settled.maxQueuedAfter << " frames ("
                  << 1000.0 * settled.maxQueuedAfter / rate << " ms)\n";
    }

    // ---- 60 fps from the start, with an occasional 120 ms frame: low latency, no gaps after the first spike ----
    {
        const int rate = 44100;
        FakeDevice dev(Spec(rate, plat::SampleFormat::F32, 2, 1024));
        AudioFeed f;
        double t = 0.0;
        const SimResult r = Simulate(f, scene, dev, 1.0 / 60.0, 120, 0, t);
        CHECK(r.underrunFrames == 0);
        CHECK(r.maxQueuedAfter <= (int)std::ceil(AudioFeed::kMinLeadSeconds * rate));
        Simulate(f, scene, dev, 0.12, 1, 0, t);                            // one spike (may gap: nothing warned of it)
        int under = 0;
        for (int k = 0; k < 3; ++k) {                                      // more spikes soon after: covered now
            under += Simulate(f, scene, dev, 1.0 / 60.0, 20, 0, t).underrunFrames;
            under += Simulate(f, scene, dev, 0.12, 1, 0, t).underrunFrames;
        }
        CHECK(under == 0);
    }

    // ---- 3 fps: slower than the ceiling allows; the queue still never passes it ----
    {
        const int rate = 48000;
        FakeDevice dev(Spec(rate, plat::SampleFormat::F32, 2, 512));
        AudioFeed f;
        double t = 0.0;
        const SimResult r = Simulate(f, scene, dev, 0.4, 20, 1, t);
        CHECK(r.underrunFrames == 0);                                      // 0.4 s frames still fit under 0.5 s
        CHECK(r.maxQueuedAfter <= (int)std::ceil(AudioFeed::kMaxLeadSeconds * rate));
    }

    // ---- other device formats: whole frames of the right size ----
    {
        FakeDevice mono(Spec(22050, plat::SampleFormat::S16, 1, 256));
        AudioFeed f;
        const int n = f.Pump(scene, mono, 0.0);
        CHECK(n == (int)std::ceil(AudioFeed::kMinLeadSeconds * 22050));
        CHECK(mono.lastQueuedBytes == (uint32_t)n * 2u);
        CHECK(mono.QueuedFrames() == n);
        FakeDevice six(Spec(48000, plat::SampleFormat::F32, 6, 512));
        AudioFeed g;
        const int m = g.Pump(scene, six, 0.0);
        CHECK(m > 0 && six.lastQueuedBytes == (uint32_t)m * 24u);
        CHECK(g.Pump(scene, six, 0.001) == 0 || six.QueuedFrames() <= g.TargetFrames(48000, 512));
    }

    // ---- the real null device, real time: 200 ms frames ----
    {
        SetEnv("OKAY_AUDIO_DEVICE", "null");
        plat::Backend* b = plat::Default();
        CHECK(b != nullptr);
        if (b) b->Init(plat::InitFlags{false, true, false});
        plat::AudioSpec want = Spec(48000, plat::SampleFormat::F32, 2, 512), got;
        std::unique_ptr<plat::AudioDevice> dev = b ? b->OpenAudio(want, false, nullptr, &got) : nullptr;
        CHECK(dev != nullptr);
        if (dev) {
            const int rate = got.freq, frameBytes = 4 * got.channels;
            dev->Pause(false);
            AudioFeed f;
            int dry = 0, maxAfter = 0;
            for (int i = 0; i < 10; ++i) {
                const int before = (int)(dev->QueuedBytes() / (uint32_t)frameBytes);
                if (i >= 2 && before == 0) ++dry;                          // ran dry during the last frame
                f.Pump(scene, *dev);
                maxAfter = std::max(maxAfter, (int)(dev->QueuedBytes() / (uint32_t)frameBytes));
                plat::DelayMs(200);
            }
            std::cout << "  null device, 5 fps: dry frames " << dry << ", most queued " << maxAfter << " frames ("
                      << 1000.0 * maxAfter / rate << " ms)\n";
            CHECK(dry == 0);
            CHECK(maxAfter <= (int)std::ceil(AudioFeed::kMaxLeadSeconds * rate));
            // 60 fps for 4 s: the lead falls back to about 71 ms.
            int lateMax = 0;
            for (int i = 0; i < 240; ++i) {
                f.Pump(scene, *dev);
                if (i >= 180) lateMax = std::max(lateMax, (int)(dev->QueuedBytes() / (uint32_t)frameBytes));
                plat::DelayMs(16);
            }
            std::cout << "  null device, 60 fps after: most queued " << lateMax << " frames (" << 1000.0 * lateMax / rate
                      << " ms)\n";
            // Busy CI machines oversleep, which raises the measured frame time; allow up to 150 ms.
            CHECK(lateMax <= (int)(0.15 * rate));
        }
        SetEnv("OKAY_AUDIO_DEVICE", nullptr);
    }

    TEST_MAIN_RESULT();
}
