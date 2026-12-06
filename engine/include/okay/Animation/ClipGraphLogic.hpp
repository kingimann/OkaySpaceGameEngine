#pragma once
// The clip and clip-graph evaluation that runs on plain numbers (no scene), in two copies: the OkayScript one (the
// "clip graph" part of okayscript/engine/animation/animation.okay, built into the engine with the rest of that file as
// OKAY_OKAYSCRIPT_ANIMATION) and the C++ one here, which stays as the fallback and is the reference the comparison
// test checks the OkayScript one against (tests/okayscript_compare/interop/clipgraph_compare.cpp). What is here:
//   - Clip sampling (AnimationClip.hpp): a key's unit quaternion, the per-component quaternion track's normalisation,
//     the shorter-arc slerp of two keys (in double), the angle between two rotations and the greedy reduction of a
//     linear quaternion rotation.
//   - Blend trees and transitions (AnimStateMachine.hpp): the 2D gradient-band weights, the 1D pair a parameter falls
//     between, an IK weight curve, a speed-matched tree's playback rate, a transition's exit time and its parameter
//     conditions, a layer motion's clip time and phase.
//   - Blending poses (ModelAnimator.hpp, engine/src/Components/ModelAnimatorUpdate.cpp): the blend phase, the
//     directional locomotion blend's two strongest motions and the weight between them, the two-clip crossfade of one
//     bone, and the weighted sum of many clips' samples for one bone with how it lands on the bone (a layer's amount,
//     override or additive).
// Which copy runs is the Animation switch (AnimationLogic.hpp: OKAY_OKAYSCRIPT_ANIMATION=1 at start-up runs the
// OkayScript one; C++ is the default, CLAUDE.md rule 2b).
//
// The transcendental functions go through OKAY_CLIPGRAPH_MATH (std unless a file defines it before including this),
// so the comparison test can give both copies the same sin, cos and acos and ask for the same bits. Only
// standard-library and okay/Math headers. Written from our own C++ (the members named above, moved here with the same
// tests and float operations in the same order). No outside source. Our own code.
#include "okay/Animation/AnimationLogic.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Math/Vec3.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#ifndef OKAY_CLIPGRAPH_MATH
#define OKAY_CLIPGRAPH_MATH std
#endif

namespace okay {
namespace cliplogic {

namespace cgm = OKAY_CLIPGRAPH_MATH;

/// A blend-tree motion's place: its threshold (1D) or the point (threshold, posY) in 2D.
struct Point2 { float x = 0.0f, y = 0.0f; };
/// One key of an IK weight curve: normalized clip time and weight (AnimStateMachine::State::IkKey).
struct IkKey { float t = 0.0f; float w = 1.0f; };
/// One bone's local transform.
struct Trs {
    Vec3 p{0, 0, 0};
    Quat r{0, 0, 0, 1};
    Vec3 s{1, 1, 1};
};
/// One bone's running weighted sum while many clips are blended (ModelAnimator::PoseWeighted). `ref`: the first
/// sample's rotation, which the others are flipped towards; the r* fields are the clips' first frames (additive).
struct PoseAccum {
    Vec3 p{0, 0, 0}, s{0, 0, 0};
    Quat q{0, 0, 0, 0};
    Quat ref{0, 0, 0, 1};
    Vec3 rp{0, 0, 0}, rs{0, 0, 0};
    Quat rq{0, 0, 0, 0};
    Quat rref{0, 0, 0, 1};
    float w = 0.0f;
};
/// AnimStateMachine::Cond as a number (only the ones decided by a parameter's value are here).
enum CondKind {
    kCondFloatGreater = 1, kCondFloatLess = 2, kCondBoolTrue = 3, kCondBoolFalse = 4, kCondAlways = 6,
    kCondIntEquals = 7, kCondIntNotEquals = 8
};

// ---- Quaternion helpers (okay::Quat's own operations, written out so both copies do the same ones) ----------------

/// Quat::Normalized.
inline Quat QNormalized(const Quat& q) {
    const float m = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(m >= 1e-6f)) return Quat{0, 0, 0, 1};
    return Quat{q.x / m, q.y / m, q.z / m, q.w / m};
}
/// Quat::Slerp, with the transcendental functions from OKAY_CLIPGRAPH_MATH.
inline Quat SlerpCpp(const Quat& a, Quat b, float t) {
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) { b = Quat{-b.x, -b.y, -b.z, -b.w}; dot = -dot; }
    if (dot > 0.9995f)
        return QNormalized(Quat{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                                a.w + (b.w - a.w) * t});
    const float theta0 = cgm::acos(dot);
    const float theta = theta0 * t;
    const float sinT = cgm::sin(theta);
    const float sinT0 = cgm::sin(theta0);
    const float s0 = cgm::cos(theta) - dot * sinT / sinT0;
    const float s1 = sinT / sinT0;
    return Quat{a.x * s0 + b.x * s1, a.y * s0 + b.y * s1, a.z * s0 + b.z * s1, a.w * s0 + b.w * s1};
}

