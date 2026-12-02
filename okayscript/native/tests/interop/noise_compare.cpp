// The first comparative port (docs/scripting/okayscript_systems_design.md section 21): okay::NoiseField
// (engine/include/okay/Math/Noise.hpp, the C++ original) against its OkayScript port
// (okayscript/engine/math/noise.okay, compiled with `okayscript build --emit obj` and linked here). Every function is
// called on the same pseudo-random inputs; the float results must be the same bits, the hashes the same integers.
// With OKAY_INTEROP_TIMING=1 it also times both sides (to standard error, so the expected output stays fixed).
// Our own code.
#include "okay/Math/Noise.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using okay::FractalParams;
using okay::NoiseField;
using okay::NoiseType;
using okay::WorleyResult;

extern "C" {
uint32_t okay_noise_hash(uint32_t seed, int32_t x, int32_t y, int32_t z);
float okay_noise_value2(uint32_t seed, float x, float y);
float okay_noise_value3(uint32_t seed, float x, float y, float z);
float okay_noise_perlin2(uint32_t seed, float x, float y);
float okay_noise_perlin3(uint32_t seed, float x, float y, float z);
float okay_noise_simplex2(uint32_t seed, float x, float y);
float okay_noise_simplex3(uint32_t seed, float x, float y, float z);
WorleyResult okay_noise_worley2(uint32_t seed, float x, float y, float jitter);
WorleyResult okay_noise_worley3(uint32_t seed, float x, float y, float z, float jitter);
float okay_noise_layer2(uint32_t seed, int32_t kind, float x, float y, FractalParams p, int32_t mode);
float okay_noise_layer3(uint32_t seed, int32_t kind, float x, float y, float z, FractalParams p, int32_t mode);
}

