// Automation: the scripting commands an outside AI, OkayBuilder, scripts and other programs use to understand, check, run,
// debug, profile and test game scripts (docs/design/automation_capabilities.md, section S). Each one calls the system that
// already does the work:
//
//   api.describe     one OkayEngine API entry (or an area, or a hook) with its whole signature in every script language
//                    (okay/Scripting/OkayApi.hpp: OkayApiSignature, OkayApiCased, OkayApiHooks)
//   api.check        the static check before anything runs: the language's own parser (IScriptVM::ValidateAll) and every
//                    call into the API (CheckOkayApiCalls: names that do not exist, argument counts, component types, in
//                    OkayScript a function defined nowhere), each with its line and column
//   script.project   the project's scripts and graphs: what each defines, which API functions it calls, which events,
//                    stored values, objects, tags and scenes it names, and which objects of the open scene run it
//   script.impact    every place that uses a name (an API function, a function, an event, a stored value, an object,
//                    a tag, a file, a block type): what could break if it changes
//   script.sandbox   a game script on one object in a scene of its own (empty or a copy of the open one), N frames
//                    headless (okay::testing::PlayTest), with keys and calls at given frames, time and step limits; its
//                    output, its errors with the call stack and the variables where each one happened (the script
//                    debugger, okay/Scripting/ScriptDebug.hpp), its variables at the end, and with profile the
//                    statements and time per function and line
//   script.test      run test documents (.okaytest, JSON: a sandbox run and what must be true after it) and a module's
//                    own test; results as data
//   script.make_test write a test for a script from a sandbox run (no errors, its variables and its object's place at the
//                    end: what it does now, so a later change that alters it is caught)
//   script.modules / script.add_module   the library of tested gameplay modules (ScriptModules.cpp) and OkayBuilder's
//                    rules for graphs (vs.build), in one list; add one to the project and, with an object, put it there
//
// Our own code on the engine's interfaces. The test document format is our own (docs/engine/automation.md).
#include "okay/Automation/Automation.hpp"
#include "ScriptToolsInternal.hpp"

#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/JavaScript/JavaScriptVM.hpp"
#include "okay/Lua/LuaScriptVM.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "okay/Scripting/ScriptBindings.hpp"
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/Scripting/ScriptVM.hpp"
#include "okay/Testing/PlayTest.hpp"
#include "okay/VisualScript/Builder/OkayBuilder.hpp"
#include "okay/VisualScript/VsEditGraph.hpp"
#include "okay/VisualScript/VsTypes.hpp"   // ValidateGraphText
#include "okayscript/Runtime.hpp"   // okayscript::StepBudget

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <typeindex>
#include <typeinfo>

namespace okay::automation {

using json::Value;

namespace scripttools {

namespace {

namespace fs = std::filesystem;

const char* const kLanguages[] = {"okayscript", "lua", "javascript", "csharp"};

bool IsScriptFile(const fs::path& p) {
    const std::string e = str::LowerAscii(p.extension().u8string());
    return e == ".okay" || e == ".lua" || e == ".js" || e == ".cs";
}

std::string RelTo(const std::string& path, const std::string& root) {
    if (root.empty()) return path;
    std::error_code ec;
    const fs::path r = fs::relative(fs::u8path(path), fs::u8path(root), ec);
    if (ec || r.empty() || r.u8string().compare(0, 2, "..") == 0) return path;
    return r.generic_u8string();
}

/// The script a command names: `source` (with `language`, default okayscript) or `file` (absolute, or in the project or its
/// Assets; the language from its extension unless given). False with a failure.
bool ScriptArg(Call& c, std::string& source, std::string& language, std::string& file, Result& fail) {
    language = c.Str("language");
    if (c.Has("file") && c.Has("source")) { fail = Result::Fail(code::InvalidParams, "Give the script's text (source) or a file, not both."); return false; }
    if (c.Has("file")) {
        file = ProjectPath(c.host().projectDir(), c.Str("file"), false);
        if (!ReadAssetText(file, source)) { fail = Result::Fail(code::NotFound, "The script file " + c.Str("file") + " cannot be read."); return false; }
        if (language.empty()) language = ScriptLanguageForExtension(fs::u8path(file).extension().u8string());
    } else if (c.Has("source")) {
        source = c.Str("source");
    } else {
        fail = Result::Fail(code::InvalidParams, "Give the script's text (source) or a file.");
        return false;
    }
    if (language.empty()) language = "okayscript";
    if (language == "cs") language = "csharp";
    if (language == "js") language = "javascript";
    return true;
}

Value Vec(const Vec3& v) { return Vec3Json(v.x, v.y, v.z); }

/// A JSON value as the text a Script component's settings hold (ScriptComponent::fields).
std::string SettingText(const Value& v) {
    if (v.IsString()) return v.string;
    if (v.IsBool()) return v.boolean ? "true" : "false";
    if (v.IsNumber()) {
        char b[48];
        std::snprintf(b, sizeof b, "%.9g", v.number);
        return b;
    }
    return json::Write(v);
}

/// Make an object for a sandbox from {name, position, rotation, tag, active, parts: [types]}.
GameObject* MakeObject(Scene& scene, const Value& spec, const std::string& defName, std::string& why) {
    std::string name = defName;
    if (const Value* n = spec.Get("name"); n && n->IsString() && !n->string.empty()) name = n->string;
    GameObject* go = scene.CreateGameObject(name);
    if (!go) { why = "the object " + name + " could not be made"; return nullptr; }
    float p[3];
    if (const Value* pos = spec.Get("position")) {
        if (!JsonToVec3(*pos, p)) { why = name + ": position must be {x, y, z} or [x, y, z]"; return nullptr; }
        go->transform->SetPosition(Vec3(p[0], p[1], p[2]));
    }
    if (const Value* rot = spec.Get("rotation")) {
        if (!JsonToVec3(*rot, p)) { why = name + ": rotation must be degrees {x, y, z}"; return nullptr; }
        go->transform->SetRotation(Quat::Euler(p[0], p[1], p[2]));
    }
    if (const Value* t = spec.Get("tag"); t && t->IsString()) go->tag = t->string;
    if (const Value* parts = spec.Get("parts"))
        for (const Value& part : parts->array) {
            if (!part.IsString()) continue;
            auto info = PropertyRegistry::FindByName(part.string);
            Component* made = info && info->add ? info->add(*go) : nullptr;
            if (!made)
                if (const scriptbind::ClassBinding* cls = scriptbind::FindClass(part.string); cls && cls->add) made = cls->add(*go);
            if (!made) { why = name + ": there is no part (component type) called '" + part.string + "'"; return nullptr; }
        }
    if (const Value* a = spec.Get("active"); a && a->IsBool()) go->active = a->boolean;
    return go;
}

Value ObjectState(Scene& scene, const std::string& guid) {
    GameObject* go = scene.FindByGuid(guid);
    if (!go || go->IsDestroyed()) return Value::Obj().Set("exists", Value::Boolean(false));
    return Value::Obj().Set("exists", Value::Boolean(true)).Set("name", Value::Str(go->name)).Set("active", Value::Boolean(go->ActiveInHierarchy()))
        .Set("position", Vec(go->transform->Position())).Set("rotation", Vec(go->transform->Rotation().ToEuler()));
}

/// The script debugger, borrowed for a sandbox run: the person's handler, watches and switches are put back after it.
struct BorrowDebugger {
    scriptdbg::ScriptDebugger& d = scriptdbg::ScriptDebugger::Get();
    std::function<void(const scriptdbg::StopEvent&)> onStop = d.onStop;
    std::vector<std::string> watches = d.Watches();
    bool stopOnErrors = d.stopOnErrors, enabled = d.enabled;
    BorrowDebugger() { d.ClearWatches(); d.stopOnErrors = true; d.enabled = true; }
    ~BorrowDebugger() {
        d.Continue();
        d.onStop = onStop;
        for (const std::string& w : watches) d.AddWatch(w);
        d.stopOnErrors = stopOnErrors;
        d.enabled = enabled;
    }
};

struct ProfStat { long long statements = 0; double ms = 0.0; };

} // namespace

bool SpecFromJson(const Value& j, SandboxSpec& s, std::string& why) {
    if (const Value* v = j.Get("frames")) {
        if (!v->IsNumber() || v->number < 0 || v->number > 36000) { why = "frames must be 0 to 36000"; return false; }
        s.frames = (int)v->number;
    }
    if (const Value* v = j.Get("dt")) {
        if (!v->IsNumber() || !(v->number > 0.0) || v->number > 1.0) { why = "dt must be above 0 and at most 1 second"; return false; }
        s.dt = (float)v->number;
    }
    if (const Value* v = j.Get("seconds")) {
        if (!v->IsNumber() || !(v->number > 0.0) || v->number > 120.0) { why = "seconds must be above 0 and at most 120"; return false; }
        s.seconds = v->number;
    }
    if (const Value* v = j.Get("budget")) {
        if (!v->IsNumber() || v->number < 1000 || v->number > 500000000) { why = "budget must be 1000 to 500000000 steps"; return false; }
        s.budget = (long long)v->number;
    }
    for (const char* k : {"object", "settings"}) if (const Value* v = j.Get(k); v && !v->IsObject()) { why = std::string(k) + " must be an object"; return false; }
    for (const char* k : {"objects", "input", "calls"}) if (const Value* v = j.Get(k); v && !v->IsArray()) { why = std::string(k) + " must be a list"; return false; }
    if (const Value* v = j.Get("object")) s.object = *v;
    if (const Value* v = j.Get("objects")) s.objects = *v;
    if (const Value* v = j.Get("settings")) s.settings = *v;
    if (const Value* v = j.Get("input")) s.input = *v;
    if (const Value* v = j.Get("calls")) s.calls = *v;
    if (const Value* v = j.Get("profile"); v && v->IsBool()) s.profile = v->boolean;
    return true;
}

Value CheckScriptText(const std::string& source, const std::string& language) {
    Value problems = Value::Arr();
    int errors = 0, warnings = 0;
    std::vector<ScriptDiagnostic> found;
    std::vector<std::string> builtins;
    std::unique_ptr<IScriptVM> vm = CreateScriptVM(language);
    if (vm) {
        builtins = vm->BuiltinNames();
        for (ScriptDiagnostic d : vm->ValidateAll(source)) found.push_back(std::move(d));
    } else {
        found.push_back({0, "There is no script language '" + language + "' in this build (okayscript, lua, javascript, csharp).", 0, 0});
    }
    const std::size_t compilerCount = found.size();
    std::vector<OkayApiCallUse> uses;
    for (ScriptDiagnostic d : CheckOkayApiCalls(source, language, builtins, &uses)) found.push_back(std::move(d));
    // One problem per place: the API check's error replaces a parser's warning at the same line and column (the Lua and
    // JavaScript lint warn about the same unknown names).
    std::vector<bool> drop(found.size(), false);
    for (std::size_t i = 0; i < found.size(); ++i)
        for (std::size_t k = 0; k < found.size(); ++k)
            if (i != k && !drop[k] && found[i].line == found[k].line && (found[i].column == found[k].column || found[i].message == found[k].message) &&
                (found[i].severity > found[k].severity || (found[i].severity == found[k].severity && i > k)))
                { drop[i] = true; break; }
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < found.size(); ++i) if (!drop[i]) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return found[a].line != found[b].line ? found[a].line < found[b].line : found[a].column < found[b].column;
    });
    for (std::size_t i : order) {
        const ScriptDiagnostic& d = found[i];
        (d.severity == 0 ? errors : warnings)++;
        problems.Push(Value::Obj().Set("line", Value::Num(d.line)).Set("column", Value::Num(d.column))
                          .Set("severity", Value::Str(d.severity == 0 ? "error" : "warning")).Set("message", Value::Str(d.message))
                          .Set("source", Value::Str(i < compilerCount ? "compiler" : "api")));
    }
    Value calls = Value::Arr();
    for (const OkayApiCallUse& u : uses)
        calls.Push(Value::Obj().Set("name", Value::Str(u.name)).Set("line", Value::Num(u.line)).Set("column", Value::Num(u.column))
                       .Set("args", Value::Num(u.args)).Set("known", Value::Boolean(u.entry != nullptr)));
    return Value::Obj().Set("ok", Value::Boolean(errors == 0)).Set("language", Value::Str(language)).Set("errors", Value::Num(errors))
        .Set("warnings", Value::Num(warnings)).Set("problems", std::move(problems)).Set("calls", std::move(calls));
}

