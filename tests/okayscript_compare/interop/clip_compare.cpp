// The engine's audio clip conversions (engine/src/Audio/AudioClip.cpp and AudioClip.hpp, included here) against their
// OkayScript port (okayscript/engine/audio/clip.okay through clip_c.okay): the channel rule, the mono downmix,
// FrameCount, Duration, Downmixed, FromChannels, Resampled, the generators Sine, Square, Noise, Silence and Const, and
// the file SaveWAV writes (the C++ writes it to a temporary file, read back and compared byte for byte). Random clips of
// 0 to 8 channels (negative counts too), odd rates (0, negative, very high), and samples that are now and then NaN,
// infinite, zero of either sign or out of [-1, 1]. Every float must be the same bits, every count and byte the same.
//
// One exception, checked rather than ignored: Sine calls the C library's sinf (through Mathf::Sin), which is not
// required to be correctly rounded, while okay.math's Sin on a float is computed in double and rounded once. When the
// two differ, the sample is recomputed with (float)sin((double)x); if that gives OkayScript's answer, the difference is
// the C library's rounding and is counted apart (printed only with OKAY_INTEROP_TIMING=1, because it depends on the
// build machine's C library). Any other difference fails. SaveWAV is not given NaN samples: the C++ converts the
// clamped sample to a 16-bit integer, and a NaN there has no defined value. With OKAY_INTEROP_TIMING=1 it also times
// Resampled on both sides. Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Audio/WavDecoder.cpp"   // AudioClip::LoadWAV calls it (not used here; standard library only)
#include "../../../engine/src/Audio/AudioClip.cpp"    // the conversions

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

struct ClipInfo {
    int32_t sampleRate, channels;
};

extern "C" {
OKAY_C int32_t okay_clip_kept_channels(int32_t fileChannels, bool downmix);
OKAY_C void okay_clip_downmix_to_mono(const float* in, uint64_t n, uint64_t frames, int32_t channels, float* out,
                                      uint64_t room);
OKAY_C uint64_t okay_clip_frame_count(const float* s, uint64_t n, int32_t rate, int32_t channels);
OKAY_C float okay_clip_duration(const float* s, uint64_t n, int32_t rate, int32_t channels);
OKAY_C uint64_t okay_clip_downmixed(const float* s, uint64_t n, int32_t rate, int32_t channels, float* out,
                                    uint64_t room, ClipInfo* info);
OKAY_C uint64_t okay_clip_resampled(const float* s, uint64_t n, int32_t rate, int32_t channels, int32_t newRate,
                                    float* out, uint64_t room, ClipInfo* info);
OKAY_C uint64_t okay_clip_from_channels(const float* l, uint64_t nl, const float* r, uint64_t nr, int32_t rate,
                                        float* out, uint64_t room, ClipInfo* info);
OKAY_C uint64_t okay_clip_sine(float freq, float seconds, float amplitude, int32_t rate, float* out, uint64_t room,
                               ClipInfo* info);
OKAY_C uint64_t okay_clip_square(float freq, float seconds, float amplitude, int32_t rate, float* out, uint64_t room,
                                 ClipInfo* info);
OKAY_C uint64_t okay_clip_noise(float seconds, float amplitude, uint64_t seed, int32_t rate, float* out, uint64_t room,
                                ClipInfo* info);
OKAY_C uint64_t okay_clip_silence(float seconds, int32_t rate, float* out, uint64_t room, ClipInfo* info);
OKAY_C uint64_t okay_clip_const(float value, int32_t count, int32_t rate, float* out, uint64_t room, ClipInfo* info);
OKAY_C uint64_t okay_clip_wav_bytes(const float* s, uint64_t n, int32_t rate, int32_t channels, uint8_t* out,
                                    uint64_t room);
}

