#pragma once
// The OkayEngine script API (docs/scripting/okay_api.md): the parts every script language binds.
//
// - The entries themselves are in the shared table (okay/Scripting/ScriptApiRegistry.hpp): every entry with an
//   `area` is part of this API. They are generated from scripts/okay_api.json.
// - OkayApiName spells an entry, a hook or a name by a language's letter-case rule.
// - OkayApiHooks: engine event -> hook name (on_update, on_hit_begin ...).
// - OkayApiRemovedNames / FindRemovedApiUses: the other engine's names that are not part of the API, and the
//   checker every language runs on a script's source ("'Debug.Log' is not part of the OkayEngine API; use 'Okay.log'").
// - The cross-language services (messages, announcements, the stores, calls, timers) that every language reaches
//   through the same entries; native helpers here let a language pass its own function values to the timers.
// Written for this engine from its own classes; no other engine's code or text.
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "okay/Scripting/ScriptVM.hpp"   // ScriptDiagnostic
#include "okay/VisualScript/VsValue.hpp"
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace okay {

class GameObject;
class Scene;

/// How a language spells API names: snake_case (OkayScript, Lua), PascalCase (C#, the typed language, visual-script
/// nodes) or camelCase (JavaScript). Areas are PascalCase in every language.
enum class ApiCase { Snake, Pascal, Camel };

/// "move_by" -> "move_by" / "MoveBy" / "moveBy".
std::string OkayApiCased(const std::string& snake, ApiCase c);
/// The full name of an API entry: "Okay.Transform.move_by" / "Okay.Transform.MoveBy" / "Okay.Transform.moveBy"; an
/// entry of the root area "Okay" is "Okay.log". "" for an entry that is not part of the API (no area).
std::string OkayApiName(const ScriptApiEntry& e, ApiCase c);
/// The language's case for a script language id ("okayscript", "lua" -> Snake; "csharp", "okayscript-next" -> Pascal;
/// "javascript" -> Camel).
ApiCase ApiCaseFor(const std::string& language);
/// Every entry of the API (those with an area), in description order.
std::vector<const ScriptApiEntry*> OkayApiEntries();

/// One hook: the engine event a VM is called with (CallStart's "Awake"/"Start", CallUpdate's "Update", CallEvent's
/// "on_fixed_update", "on_trigger_enter" ...) and the snake_case hook the script defines for it.
struct OkayApiHook {
    const char* event;
    const char* hook;
    const char* args;   ///< "", "dt" or "other"
    const char* doc;
};
const std::vector<OkayApiHook>& OkayApiHooks();
/// The hook name a script defines for an engine event, in a language's case ("on_fixed_update" -> "on_step" /
/// "OnStep" / "onStep"); the event may also be written in PascalCase ("OnEnable" reads as "on_enable"). For an event
/// that is not in the table (a game's own event name), the name itself.
std::string OkayApiHookFor(const std::string& engineEvent, ApiCase c);
/// True when `name` (in the language's case) is one of the API's hooks.
bool IsOkayApiHook(const std::string& name, ApiCase c);

/// A name that is not part of the API, and what to use instead.
struct OkayApiRemoved {
    const char* old;
    const char* use;
    const char* kind;        ///< "name" (used anywhere), "hook" (defined as a function), "attribute" ([Header(..)])
    const char* languages;   ///< "" = every language, else a comma list of language ids ("csharp")
};
const std::vector<OkayApiRemoved>& OkayApiRemovedNames();
/// The removed entry for `old` used as `kind` ("name", "hook", "attribute") in `language`, or null.
const OkayApiRemoved* FindRemovedApiName(const std::string& old, const std::string& kind, const std::string& language);
/// "'Debug.Log' is not part of the OkayEngine API; use 'Okay.log'" (the replacement in the language's case).
std::string RemovedApiMessage(const std::string& oldName, const OkayApiRemoved& r, ApiCase c);
/// Scan a script's source (any of our languages: comments //, /* */, -- and --[[ ]], strings '', "", ``) for
/// removed names and give one error per use with its line and column (1-based). `language` is the script language id.
std::vector<ScriptDiagnostic> FindRemovedApiUses(const std::string& source, const std::string& language);
/// The word a hover text uses for a value kind ("number", "Vector3"...); `listWord` is the language's word for a list.
const char* OkayApiKindWord(ScriptApiType t, const char* listWord);
/// "Okay.<area>: fn, fn, ..." in the language's case (the hover text of an area's name).
std::string OkayApiAreaSummary(const std::string& area, ApiCase c);
/// The name in `names` closest to `word` (at most 2 letters different), or "" (for "did you mean").
std::string NearestApiName(const std::string& word, const std::vector<std::string>& names);
/// The Script Editor's check of a name after `Okay.`: `first` is the word after `Okay.`, `second` the word after
/// `Okay.<first>.` (empty when there is none). Gives "" for a real name, else the message ("'Okay.Transform.move_bye' is
/// not part of the OkayEngine API; did you mean 'Okay.Transform.move_by'?"); `onSecond` says which word is wrong.
std::string OkayApiUnknownName(const std::string& first, const std::string& second, ApiCase c, bool& onSecond);
/// The API's rule when a call can't be done: one Console warning per place in a script. `warnedAt` remembers the
/// places of one script; `spelled` is the call as the language writes it. True when the warning was written now.
bool WarnApiCallOnce(std::set<std::string>& warnedAt, const ScriptApiEntry& e, int line, const std::string& objectName,
                     const std::string& spelled, const std::string& err);
/// The word scripts/okay_api.json uses for a value kind: "number", "int", "bool", "text", "vector", "object", "list",
/// "any", "none".
const char* OkayApiTypeWord(ScriptApiType t);
/// An entry's whole signature as a language writes it, with every parameter's kind and default and the result:
/// "Okay.Transform.move_by(offset: vector, target: object = self) -> none" (JavaScript: moveBy, C#: MoveBy).
std::string OkayApiSignature(const ScriptApiEntry& e, ApiCase c);
/// The entry a full API name spells in any language's case ("Okay.Transform.move_by", "Okay.Transform.MoveBy",
/// "Okay.Transform.moveBy", "Okay.log"), or null.
const ScriptApiEntry* FindOkayApi(const std::string& fullName);

/// One use of an OkayEngine API name in a script (CheckOkayApiCalls): the full name as written, its entry (null when it
/// is not part of the API), where it is, how many arguments a call gives, and each argument that is written as one text
/// literal ("ping" in Okay.Events.send("ping", n, "Target")), for reference lists.
struct OkayApiCallUse {
    std::string name;
    const ScriptApiEntry* entry = nullptr;
    int line = 0, column = 0;
    int args = -1;                    ///< -1: not a call (the name is read, not called)
    std::vector<std::string> texts;   ///< by argument position: the text of a text literal, "" for any other argument
    std::string Text(std::size_t i) const { return i < texts.size() ? texts[i] : std::string(); }
};
/// The static check of a script's calls into the OkayEngine API, for every language (OkayScript, Lua, JavaScript, C#),
/// before it runs: a name after `Okay.` that is not part of the API (with "did you mean"), a call with too few or too
/// many arguments for the entry, a component type given as text that no component has (Okay.Objects.component("Ligth")),
/// and in OkayScript a plain call of a function that is defined nowhere (not in the script, not a built-in of the
/// language and not in the shared table). Every problem is an error with its 1-based line and column. `builtins` are
/// the language's own names (IScriptVM::BuiltinNames) for the OkayScript check; `uses` gets every API name the script
/// writes. Comments and text are skipped as FindRemovedApiUses skips them.
std::vector<ScriptDiagnostic> CheckOkayApiCalls(const std::string& source, const std::string& language,
                                                const std::vector<std::string>& builtins = {},
                                                std::vector<OkayApiCallUse>* uses = nullptr);

/// True when `source` uses no removed name; otherwise false with "line L, column C: <message> (and N more)" in `error`.
bool RemovedApiNamesOk(const std::string& source, const std::string& language, std::string* error);

/// A setting line ("// setting group=\"Movement\" range=0..20 unit=\"m/s\" tip=\"..\" label=\"..\""), in the
/// property registry's words. `ok` is false when the line is not a setting line.
struct ScriptSettingInfo {
    bool ok = false;
    std::string group, label, tip, unit;
    bool hasRange = false;
    float low = 0.0f, high = 0.0f;
};
ScriptSettingInfo ParseSettingLine(const std::string& line);

/// One setting of a script, as Object Settings shows it and a scene overrides it.
struct ScriptSettingDecl {
    std::string name;          ///< the variable
    std::string type;          ///< the written type, if any ("float", "GameObject"); empty for `var x = 1`
    std::string defaultText;   ///< the value after `=`, as written ("" when there is none)
    int line = 0;              ///< 1-based line of the declaration
    ScriptSettingInfo info;    ///< the `// setting ...` line right above it (info.ok false when there is none)
};

/// The settings of an OkayScript source, the documented rule (docs/scripting/okayscript.md, "A first script"): every
/// top-level variable (`var speed = 2`, `speed = 2`, `float speed = 2`, `public var target`) is a setting unless it is
/// `private`, `static` or `const`; inside a `class` body only `public` fields are. Locals inside functions never are.
/// Comments (`//`, `#`, `/* */`) and text in quotes are skipped. Each setting takes the `// setting ...` line right above it.
std::vector<ScriptSettingDecl> OkayScriptSettings(const std::string& source);

/// The setting line (`// setting ...`, `-- setting ...` or `# setting ...`) right above the first line of `source` that
/// declares `name` (the name as a whole word before an `=` or as the last word of a declaration), for languages whose own
/// readers find the names (Lua, JavaScript). info.ok is false when there is none.
ScriptSettingInfo SettingLineFor(const std::string& source, const std::string& name);

namespace okayapi {

// ---- Services every language reaches (also through the entries of the Events, Store, Scripts and Timer areas).
/// Run `function(args...)` on every script (any language) on `target` that defines it; visual scripts on it hear
/// the custom event `function` with the first argument. Returns how many scripts and graphs ran it; `result` (when
/// given) gets the first script's answer.
int CallOnObject(GameObject* target, const std::string& function, const std::vector<vs::VsValue>& args,
                 vs::VsValue* result = nullptr, GameObject* sender = nullptr);
/// True when a script on `target` defines `function`.
bool ObjectHasFunction(GameObject* target, const std::string& function);
/// Run `fn` once after `seconds` (the scene's Scheduler, scaled time); dropped when `owner` is removed. Returns the
/// timer number (0 = not scheduled). A language passes its own function value here.
int After(GameObject* owner, float seconds, std::function<void()> fn);
/// Run `fn` every `seconds`. Returns the timer number.
int Every(GameObject* owner, float seconds, std::function<void()> fn);
bool CancelTimer(int timer);
/// Seconds until the timer runs next; -1 when it is gone.
float TimerRemaining(int timer);
/// Announce `event` to its listeners (Okay.Events.listen). Returns how many heard it.
int Announce(const std::string& event, const vs::VsValue& payload);
/// The scene store and the program store (Okay.Store).
void StoreSet(Scene* scene, const std::string& key, const vs::VsValue& v);   ///< scene null = the program store
vs::VsValue StoreGet(Scene* scene, const std::string& key, const vs::VsValue& fallback);
bool StoreHas(Scene* scene, const std::string& key);
void StoreErase(Scene* scene, const std::string& key);
/// The touch a hit or overlap hook is about to run for (ScriptComponent sets it): Okay.Physics.contact_point & co.
void SetContact(const Vec3& point, const Vec3& normal, float impactSpeed);
/// The step the script about to run is in (ScriptComponent sets it before on_update and each on_step): what
/// Okay.Time.delta answers. A negative value = not inside a script call (Okay.Time.delta reads okay::Time then).
void SetScriptDelta(float dt);
float ScriptDelta();
/// For tests: forget every listener, stored value and the last ray.
void ResetServices();

} // namespace okayapi

} // namespace okay
