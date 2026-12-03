#pragma once
#include "okay/Scripting/ScriptVM.hpp"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay {

struct HotReloadResult;

/// The built-in, dependency-free scripting backend. It implements a small
/// Lua/JavaScript-flavored language (variables, arithmetic & logic, if/while,
/// functions, and host builtins like move(), rotate(), time(), key()). Because
/// it ships in the engine, scripting works everywhere — including the prebuilt
/// Windows .exe — with no external runtime.
///
/// Define start() and/or update(dt) in your script and the component will call
/// them at the right time.
class OkayScriptVM : public IScriptVM {
public:
    OkayScriptVM();
    ~OkayScriptVM() override;

    const char* Language() const override { return "okayscript"; }
    std::vector<std::string> BuiltinNames() const override;
    bool Load(const std::string& source, std::string* error = nullptr) override;
    bool Validate(const std::string& source, std::string* error = nullptr) override;
    std::vector<ScriptDiagnostic> ValidateAll(const std::string& source) override;
    void Bind(ScriptHost* host) override;
    void CallStart() override;
    void CallUpdate(float deltaTime) override;
    void CallEvent(const std::string& function) override;
    void CallEventWith(const std::string& function, const vs::VsValue& arg) override;
    vs::VsValue CallEventArgs(const std::string& function, const std::vector<vs::VsValue>& args,
                              std::string* error = nullptr) override;
    bool HasEvent(const std::string& function) const override;
    vs::VsValue GetGlobal(const std::string& name) const override;
    std::vector<std::string> GlobalNames() const override;
    void SetGlobal(const std::string& name, const vs::VsValue& v) override;

    /// Add (or replace) a host-defined builtin callable from this VM's scripts —
    /// how embedders (e.g. editor plugins) expose their own API. Call before Load.
    using Builtin = std::function<vs::VsValue(std::vector<vs::VsValue>&)>;
    void AddBuiltin(const std::string& name, Builtin fn);

    /// Run one builtin by name against this VM's bound host. Unknown names and
    /// exceptions become `error` and an empty value. Visual-script nodes use this
    /// so every text-script builtin is reachable from a graph.
    vs::VsValue CallBuiltin(const std::string& name, std::vector<vs::VsValue> args, std::string* error = nullptr);

    /// Hot reload (okay/Scripting/ScriptHotReload.hpp): after the globals were carried over, take the rest of a running
    /// version's state that still fits this one: `static` variables and class statics with the same names, and the
    /// `+=` listeners that name a function this version still has. Lambda listeners, coroutines and timers belong to
    /// the old code and stop (listed in result.dropped). Registered as OkayScript's state carrier.
    void CarryRuntimeStateFrom(OkayScriptVM& old, HotReloadResult& result);

    /// Autocomplete from the language at a 1-based line and column (the caret, after what was typed):
    /// okayscript::CompleteAt. The parameters and locals in scope come first, then the file's own functions, classes,
    /// events and globals, then the keywords; after `obj.` the members of a script class object (`classMembers` is then
    /// true, and the editor shows only these), else a value's methods. Works on text that does not compile yet.
    static std::vector<std::string> CompletionsAt(const std::string& source, int line, int column, bool* classMembers = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace okay
