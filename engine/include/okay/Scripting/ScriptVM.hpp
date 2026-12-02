#pragma once
#include "okay/VisualScript/VsValue.hpp"
#include <cstdlib>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay {

class Transform;
class GameObject;
class Component;

/// The engine-side context a script can see and manipulate. Every script VM
/// (OkayScript and the typed C#-style language) binds against this same surface, so a game can swap
/// languages without changing the engine integration.
struct ScriptHost {
    Transform*  transform  = nullptr;
    GameObject* gameObject = nullptr;
    Component*  component  = nullptr;   ///< the Script component running the script
    float       deltaTime  = 0.0f;
    /// A shared blackboard scripts can read/write (also visible to gameplay code).
    std::unordered_map<std::string, vs::VsValue> globals;
};

/// One problem found by ValidateAll — a 1-based source line, a human-readable
/// message, and how serious it is. The editor lists these in its Problems panel.
struct ScriptDiagnostic {
    int         line = 0;
    std::string message;
    int         severity = 0;   ///< 0 = error (won't run as written), 1 = warning (runs, but probably not as meant / does nothing)
    int         column = 0;     ///< 1-based column on `line`, 0 = not known
};

/// Abstract scripting backend. Load source once, then drive Start/Update.
class IScriptVM {
public:
    virtual ~IScriptVM() = default;

    /// The language this backend implements ("okayscript", "okayscript-next").
    virtual const char* Language() const = 0;

    /// The names of every built-in function this backend provides — for editor
    /// autocomplete. Default empty; OkayScript returns its full builtin set.
    virtual std::vector<std::string> BuiltinNames() const { return {}; }

    /// Compile/parse the given source. Returns false and fills `error` on failure.
    virtual bool Load(const std::string& source, std::string* error = nullptr) = 0;

    /// Syntax-check the source WITHOUT executing it (no side effects) — for live
    /// editor diagnostics. Returns false and fills `error` (e.g. "line 3: ...") on a
    /// parse error. Default falls back to Load for backends that can't parse-only.
    virtual bool Validate(const std::string& source, std::string* error = nullptr) {
        return Load(source, error);
    }

    /// Parse-check the source and report EVERY syntax error, not just the first —
    /// via statement-level error recovery — so the editor's Problems panel can list
    /// them all at once. Returns an empty vector when the source is clean. The
    /// default reports at most the single error Validate finds, so backends without
    /// recovery still work.
    virtual std::vector<ScriptDiagnostic> ValidateAll(const std::string& source) {
        std::string e;
        if (Validate(source, &e)) return {};
        int line = 0;
        if (e.rfind("line ", 0) == 0) line = std::atoi(e.c_str() + 5);
        return { ScriptDiagnostic{ line, e } };
    }

    /// Bind the host context the script operates on (called before Start/Update).
    virtual void Bind(ScriptHost* host) = 0;

    /// Invoke the script's start()/update(dt) entry points if present.
    virtual void CallStart() = 0;
    virtual void CallUpdate(float deltaTime) = 0;

    /// Invoke a named zero-argument event handler if the script defines it
    /// (e.g. "on_trigger", "on_collision"). Default: no-op, so backends that
    /// don't implement events still compile.
    virtual void CallEvent(const std::string& /*function*/) {}
    /// Same, passing one argument when the handler declares a parameter — e.g. the
    /// other object's name to OnTriggerEnter(Collider other). Default: drops it.
    virtual void CallEventWith(const std::string& function, const vs::VsValue& /*arg*/) { CallEvent(function); }
    /// Same, with several arguments (as many as the handler declares) and the
    /// handler's return value back; a missing handler returns a default value.
    /// If `error` is given, a script error is stored there instead of logged
    /// (so the caller can decide, e.g. fail closed). Default: CallEventWith
    /// with the first argument, returning nothing.
    virtual vs::VsValue CallEventArgs(const std::string& function, const std::vector<vs::VsValue>& args,
                                      std::string* /*error*/ = nullptr) {
        CallEventWith(function, args.empty() ? vs::VsValue{} : args[0]);
        return vs::VsValue{};
    }
    /// True if the script defines `function` (or one of its aliases).
    virtual bool HasEvent(const std::string& /*function*/) const { return false; }

    /// Read back a global the script defined (for tests and gameplay glue).
    virtual vs::VsValue GetGlobal(const std::string& name) const = 0;

    /// Set a global variable — used to apply a component's serialized public-field
    /// overrides over the script's defaults.
    virtual void SetGlobal(const std::string& /*name*/, const vs::VsValue& /*v*/) {}

    /// The names of the script's own variables (globals, or a component class's
    /// instance fields), for save games. Empty when the backend can't list them.
    virtual std::vector<std::string> GlobalNames() const { return {}; }
};

/// The IScriptVM overrides a full script backend declares (all of them except Language()), written once so each
/// backend's header says `OKAY_SCRIPT_VM_OVERRIDES` instead of repeating the list. Define them in the backend's .cpp.
#define OKAY_SCRIPT_VM_OVERRIDES                                                                                       \
    std::vector<std::string> BuiltinNames() const override;                                                           \
    bool Load(const std::string& source, std::string* error = nullptr) override;                                      \
    bool Validate(const std::string& source, std::string* error = nullptr) override;                                  \
    std::vector<ScriptDiagnostic> ValidateAll(const std::string& source) override;                                    \
    void Bind(ScriptHost* host) override;                                                                             \
    void CallStart() override;                                                                                        \
    void CallUpdate(float deltaTime) override;                                                                        \
    void CallEvent(const std::string& function) override;                                                             \
    void CallEventWith(const std::string& function, const vs::VsValue& arg) override;                                 \
    vs::VsValue CallEventArgs(const std::string& function, const std::vector<vs::VsValue>& args,                       \
                              std::string* error = nullptr) override;                                                 \
    bool HasEvent(const std::string& function) const override;                                                        \
    vs::VsValue GetGlobal(const std::string& name) const override;                                                    \
    void SetGlobal(const std::string& name, const vs::VsValue& v) override;                                           \
    std::vector<std::string> GlobalNames() const override;

/// Names of the script backends in this build: "okayscript" (our own VM), "lua"
/// (our own Lua interpreter, okay::lua), "javascript" (our own JavaScript engine, okay::js) and
/// "csharp" (our own C# interpreter on the typed pipeline, engine/src/Script; "cs" is an alias).
std::vector<std::string> AvailableScriptLanguages();

/// Create a VM for the given language, or nullptr if unsupported in this build.
std::unique_ptr<IScriptVM> CreateScriptVM(const std::string& language);

/// A clear "no longer supported" message for a script language that was removed, or an empty
/// string for any other name. Since the C# interpreter of our own (2026-11-30) "csharp" and "cs"
/// run again, so no language name is removed today; the hook stays for the next one.
std::string RemovedScriptLanguageMessage(const std::string& language);

/// The language id for a script file's extension (".lua" -> "lua", ".js" -> "javascript", ".cs" -> "csharp",
/// ".okay" and anything else -> "okayscript"; case is ignored, the dot is optional).
/// The one place the editor and the engine pick a script language from a file name.
const char* ScriptLanguageForExtension(const std::string& ext);

} // namespace okay
