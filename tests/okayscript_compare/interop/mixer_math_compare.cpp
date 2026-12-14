// The audio mixer's arithmetic (engine/include/okay/Audio/MixerMath.hpp, what AudioMixer.cpp calls) against its
// OkayScript port (okayscript/engine/audio/mixer_math.okay through mixer_math_c.okay, compiled with
// `okayscript build --emit obj` and linked here): distance fades for every rolloff (empty, reversed and NaN ranges too),
// pan gains, motion velocity (teleports, no time), the music duck, interpolated frames and whole voices mixed at many
// steps (looping, running out, starting past the end; mono, stereo and more channels), the low-pass coefficient and
// filter, the occlusion follower, fade steps (NaNs too), the master gain with its peaks (NaNs and infinities among the
// samples) and the group names in any case. Every float must be the same bits, every flag and number the same.
//
// One exception, checked rather than ignored: the distance fade's logarithms and the low-pass and occlusion
// exponentials call the C library's logf and expf, which are not correctly rounded (glibc: within one unit in the last
// place; Microsoft's C library has its own errors), while okay.math's Log and Exp on a float are computed in double and
// rounded once. When the two answers differ, the case is recomputed with the C++ expression and (float)log((double)x)
// or (float)exp((double)x); if that gives OkayScript's answer, the difference is the C library's rounding, not the port,
// and is counted apart (printed only with OKAY_INTEROP_TIMING=1, because it depends on the build machine's C library).
// Any other difference fails. With OKAY_INTEROP_TIMING=1 it also times voice mixing on both sides. Our own code.
#include "c_abi.hpp"
#include "okay/Audio/MixerMath.hpp"

#include "compare_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using okay::Mathf;
using okay::Vec3;
namespace mm = okay::mixmath;

extern "C" {
OKAY_C float okay_mixmath_attenuation(float lo, float hi, int32_t rolloff, float dist);
OKAY_C void okay_mixmath_pan_gains(float pan, float* left, float* right);
OKAY_C Vec3 okay_mixmath_motion_velocity(Vec3 now, Vec3 then, float dt);
OKAY_C float okay_mixmath_duck_step(float duckGain, float target, float attack, float release, float dt);
OKAY_C void okay_mixmath_frame_at(const float* s, uint64_t ns, int32_t channels, double pos, uint64_t frames, float* l,
                                  float* r);
OKAY_C bool okay_mixmath_mix_voice(const float* s, uint64_t ns, uint64_t n, int32_t channels, double* pos, bool loop,
                                   float step, float gain, float* L, uint64_t nl, float* R, uint64_t nr, int32_t frames);
OKAY_C float okay_mixmath_low_pass_coefficient(float cutoff, int32_t outRate);
OKAY_C void okay_mixmath_one_pole(float a, float* y, float* buf, uint64_t n);
OKAY_C float okay_mixmath_occlusion_follow(float occlusion, bool blocked, float dt);
OKAY_C float okay_mixmath_fade_towards(float fade, float target, float step);
OKAY_C void okay_mixmath_master_out(float* out, uint64_t n, float gain, float* peakL, float* peakR);
OKAY_C int32_t okay_mixmath_group_from_name(const char* name, uint64_t n);
}

