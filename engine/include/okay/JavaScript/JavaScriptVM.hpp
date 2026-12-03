#pragma once
#include "okay/Scripting/ScriptVM.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okay {

struct HotReloadResult;

namespace js { class Runtime; }

/// JavaScript game scripts (language id "javascript", `.js` files) on our own
/// engine okay::js (engine/src/JavaScript). A script exports its behaviour:
///
///     export default class Player {
///         speed = 5;                        // fields are the Inspector settings
///         onStart() { Okay.log("hi " + Okay.Objects.name()); }
///         onUpdate(dt) { Okay.Transform.moveBy(new Vector3(0, 0, this.speed * dt)); }
///         onOverlapBegin(other) { Okay.log(Okay.Objects.name(other)); }
///     }
///
/// `export default { speed: 5, onUpdate(dt) { ... } }` works the same, and a
/// script without an export uses its global functions (`function onUpdate(dt) {}`).
/// The engine API is the OkayEngine script API (docs/scripting/okay_api.md): the
/// object `Okay` with one object per area, bound from the shared table every
/// language uses (okay/Scripting/OkayApi.hpp), spelled camelCase.
class JavaScriptVM : public IScriptVM {
public:
    static constexpr const char* kLanguage = "javascript";
    /// Instructions (and library work) one callback (Start, Update, an event) may use before it is stopped.
    static constexpr std::uint64_t kDefaultBudget = 20'000'000;

    JavaScriptVM();
    ~JavaScriptVM() override;

    const char* Language() const override { return kLanguage; }
    OKAY_SCRIPT_VM_OVERRIDES   // the IScriptVM overrides every backend declares (ScriptVM.hpp)

    // dup-allow-begin: the statics every text-language backend gives the editor (LuaScriptVM declares the same set)
    /// The last runtime error ("script:12: TypeError: message"), empty if none.
    const std::string& LastError() const { return m_lastError; }
    /// Hot reload (okay/Scripting/ScriptHotReload.hpp): copy the running script's state into a freshly loaded version: the
    /// script object's fields, top-level let / const and globals the new version also has with the same kind of value;
    /// arrays and plain objects are copied deeply. Registered as the carrier for "javascript".
    static void CarryState(JavaScriptVM& from, JavaScriptVM& to, HotReloadResult& result);
    /// Run a function the script handed the engine (Okay.Timer.after(2, () => boom())), kept by its reference.
    /// Internal: the timer the API made calls it.
    void CallFunctionRef(int ref);
    /// False with "line L, column C: 'X' is not part of the OkayEngine API; use 'Y'" when the source uses a name of the
    /// other engine's API (FindRemovedApiUses, okay/Scripting/OkayApi.hpp).
    static bool RemovedNamesOk(const std::string& source, std::string* error);
    int ErrorCount() const { return m_errorCount; }
    /// Change the per-callback budget (tests).
    void SetBudget(std::uint64_t instructions) { m_budget = instructions; }
    /// Change the heap limit in bytes (tests; default 256 MB).
    void SetMemoryLimit(std::size_t bytes);

    /// The JavaScript words, library names and bound engine names (for the editor).
    static std::vector<std::string> CompletionNames();
    /// What can follow `receiver.` ("Okay", "Okay.Transform", "Math"), for member autocomplete.
    static std::vector<std::string> CompletionMembers(const std::string& receiver);
    /// A one-line description of a completion name for hover tooltips, or "".
    static std::string CompletionDoc(const std::string& name);
    /// Warnings a syntax check can not see: an API name that does not exist (Okay.Transform.movBy)
    /// and a hook that is never called (onUpdte).
    static std::vector<ScriptDiagnostic> Lint(const std::string& source);
    /// One Inspector setting: a field of the exported class or object (or a top-level variable)
    /// holding a number, string, boolean or Vector3.
    struct Setting { std::string name, type, defaultText; };
    /// The script's settings in source order, from running it in a throwaway engine (small budget,
    /// no output). Empty on an error.
    static std::vector<Setting> Settings(const std::string& source);
    /// Re-indent by brackets ({ [ ( open a level, } ] ) close one), 4 spaces a level; the inside of
    /// multi-line strings and template literals is kept as it is.
    static std::string Format(const std::string& source);
    // dup-allow-end

    struct Impl;   ///< internal (engine/src/JavaScript/JavaScriptVM.cpp)
private:
    std::unique_ptr<Impl> m_impl;
    ScriptHost* m_host = nullptr;
    std::string m_lastError;
    int m_errorCount = 0;
    std::uint64_t m_budget = kDefaultBudget;
    std::size_t m_memoryLimit = 256u << 20;
    bool m_quiet = false;
    bool Run(const std::string& handler, const std::vector<vs::VsValue>& args, vs::VsValue* ret, std::string* error);
};

} // namespace okay
