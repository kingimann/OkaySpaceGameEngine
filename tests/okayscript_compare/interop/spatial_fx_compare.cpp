// The engine's distance, motion and room effects (engine/src/Audio/SpatialFx.cpp: PresetSettings, ReverbPresetName,
// RoomReverb, DopplerRatio, DistanceLowPassHz, OcclusionAttenuation) against their OkayScript port
// (okayscript/engine/audio/spatial_fx.okay through spatial_fx_c.okay, compiled with `okayscript build --emit obj` and
// linked here). Random velocities, directions, scales and speeds of sound (with zeros, NaNs, infinities and speeds past
// the speed of sound), random distances and ranges (empty and reversed ranges too), occlusion settings, and reverbs at
// many output rates (in range, below 8 kHz and above 192 kHz) with random settings (NaN and out-of-range ones too) fed
// noise, impulses, silence, NaN, infinities and huge values in blocks: every output sample, the silence flag, the decay
// time and the line lengths must be the same bits. With OKAY_INTEROP_TIMING=1 it also times the reverb on both sides.
// Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Audio/SpatialFx.cpp"   // the effects (Mathf.hpp and Vec3.hpp besides the standard library)

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using okay::OcclusionTone;
using okay::ReverbSettings;
using okay::RoomReverb;
using okay::Vec3;

extern "C" {
OKAY_C ReverbSettings okay_spatialfx_preset_settings(int32_t preset);
OKAY_C uint64_t okay_spatialfx_preset_name(int32_t preset, char* buf, uint64_t cap);
OKAY_C uint64_t okay_spatialfx_reverb_create();
OKAY_C void okay_spatialfx_reverb_destroy(uint64_t h);
OKAY_C void okay_spatialfx_reverb_prepare(uint64_t h, int32_t rate);
OKAY_C void okay_spatialfx_reverb_clear(uint64_t h);
OKAY_C void okay_spatialfx_reverb_configure(uint64_t h, ReverbSettings s);
OKAY_C void okay_spatialfx_reverb_begin_block(uint64_t h);
OKAY_C void okay_spatialfx_reverb_process(uint64_t h, float in, float* left, float* right);
OKAY_C void okay_spatialfx_reverb_process_block(uint64_t h, const float* in, uint64_t n, float* outLR, uint64_t room);
OKAY_C bool okay_spatialfx_reverb_silent(uint64_t h);
OKAY_C int32_t okay_spatialfx_reverb_rate(uint64_t h);
OKAY_C float okay_spatialfx_reverb_decay_seconds(uint64_t h);
OKAY_C int32_t okay_spatialfx_reverb_line_length(uint64_t h, int32_t i);
OKAY_C float okay_spatialfx_doppler_ratio(Vec3 listenerVel, Vec3 sourceVel, Vec3 dir, float scale, float speedOfSound);
OKAY_C float okay_spatialfx_distance_low_pass_hz(float d, float minD, float maxD, float distantHz, bool on, float openHz);
OKAY_C OcclusionTone okay_spatialfx_occlusion(bool blocked, float blockedVolume, float blockedHz, float openHz);
}

namespace {

InputRandom rnd(0x5EA7F00D2468ACEULL);

float Range(float lo, float hi) { return lo + (hi - lo) * float(rnd.Below(1u << 20)) / float(1u << 20); }

const float kInf = std::numeric_limits<float>::infinity();
const float kNaN = std::numeric_limits<float>::quiet_NaN();

// A float that is usually ordinary and sometimes one of the awkward values.
float Odd(float lo, float hi) {
    switch (rnd.Below(40)) {
    case 0: return kNaN;
    case 1: return kInf;
    case 2: return -kInf;
    case 3: return 0.0f;
    case 4: return -0.0f;
    case 5: return 1e30f;
    case 6: return -1e30f;
    default: return Range(lo, hi);
    }
}

Vec3 RandomVec(float lo, float hi) { return {Odd(lo, hi), Odd(lo, hi), Odd(lo, hi)}; }

Vec3 RandomDir() {
    Vec3 d{Range(-1, 1), Range(-1, 1), Range(-1, 1)};
    const float m = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (m > 1e-6f) d = {d.x / m, d.y / m, d.z / m};
    return d;
}

bool SameSettings(const ReverbSettings& a, const ReverbSettings& b, int i) {
    bool ok = SameBits(a.room, b.room, "preset room", i);
    ok = SameBits(a.damp, b.damp, "preset damp", i) && ok;
    ok = SameBits(a.wet, b.wet, "preset wet", i) && ok;
    return SameBits(a.width, b.width, "preset width", i) && ok;
}

void ComparePresets() {
    int bad = 0, n = 0;
    const int presets[] = {-5, -1, 0, 1, 2, 3, 4, 99};
    for (int p : presets) {
        if (!SameSettings(okay::PresetSettings((okay::ReverbPreset)p), okay_spatialfx_preset_settings(p), p)) ++bad;
        char buf[32] = {};
        const uint64_t len = okay_spatialfx_preset_name(p, buf, sizeof buf);
        const std::string mine(buf, size_t(len < sizeof buf ? len : sizeof buf));
        if (mine != okay::ReverbPresetName((okay::ReverbPreset)p)) {
            ++bad;
            std::printf("  preset name %d: C++ \"%s\", OkayScript \"%s\"\n", p, okay::ReverbPresetName((okay::ReverbPreset)p),
                        mine.c_str());
        }
        ++n;
    }
    ReportCount("presets", n, bad);
}

void CompareDoppler() {
    int bad = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const Vec3 lv = RandomVec(-400, 400), sv = RandomVec(-400, 400);
        const Vec3 dir = rnd.Below(20) == 0 ? RandomVec(-2, 2) : RandomDir();
        float scale = rnd.Below(10) == 0 ? Odd(-1, 1) : Range(0, 3);
        if (rnd.Below(20) == 0) scale = 1e-7f;
        float c = rnd.Below(4) == 0 ? Odd(-10, 1000) : okay::kSpeedOfSound;
        if (rnd.Below(30) == 0) c = 1.0f;
        if (!SameFloat(okay::DopplerRatio(lv, sv, dir, scale, c), okay_spatialfx_doppler_ratio(lv, sv, dir, scale, c),
                       "doppler", i))
            ++bad;
    }
    ReportCount("doppler ratio", n, bad);
}