Result RunSandbox(Scene& host, const SandboxSpec& s, const SandboxAfter& after) {
    if (!CreateScriptVM(s.language)) return Result::Fail(code::InvalidParams, "There is no script language '" + s.language + "' here (okayscript, lua, javascript, csharp).");
    testing::PlayTestOptions opt;
    opt.dt = s.dt;
    opt.muteConsole = true;
    testing::PlayTest pt(opt);
    (void)host;
    if (!s.sceneText.empty() && !pt.LoadSceneText(s.sceneText))
        return Result::Fail(code::Failed, "The scene could not be copied into the sandbox: " + pt.LastError());
    std::string why;
    for (const Value& o : s.objects.array)
        if (!MakeObject(pt.scene(), o, "Object", why)) { pt.ClearLog(); return Result::Fail(code::InvalidParams, why); }
    GameObject* go = MakeObject(pt.scene(), s.object, "Script", why);
    if (!go) { pt.ClearLog(); return Result::Fail(code::InvalidParams, why); }
    const std::string guid = go->Guid();

    // The debugger: a runtime error stops here first, with its call stack and variables; with profile every statement does.
    BorrowDebugger dbg;
    using Clock = std::chrono::steady_clock;
    Value stacks = Value::Arr();
    std::map<std::string, ProfStat> perFunction;
    std::map<std::pair<std::string, int>, ProfStat> perLine;
    bool profiling = false, havePrev = false;
    std::string prevFn;
    int prevLine = 0;
    Clock::time_point lastExit = Clock::now();
    dbg.d.onStop = [&](const scriptdbg::StopEvent& ev) {
        const Clock::time_point now = Clock::now();
        if (ev.reason == scriptdbg::StopReason::Error) {
            Value frames = Value::Arr(), locals = Value::Arr();
            for (const scriptdbg::StackFrame& f : ev.frames)
                frames.Push(Value::Obj().Set("function", Value::Str(f.function)).Set("file", Value::Str(f.file)).Set("line", Value::Num(f.line)));
            for (const scriptdbg::Variable& v : ev.locals)
                locals.Push(Value::Obj().Set("name", Value::Str(v.name)).Set("value", Value::Str(v.value)).Set("type", Value::Str(v.type)));
            if (stacks.array.size() < 20)
                stacks.Push(Value::Obj().Set("frame", Value::Num(pt.Frame())).Set("line", Value::Num(ev.line)).Set("message", Value::Str(ev.message))
                                .Set("stack", std::move(frames)).Set("locals", std::move(locals)));
        } else if (profiling) {
            if (havePrev) {
                const double ms = std::chrono::duration<double, std::milli>(now - lastExit).count();
                perFunction[prevFn].ms += ms;
                perLine[{prevFn, prevLine}].ms += ms;
            }
            prevFn = ev.frames.empty() ? std::string("(top level)") : ev.frames[0].function;
            prevLine = ev.line;
            ++perFunction[prevFn].statements;
            ++perLine[{prevFn, prevLine}].statements;
            havePrev = true;
            dbg.d.RequestStep(scriptdbg::Step::Into);
        }
        lastExit = Clock::now();
    };

    ScriptComponent* sc = go->AddComponent<ScriptComponent>(s.language);
    if (!s.file.empty()) sc->SetPath(s.file);
    for (const auto& kv : s.settings.object) sc->fields[kv.first] = SettingText(kv.second);
    struct BudgetScope {
        long long was = okayscript::StepBudget();
        ~BudgetScope() { okayscript::StepBudget() = was; }
    } budgetScope;
    const bool isOkayScript = s.language == "okayscript";
    if (isOkayScript) okayscript::StepBudget() = s.budget;
    std::string loadError;
    const bool loaded = sc->LoadSource(s.source, &loadError);
    if (loaded && sc->VM()) {
        if (auto* lua = dynamic_cast<LuaScriptVM*>(sc->VM())) lua->SetBudget((std::uint64_t)s.budget);
        if (auto* js = dynamic_cast<JavaScriptVM*>(sc->VM())) js->SetBudget((std::uint64_t)s.budget);
    }

    std::string stopped;
    double totalMs = 0.0, worstMs = 0.0;
    int ran = 0;
    std::size_t seenLines = 0;
    const Clock::time_point began = Clock::now();
    if (loaded) {
        for (int f = 0; f < s.frames; ++f) {
            for (const Value& in : s.input.array) {
                const Value* fr = in.Get("frame");
                const Value* key = in.Get("key");
                if (!fr || !key || !key->IsString() || (int)fr->number != f) continue;
                const std::string action = in.Get("action") && in.Get("action")->IsString() ? in.Get("action")->string : std::string("tap");
                if (action == "down") pt.KeyDown(key->string);
                else if (action == "up") pt.KeyUp(key->string);
                else pt.TapKey(key->string);
            }
            for (const Value& call : s.calls.array) {
                const Value* fr = call.Get("frame");
                const Value* fn = call.Get("function");
                if (!fr || !fn || !fn->IsString() || (int)fr->number != f || !sc->VM()) continue;
                std::vector<vs::VsValue> args;
                if (const Value* a = call.Get("args"))
                    for (const Value& x : a->array) {
                        vs::VsValue v;
                        std::string bad;
                        if (!JsonToScriptValue(pt.scene(), x, v, bad)) { Log::Error("sandbox call ", fn->string, ": ", bad); continue; }
                        args.push_back(std::move(v));
                    }
                std::string err;
                scriptdbg::ScriptFileScope scope(sc->DebugFile());
                sc->VM()->CallEventArgs(fn->string, args, &err);
                if (!err.empty()) Log::Error(fn->string, ": ", err);
            }
            if (isOkayScript) okayscript::StepBudget() = s.budget;
            if (s.profile) { profiling = true; havePrev = false; dbg.d.RequestStep(scriptdbg::Step::Into); }
            const Clock::time_point a = Clock::now();
            pt.Step();
            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - a).count();
            totalMs += ms;
            worstMs = std::max(worstMs, ms);
            ++ran;
            bool outOfSteps = false;
            const std::vector<testing::LogLine>& lines = pt.LogLines();
            for (; seenLines < lines.size(); ++seenLines)
                if (lines[seenLines].level >= Log::Level::Error && lines[seenLines].text.find("budget") != std::string::npos) outOfSteps = true;
            if (outOfSteps) { stopped = "budget"; break; }
            if (pt.QuitRequested()) { stopped = "quit"; break; }
            if (std::chrono::duration<double>(Clock::now() - began).count() > s.seconds) { stopped = "time"; break; }
        }
    }
    profiling = false;
    dbg.d.Continue();

    Value out = Value::Obj();
    Value output = Value::Arr(), errors = Value::Arr(), warnings = Value::Arr();
    int errorCount = 0;
    if (!loaded) {
        ++errorCount;
        errors.Push(Value::Obj().Set("frame", Value::Num(0)).Set("message", Value::Str(loadError)).Set("line", Value::Num(ScriptErrorLine(loadError)))
                        .Set("when", Value::Str("compile")));
    }
    std::size_t nextStack = 0;
    for (const testing::LogLine& l : pt.LogLines()) {
        const char* level = l.level >= Log::Level::Error ? "error" : l.level >= Log::Level::Warning ? "warning" : "info";
        if (output.array.size() < 400)
            output.Push(Value::Obj().Set("frame", Value::Num(l.frame)).Set("level", Value::Str(level)).Set("text", Value::Str(l.text)));
        if (l.level >= Log::Level::Error) {
            ++errorCount;
            if (errors.array.size() >= 50) continue;
            Value e = Value::Obj().Set("frame", Value::Num(l.frame)).Set("message", Value::Str(l.text)).Set("line", Value::Num(ScriptErrorLine(l.text)));
            // The debugger's stop for this error (they come in the same order), with its stack and variables.
            if (nextStack < stacks.array.size()) {
                const Value& st = stacks.array[nextStack];
                const std::string msg = st.Get("message") ? st.Get("message")->string : std::string();
                if (msg.empty() || l.text.find(msg.substr(0, std::min<std::size_t>(msg.size(), 40))) != std::string::npos) {
                    if (st.Get("line") && st.Get("line")->number > 0) e.Set("line", *st.Get("line"));
                    e.Set("stack", *st.Get("stack")).Set("locals", *st.Get("locals"));
                    ++nextStack;
                }
            }
            errors.Push(std::move(e));
        } else if (l.level >= Log::Level::Warning && warnings.array.size() < 50) {
            warnings.Push(Value::Obj().Set("frame", Value::Num(l.frame)).Set("message", Value::Str(l.text)).Set("line", Value::Num(ScriptErrorLine(l.text))));
        }
    }
    Value globals = Value::Obj();
    GameObject* alive = pt.scene().FindByGuid(guid);
    if (loaded && sc && alive && !alive->IsDestroyed() && sc->VM())
        for (const std::string& name : sc->VM()->GlobalNames()) globals.Set(name, ScriptValueToJson(sc->VM()->GetGlobal(name)));
    out.Set("ok", Value::Boolean(loaded && errorCount == 0)).Set("language", Value::Str(s.language)).Set("compiled", Value::Boolean(loaded))
        .Set("frames", Value::Num(ran)).Set("stopped", Value::Str(stopped)).Set("output", std::move(output)).Set("errors", std::move(errors))
        .Set("warnings", std::move(warnings)).Set("globals", std::move(globals)).Set("object", ObjectState(pt.scene(), guid))
        .Set("timing", Value::Obj().Set("ms", Value::Num(totalMs)).Set("msPerFrame", Value::Num(ran ? totalMs / ran : 0.0)).Set("worstFrameMs", Value::Num(worstMs)));
    if (s.profile) {
        long long all = 0;
        double allMs = 0.0;
        for (const auto& kv : perFunction) { all += kv.second.statements; allMs += kv.second.ms; }
        std::vector<std::pair<std::string, ProfStat>> fns(perFunction.begin(), perFunction.end());
        std::sort(fns.begin(), fns.end(), [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
        Value fj = Value::Arr();
        for (const auto& kv : fns)
            fj.Push(Value::Obj().Set("function", Value::Str(kv.first)).Set("statements", Value::Num((double)kv.second.statements))
                        .Set("ms", Value::Num(kv.second.ms)).Set("share", Value::Num(allMs > 0 ? kv.second.ms / allMs : 0.0)));
        std::vector<std::pair<std::pair<std::string, int>, ProfStat>> lines(perLine.begin(), perLine.end());
        std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
        Value lj = Value::Arr();
        for (std::size_t i = 0; i < lines.size() && i < 20; ++i)
            lj.Push(Value::Obj().Set("function", Value::Str(lines[i].first.first)).Set("line", Value::Num(lines[i].first.second))
                        .Set("statements", Value::Num((double)lines[i].second.statements)).Set("ms", Value::Num(lines[i].second.ms)));
        out.Set("profile", Value::Obj().Set("statements", Value::Num((double)all)).Set("functions", std::move(fj)).Set("lines", std::move(lj))
                               .Set("note", Value::Str("Statements are counted exactly. Times are measured between statements while the debugger steps "
                                                       "through every one, so they are slower than a normal run: compare functions with them.")));
    }
    // The script's object may have removed itself (a pickup): then its Script component is gone too.
    GameObject* still = pt.scene().FindByGuid(guid);
    if (!still || still->IsDestroyed()) sc = nullptr;
    if (after) after(pt, sc, out);
    pt.ClearLog();   // the errors are in the answer; nothing is reported to a running test
    pt.Finish();
    return Result::Ok(std::move(out));
}

namespace {

/// One check of a test document against the sandbox's end state.
Value CheckOne(testing::PlayTest& pt, ScriptComponent* sc, const Value& run, const Value& want) {
    Value r = Value::Obj();
    auto near = [&](double got, double wanted) {
        const double within = want.Get("within") && want.Get("within")->IsNumber() ? want.Get("within")->number : 1e-4;
        return std::fabs(got - wanted) <= within;
    };
    auto same = [&](const Value& got, const Value& wanted) {
        if (got.IsNumber() && wanted.IsNumber()) return near(got.number, wanted.number);
        if (got.IsObject() && wanted.IsObject() && got.Get("x") && wanted.Get("x")) {
            for (const char* k : {"x", "y", "z"})
                if (!got.Get(k) || !wanted.Get(k) || !near(got.Get(k)->number, wanted.Get(k)->number)) return false;
            return true;
        }
        return json::Write(got) == json::Write(wanted);
    };
    // Compare `got` with equals / above / below, as the entry asks.
    auto compare = [&](const char* what, const Value& got) {
        r.Set("check", Value::Str(what)).Set("got", got);
        bool ok = true;
        if (const Value* e = want.Get("equals")) { ok = ok && same(got, *e); r.Set("wanted", *e); }
        if (const Value* a = want.Get("above")) { ok = ok && got.IsNumber() && got.number > a->number; r.Set("wanted", Value::Str("above " + json::Write(*a))); }
        if (const Value* b = want.Get("below")) { ok = ok && got.IsNumber() && got.number < b->number; r.Set("wanted", Value::Str("below " + json::Write(*b))); }
        r.Set("ok", Value::Boolean(ok));
    };
    if (const Value* v = want.Get("no_errors")) {
        const double n = run.Get("errors") ? (double)run.Get("errors")->array.size() : 0.0;
        const bool ok = (n == 0) == (!v->IsBool() || v->boolean);
        return r.Set("check", Value::Str("no_errors")).Set("ok", Value::Boolean(ok)).Set("got", Value::Num(n)).Set("wanted", Value::Num(0));
    }
    if (const Value* v = want.Get("global"); v && v->IsString()) {
        const Value* g = run.Get("globals") ? run.Get("globals")->Get(v->string) : nullptr;
        compare(("global " + v->string).c_str(), g ? *g : Value());
        return r;
    }
    for (const char* k : {"output_has", "output_lacks"})
        if (const Value* v = want.Get(k); v && v->IsString()) {
            bool found = false;
            if (const Value* o = run.Get("output")) for (const Value& l : o->array) if (l.Get("text")->string.find(v->string) != std::string::npos) found = true;
            const bool ok = std::string(k) == "output_has" ? found : !found;
            return r.Set("check", Value::Str(std::string(k) + " " + v->string)).Set("ok", Value::Boolean(ok)).Set("got", Value::Boolean(found));
        }
    if (const Value* v = want.Get("store"); v && v->IsString()) {
        compare(("store " + v->string).c_str(), ScriptValueToJson(okayapi::StoreGet(&pt.scene(), v->string, vs::VsValue())));
        return r;
    }
    if (const Value* v = want.Get("call"); v && v->IsString()) {
        std::vector<vs::VsValue> args;
        if (const Value* a = want.Get("args"))
            for (const Value& x : a->array) { vs::VsValue sv; std::string bad; if (JsonToScriptValue(pt.scene(), x, sv, bad)) args.push_back(sv); }
        std::string err;
        Value got;
        if (sc && sc->VM() && !sc->VM()->HasEvent(v->string)) err = "the script has no function " + v->string;
        else if (sc && sc->VM()) {
            scriptdbg::ScriptFileScope scope(sc->DebugFile());
            got = ScriptValueToJson(sc->VM()->CallEventArgs(v->string, args, &err));
        } else err = "the script did not compile";
        compare(("call " + v->string).c_str(), err.empty() ? got : Value::Str("error: " + err));
        if (!err.empty()) r.Set("ok", Value::Boolean(false));
        return r;
    }
    // The script's own object, or a named one: exists, active, position, tag.
    std::string who;
    GameObject* go = nullptr;
    if (const Value* o = want.Get("object"); o && o->IsString()) { who = o->string; go = pt.scene().Find(who); if (!go) go = pt.scene().FindByPath(who); }
    else if (sc) { go = sc->gameObject; who = go ? go->name : std::string(); }
    if (go && go->IsDestroyed()) go = nullptr;
    if (const Value* v = want.Get("exists")) {
        const bool ok = (go != nullptr) == (!v->IsBool() || v->boolean);
        return r.Set("check", Value::Str("exists " + who)).Set("ok", Value::Boolean(ok)).Set("got", Value::Boolean(go != nullptr)).Set("wanted", *v);
    }
    if (const Value* v = want.Get("active")) {
        const bool on = go && go->ActiveInHierarchy();
        return r.Set("check", Value::Str("active " + who)).Set("ok", Value::Boolean(go && on == (!v->IsBool() || v->boolean))).Set("got", Value::Boolean(on)).Set("wanted", *v);
    }
    if (const Value* v = want.Get("position")) {
        r.Set("check", Value::Str("position " + who)).Set("wanted", *v);
        float p[3];
        if (!go || !JsonToVec3(*v, p)) return r.Set("ok", Value::Boolean(false)).Set("got", go ? Value::Str("position must be {x, y, z}") : Value::Str("no such object"));
        const Vec3 at = go->transform->Position();
        r.Set("got", Vec(at));
        return r.Set("ok", Value::Boolean(near(at.x, p[0]) && near(at.y, p[1]) && near(at.z, p[2])));
    }
    if (const Value* v = want.Get("tag"); v && v->IsString()) {
        return r.Set("check", Value::Str("tag " + who)).Set("ok", Value::Boolean(go && go->tag == v->string)).Set("got", Value::Str(go ? std::string(go->tag) : std::string())).Set("wanted", *v);
    }
    return r.Set("check", Value::Str(json::Write(want))).Set("ok", Value::Boolean(false))
        .Set("got", Value::Str("this check is not known (no_errors, global, output_has, output_lacks, store, call, exists, active, position, tag)"));
}

} // namespace

Value RunTestDocument(Scene& host, const Value& doc, const SandboxSpec& spec) {
    const std::string name = doc.Get("name") && doc.Get("name")->IsString() ? doc.Get("name")->string : std::string("test");
    Value checks = Value::Arr();
    bool allOk = true;
    Value runCopy;
    Result r = RunSandbox(host, spec, [&](testing::PlayTest& pt, ScriptComponent* sc, Value& out) {
        if (const Value* ex = doc.Get("expect"))
            for (const Value& want : ex->array) {
                Value one = CheckOne(pt, sc, out, want);
                if (!one.Get("ok") || !one.Get("ok")->boolean) allOk = false;
                checks.Push(std::move(one));
            }
    });
    Value res = Value::Obj().Set("name", Value::Str(name));
    if (!r.ok) return res.Set("ok", Value::Boolean(false)).Set("problem", Value::Str(r.error.message)).Set("checks", std::move(checks));
    const bool compiled = r.data.Get("compiled") && r.data.Get("compiled")->boolean;
    if (!compiled) allOk = false;
    if (checks.array.empty() && compiled) {   // a test with no checks still needs a clean run
        const bool clean = r.data.Get("ok")->boolean;
        checks.Push(Value::Obj().Set("check", Value::Str("no_errors")).Set("ok", Value::Boolean(clean)));
        allOk = clean;
    }
    return res.Set("ok", Value::Boolean(allOk)).Set("checks", std::move(checks)).Set("frames", *r.data.Get("frames"))
        .Set("errors", *r.data.Get("errors")).Set("stopped", *r.data.Get("stopped"));
}

namespace {

// ---- api.* ------------------------------------------------------------------------------------------------------------

Value EntryJson(const ScriptApiEntry& e) {
    Value params = Value::Arr();
    for (const ScriptApiParam& p : e.params) {
        Value j = Value::Obj().Set("name", Value::Str(p.name)).Set("type", Value::Str(OkayApiTypeWord(p.type))).Set("optional", Value::Boolean(p.optional));
        if (p.optional) {   // the default as the signature writes it
            ScriptApiEntry one;
            one.area = "Okay";
            one.apiName = "x";
            one.params = {p};
            const std::string sig = OkayApiSignature(one, ApiCase::Snake);
            const std::size_t eq = sig.find(" = ");
            j.Set("default", Value::Str(eq == std::string::npos ? std::string() : sig.substr(eq + 3, sig.find(')', eq) - eq - 3)));
        }
        params.Push(std::move(j));
    }
    Value sigs = Value::Obj(), names = Value::Obj();
    for (const char* lang : kLanguages) {
        sigs.Set(lang, Value::Str(OkayApiSignature(e, ApiCaseFor(lang))));
        names.Set(lang, Value::Str(OkayApiName(e, ApiCaseFor(lang))));
    }
    Value aliases = Value::Arr();
    for (const std::string& a : e.aliases) aliases.Push(Value::Str(a));
    return Value::Obj().Set("kind", Value::Str("function")).Set("name", Value::Str(OkayApiName(e, ApiCase::Snake))).Set("area", Value::Str(e.area))
        .Set("doc", Value::Str(e.doc)).Set("params", std::move(params)).Set("returns", Value::Str(OkayApiTypeWord(e.ret)))
        .Set("pure", Value::Boolean(e.pure)).Set("engine", Value::Str(e.engineCall)).Set("names", std::move(names))
        .Set("signatures", std::move(sigs)).Set("aliases", std::move(aliases));
}

Result ApiDescribe(Call& c) {
    std::string name = c.Str("name");
    while (!name.empty() && (name.back() == ')' || name.back() == '(' || name.back() == ' ')) name.pop_back();
    if (const ScriptApiEntry* e = FindOkayApi(name)) return Result::Ok(EntryJson(*e));
    if (name.compare(0, 5, "Okay.") != 0) if (const ScriptApiEntry* e = FindOkayApi("Okay." + name)) return Result::Ok(EntryJson(*e));
    // An area: "Okay.Transform" or "Transform".
    const std::string area = name.compare(0, 5, "Okay.") == 0 ? name.substr(5) : name;
    Value fns = Value::Arr();
    const ApiCase cs = c.Has("language") ? ApiCaseFor(c.Str("language")) : ApiCase::Snake;
    for (const ScriptApiEntry* e : OkayApiEntries())
        if (e->area == area && area != "Okay") fns.Push(Value::Obj().Set("name", Value::Str(OkayApiName(*e, cs))).Set("signature", Value::Str(OkayApiSignature(*e, cs))).Set("doc", Value::Str(e->doc)));
    if (!fns.array.empty()) return Result::Ok(Value::Obj().Set("kind", Value::Str("area")).Set("area", Value::Str(area)).Set("count", Value::Num((double)fns.array.size())).Set("functions", std::move(fns)));
    // A hook: on_update, OnUpdate, onUpdate.
    for (const OkayApiHook& h : OkayApiHooks())
        for (const char* lang : kLanguages)
            if (name == OkayApiCased(h.hook, ApiCaseFor(lang))) {
                Value spelled = Value::Obj();
                for (const char* l2 : kLanguages) spelled.Set(l2, Value::Str(OkayApiCased(h.hook, ApiCaseFor(l2)) + "(" + h.args + ")"));
                return Result::Ok(Value::Obj().Set("kind", Value::Str("hook")).Set("name", Value::Str(h.hook)).Set("args", Value::Str(h.args))
                                      .Set("doc", Value::Str(h.doc)).Set("event", Value::Str(h.event)).Set("signatures", std::move(spelled)));
            }
    std::vector<std::string> all;
    for (const ScriptApiEntry* e : OkayApiEntries()) all.push_back(OkayApiName(*e, cs));
    const std::string best = NearestApiName(name.compare(0, 5, "Okay.") == 0 ? name : "Okay." + name, all);
    return Result::Fail(code::NotFound, "'" + name + "' is not part of the OkayEngine API" + (best.empty() ? std::string(" (api.functions lists it)") : "; did you mean '" + best + "'?"));
}

// ---- script.project / script.impact: one scan of the project's scripts, graphs and scenes ------------------------------

struct Ref {
    std::string file;
    int line = 0, column = 0;
    std::string kind;   ///< defines, calls, api, event, listens, store, object, tag, component, scene, prefab, node, uses_file
    std::string name;
};

struct ScriptInfo {
    std::string file, language;
    int lines = 0;
    std::set<std::string> functions, hooks;
    std::map<std::string, int> api;
    int errors = 0;
};

/// The function names an OkayScript, Lua or JavaScript script defines (function f / function X:f / f(...) { at a line start).
std::set<std::string> DefinedFunctions(const std::string& src) {
    std::set<std::string> out;
    std::size_t at = 0;
    while ((at = src.find("function", at)) != std::string::npos) {
        std::size_t p = at + 8;
        at = p;
        if (p >= src.size() || !(src[p] == ' ' || src[p] == '\t')) continue;
        while (p < src.size() && (src[p] == ' ' || src[p] == '\t')) ++p;
        const std::size_t s = p;
        while (p < src.size() && (std::isalnum((unsigned char)src[p]) || src[p] == '_' || src[p] == '.' || src[p] == ':')) ++p;
        std::string name = src.substr(s, p - s);
        const std::size_t cut = name.find_last_of(".:");
        if (cut != std::string::npos) name = name.substr(cut + 1);
        if (!name.empty()) out.insert(name);
    }
    return out;
}

void LineCol(const std::string& src, std::size_t at, int& line, int& col) {
    line = 1;
    std::size_t start = 0;
    for (std::size_t i = 0; i < at && i < src.size(); ++i) if (src[i] == '\n') { ++line; start = i + 1; }
    col = (int)(at - start) + 1;
}

struct ProjectScan {
    std::string root;
    std::vector<ScriptInfo> scripts;
    std::vector<Value> graphs;
    std::vector<Ref> refs;
    std::vector<std::string> scenes;
};

void ScanScript(ProjectScan& scan, const std::string& path, const std::string& src) {
    ScriptInfo info;
    info.file = RelTo(path, scan.root);
    info.language = ScriptLanguageForExtension(fs::u8path(path).extension().u8string());
    for (char ch : src) if (ch == '\n') ++info.lines;
    ++info.lines;
    const ApiCase cs = ApiCaseFor(info.language);
    for (const std::string& f : DefinedFunctions(src)) {
        (IsOkayApiHook(f, cs) ? info.hooks : info.functions).insert(f);
        std::size_t at = src.find(f);
        int l = 0, col = 0;
        LineCol(src, at, l, col);
        scan.refs.push_back({info.file, l, col, "defines", f});
    }
    std::vector<OkayApiCallUse> uses;
    std::vector<std::string> builtins;
    if (auto vm = CreateScriptVM(info.language)) builtins = vm->BuiltinNames();
    for (const ScriptDiagnostic& d : CheckOkayApiCalls(src, info.language, builtins, &uses)) if (d.severity == 0) ++info.errors;
    for (const OkayApiCallUse& u : uses) {
        if (!u.entry) continue;
        const std::string snake = OkayApiName(*u.entry, ApiCase::Snake);
        ++info.api[snake];
        scan.refs.push_back({info.file, u.line, u.column, "api", snake});
        const std::string& area = u.entry->area;
        const std::string& fn = u.entry->apiName;
        auto text = [&](std::size_t i, const char* kind) { if (!u.Text(i).empty()) scan.refs.push_back({info.file, u.line, u.column, kind, u.Text(i)}); };
        if (area == "Events") {
            text(0, fn == "listen" || fn == "ignore" ? "listens" : "event");
            if (fn == "listen" || fn == "ignore") text(1, "calls");
            else if (fn == "send") { text(0, "calls"); text(2, "object"); }
            else if (fn == "send_all") text(0, "calls");
        } else if (area == "Store") text(0, "store");
        else if (area == "Scripts") { text(0, fn == "call" || fn == "has" ? "calls" : "variable"); text(fn == "set" ? 2 : 1, "object"); }
        else if (area == "Timer") text(1, "calls");
        else if (area == "Objects") {
            if (fn == "find" || fn == "find_any") text(0, "object");
            else if (fn == "find_tagged" || fn == "all_tagged" || fn == "nearest_tagged" || fn == "has_tag" || fn == "set_tag") text(0, "tag");
            else if (fn == "component" || fn == "has_component" || fn == "add_component") text(0, "component");
            else if (fn == "from_prefab") text(0, "prefab");
        } else if (area == "Scenes" && (fn == "load" || fn == "load_over_time" || fn == "add")) text(0, "scene");
        else if (area == "Story") text(0, "story");
    }
    scan.scripts.push_back(std::move(info));
}

void ScanGraph(ProjectScan& scan, const std::string& path, const std::string& text) {
    vs::VsEditGraph g;
    g.fromText(text);
    const std::string rel = RelTo(path, scan.root);
    std::map<std::string, int> types;
    Value vars = Value::Arr();
    for (const vs::VsEditNode& n : g.nodes) {
        ++types[n.type];
        scan.refs.push_back({rel, n.id, 0, "node", n.type});
        if (!n.arg.empty()) scan.refs.push_back({rel, n.id, 0, "text", n.arg});
        for (const auto& kv : n.pinDefault) if (!kv.second.empty()) scan.refs.push_back({rel, n.id, kv.first, "text", kv.second});
    }
    for (const auto& v : g.vars) { vars.Push(Value::Str(v.name)); scan.refs.push_back({rel, 0, 0, "defines", v.name}); }
    Value tj = Value::Obj();
    for (const auto& kv : types) tj.Set(kv.first, Value::Num(kv.second));
    const std::vector<vs::VsIssue> issues = vs::ValidateGraphText(text, scan.root);
    int errors = 0;
    for (const vs::VsIssue& i : issues) if (i.severity == 0) ++errors;
    scan.graphs.push_back(Value::Obj().Set("file", Value::Str(rel)).Set("nodes", Value::Num((double)g.nodes.size()))
                              .Set("wires", Value::Num((double)(g.execLinks.size() + g.dataLinks.size()))).Set("types", std::move(tj))
                              .Set("variables", std::move(vars)).Set("errors", Value::Num(errors)));
}

bool Scan(Call& c, ProjectScan& scan, Result& fail) {
    scan.root = c.host().projectDir();
    std::string folder = c.Str("folder");
    if (folder.empty()) {
        if (scan.root.empty()) { fail = Result::Fail(code::Unavailable, "No project is open; give a folder."); return false; }
        folder = scan.root + "/Assets";
        std::error_code ec;
        if (!fs::is_directory(fs::u8path(folder), ec)) folder = scan.root;
    } else {
        folder = ProjectPath(scan.root, folder, false);
        if (scan.root.empty()) scan.root = folder;
    }
    std::error_code ec;
    if (!fs::is_directory(fs::u8path(folder), ec)) { fail = Result::Fail(code::NotFound, "There is no folder " + folder + "."); return false; }
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(fs::u8path(folder), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec) && it->path().filename().u8string().compare(0, 1, ".") == 0) { it.disable_recursion_pending(); continue; }
        if (it->is_regular_file(ec)) files.push_back(it->path());
        if (files.size() > 20000) break;
    }
    std::sort(files.begin(), files.end());
    std::vector<std::pair<std::string, std::string>> sceneTexts;
    for (const fs::path& p : files) {
        const std::string ext = str::LowerAscii(p.extension().u8string());
        std::string text;
        if (!(IsScriptFile(p) || ext == ".okayvs" || ext == ".okayscene" || ext == ".okayprefab")) continue;
        if (!ReadAssetText(p.u8string(), text) || text.size() > (8u << 20)) continue;
        if (IsScriptFile(p)) ScanScript(scan, p.u8string(), text);
        else if (ext == ".okayvs") ScanGraph(scan, p.u8string(), text);
        else { scan.scenes.push_back(RelTo(p.u8string(), scan.root)); sceneTexts.emplace_back(RelTo(p.u8string(), scan.root), std::move(text)); }
    }
    // Which scenes and prefabs name each script or graph file (by its project path or file name).
    std::vector<std::string> named;
    for (const ScriptInfo& s : scan.scripts) named.push_back(s.file);
    for (const Value& g : scan.graphs) named.push_back(g.Get("file")->string);
    for (const auto& st : sceneTexts)
        for (const std::string& f : named) {
            const std::string base = fs::u8path(f).filename().u8string();
            std::size_t at = st.second.find(f);
            if (at == std::string::npos) at = st.second.find(base);
            if (at == std::string::npos) continue;
            int l = 0, col = 0;
            LineCol(st.second, at, l, col);
            scan.refs.push_back({st.first, l, col, "uses_file", f});
        }
    return true;
}

