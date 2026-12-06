// The engine's sight and hearing maths (engine/include/okay/AI/PerceptionMath.hpp: HorizontalDistance, InSightCone and
// SenseWithLine, what Perception.cpp's Sense runs after its sight ray) against their OkayScript port
// (okayscript/engine/ai/perception.okay, compiled with `okayscript build --emit obj` and linked here), on random
// positions, facings and settings: targets near and far, behind, beside and right on the cone's edge, on top of the
// NPC, facings straight up, cones from 0 to 360 degrees, deaf and hearing NPCs, line of sight on and off with either
// ray answer. Distances must be the same bits, every flag the same.
//
// One exception, checked rather than ignored: the cone test compares acos(dot) in degrees with half the cone, and the
// C library's acosf (what std::acos(float) calls) is not correctly rounded (glibc 2.39: about 1 float in 100 is one
// unit in the last place off; Microsoft's C library has its own errors), while OkayScript's math.Acos is computed in
// double and rounded once. Where the target sits on the cone's edge that last bit decides the answer. So when the two
// answers differ, the case is recomputed with the C++ expression and a correctly rounded acos ((float)acos(double));
// if that gives OkayScript's answer, the difference is the C library's rounding, not the port, and is counted apart
// (the count is printed only with OKAY_INTEROP_TIMING=1, because it depends on the build machine's C library). Any
// other difference fails. With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"
#include "okay/AI/PerceptionMath.hpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using okay::SenseResult;
using okay::SenseSettings;
using okay::Vec3;

extern "C" {
OKAY_C float okay_perception_horizontal_distance(Vec3 a, Vec3 b);
OKAY_C bool okay_perception_in_sight_cone(Vec3 origin, Vec3 forward, Vec3 target, float fov);
OKAY_C SenseResult okay_perception_sense(Vec3 origin, Vec3 forward, Vec3 target, SenseSettings s, bool lineClear);
}

namespace {

InputRandom rnd(0xC0FFEE1234567ULL);

float Range(float lo, float hi) { return lo + (hi - lo) * float(rnd.Below(1u << 20)) / float(1u << 20); }

struct Case {
    Vec3 origin, forward, target;
    SenseSettings s;
    bool lineClear;
};
std::vector<Case> cases;

Case MakeCase() {
    Case c;
    c.origin = {Range(-100, 100), Range(-10, 10), Range(-100, 100)};
    switch (rnd.Below(8)) {
    case 0: c.forward = {0, rnd.Below(2) ? 1.0f : -1.0f, 0}; break;   // straight up or down
    case 1: c.forward = {0, 0, 1}; break;
    default: c.forward = {Range(-1, 1), Range(-1, 1), Range(-1, 1)}; break;
    }
    switch (rnd.Below(10)) {
    case 0: c.target = c.origin; break;                                                       // on top of it
    case 1: c.target = {c.origin.x + Range(-1e-5f, 1e-5f), c.origin.y + 3, c.origin.z}; break;  // almost on top
    case 2: {   // right on the edge of a cone: the target at angle fov/2 from the facing
        const float fov = float(rnd.Below(361));
        const float a = std::atan2(c.forward.z, c.forward.x) + (rnd.Below(2) ? 1.0f : -1.0f) * fov * 0.5f / 57.29578f;
        const float d = Range(0.5f, 30);
        c.target = {c.origin.x + std::cos(a) * d, c.origin.y, c.origin.z + std::sin(a) * d};
        c.s.fieldOfView = fov;
        break;
    }
    default: c.target = {c.origin.x + Range(-30, 30), c.origin.y + Range(-5, 5), c.origin.z + Range(-30, 30)}; break;
    }
    if (rnd.Below(10) != 2) c.s.fieldOfView = rnd.Below(5) == 0 ? float(rnd.Below(5) * 90) : Range(0, 365);
    c.s.sightRange = rnd.Below(10) == 0 ? 0.0f : Range(0, 40);
    c.s.lineOfSight = rnd.Below(2) == 0;
    c.s.eyeHeight = Range(0, 2);
    c.s.hearingRange = rnd.Below(3) == 0 ? 0.0f : Range(0, 20);
    c.lineClear = rnd.Below(2) == 0;
    return c;
}

// InSightCone with a correctly rounded acos (the engine's own steps up to the cosine, SightConeCosine).
bool ConeRoundedAcos(const Vec3& origin, const Vec3& forward, const Vec3& t, float fov) {
    if (fov >= 359.0f) return true;
    float dot = 0.0f;
    if (!okay::SightConeCosine(origin, forward, t, dot)) return true;
    return float(std::acos(double(dot))) * 57.29578f <= fov * 0.5f;
}

int libmEdges = 0;   // differences explained by the C library's acosf rounding

bool SameResult(const SenseResult& a, const SenseResult& b, int i) {
    bool ok = SameBits(a.distance, b.distance, "sense.distance", i);
    const bool flags = a.inRange == b.inRange && a.inCone == b.inCone && a.lineClear == b.lineClear &&
                       a.canSee == b.canSee && a.heard == b.heard && a.noticed == b.noticed;
    if (!flags && a.inCone != b.inCone) {
        // The C library's acos decided the cone: compare with the C++ result taken with a correctly rounded acos.
        const Case& c = cases[size_t(i)];
        SenseResult e = a;
        e.inCone = ConeRoundedAcos(c.origin, c.forward, c.target, c.s.fieldOfView);
        e.canSee = e.inRange && e.inCone && e.lineClear;
        e.noticed = e.canSee || e.heard;
        if (e.inCone == b.inCone && e.canSee == b.canSee && e.noticed == b.noticed && e.inRange == b.inRange &&
            e.lineClear == b.lineClear && e.heard == b.heard)
            return ok;
    }
    if (!flags) {
        static int shown = 0;
        if (shown++ < 10)
            std::printf("  sense #%d: C++ %d%d%d%d%d%d, OkayScript %d%d%d%d%d%d\n", i, a.inRange, a.inCone, a.lineClear,
                        a.canSee, a.heard, a.noticed, b.inRange, b.inCone, b.lineClear, b.canSee, b.heard, b.noticed);
    }
    return ok && flags;
}

}  // namespace