void CompareLowPass() {
    int bad = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const float minD = rnd.Below(10) == 0 ? Odd(-5, 50) : Range(0, 10);
        const float maxD = rnd.Below(10) == 0 ? minD + Range(-1e-4f, 2e-4f) : (rnd.Below(10) == 0 ? Odd(-5, 50) : minD + Range(0, 60));
        const float d = rnd.Below(10) == 0 ? Odd(-10, 100) : Range(0, 80);
        const float distantHz = rnd.Below(10) == 0 ? Odd(-100, 30000) : Range(5, 8000);
        const bool on = rnd.Below(5) != 0;
        const float openHz = rnd.Below(4) == 0 ? Odd(10, 30000) : 22000.0f;
        if (!SameFloat(okay::DistanceLowPassHz(d, minD, maxD, distantHz, on, openHz),
                       okay_spatialfx_distance_low_pass_hz(d, minD, maxD, distantHz, on, openHz), "low pass", i))
            ++bad;
    }
    ReportCount("distance low pass", n, bad);
}

void CompareOcclusion() {
    int bad = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const bool blocked = rnd.Below(3) != 0;
        const float vol = Odd(-1, 2), hz = Odd(-100, 30000), open = rnd.Below(3) == 0 ? Odd(0, 30000) : 22000.0f;
        const OcclusionTone a = okay::OcclusionAttenuation(blocked, vol, hz, open);
        const OcclusionTone b = okay_spatialfx_occlusion(blocked, vol, hz, open);
        bool ok = SameFloat(a.volume, b.volume, "occlusion volume", i);
        ok = SameFloat(a.lowPassHz, b.lowPassHz, "occlusion cutoff", i) && ok;
        if (!ok) ++bad;
    }
    ReportCount("occlusion", n, bad);
}

ReverbSettings RandomSettings() {
    if (rnd.Below(4) == 0) return okay::PresetSettings((okay::ReverbPreset)rnd.Below(4));
    ReverbSettings s;
    s.room = rnd.Below(15) == 0 ? Odd(-1, 2) : Range(0, 1);
    s.damp = rnd.Below(15) == 0 ? Odd(-1, 2) : Range(0, 1);
    s.wet = rnd.Below(15) == 0 ? Odd(-1, 2) : Range(0, 1);
    s.width = rnd.Below(15) == 0 ? Odd(-1, 2) : Range(0, 1);
    return s;
}

// One block of input: noise, an impulse, silence, or now and then a NaN, an infinity or a huge sample.
std::vector<float> RandomBlock(int frames) {
    std::vector<float> in(size_t(frames), 0.0f);
    const unsigned kind = rnd.Below(10);
    for (int i = 0; i < frames; ++i) {
        if (kind <= 4) in[size_t(i)] = Range(-1, 1);
        else if (kind == 5 && i == 0) in[0] = 1.0f;
        else if (kind == 6) in[size_t(i)] = Range(-1, 1) * 1e-30f;   // tiny: the denormal snaps
        if (kind == 7 && rnd.Below(64) == 0) in[size_t(i)] = Odd(-1e38f, 1e38f);
    }
    return in;
}

