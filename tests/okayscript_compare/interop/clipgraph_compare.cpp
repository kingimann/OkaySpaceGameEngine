// The clip graph's plain-number evaluation (engine/include/okay/Animation/ClipGraphLogic.hpp: clip sampling, blend
// trees, transitions and pose blending) against its OkayScript port (the clip graph part of
// okayscript/engine/animation/animation.okay, compiled with `okayscript build --emit obj` and linked here), on random
// inputs: quaternion keys of every length (zero, tiny, NaN, infinite), slerps between near, far, opposite and equal
// rotations at fractions in and outside 0..1, the reduction of linear rotations at many tolerances, 1D and 2D blend
// trees with repeated and coinciding motions and values on, between and outside them, IK weight curves, speed-matched
// rates, exit times, conditions, layer times and phases, the directional blend's pair and its order, crossfades, and
// many-clip weighted sums landed as override and additive layers at every amount. The C++ copy is compiled here with
// okay.math's sin, cos and acos (clipgraph_compare.okay) in place of the C library's, whose last bit is the library's
// own; then every result must be the same value (a NaN where the other is a NaN; a zero's sign is not compared:
// std::fmin and std::fmax leave it to the library). Integer results must be equal. With OKAY_INTEROP_TIMING=1 it also
// times both sides. Our own code.
#include "c_abi.hpp"
#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

extern "C" {
OKAY_C float okay_test_cg_sinf(float x);
OKAY_C float okay_test_cg_cosf(float x);
OKAY_C float okay_test_cg_acosf(float x);
OKAY_C double okay_test_cg_sin(double x);
OKAY_C double okay_test_cg_acos(double x);
}
namespace testmath {
inline float sin(float x) { return okay_test_cg_sinf(x); }
inline float cos(float x) { return okay_test_cg_cosf(x); }
inline float acos(float x) { return okay_test_cg_acosf(x); }
inline double sin(double x) { return okay_test_cg_sin(x); }
inline double acos(double x) { return okay_test_cg_acos(x); }
} // namespace testmath
#define OKAY_CLIPGRAPH_MATH ::testmath
#include "okay/Animation/ClipGraphLogic.hpp"

using okay::Quat;
using okay::Vec3;
namespace cl = okay::cliplogic;
using cl::IkKey;
using cl::Point2;
using cl::PoseAccum;
using cl::Trs;

extern "C" {
OKAY_C void okay_anim_key_quat(float x, float y, float z, float w, Quat* out);
OKAY_C void okay_anim_track_quat(float x, float y, float z, float w, Quat* out);
OKAY_C void okay_anim_slerp_short(const Quat* a, const Quat* b, float u, Quat* out);
OKAY_C float okay_anim_quat_angle(const Quat* a, const Quat* b);
OKAY_C long long okay_anim_reduce_quat(const Quat* qs, const float* ts, long long n, float tolRad, long long* keep);
OKAY_C void okay_anim_weights_2d(const Point2* m, int n, float px, float py, float* w);
OKAY_C void okay_anim_pick_motions(const Point2* m, int n, float v, int* lo, int* hi, float* w);
OKAY_C float okay_anim_sample_ik_curve(const IkKey* keys, int n, float normTime, float scale);
OKAY_C float okay_anim_match_rate(const Point2* m, int n, const float* w, bool two, float want);
OKAY_C bool okay_anim_exit_time_reached(float normTime, float exitTime, bool looping);
OKAY_C bool okay_anim_cond_holds(int cond, float f, bool b, float value);
OKAY_C float okay_anim_layer_clip_time(float t, float len, bool loop);
OKAY_C float okay_anim_layer_phase(float phase, float dt, float rate, float cycle);
OKAY_C float okay_anim_advance_blend_phase(float prev, float step, bool loop);
OKAY_C void okay_anim_directional_pick(const Point2* m, int n, float mx, float mz, float* w, int* a, int* b, float* blend);
OKAY_C void okay_anim_keep_pair_order(bool havePair, int clipA, int clipB, int lastA, int lastB, int* a, int* b,
                                      float* blend);
OKAY_C void okay_anim_crossfade(const Trs* a, const Trs* b, float bw, Trs* out);
OKAY_C void okay_anim_pose_accum_add(PoseAccum* acc, const Trs* smp, const Trs* first, float wk, bool additive);
OKAY_C bool okay_anim_pose_accum_apply(const PoseAccum* acc, Trs* cur, float amount, bool additive);
}

