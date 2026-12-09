#pragma once
// OkayScript errors. Every error carries the source line (and column when known; 0 = unknown).
// ScriptError was moved unchanged from engine/src/Scripting/OkayScriptVMInternal.hpp; the engine still throws and
// catches it. SyntaxError (lexer and parser) and RuntimeError (while running) are the two kinds the standalone
// interpreter reports; both are ScriptErrors, so code that catches ScriptError sees them too.
#include <stdexcept>
#include <string>

namespace okayscript {

struct ScriptError : std::runtime_error {
    using std::runtime_error::runtime_error;
    int line = 0;                                  // source line (0 = unknown)
    int column = 0;                                // 1-based column (0 = unknown)
    std::string file;                              // the script file, when the host gave one ("" = unknown)
    ScriptError(const std::string& msg, int ln, int col = 0) : std::runtime_error(msg), line(ln), column(col) {}
};

/// The source could not be read: a bad character, an unterminated string, a parse error.
struct SyntaxError : ScriptError {
    using ScriptError::ScriptError;
    explicit SyntaxError(const ScriptError& e) : ScriptError(e.what(), e.line, e.column) {}
};

/// Something went wrong while the program ran: an undefined function, a wrong argument, a `throw`.
struct RuntimeError : ScriptError {
    using ScriptError::ScriptError;
    explicit RuntimeError(const ScriptError& e) : ScriptError(e.what(), e.line, e.column) { file = e.file; }
};

/// A run went over one of its limits (Runtime.hpp: Limits, StepBudget). Still a RuntimeError, with the same messages
/// as before; `kind` says which limit, so a host can tell "stopped" from "failed".
struct LimitError : RuntimeError {
    enum class Kind { CallDepth, LoopIterations, Steps, Instructions, Memory };
    Kind kind;
    LimitError(Kind k, const std::string& msg, int ln = 0) : RuntimeError(msg, ln), kind(k) {}
};

/// A panic, as the native compiler's (`integer overflow in int addition`, `division by zero`): the typed number model
/// of `okayscript script` (Limits::nativeNumbers) raises it. Unlike other runtime errors a script's `try` does not catch
/// it; the command line prints "panic: <message>" and ends with exit code 70, as a native program does.
struct PanicError : RuntimeError {
    using RuntimeError::RuntimeError;
};

/// "file:line:column: message" (the CLI's format, as compilers write it). `file` may be empty (then the error's own
/// file, if any); line 0 is left out, and so is column 0.
inline std::string FormatError(const std::string& file, const ScriptError& e) {
    std::string s = file.empty() ? e.file : file;
    if (e.line > 0) s += (s.empty() ? "" : ":") + std::to_string(e.line);
    if (e.line > 0 && e.column > 0) s += ":" + std::to_string(e.column);
    if (!s.empty()) s += ": ";
    return s + e.what();
}

} // namespace okayscript