namespace {

InputRandom rnd(0xA0D10A11CE5ULL);

float Range(float lo, float hi) { return RandomRange(rnd, lo, hi); }
// A float that is usually ordinary and sometimes one of the awkward values.
float Odd(float lo, float hi) { return RandomOdd(rnd, lo, hi, 1e-5f, false); }

int libmRounding = 0;   // differences that are the C library's logf / expf rounding (see the top)

// A NaN in gives the default quiet NaN out, as okay.math's Log and Exp do: which NaN comes out of a C library's exp for a
// NaN (and its sign) is the library's and the processor's choice (on Windows and on ARM64 the C++ side ended with
// ffc00000 where okay.math gives 7fc00000; PR #1614), and IEEE 754 does not fix a NaN result's sign.
float CrLog(float x) { return x != x ? std::numeric_limits<float>::quiet_NaN() : (float)std::log((double)x); }
float CrExp(float x) { return x != x ? std::numeric_limits<float>::quiet_NaN() : (float)std::exp((double)x); }

// The C++ expressions with correctly rounded log and exp.
float AttenuationCR(float lo, float hi, int rolloff, float dist) {
    if (dist <= lo) return 1.0f;
    if (dist >= hi) return 0.0f;
    if (rolloff == 2 && lo > 1e-4f) return Mathf::Clamp(1.0f - CrLog(dist / lo) / CrLog(hi / lo), 0.0f, 1.0f);
    return mm::Attenuation(lo, hi, rolloff, dist);
}
float LowPassCR(float cutoff, int outRate) {
    const float fc = std::max(10.0f, cutoff);
    return 1.0f - CrExp(-2.0f * Mathf::PI * fc / (float)outRate);
}
float OcclusionCR(float occ, bool blocked, float dt) {
    const float target = blocked ? 1.0f : 0.0f;
    return occ + (target - occ) * (1.0f - CrExp(-dt / 0.05f));
}

// Same bits, or (for the functions that call logf or expf) the C library's rounding, counted apart.
bool SameOrLibm(float cpp, float okay, float cr, const char* name, int i) {
    if (Bits(cpp) == Bits(okay)) return true;
    if (Bits(cr) == Bits(okay)) { ++libmRounding; return true; }
    return SameBits(cpp, okay, name, i);
}

void CompareAttenuation() {
    int bad = 0;
    const int n = 300000;
    for (int i = 0; i < n; ++i) {
        const float lo = rnd.Below(10) == 0 ? Odd(-5, 20) : (rnd.Below(5) == 0 ? Range(0, 2e-4f) : Range(0, 10));
        const float hi = rnd.Below(10) == 0 ? Odd(-5, 50) : lo + (rnd.Below(10) == 0 ? Range(0, 2e-4f) : Range(0, 60));
        const float d = rnd.Below(10) == 0 ? Odd(-5, 100) : Range(lo - 1, hi + 1);
        const int rolloff = rnd.Below(10) == 0 ? int(rnd.Below(7)) - 2 : int(rnd.Below(3));
        if (!SameOrLibm(mm::Attenuation(lo, hi, rolloff, d), okay_mixmath_attenuation(lo, hi, rolloff, d),
                        AttenuationCR(lo, hi, rolloff, d), "attenuation", i))
            ++bad;
    }
    ReportCount("attenuation", n, bad);
}

void ComparePan() {
    int bad = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const float pan = rnd.Below(5) == 0 ? Odd(-3, 3) : Range(-1.2f, 1.2f);
        float a = 0, b = 0, c = 0, d = 0;
        mm::PanGains(pan, a, b);
        okay_mixmath_pan_gains(pan, &c, &d);
        bool ok = SameFloat(a, c, "pan left", i);
        ok = SameFloat(b, d, "pan right", i) && ok;
        if (!ok) ++bad;
    }
    ReportCount("pan gains", n, bad);
}

void CompareMotion() {
    int bad = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const Vec3 now{Range(-100, 100), Range(-100, 100), Range(-100, 100)};
        const float jump = rnd.Below(5) == 0 ? 50.0f : 2.0f;
        Vec3 then{now.x + Range(-jump, jump), now.y + Range(-jump, jump), now.z + Range(-jump, jump)};
        if (rnd.Below(20) == 0) then.x = Odd(-1e30f, 1e30f);
        const float dt = rnd.Below(10) == 0 ? Odd(-1, 1) : Range(0, 0.1f);
        if (!SameVec3(mm::MotionVelocity(now, then, dt), okay_mixmath_motion_velocity(now, then, dt), "velocity", i)) ++bad;
    }
    ReportCount("motion velocity", n, bad);
}

void CompareDuck() {
    int bad = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const float g = Odd(0, 1), t = Odd(0, 1), at = rnd.Below(6) == 0 ? Odd(-1, 1) : Range(0, 1),
                    re = rnd.Below(6) == 0 ? Odd(-1, 1) : Range(0, 2), dt = Odd(0, 0.1f);
        if (!SameFloat(mm::DuckStep(g, t, at, re, dt), okay_mixmath_duck_step(g, t, at, re, dt), "duck", i)) ++bad;
    }
    ReportCount("duck step", n, bad);
}

std::vector<float> RandomClip(int channels, size_t frames) {
    std::vector<float> s(frames * size_t(channels));
    for (float& v : s) v = Range(-1, 1);
    return s;
}

void CompareFrameAt() {
    int bad = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const int channels = 1 + int(rnd.Below(3));
        const size_t frames = 1 + rnd.Below(40);
        const std::vector<float> s = RandomClip(channels, frames);
        double pos = double(rnd.Below(1u << 20)) / double(1u << 20) * double(frames + 2);
        if (rnd.Below(10) == 0) pos = double(rnd.Below(unsigned(frames + 1)));   // on a frame exactly
        float a = 0, b = 0, c = 0, d = 0;
        mm::FrameAt(s.data(), channels, pos, frames, a, b);
        okay_mixmath_frame_at(s.data(), s.size(), channels, pos, frames, &c, &d);
        bool ok = SameBits(a, c, "frame left", i);
        ok = SameBits(b, d, "frame right", i) && ok;
        if (!ok) ++bad;
    }
    ReportCount("frame at", n, bad);
}

