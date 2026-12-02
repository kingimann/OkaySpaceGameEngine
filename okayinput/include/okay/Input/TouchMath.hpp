#pragma once
// Pure finger maths shared by every touch user interface: the fling (content that keeps gliding after a flick and slows
// down) and the touch-target reach (the extra room around a small control so a finger still hits it). One copy, used by the
// engine's game UI (okay/Components/UITouchScroll.hpp: UITouchScroll, UITouchReachPx) and by the UI toolkit OkayUI
// (okayui/src/OkayUI_Touch.cpp). No state, no input reading: the callers pass in what they measured.
//
// Written for this engine from plain physics (exponential decay of speed under a constant friction rate: v(t) = v0 * e^(-k t))
// and the platforms' public guidance on touch targets (Apple's Human Interface Guidelines: 44 points; Android Material: 48 dp).
#include "okay/Math/Vec2.hpp"
#include <cmath>

namespace okay {

/// A fling slower than this (pixels or points per second) stops.
inline constexpr float kFlingStopSpeed = 5.0f;

/// The speed of a dragging finger, smoothed: half the speed so far and half this frame's (`moved` over `dt` seconds), so one
/// jittery frame does not decide the fling. `dt` <= 0 keeps the speed so far.
inline Vec2 FlingTrack(const Vec2& velocity, const Vec2& moved, float dt) {
    if (!(dt > 0.0f)) return velocity;
    return velocity * 0.5f + (moved / dt) * 0.5f;
}

/// One frame of a fling: returns how far the content moves this frame (`velocity` times `dt`) and slows `velocity` by
/// e^(-friction * dt). Under kFlingStopSpeed the fling stops (velocity becomes zero, nothing moves).
inline Vec2 FlingStep(Vec2& velocity, float friction, float dt) {
    if (velocity.SqrMagnitude() < kFlingStopSpeed * kFlingStopSpeed) { velocity = {0.0f, 0.0f}; return velocity; }
    const Vec2 d = velocity * dt;
    velocity = velocity * std::exp(-friction * dt);
    return d;
}

/// The extra reach on each side (x, y) for a control drawn `drawn` big so a finger has at least `minSize` of target, in the
/// same units as both. Zero for a control already big enough, or `minSize` <= 0 (off).
inline Vec2 TouchTargetReach(const Vec2& drawn, float minSize) {
    if (!(minSize > 0.0f)) return {0.0f, 0.0f};
    const float rx = drawn.x < minSize ? (minSize - drawn.x) * 0.5f : 0.0f;
    const float ry = drawn.y < minSize ? (minSize - drawn.y) * 0.5f : 0.0f;
    return {rx, ry};
}

} // namespace okay