/// The objects of the open scene that run a file (Script and Visual Script parts).
Value ObjectsRunning(Scene& scene, const std::string& file, const std::string& root) {
    Value out = Value::Arr();
    const std::string base = fs::u8path(file).filename().u8string();
    for (const auto& up : scene.Objects()) {
        if (!up || up->IsDestroyed()) continue;
        auto matches = [&](const std::string& p) {
            if (p.empty()) return false;
            return RelTo(p, root) == file || p == file || fs::u8path(p).filename().u8string() == base;
        };
        bool runs = false;
        for (ScriptComponent* sc : up->GetComponents<ScriptComponent>()) if (sc && matches(sc->Path())) runs = true;
        for (VisualScriptComponent* vc : up->GetComponents<VisualScriptComponent>()) if (vc && matches(vc->Path())) runs = true;
        if (runs) out.Push(Value::Obj().Set("id", Value::Str(up->Guid())).Set("name", Value::Str(up->name)));
    }
    return out;
}

Result ScriptProject(Call& c) {
    ProjectScan scan;
    Result fail;
    if (!Scan(c, scan, fail)) return fail;
    Value scripts = Value::Arr();
    for (const ScriptInfo& s : scan.scripts) {
        Value fns = Value::Arr(), hooks = Value::Arr(), api = Value::Arr();
        for (const std::string& f : s.functions) fns.Push(Value::Str(f));
        for (const std::string& h : s.hooks) hooks.Push(Value::Str(h));
        for (const auto& kv : s.api) api.Push(Value::Obj().Set("name", Value::Str(kv.first)).Set("count", Value::Num(kv.second)));
        Value names = Value::Obj();
        for (const Ref& r : scan.refs) {
            if (r.file != s.file || r.kind == "api" || r.kind == "defines" || r.kind == "uses_file") continue;
            Value* list = const_cast<Value*>(names.Get(r.kind));
            if (!list) { names.Set(r.kind, Value::Arr()); list = const_cast<Value*>(names.Get(r.kind)); }
            bool dup = false;
            for (const Value& x : list->array) if (x.string == r.name) dup = true;
            if (!dup) list->Push(Value::Str(r.name));
        }
        Value usedBy = Value::Arr();
        for (const Ref& r : scan.refs) if (r.kind == "uses_file" && r.name == s.file) usedBy.Push(Value::Str(r.file));
        scripts.Push(Value::Obj().Set("file", Value::Str(s.file)).Set("language", Value::Str(s.language)).Set("lines", Value::Num(s.lines))
                         .Set("functions", std::move(fns)).Set("hooks", std::move(hooks)).Set("api", std::move(api)).Set("names", std::move(names))
                         .Set("errors", Value::Num(s.errors)).Set("scenes", std::move(usedBy)).Set("objects", ObjectsRunning(c.scene(), s.file, scan.root)));
    }
    Value graphs = Value::Arr();
    for (Value g : scan.graphs) {
        const std::string f = g.Get("file")->string;
        Value usedBy = Value::Arr();
        for (const Ref& r : scan.refs) if (r.kind == "uses_file" && r.name == f) usedBy.Push(Value::Str(r.file));
        g.Set("scenes", std::move(usedBy)).Set("objects", ObjectsRunning(c.scene(), f, scan.root));
        graphs.Push(std::move(g));
    }
    Value scenes = Value::Arr();
    for (const std::string& s : scan.scenes) scenes.Push(Value::Str(s));
    return Result::Ok(Value::Obj().Set("root", Value::Str(scan.root)).Set("scripts", std::move(scripts)).Set("graphs", std::move(graphs))
                          .Set("scenes", std::move(scenes)).Set("counts", Value::Obj().Set("scripts", Value::Num((double)scan.scripts.size()))
                                                                            .Set("graphs", Value::Num((double)scan.graphs.size())).Set("scenes", Value::Num((double)scan.scenes.size()))));
}

