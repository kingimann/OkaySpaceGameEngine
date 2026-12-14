#pragma once
// The scripting automation commands' shared pieces (ScriptTools.cpp, ScriptModules.cpp): the gameplay module library and
// the sandbox run both the commands and the modules' own tests use. Internal to engine/src/Automation.
#include "okay/Automation/Automation.hpp"
#include <functional>
#include <string>
#include <vector>

namespace okay {
class Scene;
class ScriptComponent;
namespace testing { class PlayTest; }
}

namespace okay::automation::scripttools {

/// One setting of a module: the script variable, its default as the script writes it, and what it does.
struct ModuleSetting {
    const char* name;
    const char* def;
    const char* about;
};

/// A reusable gameplay module: an OkayScript script on the OkayEngine API, its settings (the script's variables, shown in
/// the Inspector), the parts the object needs, the functions other scripts call on it, the events it announces, and its
/// own test (a .okaytest document without "script"/"source": the module's text is used), run by script.test.
struct ScriptModule {
    const char* id;
    const char* title;
    const char* about;
    std::vector<ModuleSetting> settings;
    std::vector<const char*> parts;
    std::vector<const char*> functions;
    std::vector<const char*> events;
    const char* source;
    const char* test;
};
const std::vector<ScriptModule>& ScriptModules();
const ScriptModule* FindScriptModule(const std::string& id);

/// The line number in a script error message ("line 12: ...", "script:12: ..."), 0 when none (ScriptRun.cpp).
int ScriptErrorLine(const std::string& message);

/// What one sandbox run does: a game script on one object in a scene of its own (empty, or a copy of the host's scene),
/// stepped frame by frame headless (okay::testing::PlayTest), with keys and function calls at given frames.
struct SandboxSpec {
    std::string source, language, file;   ///< file: the script's path (error and debugger names), may be empty
    int frames = 60;
    float dt = 1.0f / 60.0f;
    double seconds = 10.0;                ///< wall-clock limit, checked between frames
    long long budget = 5000000;           ///< steps per frame (OkayScript) or per call (Lua, JavaScript)
    std::string sceneText;                ///< non-empty: start from this scene (a copy of the host's)
    json::Value object;                   ///< {name, position, tag, parts: [types]} for the script's own object
    json::Value objects;                  ///< more objects: [{name, position, tag, parts}]
    json::Value settings;                 ///< {variable: value}: the script's settings, applied after it compiles
    json::Value input;                    ///< [{frame, key, action: down | up | tap}]
    json::Value calls;                    ///< [{frame, function, args: []}]
    bool profile = false;
};

/// Called after the last frame, before the sandbox is taken down: read the scene, the script, add to the answer.
using SandboxAfter = std::function<void(testing::PlayTest&, ScriptComponent*, json::Value& out)>;

/// Run a sandbox. The answer: {ok, language, frames, stopped, output, errors: [{frame, message, line, stack, locals}],
/// warnings, globals, object, timing, profile?}. `ok` is false when the script did not compile or any error was logged.
/// Fails (Result not ok) only for a spec that cannot be set up (a bad object, a scene that does not load).
Result RunSandbox(Scene& host, const SandboxSpec& spec, const SandboxAfter& after = nullptr);

/// Read a sandbox spec's fields from a JSON object (a command's parameters or a test document); false with `why`.
bool SpecFromJson(const json::Value& j, SandboxSpec& spec, std::string& why);

/// Run one test document (.okaytest) whose script text and language are already in `spec`: the sandbox, then every
/// "expect" entry. {name, ok, checks: [{check, ok, wanted, got}], errors, frames, output}.
json::Value RunTestDocument(Scene& host, const json::Value& doc, const SandboxSpec& spec);

/// The static check (compiler + OkayEngine API calls) of one script text: {ok, errors, warnings, problems: [{line, column,
/// severity, message, source}], calls}.
json::Value CheckScriptText(const std::string& source, const std::string& language);

} // namespace okay::automation::scripttools
