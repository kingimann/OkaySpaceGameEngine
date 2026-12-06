#pragma once
// The engine's animation math that needs no scene, in two copies: the OkayScript one
// (okayscript/engine/animation/animation.okay, built into the engine by cmake/OkayScriptSystems.cmake as
// OKAY_OKAYSCRIPT_ANIMATION) and the C++ one, which stays as the fallback and is the reference the comparison test
// checks the OkayScript one against (tests/okayscript_compare/interop/animation_compare.cpp). Two parts:
//   - AnimationCurve (AnimationCurve.hpp): finding a time's segment, evaluating the curve (linear or the monotone
//     cubic) and the keyframe reduction of a linear curve: the `Curve...Cpp` functions here.
//   - The built-in humanoid's procedural motion (HumanoidMotion.hpp, engine/src/Animation/HumanoidMotion.cpp): the
//     stride, the poses and the gestures, in HumanoidMotion::cpp; its dispatching functions are in that file.
// The clip graph's evaluation on plain numbers (sampling, blend trees, transitions, pose blending) is a third part, in
// ClipGraphLogic.hpp, under the same switch.
// An engine built with the OkayScript version has both and runs the C++ one unless OKAY_OKAYSCRIPT_ANIMATION=1 is set
// when it starts (UseOkayScript below: the OkayScript version is not yet as fast per call, CLAUDE.md rule 2b);
// -DOKAY_OKAYSCRIPT_ANIMATION=OFF builds the C++ one only.
//
// Only standard-library headers, so the comparison test can include it. Written from our own C++ (the AnimationCurve
// members it replaces, the same tests and float operations in the same order); the segment search is the classic
// halving search for the first key not before t (what std::lower_bound is specified to return), written out so both
// copies search the same way. No outside source. Our own code.
#include <atomic>
#include <cmath>
#include <cstdlib>

// The calling convention of OkayScript's C functions: the platform's own (ImageWrite.hpp has the same definition).
#ifndef OKAY_OKAYSCRIPT_CALL
#define OKAY_OKAYSCRIPT_CALL
#endif