Result ScriptImpact(Call& c) {
    ProjectScan scan;
    Result fail;
    if (!Scan(c, scan, fail)) return fail;
    const std::string name = c.Str("name");
    // An API name in any spelling counts as its snake_case form.
    std::string apiName;
    if (const ScriptApiEntry* e = FindOkayApi(name)) apiName = OkayApiName(*e, ApiCase::Snake);
    const std::string base = fs::u8path(name).filename().u8string();
    Value defined = Value::Arr(), uses = Value::Arr();
    std::set<std::string> files, kinds;
    for (const Ref& r : scan.refs) {
        const bool hit = r.name == name || (!apiName.empty() && r.kind == "api" && r.name == apiName) ||
                         (r.kind == "uses_file" && (fs::u8path(r.name).filename().u8string() == base || r.name == name));
        if (!hit) continue;
        Value j = Value::Obj().Set("file", Value::Str(r.file)).Set("line", Value::Num(r.line)).Set("column", Value::Num(r.column)).Set("kind", Value::Str(r.kind));
        if (r.kind == "defines") defined.Push(std::move(j));
        else { uses.Push(std::move(j)); files.insert(r.file); kinds.insert(r.kind); }
    }
    Value objects = ObjectsRunning(c.scene(), name, scan.root);
    for (const auto& up : c.scene().Objects())   // objects of the open scene with that name or tag
        if (up && !up->IsDestroyed() && (up->name == name || (!name.empty() && up->tag == name)))
            objects.Push(Value::Obj().Set("id", Value::Str(up->Guid())).Set("name", Value::Str(up->name)).Set("how", Value::Str(up->name == name ? "name" : "tag")));
    Value fl = Value::Arr(), kl = Value::Arr();
    for (const std::string& f : files) fl.Push(Value::Str(f));
    for (const std::string& k : kinds) kl.Push(Value::Str(k));
    std::string summary = uses.array.empty() && defined.array.empty() && objects.array.empty()
                              ? "Nothing in the project uses '" + name + "'."
                              : "'" + name + "' is used " + std::to_string(uses.array.size()) + " time(s) in " + std::to_string(files.size()) +
                                    " file(s); a change to it can break each of them.";
    return Result::Ok(Value::Obj().Set("name", Value::Str(name)).Set("api", Value::Str(apiName)).Set("defined", std::move(defined))
                          .Set("uses", std::move(uses)).Set("files", std::move(fl)).Set("kinds", std::move(kl)).Set("objects", std::move(objects))
                          .Set("summary", Value::Str(summary)));
}

