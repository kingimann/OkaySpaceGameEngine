#pragma once
// Shared by the comparative-port tests here (tests/okayscript_compare/interop, run by
// okayscript/native/tests/run_interop.sh) (noise_compare.cpp, vec3_compare.cpp, and the ports of design note 59:
// checksum_compare, base64_compare, bounds_compare, utf8_compare, rng_compare): a float's bits, the bit-for-bit check
// that prints the first 10 differences, a fixed pseudo-random sequence for inputs, the per-port count line and the
// timing of both sides. Our own code.
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

inline uint32_t Bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
// a and b (C++ and OkayScript) are the same bits; else the first 10 differences are printed.
inline bool SameBits(float a, float b, const char* name, int i) {
    if (Bits(a) == Bits(b)) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %.9g (%08x), OkayScript %.9g (%08x)\n", name, i, a, Bits(a), b, Bits(b));
    return false;
}

// The same bits, or with `nanSame` both a NaN (which operand's NaN an instruction keeps is not the source's choice).
inline bool SameFloat(float a, float b, const char* name, int i, bool nanSame = false) {
    if (nanSame && a != a && b != b) return true;
    return SameBits(a, b, name, i);
}
// Three floats x, y, z (okay::Vec3, or a struct laid out like it): all three are checked, so each difference prints.
template <class V>
bool SameVec3(const V& a, const V& b, const char* name, int i, bool nanSame = false) {
    bool ok = SameFloat(a.x, b.x, name, i, nanSame);
    ok = SameFloat(a.y, b.y, name, i, nanSame) && ok;
    return SameFloat(a.z, b.z, name, i, nanSame) && ok;
}

// Inputs: xorshift64* (Marsaglia's xorshift with a multiply at the end), a fixed sequence, so every run checks the same
// inputs. Each test makes its own with its own start.
struct InputRandom {
    uint64_t s;
    explicit InputRandom(uint64_t seed) : s(seed) {}
    uint64_t Next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545F4914F6CDD1DULL;
    }
    uint32_t Below(uint32_t n) { return uint32_t(Next() % n); }
};

// A float in [lo, hi) on a grid of 2^20 steps (the audio ports' tests: spatial_fx_compare, mixer_math_compare).
inline float RandomRange(InputRandom& r, float lo, float hi) {
    return lo + (hi - lo) * float(r.Below(1u << 20)) / float(1u << 20);
}
// Usually RandomRange(lo, hi); 1 time in 40 each a NaN, +inf, -inf, +0, -0 or `special`, and with `negativeToo`
// also -special.
inline float RandomOdd(InputRandom& r, float lo, float hi, float special, bool negativeToo) {
    switch (r.Below(40)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return std::numeric_limits<float>::infinity();
    case 2: return -std::numeric_limits<float>::infinity();
    case 3: return 0.0f;
    case 4: return -0.0f;
    case 5: return special;
    case 6: if (negativeToo) return -special; break;
    default: break;
    }
    return RandomRange(r, lo, hi);
}
// A float in lo..hi from the top 24 bits of the next number.
inline float RandIn(InputRandom& r, float lo, float hi) {
    return lo + (hi - lo) * float(r.Next() >> 40) / float(1u << 24);
}
// a and b are the same value: equal (a zero of either sign), or both a NaN; else the first 10 differences are printed.
inline bool SameValueShown(float a, float b, const char* name, int i) {
    if (a == b || (a != a && b != b)) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %.9g (%08x), OkayScript %.9g (%08x)\n", name, i, a, Bits(a), b, Bits(b));
    return false;
}
// The same for whole numbers (counts, indexes, flags): equal, else the first 10 differences are printed.
inline bool SameIntShown(long long a, long long b, const char* name, int i) {
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %lld, OkayScript %lld\n", name, i, a, b);
    return false;
}

// "name: N compared, M differ", and the total of differences for the last line.
inline int& DifferTotal() {
    static int total = 0;
    return total;
}
inline void ReportCount(const char* name, int compared, int bad) {
    std::printf("%s: %d compared, %d differ\n", name, compared, bad);
    DifferTotal() += bad;
}

// With OKAY_INTEROP_TIMING=1 the tests time both sides (to standard error, so the expected output stays fixed).
inline bool TimingWanted() {
    const char* t = std::getenv("OKAY_INTEROP_TIMING");
    return t && t[0] == '1';
}
// The best of 5 runs of f, in seconds.
template <class F>
double BestSeconds(F f) {
    double best = 1e30;
    for (int r = 0; r < 5; ++r) {
        auto t0 = std::chrono::steady_clock::now();
        f();
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (s < best) best = s;
    }
    return best;
}
// One timing line: the same work on both sides, `units` (calls or bytes) per run.
inline void TimingLine(const char* name, double cppSeconds, double okaySeconds, double units, const char* unit) {
    std::fprintf(stderr, "%-16s C++ %9.2f ns/%s  OkayScript %9.2f ns/%s  ratio %.2f\n", name, cppSeconds * 1e9 / units,
                 unit, okaySeconds * 1e9 / units, unit, okaySeconds / cppSeconds);
}
// One decoder result against another (the decompression ports: inflate, brotli). R has ok, why (std::string), out
// (a byte vector) and consumed; the first ten differences are printed.
template <class R>
bool SameDecode(const R& a, const R& b, const char* what, int i) {
    static int shown = 0;
    if (a.ok == b.ok && a.why == b.why && a.out == b.out && a.consumed == b.consumed) return true;
    if (shown++ < 10)
        std::printf("  %s #%d: C++ %s \"%s\" %zu bytes used %zu; OkayScript %s \"%s\" %zu bytes used %zu\n", what, i,
                    a.ok ? "ok" : "fail", a.why.c_str(), a.out.size(), size_t(a.consumed), b.ok ? "ok" : "fail",
                    b.why.c_str(), b.out.size(), size_t(b.consumed));
    return false;
}