// ---- Clip sampling (AnimationClip.hpp) ----------------------------------------------------------------------------

/// A unit quaternion from four raw key values (zero length -> identity).
inline Quat KeyQuatCpp(float x, float y, float z, float w) {
    const float n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n < 1e-8f) return Quat{0.0f, 0.0f, 0.0f, 1.0f};
    return Quat{x / n, y / n, z / n, w / n};
}
/// The per-component quaternion track's value made unit length (a zero length keeps x, y, z and sets w to 1).
inline Quat TrackQuatCpp(float x, float y, float z, float w) {
    float ln = std::sqrt(x * x + y * y + z * z + w * w);
    if (ln < 1e-8f) { w = 1.0f; ln = 1.0f; }
    return Quat{x / ln, y / ln, z / ln, w / ln};
}
/// Spherical interpolation from a to b by u along the shorter arc, in double. Written from the definition: with
/// cos(theta) = a.b (b negated first when the dot is negative, since q and -q are the same rotation), the point at
/// angle u*theta on the great circle is a*sin((1-u)theta)/sin(theta) + b*sin(u*theta)/sin(theta). Very small arcs fall
/// back to a normalised lerp, which is exact to float precision there.
inline Quat SlerpShortCpp(const Quat& a, Quat b, float u) {
    double d = (double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z + (double)a.w * b.w;
    if (d < 0.0) { b = Quat{-b.x, -b.y, -b.z, -b.w}; d = -d; }
    double wa = 1.0 - u, wb = u;
    if (d < 0.99999) {
        const double th = cgm::acos(d > 1.0 ? 1.0 : d), s = cgm::sin(th);
        wa = cgm::sin((1.0 - u) * th) / s;
        wb = cgm::sin(u * th) / s;
    }
    const double x = wa * a.x + wb * b.x, y = wa * a.y + wb * b.y, z = wa * a.z + wb * b.z, w = wa * a.w + wb * b.w;
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n < 1e-12) return a;
    return Quat{(float)(x / n), (float)(y / n), (float)(z / n), (float)(w / n)};
}
/// Angle in radians between two unit quaternions (as rotations).
inline float QuatAngleCpp(const Quat& a, const Quat& b) {
    const double d = std::fabs((double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z + (double)a.w * b.w);
    return (float)(2.0 * cgm::acos(d > 1.0 ? 1.0 : d));
}
/// Greedy reduction of a linear quaternion rotation (n >= 3 keys, tolRad > 0): extend each kept segment while the
/// slerp between its ends stays within `tolRad` of every key it skips. Writes the kept key indices (the first and the
/// last always) to `keep` (room for n) and returns how many.
inline long long ReduceQuatCpp(const Quat* qs, const float* ts, long long n, float tolRad, long long* keep) {
    long long m = 0;
    keep[m++] = 0;
    long long a = 0;
    while (a + 1 < n) {
        long long b = a + 1;
        while (b + 1 < n) {
            const long long c = b + 1;
            const float span = ts[c] - ts[a];
            bool fits = span > 0.0f;
            for (long long i = a + 1; i < c && fits; ++i)
                if (QuatAngleCpp(SlerpShortCpp(qs[a], qs[c], (ts[i] - ts[a]) / span), qs[i]) > tolRad) fits = false;
            if (!fits) break;
            b = c;
        }
        keep[m++] = b;
        a = b;
    }
    return m;
}

// ---- Blend trees and transitions (AnimStateMachine.hpp) ----------------------------------------------------------
// `at(i)` gives motion i's Point2, so the engine reads its motions in place and the test reads plain arrays.

/// 2D blend weights (freeform cartesian, gradient band): every motion gets a weight from where p sits relative to
/// all the others; they sum to 1. Outside every band the nearest motion gets 1 (the others keep their tiny weights).
template <class At>
inline void Weights2DCpp(int n, const At& at, float px, float py, float* w) {
    if (n <= 0) return;
    float sum = 0.0f;
    for (int i = 0; i < n; ++i) {
        const Point2 mi = at(i);
        float wi = 1.0f;
        for (int j = 0; j < n && wi > 0.0f; ++j) {
            if (i == j) continue;
            const Point2 mj = at(j);
            const float vx = mj.x - mi.x, vy = mj.y - mi.y;
            const float l2 = vx * vx + vy * vy;
            if (l2 < 1e-8f) continue;
            const float h = 1.0f - ((px - mi.x) * vx + (py - mi.y) * vy) / l2;
            wi = std::fmin(wi, h < 0.0f ? 0.0f : (h > 1.0f ? 1.0f : h));
        }
        w[i] = wi; sum += wi;
    }
    if (sum > 1e-6f) { for (int i = 0; i < n; ++i) w[i] /= sum; return; }
    int best = 0; float bd = 1e30f;
    for (int i = 0; i < n; ++i) {
        const Point2 mi = at(i);
        const float dx = px - mi.x, dy = py - mi.y, d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; }
    }
    w[best] = 1.0f;
}
/// Which two motions (indices, in threshold order with ties kept in index order) a 1D blend value falls between,
/// and the weight of the upper one. -1, -1 with no motions (or a NaN value).
template <class At>
inline void PickMotionsCpp(int n, const At& at, float v, int& lo, int& hi, float& w) {
    lo = hi = -1; w = 0.0f;
    if (n <= 0) return;
    std::vector<int> order(n);
    for (int i = 0; i < n; ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return at(a).x < at(b).x; });
    if (v <= at(order.front()).x) { lo = hi = order.front(); return; }
    if (v >= at(order.back()).x)  { lo = hi = order.back(); return; }
    for (int k = 0; k + 1 < n; ++k) {
        const float a = at(order[k]).x, b = at(order[k + 1]).x;
        if (v >= a && v <= b) {
            lo = order[k]; hi = order[k + 1];
            w = b - a > 1e-6f ? (v - a) / (b - a) : 0.0f;
            return;
        }
    }
}
/// An IK weight curve at a normalized time (past 1 on a loop). No keys: `scale`; otherwise the keys (0..1 over the
/// clip) lerped and multiplied by `scale`, both clamped to 0..1.
inline float SampleIkCurveCpp(const IkKey* keys, int n, float normTime, float scale) {
    scale = std::fmin(std::fmax(scale, 0.0f), 1.0f);
    if (n <= 0) return scale;
    float t = normTime - std::floor(normTime);
    if (t < 0.0f) t += 1.0f;
    auto clampw = [](float x) { return std::fmin(std::fmax(x, 0.0f), 1.0f); };
    if (t <= keys[0].t) return clampw(keys[0].w) * scale;
    if (t >= keys[n - 1].t) return clampw(keys[n - 1].w) * scale;
    for (int i = 1; i < n; ++i) {
        if (t <= keys[i].t) {
            const float a = keys[i - 1].t, b = keys[i].t;
            const float u = (b - a) > 1e-5f ? (t - a) / (b - a) : 0.0f;
            return clampw(keys[i - 1].w + (keys[i].w - keys[i - 1].w) * u) * scale;
        }
    }
    return clampw(keys[n - 1].w) * scale;
}
/// A speed-matched tree's playback rate: the wanted speed over the speed its weighted motions move at (their
/// distance from the origin), or 1 when they barely move. `two`: a 2D tree (posY counts).
template <class At>
inline float MatchRateCpp(int n, const At& at, const float* w, bool two, float want) {
    float have = 0.0f;
    for (int i = 0; i < n; ++i) {
        const Point2 mi = at(i);
        const float y = two ? mi.y : 0.0f;
        have += w[i] * std::sqrt(mi.x * mi.x + y * y);
    }
    return have > 1e-4f ? want / have : 1.0f;
}
/// Whether a transition's exit time has come: a looping state tests the place in its current loop (an exit time
/// below 1), a one-shot the total.
inline bool ExitTimeReachedCpp(float normTime, float exitTime, bool looping) {
    float t = normTime;
    if (looping && exitTime < 1.0f) t = t - std::floor(t);
    return !(t < exitTime);
}
/// A float rounded to the nearest int, halves away from zero, as std::lround is specified. Done here rather than by
/// std::lround because a Windows C runtime's lroundf rounded 0.49999997f up to 1 (seen in clipgraph_compare on Windows,
/// PR #1613); x - trunc(x) is exact in float, so this gives the specified answer on every platform. For |x| inside int.
inline int RoundHalfAwayInt(float x) {
    float t = std::trunc(x);
    float d = x - t;
    if (d >= 0.5f) t += 1.0f;
    else if (d <= -0.5f) t -= 1.0f;
    return (int)t;
}
/// A transition condition decided by a parameter's value: `f` the float parameter (ints are it rounded), `b` the
/// bool one. Clip end and triggers need the machine and are not here.
inline bool CondHoldsCpp(int cond, float f, bool b, float value) {
    switch (cond) {
        case kCondFloatGreater: return f > value;
        case kCondFloatLess: return f < value;
        case kCondBoolTrue: return b;
        case kCondBoolFalse: return !b;
        case kCondAlways: return true;
        case kCondIntEquals: return RoundHalfAwayInt(f) == RoundHalfAwayInt(value);
        case kCondIntNotEquals: return RoundHalfAwayInt(f) != RoundHalfAwayInt(value);
        default: return false;
    }
}
/// A layer motion's time in a clip of length `len` > 0: wrapped into [0, len) when it loops, clamped otherwise.
inline float LayerClipTimeCpp(float t, float len, bool loop) {
    return loop ? std::fmod(std::fmod(t, len) + len, len) : std::fmin(std::fmax(t, 0.0f), len);
}
/// A layer blend tree's shared phase after `dt` seconds at `rate` over a cycle of `cycle` seconds.
inline float LayerPhaseCpp(float phase, float dt, float rate, float cycle) {
    return std::fmod(phase + dt * rate / std::fmax(cycle, 1e-4f), 1.0f);
}