// ---- script.sandbox / script.test / script.make_test ------------------------------------------------------------------

/// The spec from a command's parameters: the script, the scene (empty or a copy of the open one) and the rest.
bool SpecFromCall(Call& c, SandboxSpec& s, Result& fail) {
    if (!ScriptArg(c, s.source, s.language, s.file, fail)) return false;
    std::string why;
    if (!SpecFromJson(c.params(), s, why)) { fail = Result::Fail(code::InvalidParams, why); return false; }
    if (c.Str("scene", "empty") == "copy") s.sceneText = SceneSerializer::Serialize(c.scene());
    return true;
}

/// Refuse to run a script the static check finds errors in (an invented API name never runs), unless `check` is false.
bool CheckedFirst(Call& c, const SandboxSpec& s, Result& fail) {
    if (!c.Bool("check", true)) return true;
    Value checked = CheckScriptText(s.source, s.language);
    if (checked.Get("ok")->boolean) return true;
    const std::string why = "The check found " + std::to_string((int)checked.Get("errors")->number) +
                            " error(s), so nothing ran (check: false runs it anyway).";
    fail = Result::Fail(code::Failed, why, std::move(checked));
    return false;
}

Result ScriptSandbox(Call& c) {
    SandboxSpec s;
    Result fail;
    if (!SpecFromCall(c, s, fail) || !CheckedFirst(c, s, fail)) return fail;
    return RunSandbox(c.scene(), s);
}