// Every sample's bits, n of them (the audio decoder ports); all differences counted, the first ten printed by SameBits.
inline bool SameSamples(const float* a, const float* b, size_t n, const char* name) {
    bool ok = true;
    for (size_t k = 0; k < n; ++k) ok = SameBits(a[k], b[k], name, int(k)) && ok;
    return ok;
}
// One whole-file decode on both sides (the FLAC and MP3 ports): the C++ answer (success, error text, sample count)
// and the port's, which is asked twice: first with no room (for the size), then into `s`. The caller fills the fields
// and calls Start; Show prints the first ten differences of the program.
struct DecodeSides {
    bool okC = false;
    std::string err;            // the C++ error text
    size_t cppSamples = 0;
    int32_t code0 = 0, code = 0;   // the port's two answers
    std::string message;        // the port's text for `code`
    std::vector<float> s;       // the port's samples
    int file = 0;
    size_t bytes = 0;
    // After the C++ decode (okC, err): the port's two calls, `call(out, room)` returning its code and `count()` the
    // sample count the first one reported, then Start. `files` counts the call; `messageOf(code)` is the port's text.
    template <class Call, class Count, class MessageOf>
    int AskPort(Call call, Count count, MessageOf messageOf, size_t cppSampleCount, int fileNumber, size_t fileBytes,
                int& files, int& refused) {
        code0 = call(nullptr, uint64_t(0));
        s.resize(size_t(count()));
        code = call(s.data(), uint64_t(s.size()));
        message = messageOf(code);
        cppSamples = cppSampleCount;
        file = fileNumber;
        bytes = fileBytes;
        ++files;
        return Start(refused);
    }
    bool Show(const char* what) const {
        static int shown = 0;
        if (shown++ < 10)
            std::printf("  file #%d (%zu bytes): %s; C++ %s \"%s\" %zu samples, OkayScript %d \"%s\" %zu samples\n", file,
                        bytes, what, okC ? "ok" : "fail", err.c_str(), cppSamples, code, message.c_str(), s.size());
        return false;
    }
    // 1: both decoded (the caller compares the rest); 0: both refused with the same text; -1: they differ (shown).
    // `refused` counts the files both sides refused.
    int Start(int& refused) const {
        if (code != code0) return (Show("two calls disagree"), -1);
        if (okC != (code == 0)) return (Show("success differs"), -1);
        if (!okC) {
            ++refused;
            return err == message ? 0 : ((Show("error text differs"), -1));
        }
        return 1;
    }
};

// The audio decoder ports' repository tests: a damaged copy of a real file, in place. One of: cut at a random length,
// 1 to 20 bits flipped, or a run of up to 400 bytes overwritten with noise.
inline void DamageCopy(InputRandom& rnd, std::vector<unsigned char>& g) {
    const uint32_t how = rnd.Below(3);
    if (how == 0) {
        const uint32_t keep = rnd.Below(uint32_t(g.size()));
        g.resize(keep);
    } else if (how == 1) {
        const uint32_t flips = 1 + rnd.Below(20);
        for (uint32_t j = 0; j < flips; ++j) {
            const uint32_t at = rnd.Below(uint32_t(g.size()));
            const uint32_t bit = rnd.Below(8);
            g[at] ^= (unsigned char)(1u << bit);
        }
    } else {
        const uint32_t at = rnd.Below(uint32_t(g.size()));
        const uint32_t len = rnd.Below(400);
        for (uint32_t j = 0; j < len && at + j < g.size(); ++j) {
            const uint32_t v = rnd.Below(256);
            g[at + j] = (unsigned char)v;
        }
    }
}
// A seek target for the audio stream tests: mostly inside 0 .. total, now and then before the start or past the end.
inline int64_t RandomSeekFrame(InputRandom& r, int64_t total) {
    int64_t frame = total > 0 ? int64_t(r.Next() % uint64_t(total + 1)) : 0;
    const uint32_t odd = r.Below(10);
    if (odd == 0) frame = -int64_t(r.Below(100)) - 1;
    if (odd == 1) frame = total + int64_t(r.Below(5000));
    return frame;
}
// One random-length read on both sides of an audio stream test: `cppRead(dst, frames)` and `portRead(dst, room,
// frames)` each return the frames read. Returns nullptr when they agree, else what differs.
template <class CppRead, class PortRead>
const char* ReadBoth(InputRandom& r, size_t maxFrames, size_t ch, CppRead cppRead, PortRead portRead,
                     long long& samples) {
    const uint32_t small = r.Below(4);
    const size_t want = small == 0 ? r.Below(10) : r.Below(uint32_t(maxFrames));
    std::vector<float> a(want * ch + 1), b(want * ch + 1);
    const size_t ga = cppRead(a.data(), want);
    const size_t gb = size_t(portRead(b.data(), uint64_t(b.size()), uint64_t(want)));
    if (ga != gb) return "read count differs";
    if (!SameSamples(a.data(), b.data(), ga * ch, "stream sample")) return "stream samples differ";
    samples += (long long)(ga * ch);
    return nullptr;
}
