#pragma once
#include "okay/Scripting/ScriptVM.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okay {

struct HotReloadResult;

/// Lua scripts (language id "lua", `.lua` files) on our own interpreter
/// (okay::lua, engine/src/Lua). A script is a chunk that returns a table:
///
///     local Player = { speed = 5 }          -- fields are the Inspector settings
///     function Player:on_update(dt)
///         Okay.Transform.move_by(Vector3(0, 0, self.speed * dt))
///     end
///     function Player:on_overlap_begin(other) Okay.log(Okay.Objects.name(other)) end
///     return Player
///
/// Scripts that return nothing work too: their global functions are the hooks.
/// The engine API is the OkayEngine script API (docs/scripting/okay_api.md): the
/// table `Okay` with one table per area, bound from the shared table every
/// language uses (okay/Scripting/OkayApi.hpp), spelled snake_case.
class LuaScriptVM : public IScriptVM {
public:
    static constexpr const char* kLanguage = "lua";
    /// Instructions one callback (Start, Update, an event) may run before it is stopped.
    static constexpr std::uint64_t kDefaultBudget = 20'000'000;

    LuaScriptVM();
    ~LuaScriptVM() override;

    // dup-allow-begin: the IScriptVM overrides every script backend declares (OkayScriptVM and NextScriptVM list the same)

    const char* Language() const override { return kLanguage; }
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
    void SetGlobal(const std::string& name, const vs::VsValue& v) override;
    std::vector<std::string> GlobalNames() const override;
    // dup-allow-end

    /// The last runtime error ("script:12: message"), empty if none.
    const std::string& LastError() const { return m_lastError; }
    /// The Lua call stack when the last runtime error was raised ("stack traceback:\n\tscript:12: in function 'Hit'..."),
    /// taken before the frames were unwound. Empty when the last error was not a script error.
    const std::string& LastTraceback() const { return m_lastTraceback; }
    /// Hot reload (okay/Scripting/ScriptHotReload.hpp): copy the running script's state into a freshly loaded version: every
    /// field of the script table and every script global the new version also has with the same kind of value, tables
    /// copied deeply. Registered as the carrier for "lua".
    static void CarryState(LuaScriptVM& from, LuaScriptVM& to, HotReloadResult& result);
    int ErrorCount() const { return m_errorCount; }
    /// Change the per-callback instruction budget (tests).
    void SetBudget(std::uint64_t instructions) { m_budget = instructions; }

    /// The Lua words, library functions and bound engine names (for the editor).
    static std::vector<std::string> CompletionNames();
    /// What can follow `receiver.` or `receiver:` (the text before the dot, e.g.
    /// "Input", "self.transform", "string"), for member autocomplete. Empty when unknown.
    static std::vector<std::string> CompletionMembers(const std::string& receiver);
    /// A one-line description of a completion name for hover tooltips ("Input.GetKey(key: string) -> boolean: ..."),
    /// or "" when there is nothing to say.
    static std::string CompletionDoc(const std::string& name);
    /// Warnings a syntax check can not see: an engine name that does not exist
    /// (Input.GetKeyy) and a handler that is never called (function M:Updte).
    static std::vector<ScriptDiagnostic> Lint(const std::string& source);
    /// One Inspector setting of a Lua script: a field of the returned table (or a
    /// global) holding a number, string, boolean or Vector3.
    struct Setting { std::string name, type, defaultText; };
    /// The script's settings in source order, found by running the chunk in a
    /// throwaway interpreter (no object attached, small budget). Empty on an error.
    static std::vector<Setting> Settings(const std::string& source);
    /// Re-indent a Lua source by its blocks (4 spaces a level): function / do / then /
    /// repeat / { / ( open one, end / until / } / ) close one, else and elseif sit one
    /// level out. Lines inside long strings and long comments are kept as they are.
    static std::string Format(const std::string& source);

    /// Run a Lua function the script handed the engine (Okay.Timer.after(2, function() ... end)), kept by its reference.
    /// Internal: the timer the API made calls it.
    void CallFunctionRef(int ref);
    /// False with "line L, column C: 'X' is not part of the OkayEngine API; use 'Y'" when the source uses a name of the
    /// other engine's API (FindRemovedApiUses, okay/Scripting/OkayApi.hpp).
    static bool RemovedNamesOk(const std::string& source, std::string* error);

    struct Impl;   ///< internal (engine/src/Lua/LuaScriptVM.cpp)
private:
    std::unique_ptr<Impl> m_impl;
    ScriptHost* m_host = nullptr;
    std::string m_lastError;
    std::string m_lastTraceback;
    int m_errorCount = 0;
    std::uint64_t m_budget = kDefaultBudget;
    bool m_quiet = false;   ///< print() goes nowhere (the Inspector's throwaway runs)
    bool Run(const std::string& handler, const std::vector<vs::VsValue>& args, vs::VsValue* ret, std::string* error);
};

} // namespace okay