// ---- Blending poses (ModelAnimator) -------------------------------------------------------------------------------

/// The shared phase of a blend after a step: looping trees wrap so the feet stay in step; a one-shot stops at its
/// ends (it does not sample the first frame on the frame it finishes).
inline float AdvanceBlendPhaseCpp(float prev, float step, bool loop) {
    float next = prev + step;
    if (!loop) return next >= 1.0f ? 1.0f : (next < 0.0f ? 0.0f : next);
    next = std::fmod(next, 1.0f);
    if (next < 0.0f) next += 1.0f;
    return next;
}
/// The directional locomotion blend (ModelAnimator::DirectionalBlendStep): the gradient-band weight of each of the
/// n >= 2 motions at the move (mx, mz) into w (not normalised), the two strongest a and b (ties go to the later one;
/// outside every band the nearest motion, alone) and how much of b to play.
template <class At>
inline void DirectionalPickCpp(int n, const At& at, float mx, float mz, float* w, int& a, int& b, float& blend) {
    float sum = 0.0f;
    for (int i = 0; i < n; ++i) {
        const Point2 mi = at(i);
        float wi = 1.0f;
        for (int j = 0; j < n && wi > 0.0f; ++j) {
            if (i == j) continue;
            const Point2 mj = at(j);
            const float vx = mj.x - mi.x, vy = mj.y - mi.y;
            const float l2 = vx * vx + vy * vy;
            if (l2 < 1e-8f) continue;
            float h = 1.0f - ((mx - mi.x) * vx + (mz - mi.y) * vy) / l2;
            if (h < 0.0f) h = 0.0f;
            if (h > 1.0f) h = 1.0f;
            wi = std::fmin(wi, h);
        }
        w[i] = wi; sum += wi;
    }
    a = 0; b = 0;
    if (sum <= 1e-6f) {
        float best = 1e30f;
        for (int i = 0; i < n; ++i) {
            const Point2 mi = at(i);
            const float dx = mx - mi.x, dy = mz - mi.y, d = dx * dx + dy * dy;
            if (d < best) { best = d; a = i; }
        }
        b = a; w[a] = 1.0f;
    } else {
        float wa = -1.0f, wb = -1.0f;
        for (int i = 0; i < n; ++i) {
            if (w[i] >= wa) { wb = wa; b = a; wa = w[i]; a = i; }
            else if (w[i] > wb) { wb = w[i]; b = i; }
        }
    }
    const float wa = w[a], wb = (a == b) ? 0.0f : w[b];
    blend = (wa + wb) > 1e-4f ? wb / (wa + wb) : 0.0f;
}
/// The two winners trade places when their weights cross; the blend is "how much of b", so a swap would turn 0.49
/// of the strafe into 0.51 of the walk and pop the pose. Keep last frame's clip order (lastA, lastB) and flip the
/// weight. clipA, clipB: the clips of motions a and b.
inline void KeepPairOrderCpp(bool havePair, int clipA, int clipB, int lastA, int lastB, int& a, int& b, float& blend) {
    if (havePair && a != b && clipA == lastB && clipB == lastA) {
        const int tmp = a; a = b; b = tmp;
        blend = 1.0f - blend;
    }
}
/// One bone of a two-clip crossfade: position and scale lerped, rotation the shorter-arc normalised lerp, by bw.
inline Trs CrossfadeCpp(const Trs& A, const Trs& B, float bw) {
    Quat rB = B.r;
    const Quat& rA = A.r;
    const float dq = rA.x * rB.x + rA.y * rB.y + rA.z * rB.z + rA.w * rB.w;
    if (dq < 0.0f) { rB.x = -rB.x; rB.y = -rB.y; rB.z = -rB.z; rB.w = -rB.w; }
    Trs o;
    o.p = Vec3{A.p.x + (B.p.x - A.p.x) * bw, A.p.y + (B.p.y - A.p.y) * bw, A.p.z + (B.p.z - A.p.z) * bw};
    o.s = Vec3{A.s.x + (B.s.x - A.s.x) * bw, A.s.y + (B.s.y - A.s.y) * bw, A.s.z + (B.s.z - A.s.z) * bw};
    o.r = QNormalized(Quat{rA.x + (rB.x - rA.x) * bw, rA.y + (rB.y - rA.y) * bw, rA.z + (rB.z - rA.z) * bw,
                           rA.w + (rB.w - rA.w) * bw});
    return o;
}
/// Add one clip's sample of a bone, weight wk > 0, to its running sum. The first sample's rotation is the reference
/// the others are flipped towards (q and -q are the same rotation). `first`: the clip's first frame (additive).
inline void PoseAccumAddCpp(PoseAccum& a, const Trs& smp, const Trs& first, float wk, bool additive) {
    Quat r = smp.r;
    if (a.w == 0.0f) a.ref = r;
    if (Quat::Dot(a.ref, r) < 0.0f) r = Quat{-r.x, -r.y, -r.z, -r.w};
    a.p = Vec3{a.p.x + smp.p.x * wk, a.p.y + smp.p.y * wk, a.p.z + smp.p.z * wk};
    a.s = Vec3{a.s.x + smp.s.x * wk, a.s.y + smp.s.y * wk, a.s.z + smp.s.z * wk};
    a.q = Quat{a.q.x + r.x * wk, a.q.y + r.y * wk, a.q.z + r.z * wk, a.q.w + r.w * wk};
    if (additive) {
        Quat rr = first.r;
        if (a.w == 0.0f) a.rref = rr;
        if (Quat::Dot(a.rref, rr) < 0.0f) rr = Quat{-rr.x, -rr.y, -rr.z, -rr.w};
        a.rp = Vec3{a.rp.x + first.p.x * wk, a.rp.y + first.p.y * wk, a.rp.z + first.p.z * wk};
        a.rs = Vec3{a.rs.x + first.s.x * wk, a.rs.y + first.s.y * wk, a.rs.z + first.s.z * wk};
        a.rq = Quat{a.rq.x + rr.x * wk, a.rq.y + rr.y * wk, a.rq.z + rr.z * wk, a.rq.w + rr.w * wk};
    }
    a.w += wk;
}
/// Land a bone's blended sum on its current transform `cur`: the average itself at amount ~1, a move towards it
/// (lerp, slerp) by `amount` below that, or with `additive` the average's change from the clips' first frames added
/// on top, by `amount` clamped to 0..1. False (cur untouched) when the bone got no weight.
inline bool PoseAccumApplyCpp(const PoseAccum& a, Trs& cur, float amount, bool additive) {
    if (a.w <= 1e-6f) return false;
    const float iw = 1.0f / a.w;
    const Vec3 p{a.p.x * iw, a.p.y * iw, a.p.z * iw}, sc{a.s.x * iw, a.s.y * iw, a.s.z * iw};
    const Quat q = QNormalized(Quat{a.q.x * iw, a.q.y * iw, a.q.z * iw, a.q.w * iw});
    if (additive) {
        const Vec3 rp{a.rp.x * iw, a.rp.y * iw, a.rp.z * iw}, rs{a.rs.x * iw, a.rs.y * iw, a.rs.z * iw};
        const Quat rq = QNormalized(Quat{a.rq.x * iw, a.rq.y * iw, a.rq.z * iw, a.rq.w * iw});
        const Quat delta = QNormalized(rq.Inverse() * q);
        const Quat added = QNormalized(cur.r * delta);
        const float u = std::fmin(std::fmax(amount, 0.0f), 1.0f);
        cur.p = Vec3{cur.p.x + (p.x - rp.x) * u, cur.p.y + (p.y - rp.y) * u, cur.p.z + (p.z - rp.z) * u};
        cur.s = Vec3{cur.s.x + (sc.x - rs.x) * u, cur.s.y + (sc.y - rs.y) * u, cur.s.z + (sc.z - rs.z) * u};
        cur.r = QNormalized(SlerpCpp(cur.r, added, u));
        return true;
    }
    if (amount >= 0.999f) { cur.p = p; cur.s = sc; cur.r = q; return true; }
    cur.p = Vec3{cur.p.x + (p.x - cur.p.x) * amount, cur.p.y + (p.y - cur.p.y) * amount,
                 cur.p.z + (p.z - cur.p.z) * amount};
    cur.s = Vec3{cur.s.x + (sc.x - cur.s.x) * amount, cur.s.y + (sc.y - cur.s.y) * amount,
                 cur.s.z + (sc.z - cur.s.z) * amount};
    cur.r = QNormalized(SlerpCpp(cur.r, q, amount));
    return true;
}

} // namespace cliplogic
} // namespace okay

