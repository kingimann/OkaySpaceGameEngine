#pragma once
#include "okay/Core/Profiler.hpp"
#include "okay/Scene/Component.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Animation/AnimationClip.hpp"
#include "okay/Scene/GameObject.hpp"
#include <cmath>
#include <functional>

namespace okay {

/// Plays an AnimationClip and drives its GameObject's Transform from the clip's
/// tracks ("position.x/y/z", "rotation.z", "scale.x/y/z"). The editor shows it as
/// "Clip Player"; "Animator" in the editor and the scripting API is the state graph
/// (AnimStateMachine). The class name and the scene token stay, so saved files load.
class Animator : public Behaviour {
public:
    AnimationClip clip;
    float speed   = 1.0f;
    bool  playing = true;

    /// Called for every clip event playback passes, besides OnAnimationEvent on
    /// the object's components.
    std::function<void(const std::string&)> onEvent;

    float Time() const { return m_time; }
    void  SetTime(float t) { m_time = t; m_eventsPrimed = false; ApplyAt(t); }
    void  Play()  { playing = true; }
    void  Pause() { playing = false; }
    void  Restart() { m_time = 0.0f; m_eventsPrimed = false; ApplyAt(0.0f); }

    void Update(float dt) override {
        OKAY_PROFILE("Anim.Clip");
        if (!playing) return;
        float prev = m_time;
        m_time += dt * speed;
        ApplyAt(m_time);
        if (!clip.events.empty() && speed > 0.0f) {
            ForEachEventBetween(clip, prev, m_time, !m_eventsPrimed, [&](const std::string& n) { Dispatch(n); });
            m_eventsPrimed = true;
        }
        // A looping clip's phase is t mod length. Leaving the raw time to grow
        // forever loses that phase once the float can't tell frames apart.
        // Events above still see the unwrapped window, so a loop crossing fires once.
        const float len = clip.Length();
        if (clip.loop && len > 0.0f)
            m_time = std::fmod(std::fmod(m_time, len) + len, len);
    }

    /// Call `fn` for each event of `clip` passed when raw playback time goes from
    /// `t0` to `t1` (t1 >= t0), handling loop wrap-around. `includeStart` also
    /// fires events sitting exactly at t0 (the very first frame).
    template <class Fn>
    static void ForEachEventBetween(const AnimationClip& clip, float t0, float t1, bool includeStart, Fn&& fn) {
        float len = clip.Length();
        if (clip.events.empty() || t1 < t0) return;
        auto span = [&](float a, float b, bool incA) {
            for (const auto& e : clip.events)
                if ((e.time > a || (incA && e.time >= a)) && e.time <= b) fn(e.name);
        };
        if (len <= 0.0f) { span(t0, t1, includeStart); return; }
        if (!clip.loop) {
            float a = Mathf::Clamp(t0, 0.0f, len), b = Mathf::Clamp(t1, 0.0f, len);
            if (b > a || includeStart) span(a, b, includeStart);
            return;
        }
        float c0 = std::floor(t0 / len), c1 = std::floor(t1 / len);
        float a = t0 - c0 * len, b = t1 - c1 * len;
        if (c1 <= c0) { span(a, b, includeStart); return; }
        span(a, len, includeStart);                                   // rest of this cycle
        if (c1 - c0 > 1.0f) span(0.0f, len, true);                    // a whole skipped cycle (once)
        span(0.0f, b, true);                                          // start of the new one
    }

private:
    void Dispatch(const std::string& name) {
        if (onEvent) onEvent(name);
        if (!gameObject) return;
        const auto& cs = gameObject->Components();   // by index: a handler may add components
        for (std::size_t i = 0; i < cs.size(); ++i)
            if (cs[i].get() != this) cs[i]->OnAnimationEvent(name);
    }

public:
    /// Poses `tr` from `clip` at `time` (wrapped when `loop`, else clamped to the clip): position, scale and rotation
    /// tracks. Also used by the editor's Animator preview (editor/AnimatorPreview.hpp).
    static void ApplyClip(const AnimationClip& clip, Transform* tr, float time, bool loop) {
        float len = clip.Length();
        float t = time;
        if (loop && len > 0.0f) t = std::fmod(std::fmod(time, len) + len, len);
        else if (len > 0.0f) t = Mathf::Clamp(time, 0.0f, len);

        Vec3 pos = tr->localPosition;
        Vec3 scl = tr->localScale;
        bool f;
        float v;
        v = clip.Evaluate("position.x", t, f); if (f) pos.x = v;
        v = clip.Evaluate("position.y", t, f); if (f) pos.y = v;
        v = clip.Evaluate("position.z", t, f); if (f) pos.z = v;
        v = clip.Evaluate("scale.x", t, f);    if (f) scl.x = v;
        v = clip.Evaluate("scale.y", t, f);    if (f) scl.y = v;
        v = clip.Evaluate("scale.z", t, f);    if (f) scl.z = v;
        tr->localPosition = pos;
        tr->localScale = scl;

        // Rotation: support full euler (x/y/z) so 3D rigs (character parts) animate,
        // not just 2D spin. Any present axis rebuilds the rotation.
        // Quaternion tracks (rotation.qx/qy/qz/qw) take priority — that's how imported
        // glTF/FBX clips key rotation, and they sidestep euler gimbal/wrap issues
        // (component-lerp + normalize == nlerp, fine for dense keys). Else fall back to
        // euler (x/y/z) so hand-authored 3D rigs still animate.
        bool qx, qy, qz, qw;
        float vqx = clip.Evaluate("rotation.qx", t, qx);
        float vqy = clip.Evaluate("rotation.qy", t, qy);
        float vqz = clip.Evaluate("rotation.qz", t, qz);
        float vqw = clip.Evaluate("rotation.qw", t, qw);
        if (qx || qy || qz || qw) {
            float ln = std::sqrt(vqx*vqx + vqy*vqy + vqz*vqz + vqw*vqw);
            if (ln < 1e-8f) { vqw = 1.0f; ln = 1.0f; }
            tr->localRotation = Quat{vqx/ln, vqy/ln, vqz/ln, vqw/ln};
        } else {
            bool fx, fy, fz;
            float rx = clip.Evaluate("rotation.x", t, fx);
            float ry = clip.Evaluate("rotation.y", t, fy);
            float rz = clip.Evaluate("rotation.z", t, fz);
            if (fx || fy || fz) tr->localRotation = Quat::Euler(fx ? rx : 0.0f, fy ? ry : 0.0f, fz ? rz : 0.0f);
        }
    }

private:
    void ApplyAt(float time) {
        if (!transform) return;
        ApplyClip(clip, transform, time, clip.loop);
    }

    float m_time = 0.0f;
    bool  m_eventsPrimed = false;
};

} // namespace okay
