// The engine's animation math that needs no scene (engine/include/okay/Animation/AnimationLogic.hpp: the AnimationCurve
// functions; engine/src/Animation/HumanoidMotion.cpp: the built-in humanoid's procedural motion) against its OkayScript
// port (okayscript/engine/animation/animation.okay, compiled with `okayscript build --emit obj` and linked here), on
// random inputs: curves of up to 40 keys (repeated and nearly repeated times, flat and straight runs, now and then a
// NaN or an infinity) evaluated and located at times inside, outside and exactly on their keys under every wrap mode,
// linear and smooth; the keyframe reduction of linear curves at many tolerances; and every humanoid state's pose,
// hip height, stride frequency, start phase and landing give over random clocks, speeds, phases, walk-to-run blends,
// travel angles and landing envelopes, with the old and the natural gait. HumanoidMotion.cpp is compiled here with
// okay.math's sin, cos, atan2, acos and pow (animation_compare.okay) in place of the C library's, whose last bit is the
// library's own choice; then every result must be the same value (a NaN where the other is a NaN; a zero's sign is not
// compared: std::fmax leaves it to the library). tests/test_okayscript_systems.cpp compares the engine's own build,
// C library and all, within a bound. With OKAY_INTEROP_TIMING=1 it also times the curve on both sides. Our own code.
#include "c_abi.hpp"
#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
OKAY_C float okay_test_anim_sin(float x);
OKAY_C float okay_test_anim_cos(float x);
OKAY_C float okay_test_anim_atan2(float y, float x);
OKAY_C float okay_test_anim_acos(float x);
OKAY_C float okay_test_anim_pow(float x, float y);
}
namespace testmath {
inline float sin(float x) { return okay_test_anim_sin(x); }
inline float cos(float x) { return okay_test_anim_cos(x); }
inline float atan2(float y, float x) { return okay_test_anim_atan2(y, x); }
inline float acos(float x) { return okay_test_anim_acos(x); }
inline float pow(float x, float y) { return okay_test_anim_pow(x, y); }
} // namespace testmath
#define OKAY_HUMANOID_MOTION_MATH ::testmath
#include "../../../engine/src/Animation/HumanoidMotion.cpp"
#include "okay/Animation/AnimationLogic.hpp"

using okay::Keyframe;
using okay::Vec3;
namespace hmo = okay::HumanoidMotion;
namespace al = okay::animlogic;

extern "C" {
OKAY_C bool okay_anim_curve_locate(const Keyframe* k, long long n, int wrap, float t, long long* i, float* u);
OKAY_C float okay_anim_curve_evaluate(const Keyframe* k, long long n, int wrap, bool smooth, float t);
OKAY_C long long okay_anim_curve_reduce(const Keyframe* k, long long n, bool smooth, float tolerance, long long* keep);
OKAY_C void okay_anim_motion_pose(int state, float t, const hmo::Inputs* in, bool oldGait, Vec3* out);
OKAY_C float okay_anim_motion_hip_y(int state, const hmo::Inputs* in, bool oldGait);
OKAY_C float okay_anim_motion_natural_speed(int state);
OKAY_C float okay_anim_motion_cycle_freq(int state, float speed, float runW, bool oldGait);
OKAY_C float okay_anim_motion_jog_weight(float speed);
OKAY_C float okay_anim_motion_start_phase(int state, float speed, bool oldGait);
OKAY_C float okay_anim_motion_absorb_landing(Vec3* pose, float landK);
OKAY_C float okay_anim_motion_kneel_pose(int which, Vec3* out);
}

