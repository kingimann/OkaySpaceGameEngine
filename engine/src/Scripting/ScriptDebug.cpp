// The script debugger shared by every language (okay/Scripting/ScriptDebug.hpp). Written for this project.
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/VisualScript/VsDebug.hpp"
#include "okay/VisualScript/VsValue.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace okay::scriptdbg {

const char* StopReasonName(StopReason r) {
    switch (r) {
        case StopReason::Breakpoint: return "breakpoint";
        case StopReason::Step: return "step";
        case StopReason::Pause: return "pause";
        case StopReason::Error: return "error";
    }
    return "?";
}

std::string NormalizePath(const std::string& path) {
    std::string s;
    s.reserve(path.size());
    for (char c : path) s.push_back(c == '\\' ? '/' : (char)std::tolower((unsigned char)c));
    while (s.rfind("./", 0) == 0) s.erase(0, 2);
    std::string out;   // drop "/./" and doubled separators
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '/' && !out.empty() && out.back() == '/') continue;
        if (s[i] == '.' && !out.empty() && out.back() == '/' && (i + 1 == s.size() || s[i + 1] == '/')) { ++i; continue; }
        out.push_back(s[i]);
    }
    return out;
}

bool SameScriptFile(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return false;
    const std::string x = NormalizePath(a), y = NormalizePath(b);
    if (x == y) return true;
    const std::string& lo = x.size() < y.size() ? x : y;
    const std::string& hi = x.size() < y.size() ? y : x;
    return hi.size() > lo.size() && hi.compare(hi.size() - lo.size(), lo.size(), lo) == 0 && hi[hi.size() - lo.size() - 1] == '/';
}

bool IsVisualScriptFile(const std::string& path) {
    const std::string p = NormalizePath(path);
    return p.size() >= 7 && p.compare(p.size() - 7, 7, ".okayvs") == 0;
}

ScriptDebugger& ScriptDebugger::Get() {
    static ScriptDebugger d;
    return d;
}

namespace {
thread_local const std::string* t_currentFile = nullptr;
const std::string& EmptyText() { static const std::string e; return e; }
}

const std::string& ScriptDebugger::CurrentFile() { return t_currentFile ? *t_currentFile : EmptyText(); }

ScriptFileScope::ScriptFileScope(const std::string& file) : m_prev(t_currentFile) { t_currentFile = &file; }
ScriptFileScope::~ScriptFileScope() { t_currentFile = m_prev; }

void ScriptDebugger::SetBreakpoint(const std::string& file, int line, bool on, const std::string& condition) {
    if (file.empty() || line < 0) return;
    auto it = std::find_if(m_bps.begin(), m_bps.end(), [&](const Breakpoint& b) { return b.line == line && SameScriptFile(b.file, file); });
    if (on) {
        if (it == m_bps.end()) m_bps.push_back(Breakpoint{file, line, condition, true, 0});
        else { it->condition = condition; it->enabled = true; }
    } else if (it != m_bps.end()) {
        m_bps.erase(it);
    }
    if (IsVisualScriptFile(file)) okay::vs::VsDebugger::Get().SetBreakpoint(file, line, on);   // a node id of the graph
}

bool ScriptDebugger::HasBreakpoint(const std::string& file, int line) const {
    for (const Breakpoint& b : m_bps) if (b.line == line && SameScriptFile(b.file, file)) return true;
    return false;
}

void ScriptDebugger::EnableBreakpoint(const std::string& file, int line, bool on) {
    for (Breakpoint& b : m_bps) if (b.line == line && SameScriptFile(b.file, file)) b.enabled = on;
    if (IsVisualScriptFile(file)) okay::vs::VsDebugger::Get().SetBreakpoint(file, line, on);
}

void ScriptDebugger::SetFileBreakpoints(const std::string& file, const std::vector<int>& lines) {
    for (int l : BreakpointLines(file)) if (std::find(lines.begin(), lines.end(), l) == lines.end()) SetBreakpoint(file, l, false);
    for (int l : lines) if (!HasBreakpoint(file, l)) SetBreakpoint(file, l, true);
}

std::vector<int> ScriptDebugger::BreakpointLines(const std::string& file) const {
    std::vector<int> out;
    for (const Breakpoint& b : m_bps) if (SameScriptFile(b.file, file)) out.push_back(b.line);
    std::sort(out.begin(), out.end());
    return out;
}

void ScriptDebugger::ClearBreakpoints() {
    for (const Breakpoint& b : m_bps)
        if (IsVisualScriptFile(b.file)) okay::vs::VsDebugger::Get().SetBreakpoint(b.file, b.line, false);
    m_bps.clear();
}

void ScriptDebugger::RequestStep(Step s) {
    m_step = s;
    m_stepDepth = m_lastDepth;
    using VS = okay::vs::VsDebugger;   // a step asked while a visual script is stopped is that debugger's step
    if (m_last.language == "visual" && m_inStop)
        VS::Get().RequestStep(s == Step::Into ? VS::Step::Into : s == Step::Over ? VS::Step::Over : s == Step::Out ? VS::Step::Out : VS::Step::None);
}

void ScriptDebugger::AddWatch(const std::string& e) {
    if (!e.empty() && std::find(m_watches.begin(), m_watches.end(), e) == m_watches.end()) m_watches.push_back(e);
}
void ScriptDebugger::RemoveWatch(const std::string& e) {
    m_watches.erase(std::remove(m_watches.begin(), m_watches.end(), e), m_watches.end());
}