/// A test document's script: its "module", its "source" (with "language") or its "script" file (in the project).
bool TestScript(Call& c, const Value& doc, const std::string& docDir, SandboxSpec& s, std::string& why) {
    if (const Value* m = doc.Get("module"); m && m->IsString()) {
        const ScriptModule* mod = FindScriptModule(m->string);
        if (!mod) { why = "there is no module '" + m->string + "' (script.modules lists them)"; return false; }
        s.source = mod->source;
        s.language = "okayscript";
        return true;
    }
    if (const Value* src = doc.Get("source"); src && src->IsString()) {
        s.source = src->string;
        s.language = doc.Get("language") && doc.Get("language")->IsString() ? doc.Get("language")->string : std::string("okayscript");
        return true;
    }
    const Value* f = doc.Get("script");
    if (!f || !f->IsString()) { why = "a test names its script (\"script\": a file), its \"source\" or a \"module\""; return false; }
    std::string path = ProjectPath(c.host().projectDir(), f->string, false);
    std::error_code ec;
    if (!fs::exists(fs::u8path(path), ec) && !docDir.empty()) path = (fs::u8path(docDir) / fs::u8path(f->string)).u8string();
    if (!ReadAssetText(path, s.source)) { why = "the script " + f->string + " cannot be read"; return false; }
    s.file = path;
    s.language = doc.Get("language") && doc.Get("language")->IsString() ? doc.Get("language")->string
                                                                        : std::string(ScriptLanguageForExtension(fs::u8path(path).extension().u8string()));
    return true;
}

Value RunOneTest(Call& c, const Value& doc, const std::string& file, const std::string& docDir) {
    SandboxSpec s;
    std::string why;
    Value res;
    if (!doc.IsObject()) why = "a test is a JSON object";
    else if (TestScript(c, doc, docDir, s, why) && SpecFromJson(doc, s, why)) {
        if (doc.Get("scene") && doc.Get("scene")->IsString() && doc.Get("scene")->string == "copy") s.sceneText = SceneSerializer::Serialize(c.scene());
        res = RunTestDocument(c.scene(), doc, s);
    }
    if (!why.empty()) res = Value::Obj().Set("name", Value::Str(doc.Get("name") && doc.Get("name")->IsString() ? doc.Get("name")->string : file))
                                 .Set("ok", Value::Boolean(false)).Set("problem", Value::Str(why));
    if (!file.empty()) res.Set("file", Value::Str(file));
    return res;
}

Result ScriptTest(Call& c) {
    Value results = Value::Arr();
    const std::string root = c.host().projectDir();
    auto runFile = [&](const std::string& path) {
        std::string text, why;
        Value doc;
        if (!ReadAssetText(path, text)) results.Push(Value::Obj().Set("file", Value::Str(RelTo(path, root))).Set("ok", Value::Boolean(false)).Set("problem", Value::Str("the file cannot be read")));
        else if (!json::Parse(text, doc, &why)) results.Push(Value::Obj().Set("file", Value::Str(RelTo(path, root))).Set("ok", Value::Boolean(false)).Set("problem", Value::Str("not JSON: " + why)));
        else results.Push(RunOneTest(c, doc, RelTo(path, root), fs::u8path(path).parent_path().u8string()));
    };
    if (const Value* t = c.Get("test")) results.Push(RunOneTest(c, *t, "", root));
    if (const Value* m = c.Get("module")) {
        if (m->IsString() && m->string == "all") { for (const ScriptModule& mod : ScriptModules()) { Value doc; json::Parse(mod.test, doc); doc.Set("module", Value::Str(mod.id)); results.Push(RunOneTest(c, doc, std::string("module ") + mod.id, "")); } }
        else if (const ScriptModule* mod = m->IsString() ? FindScriptModule(m->string) : nullptr) { Value doc; json::Parse(mod->test, doc); doc.Set("module", Value::Str(mod->id)); results.Push(RunOneTest(c, doc, std::string("module ") + mod->id, "")); }
        else return Result::Fail(code::NotFound, "There is no module '" + (m->IsString() ? m->string : std::string()) + "' (script.modules lists them).");
    }
    if (const Value* f = c.Get("files")) for (const Value& x : f->array) if (x.IsString()) runFile(ProjectPath(root, x.string, false));
    if (!c.Has("test") && !c.Has("module") && !c.Has("files")) {
        if (root.empty()) return Result::Fail(code::InvalidParams, "No project is open: give files, a test or a module.");
        std::error_code ec;
        std::vector<std::string> found;
        for (fs::recursive_directory_iterator it(fs::u8path(root), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec) && str::LowerAscii(it->path().extension().u8string()) == ".okaytest") found.push_back(it->path().u8string());
        std::sort(found.begin(), found.end());
        for (const std::string& p : found) runFile(p);
    }
    int passed = 0, failed = 0;
    for (const Value& r : results.array) (r.Get("ok") && r.Get("ok")->boolean ? passed : failed)++;
    return Result::Ok(Value::Obj().Set("passed", Value::Num(passed)).Set("failed", Value::Num(failed)).Set("ok", Value::Boolean(failed == 0 && passed > 0))
                          .Set("tests", std::move(results)));
}