namespace {

InputRandom rnd(0xC11B6A9F00DULL);

float RandF(float lo, float hi) { return RandIn(rnd, lo, hi); }
bool SameShown(float a, float b, const char* what, int i) { return SameValueShown(a, b, what, i); }
bool SameInt(long long a, long long b, const char* what, int i) {
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %lld, OkayScript %lld\n", what, i, a, b);
    return false;
}
bool SameQ(const Quat& a, const Quat& b, const char* what, int i) {
    bool ok = SameShown(a.x, b.x, what, i);
    ok = SameShown(a.y, b.y, what, i) && ok;
    ok = SameShown(a.z, b.z, what, i) && ok;
    return SameShown(a.w, b.w, what, i) && ok;
}
bool SameV(const Vec3& a, const Vec3& b, const char* what, int i) {
    bool ok = SameShown(a.x, b.x, what, i);
    ok = SameShown(a.y, b.y, what, i) && ok;
    return SameShown(a.z, b.z, what, i) && ok;
}
bool SameTrs(const Trs& a, const Trs& b, const char* what, int i) {
    bool ok = SameV(a.p, b.p, what, i);
    ok = SameQ(a.r, b.r, what, i) && ok;
    return SameV(a.s, b.s, what, i) && ok;
}
bool SameAcc(const PoseAccum& a, const PoseAccum& b, const char* what, int i) {
    bool ok = SameV(a.p, b.p, what, i);
    ok = SameV(a.s, b.s, what, i) && ok;
    ok = SameQ(a.q, b.q, what, i) && ok;
    ok = SameQ(a.ref, b.ref, what, i) && ok;
    ok = SameV(a.rp, b.rp, what, i) && ok;
    ok = SameV(a.rs, b.rs, what, i) && ok;
    ok = SameQ(a.rq, b.rq, what, i) && ok;
    ok = SameQ(a.rref, b.rref, what, i) && ok;
    return SameShown(a.w, b.w, what, i) && ok;
}

// An odd float now and then: NaN, an infinity, a huge or a tiny one, a zero of either sign.
float Odd() {
    switch (rnd.Below(7)) {
        case 0: return std::nanf("");
        case 1: return INFINITY;
        case 2: return -INFINITY;
        case 3: return 1e30f;
        case 4: return -1e-30f;
        case 5: return -0.0f;
        default: return 0.0f;
    }
}
// Mostly in lo..hi; one time in `oddIn` one of `special` or an odd float.
float Val(float lo, float hi, const float* special = nullptr, int ns = 0, unsigned oddIn = 0) {
    if (special && rnd.Below(4) == 0) return special[rnd.Below(unsigned(ns))];
    if (oddIn && rnd.Below(oddIn) == 0) return Odd();
    return RandF(lo, hi);
}
Quat RandUnit() {
    Quat q{RandF(-1, 1), RandF(-1, 1), RandF(-1, 1), RandF(-1, 1)};
    return cl::QNormalized(q);
}
// A rotation near q (a small turn, or the same one, or its negative).
Quat Near(const Quat& q) {
    switch (rnd.Below(4)) {
        case 0: return q;
        case 1: return Quat{-q.x, -q.y, -q.z, -q.w};
        default: {
            static const float es[] = {1e-2f, 4e-3f, 1e-3f, 1e-6f};   // dots on both sides of the slerps' lerp limits
            const float e = es[rnd.Below(4)];
            return cl::QNormalized(Quat{q.x + RandF(-e, e), q.y + RandF(-e, e), q.z + RandF(-e, e), q.w + RandF(-e, e)});
        }
    }
}
Quat RandQuat() {
    const unsigned c = rnd.Below(20);
    if (c == 0) return Quat{Odd(), RandF(-1, 1), RandF(-1, 1), RandF(-1, 1)};
    if (c == 1) return Quat{RandF(-2, 2), RandF(-2, 2), RandF(-2, 2), RandF(-2, 2)};   // not unit
    if (c == 2) return Quat{0, 0, 0, 0};
    return RandUnit();
}
Vec3 RandV(float r) { return Vec3{RandF(-r, r), RandF(-r, r), RandF(-r, r)}; }
Trs RandTrs() {
    Trs t;
    t.p = RandV(3.0f);
    t.r = RandQuat();
    t.s = Vec3{RandF(0.2f, 2.0f), RandF(0.2f, 2.0f), RandF(0.2f, 2.0f)};
    if (rnd.Below(50) == 0) t.p.x = Odd();
    return t;
}
// Motions: grid points, repeats, coinciding ones, random ones.
std::vector<Point2> RandMotions(int n) {
    static const float grid[] = {0.0f, 1.0f, -1.0f, 2.0f, 0.5f, 3.0f, -2.0f};
    std::vector<Point2> m((std::size_t)n);
    for (int i = 0; i < n; ++i) {
        const unsigned c = rnd.Below(6);
        if (c < 2) m[(std::size_t)i] = Point2{grid[rnd.Below(7)], grid[rnd.Below(7)]};
        else if (c == 2 && i > 0) m[(std::size_t)i] = m[rnd.Below(unsigned(i))];
        else if (c == 3 && i > 0) {
            const Point2 o = m[rnd.Below(unsigned(i))];
            m[(std::size_t)i] = Point2{o.x + (rnd.Below(2) ? 5e-5f : 3e-6f), o.y};   // close: around the 1e-6 gap floor
        } else m[(std::size_t)i] = Point2{RandF(-4, 4), RandF(-4, 4)};
    }
    return m;
}

} // namespace

