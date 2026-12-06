// A comparative port (docs/scripting/okayscript_systems_design.md section 59): the engine's deterministic random
// numbers (engine/include/okay/Core/Rng.hpp, okay::Rng, PCG32) against their OkayScript port
// (okayscript/engine/core/rng.okay, compiled with `okayscript build --emit obj` and linked here). Pairs of generators
// with the same random seeds and streams draw side by side through every function; the numbers must be the same bits,
// and the state text (GetState) the same after every draw, so a difference in how many draws a call takes shows too.
// Gaussian goes through log, cos and sqrt: the C library's on the C++ side, okay.math's on the OkayScript side, so it
// is compared within 1 unit in the last place and the number of exact matches is printed. With OKAY_INTEROP_TIMING=1
// it also times NextUInt32. Our own code.
#include "c_abi.hpp"
#include "okay/Core/Rng.hpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// The OkayScript Rng: four u64, the C++ side only keeps it.
struct OkayRng {
    uint64_t state, inc, seed, stream;
};

extern "C" {
OKAY_C void okay_rng_seed(OkayRng* r, uint64_t seed, uint64_t stream);
OKAY_C uint32_t okay_rng_next_u32(OkayRng* r);
OKAY_C uint64_t okay_rng_next_u64(OkayRng* r);
OKAY_C float okay_rng_value(OkayRng* r);
OKAY_C double okay_rng_value_double(OkayRng* r);
OKAY_C float okay_rng_range_f32(OkayRng* r, float min, float max);
OKAY_C int32_t okay_rng_range_i32(OkayRng* r, int32_t min, int32_t max);
OKAY_C uint32_t okay_rng_below(OkayRng* r, uint32_t n);
OKAY_C bool okay_rng_bool(OkayRng* r);
OKAY_C bool okay_rng_chance(OkayRng* r, float p);
OKAY_C float okay_rng_gaussian(OkayRng* r, float mean, float stddev);
OKAY_C void okay_rng_shuffle_i32(OkayRng* r, int32_t* p, uint64_t n);
OKAY_C int32_t okay_rng_weighted_index(OkayRng* r, const float* weights, uint64_t n);
OKAY_C OkayRng okay_rng_fork(OkayRng r, uint64_t id);
OKAY_C OkayRng okay_rng_fork_named(OkayRng r, const char* name, uint64_t n);
OKAY_C uint64_t okay_rng_get_state(OkayRng r, char* out, uint64_t room);
OKAY_C bool okay_rng_set_state(OkayRng* r, const char* text, uint64_t n);
OKAY_C uint32_t okay_rng_bench(OkayRng* r, int32_t n);
}

namespace {

InputRandom rnd(0xA54FF53A5F1D36F1ULL);

std::string State(OkayRng& r) {
    char buf[80];
    uint64_t n = okay_rng_get_state(r, buf, sizeof buf);
    return std::string(buf, n);
}
bool SameState(const okay::Rng& a, OkayRng& b) { return a.GetState() == State(b); }

// A float's distance in units in the last place (same sign only; the test's values are not near zero crossings).
int64_t Ulps(float a, float b) {
    int32_t x, y;
    std::memcpy(&x, &a, 4);
    std::memcpy(&y, &b, 4);
    return x > y ? int64_t(x) - y : int64_t(y) - x;
}

constexpr int kPairs = 2000;
constexpr int kDraws = 50;

}  // namespace