namespace {

InputRandom rnd(0x5EED0A11CE5ULL);

float RandF(float lo, float hi) { return lo + (hi - lo) * float(rnd.Next() >> 40) / float(1u << 24); }

// The same value: equal (a zero of either sign), or both a NaN.
bool Same(float a, float b) { return a == b || (a != a && b != b); }
bool SameShown(float a, float b, const char* what, int i) {
    if (Same(a, b)) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %.9g (%08x), OkayScript %.9g (%08x)\n", what, i, a, Bits(a), b, Bits(b));
    return false;
}
bool SamePose(const std::vector<Vec3>& a, const std::vector<Vec3>& b, const char* what, int i) {
    if (a.size() != b.size()) return false;
    bool ok = true;
    for (std::size_t j = 0; j < a.size(); ++j)
        ok = SameShown(a[j].x, b[j].x, what, i) && SameShown(a[j].y, b[j].y, what, i) && SameShown(a[j].z, b[j].z, what, i) && ok;
    return ok;
}

// An odd float now and then: NaN, an infinity, a huge or a tiny one.
float Odd() {
    switch (rnd.Below(6)) {
        case 0: return std::nanf("");
        case 1: return INFINITY;
        case 2: return -INFINITY;
        case 3: return 1e30f;
        case 4: return -1e-30f;
        default: return 0.0f;
    }
}

// A curve of up to maxKeys keys in time order: gaps of every size (none, below Mathf::Epsilon, normal), values random,
// repeated (flat runs) or on a straight line (what the reduction removes); a NaN or an infinity in one curve in fifty.
std::vector<Keyframe> RandomCurve(int maxKeys) {
    const int n = int(rnd.Below(unsigned(maxKeys) + 1));
    std::vector<Keyframe> k((std::size_t)n);
    float t = RandF(-5.0f, 5.0f), slope = RandF(-3.0f, 3.0f);
    const bool odd = rnd.Below(50) == 0;
    for (int i = 0; i < n; ++i) {
        const unsigned kind = rnd.Below(10);
        if (i > 0) t += kind == 0 ? 0.0f : kind == 1 ? 5e-7f : RandF(0.001f, 2.0f);
        k[(std::size_t)i].time = t;
        float v = RandF(-10.0f, 10.0f);
        if (i > 0 && kind >= 2 && kind < 5) v = k[(std::size_t)i - 1].value;                           // flat
        else if (i > 0 && kind >= 5 && kind < 7) v = k[(std::size_t)i - 1].value + slope * (t - k[(std::size_t)i - 1].time);   // straight
        k[(std::size_t)i].value = v;
    }
    if (odd && n > 0) {
        Keyframe& x = k[rnd.Below(unsigned(n))];
        if (rnd.Below(2)) x.value = Odd(); else x.time = Odd();
    }
    return k;
}

// A time to read a curve at: inside, outside, exactly on a key, or odd.
float RandomTime(const std::vector<Keyframe>& k) {
    const unsigned c = rnd.Below(10);
    if (!k.empty() && c < 3) return k[rnd.Below(unsigned(k.size()))].time;
    if (c == 3) return Odd();
    if (k.empty()) return RandF(-10.0f, 10.0f);
    const float a = k.front().time, b = k.back().time;
    return RandF(a - 3.0f * (b - a) - 1.0f, b + 3.0f * (b - a) + 1.0f);
}

float Pick(const float* special, int n, float lo, float hi) {
    return rnd.Below(4) == 0 ? special[rnd.Below(unsigned(n))] : RandF(lo, hi);
}

hmo::Inputs RandomInputs() {
    static const float speeds[] = {-1.0f, 0.0f, 0.15f, 1.0f, 1.5f, 2.4f, 2.5f, 3.4f, 4.8f, 6.0f, 8.0f, 12.0f};
    static const float phases[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f, -0.5f, 2.31f};
    static const float blends[] = {0.0f, 1.0f, 0.5f, -0.2f, 1.3f};
    static const float yaws[] = {0.0f, 90.0f, -90.0f, 180.0f, 45.0f};
    static const float lands[] = {0.0f, 1.0f, 0.5f, -0.1f};
    hmo::Inputs in;
    in.speed = Pick(speeds, 12, -1.5f, 12.0f);
    in.phase = Pick(phases, 7, -2.0f, 3.0f);
    in.runW = Pick(blends, 5, -0.2f, 1.2f);
    in.travelYaw = Pick(yaws, 5, -200.0f, 200.0f);
    in.lowerYaw = Pick(yaws, 5, -60.0f, 60.0f);
    in.landK = Pick(lands, 4, -0.2f, 1.2f);
    return in;
}

} // namespace

