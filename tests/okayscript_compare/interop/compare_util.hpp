#pragma once
// Shared by the comparative-port tests here (tests/okayscript_compare/interop, run by
// okayscript/native/tests/run_interop.sh) (noise_compare.cpp, vec3_compare.cpp, and the ports of design note 59:
// checksum_compare, base64_compare, bounds_compare, utf8_compare, rng_compare): a float's bits, the bit-for-bit check
// that prints the first 10 differences, a fixed pseudo-random sequence for inputs, the per-port count line and the
// timing of both sides. Our own code.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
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

// `t` with one character changed, added or removed; with `several`, now and then up to four such changes. The new
// character is one of the first `count` of `others` or, one time in four, any byte. (The damaged inputs of the compares.)
inline std::string DamagedText(InputRandom& rnd, std::string t, const char* others, uint32_t count, bool several) {
    for (uint32_t r = 0, n = several ? 1 + (rnd.Below(4) == 0 ? rnd.Below(4) : 0) : 1; r < n; ++r) {
        char c = rnd.Below(4) == 0 ? char(rnd.Next() >> 56) : others[rnd.Below(count)];
        switch (rnd.Below(3)) {
        case 0: if (!t.empty()) t[rnd.Below(uint32_t(t.size()))] = c; break;
        case 1: t.insert(t.begin() + rnd.Below(uint32_t(t.size() + 1)), c); break;
        default: if (!t.empty()) t.erase(t.begin() + rnd.Below(uint32_t(t.size())));
        }
    }
    return t;
}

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

// A text from a C function that fills a buffer and returns the whole length (called twice: the length, then the bytes).
template <class F>
std::string BufferText(F f) {
    const uint64_t n = f(nullptr, 0);
    std::string s(n, '\0');
    if (n) f(&s[0], n);
    return s;
}

// The bytes of `s` for a C function that takes text as a pointer and a count.
inline const uint8_t* CBytes(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }
// BufferText for a C function that writes uint8_t (the `*_c.okay` interfaces): f(out, room) -> the whole length.
template <class F>
std::string CBufferText(F f) {
    return BufferText([&](char* b, uint64_t n) { return f(reinterpret_cast<uint8_t*>(b), n); });
}
// One item of `v`, picked by `r`.
template <class T>
const T& PickFrom(InputRandom& r, const std::vector<T>& v) {
    return v[r.Below(uint32_t(v.size()))];
}

// Bytes for a difference line: printable ASCII as it is, every other byte as \xNN.
inline std::string ShownBytes(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c >= 32 && c < 127) { o += char(c); continue; }
        char b[8];
        std::snprintf(b, sizeof b, "\\x%02x", c);
        o += b;
    }
    return o;
}

// The same bytes, else (the first 10 times) the byte where they part with the text around it.
inline bool SameTextShown(const std::string& a, const std::string& b, const char* what, int i) {
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 10) {
        size_t k = 0;
        while (k < a.size() && k < b.size() && a[k] == b[k]) ++k;
        const size_t from = k > 40 ? k - 40 : 0;
        std::printf("  %s #%d: differ at byte %zu (C++ %zu bytes, OkayScript %zu)\n    C++:        [%s]\n    OkayScript: [%s]\n",
                    what, i, k, a.size(), b.size(), ShownBytes(a.substr(from, 90)).c_str(),
                    ShownBytes(b.substr(from, 90)).c_str());
    }
    return false;
}