int main() {
    const int kCount = 200000;
    cases.reserve(kCount);
    for (int i = 0; i < kCount; ++i) cases.push_back(MakeCase());

    int bad = 0;
    for (int i = 0; i < kCount; ++i) {
        const Case& c = cases[size_t(i)];
        if (!SameBits(okay::HorizontalDistance(c.origin, c.target), okay_perception_horizontal_distance(c.origin, c.target),
                      "distance", i))
            ++bad;
    }
    ReportCount("horizontal distance", kCount, bad);

    bad = 0;
    int inside = 0;
    for (int i = 0; i < kCount; ++i) {
        const Case& c = cases[size_t(i)];
        const bool a = okay::InSightCone(c.origin, c.forward, c.target, c.s.fieldOfView);
        const bool b = okay_perception_in_sight_cone(c.origin, c.forward, c.target, c.s.fieldOfView);
        if (a != b && ConeRoundedAcos(c.origin, c.forward, c.target, c.s.fieldOfView) == b) {
            ++libmEdges;
        } else if (a != b) {
            ++bad;
            if (bad <= 10) std::printf("  cone #%d: C++ %d, OkayScript %d (fov %.9g)\n", i, a, b, c.s.fieldOfView);
        }
        inside += b ? 1 : 0;   // OkayScript's answer (the C++ one depends on the C library's acosf)
    }
    // The count is not part of the expected output: the edge-of-cone inputs are made with the C library's atan2, cos
    // and sin, so the inputs (and this count) differ a little between Linux and Windows. Both sides must still agree on
    // every case; the count is only checked to be in a sensible range, and printed with OKAY_INTEROP_TIMING=1.
    if (TimingWanted()) std::fprintf(stderr, "targets inside the cone: %d of %d\n", inside, kCount);
    if (inside < kCount / 2 || inside > kCount * 3 / 4) {
        std::printf("targets inside the cone: %d of %d, outside the expected 50%% to 75%%\n", inside, kCount);
        ++bad;
    }
    ReportCount("sight cone", kCount, bad);

    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        const Case& c = cases[size_t(i)];
        if (!SameResult(okay::SenseWithLine(c.origin, c.forward, c.target, c.s, c.lineClear),
                        okay_perception_sense(c.origin, c.forward, c.target, c.s, c.lineClear), i))
            ++bad;
    }
    ReportCount("sense", kCount, bad);

    if (TimingWanted()) {
        std::fprintf(stderr, "sight cone: %d of %d answers differ from the C library's acosf in its last bit only\n",
                     libmEdges, kCount);
        volatile int sink = 0;
        double a = BestSeconds([&] {
            int s = 0;
            for (const Case& c : cases) s += okay::SenseWithLine(c.origin, c.forward, c.target, c.s, c.lineClear).noticed;
            sink = s;
        });
        double b = BestSeconds([&] {
            int s = 0;
            for (const Case& c : cases) s += okay_perception_sense(c.origin, c.forward, c.target, c.s, c.lineClear).noticed;
            sink = s;
        });
        TimingLine("sense", a, b, double(kCount), "call");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