int main() {
    // ---- Curves: evaluate and locate --------------------------------------------------------------------------------
    int bad = 0, cases = 0, badLoc = 0;
    for (int c = 0; c < 6000; ++c) {
        const std::vector<Keyframe> k = RandomCurve(c < 300 ? 3 : 40);
        const long long n = (long long)k.size();
        for (int r = 0; r < 60; ++r, ++cases) {
            const float t = RandomTime(k);
            const int wrap = int(rnd.Below(4)) - (rnd.Below(20) == 0 ? 1 : 0);   // now and then -1 or 3: no wrap
            const bool smooth = rnd.Below(2) != 0;
            if (!SameShown(al::CurveEvaluateCpp(k.data(), n, wrap, smooth, t), okay_anim_curve_evaluate(k.data(), n, wrap, smooth, t),
                           "evaluate", cases)) ++bad;
            long long ia = -7, ib = -7;
            float ua = -7.0f, ub = -7.0f;
            const bool ra = al::CurveLocateCpp(k.data(), n, wrap, t, ia, ua);
            const bool rb = okay_anim_curve_locate(k.data(), n, wrap, t, &ib, &ub);
            if (ra != rb || ia != ib || !SameShown(ua, ub, "locate", cases)) ++badLoc;
        }
    }
    ReportCount("curve evaluate (6000 curves, 60 times each)", cases, bad);
    ReportCount("curve locate", cases, badLoc);

    // ---- Curves: the reduction of linear ones ------------------------------------------------------------------------
    bad = 0;
    cases = 0;
    static const float tolerances[] = {0.0f, -1.0f, 1e-6f, 0.001f, 0.01f, 0.1f, 0.5f, 2.0f, 100.0f};
    for (int c = 0; c < 4000; ++c) {
        const std::vector<Keyframe> k = RandomCurve(c < 400 ? 4 : 80);
        const long long n = (long long)k.size();
        for (int r = 0; r < 6; ++r, ++cases) {
            const float tol = rnd.Below(10) == 0 ? Odd() : tolerances[rnd.Below(9)];
            const bool smooth = rnd.Below(8) == 0;
            std::vector<long long> ka(k.size() + 1, -9), kb(k.size() + 1, -9);
            const long long ma = al::CurveReduceCpp(k.data(), n, smooth, tol, ka.data());
            const long long mb = okay_anim_curve_reduce(k.data(), n, smooth, tol, kb.data());
            if (ma != mb || ka != kb) ++bad;
        }
    }
    ReportCount("curve reduce (4000 linear curves, 6 tolerances each)", cases, bad);

    // ---- The humanoid's motion --------------------------------------------------------------------------------------
    int badPose = 0, badHip = 0, badFreq = 0, badStart = 0, badLand = 0, poses = 0;
    std::vector<Vec3> a, b;
    for (int i = 0; i < 120000; ++i, ++poses) {
        const bool old = rnd.Below(4) == 0;
        hmo::SetOldGait(old ? 1 : 0);
        static const int moving[] = {1, 2, 3, 7, 17};
        const int state = rnd.Below(3) == 0 ? int(rnd.Below(22)) - 1 : moving[rnd.Below(5)];
        static const float clocks[] = {0.0f, 6.0f, 8.0f, 9.0f, 15.0f, 17.0f, 18.0f, 24.0f, 33.0f, -3.0f};   // the idle glance's edges
        const float t = rnd.Below(10) == 0 ? Odd() : rnd.Below(5) == 0 ? clocks[rnd.Below(10)] : RandF(-50.0f, 400.0f);
        const hmo::Inputs in = RandomInputs();
        hmo::cpp::Pose(state, t, in, a);
        b.assign(hmo::B_COUNT, Vec3{-7.0f, -7.0f, -7.0f});
        okay_anim_motion_pose(state, t, &in, old, b.data());
        if (!SamePose(a, b, "pose", i)) ++badPose;
        if (!SameShown(hmo::cpp::HipY(state, in), okay_anim_motion_hip_y(state, &in, old), "hip y", i)) ++badHip;
        if (!SameShown(hmo::cpp::CycleFreq(state, in.speed, in.runW), okay_anim_motion_cycle_freq(state, in.speed, in.runW, old),
                       "cycle freq", i) ||
            !SameShown(hmo::cpp::NaturalSpeed(state), okay_anim_motion_natural_speed(state), "natural speed", i) ||
            !SameShown(hmo::cpp::JogWeight(in.speed), okay_anim_motion_jog_weight(in.speed), "jog weight", i))
            ++badFreq;
        if (!SameShown(hmo::cpp::StartPhase(state, in.speed), okay_anim_motion_start_phase(state, in.speed, old), "start phase", i)) ++badStart;
        // The landing's knee give on this pose (the engine applies it to walk and run, with landK above 0).
        const float landK = rnd.Below(5) == 0 ? -0.1f : RandF(0.0f, 1.2f);
        std::vector<Vec3> la = a, lb = a;
        const float ya = hmo::cpp::AbsorbLanding(la, landK);
        const float yb = landK <= 0.0f ? 0.0f : okay_anim_motion_absorb_landing(lb.data(), landK);
        if (!SameShown(ya, yb, "landing", i) || !SamePose(la, lb, "landing pose", i)) ++badLand;
    }
    hmo::SetOldGait(0);
    ReportCount("poses (every state, random clocks and inputs)", poses, badPose);
    ReportCount("hip heights", poses, badHip);
    ReportCount("stride frequencies, natural speeds, jog weights", poses, badFreq);
    ReportCount("start phases", poses, badStart);
    ReportCount("landing knee give", poses, badLand);
    bad = 0;
    for (int which = -1; which < 3; ++which) {
        b.assign(hmo::B_COUNT, Vec3{-7.0f, -7.0f, -7.0f});
        const float yb = okay_anim_motion_kneel_pose(which, b.data());
        if (!SameShown(hmo::cpp::KneelPose(which, a), yb, "kneel", which) || !SamePose(a, b, "kneel pose", which)) ++bad;
    }
    ReportCount("kneeling poses", 4, bad);

    // ---- Edges: a stride's exact phase points and the clamps' ends ----------------------------------------------------
    bad = 0;
    cases = 0;
    static const float edgeSpeeds[] = {0.0f, 1.0f, 2.0f, 2.5f, 3.4f, 6.0f, 8.0f};
    for (int old = 0; old < 2; ++old) {
        hmo::SetOldGait(old);
        for (int state : {2, 3, 7, 17})
            for (float v : edgeSpeeds)
                for (int q = 0; q <= 64; ++q, ++cases) {
                    hmo::Inputs in;
                    in.speed = v;
                    in.phase = float(q) / 64.0f;
                    in.runW = state == 3 ? 1.0f : 0.0f;
                    hmo::cpp::Pose(state, 0.0f, in, a);
                    b.assign(hmo::B_COUNT, Vec3{-7.0f, -7.0f, -7.0f});
                    okay_anim_motion_pose(state, 0.0f, &in, old != 0, b.data());
                    if (!SamePose(a, b, "edge pose", cases) ||
                        !SameShown(hmo::cpp::HipY(state, in), okay_anim_motion_hip_y(state, &in, old != 0), "edge hip y", cases))
                        ++bad;
                }
    }
    // A phase exactly where a foot lifts (the stance's end, beta) or lands, for both feet and both gaits.
    for (int old = 0; old < 2; ++old) {
        hmo::SetOldGait(old);
        for (int state : {2, 3, 17})
            for (float v : edgeSpeeds) {
                const float beta = okay::HumanoidMotion::GaitFor(state, v).beta;
                for (float ph : {beta, beta + 0.5f, beta - 0.5f, 0.5f - beta, 1.0f - beta}) {
                    ++cases;
                    hmo::Inputs in;
                    in.speed = v;
                    in.phase = ph;
                    in.runW = state == 3 ? 1.0f : 0.0f;
                    hmo::cpp::Pose(state, 0.0f, in, a);
                    b.assign(hmo::B_COUNT, Vec3{-7.0f, -7.0f, -7.0f});
                    okay_anim_motion_pose(state, 0.0f, &in, old != 0, b.data());
                    if (!SamePose(a, b, "lift-off pose", cases) ||
                        !SameShown(hmo::cpp::HipY(state, in), okay_anim_motion_hip_y(state, &in, old != 0), "lift-off hip y", cases))
                        ++bad;
                }
            }
    }
    hmo::SetOldGait(0);
    // Curves whose keys span exactly Mathf::Epsilon (wrapped) or just under it (not), read outside and inside.
    for (float span : {1e-6f, 9.999999e-7f, 1.0000001e-6f})
        for (int wrap = 0; wrap < 3; ++wrap)
            for (float t : {-1.0f, 0.0f, 5e-7f, 1e-6f, 2e-6f, 3.0f}) {
                ++cases;
                const Keyframe k[3] = {{0.0f, 1.0f}, {span * 0.5f, 3.0f}, {span, 2.0f}};
                long long ia = -7, ib = -7;
                float ua = -7.0f, ub = -7.0f;
                const bool ra = al::CurveLocateCpp(k, 3, wrap, t, ia, ua), rb = okay_anim_curve_locate(k, 3, wrap, t, &ib, &ub);
                if (!SameShown(al::CurveEvaluateCpp(k, 3, wrap, true, t), okay_anim_curve_evaluate(k, 3, wrap, true, t), "span", cases) ||
                    ra != rb || ia != ib || !SameShown(ua, ub, "span locate", cases))
                    ++bad;
            }
    ReportCount("edges (phase sixty-fourths, lift-off, clamp ends, a span of Mathf::Epsilon)", cases, bad);

    if (TimingWanted()) {
        const std::vector<Keyframe> k = [] {
            std::vector<Keyframe> v;
            for (int i = 0; i < 300; ++i) v.push_back({i / 30.0f, std::sin(i * 0.1f)});
            return v;
        }();
        const int n = 2000000;
        volatile float sink = 0.0f;
        double ta = BestSeconds([&] { float s = 0; for (int i = 0; i < n; ++i) s += al::CurveEvaluateCpp(k.data(), 300, 1, true, i * 0.00731f); sink = s; });
        double tb = BestSeconds([&] { float s = 0; for (int i = 0; i < n; ++i) s += okay_anim_curve_evaluate(k.data(), 300, 1, true, i * 0.00731f); sink = s; });
        TimingLine("curve evaluate", ta, tb, double(n), "call");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