// A float's and a double's bits in hex ("%08x", "%016llx"), as the `*_c.okay` interfaces write them.
inline std::string Hex32(float f) {
    char b[12];
    std::snprintf(b, sizeof b, "%08x", Bits(f));
    return b;
}
inline std::string Hex64(double d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    char b[20];
    std::snprintf(b, sizeof b, "%016llx", (unsigned long long)u);
    return b;
}
// A text from a C function that fills a buffer and returns the whole length, called once with 4 KiB of room and again
// with the exact room only when it did not fit (for the calls whose answer does not change when repeated; a call that
// changes state, such as one that hands out and clears a log, must answer within the first room).
template <class F>
std::string RoomText(F f) {
    std::string b(4096, '\0');
    const uint64_t n = f(reinterpret_cast<uint8_t*>(&b[0]), b.size());
    if (n > b.size()) {
        b.assign(n, '\0');
        f(reinterpret_cast<uint8_t*>(&b[0]), b.size());
    }
    b.resize(n);
    return b;
}
// SameTextShown, counted: one more in TextsCompared() for each call and in CountedBad() for each that differs.
inline int& TextsCompared() {
    static int n = 0;
    return n;
}
inline int& CountedBad();
inline bool SameTextCounted(const std::string& a, const std::string& b, const char* what, int i) {
    ++TextsCompared();
    if (SameTextShown(a, b, what, i)) return true;
    ++CountedBad();
    return false;
}
// Repository inputs (the ports of the engine's Core, design note 86): the repository's root folder is
// OKAY_INTEROP_ROOT (run_interop.sh sets it), else ../../.. (the runner starts each program in okayscript/native/tests).
inline std::string RepoRoot() {
    const char* r = std::getenv("OKAY_INTEROP_ROOT");
    return (r && r[0]) ? std::string(r) : std::string("../../..");
}
// The bytes of the file at `rel` (a path from the repository root); false when it cannot be read.
inline bool ReadRepoFile(const std::string& rel, std::string& out) {
    std::FILE* f = std::fopen((RepoRoot() + "/" + rel).c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[65536];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out.append(buf, n);
    std::fclose(f);
    return true;
}
// Whether the repository is there (its CMakeLists.txt can be read). The real Windows run of the interop programs
// (okaycodegen-run.yml) has only the programs, no checkout: there the repository part prints one "not run" line, which
// NAME.windows-x64.out expects (interop_windows.sh); everywhere else the full output is expected, so a missing
// repository is a difference.
inline bool RepoHere() {
    std::string s;
    return ReadRepoFile("CMakeLists.txt", s);
}
inline void RepoNotHere() { std::printf("repository inputs: not run (no repository checkout here)\n"); }
// One line for a repository input, whose count changes as the repository does: "name: 0 differ" (with fewer than
// `least` inputs compared it says so and counts as a difference, so a missing folder cannot pass unseen).
inline void ReportRepo(const char* name, long long compared, long long bad, long long least) {
    if (compared < least) {
        std::printf("%s: only %lld compared (expected at least %lld)\n", name, compared, least);
        DifferTotal() += 1;
    }
    if (TimingWanted()) std::fprintf(stderr, "%s: %lld compared\n", name, compared);
    std::printf("%s: %lld differ\n", name, bad);
    DifferTotal() += int(bad);
}

// The same checks counted: one more in CountedBad() for each that differs (the Game UI ports' tests, ui_*_compare).
// A float matches the same bits or, as a NaN, any NaN.
inline int& CountedBad() {
    static int bad = 0;
    return bad;
}
inline bool CountedSameFloat(float a, float b, const char* name, int i) {
    if (SameFloat(a, b, name, i, true)) return true;
    ++CountedBad();
    return false;
}
inline bool CountedSameInt(long long a, long long b, const char* name, int i) {
    if (SameIntShown(a, b, name, i)) return true;
    ++CountedBad();
    return false;
}
// A whole number in lo..hi.
inline int RandInt(InputRandom& r, int lo, int hi) { return lo + int(r.Below(uint32_t(hi - lo + 1))); }
// A float in lo..hi, one time in three a whole number (so pixel edges are hit exactly).
inline float RandPixel(InputRandom& r, float lo, float hi) {
    if (r.Below(3) == 0) return float(RandInt(r, int(lo), int(hi)));
    return RandIn(r, lo, hi);
}

// A double's 16 hex digits, and a float's 8 (the debug ports' texts, debug_*_compare: numbers compared by their bits).
inline std::string HexBits(double v) {
    uint64_t b;
    std::memcpy(&b, &v, 8);
    char t[20];
    std::snprintf(t, sizeof t, "%016llx", (unsigned long long)b);
    return t;
}
inline std::string HexBits(float v) {
    char t[12];
    std::snprintf(t, sizeof t, "%08x", (unsigned)Bits(v));
    return t;
}
// An okay::ConsoleSource (or a struct with its fields) as the debug ports' C interfaces write one: kind, path, guid,
// component, node id, line, column and "valid" or "-", separated by 0x1f (debug_console_compare, debug_diagnostics_compare).
template <class Src>
void ConsoleSourceText(std::string& s, const Src& src) {
    s += std::to_string((int)src.kind) + "\x1f" + src.path + "\x1f" + src.guid + "\x1f" + src.component + "\x1f" + src.nodeId +
         "\x1f" + std::to_string(src.line) + "\x1f" + std::to_string(src.column) + "\x1f" + (src.Valid() ? "valid" : "-");
}

// An okay::automation::Command as the automation ports' C interfaces read one (automation.okay's CommandFromText):
// name, summary, result, flags, undo name, has a handler, the errors (each ended by 0x1d), the parameters (each ended by
// 0x1d: name, type, description, required, options (each ended by 0x1b), default JSON, separated by 0x1c), separated by
// 0x1f. `defaultJson(value)` writes a parameter's default ("" for none) (debug_automation_compare, debug_mcp_compare).
template <class Cmd, class DefaultJson>
std::string AutomationCommandText(const Cmd& c, DefaultJson defaultJson) {
    std::string s = c.name + "\x1f" + c.summary + "\x1f" + c.result + "\x1f" + std::to_string(c.flags) + "\x1f" + c.undoName + "\x1f" +
                    (c.handler ? "1" : "0") + "\x1f";
    for (const auto& e : c.errors) s += e + "\x1d";
    s += "\x1f";
    for (const auto& p : c.params) {
        s += p.name + "\x1c" + std::to_string((int)p.type) + "\x1c" + p.description + "\x1c" + (p.required ? "1" : "0") + "\x1c";
        for (const auto& o : p.options) s += o + "\x1b";
        s += "\x1c" + defaultJson(p.defaultValue);
        s += "\x1d";
    }
    return s;
}

// The automation ports' hook texts (mcp.okay's AnswerFromText and JobViewFromText): a Result as ok, job, its JSON and
// its images (base64 0x1c MIME type, each ended by 0x1d), separated by 0x1f; a job as found, running, changes,
// progress's and total's bits, message, then its result ("0" alone when there is none) (debug_mcp_compare,
// debug_agent_compare). `writeJson` writes a Result's ToJson().
template <class R, class WriteJson>
std::string AutomationAnswerText(const R& r, WriteJson writeJson) {
    std::string s = std::string(r.ok ? "1" : "0") + "\x1f" + r.job + "\x1f" + writeJson(r) + "\x1f";
    for (const auto& a : r.attachments) s += a.base64 + "\x1c" + a.mimeType + "\x1d";
    return s;
}
template <class J, class WriteJson>
std::string AutomationJobText(const J* j, bool running, WriteJson writeJson) {
    if (!j) return "0";
    return std::string("1\x1f") + (running ? "1" : "0") + "\x1f" + std::to_string(j->changes) + "\x1f" + HexBits(j->progress) + "\x1f" +
           HexBits(j->total) + "\x1f" + j->message + "\x1f" + AutomationAnswerText(j->result, writeJson);
}
// `s` split at every `sep` (an empty piece kept), and a double back from HexBits' text.
inline std::vector<std::string> SplitAt(const std::string& s, char sep) {
    std::vector<std::string> v;
    std::size_t a = 0;
    for (;;) {
        const std::size_t b = s.find(sep, a);
        v.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return v;
}
inline double DoubleFromHexBits(const std::string& hex) {
    const uint64_t u = std::stoull(hex, nullptr, 16);
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}

// glibc's float sinf and cosf are within one unit but not always correctly rounded (about 1 call in 80 for angles in
// degrees times pi/180); OkayScript's okay.math rounds them correctly. A test that compiles engine code calling them
// and compares bit for bit defines `sin` and `cos` as these before including that code (and undefines them after):
// a float's sine and cosine computed in double and rounded once, which equals okay.math's on 2,000,000 probed angles.
namespace std {
inline float OkayRoundedSin(float x) { return float(std::sin(double(x))); }
inline float OkayRoundedCos(float x) { return float(std::cos(double(x))); }
inline double OkayRoundedSin(double x) { return std::sin(x); }
inline double OkayRoundedCos(double x) { return std::cos(x); }
}  // namespace std
