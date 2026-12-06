#pragma once
#include "okay/Animation/AnimationLogic.hpp"   // Keyframe, and the curve math in C++ and OkayScript
#include "okay/Math/Mathf.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace okay {

/// A piecewise curve of keyframes evaluated over time
/// `AnimationCurve`. Keys are kept sorted; evaluation interpolates between them.
class AnimationCurve {
public:
    enum class Wrap { Clamp, Loop, PingPong };
    Wrap wrap = Wrap::Clamp;
    bool smooth = true; // smooth (monotone cubic through the keys) vs linear

    void AddKey(float time, float value) {
        // Appending in time order (how importers and bakers add keys) is O(1);
        // out-of-order keys insert at their sorted spot. The old push_back +
        // full re-sort per key was O(K^2 log K) across a track — importing one
        // Mixamo clip (~700 baked keys x ~65 bones x 7 tracks) froze the editor
        // for over a minute.
        if (m_keys.empty() || time >= m_keys.back().time) {
            m_keys.push_back({time, value});
            return;
        }
        auto it = std::lower_bound(m_keys.begin(), m_keys.end(), time,
                                   [](const Keyframe& k, float t) { return k.time < t; });
        m_keys.insert(it, {time, value});
    }
    /// Add a key, replacing any existing key at (nearly) the same time — what
    /// editor "record value at playhead" tools want. O(log n) search.
    void AddOrReplaceKey(float time, float value, float eps = 1e-4f) {
        auto it = std::lower_bound(m_keys.begin(), m_keys.end(), time - eps,
                                   [](const Keyframe& k, float t) { return k.time < t; });
        if (it != m_keys.end() && std::abs(it->time - time) < eps) { it->time = time; it->value = value; return; }
        m_keys.insert(it, {time, value});
    }
    void Clear() { m_keys.clear(); }
    void Reserve(std::size_t n) { m_keys.reserve(n); }
    bool Empty() const { return m_keys.empty(); }
    const std::vector<Keyframe>& Keys() const { return m_keys; }
    std::size_t Count() const { return m_keys.size(); }
    /// Remove the key at index i (tools/editors). Out-of-range is ignored.
    void RemoveKey(std::size_t i) { if (i < m_keys.size()) m_keys.erase(m_keys.begin() + i); }

    float Duration() const { return m_keys.empty() ? 0.0f : m_keys.back().time; }

    /// Wrap `t` like Evaluate and find its segment: keys i and i+1, with u in
    /// [0,1] the fraction between them. False with fewer than two keys.
    /// Rotation tracks use this to slerp all four quaternion curves together.
    bool Locate(float t, std::size_t& i, float& u) const {
        long long li = 0;
        if (!animlogic::CurveLocate(m_keys.data(), (long long)m_keys.size(), (int)wrap, t, li, u)) return false;
        i = (std::size_t)li;
        return true;
    }

    /// Linear between keys, or (smooth) the monotone cubic Hermite with Fritsch-Butland tangents: the curve passes
    /// smoothly THROUGH every key instead of easing to a stop at each one, never overshoots, and flattens only at real
    /// peaks; with two keys the end tangents are 0 (an ease-in/ease-out). The segment is found by binary search: baked
    /// tracks carry hundreds of keys and are evaluated hundreds of times per frame. (animlogic::CurveEvaluateCpp, or
    /// the OkayScript copy: AnimationLogic.hpp.)
    float Evaluate(float t) const {
        return animlogic::CurveEvaluate(m_keys.data(), (long long)m_keys.size(), (int)wrap, smooth, t);
    }

    /// Keyframe reduction for LINEAR curves: drop every key that the straight
    /// line between its kept neighbours reproduces within `tolerance` (checked
    /// against all the original keys it would replace, so error never piles up).
    /// First and last keys always stay. Returns how many keys were removed.
    /// Smooth (cubic) curves are left alone: removing keys would change their shape.
    std::size_t Reduce(float tolerance) {
        if (smooth || m_keys.size() < 3 || tolerance <= 0.0f) return 0;
        // A long constant track (baked imports have many) costs no n^2 checks: animlogic::CurveReduceCpp.
        std::vector<long long> keep(m_keys.size());
        const long long kept = animlogic::CurveReduce(m_keys.data(), (long long)m_keys.size(), smooth, tolerance, keep.data());
        if (kept < 0) return 0;
        std::vector<Keyframe> out;
        out.reserve((std::size_t)kept);
        for (long long j = 0; j < kept; ++j) out.push_back(m_keys[(std::size_t)keep[(std::size_t)j]]);
        std::size_t removed = m_keys.size() - out.size();
        m_keys.swap(out);
        return removed;
    }

    /// Convenience: a curve from a to b over `duration` seconds.
    static AnimationCurve Linear(float a, float b, float duration) {
        AnimationCurve c;
        c.smooth = false;
        c.AddKey(0.0f, a);
        c.AddKey(duration, b);
        return c;
    }

private:
    std::vector<Keyframe> m_keys;
    static_assert((int)Wrap::Clamp == animlogic::kWrapClamp && (int)Wrap::Loop == animlogic::kWrapLoop &&
                  (int)Wrap::PingPong == animlogic::kWrapPingPong, "AnimationLogic.hpp numbers the wrap modes the same");
};

} // namespace okay