// ---- The OkayScript versions (the clip graph part of okayscript/engine/animation/animation.okay) ------------------
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
extern "C" {
OKAY_OKAYSCRIPT_CALL void okay_anim_key_quat(float x, float y, float z, float w, okay::Quat* out);
OKAY_OKAYSCRIPT_CALL void okay_anim_track_quat(float x, float y, float z, float w, okay::Quat* out);
OKAY_OKAYSCRIPT_CALL void okay_anim_slerp_short(const okay::Quat* a, const okay::Quat* b, float u, okay::Quat* out);
OKAY_OKAYSCRIPT_CALL float okay_anim_quat_angle(const okay::Quat* a, const okay::Quat* b);
OKAY_OKAYSCRIPT_CALL long long okay_anim_reduce_quat(const okay::Quat* qs, const float* ts, long long n, float tolRad,
                                                     long long* keep);
OKAY_OKAYSCRIPT_CALL void okay_anim_weights_2d(const okay::cliplogic::Point2* m, int n, float px, float py, float* w);
OKAY_OKAYSCRIPT_CALL void okay_anim_pick_motions(const okay::cliplogic::Point2* m, int n, float v, int* lo, int* hi,
                                                 float* w);
OKAY_OKAYSCRIPT_CALL float okay_anim_sample_ik_curve(const okay::cliplogic::IkKey* keys, int n, float normTime,
                                                     float scale);
OKAY_OKAYSCRIPT_CALL float okay_anim_match_rate(const okay::cliplogic::Point2* m, int n, const float* w, bool two,
                                                float want);
OKAY_OKAYSCRIPT_CALL bool okay_anim_exit_time_reached(float normTime, float exitTime, bool looping);
OKAY_OKAYSCRIPT_CALL bool okay_anim_cond_holds(int cond, float f, bool b, float value);
OKAY_OKAYSCRIPT_CALL float okay_anim_layer_clip_time(float t, float len, bool loop);
OKAY_OKAYSCRIPT_CALL float okay_anim_layer_phase(float phase, float dt, float rate, float cycle);
OKAY_OKAYSCRIPT_CALL float okay_anim_advance_blend_phase(float prev, float step, bool loop);
OKAY_OKAYSCRIPT_CALL void okay_anim_directional_pick(const okay::cliplogic::Point2* m, int n, float mx, float mz,
                                                     float* w, int* a, int* b, float* blend);
OKAY_OKAYSCRIPT_CALL void okay_anim_keep_pair_order(bool havePair, int clipA, int clipB, int lastA, int lastB, int* a,
                                                    int* b, float* blend);
OKAY_OKAYSCRIPT_CALL void okay_anim_crossfade(const okay::cliplogic::Trs* a, const okay::cliplogic::Trs* b, float bw,
                                              okay::cliplogic::Trs* out);
OKAY_OKAYSCRIPT_CALL void okay_anim_pose_accum_add(okay::cliplogic::PoseAccum* acc, const okay::cliplogic::Trs* smp,
                                                   const okay::cliplogic::Trs* first, float wk, bool additive);
OKAY_OKAYSCRIPT_CALL bool okay_anim_pose_accum_apply(const okay::cliplogic::PoseAccum* acc, okay::cliplogic::Trs* cur,
                                                     float amount, bool additive);
}
#endif