namespace okay {

/// A single keyframe (time in seconds, value).
struct Keyframe {
    float time = 0.0f;
    float value = 0.0f;
};

namespace animlogic {

/// AnimationCurve::Wrap as a number (Clamp, Loop, PingPong).
enum CurveWrap { kWrapClamp = 0, kWrapLoop = 1, kWrapPingPong = 2 };
constexpr float kEpsilon = 1e-6f;   // Mathf::Epsilon

inline float Clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
// Mathf::Repeat and Mathf::PingPong.
inline float Repeat(float t, float length) {
    if (!(length > 0.0f)) return 0.0f;
    return Clampf(t - std::floor(t / length) * length, 0.0f, length);
}
inline float PingPong(float t, float length) {
    if (!(length > 0.0f)) return 0.0f;
    t = Repeat(t, length * 2.0f);
    return length - std::fabs(t - length);
}
// t brought into the curve's range by its wrap mode (unchanged when the keys span no time).
inline float WrapTime(const Keyframe* k, long long n, int wrap, float t) {
    const float start = k[0].time, end = k[n - 1].time;
    const float span = end - start;
    if (span > kEpsilon) {
        switch (wrap) {
            case kWrapClamp:    t = Clampf(t, start, end); break;
            case kWrapLoop:     t = start + Repeat(t - start, span); break;
            case kWrapPingPong: t = start + PingPong(t - start, span); break;
            default: break;
        }
    }
    return t;
}
// The first key in [from, n) whose time is not before t (n when there is none), by halving.
inline long long FirstNotBefore(const Keyframe* k, long long from, long long n, float t) {
    long long len = n - from;
    while (len > 0) {
        const long long half = len >> 1;
        if (k[from + half].time < t) {
            from += half + 1;
            len -= half + 1;
        } else {
            len = half;
        }
    }
    return from;
}

/// AnimationCurve::Locate: keys i and i+1 around t (wrapped) and the fraction u between them; false with fewer than two
/// keys (then i and u are left alone).
inline bool CurveLocateCpp(const Keyframe* k, long long n, int wrap, float t, long long& i, float& u) {
    if (n < 2) return false;
    t = WrapTime(k, n, wrap, t);
    const long long j = FirstNotBefore(k, 1, n, t);
    if (j == n) { i = n - 2; u = 1.0f; return true; }
    i = j - 1;
    const float seg = k[j].time - k[i].time;
    u = seg > kEpsilon ? (t - k[i].time) / seg : 0.0f;
    u = Clampf(u, 0.0f, 1.0f);
    return true;
}

// The slope at key m from its two neighbouring secants (one is sRight); 0 at the curve's ends, at a peak or valley.
inline float CurveTangentCpp(const Keyframe* k, long long n, long long m, float sRight, bool rightSide) {
    if (rightSide ? (m + 1 >= n) : (m == 0)) return 0.0f;
    float other;
    if (rightSide) {
        const float h = k[m + 1].time - k[m].time;
        other = h > kEpsilon ? (k[m + 1].value - k[m].value) / h : 0.0f;
    } else {
        const float h = k[m].time - k[m - 1].time;
        other = h > kEpsilon ? (k[m].value - k[m - 1].value) / h : 0.0f;
    }
    if (sRight * other <= 0.0f) return 0.0f;
    return 2.0f * sRight * other / (sRight + other);
}

/// AnimationCurve::Evaluate: linear between keys, or the monotone cubic Hermite (Fritsch-Butland tangents).
inline float CurveEvaluateCpp(const Keyframe* k, long long n, int wrap, bool smooth, float t) {
    if (n == 0) return 0.0f;
    if (n == 1) return k[0].value;
    t = WrapTime(k, n, wrap, t);
    const long long j = FirstNotBefore(k, 1, n, t);
    if (j == n) return k[n - 1].value;
    const Keyframe& a = k[j - 1];
    const Keyframe& b = k[j];
    const float seg = b.time - a.time;
    const float u = seg > kEpsilon ? (t - a.time) / seg : 0.0f;
    if (!smooth) return a.value + (b.value - a.value) * u;
    const long long i = j - 1;
    const float s = seg > kEpsilon ? (b.value - a.value) / seg : 0.0f;
    const float m0 = CurveTangentCpp(k, n, i, s, false);
    const float m1 = CurveTangentCpp(k, n, i + 1, s, true);
    const float u2 = u * u, u3 = u2 * u;
    const float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f, h10 = u3 - 2.0f * u2 + u;
    const float h01 = -2.0f * u3 + 3.0f * u2,      h11 = u3 - u2;
    return h00 * a.value + h10 * seg * m0 + h01 * b.value + h11 * seg * m1;
}

/// AnimationCurve::Reduce's choice: the indices of the keys a linear curve keeps (each key the straight line between
/// its kept neighbours reproduces within `tolerance` goes; first and last stay), written to keep[0..]; returns how
/// many, or -1 when nothing is reduced (a smooth curve, under three keys, or a tolerance not above 0).
inline long long CurveReduceCpp(const Keyframe* k, long long n, bool smooth, float tolerance, long long* keep) {
    if (smooth || n < 3 || tolerance <= 0.0f) return -1;
    long long m = 0, a = 0;
    keep[m++] = 0;
    while (a + 1 < n) {
        long long b = a + 1;
        // A run of keys that all hold a's value fits whatever the tolerance (see AnimationCurve::Reduce).
        bool flat = k[a + 1].value == k[a].value;
        while (b + 1 < n) {
            const long long c = b + 1;
            const Keyframe& ka = k[a];
            const Keyframe& kc = k[c];
            const float span = kc.time - ka.time;
            bool fits = span > 0.0f;
            flat = flat && kc.value == ka.value;
            if (flat && fits) { b = c; continue; }
            for (long long i = a + 1; i < c && fits; ++i) {
                const float u = (k[i].time - ka.time) / span;
                const float v = ka.value + (kc.value - ka.value) * u;
                if (std::fabs(v - k[i].value) > tolerance) fits = false;
            }
            if (!fits) break;
            b = c;
        }
        keep[m++] = b;
        a = b;
    }
    return m;
}

} // namespace animlogic
} // namespace okay

