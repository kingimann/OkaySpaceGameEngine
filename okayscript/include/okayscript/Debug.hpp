#pragma once
// A ready-made OkayScript debugger: breakpoints by line, step into / over / out, pause, and a stop on an error nothing
// catches. The okayscript CLI's `--debug` prompt and the library tests use it; the engine has its own controller (one
// for every script language, okay::scriptdbg) and plugs into the same BasicDebugHook.
//
// Written for this project from the general idea of a source-line debugger: a stop is decided at each statement from
// the call depth (into: the next statement anywhere; over: the next one at this depth or outside it; out: the next one
// outside this call). No other debugger's code.
#include "okayscript/Runtime.hpp"
#include "okayscript/Value.hpp"
#include <functional>
#include <set>
#include <string>

namespace okayscript {

enum class DebugStep { None, Into, Over, Out };

template <class V> class BasicLineDebugger : public BasicDebugHook<V> {
public:
    /// Why the program stopped: "breakpoint", "step", "pause" or "error" (then `message` is the error).
    using StopFn = std::function<void(BasicRuntime<V>& rt, const char* reason, int line, const std::string& message)>;
    StopFn onStop;
    std::set<int> breakpoints;   ///< 1-based lines
    bool stopOnErrors = true;

    /// Stop at the next statement any code runs.
    void RequestPause() { m_pause = true; }
    /// While stopped (inside onStop): what to stop at after it returns. None: run to the next breakpoint.
    void RequestStep(DebugStep s) { m_step = s; m_stepDepth = m_lastDepth; }
    int StopCount() const { return m_stops; }

    bool Active() const override { return onStop && (!breakpoints.empty() || m_step != DebugStep::None || m_pause); }
    bool ErrorsActive() const override { return onStop && stopOnErrors; }

    void AtLine(BasicRuntime<V>& rt, int line, int depth) override {
        // A statement on the same line and depth as the one before (a block's own line, `a(); b()`) is not a new place.
        const bool samePlace = line == m_prevLine && depth == m_prevDepth;
        m_prevLine = line;
        m_prevDepth = depth;
        const char* why = nullptr;
        if (m_pause) why = "pause";
        else if (m_step != DebugStep::None && !(line == m_lastLine && depth == m_lastDepth)) {
            if (m_step == DebugStep::Into) why = "step";
            else if (m_step == DebugStep::Over && depth <= m_stepDepth) why = "step";
            else if (m_step == DebugStep::Out && depth < m_stepDepth) why = "step";
        }
        if (!why && !samePlace && breakpoints.count(line)) why = "breakpoint";
        if (!why) return;
        Stop(rt, why, line, depth, std::string());
    }
    void AtError(BasicRuntime<V>& rt, int line, const std::string& message) override {
        Stop(rt, "error", line, rt.DebugDepth(), message);
    }

private:
    void Stop(BasicRuntime<V>& rt, const char* why, int line, int depth, const std::string& message) {
        m_pause = false;
        m_step = DebugStep::None;
        m_lastLine = line;
        m_lastDepth = depth;
        ++m_stops;
        if (m_inStop) return;   // never inside a watch the handler works out
        m_inStop = true;
        struct Out { bool& b; ~Out() { b = false; } } out{m_inStop};
        onStop(rt, why, line, message);
    }
    DebugStep m_step = DebugStep::None;
    int m_stepDepth = 0, m_lastLine = 0, m_lastDepth = 0, m_prevLine = 0, m_prevDepth = 0, m_stops = 0;
    bool m_pause = false, m_inStop = false;
};

using LineDebugger = BasicLineDebugger<Value>;

} // namespace okayscript