Result ScriptMakeTest(Call& c) {
    SandboxSpec s;
    Result fail;
    if (!SpecFromCall(c, s, fail) || !CheckedFirst(c, s, fail)) return fail;
    Result run = RunSandbox(c.scene(), s);
    if (!run.ok) return run;
    if (!run.data.Get("compiled")->boolean || !run.data.Get("errors")->array.empty())
        return Result::Fail(code::Failed, "The script has errors in the sandbox; a test is made from a clean run.", run.data);
    // What it does now: no errors, its variables (numbers, true/false, text, vectors) and its object's place.
    Value expect = Value::Arr();
    expect.Push(Value::Obj().Set("no_errors", Value::Boolean(true)));
    for (const auto& kv : run.data.Get("globals")->object) {
        const Value& v = kv.second;
        if (!(v.IsNumber() || v.IsBool() || v.IsString() || (v.IsObject() && v.Get("x") && v.Get("y") && v.Get("z") && !v.Get("w")))) continue;
        if (v.IsNumber() && !std::isfinite(v.number)) continue;
        Value e = Value::Obj().Set("global", Value::Str(kv.first)).Set("equals", v);
        if (v.IsNumber() || v.IsObject()) e.Set("within", Value::Num(1e-3));
        expect.Push(std::move(e));
    }
    if (const Value* o = run.data.Get("object"); o && o->Get("position")) expect.Push(Value::Obj().Set("position", *o->Get("position")).Set("within", Value::Num(1e-3)));
    const std::string root = c.host().projectDir();
    const std::string stem = s.file.empty() ? std::string("Script") : fs::u8path(s.file).stem().u8string();
    Value doc = Value::Obj().Set("okaytest", Value::Num(1)).Set("name", Value::Str(c.Str("name", stem + " does what it did when the test was made")));
    if (!s.file.empty()) doc.Set("script", Value::Str(root.empty() ? s.file : RelTo(s.file, root)));
    else doc.Set("source", Value::Str(s.source)).Set("language", Value::Str(s.language));
    for (const char* k : {"frames", "dt", "object", "objects", "settings", "input", "calls"}) if (const Value* v = c.Get(k)) doc.Set(k, *v);
    if (!c.Has("frames")) doc.Set("frames", Value::Num(s.frames));
    doc.Set("expect", std::move(expect));
    Value out = Value::Obj().Set("test", doc);
    std::string path = c.Str("out");
    if (path.empty() && !root.empty()) path = root + "/Assets/Tests/" + stem + ".okaytest";
    if (!path.empty()) {
        path = ProjectPath(root, path, true);
        std::error_code ec;
        fs::create_directories(fs::u8path(path).parent_path(), ec);
        std::string why;
        if (!WriteAssetText(c, path, json::Write(doc) + "\n", &why)) return Result::Fail(code::Failed, why);
        out.Set("file", Value::Str(RelTo(path, root)));
    }
    // The new test passes now, or it is no use.
    Value check = RunTestDocument(c.scene(), doc, s);
    out.Set("passes", *check.Get("ok")).Set("checks", Value::Num((double)doc.Get("expect")->array.size()));
    return Result::Ok(std::move(out));
}

// ---- script.modules / script.add_module -------------------------------------------------------------------------------

Value ModuleJson(const ScriptModule& m, bool withSource) {
    Value settings = Value::Arr(), parts = Value::Arr(), fns = Value::Arr(), events = Value::Arr();
    for (const ModuleSetting& s : m.settings) settings.Push(Value::Obj().Set("name", Value::Str(s.name)).Set("default", Value::Str(s.def)).Set("about", Value::Str(s.about)));
    for (const char* p : m.parts) parts.Push(Value::Str(p));
    for (const char* f : m.functions) fns.Push(Value::Str(f));
    for (const char* e : m.events) events.Push(Value::Str(e));
    Value j = Value::Obj().Set("id", Value::Str(m.id)).Set("kind", Value::Str("script")).Set("title", Value::Str(m.title)).Set("about", Value::Str(m.about))
                  .Set("language", Value::Str("okayscript")).Set("settings", std::move(settings)).Set("parts", std::move(parts))
                  .Set("functions", std::move(fns)).Set("events", std::move(events)).Set("tested", Value::Boolean(true))
                  .Set("how", Value::Str("script.add_module"));
    if (withSource) j.Set("source", Value::Str(m.source)).Set("test", Value::Str(m.test));
    return j;
}

Result ScriptModulesCmd(Call& c) {
    Value list = Value::Arr();
    const std::string want = c.Str("id");
    for (const ScriptModule& m : ScriptModules())
        if (want.empty() || want == m.id) list.Push(ModuleJson(m, !want.empty() || c.Bool("source", false)));
    // OkayBuilder's rules make the same kind of building block as a visual script (vs.build); one list for both.
    for (const vs::builder::Rule* r : vs::builder::PageRules()) {
        if (!want.empty() && want != r->id) continue;
        list.Push(Value::Obj().Set("id", Value::Str(r->id)).Set("kind", Value::Str("graph")).Set("title", Value::Str(r->title))
                      .Set("about", Value::Str(r->says)).Set("how", Value::Str("vs.build (OkayBuilder): `okaybuilder 1 setup` / `use <label> " + r->id + "`")));
    }
    if (!want.empty() && list.array.empty()) return Result::Fail(code::NotFound, "There is no module '" + want + "' (script.modules lists them).");
    return Result::Ok(Value::Obj().Set("count", Value::Num((double)list.array.size())).Set("modules", std::move(list))
                          .Set("more", Value::Str("vs.recipes lists the Visual Script editor's one-click recipes.")));
}

Result ScriptAddModule(Call& c) {
    const ScriptModule* m = FindScriptModule(c.Str("module"));
    if (!m) return Result::Fail(code::NotFound, "There is no script module '" + c.Str("module") + "' (script.modules lists them; a graph rule is added with vs.build).");
    GameObject* go = nullptr;
    if (c.Has("object")) {
        Error err;
        go = FindObject(c.scene(), c.Str("object"), err);
        if (!go) return Fail(err);
    }
    // Settings must be the module's own.
    Value settings = c.Get("settings") ? *c.Get("settings") : Value::Obj();
    for (const auto& kv : settings.object) {
        bool known = false;
        for (const ModuleSetting& s : m->settings) if (kv.first == s.name) known = true;
        if (!known) return Result::Fail(code::InvalidParams, "The module " + std::string(m->id) + " has no setting '" + kv.first + "'.");
    }
    const std::string root = c.host().projectDir();
    std::string path = c.Str("file");
    if (path.empty()) {
        std::string name = m->title;
        name.erase(std::remove_if(name.begin(), name.end(), [](char ch) { return !std::isalnum((unsigned char)ch); }), name.end());
        path = (root.empty() ? std::string() : root + "/") + "Assets/Scripts/" + name + ".okay";
    }
    path = ProjectPath(root, path, true);
    std::error_code ec;
    std::string existing;
    const bool exists = fs::exists(fs::u8path(path), ec);
    if (exists && (!ReadAssetText(path, existing) || existing != m->source))
        return Result::Fail(code::Refused, "The file " + RelTo(path, root) + " already exists with other text; give another file.");
    if (!exists) {
        fs::create_directories(fs::u8path(path).parent_path(), ec);
        std::string why;
        if (!WriteAssetText(c, path, m->source, &why)) return Result::Fail(code::Failed, why);
    }
    Value out = Value::Obj().Set("module", Value::Str(m->id)).Set("file", Value::Str(RelTo(path, root))).Set("written", Value::Boolean(!exists));
    if (go) {
        Value added = Value::Arr();
        for (const char* part : m->parts) {
            auto info = PropertyRegistry::FindByName(part);
            bool has = false;
            if (info) for (const auto& comp : go->Components()) if (comp && std::type_index(typeid(*comp)) == info->type) has = true;
            if (has) continue;
            Component* made = info && info->add ? info->add(*go) : nullptr;
            if (!made) if (const scriptbind::ClassBinding* cls = scriptbind::FindClass(part); cls && cls->add) made = cls->add(*go);
            if (made) added.Push(Value::Str(part));
        }
        ScriptComponent* sc = go->AddComponent<ScriptComponent>("okayscript");
        sc->SetPath(path);
        for (const auto& kv : settings.object) sc->fields[kv.first] = SettingText(kv.second);
        std::string err;
        if (!sc->LoadSource(m->source, &err)) return Result::Fail(code::Failed, "The module did not load on the object: " + err);
        out.Set("object", ObjectSummary(*go)).Set("added", std::move(added));
    }
    out.Set("check", CheckScriptText(m->source, "okayscript"));
    return Result::Ok(std::move(out));
}