void CompareMixVoice() {
    int bad = 0, samples = 0;
    const int n = 20000;
    for (int i = 0; i < n; ++i) {
        const int channels = 1 + int(rnd.Below(3));
        const size_t frames = 1 + rnd.Below(rnd.Below(4) == 0 ? 5 : 3000);
        const std::vector<float> s = RandomClip(channels, frames);
        const bool loop = rnd.Below(2) == 0;
        float step;
        switch (rnd.Below(5)) {
        case 0: step = 1.0f; break;
        case 1: step = 44100.0f / 48000.0f; break;
        case 2: step = 22050.0f / 44100.0f * Range(0.5f, 2); break;
        default: step = Range(0.01f, 4); break;
        }
        const float gain = rnd.Below(10) == 0 ? Odd(-2, 2) : Range(0, 1);
        const int out = int(rnd.Below(1024));
        // One random draw per statement: the order of two calls in one expression is the compiler's choice (PR #1614).
        double p0;
        if (rnd.Below(6) == 0) {
            p0 = double(frames) + double(rnd.Below(5));
        } else {
            p0 = double(rnd.Below(unsigned(frames)));
            p0 += 0.25 * double(rnd.Below(4));
        }
        double pa = p0, pb = p0;
        std::vector<float> La(static_cast<size_t>(out)), Ra(static_cast<size_t>(out)), Lb(static_cast<size_t>(out)), Rb(static_cast<size_t>(out));
        for (int k = 0; k < out; ++k) La[size_t(k)] = Lb[size_t(k)] = Range(-0.1f, 0.1f);   // what other voices added
        const bool ra = mm::MixVoice(s.data(), frames, channels, pa, loop, step, gain, La.data(), Ra.data(), out);
        const bool rb = okay_mixmath_mix_voice(s.data(), s.size(), frames, channels, &pb, loop, step, gain, Lb.data(),
                                               Lb.size(), Rb.data(), Rb.size(), out);
        bool ok = ra == rb;
        if (!ok) std::printf("  mix voice #%d: C++ %d, OkayScript %d\n", i, ra, rb);
        uint64_t ba, bb;
        std::memcpy(&ba, &pa, 8);
        std::memcpy(&bb, &pb, 8);
        if (ba != bb) {
            ok = false;
            std::printf("  mix voice #%d position: C++ %.17g, OkayScript %.17g\n", i, pa, pb);
        }
        for (int k = 0; k < out; ++k) {
            ok = SameBits(La[size_t(k)], Lb[size_t(k)], "mix left", i) && ok;
            ok = SameBits(Ra[size_t(k)], Rb[size_t(k)], "mix right", i) && ok;
        }
        samples += 2 * out;
        if (!ok) ++bad;
    }
    std::printf("mix voice: %d voices (%d output samples) compared, %d differ\n", n, samples, bad);
    DifferTotal() += bad;
}

void CompareLowPass() {
    int bad = 0;
    const int n = 200000;
    const int rates[] = {44100, 48000, 22050, 8000, 96000, 192000, 11025, 1, 0};
    for (int i = 0; i < n; ++i) {
        const float cutoff = rnd.Below(10) == 0 ? Odd(-100, 30000) : Range(0, 22000);
        const int rate = rnd.Below(4) == 0 ? int(rnd.Below(200000)) : rates[rnd.Below(9)];
        if (!SameOrLibm(mm::LowPassCoefficient(cutoff, rate), okay_mixmath_low_pass_coefficient(cutoff, rate),
                        LowPassCR(cutoff, rate), "low pass coefficient", i))
            ++bad;
    }
    ReportCount("low pass coefficient", n, bad);
    bad = 0;
    int samples = 0;
    for (int i = 0; i < 5000; ++i) {
        const float a = rnd.Below(10) == 0 ? Odd(0, 1) : Range(0, 1);
        const int frames = int(rnd.Below(1024));
        std::vector<float> x(static_cast<size_t>(frames)), y(static_cast<size_t>(frames));
        for (int k = 0; k < frames; ++k) x[size_t(k)] = y[size_t(k)] = rnd.Below(200) == 0 ? Odd(-1, 1) : Range(-1, 1);
        float sa = Range(-1, 1), sb = sa;
        mm::OnePole(a, sa, x.data(), frames);
        okay_mixmath_one_pole(a, &sb, y.data(), y.size());
        bool ok = SameFloat(sa, sb, "one pole state", i);
        for (int k = 0; k < frames; ++k) ok = SameFloat(x[size_t(k)], y[size_t(k)], "one pole", i) && ok;
        samples += frames;
        if (!ok) ++bad;
    }
    std::printf("one pole: %d samples in 5000 buffers compared, %d differ\n", samples, bad);
    DifferTotal() += bad;
}

