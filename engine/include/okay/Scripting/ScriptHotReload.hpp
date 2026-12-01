#pragma once
// Script hot reload: while the game runs, a script whose file was saved is compiled again and swapped in, and its object
// keeps the values of the variables whose names and kinds of value still match. A version that does not compile leaves
// the old one running and reports the error. docs/scripting/hot_reload.md.
//
// One hook for every language: ScriptComponent::HotSwap compiles the new text in a fresh VM of the same language
// (IScriptVM::Validate first, so a broken file never runs any of its code), then hands the old and new VMs to the
// language's state carrier. The default carrier copies every global / field (IScriptVM::GlobalNames, GetGlobal,
// SetGlobal) whose name exists in both and whose value kind (number, text, bool, vector, list, map, object) is the same.
// A language whose state is not all in GlobalNames registers its own carrier with RegisterStateCarrier.
//
// Written for this project; no code taken from another engine (CLAUDE.md 19a).
#include "okay/Scripting/ScriptVM.hpp"

#include <functional>
#include <string>
#include <vector>

namespace okay {

class Scene;
class ScriptComponent;

struct HotReloadResult {
    bool ok = false;                     ///< the new version is running
    std::string error;                   ///< why not (the compile error); the old version keeps running
    std::vector<std::string> kept;       ///< variables whose values were carried over
    std::vector<std::string> dropped;    ///< variables of the old version whose name or kind no longer matches
    std::vector<std::string> added;      ///< variables only the new version has (they start at their new defaults)
};

/// Copies a running script's state from the old VM to the new one. Fills result.kept / dropped / added.
using StateCarrier = std::function<void(IScriptVM& from, IScriptVM& to, HotReloadResult& result)>;

namespace hotreload {

/// The kind of a value for the "same kind" rule ("number", "text", "bool", "vector", "color", "list", "map", "object",
/// "null"). A null on either side matches anything (a variable that was not set yet).
const char* ValueKind(const vs::VsValue& v);

/// The default carrier: GlobalNames / GetGlobal / SetGlobal, names and kinds that match.
void CarryGlobals(IScriptVM& from, IScriptVM& to, HotReloadResult& result);

/// Use `carrier` for scripts of `language` ("okayscript", "csharp", "lua", "javascript"). Replaces an earlier one.
void RegisterStateCarrier(const std::string& language, StateCarrier carrier);
/// The carrier for a language (the default when none was registered).
const StateCarrier& CarrierFor(const std::string& language);

/// Watch scripts while the game runs: each Script component with a file looks at its file's time about twice a second
/// and swaps in a saved change (the editor turns this on for Play; an exported game never does unless asked with the
/// environment variable OKAY_SCRIPT_HOT_RELOAD=1).
void SetWatching(bool on);
bool Watching();
/// Seconds between looks at a file (default 0.5).
void SetInterval(float seconds);
float Interval();
/// A file time not known yet. (A file's time count can be below zero: the standard library's file clock starts in
/// another year than the system clock, so -1 is not free to mean "unknown".)
constexpr long long kNoFileTime = (-9223372036854775807LL - 1);
/// One look at a watched file, for a component's PollHotReload: true when watching is on, `dt` brought `timer` past
/// Interval() and the file's time changed since the last look (`stamp` starts at kNoFileTime: the first look only notes it).
bool FileChanged(const std::string& path, float dt, float& timer, long long& stamp);

/// Swap in `text` as the new version of `path` in every Script component of `scene` that runs that file (the editor calls
/// it when the Script Editor saves during Play, so the change is picked up at once). The results, one per component.
std::vector<HotReloadResult> ReloadFile(Scene& scene, const std::string& path, const std::string& text);

/// What happened at the last swaps, newest last (the editor's Console shows them; tests read them). At most 64 kept.
struct ReloadEvent { std::string file, object, language; HotReloadResult result; };
const std::vector<ReloadEvent>& History();
void ClearHistory();
/// Called after each swap (the editor writes a Console line). May be empty.
extern std::function<void(const ReloadEvent&)> onReload;
/// Record a swap (ScriptComponent::HotSwap and the visual-script reload call it).
void Note(const ReloadEvent& ev);

} // namespace hotreload
} // namespace okay
