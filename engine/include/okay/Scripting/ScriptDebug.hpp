#pragma once
// The script debugger: ONE interface for every script language of the engine (OkayScript, C#, Lua, JavaScript) and a bridge
// to the visual-script debugger (okay/VisualScript/VsDebug.hpp). docs/scripting/debugging.md describes it for script authors
// and for the people who add a language.
//
// How the pieces fit:
//   * The editor (or a test) sets breakpoints by file and 1-based line, asks to pause or step, keeps watches, and installs
//     `onStop`, the handler that runs when a script stops. The editor's handler freezes the game tick (it runs on a fiber,
//     editor/GameFiber.hpp) and shows the stop in the Script Editor; a headless test's handler looks at the stop and returns.
//   * A language backend asks `Active()` (cheap) before each statement; when it is true it calls `AtLine` with an
//     IDebugTarget that can list its call stack, locals and globals and evaluate a watch. AtLine decides whether to stop
//     (a breakpoint, a pending step, a pause request) and, when it does, calls `onStop` before the statement runs. When the
//     handler returns, the statement runs. A runtime error that is about to leave the script goes to `AtError` first, while
//     the faulting frame and its locals still exist.
//   * Which file a running script is: the backend may pass its own file name; when it passes none, the file the Script
//     component set with ScriptFileScope around the call is used.
//
// Nothing here costs anything while no breakpoint is set, no step or pause is pending and nobody is stopping on errors; an
// exported game installs no handler, so nothing ever stops there.
//
// Written for this project from the general idea of a source-line debugger (breakpoints, step into / over / out by call
// depth, a stack of frames with their locals); no code or names taken from another engine or debugger (CLAUDE.md 19a).
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace okay::scriptdbg {

/// One frame of a stopped script's call stack, innermost first.
struct StackFrame {
    std::string function;   ///< "Update", "(top level)", "lambda", "OnHit"
    std::string file;       ///< the script file ("" when not known)
    int line = 0;           ///< 1-based line the frame is on (for an outer frame: the line of its call)
};

/// A variable as the debugger shows it: its name, its value as text and the kind of value.
struct Variable {
    std::string name;
    std::string value;   ///< as text ("3.5", "\"hello\"", "(1, 2, 3)", "[3 items]")
    std::string type;    ///< "number", "text", "bool", "vector", "list", "map", "object", "null", or the language's own word
};

/// What a language backend hands the debugger while it is stopped. Valid only inside the call to `onStop` (the frames
/// belong to a running script). Frame 0 is the innermost (where it stopped).
class IDebugTarget {
public:
    virtual ~IDebugTarget() = default;
    /// "okayscript", "csharp", "lua", "javascript", "visual".
    virtual const char* Language() const = 0;
    virtual std::vector<StackFrame> CallStack() = 0;
    /// The locals of one frame (parameters and variables declared so far), sorted by name.
    virtual std::vector<Variable> Locals(int frame) = 0;
    /// The script's own globals (or a component class's fields), sorted by name.
    virtual std::vector<Variable> Globals() = 0;
    /// Work out `expression` in the context of `frame` (its locals, then the globals). False with `error` set when it can't
    /// (a syntax error, a name that doesn't exist). A watch may call functions; the debugger never stops inside it.
    virtual bool Evaluate(const std::string& expression, int frame, Variable& out, std::string& error) = 0;
};

enum class Step { None, Into, Over, Out };
enum class StopReason { Breakpoint, Step, Pause, Error };
const char* StopReasonName(StopReason r);

/// One watch's result at a stop.
struct WatchValue {
    std::string expression;
    bool ok = false;
    Variable value;
    std::string error;
};

/// What the handler gets at a stop. `target` is live while the handler runs (Evaluate more, read other frames' locals).
struct StopEvent {
    StopReason reason = StopReason::Breakpoint;
    std::string language;
    std::string file;
    int line = 0;
    std::string message;                 ///< the error's text for StopReason::Error
    std::vector<StackFrame> frames;      ///< the call stack, innermost first
    std::vector<Variable> locals;        ///< frame 0's locals
    std::vector<WatchValue> watches;     ///< every watch, worked out in frame 0
    IDebugTarget* target = nullptr;
};

struct Breakpoint {
    std::string file;        ///< as given (compared by NormalizePath)
    int line = 0;            ///< 1-based; for a visual script (.okayvs): the node id
    std::string condition;   ///< "" = always; else an expression that must be true (evaluated by the backend)
    bool enabled = true;
    int hits = 0;            ///< how many times it stopped
};

/// A file name as the debugger compares it: '/' separators, no "./", lower case (scripts are found by name on Windows).
std::string NormalizePath(const std::string& path);
/// True when two file names name the same script: equal, or one ends with "/" + the other ("Assets/Scripts/Player.okay"
/// matches "C:/Game/Assets/Scripts/Player.okay").
bool SameScriptFile(const std::string& a, const std::string& b);
/// True when `path` is a visual-script graph (.okayvs): its breakpoints go to the visual-script debugger.
bool IsVisualScriptFile(const std::string& path);

class ScriptDebugger {
public:
    static ScriptDebugger& Get();

    // ---- Breakpoints ----
    /// Set (on) or remove (off) a breakpoint. A .okayvs file's "line" is a node id and goes to the visual-script debugger
    /// too, so one call sets breakpoints for every kind of script.
    void SetBreakpoint(const std::string& file, int line, bool on, const std::string& condition = "");
    bool HasBreakpoint(const std::string& file, int line) const;
    void ToggleBreakpoint(const std::string& file, int line) { SetBreakpoint(file, line, !HasBreakpoint(file, line)); }
    /// Switch a breakpoint off without removing it (the gutter shows it hollow).
    void EnableBreakpoint(const std::string& file, int line, bool enabled);
    /// Replace one file's breakpoints by these lines (the Script Editor's gutter for that file).
    void SetFileBreakpoints(const std::string& file, const std::vector<int>& lines);
    std::vector<int> BreakpointLines(const std::string& file) const;
    void ClearBreakpoints();
    const std::vector<Breakpoint>& Breakpoints() const { return m_bps; }

    // ---- Running ----
    /// Stop at the next statement any script runs.
    void RequestPause() { m_pause = true; }
    /// While stopped: what to stop at next. Into: the next statement anywhere. Over: the next one in this function or a
    /// caller. Out: the next one after this function returns. None: run on to the next breakpoint (Continue).
    void RequestStep(Step s);
    void Continue() { RequestStep(Step::None); }
    Step PendingStep() const { return m_step; }
    bool PausePending() const { return m_pause; }

    // ---- Watches ----
    void AddWatch(const std::string& expression);
    void RemoveWatch(const std::string& expression);
    void ClearWatches() { m_watches.clear(); }
    const std::vector<std::string>& Watches() const { return m_watches; }

    /// Stop at a runtime error before the script leaves the faulting line (on by default; only while a handler is set).
    bool stopOnErrors = true;
    /// Off: nothing stops (the editor finishes a frozen frame this way when Play stops).
    bool enabled = true;
    /// The host's "stopped" handler. Nothing stops while it isn't set. Runs on the script's own thread and stack; when it
    /// returns, the script carries on (with whatever step was requested).
    std::function<void(const StopEvent&)> onStop;

    /// Cheap test a backend makes before each statement: true when AtLine may stop.
    bool Active() const { return enabled && onStop && (!m_bps.empty() || m_step != Step::None || m_pause); }
    /// True when AtError may stop (a backend may skip building its target otherwise).
    bool ErrorsActive() const { return enabled && onStop && stopOnErrors; }
    /// True when the game should be ticked where it can be frozen (editor/GameFiber.hpp): a stop may happen.
    bool WantsFreezableTick() const { return Active() || ErrorsActive(); }

    /// Backends: a statement of `file` (empty: CurrentFile()) at 1-based `line` is about to run, `depth` calls deep (1 =
    /// the function the engine called; deeper for functions it calls). Stops (calls onStop) when a breakpoint, a step or a
    /// pause says so. Returns true when it stopped.
    bool AtLine(IDebugTarget& target, const std::string& file, int line, int depth);
    /// Backends: a runtime error is leaving the script at `line`. Stops when stopOnErrors. Returns true when it stopped.
    bool AtError(IDebugTarget& target, const std::string& file, int line, const std::string& message);

    /// The last stop (kept after the handler returned, without its target), and how many stops there were.
    const StopEvent& LastStop() const { return m_last; }
    int StopCount() const { return m_stops; }
    /// True while the handler runs (the script is stopped).
    bool Stopped() const { return m_inStop; }

    /// The script file the calling thread is running now (set by ScriptFileScope), "" when none.
    static const std::string& CurrentFile();

private:
    bool Stop(IDebugTarget& target, StopReason why, const std::string& file, int line, const std::string& message);
    std::vector<Breakpoint> m_bps;
    std::vector<std::string> m_watches;
    Step m_step = Step::None;
    int m_stepDepth = 0;            // the depth the step was asked at
    bool m_pause = false;
    bool m_inStop = false;
    int m_lastDepth = 0;            // the depth of the last stop
    int m_stops = 0;
    StopEvent m_last;
    friend class ScriptFileScope;
};

/// While alive, the calling thread runs the script `file` (ScriptDebugger::CurrentFile). The Script component sets it
/// around every call into its script, so a backend that does not know file names still reports the right one.
class ScriptFileScope {
public:
    explicit ScriptFileScope(const std::string& file);
    ~ScriptFileScope();
    ScriptFileScope(const ScriptFileScope&) = delete;
    ScriptFileScope& operator=(const ScriptFileScope&) = delete;

private:
    const std::string* m_prev;
};

/// A value as debugger text: numbers without trailing zeros, text in quotes, vectors "(x, y, z)", lists "[n items]".
/// Backends whose values are vs::VsValue use these; others write their own.
struct ValueText { std::string value, type; };

} // namespace okay::scriptdbg

namespace okay::vs { class VsValue; }
namespace okay::scriptdbg {
/// The debugger text of an engine value (vs::VsValue): what OkayScript and the bridges show.
ValueText DescribeValue(const okay::vs::VsValue& v);
} // namespace okay::scriptdbg