int main() {
    // ---- quaternion keys
    {
        int cases = 0, bad = 0;
        for (int i = 0; i < 200000; ++i) {
            float v[4];
            const unsigned c = rnd.Below(10);
            for (float& x : v) x = c == 0 ? RandF(-1e-8f, 1e-8f) : c == 1 ? Odd() : c == 2 ? 0.0f : RandF(-2, 2);
            if (c == 3) v[rnd.Below(4)] = Odd();
            ++cases;
            Quat a, b, ta, tb;
            a = cl::KeyQuatCpp(v[0], v[1], v[2], v[3]);
            okay_anim_key_quat(v[0], v[1], v[2], v[3], &b);
            ta = cl::TrackQuatCpp(v[0], v[1], v[2], v[3]);
            okay_anim_track_quat(v[0], v[1], v[2], v[3], &tb);
            if (!SameQ(a, b, "key quat", cases) || !SameQ(ta, tb, "track quat", cases)) ++bad;
        }
        ReportCount("key and track quaternions", cases, bad);
    }
    // ---- slerp of two keys, angle between rotations
    {
        int cases = 0, bad = 0, angleBad = 0;
        static const float us[] = {0.0f, 1.0f, 0.5f, -0.25f, 1.25f, 1e-7f, 0.9999999f};
        for (int i = 0; i < 200000; ++i) {
            const Quat a = RandQuat();
            const Quat b = rnd.Below(3) == 0 ? Near(a) : RandQuat();
            const float u = Val(-0.5f, 1.5f, us, 7, 100);
            ++cases;
            Quat r;
            okay_anim_slerp_short(&a, &b, u, &r);
            if (!SameQ(cl::SlerpShortCpp(a, b, u), r, "slerp", cases)) ++bad;
            if (!SameShown(cl::QuatAngleCpp(a, b), okay_anim_quat_angle(&a, &b), "angle", cases)) ++angleBad;
        }
        ReportCount("slerp of two keys", cases, bad);
        ReportCount("angle between rotations", cases, angleBad);
    }
    // ---- reduction of a linear rotation
    {
        int cases = 0, bad = 0;
        static const float tols[] = {1e-4f, 5e-4f, 0.01f, 0.2f, 3.5f, std::nanf("")};
        for (int c = 0; c < 4000; ++c) {
            const int n = 3 + int(rnd.Below(38));
            std::vector<Quat> qs((std::size_t)n);
            std::vector<float> ts((std::size_t)n);
            Quat q = RandUnit();
            const Quat step = cl::QNormalized(Quat{RandF(-0.05f, 0.05f), RandF(-0.05f, 0.05f), RandF(-0.05f, 0.05f), 1.0f});
            float t = RandF(-1, 1);
            for (int i = 0; i < n; ++i) {
                const unsigned k = rnd.Below(10);
                if (i > 0) t += k == 0 ? 0.0f : (k == 1 ? -0.01f : RandF(0.01f, 0.5f));   // repeated and backward times too
                ts[(std::size_t)i] = t;
                if (k < 6) q = cl::QNormalized(step * q);           // on the steady turn
                else if (k < 8) q = Near(q);                         // a wobble or the same rotation negated
                else q = RandUnit();                                 // a jump
                qs[(std::size_t)i] = q;
            }
            for (float tol : tols) {
                ++cases;
                std::vector<long long> ka((std::size_t)n, -7), kb((std::size_t)n, -7);
                const long long ma = cl::ReduceQuatCpp(qs.data(), ts.data(), n, tol, ka.data());
                const long long mb = okay_anim_reduce_quat(qs.data(), ts.data(), n, tol, kb.data());
                bool ok = SameInt(ma, mb, "reduce count", cases);
                for (long long i = 0; ok && i < ma; ++i) ok = SameInt(ka[(std::size_t)i], kb[(std::size_t)i], "reduce keep", cases);
                if (!ok) ++bad;
            }
        }
        // A tolerance exactly the angle of the key a segment would skip: the key stays (strictly over is dropped).
        for (int c = 0; c < 2000; ++c) {
            const Quat qs[3] = {RandUnit(), RandUnit(), RandUnit()};
            const float ts[3] = {0.0f, RandF(0.1f, 0.9f), 1.0f};
            const float tol = cl::QuatAngleCpp(cl::SlerpShortCpp(qs[0], qs[2], ts[1]), qs[1]);
            long long ka[3] = {-7, -7, -7}, kb[3] = {-7, -7, -7};
            ++cases;
            const long long ma = cl::ReduceQuatCpp(qs, ts, 3, tol, ka), mb = okay_anim_reduce_quat(qs, ts, 3, tol, kb);
            bool ok = SameInt(ma, mb, "reduce at tolerance", cases);
            for (long long i = 0; ok && i < ma; ++i) ok = SameInt(ka[i], kb[i], "reduce at tolerance", cases);
            if (!ok) ++bad;
        }
        ReportCount("rotation reduction (4000 rotations, 6 tolerances each; 2000 at their own angle)", cases, bad);
    }
    // ---- 2D blend weights, 1D pairs, speed-matched rates
    {
        int cases = 0, bad = 0, pickBad = 0, rateBad = 0;
        static const float vs[] = {0.0f, 1.0f, -1.0f, 2.0f, 0.5f, 3.0f, -2.0f, 100.0f, -100.0f};
        for (int i = 0; i < 150000; ++i) {
            const int n = int(rnd.Below(10));
            const std::vector<Point2> m = RandMotions(n);
            auto at = [&m](int k) { return m[(std::size_t)k]; };
            const float px = Val(-5, 5, vs, 9, 200), py = Val(-5, 5, vs, 9, 200);
            ++cases;
            std::vector<float> wa((std::size_t)n, 0.0f), wb((std::size_t)n, 0.0f);
            cl::Weights2DCpp(n, at, px, py, wa.data());
            okay_anim_weights_2d(m.data(), n, px, py, wb.data());
            bool ok = true;
            for (int k = 0; k < n; ++k) ok = SameShown(wa[(std::size_t)k], wb[(std::size_t)k], "weights 2d", cases) && ok;
            if (!ok) ++bad;
            int la = -9, ha = -9, lb = -9, hb = -9;
            float xa = -9, xb = -9;
            const float v = n > 0 && rnd.Below(3) == 0 ? m[rnd.Below(unsigned(n))].x : px;
            cl::PickMotionsCpp(n, at, v, la, ha, xa);
            okay_anim_pick_motions(m.data(), n, v, &lb, &hb, &xb);
            if (!SameInt(la, lb, "pick lo", cases) || !SameInt(ha, hb, "pick hi", cases) || !SameShown(xa, xb, "pick w", cases))
                ++pickBad;
            const bool two = rnd.Below(2) != 0;
            const float want = Val(0, 8, vs, 9, 100);
            if (!SameShown(cl::MatchRateCpp(n, at, wa.data(), two, want), okay_anim_match_rate(m.data(), n, wa.data(), two, want),
                           "match rate", cases))
                ++rateBad;
        }
        ReportCount("2D blend weights", cases, bad);
        ReportCount("1D blend pairs", cases, pickBad);
        ReportCount("speed-matched rates", cases, rateBad);
    }
    // ---- IK weight curves
    {
        int cases = 0, bad = 0;
        static const float ts[] = {0.0f, 1.0f, 0.5f, -0.5f, 2.0f, 2.75f, -3.25f, 0.99999994f};
        for (int i = 0; i < 200000; ++i) {
            const int n = int(rnd.Below(9));
            std::vector<IkKey> k((std::size_t)n);
            float t = RandF(-0.1f, 0.3f);
            for (int j = 0; j < n; ++j) {
                const unsigned c = rnd.Below(8);
                if (j > 0) t += c == 0 ? 0.0f : c == 1 ? (rnd.Below(2) ? 5e-6f : 5e-5f) : c == 2 ? -0.05f : RandF(0.01f, 0.4f);
                k[(std::size_t)j] = IkKey{t, Val(-0.3f, 1.3f, nullptr, 0, 60)};
            }
            const float nt = n > 0 && rnd.Below(4) == 0 ? k[rnd.Below(unsigned(n))].t : Val(-3, 4, ts, 8, 60);
            const float scale = Val(-0.5f, 1.5f, nullptr, 0, 60);
            ++cases;
            if (!SameShown(cl::SampleIkCurveCpp(k.data(), n, nt, scale), okay_anim_sample_ik_curve(k.data(), n, nt, scale),
                           "ik curve", cases))
                ++bad;
        }
        ReportCount("IK weight curves", cases, bad);
    }
    // ---- exit times and conditions
    {
        int cases = 0, bad = 0, condBad = 0;
        static const float times[] = {0.0f, 1.0f, 0.75f, 2.75f, 3.0f, -0.25f, 0.99999994f, 1.0000001f};
        static const float vals[] = {0.0f, 0.5f, -0.5f, 1.5f, 2.5f, -2.5f, 0.49999997f, 1.0f, -1.0f, 3.0f, 2e9f, -2e9f};
        for (int i = 0; i < 200000; ++i) {
            const float nt = Val(-2, 5, times, 8, 60), et = Val(-0.5f, 2.5f, times, 8, 60);
            const bool looping = rnd.Below(2) != 0;
            ++cases;
            if (cl::ExitTimeReachedCpp(nt, et, looping) != okay_anim_exit_time_reached(nt, et, looping)) {
                ++bad;
                if (bad < 10) std::printf("  exit time #%d: %.9g %.9g %d\n", cases, nt, et, looping);
            }
            const int cond = int(rnd.Below(10));   // every kind, and two that are not conditions
            float f = Val(-4, 4, vals, 12, 0), v = Val(-4, 4, vals, 12, 0);
            if (cond != 7 && cond != 8 && rnd.Below(30) == 0) f = Odd();   // ints beyond int's range are the platform's
            const bool b = rnd.Below(2) != 0;
            if (cl::CondHoldsCpp(cond, f, b, v) != okay_anim_cond_holds(cond, f, b, v)) {
                ++condBad;
                if (condBad < 10) std::printf("  condition #%d: %d %.9g %d %.9g\n", cases, cond, f, b, v);
            }
        }
        ReportCount("exit times", cases, bad);
        ReportCount("conditions", cases, condBad);
    }
    // ---- the int rounding of conditions against its specification (halves away from zero), not against a C runtime:
    // a Windows lroundf rounded 0.49999997f up to 1 (PR #1613)
    {
        struct { float x; int want; } const spec[] = {
            {0.0f, 0}, {-0.0f, 0}, {0.49999997f, 0}, {-0.49999997f, 0}, {0.5f, 1}, {-0.5f, -1}, {1.4999999f, 1},
            {1.5f, 2}, {-1.5f, -2}, {2.5f, 3}, {-2.5f, -3}, {8388607.5f, 8388608}, {-8388607.5f, -8388608},
            {8388609.0f, 8388609}, {16777216.0f, 16777216}, {2e9f, 2000000000}, {-2e9f, -2000000000}};
        int bad = 0, n = 0;
        for (const auto& c : spec) {
            ++n;
            if (cl::RoundHalfAwayInt(c.x) != c.want) {
                ++bad;
                std::printf("  RoundHalfAwayInt(%.9g) = %d, want %d\n", c.x, cl::RoundHalfAwayInt(c.x), c.want);
            }
        }
        ReportCount("int rounding against its specification", n, bad);
    }
    // ---- layer clip times and phases, blend phases
    {
        int cases = 0, bad = 0;
        static const float sp[] = {0.0f, 1.0f, -1.0f, 0.5f, 2.0f, 1.0000001f, 0.99999994f, -0.0f};
        for (int i = 0; i < 200000; ++i) {
            const float t = Val(-10, 10, sp, 8, 50);
            float len = Val(0.01f, 5, sp, 8, 0);
            if (!(len > 0.0f)) len = 1.0f;   // the caller only asks for a length above zero
            const bool loop = rnd.Below(2) != 0;
            const float ph = Val(-0.5f, 1.5f, sp, 8, 50), dt = Val(0, 0.1f, sp, 8, 50), rate = Val(-3, 3, sp, 8, 50),
                        cycle = Val(-1, 3, sp, 8, 50), step = Val(-1.5f, 1.5f, sp, 8, 50);
            ++cases;
            bool ok = SameShown(cl::LayerClipTimeCpp(t, len, loop), okay_anim_layer_clip_time(t, len, loop), "layer time", cases);
            ok = SameShown(cl::LayerPhaseCpp(ph, dt, rate, cycle), okay_anim_layer_phase(ph, dt, rate, cycle), "layer phase", cases) && ok;
            ok = SameShown(cl::AdvanceBlendPhaseCpp(ph, step, loop), okay_anim_advance_blend_phase(ph, step, loop), "blend phase",
                           cases) && ok;
            if (!ok) ++bad;
        }
        ReportCount("layer times, layer phases, blend phases", cases, bad);
    }
    // ---- the directional blend's pair
    {
        int cases = 0, bad = 0, orderBad = 0;
        static const float speeds[] = {0.0f, 0.2f, 1.5f, 3.0f, 6.0f, 0.1f};
        for (int i = 0; i < 150000; ++i) {
            const int n = 2 + int(rnd.Below(6));
            std::vector<Point2> m;
            if (rnd.Below(2)) {   // the engine's layout: idle, walk, run, strafes, backs (walk at wAt, run at rAt)
                const float wAt = RandF(0.2f, 2.0f), rAt = wAt + RandF(0.2f, 4.0f);
                const Point2 all[7] = {{0, 0}, {0, -wAt}, {0, -rAt}, {-wAt, 0}, {wAt, 0}, {0, wAt}, {0, rAt}};
                for (int k = 0; k < 7; ++k) if (k < 2 || rnd.Below(3)) m.push_back(all[k]);
            } else m = RandMotions(n);
            const int nm = (int)m.size();
            auto at = [&m](int k) { return m[(std::size_t)k]; };
            const float spd = Val(0, 7, speeds, 6, 0), ang = RandF(-200, 200) * 0.017453292f;
            float mx = spd * std::sin(ang), mz = -spd * std::cos(ang);
            if (rnd.Below(40) == 0) mx = Odd();
            ++cases;
            std::vector<float> wa((std::size_t)nm, -5.0f), wb((std::size_t)nm, -5.0f);
            int a1 = -9, b1 = -9, a2 = -9, b2 = -9;
            float x1 = -9, x2 = -9;
            cl::DirectionalPickCpp(nm, at, mx, mz, wa.data(), a1, b1, x1);
            okay_anim_directional_pick(m.data(), nm, mx, mz, wb.data(), &a2, &b2, &x2);
            bool ok = SameInt(a1, a2, "dir a", cases) && SameInt(b1, b2, "dir b", cases) && SameShown(x1, x2, "dir blend", cases);
            for (int k = 0; k < nm; ++k) ok = SameShown(wa[(std::size_t)k], wb[(std::size_t)k], "dir w", cases) && ok;
            if (!ok) ++bad;
            // The order kept from last frame: clips are small numbers so they match now and then.
            const bool have = rnd.Below(4) != 0;
            const int ca = int(rnd.Below(4)), cb = int(rnd.Below(4)), la = int(rnd.Below(4)), lb = int(rnd.Below(4));
            // Any pair, the same motion twice too (then both clips are the same one, as in the engine).
            const int ra = int(rnd.Below(3)), rb = int(rnd.Below(3));
            const int ca2 = ca, cb2 = ra == rb ? ca : cb;
            int pa = ra, pb = rb, qa = ra, qb = rb;
            float pw = x1, qw = x1;
            cl::KeepPairOrderCpp(have, ca2, cb2, la, lb, pa, pb, pw);
            okay_anim_keep_pair_order(have, ca2, cb2, la, lb, &qa, &qb, &qw);
            if (!SameInt(pa, qa, "order a", cases) || !SameInt(pb, qb, "order b", cases) || !SameShown(pw, qw, "order blend", cases))
                ++orderBad;
        }
        ReportCount("directional blend pairs", cases, bad);
        ReportCount("pair order kept", cases, orderBad);
    }
    // ---- crossfades
    {
        int cases = 0, bad = 0;
        static const float bws[] = {0.0f, 1.0f, 0.5f, -0.1f, 1.1f};
        for (int i = 0; i < 200000; ++i) {
            const Trs a = RandTrs();
            Trs b = RandTrs();
            if (rnd.Below(4) == 0) b.r = Near(a.r);
            const float bw = Val(0, 1, bws, 5, 100);
            ++cases;
            Trs o;
            okay_anim_crossfade(&a, &b, bw, &o);
            if (!SameTrs(cl::CrossfadeCpp(a, b, bw), o, "crossfade", cases)) ++bad;
        }
        ReportCount("crossfades", cases, bad);
    }
    // ---- many-clip weighted sums and how they land (override and additive layers)
    {
        int cases = 0, bad = 0, applyBad = 0;
        static const float amounts[] = {1.0f, 0.999f, 0.9989999f, 0.0f, 0.5f, -0.5f, 1.5f};
        static const float ws[] = {1.0f, 0.5f, 1e-7f, 2.0f, 1e-6f};
        for (int i = 0; i < 100000; ++i) {
            const bool additive = rnd.Below(2) != 0;
            const int k = 1 + int(rnd.Below(5));
            PoseAccum aa, ab;
            const Trs start = RandTrs();
            aa.ref = ab.ref = start.r;   // the engine starts the reference at the bone's rotation
            bool ok = true;
            for (int j = 0; j < k; ++j) {
                Trs smp = RandTrs(), first = RandTrs();
                if (j > 0 && rnd.Below(3) == 0) smp.r = Near(aa.ref);
                float wk = Val(0.01f, 1.0f, ws, 5, 0);
                if (rnd.Below(200) == 0) wk = std::nanf("");
                cl::PoseAccumAddCpp(aa, smp, first, wk, additive);
                okay_anim_pose_accum_add(&ab, &smp, &first, wk, additive);
                ok = SameAcc(aa, ab, "pose sum", cases + 1) && ok;
            }
            ++cases;
            if (!ok) ++bad;
            const float amount = Val(0, 1, amounts, 7, 100);
            Trs ca = RandTrs();
            Trs cb = ca;
            const bool ra = cl::PoseAccumApplyCpp(aa, ca, amount, additive);
            const bool rb = okay_anim_pose_accum_apply(&aa, &cb, amount, additive);
            if (ra != rb || !SameTrs(ca, cb, "pose apply", cases)) ++applyBad;
        }
        ReportCount("weighted pose sums", cases, bad);
        ReportCount("sums landed on the bone (override and additive, every amount)", cases, applyBad);
    }

    if (TimingWanted()) {
        const int n = 2000000;
        volatile float sink = 0.0f;
        const Quat qa = cl::QNormalized(Quat{0.1f, 0.2f, 0.3f, 0.9f}), qb = cl::QNormalized(Quat{-0.4f, 0.1f, 0.2f, 0.8f});
        double ta = BestSeconds([&] { float s = 0; for (int i = 0; i < n; ++i) s += cl::SlerpShortCpp(qa, qb, i * 4.9e-7f).x; sink = s; });
        double tb = BestSeconds([&] {
            float s = 0;
            for (int i = 0; i < n; ++i) { Quat r; okay_anim_slerp_short(&qa, &qb, i * 4.9e-7f, &r); s += r.x; }
            sink = s;
        });
        TimingLine("slerp short", ta, tb, double(n), "call");
        const std::vector<Point2> m = {{0, 0}, {0, -1.4f}, {0, -4}, {-1.4f, 0}, {1.4f, 0}, {0, 1.4f}, {0, 4}};
        auto at = [&m](int k) { return m[(std::size_t)k]; };
        float w[7];
        ta = BestSeconds([&] { float s = 0; for (int i = 0; i < n / 4; ++i) { cl::Weights2DCpp(7, at, i * 1e-6f, -1.0f, w); s += w[1]; } sink = s; });
        tb = BestSeconds([&] { float s = 0; for (int i = 0; i < n / 4; ++i) { okay_anim_weights_2d(m.data(), 7, i * 1e-6f, -1.0f, w); s += w[1]; } sink = s; });
        TimingLine("weights 2d (7)", ta, tb, double(n / 4), "call");
        const Trs t1{{1, 2, 3}, qa, {1, 1, 1}}, t2{{2, 1, 0}, qb, {1, 1, 1}};
        ta = BestSeconds([&] {
            float s = 0;
            for (int i = 0; i < n; ++i) {
                PoseAccum a; cl::PoseAccumAddCpp(a, t1, t1, 0.3f, false); cl::PoseAccumAddCpp(a, t2, t2, 0.7f, false);
                Trs c = t1; cl::PoseAccumApplyCpp(a, c, 0.5f, false); s += c.r.x;
            }
            sink = s;
        });
        tb = BestSeconds([&] {
            float s = 0;
            for (int i = 0; i < n; ++i) {
                PoseAccum a; okay_anim_pose_accum_add(&a, &t1, &t1, 0.3f, false); okay_anim_pose_accum_add(&a, &t2, &t2, 0.7f, false);
                Trs c = t1; okay_anim_pose_accum_apply(&a, &c, 0.5f, false); s += c.r.x;
            }
            sink = s;
        });
        TimingLine("pose blend bone", ta, tb, double(n), "bone");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
