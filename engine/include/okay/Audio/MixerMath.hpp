#pragma once
// The mixer's arithmetic on plain numbers (AudioMixer.cpp calls these): distance fade, pan gains, listener and source
// motion, the music duck, stepping through a clip at another rate with linear interpolation, the one-pole low-pass,
// the occlusion follower, the fade ramp, the final master gain with its peak meter and clamp, and the group names.
// Kept apart from the scene so the OkayScript port (okayscript/engine/audio/mixer_math.okay) can be checked against
// exactly this code (tests/okayscript_compare/interop/mixer_math_compare.cpp). Our own code, moved here unchanged from
// AudioMixer.cpp.
#include "okay/Audio/SpatialFx.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Math/Vec3.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <string>

namespace okay {
namespace mixmath {

/// Distance fade [0..1] at `dist` for a source with this range and rolloff (AudioRolloff: 0 Linear, 1 Inverse,
/// 2 Logarithmic; anything else is Linear).
inline float Attenuation(float lo, float hi, int rolloff, float dist) {
    if (dist <= lo) return 1.0f;
    if (dist >= hi) return 0.0f;
    switch (rolloff) {
    case 1: {   // Inverse
        // Physical 1/d falloff, with a fade over the last 10% so it reaches 0 at max.
        const float inv = lo > 1e-4f ? lo / dist : 0.0f;
        const float edge = 0.9f * hi + 0.1f * lo;
        const float tail = dist > edge ? (hi - dist) / (hi - edge) : 1.0f;
        return Mathf::Clamp(inv * tail, 0.0f, 1.0f);
    }
    case 2: {   // Logarithmic
        if (lo <= 1e-4f) return Mathf::Clamp(1.0f - dist / hi, 0.0f, 1.0f);
        return Mathf::Clamp(1.0f - std::log(dist / lo) / std::log(hi / lo), 0.0f, 1.0f);
    }
    default: {  // Linear
        const float span = hi - lo;
        return span > 1e-4f ? Mathf::Clamp(1.0f - (dist - lo) / span, 0.0f, 1.0f) : 0.0f;
    }
    }
}

/// Left/right gains for a pan in [-1, 1]. The centre is 1 on both sides.
inline void PanGains(float pan, float& left, float& right) {
    pan = Mathf::Clamp(pan, -1.0f, 1.0f);
    left  = pan > 0.0f ? 1.0f - pan : 1.0f;
    right = pan < 0.0f ? 1.0f + pan : 1.0f;
}

/// Velocity from two positions `dt` seconds apart; zero for no time or a jump faster than 0.9 x the speed of sound.
inline Vec3 MotionVelocity(const Vec3& now, const Vec3& then, float dt) {
    if (!(dt > 1.0e-6f)) return Vec3::Zero;
    const Vec3 vel = (now - then) * (1.0f / dt);
    const float limit = 0.9f * kSpeedOfSound;
    if (vel.SqrMagnitude() > limit * limit) return Vec3::Zero;   // a teleport, not motion
    return vel;
}

/// The Music group's duck multiplier after one buffer of `dt` seconds: toward `target` over `attack` seconds when
/// going down, over `release` going up; a time of 0 or less jumps.
inline float DuckStep(float duckGain, float target, float attack, float release, float dt) {
    const float duckTime = target < duckGain ? attack : release;
    if (duckTime <= 0.0f) return target;
    const float stepD = dt / duckTime;
    return duckGain < target ? std::min(target, duckGain + stepD) : std::max(target, duckGain - stepD);
}

/// The two channels of interleaved samples `s` (`channels` 1 or 2 and more; only the first two are read) at a
/// fractional frame position, linearly interpolated (a mono clip gives the same value on both).
inline void FrameAt(const float* s, int channels, double pos, std::size_t frames, float& l, float& r) {
    const std::size_t i = static_cast<std::size_t>(pos);
    const std::size_t ia = i < frames ? i : frames - 1;
    const std::size_t ib = i + 1 < frames ? i + 1 : ia;
    const float t = i + 1 >= frames ? 0.0f : static_cast<float>(pos - static_cast<double>(i));
    if (channels >= 2) {
        l = s[2 * ia] + (s[2 * ib] - s[2 * ia]) * t;
        r = s[2 * ia + 1] + (s[2 * ib + 1] - s[2 * ia + 1]) * t;
    } else {
        l = r = s[ia] + (s[ib] - s[ia]) * t;
    }
}

/// Adds one in-memory voice (`n` frames of interleaved samples) into L and R with `gain`, stepping `step` frames per
/// output frame (pitch times clip rate over output rate). False when the voice ran out (and does not loop).
inline bool MixVoice(const float* s, std::size_t n, int channels, double& pos, bool loop, float step, float gain,
                     float* L, float* R, int frames) {
    const double len = static_cast<double>(n);
    for (int i = 0; i < frames; ++i) {
        if (pos >= len) {
            if (!loop) return false;
            pos = std::fmod(pos, len);
        }
        float l, r;
        FrameAt(s, channels, pos, n, l, r);
        L[i] += l * gain;
        R[i] += r * gain;
        pos += step;
    }
    return true;
}

/// The one-pole low-pass coefficient for a cutoff (at least 10 Hz) at `outRate`.
inline float LowPassCoefficient(float cutoff, int outRate) {
    const float fc = std::max(10.0f, cutoff);
    return 1.0f - std::exp(-2.0f * Mathf::PI * fc / (float)outRate);
}

/// Runs the one-pole low-pass y += a (x - y) over `buf` in place; `y` is the state carried between buffers.
inline void OnePole(float a, float& y, float* buf, int frames) {
    for (int i = 0; i < frames; ++i) {
        y += a * (buf[i] - y);
        buf[i] = y;
    }
}

/// The occlusion amount followed toward 1 (blocked) or 0 (clear) with a 50 ms time constant over `dt` seconds.
inline float OcclusionFollow(float occlusion, bool blocked, float dt) {
    const float target = blocked ? 1.0f : 0.0f;
    const float follow = 1.0f - std::exp(-dt / 0.05f);
    return occlusion + (target - occlusion) * follow;
}

/// One sample's step of a fade toward `target` by `step`.
inline float FadeTowards(float fade, float target, float step) {
    if (fade == target) return fade;
    return fade < target ? std::min(target, fade + step) : std::max(target, fade - step);
}

/// The master gain on `n` interleaved stereo samples: scaled, the loudest of each channel into peak[0] and peak[1]
/// (before the clamp), then clamped to [-1, 1].
inline void MasterOut(float* out, int n, float gain, float peak[2]) {
    peak[0] = peak[1] = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float v = out[i] * gain;
        peak[i & 1] = std::max(peak[i & 1], std::fabs(v));
        out[i] = Mathf::Clamp(v, -1.0f, 1.0f);
    }
}

/// The group names, in AudioGroup order.
inline const char* GroupName(int i) {
    static const char* names[] = {"SFX", "Music", "UI", "Voice"};
    return (i >= 0 && i < 4) ? names[i] : "SFX";
}

/// "music", "SFX", ... (any case, ASCII) -> the group's number; -1 when the name is unknown.
inline int GroupFromName(const char* name) {
    std::string n = name ? name : "";
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    for (int i = 0; i < 4; ++i) {
        std::string g = GroupName(i);
        for (char& c : g) c = (char)std::tolower((unsigned char)c);
        if (n == g) return i;
    }
    return -1;
}

} // namespace mixmath
} // namespace okay