void CompareReverb() {
    int bad = 0, samples = 0, checks = 0, nonzero = 0;
    const int rates[] = {44100, 48000, 8000, 22050, 96000, 192000, 7000, 250000, 11025, 32000, 0, -5};
    for (int round = 0; round < 60; ++round) {
        RoomReverb cpp;
        const uint64_t h = okay_spatialfx_reverb_create();
        // Now and then use it before Prepare (Process prepares at 44100), or configure first.
        const unsigned start = rnd.Below(4);
        if (start == 1) {
            const ReverbSettings s = RandomSettings();
            cpp.Configure(s);
            okay_spatialfx_reverb_configure(h, s);
        }
        if (start != 0) {
            const int rate = round < 12 ? rates[round] : (rnd.Below(3) == 0 ? rates[rnd.Below(12)] : int(rnd.Below(200000)));
            cpp.Prepare(rate);
            okay_spatialfx_reverb_prepare(h, rate);
        }
        for (int block = 0; block < 40; ++block) {
            switch (rnd.Below(12)) {
            case 0: cpp.Clear(); okay_spatialfx_reverb_clear(h); break;
            case 1: {
                const int rate = rates[rnd.Below(12)];
                cpp.Prepare(rate);
                okay_spatialfx_reverb_prepare(h, rate);
                break;
            }
            case 2: case 3: case 4: {
                const ReverbSettings s = RandomSettings();
                cpp.Configure(s);
                okay_spatialfx_reverb_configure(h, s);
                break;
            }
            default: break;
            }
            const int frames = int(rnd.Below(600));
            const std::vector<float> in = RandomBlock(frames);
            std::vector<float> a(size_t(2 * frames)), b(size_t(2 * frames));
            cpp.BeginBlock();
            for (int i = 0; i < frames; ++i) cpp.Process(in[size_t(i)], a[size_t(2 * i)], a[size_t(2 * i + 1)]);
            if (rnd.Below(2) == 0) {
                okay_spatialfx_reverb_process_block(h, in.data(), uint64_t(frames), b.data(), uint64_t(2 * frames));
            } else {
                okay_spatialfx_reverb_begin_block(h);
                for (int i = 0; i < frames; ++i) okay_spatialfx_reverb_process(h, in[size_t(i)], &b[size_t(2 * i)], &b[size_t(2 * i + 1)]);
            }
            bool ok = true;
            for (int i = 0; i < 2 * frames; ++i) {
                ok = SameBits(a[size_t(i)], b[size_t(i)], "reverb sample", samples + i) && ok;
                if (a[size_t(i)] != 0.0f) ++nonzero;
            }
            samples += 2 * frames;
            if (cpp.Silent() != okay_spatialfx_reverb_silent(h)) {
                ok = false;
                std::printf("  reverb silent, round %d block %d: C++ %d, OkayScript %d\n", round, block, cpp.Silent(),
                            okay_spatialfx_reverb_silent(h));
            }
            ok = SameBits(cpp.DecaySeconds(), okay_spatialfx_reverb_decay_seconds(h), "reverb decay", round) && ok;
            if (cpp.Rate() != okay_spatialfx_reverb_rate(h)) {
                ok = false;
                std::printf("  reverb rate, round %d: C++ %d, OkayScript %d\n", round, cpp.Rate(), okay_spatialfx_reverb_rate(h));
            }
            for (int i = -1; i <= RoomReverb::kLines; ++i)
                if (cpp.LineLength(i) != okay_spatialfx_reverb_line_length(h, i)) {
                    ok = false;
                    std::printf("  line %d length, round %d: C++ %d, OkayScript %d\n", i, round, cpp.LineLength(i),
                                okay_spatialfx_reverb_line_length(h, i));
                }
            ++checks;
            if (!ok) ++bad;
        }
        okay_spatialfx_reverb_destroy(h);
    }
    std::printf("reverb: %d output samples (%d not zero) in %d blocks compared, %d blocks differ\n", samples, nonzero, checks,
                bad);
    DifferTotal() += bad;
}

void TimeReverb() {
    const int frames = 48000;
    std::vector<float> in(static_cast<size_t>(frames));
    for (float& v : in) v = Range(-1, 1);
    std::vector<float> a(size_t(2 * frames)), b(size_t(2 * frames));
    RoomReverb cpp;
    cpp.Prepare(48000);
    cpp.Configure(okay::PresetSettings(okay::ReverbPreset::Hall));
    const uint64_t h = okay_spatialfx_reverb_create();
    okay_spatialfx_reverb_prepare(h, 48000);
    okay_spatialfx_reverb_configure(h, okay::PresetSettings(okay::ReverbPreset::Hall));
    const double tc = BestSeconds([&] {
        cpp.BeginBlock();
        for (int i = 0; i < frames; ++i) cpp.Process(in[size_t(i)], a[size_t(2 * i)], a[size_t(2 * i + 1)]);
    });
    const double to = BestSeconds([&] {
        okay_spatialfx_reverb_process_block(h, in.data(), uint64_t(frames), b.data(), uint64_t(2 * frames));
    });
    okay_spatialfx_reverb_destroy(h);
    TimingLine("reverb", tc, to, frames, "sample");
}

} // namespace

int main() {
    ComparePresets();
    CompareDoppler();
    CompareLowPass();
    CompareOcclusion();
    CompareReverb();
    if (TimingWanted()) TimeReverb();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