namespace okay {
namespace cliplogic {

// ---- What the engine calls: the OkayScript version when the Animation switch is on, otherwise the C++ one ---------
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
#define OKAY_CLIPLOGIC_VERSION okayscript_version
#define OKAY_CLIPLOGIC_OKS(call) if (animlogic::UseOkayScript()) { call; }
#else
#define OKAY_CLIPLOGIC_VERSION cpp_version
#define OKAY_CLIPLOGIC_OKS(call)
#endif
inline namespace OKAY_CLIPLOGIC_VERSION {

#if defined(OKAY_OKAYSCRIPT_ANIMATION)
/// The motions as a plain array for the OkayScript version (that path only).
template <class At>
inline std::vector<Point2> GatherPoints(int n, const At& at) {
    std::vector<Point2> m(n > 0 ? (std::size_t)n : 0);
    for (int i = 0; i < n; ++i) m[(std::size_t)i] = at(i);
    return m;
}
#endif

inline Quat KeyQuat(float x, float y, float z, float w) {
    OKAY_CLIPLOGIC_OKS(Quat q; okay_anim_key_quat(x, y, z, w, &q); return q)
    return KeyQuatCpp(x, y, z, w);
}
inline Quat TrackQuat(float x, float y, float z, float w) {
    OKAY_CLIPLOGIC_OKS(Quat q; okay_anim_track_quat(x, y, z, w, &q); return q)
    return TrackQuatCpp(x, y, z, w);
}
inline Quat SlerpShort(const Quat& a, const Quat& b, float u) {
    OKAY_CLIPLOGIC_OKS(Quat q; okay_anim_slerp_short(&a, &b, u, &q); return q)
    return SlerpShortCpp(a, b, u);
}
inline float QuatAngle(const Quat& a, const Quat& b) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_quat_angle(&a, &b))
    return QuatAngleCpp(a, b);
}
inline long long ReduceQuat(const Quat* qs, const float* ts, long long n, float tolRad, long long* keep) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_reduce_quat(qs, ts, n, tolRad, keep))
    return ReduceQuatCpp(qs, ts, n, tolRad, keep);
}
template <class At>
inline void Weights2D(int n, const At& at, float px, float py, float* w) {
    OKAY_CLIPLOGIC_OKS(const auto m = GatherPoints(n, at); okay_anim_weights_2d(m.data(), n, px, py, w); return)
    Weights2DCpp(n, at, px, py, w);
}
template <class At>
inline void PickMotions(int n, const At& at, float v, int& lo, int& hi, float& w) {
    OKAY_CLIPLOGIC_OKS(const auto m = GatherPoints(n, at); okay_anim_pick_motions(m.data(), n, v, &lo, &hi, &w); return)
    PickMotionsCpp(n, at, v, lo, hi, w);
}
inline float SampleIkCurve(const IkKey* keys, int n, float normTime, float scale) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_sample_ik_curve(keys, n, normTime, scale))
    return SampleIkCurveCpp(keys, n, normTime, scale);
}
template <class At>
inline float MatchRate(int n, const At& at, const float* w, bool two, float want) {
    OKAY_CLIPLOGIC_OKS(const auto m = GatherPoints(n, at); return okay_anim_match_rate(m.data(), n, w, two, want))
    return MatchRateCpp(n, at, w, two, want);
}
inline bool ExitTimeReached(float normTime, float exitTime, bool looping) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_exit_time_reached(normTime, exitTime, looping))
    return ExitTimeReachedCpp(normTime, exitTime, looping);
}
inline bool CondHolds(int cond, float f, bool b, float value) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_cond_holds(cond, f, b, value))
    return CondHoldsCpp(cond, f, b, value);
}
inline float LayerClipTime(float t, float len, bool loop) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_layer_clip_time(t, len, loop))
    return LayerClipTimeCpp(t, len, loop);
}
inline float LayerPhase(float phase, float dt, float rate, float cycle) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_layer_phase(phase, dt, rate, cycle))
    return LayerPhaseCpp(phase, dt, rate, cycle);
}
inline float AdvanceBlendPhase(float prev, float step, bool loop) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_advance_blend_phase(prev, step, loop))
    return AdvanceBlendPhaseCpp(prev, step, loop);
}
template <class At>
inline void DirectionalPick(int n, const At& at, float mx, float mz, float* w, int& a, int& b, float& blend) {
    OKAY_CLIPLOGIC_OKS(const auto m = GatherPoints(n, at);
                       okay_anim_directional_pick(m.data(), n, mx, mz, w, &a, &b, &blend); return)
    DirectionalPickCpp(n, at, mx, mz, w, a, b, blend);
}
inline void KeepPairOrder(bool havePair, int clipA, int clipB, int lastA, int lastB, int& a, int& b, float& blend) {
    OKAY_CLIPLOGIC_OKS(okay_anim_keep_pair_order(havePair, clipA, clipB, lastA, lastB, &a, &b, &blend); return)
    KeepPairOrderCpp(havePair, clipA, clipB, lastA, lastB, a, b, blend);
}
inline Trs Crossfade(const Trs& A, const Trs& B, float bw) {
    OKAY_CLIPLOGIC_OKS(Trs o; okay_anim_crossfade(&A, &B, bw, &o); return o)
    return CrossfadeCpp(A, B, bw);
}
inline void PoseAccumAdd(PoseAccum& a, const Trs& smp, const Trs& first, float wk, bool additive) {
    OKAY_CLIPLOGIC_OKS(okay_anim_pose_accum_add(&a, &smp, &first, wk, additive); return)
    PoseAccumAddCpp(a, smp, first, wk, additive);
}
inline bool PoseAccumApply(const PoseAccum& a, Trs& cur, float amount, bool additive) {
    OKAY_CLIPLOGIC_OKS(return okay_anim_pose_accum_apply(&a, &cur, amount, additive))
    return PoseAccumApplyCpp(a, cur, amount, additive);
}

} // inline namespace OKAY_CLIPLOGIC_VERSION
#undef OKAY_CLIPLOGIC_VERSION
#undef OKAY_CLIPLOGIC_OKS

} // namespace cliplogic
} // namespace okay