int main() {
    // Generators: seeds and streams at random, plus 0 and the all-ones values.
    std::vector<std::pair<uint64_t, uint64_t>> seeds;
    for (int i = 0; i < kPairs; ++i) {
        uint64_t s = rnd.Next(), t = rnd.Below(4) == 0 ? 0 : rnd.Next();
        if (i == 0) s = t = 0;
        if (i == 1) s = t = ~0ULL;
        seeds.push_back({s, t});
    }
    const char* names[] = {"seed", "state", "draw", "fork"};
    int bad[16] = {};
    int gaussExact = 0, gaussTotal = 0;
    int64_t gaussWorst = 0;
    for (auto [seed, stream] : seeds) {
        okay::Rng a(seed, stream);
        OkayRng b;
        okay_rng_seed(&b, seed, stream);
        if (!SameState(a, b)) ++bad[0];
        for (int d = 0; d < kDraws; ++d) {
            int kind = int(rnd.Below(13));
            bool same = true;
            switch (kind) {
            case 0: same = a.NextUInt32() == okay_rng_next_u32(&b); break;
            case 1: same = a.NextUInt64() == okay_rng_next_u64(&b); break;
            case 2: { float x = a.Value(), y = okay_rng_value(&b); same = Bits(x) == Bits(y); break; }
            case 3: { double x = a.ValueDouble(), y = okay_rng_value_double(&b); same = std::memcmp(&x, &y, 8) == 0; break; }
            case 4: {
                float lo = float(int32_t(rnd.Next())) * 1e-3f, hi = lo + float(rnd.Below(100000)) * 0.01f - 50.0f;
                float x = a.Range(lo, hi), y = okay_rng_range_f32(&b, lo, hi);
                same = Bits(x) == Bits(y);
                break;
            }
            case 5: {
                int32_t lo = int32_t(rnd.Next()), hi = rnd.Below(3) == 0 ? int32_t(rnd.Next()) : lo + int32_t(rnd.Below(1000));
                if (rnd.Below(8) == 0) { lo = INT32_MIN; hi = INT32_MAX; }
                same = a.Range(lo, hi) == okay_rng_range_i32(&b, lo, hi);
                break;
            }
            case 6: {
                uint32_t n = rnd.Below(4) == 0 ? uint32_t(rnd.Next()) : rnd.Below(10);  // 0, 1, small, huge
                same = a.Below(n) == okay_rng_below(&b, n);
                break;
            }
            case 7: same = a.Bool() == okay_rng_bool(&b); break;
            case 8: { float p = float(rnd.Below(1200)) / 1000.0f - 0.1f; same = a.Chance(p) == okay_rng_chance(&b, p); break; }
            case 9: {
                float mean = float(rnd.Below(200)) - 100.0f, sd = float(rnd.Below(100)) * 0.25f;
                float x = a.Gaussian(mean, sd), y = okay_rng_gaussian(&b, mean, sd);
                int64_t u = std::isnan(x) || std::isnan(y) ? (std::isnan(x) && std::isnan(y) ? 0 : 1 << 30) : Ulps(x, y);
                ++gaussTotal;
                gaussExact += u == 0;
                if (u > gaussWorst) gaussWorst = u;
                same = u <= 1;
                break;
            }
            case 10: {
                std::vector<int32_t> v(rnd.Below(40)), w;
                for (size_t k = 0; k < v.size(); ++k) v[k] = int32_t(k);
                w = v;
                a.Shuffle(v);
                okay_rng_shuffle_i32(&b, w.data(), w.size());
                same = v == w;
                break;
            }
            case 11: {
                std::vector<float> wts(rnd.Below(12));
                for (float& x : wts) {
                    uint32_t r = rnd.Below(10);
                    x = r == 0 ? -1.0f : r == 1 ? NAN : r == 2 ? 0.0f : float(rnd.Below(1000)) * 0.01f;
                }
                same = a.WeightedIndex(wts) == okay_rng_weighted_index(&b, wts.data(), wts.size());
                break;
            }
            default: {  // save and restore through the text, on both sides
                std::string s = a.GetState();
                okay::Rng a2;
                OkayRng b2;
                okay_rng_seed(&b2, 1, 2);
                same = a2.SetState(s) == okay_rng_set_state(&b2, s.data(), s.size()) && a2.GetState() == State(b2) &&
                       a2.NextUInt32() == okay_rng_next_u32(&b2);
                break;
            }
            }
            if (!same) ++bad[2];
            if (!SameState(a, b)) ++bad[1];
        }
        // Forks: by number and by name; both must not move the parent.
        uint64_t id = rnd.Next();
        okay::Rng fa = a.Fork(id);
        OkayRng fb = okay_rng_fork(b, id);
        std::string name = "loot" + std::to_string(rnd.Below(1000));
        okay::Rng na = a.Fork(name);
        OkayRng nb = okay_rng_fork_named(b, name.data(), name.size());
        if (!SameState(fa, fb) || fa.NextUInt32() != okay_rng_next_u32(&fb) || !SameState(na, nb) || !SameState(a, b)) ++bad[3];
    }
    for (int k = 0; k < 4; ++k) ReportCount(names[k], k == 0 || k == 3 ? kPairs : kPairs * kDraws, bad[k]);
    std::printf("gaussian: %s\n", gaussWorst <= 1 ? "within 1 ulp" : "more than 1 ulp apart");

    // SetState on broken text: the same answer, and nothing changed when false.
    const char* broken[] = {"", "pcg32:", "pcg31:0000000000000000:0000000000000001:0000000000000000:0000000000000000",
                            "pcg32:0000000000000000:0000000000000002:0000000000000000:0000000000000000",  // even inc
                            "pcg32:000000000000000:00000000000000001:0000000000000000:0000000000000000",  // 15 and 17
                            "pcg32:0000000000000000:0000000000000001:0000000000000000:000000000000000g",
                            "pcg32:0123456789ABCDEF:FEDCBA9876543211:0000000000000000:00000000000000ff",
                            "pcg32:0000000000000000:0000000000000001:0000000000000000",
                            "pcg32:0000000000000000:0000000000000001:0000000000000000:0000000000000000:"};
    int badText = 0;
    for (const char* t : broken) {
        okay::Rng a(5, 6);
        OkayRng b;
        okay_rng_seed(&b, 5, 6);
        if (a.SetState(t) != okay_rng_set_state(&b, t, std::strlen(t)) || !SameState(a, b)) ++badText;
    }
    ReportCount("set_state text", int(sizeof broken / sizeof *broken), badText);

    if (TimingWanted()) {
        const int n = 10000000;
        okay::Rng a(42, 7);
        OkayRng b;
        okay_rng_seed(&b, 42, 7);
        volatile uint32_t sink = 0;
        double ta = BestSeconds([&] { uint32_t s = 0; for (int i = 0; i < n; ++i) s += a.NextUInt32(); sink = s; });
        double tb = BestSeconds([&] { sink = okay_rng_bench(&b, n); });
        TimingLine("NextUInt32", ta, tb, double(n), "call");
        std::fprintf(stderr, "gaussian: %d of %d exact, worst %lld ulp\n", gaussExact, gaussTotal, (long long)gaussWorst);
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