const Param kSource = Arg("source", ParamType::String, "The script's text.");
const Param kFile = Arg("file", ParamType::String, "A script file instead (absolute, or inside the project or its Assets).");
const Param kLanguage = ArgChoice("language", {"okayscript", "lua", "javascript", "csharp"}, "The language (default: from the file's extension, else okayscript).", nullptr);

std::vector<Param> SandboxParams() {
    return {kSource, kFile, kLanguage,
            ArgDefault("frames", ParamType::Integer, "Frames to run (0 to 36000).", Value::Num(60)),
            ArgDefault("dt", ParamType::Number, "Seconds per frame.", Value::Num(1.0 / 60.0)),
            ArgDefault("seconds", ParamType::Number, "Wall-clock limit in seconds, checked between frames (at most 120).", Value::Num(10)),
            ArgDefault("budget", ParamType::Integer, "Steps one frame's script calls may take before they are stopped (OkayScript: loop turns and calls; Lua and JavaScript: instructions per call).", Value::Num(5000000)),
            ArgChoice("scene", {"empty", "copy"}, "Run in an empty scene or in a copy of the open scene (the open scene is never changed).", "empty"),
            Arg("object", ParamType::Object, "The script's object: {name, position, rotation, tag, active, parts: [component types]}."),
            Arg("objects", ParamType::Array, "More objects to make first: [{name, position, rotation, tag, active, parts}]."),
            Arg("settings", ParamType::Object, "The script's settings (its variables) {name: value}."),
            Arg("input", ParamType::Array, "Keys: [{frame, key (\"space\", \"w\", \"right\" ...), action: down | up | tap}]."),
            Arg("calls", ParamType::Array, "Calls of the script's functions before a frame: [{frame, function, args: []}] (objects as {\"object\": name})."),
            ArgDefault("check", ParamType::Boolean, "Check the script first and refuse to run it when the check finds an error (an API name that does not exist, a wrong argument count).", Value::Boolean(true))};
}

} // namespace

} // namespace scripttools

namespace detail {

void AddScriptToolCommands(Registry& r) {
    using namespace scripttools;
    r.Add(MakeCommand("api.describe", "Describe one OkayEngine API function with its whole signature in every script language (OkayScript, Lua, JavaScript, C#): its parameters with their kinds and defaults, its result, what it does and the engine code it runs. Also an area (\"Okay.Transform\": its functions and signatures) or a hook (\"on_update\").",
              {Arg("name", ParamType::String, "Okay.Transform.move_by, Okay.Transform.MoveBy, moveBy's full name, an area such as Okay.Physics, or a hook such as on_hit_begin.", true),
               ArgChoice("language", {"okayscript", "lua", "javascript", "csharp"}, "For an area: spell the names in this language.", nullptr)},
              "{kind: function|area|hook, name, area, doc, params: [{name, type, optional, default}], returns, pure, engine, names: {language: name}, signatures: {language: signature}}",
              0, [](Call& c) { return ApiDescribe(c); }, {code::NotFound}));
    r.Add(MakeCommand("api.check", "Check a script before it runs, in any script language: the language's own parser (every error with line and column) and every call into the OkayEngine API: a name that does not exist (with the nearest real one), too few or too many arguments, a component type given as text that no component has, and in OkayScript a function that is defined nowhere. Nothing runs and nothing changes.",
              {kSource, kFile, kLanguage},
              "{ok, language, errors, warnings, problems: [{line, column, severity, message, source: compiler|api}], calls: [{name, line, column, args, known}]}",
              0, [](Call& c) {
                  std::string source, language, file;
                  Result fail;
                  if (!ScriptArg(c, source, language, file, fail)) return fail;
                  Value v = CheckScriptText(source, language);
                  if (!file.empty()) v.Set("file", Value::Str(file));
                  return Result::Ok(std::move(v));
              }, {code::NotFound}));
    r.Add(MakeCommand("script.project", "The project's scripts and visual script graphs in one answer: for each script its language, lines, functions and hooks, the OkayEngine API functions it calls (with counts), the events, stored values, objects, tags, component types, prefabs and scenes it names, how many check errors it has, the scenes that use it and the objects of the open scene that run it; for each graph its blocks by type, wires, variables and errors.",
              {Arg("folder", ParamType::String, "Only this folder (default: the project's Assets).")},
              "{root, scripts: [{file, language, lines, functions, hooks, api: [{name, count}], names: {kind: [names]}, errors, scenes, objects}], graphs: [{file, nodes, wires, types, variables, errors, scenes, objects}], scenes, counts}",
              0, [](Call& c) { return ScriptProject(c); }, {code::NotFound, code::Unavailable}));
    r.Add(MakeCommand("script.impact", "Before changing something, find everything that uses it: an OkayEngine API function (any spelling), a function a script defines, an event, a stored value, an object or tag name, a component type, a script or graph file, a block type. Each use with its file, line and kind, where it is defined, and the open scene's objects that run it or carry that name or tag.",
              {Arg("name", ParamType::String, "The name to look for.", true), Arg("folder", ParamType::String, "Only this folder (default: the project's Assets).")},
              "{name, api, defined: [{file, line, column, kind}], uses: [{file, line, column, kind}], files, kinds, objects, summary}",
              0, [](Call& c) { return ScriptImpact(c); }, {code::NotFound, code::Unavailable}));
    r.Add(MakeCommand("script.sandbox", "Run a game script in a sandbox: on one object in a scene of its own (empty, or a copy of the open scene, which is never changed), N frames headless with keys and calls at given frames, a step budget per frame and a time limit. It is checked first (a call to an API that does not exist never runs). It answers with what it printed, each error with its frame, line, call stack and the variables where it happened, its variables at the end, its object's state and the time per frame; with profile also the statements and time per function and line.",
              [] { std::vector<Param> p = SandboxParams(); p.push_back(Arg("profile", ParamType::Boolean, "Count statements and measure time per function and line (slower).")); return p; }(),
              "{ok, language, compiled, frames, stopped: \"\"|budget|time|quit, output: [{frame, level, text}], errors: [{frame, message, line, stack: [{function, file, line}], locals}], warnings, globals, object: {exists, active, position, rotation}, timing: {ms, msPerFrame, worstFrameMs}, profile?: {statements, functions: [{function, statements, ms, share}], lines}}",
              flag::Slow, [](Call& c) { return ScriptSandbox(c); }, {code::NotFound, code::Failed}));
    r.Add(MakeCommand("script.test", "Run script tests headless and answer with the results as data: test files (.okaytest: a sandbox run and what must be true after it: no_errors, global, output_has / output_lacks, store, call, exists, active, position, tag), one test given inline, or a gameplay module's own test (\"all\" for every module). With none of them, every .okaytest file of the project.",
              {Arg("files", ParamType::Array, "Test files (.okaytest)."), Arg("test", ParamType::Object, "One test document given here."),
               Arg("module", ParamType::String, "A module's own test (script.modules), or \"all\".")},
              "{ok, passed, failed, tests: [{name, file, ok, checks: [{check, ok, wanted, got}], errors, frames, problem?}]}",
              flag::Slow, [](Call& c) { return ScriptTest(c); }, {code::NotFound}));
    Command make = MakeCommand("script.make_test", "Make a test for a script from a sandbox run: no errors, the script's variables and its object's place at the end (what it does now, so a change that alters it is caught). Written as a .okaytest file (default Assets/Tests/<script>.okaytest) and run once to show it passes. The same sandbox parameters as script.sandbox.",
              [] { std::vector<Param> p = SandboxParams(); p.push_back(Arg("out", ParamType::String, "Where the test file goes.")); p.push_back(Arg("name", ParamType::String, "The test's name.")); return p; }(),
              "{test, file, passes, checks}", flag::Undoable | flag::Slow, [](Call& c) { return ScriptMakeTest(c); }, {code::NotFound, code::Failed});
    make.undoName = "Make Script Test";
    r.Add(std::move(make));
    r.Add(MakeCommand("script.modules", "The library of reusable gameplay modules: tested scripts (health, inventory, door, pickup, patrol, checkpoint, score, dialogue trigger) with their settings, the parts their object needs, the functions other scripts call and the events they announce, and OkayBuilder's rules that make the same kind of building block as a visual script (vs.build).",
              {Arg("id", ParamType::String, "One module, with its source and its test."), Arg("source", ParamType::Boolean, "Every script module's source and test too.")},
              "{count, modules: [{id, kind: script|graph, title, about, settings, parts, functions, events, how, source?, test?}]}",
              0, [](Call& c) { return ScriptModulesCmd(c); }, {code::NotFound}));
    Command add = MakeCommand("script.add_module", "Add a gameplay script module to the project (Assets/Scripts/<Module>.okay) and, with an object, put it on that object with its settings and the parts it needs, as one undo step. The answer has the module's check.",
              {Arg("module", ParamType::String, "The module's id (script.modules).", true), Arg("object", ParamType::String, "The object that runs it."),
               Arg("settings", ParamType::Object, "Its settings {name: value}."), Arg("file", ParamType::String, "Where the script goes (default Assets/Scripts/<Module>.okay).")},
              "{module, file, written, object?, added?: [parts], check}", flag::Undoable, [](Call& c) { return ScriptAddModule(c); },
              {code::NotFound, code::Refused, code::Failed});
    add.undoName = "Add Script Module";
    r.Add(std::move(add));
}

} // namespace detail

} // namespace okay::automation