// ---- The OkayScript versions (okayscript/engine/animation/animation.okay) --------------------------------------------
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
extern "C" {
OKAY_OKAYSCRIPT_CALL bool okay_anim_curve_locate(const okay::Keyframe* k, long long n, int wrap, float t, long long* i, float* u);
OKAY_OKAYSCRIPT_CALL float okay_anim_curve_evaluate(const okay::Keyframe* k, long long n, int wrap, bool smooth, float t);
OKAY_OKAYSCRIPT_CALL long long okay_anim_curve_reduce(const okay::Keyframe* k, long long n, bool smooth, float tolerance,
                                                      long long* keep);
}
#endif

namespace okay {
namespace animlogic {

#if defined(OKAY_OKAYSCRIPT_ANIMATION)
/// An engine built with the OkayScript version has both; which one runs is chosen when the program starts: the
/// environment variable OKAY_OKAYSCRIPT_ANIMATION=1 runs the OkayScript version, anything else (or nothing) the C++
/// one. C++ is the default while the OkayScript version is slower per call (CLAUDE.md rule 2b;
/// docs/status/okayscript_migration.md has the numbers). -1: not read yet.
inline std::atomic<int> g_okayScriptAnimation{-1};
inline bool UseOkayScript() {
    int v = g_okayScriptAnimation.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* e = std::getenv("OKAY_OKAYSCRIPT_ANIMATION");
        v = e && e[0] == '1' ? 1 : 0;
        g_okayScriptAnimation.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}
/// Tests: run one version or the other from now on.
inline void SetUseOkayScript(bool on) { g_okayScriptAnimation.store(on ? 1 : 0, std::memory_order_relaxed); }
#else
inline bool UseOkayScript() { return false; }
inline void SetUseOkayScript(bool) {}
#endif

/// Which version of the animation math this program runs, as the player logs it at start-up ("[anim] ...").
inline const char* ImplementationName() {
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
    return UseOkayScript() ? "OkayScript (okayscript/engine/animation/animation.okay)"
                           : "C++ (OKAY_OKAYSCRIPT_ANIMATION=1 runs the OkayScript version)";
#else
    return "C++ (this build has no OkayScript version)";
#endif
}

// ---- What the engine calls: the OkayScript version in an engine built with it, otherwise the C++ one ---------------
// In a namespace named after the version, so a program that links code compiled both ways has two sets of functions,
// not one name with two bodies the linker would choose between.
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
#define OKAY_ANIMLOGIC_VERSION okayscript_version
#else
#define OKAY_ANIMLOGIC_VERSION cpp_version
#endif
inline namespace OKAY_ANIMLOGIC_VERSION {

inline bool CurveLocate(const Keyframe* k, long long n, int wrap, float t, long long& i, float& u) {
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
    if (UseOkayScript()) return okay_anim_curve_locate(k, n, wrap, t, &i, &u);
#endif
    return CurveLocateCpp(k, n, wrap, t, i, u);
}
inline float CurveEvaluate(const Keyframe* k, long long n, int wrap, bool smooth, float t) {
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
    if (UseOkayScript()) return okay_anim_curve_evaluate(k, n, wrap, smooth, t);
#endif
    return CurveEvaluateCpp(k, n, wrap, smooth, t);
}
inline long long CurveReduce(const Keyframe* k, long long n, bool smooth, float tolerance, long long* keep) {
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
    if (UseOkayScript()) return okay_anim_curve_reduce(k, n, smooth, tolerance, keep);
#endif
    return CurveReduceCpp(k, n, smooth, tolerance, keep);
}

} // inline namespace OKAY_ANIMLOGIC_VERSION
#undef OKAY_ANIMLOGIC_VERSION

} // namespace animlogic
} // namespace okay