namespace {
bool Truthy(const Variable& v) {
    if (v.type == "bool") return v.value == "true";
    if (v.type == "number") return std::strtod(v.value.c_str(), nullptr) != 0.0;
    if (v.type == "null") return false;
    if (v.type == "text") return v.value.size() > 2;   // "" in quotes is false
    return !v.value.empty() && v.value != "false" && v.value != "0" && v.value != "null" && v.value != "nil";
}
}

bool ScriptDebugger::AtLine(IDebugTarget& target, const std::string& fileIn, int line, int depth) {
    if (!Active() || m_inStop) return false;   // never stop inside the handler (a watch running script code)
    const std::string& file = fileIn.empty() ? CurrentFile() : fileIn;
    StopReason why = StopReason::Breakpoint;
    bool stop = false;
    if (m_pause) { stop = true; why = StopReason::Pause; }
    if (!stop) {
        switch (m_step) {
            case Step::None: break;
            case Step::Into: stop = true; break;
            case Step::Over: stop = depth <= m_stepDepth; break;
            case Step::Out: stop = depth < m_stepDepth; break;
        }
        if (stop) why = StopReason::Step;
    }
    Breakpoint* hit = nullptr;
    if (!m_bps.empty()) {
        for (Breakpoint& b : m_bps) {
            if (!b.enabled || b.line != line || !SameScriptFile(b.file, file)) continue;
            if (!b.condition.empty()) {
                Variable v;
                std::string err;
                m_inStop = true;   // no stop inside the condition's own code
                const bool ok = target.Evaluate(b.condition, 0, v, err);
                m_inStop = false;
                if (ok && !Truthy(v)) continue;   // a condition that fails to work out stops (so the mistake is seen)
            }
            hit = &b;
            break;
        }
    }
    if (hit) { ++hit->hits; if (!stop) why = StopReason::Breakpoint; stop = true; }
    if (!stop) return false;
    m_lastDepth = depth;
    return Stop(target, why, file, line, "");
}

bool ScriptDebugger::AtError(IDebugTarget& target, const std::string& fileIn, int line, const std::string& message) {
    if (!ErrorsActive() || m_inStop) return false;
    const std::string& file = fileIn.empty() ? CurrentFile() : fileIn;
    return Stop(target, StopReason::Error, file, line, message);
}

bool ScriptDebugger::Stop(IDebugTarget& target, StopReason why, const std::string& file, int line, const std::string& message) {
    m_pause = false;
    m_step = Step::None;
    StopEvent ev;
    ev.reason = why;
    ev.language = target.Language();
    ev.file = file;
    ev.line = line;
    ev.message = message;
    ev.target = &target;
    m_inStop = true;
    ev.frames = target.CallStack();
    ev.locals = target.Locals(0);
    for (const std::string& w : m_watches) {
        WatchValue wv;
        wv.expression = w;
        wv.ok = target.Evaluate(w, 0, wv.value, wv.error);
        ev.watches.push_back(std::move(wv));
    }
    ++m_stops;
    m_last = ev;
    m_last.target = nullptr;
    // The handler may change m_step (Step Over / Into / Out) before returning.
    try { if (onStop) onStop(ev); } catch (...) { m_inStop = false; throw; }
    m_inStop = false;
    return true;
}

namespace {
std::string Num(double d) {
    if (!std::isfinite(d)) return std::isnan(d) ? "NaN" : (d > 0 ? "Infinity" : "-Infinity");
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6g", d);
    return buf;
}
}

ValueText DescribeValue(const okay::vs::VsValue& v) {
    if (v.IsNumber()) return {Num(v.AsFloat()), "number"};
    if (v.IsBool()) return {v.AsBool() ? "true" : "false", "bool"};
    if (v.IsString()) return {"\"" + v.AsString() + "\"", "text"};
    if (v.IsVec3()) { const auto p = v.AsVec3(); return {"(" + Num(p.x) + ", " + Num(p.y) + ", " + Num(p.z) + ")", "vector"}; }
    if (v.IsColor()) { const auto c = v.AsColor(); return {"rgba(" + Num(c.r) + ", " + Num(c.g) + ", " + Num(c.b) + ", " + Num(c.a) + ")", "color"}; }
    if (v.IsObject()) return {v.AsString().empty() ? "object #" + std::to_string(v.AsObjectId()) : v.AsString(), "object"};
    if (v.IsArray()) {
        const auto a = v.AsArray();
        const std::size_t n = a ? a->size() : 0;
        std::string s = "[";
        for (std::size_t i = 0; i < n && i < 8; ++i) { if (i) s += ", "; s += DescribeValue((*a)[i]).value; }
        if (n > 8) s += ", ...";
        s += "]";
        return {s, "list"};
    }
    if (v.IsMap()) {
        const auto m = v.AsMap();
        std::string s = "{";
        std::size_t i = 0;
        if (m) for (const auto& kv : *m) {
            if (i == 8) { s += ", ..."; break; }
            if (i++) s += ", ";
            s += kv.first + ": " + DescribeValue(kv.second).value;
        }
        s += "}";
        return {s, "map"};
    }
    return {"null", "null"};
}

} // namespace okay::scriptdbg