void CompareOcclusionAndFade() {
    int bad = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const float occ = rnd.Below(10) == 0 ? Odd(-1, 2) : Range(0, 1);
        const bool blocked = rnd.Below(2) == 0;
        const float dt = rnd.Below(10) == 0 ? Odd(-1, 1) : Range(0, 0.05f);
        if (!SameOrLibm(mm::OcclusionFollow(occ, blocked, dt), okay_mixmath_occlusion_follow(occ, blocked, dt),
                        OcclusionCR(occ, blocked, dt), "occlusion", i))
            ++bad;
    }
    ReportCount("occlusion follow", n, bad);
    bad = 0;
    for (int i = 0; i < n; ++i) {
        const float f = Odd(0, 1), t = rnd.Below(5) == 0 ? f : Odd(0, 1), st = rnd.Below(10) == 0 ? Odd(-1, 1) : Range(0, 0.01f);
        if (!SameFloat(mm::FadeTowards(f, t, st), okay_mixmath_fade_towards(f, t, st), "fade", i)) ++bad;
    }
    ReportCount("fade towards", n, bad);
}

void CompareMasterOut() {
    int bad = 0, samples = 0;
    for (int i = 0; i < 5000; ++i) {
        int n = 2 * int(rnd.Below(600));
        if (rnd.Below(10) == 0) n += 1;
        std::vector<float> a(static_cast<size_t>(n)), b;
        for (float& v : a) v = rnd.Below(100) == 0 ? Odd(-5, 5) : Range(-2, 2);
        b = a;
        const float gain = rnd.Below(10) == 0 ? Odd(0, 2) : Range(0, 1.5f);
        float pa[2] = {7, 7}, pl = 7, pr = 7;
        mm::MasterOut(a.data(), n, gain, pa);
        okay_mixmath_master_out(b.data(), b.size(), gain, &pl, &pr);
        bool ok = SameFloat(pa[0], pl, "peak left", i);
        ok = SameFloat(pa[1], pr, "peak right", i) && ok;
        for (int k = 0; k < n; ++k) ok = SameFloat(a[size_t(k)], b[size_t(k)], "master out", i) && ok;
        samples += n;
        if (!ok) ++bad;
    }
    std::printf("master out: %d samples in 5000 buffers compared, %d differ\n", samples, bad);
    DifferTotal() += bad;
}

void CompareGroups() {
    int bad = 0, n = 0;
    const char* names[] = {"SFX", "Music", "UI", "Voice", "sfx", "MUSIC", "ui", "vOiCe", "", "drums", "Musi", "Musicc",
                           "S F X", "voice ", "Ui", "sfX", "MuSiC", "VOICE", "\xC9tude", "M\xDCsic"};
    for (const char* name : names) {
        const int c = mm::GroupFromName(name);
        const int o = okay_mixmath_group_from_name(name, std::strlen(name));
        if (c != o) { ++bad; std::printf("  group \"%s\": C++ %d, OkayScript %d\n", name, c, o); }
        ++n;
    }
    for (int i = 0; i < 20000; ++i) {   // the four names with each letter's case flipped at random, or a letter changed
        std::string s = mm::GroupName(int(rnd.Below(4)));
        for (char& ch : s) {
            if (rnd.Below(2)) ch = char(std::isupper((unsigned char)ch) ? std::tolower((unsigned char)ch) : std::toupper((unsigned char)ch));
            if (rnd.Below(30) == 0) ch = char(32 + rnd.Below(224));
        }
        const int c = mm::GroupFromName(s.c_str());
        const int o = okay_mixmath_group_from_name(s.c_str(), std::strlen(s.c_str()));
        if (c != o) { if (bad++ < 10) std::printf("  group \"%s\": C++ %d, OkayScript %d\n", s.c_str(), c, o); }
        ++n;
    }
    ReportCount("group names", n, bad);
}

void TimeMix() {
    const std::vector<float> s = RandomClip(2, 48000);
    std::vector<float> L(1024), R(1024);
    const double tc = BestSeconds([&] {
        double pos = 0;
        for (int b = 0; b < 200; ++b) mm::MixVoice(s.data(), 48000, 2, pos, true, 0.918f, 0.5f, L.data(), R.data(), 1024);
    });
    const double to = BestSeconds([&] {
        double pos = 0;
        for (int b = 0; b < 200; ++b)
            okay_mixmath_mix_voice(s.data(), s.size(), 48000, 2, &pos, true, 0.918f, 0.5f, L.data(), 1024, R.data(), 1024, 1024);
    });
    TimingLine("mix voice", tc, to, 200.0 * 1024, "frame");
}

} // namespace

int main() {
    CompareAttenuation();
    ComparePan();
    CompareMotion();
    CompareDuck();
    CompareFrameAt();
    CompareMixVoice();
    CompareLowPass();
    CompareOcclusionAndFade();
    CompareMasterOut();
    CompareGroups();
    if (TimingWanted()) {
        std::fprintf(stderr, "C library logf/expf rounding differences (correctly rounded value matched): %d\n", libmRounding);
        TimeMix();
    }
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