namespace {

// xorshift64* (a fixed sequence, so every run checks the same inputs).
uint64_t state = 0x2545F4914F6CDD1DULL;
uint64_t Next() {
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    return state * 0x2545F4914F6CDD1DULL;
}
// Coordinates (for the single-octave functions; C++'s float-to-int conversion is undefined outside the int range,
// so every lattice coordinate must stay inside it): mostly in [-300, 300) with fractions, some near lattice lines, some large (up to 2^20), a few exact
// integers and negative zero.
float Coord() {
    uint64_t r = Next();
    switch (r % 16) {
    case 0: return float(int64_t(r >> 40) % 2001 - 1000);  // whole numbers
    case 1: return -0.0f;
    case 2: return float(int64_t(r >> 20) % 2000000 - 1000000) * 0.5f + 0.0001f;  // large
    case 3: return float(int64_t(r >> 40) % 200 - 100) + 1e-6f * float(r % 7);   // next to a lattice line
    default: return float(int64_t(r >> 16) % 6000000 - 3000000) * 0.0001f;
    }
}
uint32_t Bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

constexpr int kCount = 100000;
int differ = 0;

void Report(const char* name, int compared, int bad) {
    std::printf("%s: %d compared, %d differ\n", name, compared, bad);
    differ += bad;
}
bool Same(float a, float b, const char* name, int i) {
    if (Bits(a) == Bits(b)) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %.9g (%08x), OkayScript %.9g (%08x)\n", name, i, a, Bits(a), b, Bits(b));
    return false;
}

struct Case {
    uint32_t seed;
    float x, y, z, jitter;
    float lx, ly, lz;  // for the layered functions: |v| <= 200, so v * frequency (up to 2.5^15) stays an int
    int32_t ix, iy, iz;
    int kind, mode;
    FractalParams p;
};
Case MakeCase() {
    Case c;
    c.seed = uint32_t(Next());
    c.x = Coord();
    c.y = Coord();
    c.z = Coord();
    c.jitter = float(Next() % 1025) / 1024.0f;
    c.lx = float(int64_t(Next() >> 16) % 4000000 - 2000000) * 0.0001f;
    c.ly = float(int64_t(Next() >> 16) % 4000000 - 2000000) * 0.0001f;
    c.lz = float(int64_t(Next() >> 16) % 4000000 - 2000000) * 0.0001f;
    c.ix = int32_t(Next());
    c.iy = int32_t(Next());
    c.iz = int32_t(Next());
    c.kind = int(Next() % 3);
    c.mode = int(Next() % 3);
    c.p.octaves = int(Next() % 20) - 2;  // also below 1 and above 16 (both are clamped)
    c.p.lacunarity = 1.5f + float(Next() % 9) * 0.125f;
    c.p.gain = 0.25f + float(Next() % 9) * 0.0625f;
    return c;
}

// Timing: the same calls on both sides, summed so neither is optimised away.
template <class F>
double Seconds(F f) {
    auto t0 = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

}  // namespace

int main() {
    static Case cases[kCount];
    for (Case& c : cases) c = MakeCase();

    int bad = 0;
    for (int i = 0; i < kCount; ++i) {
        const Case& c = cases[i];
        if (NoiseField(c.seed).Hash(c.ix, c.iy, c.iz) != okay_noise_hash(c.seed, c.ix, c.iy, c.iz)) ++bad;
    }
    Report("hash", kCount, bad);

#define COMPARE(name, cpp, okay)                                   \
    bad = 0;                                                       \
    for (int i = 0; i < kCount; ++i) {                             \
        const Case& c = cases[i];                                  \
        NoiseField n(c.seed);                                      \
        if (!Same(cpp, okay, name, i)) ++bad;                      \
    }                                                              \
    Report(name, kCount, bad);

    COMPARE("value2", n.Value2(c.x, c.y), okay_noise_value2(c.seed, c.x, c.y))
    COMPARE("value3", n.Value3(c.x, c.y, c.z), okay_noise_value3(c.seed, c.x, c.y, c.z))
    COMPARE("perlin2", n.Perlin2(c.x, c.y), okay_noise_perlin2(c.seed, c.x, c.y))
    COMPARE("perlin3", n.Perlin3(c.x, c.y, c.z), okay_noise_perlin3(c.seed, c.x, c.y, c.z))
    COMPARE("simplex2", n.Simplex2(c.x, c.y), okay_noise_simplex2(c.seed, c.x, c.y))
    COMPARE("simplex3", n.Simplex3(c.x, c.y, c.z), okay_noise_simplex3(c.seed, c.x, c.y, c.z))
    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        const Case& c = cases[i];
        WorleyResult a = NoiseField(c.seed).Worley2(c.x, c.y, c.jitter);
        WorleyResult b = okay_noise_worley2(c.seed, c.x, c.y, c.jitter);
        if (!Same(a.f1, b.f1, "worley2.f1", i) || !Same(a.f2, b.f2, "worley2.f2", i) || !Same(a.id, b.id, "worley2.id", i)) ++bad;
    }
    Report("worley2", kCount, bad);
    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        const Case& c = cases[i];
        WorleyResult a = NoiseField(c.seed).Worley3(c.x, c.y, c.z, c.jitter);
        WorleyResult b = okay_noise_worley3(c.seed, c.x, c.y, c.z, c.jitter);
        if (!Same(a.f1, b.f1, "worley3.f1", i) || !Same(a.f2, b.f2, "worley3.f2", i) || !Same(a.id, b.id, "worley3.id", i)) ++bad;
    }
    Report("worley3", kCount, bad);
    // The layered functions: fBm, ridged and turbulence over all three bases (each case picks one of each).
    auto layer2 = [](const NoiseField& n, const Case& c) {
        NoiseType t = NoiseType(c.kind);
        return c.mode == 0 ? n.Fbm2(t, c.lx, c.ly, c.p) : c.mode == 1 ? n.Ridged2(t, c.lx, c.ly, c.p) : n.Turbulence2(t, c.lx, c.ly, c.p);
    };
    auto layer3 = [](const NoiseField& n, const Case& c) {
        NoiseType t = NoiseType(c.kind);
        return c.mode == 0   ? n.Fbm3(t, c.lx, c.ly, c.lz, c.p)
               : c.mode == 1 ? n.Ridged3(t, c.lx, c.ly, c.lz, c.p)
                             : n.Turbulence3(t, c.lx, c.ly, c.lz, c.p);
    };
    COMPARE("layer2", layer2(n, c), okay_noise_layer2(c.seed, c.kind, c.lx, c.ly, c.p, c.mode))
    COMPARE("layer3", layer3(n, c), okay_noise_layer3(c.seed, c.kind, c.lx, c.ly, c.lz, c.p, c.mode))

    if (const char* t = std::getenv("OKAY_INTEROP_TIMING"); t && t[0] == '1') {
        // Best of 5 runs over the 100000 cases, nanoseconds per call.
        auto best = [](auto f) {
            double b = 1e9;
            for (int r = 0; r < 5; ++r) {
                double s = Seconds(f);
                if (s < b) b = s;
            }
            return b * 1e9 / kCount;
        };
        volatile float sink = 0;
#define TIME(name, cpp, okay)                                                                                      \
    {                                                                                                              \
        double a = best([&] { float s = 0; for (const Case& c : cases) { NoiseField n(c.seed); s += cpp; } sink = s; }); \
        double b = best([&] { float s = 0; for (const Case& c : cases) { s += okay; } sink = s; });                 \
        std::fprintf(stderr, "%-9s C++ %7.1f ns  OkayScript %7.1f ns  ratio %.2f\n", name, a, b, b / a);          \
    }
        TIME("hash", float(n.Hash(c.ix, c.iy, c.iz)), float(okay_noise_hash(c.seed, c.ix, c.iy, c.iz)))
        TIME("value2", n.Value2(c.x, c.y), okay_noise_value2(c.seed, c.x, c.y))
        TIME("value3", n.Value3(c.x, c.y, c.z), okay_noise_value3(c.seed, c.x, c.y, c.z))
        TIME("perlin2", n.Perlin2(c.x, c.y), okay_noise_perlin2(c.seed, c.x, c.y))
        TIME("perlin3", n.Perlin3(c.x, c.y, c.z), okay_noise_perlin3(c.seed, c.x, c.y, c.z))
        TIME("simplex2", n.Simplex2(c.x, c.y), okay_noise_simplex2(c.seed, c.x, c.y))
        TIME("simplex3", n.Simplex3(c.x, c.y, c.z), okay_noise_simplex3(c.seed, c.x, c.y, c.z))
        TIME("worley2", n.Worley2(c.x, c.y, c.jitter).f1, okay_noise_worley2(c.seed, c.x, c.y, c.jitter).f1)
        TIME("worley3", n.Worley3(c.x, c.y, c.z, c.jitter).f1, okay_noise_worley3(c.seed, c.x, c.y, c.z, c.jitter).f1)
        TIME("layer2", layer2(n, c), okay_noise_layer2(c.seed, c.kind, c.lx, c.ly, c.p, c.mode))
        TIME("layer3", layer3(n, c), okay_noise_layer3(c.seed, c.kind, c.lx, c.ly, c.lz, c.p, c.mode))
        (void)sink;
    }
    std::printf("%s\n", differ ? "DIFFERENT" : "identical");
    return differ ? 1 : 0;
}
