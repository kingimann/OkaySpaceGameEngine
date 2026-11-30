#pragma once
// The start-up steps and the end of a loading screen, with no drawing: SplashSteps (named steps with weights -> the progress
// value and the status line) and SplashFinish (hold while the host works, a failure shown for a moment, a time limit, then
// the fade), and the mark's shape (SplashCube). Moved out of shared/Splash.hpp (which draws the editor's, the launcher's and the player's splash through the
// platform painter and still includes this) so OkayConsole's loading screen (console/src/Loading.hpp, drawn with OkayUI)
// uses the same steps and fade without the painter. Pure, header-only. Tests: tests/test_splash.cpp, okayconsole_home.
#include <string>
#include <vector>

namespace okay {

/// The OkaySpace mark of the splash: an isometric cube centred on (cx, cy), `size` across (100 in the splash). Its seven
/// visible corners; the faces are top (top, right, mid, left; brightest), left (left, mid, midBottom, leftBottom; 0.52 of
/// the accent) and right (mid, right, rightBottom, midBottom; 0.76). shared/Splash.hpp draws it through the painter,
/// OkayConsole's loading screen with OkayUI.
struct SplashCubeMark {
    struct P { float x = 0, y = 0; };
    P top, left, right, mid, leftBottom, rightBottom, midBottom;
};
inline SplashCubeMark SplashCube(float cx, float cy, float size) {
    const float hw = size * 0.42f, hh = size * 0.24f, vh = size * 0.34f;
    SplashCubeMark k;
    k.top = {cx, cy - hh - vh * 0.5f}; k.left = {cx - hw, cy - vh * 0.5f};
    k.right = {cx + hw, cy - vh * 0.5f}; k.mid = {cx, cy + hh - vh * 0.5f};
    k.leftBottom = {k.left.x, k.left.y + vh}; k.rightBottom = {k.right.x, k.right.y + vh}; k.midBottom = {k.mid.x, k.mid.y + vh};
    return k;
}

// A host's start-up as named steps with weights (how long each roughly takes), turned into the progress value
// and the status line. Begin(name) starts a step: every step before it counts as done, so the bar shows the
// work finished so far while the step runs. The bar never goes back: beginning an earlier step again keeps the
// progress where it is. An unknown name is added at the end.
class SplashSteps {
public:
    void Add(const std::string& name, float weight = 1.0f) {
        m_steps.push_back({name, weight > 0.0f ? weight : 0.0f});
    }
    void Begin(const std::string& name, const std::string& status = std::string()) {
        int i = Find(name);
        if (i < 0) { Add(name); i = (int)m_steps.size() - 1; }
        if (i > m_cur) m_cur = i;
        m_status = status.empty() ? name : status;
    }
    /// Everything is done (the bar is full).
    void Finish(const std::string& status = "Ready") { m_cur = (int)m_steps.size(); m_status = status; }
    /// The step running now failed: `message` is what the splash says (plain words).
    void Fail(const std::string& message) { m_failed = true; m_status = message; }
    float Fraction() const {
        float total = 0.0f, done = 0.0f;
        for (int i = 0; i < (int)m_steps.size(); ++i) { total += m_steps[(std::size_t)i].weight; if (i < m_cur) done += m_steps[(std::size_t)i].weight; }
        if (m_cur >= (int)m_steps.size()) return 1.0f;
        return total > 0.0f ? done / total : 0.0f;
    }
    int  Index() const { return m_cur; }
    int  Count() const { return (int)m_steps.size(); }
    bool Failed() const { return m_failed; }
    const std::string& Status() const { return m_status; }
    /// Put the progress, the status and the failure into `s`.
    template <class Progress> void Apply(Progress& s) const { s.progress = Fraction(); s.status = m_status; s.failed = m_failed; }

private:
    struct Step { std::string name; float weight = 1.0f; };
    int Find(const std::string& name) const {
        for (int i = 0; i < (int)m_steps.size(); ++i) if (m_steps[(std::size_t)i].name == name) return i;
        return -1;
    }
    std::vector<Step> m_steps;
    int m_cur = -1;
    bool m_failed = false;
    std::string m_status;
};

// The end of the splash, drawn over the host's first frames: fully up while the host still holds it (a start-up
// step still running, at most `maxHoldMs`), up for `errorHoldMs` after a step failed so the message can be read,
// then a `fadeMs` fade into the host's own frame (no black frame in between). Update once per frame.
class SplashFinish {
public:
    double fadeMs = 280.0, errorHoldMs = 1800.0, maxHoldMs = 15000.0;
    /// The splash's opacity for this frame (1 = fully up, 0 = gone; Done() from then on).
    float Update(double nowMs, bool holding, bool failed) {
        if (m_done) return 0.0f;
        if (m_t0 < 0.0) m_t0 = nowMs;
        if (failed && m_failAt < 0.0) m_failAt = nowMs;
        if (m_fadeAt < 0.0) {
            const bool hold = m_failAt >= 0.0 ? (nowMs - m_failAt < errorHoldMs) : (holding && nowMs - m_t0 < maxHoldMs);
            if (hold) return 1.0f;
            m_fadeAt = nowMs;
        }
        const float t = fadeMs > 0.0 ? (float)((nowMs - m_fadeAt) / fadeMs) : 1.0f;
        if (t >= 1.0f) { m_done = true; return 0.0f; }
        const float k = 1.0f - (t < 0.0f ? 0.0f : t);
        return k * k * (3.0f - 2.0f * k);   // smoothstep: eases out of full and into the frame
    }
    bool Done() const { return m_done; }
    bool Fading() const { return m_fadeAt >= 0.0 && !m_done; }

private:
    double m_t0 = -1.0, m_failAt = -1.0, m_fadeAt = -1.0;
    bool m_done = false;
};

} // namespace okay