namespace {

InputRandom rnd(0xC11B5EEDULL);
int libmRounding = 0;   // Sine samples that are the C library's sinf rounding (see the top)

float Range(float lo, float hi) { return RandomRange(rnd, lo, hi); }

// A sample: usually in [-1.2, 1.2], now and then NaN, an infinity, a zero of either sign or 7.5 (out of range).
float Sample(bool nanToo) {
    for (;;) {
        const float v = RandomOdd(rnd, -1.2f, 1.2f, 7.5f, true);
        if (nanToo || v == v) return v;
    }
}
std::vector<float> Samples(size_t n, bool nanToo) {
    std::vector<float> s(n);
    for (auto& v : s) v = Sample(nanToo);
    return s;
}
int Channels() {
    const uint32_t pick = rnd.Below(20);
    if (pick == 0) return -int(rnd.Below(3));            // 0, -1, -2
    if (pick == 1) return 3 + int(rnd.Below(6));         // 3 .. 8
    return 1 + int(rnd.Below(2));
}
int Rate() {
    static const int common[] = {8000, 11025, 16000, 22050, 32000, 44100, 48000, 96000, 192000};
    const uint32_t pick = rnd.Below(20);
    if (pick == 0) return -int(rnd.Below(50000));
    if (pick == 1) return 0;
    if (pick == 2) return 1 + int(rnd.Below(400000));
    return common[rnd.Below(9)];
}

// The C++ clip and the port's answer (its samples, rate and channels) must match.
bool SameClip(const okay::AudioClip& c, const std::vector<float>& s, const ClipInfo& info, const char* name, int i) {
    static int shown = 0;
    if (c.sampleRate != info.sampleRate || c.channels != info.channels || c.samples.size() != s.size()) {
        if (shown++ < 10)
            std::printf("  %s #%d: C++ %d Hz %d ch %zu samples, OkayScript %d Hz %d ch %zu samples\n", name, i,
                        c.sampleRate, c.channels, c.samples.size(), info.sampleRate, info.channels, s.size());
        return false;
    }
    return SameSamples(c.samples.data(), s.data(), s.size(), name);
}

// A port call that makes a clip: asked once with no room (the size), then into a vector.
template <class Call>
std::vector<float> Ask(Call call, ClipInfo& info) {
    const uint64_t n = call(nullptr, uint64_t(0), &info);
    std::vector<float> s = std::vector<float>(size_t(n));
    call(s.data(), uint64_t(s.size()), &info);
    return s;
}

void CompareKeptChannels() {
    int bad = 0, n = 0;
    for (int ch = -3; ch <= 10; ++ch)
        for (int d = 0; d < 2; ++d) {
            ++n;
            if (okay::audio_detail::KeptChannels(ch, d != 0) != okay_clip_kept_channels(ch, d != 0)) {
                std::printf("  kept channels %d %d differ\n", ch, d);
                ++bad;
            }
        }
    ReportCount("kept channels", n, bad);
}

void CompareDownmix() {
    int bad = 0;
    const int n = 20000;
    for (int i = 0; i < n; ++i) {
        const uint32_t pickCh = rnd.Below(10);
        const uint32_t chDraw = rnd.Below(8);
        const int ch = pickCh == 0 ? -int(chDraw % 2) : 1 + int(chDraw);
        const size_t frames = rnd.Below(200);
        const size_t per = size_t(ch > 1 ? ch : 1);
        const std::vector<float> in = Samples(frames * per, true);
        std::vector<float> a(frames), b(frames);
        okay::audio_detail::DownmixToMono(in.data(), frames, ch, a.data());
        okay_clip_downmix_to_mono(in.data(), in.size(), frames, ch, b.data(), b.size());
        if (!SameSamples(a.data(), b.data(), frames, "downmix sample")) ++bad;
    }
    ReportCount("downmix to mono", n, bad);
}

okay::AudioClip RandomClip(size_t maxFrames, bool nanToo) {
    okay::AudioClip c;
    c.sampleRate = Rate();
    c.channels = Channels();
    const size_t per = size_t(c.channels > 0 ? c.channels : 1);
    size_t count = size_t(rnd.Below(uint32_t(maxFrames))) * per;
    if (rnd.Below(10) == 0) count += rnd.Below(uint32_t(per));   // not a whole number of frames
    c.samples = Samples(count, nanToo);
    return c;
}

void CompareClipFunctions() {
    int bad = 0;
    const int n = 20000;
    for (int i = 0; i < n; ++i) {
        const okay::AudioClip c = RandomClip(300, true);
        const float* s = c.samples.data();
        const uint64_t ns = c.samples.size();
        bool ok = true;
        if (c.FrameCount() != okay_clip_frame_count(s, ns, c.sampleRate, c.channels)) {
            std::printf("  frame count #%d differs\n", i);
            ok = false;
        }
        ok = SameBits(c.Duration(), okay_clip_duration(s, ns, c.sampleRate, c.channels), "duration", i) && ok;
        ClipInfo info{};
        std::vector<float> m = Ask([&](float* o, uint64_t room, ClipInfo* in) {
            return okay_clip_downmixed(s, ns, c.sampleRate, c.channels, o, room, in);
        }, info);
        ok = SameClip(c.Downmixed(), m, info, "downmixed", i) && ok;
        const std::vector<float> left = Samples(rnd.Below(200), true);
        const std::vector<float> right = Samples(rnd.Below(200), true);
        const int rate = Rate();
        std::vector<float> st = Ask([&](float* o, uint64_t room, ClipInfo* in) {
            return okay_clip_from_channels(left.data(), left.size(), right.data(), right.size(), rate, o, room, in);
        }, info);
        ok = SameClip(okay::AudioClip::FromChannels(left, right, rate), st, info, "from channels", i) && ok;
        if (!ok) ++bad;
    }
    ReportCount("frame count, duration, downmixed, from channels", n, bad);
}

int NewRate(int rate) {
    const uint32_t pick = rnd.Below(10);
    if (pick == 0) return rate;
    if (pick == 1) return rate + int(rnd.Below(3)) - 1;
    return Rate();
}

void CompareResampled() {
    int bad = 0;
    long long samples = 0;
    const int n = 6000;
    for (int i = 0; i < n; ++i) {
        const uint32_t longOne = rnd.Below(10);
        const okay::AudioClip c = RandomClip(longOne == 0 ? 20000 : 2000, true);
        const int newRate = NewRate(c.sampleRate);
        ClipInfo info{};
        std::vector<float> r = Ask([&](float* o, uint64_t room, ClipInfo* in) {
            return okay_clip_resampled(c.samples.data(), c.samples.size(), c.sampleRate, c.channels, newRate, o, room,
                                       in);
        }, info);
        if (!SameClip(c.Resampled(newRate), r, info, "resampled", i)) ++bad;
        samples += (long long)r.size();
    }
    std::printf("resampled: %d clips (%lld samples), %d differ\n", n, samples, bad);
    DifferTotal() += bad;
}

// Sine with the C library's sinf replaced by a once-rounded sin, the C++ expression otherwise.
float SineCR(float freq, int i, int rate, float amplitude) {
    return amplitude * (float)std::sin((double)(2.0f * okay::Mathf::PI * freq * i / rate));
}

int GenRate() {
    static const int common[] = {8000, 11025, 22050, 44100, 48000, 96000};
    return rnd.Below(5) == 0 ? 1 + int(rnd.Below(200000)) : common[rnd.Below(6)];
}

void CompareGenerators() {
    int bad = 0;
    long long samples = 0;
    const int n = 3000;
    for (int i = 0; i < n; ++i) {
        const int rate = GenRate();
        const uint32_t pickSeconds = rnd.Below(40);
        const float secondsDraw = Range(0.0f, pickSeconds < 4 ? 0.25f : 0.02f);
        const float seconds = pickSeconds == 0 ? 0.0f : secondsDraw;
        const uint32_t pickFreq = rnd.Below(10);
        const float freq = pickFreq == 0 ? Range(-30000.0f, 30000.0f) : Range(0.0f, 12000.0f);
        const uint32_t pickAmplitude = rnd.Below(10);
        const float amplitude = pickAmplitude == 0 ? Range(-4.0f, 4.0f) : Range(0.0f, 1.0f);
        bool ok = true;
        ClipInfo info{};
        // Sine: the same bits, or the C library's rounding (checked against the once-rounded value).
        const okay::AudioClip sine = okay::AudioClip::Sine(freq, seconds, amplitude, rate);
        std::vector<float> s = Ask([&](float* o, uint64_t room, ClipInfo* in) {
            return okay_clip_sine(freq, seconds, amplitude, rate, o, room, in);
        }, info);
        if (sine.sampleRate != info.sampleRate || sine.channels != info.channels || sine.samples.size() != s.size()) {
            std::printf("  sine #%d: shape differs\n", i);
            ok = false;
        } else {
            for (size_t k = 0; k < s.size(); ++k) {
                if (Bits(sine.samples[k]) == Bits(s[k])) continue;
                if (Bits(SineCR(freq, int(k), rate, amplitude)) == Bits(s[k])) { ++libmRounding; continue; }
                ok = SameBits(sine.samples[k], s[k], "sine sample", int(k)) && ok;
            }
        }
        samples += (long long)s.size();
        s = Ask([&](float* o, uint64_t room, ClipInfo* in) {
            return okay_clip_square(freq, seconds, amplitude, rate, o, room, in);
        }, info);
        ok = SameClip(okay::AudioClip::Square(freq, seconds, amplitude, rate), s, info, "square", i) && ok;
        samples += (long long)s.size();
        // Noise: any 64-bit seed; amplitudes that are now and then NaN, infinite, zero or near the float limit (the
        // span then overflows and Range works in double).
        const uint32_t pickSeed = rnd.Below(10);
        const uint64_t seedDraw = rnd.Next();
        const uint64_t seed = pickSeed == 0 ? seedDraw % 3 : seedDraw;
        // A few tiny (subnormal) amplitudes: there `min + Value() * span` often rounds up to `max`, which Range moves
        // one float below it.
        const uint32_t pickAmp = rnd.Below(10);
        const uint32_t tinyBits = 1 + rnd.Below(1000);
        float tiny = 0.0f;
        std::memcpy(&tiny, &tinyBits, sizeof tiny);
        const float noiseAmp = pickAmp == 0 ? RandomOdd(rnd, 0.0f, 1.0f, std::numeric_limits<float>::max(), true)
                                            : (pickAmp == 1 ? Range(1e37f, 3e38f) : (pickAmp == 2 ? tiny : amplitude));
        s = Ask([&](float* o, uint64_t room, ClipInfo* in) {
            return okay_clip_noise(seconds, noiseAmp, seed, rate, o, room, in);
        }, info);
        ok = SameClip(okay::AudioClip::Noise(seconds, noiseAmp, seed, rate), s, info, "noise", i) && ok;
        samples += (long long)s.size();
        s = Ask([&](float* o, uint64_t room, ClipInfo* in) { return okay_clip_silence(seconds, rate, o, room, in); },
                info);
        ok = SameClip(okay::AudioClip::Silence(seconds, rate), s, info, "silence", i) && ok;
        const int count = int(rnd.Below(3000));
        const float value = Sample(true);
        s = Ask([&](float* o, uint64_t room, ClipInfo* in) { return okay_clip_const(value, count, rate, o, room, in); },
                info);
        ok = SameClip(okay::AudioClip::Const(value, count, rate), s, info, "const", i) && ok;
        if (!ok) ++bad;
    }
    std::printf("generators: %d each of sine, square, noise, silence and const (%lld samples), %d differ\n", n, samples,
                bad);
    DifferTotal() += bad;
}

// SaveWAV through a temporary file, against the port's bytes.
void CompareSaveWav() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path path = fs::temp_directory_path(ec) /
                          ("okay_clip_compare_" + std::to_string((unsigned long long)(uintptr_t)&ec ^ rnd.Next()) +
                           ".wav");
    int bad = 0;
    long long bytes = 0;
    const int n = 1500;
    for (int i = 0; i < n; ++i) {
        okay::AudioClip c = RandomClip(400, false);
        if (rnd.Below(20) == 0) c.channels = 65530 + int(rnd.Below(12));   // wraps in the 16-bit header fields
        if (!c.SaveWAV(path.string())) {
            std::printf("  SaveWAV could not write %s\n", path.string().c_str());
            ++bad;
            break;
        }
        std::ifstream in(path, std::ios::binary);
        const std::vector<unsigned char> a((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::vector<unsigned char> b(size_t(okay_clip_wav_bytes(c.samples.data(), c.samples.size(), c.sampleRate,
                                                                c.channels, nullptr, 0)));
        okay_clip_wav_bytes(c.samples.data(), c.samples.size(), c.sampleRate, c.channels, b.data(), b.size());
        bytes += (long long)b.size();
        if (a != b) {
            if (bad < 10) {
                size_t at = 0;
                while (at < a.size() && at < b.size() && a[at] == b[at]) ++at;
                std::printf("  wav #%d: %zu and %zu bytes, first difference at byte %zu\n", i, a.size(), b.size(), at);
            }
            ++bad;
        }
    }
    fs::remove(path, ec);
    std::printf("SaveWAV: %d files (%lld bytes), %d differ\n", n, bytes, bad);
    DifferTotal() += bad;
}

} // namespace

int main() {
    CompareKeptChannels();
    CompareDownmix();
    CompareClipFunctions();
    CompareResampled();
    CompareGenerators();
    CompareSaveWav();
    if (TimingWanted()) {
        std::fprintf(stderr, "C library sinf rounding differences (once-rounded value matched): %d\n", libmRounding);
        okay::AudioClip c = okay::AudioClip::Noise(2.0f, 0.5f, 7, 44100);
        c = okay::AudioClip::FromChannels(c.samples, c.samples, 44100);
        std::vector<float> o(size_t(c.FrameCount()) * 2 + 16);
        ClipInfo info{};
        const double cpp = BestSeconds([&] { (void)c.Resampled(48000); });
        const double okayS = BestSeconds([&] {
            okay_clip_resampled(c.samples.data(), c.samples.size(), 44100, 2, 48000, o.data(), o.size(), &info);
        });
        TimingLine("resample", cpp, okayS, double(c.samples.size()), "sample");
    }
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
