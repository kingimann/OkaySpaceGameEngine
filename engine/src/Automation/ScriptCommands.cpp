// Automation: the script files of a project as commands, so an agent can write a game script, check it, put it on an
// object and see it run (with play.test, editor/AutomationEditor.cpp):
//
//   script.read     a script file's lines, numbered, a page at a time
//   script.write    create or replace a script file (a new one starts from the language's starter script); the answer is
//                   the change as a diff and the check's problems; objects that run the file take the new text
//   script.edit     change a script file by exact text (find / replace) or by line numbers, all edits or none
//   script.check    the problems of script files or of text: the language's own parser (IScriptVM::ValidateAll), names
//                   that are not part of the OkayEngine API (Okay.<Area>.<name>, with "did you mean"), names of another
//                   engine's API (FindRemovedApiUses), and a hook name one or two letters off a real one
//   script.attach   put a script file on an object (a Script component that runs the file); script.detach takes it off
//
// A write is one undo step: the file's old text rides on the step (Host::RecordFileEdit), and so do the objects that
// run it (their Script components keep the source in the scene too). Every language the engine runs scripts in
// (OkayScript, Lua, JavaScript, C# where the build has it) goes through the same path: CreateScriptVM picks the
// language, and its own parser reports the errors.
//
// The diff is our own: the longest common run of lines (dynamic programming) between the old and new text, printed as
// hunks of "-" and "+" lines with two lines of context. Our own code, on the engine's interfaces.
#include "okay/Automation/Automation.hpp"

#include "okay/Components/ScriptComponent.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/ScriptVM.hpp"
#include "okay/Scripting/StarterScripts.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <sstream>

namespace okay::automation {

using json::Value;

namespace {

namespace fs = std::filesystem;

// ---- Files and languages ----------------------------------------------------------------------------------------------

const char* ExtensionFor(const std::string& language) {
    if (language == "lua") return ".lua";
    if (language == "javascript") return ".js";
    if (language == "csharp") return ".cs";
    return ".okay";
}

std::string LanguageOf(const std::string& path, const std::string& given) {
    if (!given.empty()) return given;
    const char* l = ScriptLanguageForExtension(fs::u8path(path).extension().u8string());
    return (l && *l) ? std::string(l) : std::string("okayscript");
}

/// The file a command names: absolute as given; in a project, a bare name goes into Assets/Scripts and a path is read
/// from the project (or its Assets); with no project, only an absolute path. "" with `why` when it cannot be placed.
std::string ScriptFilePath(Call& c, const std::string& given, const std::string& language, std::string& why) {
    if (given.empty()) { why = "Give the script's file name, such as Spin.okay."; return {}; }
    fs::path p = fs::u8path(given);
    if (!p.has_extension()) p += ExtensionFor(language);
    if (p.is_absolute()) return p.lexically_normal().u8string();
    const std::string root = c.host().projectDir();
    if (root.empty()) { why = "No project is open here, so give the script's full path."; return {}; }
    if (!p.has_parent_path()) {   // a bare name: the project's script folder, unless it already lives elsewhere
        std::error_code ec;
        const std::string found = ProjectPath(root, p.u8string(), false);
        if (fs::exists(fs::u8path(found), ec)) return fs::u8path(found).lexically_normal().u8string();
        return (fs::u8path(root) / "Assets" / "Scripts" / p).lexically_normal().u8string();
    }
    return fs::u8path(ProjectPath(root, p.u8string(), true)).lexically_normal().u8string();
}

/// The file as the person reads it: relative to the project when it is inside it.
std::string Shown(Call& c, const std::string& path) {
    const std::string root = c.host().projectDir();
    if (root.empty()) return path;
    const std::string rel = fs::u8path(path).lexically_relative(fs::u8path(root)).generic_u8string();
    return (rel.empty() || rel.rfind("..", 0) == 0) ? path : rel;
}

bool SamePath(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return false;
    std::error_code ec;
    if (fs::equivalent(fs::u8path(a), fs::u8path(b), ec)) return true;
    return fs::u8path(a).lexically_normal() == fs::u8path(b).lexically_normal();
}

/// The text's lines (a "\r" before a line end dropped; no empty last line for text that ends with a line end).
std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> out = str::SplitExact(text, '\n');
    if (!out.empty() && out.back().empty()) out.pop_back();
    for (std::string& l : out) if (!l.empty() && l.back() == '\r') l.pop_back();
    return out;
}

std::string Clip(const std::string& s, std::size_t n) {
    if (s.size() <= n) return s;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) --n;
    return s.substr(0, n) + "...";
}

// ---- The diff ----------------------------------------------------------------------------------------------------------

struct DiffResult {
    std::string text;
    int added = 0, removed = 0;
};

/// The change from `before` to `after` as hunks ("@@ line N", then " ", "-" and "+" lines), at most `maxChars`.
DiffResult LineDiff(const std::string& before, const std::string& after, std::size_t maxChars = 6000) {
    const std::vector<std::string> a = SplitLines(before), b = SplitLines(after);
    // The common lines at both ends are kept out of the table, so a small edit of a long file stays cheap.
    std::size_t head = 0;
    while (head < a.size() && head < b.size() && a[head] == b[head]) ++head;
    std::size_t tail = 0;
    while (tail < a.size() - head && tail < b.size() - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;
    const std::size_t n = a.size() - head - tail, m = b.size() - head - tail;
    // ops: 0 = same, 1 = removed (a), 2 = added (b), in order.
    std::vector<std::pair<int, std::size_t>> ops;   // (kind, index into a or b)
    for (std::size_t i = 0; i < head; ++i) ops.push_back({0, i});
    if (n * m <= 4000000) {
        std::vector<std::vector<int>> len(n + 1, std::vector<int>(m + 1, 0));
        for (std::size_t i = n; i-- > 0;)
            for (std::size_t j = m; j-- > 0;)
                len[i][j] = a[head + i] == b[head + j] ? len[i + 1][j + 1] + 1 : std::max(len[i + 1][j], len[i][j + 1]);
        std::size_t i = 0, j = 0;
        while (i < n || j < m) {
            if (i < n && j < m && a[head + i] == b[head + j]) { ops.push_back({0, head + i}); ++i; ++j; }
            else if (j < m && (i == n || len[i][j + 1] >= len[i + 1][j])) { ops.push_back({2, head + j}); ++j; }
            else { ops.push_back({1, head + i}); ++i; }
        }
    } else {   // too big for the table: the middle as one block out and one block in
        for (std::size_t i = 0; i < n; ++i) ops.push_back({1, head + i});
        for (std::size_t j = 0; j < m; ++j) ops.push_back({2, head + j});
    }
    for (std::size_t i = 0; i < tail; ++i) ops.push_back({0, a.size() - tail + i});

    DiffResult d;
    constexpr std::size_t kContext = 2;
    std::vector<bool> show(ops.size(), false);
    for (std::size_t k = 0; k < ops.size(); ++k) {
        if (ops[k].first == 0) continue;
        (ops[k].first == 1 ? d.removed : d.added)++;
        const std::size_t lo = k >= kContext ? k - kContext : 0, hi = std::min(ops.size(), k + kContext + 1);
        for (std::size_t q = lo; q < hi; ++q) show[q] = true;
    }
    std::size_t lineA = 0, lineB = 0;   // 0-based line numbers reached in a and b
    bool inHunk = false;
    for (std::size_t k = 0; k < ops.size(); ++k) {
        const int kind = ops[k].first;
        if (show[k]) {
            if (!inHunk) d.text += "@@ line " + std::to_string(lineB + 1) + "\n";
            inHunk = true;
            const std::string& line = kind == 2 ? b[ops[k].second] : a[ops[k].second];
            d.text += (kind == 0 ? "  " : kind == 1 ? "- " : "+ ") + line + "\n";
            if (d.text.size() > maxChars) { d.text = Clip(d.text, maxChars) + "\n(the rest of the change is cut)\n"; break; }
        } else inHunk = false;
        if (kind != 2) ++lineA;
        if (kind != 1) ++lineB;
    }
    (void)lineA;
    return d;
}

// ---- The check ---------------------------------------------------------------------------------------------------------

struct Problem {
    int line = 0, column = 0;
    bool error = true;
    std::string message;
};

/// The text with every comment and string blanked out (newlines kept), so a scan for names finds only code.
std::string CodeOnly(const std::string& src, bool luaComments) {
    std::string out = src;
    std::size_t i = 0;
    auto blank = [&](std::size_t from, std::size_t to) { for (std::size_t k = from; k < to && k < out.size(); ++k) if (out[k] != '\n') out[k] = ' '; };
    while (i < src.size()) {
        const char ch = src[i];
        if (ch == '/' && i + 1 < src.size() && src[i + 1] == '/') {
            std::size_t e = src.find('\n', i); if (e == std::string::npos) e = src.size(); blank(i, e); i = e;
        } else if (ch == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            std::size_t e = src.find("*/", i + 2); e = e == std::string::npos ? src.size() : e + 2; blank(i, e); i = e;
        } else if (luaComments && ch == '-' && i + 1 < src.size() && src[i + 1] == '-') {
            std::size_t e;
            if (src.compare(i + 2, 2, "[[") == 0) { e = src.find("]]", i + 4); e = e == std::string::npos ? src.size() : e + 2; }
            else { e = src.find('\n', i); if (e == std::string::npos) e = src.size(); }
            blank(i, e); i = e;
        } else if (ch == '"' || ch == '\'' || ch == '`') {
            std::size_t e = i + 1;
            while (e < src.size() && src[e] != ch && (ch == '`' || src[e] != '\n')) e += src[e] == '\\' ? 2 : 1;
            e = std::min(src.size(), e + 1);
            blank(i + 1, e - 1); i = e;
        } else ++i;
    }
    return out;
}

void LineColumn(const std::string& s, std::size_t at, int& line, int& column) {
    line = 1; column = 1;
    for (std::size_t k = 0; k < at && k < s.size(); ++k) { if (s[k] == '\n') { ++line; column = 1; } else ++column; }
}

bool IdentChar(char ch) { return std::isalnum((unsigned char)ch) || ch == '_'; }

/// `Okay.<Area>.<name>` uses whose area or name the API does not have.
void CheckApiNames(const std::string& src, const std::string& language, std::vector<Problem>& out) {
    const std::string code = CodeOnly(src, language == "lua");
    const ApiCase cs = ApiCaseFor(language);
    std::size_t at = 0;
    while ((at = code.find("Okay.", at)) != std::string::npos) {
        if (at > 0 && (IdentChar(code[at - 1]) || code[at - 1] == '.')) { at += 5; continue; }
        std::size_t p = at + 5;
        auto word = [&](std::size_t& q) { const std::size_t s = q; while (q < code.size() && IdentChar(code[q])) ++q; return code.substr(s, q - s); };
        const std::string first = word(p);
        std::string second;
        std::size_t secondAt = std::string::npos;
        if (p < code.size() && code[p] == '.') { ++p; secondAt = p; second = word(p); }
        if (first.empty()) { at = p; continue; }
        bool onSecond = false;
        std::string msg = OkayApiUnknownName(first, second, cs, onSecond);
        if (!msg.empty()) {
            Problem pr;
            // No near name: the area's calls, so the right one can be picked without another lookup.
            if (onSecond && msg.find("did you mean") == std::string::npos) msg += " " + OkayApiAreaSummary(first, cs);
            LineColumn(src, onSecond && secondAt != std::string::npos ? secondAt : at + 5, pr.line, pr.column);
            pr.message = msg;
            out.push_back(pr);
        }
        at = p;
    }
}

/// A function named like a hook but one or two letters off (on_clik): the engine would never call it.
void CheckHookNames(const std::string& src, const std::string& language, std::vector<Problem>& out) {
    if (language != "okayscript" && language != "lua") return;
    const std::string code = CodeOnly(src, language == "lua");
    std::vector<std::string> hooks;
    for (const OkayApiHook& h : OkayApiHooks()) hooks.push_back(h.hook);
    std::size_t at = 0;
    while ((at = code.find("function", at)) != std::string::npos) {
        const bool alone = (at == 0 || !IdentChar(code[at - 1])) && (at + 8 >= code.size() || !IdentChar(code[at + 8]));
        std::size_t p = at + 8;
        at = p;
        if (!alone) continue;
        while (p < code.size() && (code[p] == ' ' || code[p] == '\t')) ++p;
        std::size_t s = p;
        while (p < code.size() && (IdentChar(code[p]) || code[p] == '.' || code[p] == ':')) ++p;
        std::string name = code.substr(s, p - s);
        const std::size_t cut = name.find_last_of(".:");
        if (cut != std::string::npos) { s += cut + 1; name = name.substr(cut + 1); }
        if (name.rfind("on_", 0) != 0 || IsOkayApiHook(name, ApiCase::Snake)) continue;
        const std::string near = NearestApiName(name, hooks);
        if (near.empty() || near == name) continue;
        Problem pr;
        LineColumn(src, s, pr.line, pr.column);
        pr.error = false;
        pr.message = "'" + name + "' is not an event the engine calls; did you mean '" + near + "'?";
        out.push_back(pr);
    }
}

std::vector<Problem> CheckSource(const std::string& src, const std::string& language) {
    std::vector<Problem> out;
    std::unique_ptr<IScriptVM> vm = CreateScriptVM(language);
    if (!vm) { out.push_back({0, 0, true, "There is no script language '" + language + "' in this build (okayscript, lua, javascript)."}); return out; }
    {
        // The parser may log what it finds as well: the answer carries it, the log does not need it twice.
        for (const ScriptDiagnostic& d : vm->ValidateAll(src)) out.push_back({d.line, d.column, d.severity == 0, d.message});
    }
    for (const ScriptDiagnostic& d : FindRemovedApiUses(src, language)) out.push_back({d.line, d.column, d.severity == 0, d.message});
    CheckApiNames(src, language, out);
    CheckHookNames(src, language, out);
    std::stable_sort(out.begin(), out.end(), [](const Problem& x, const Problem& y) { return x.line != y.line ? x.line < y.line : x.column < y.column; });
    std::vector<Problem> unique;
    std::set<std::string> seen;
    for (const Problem& p : out)
        if (seen.insert(std::to_string(p.line) + ":" + p.message).second) unique.push_back(p);
    return unique;
}

/// {problems: [{line, column, severity, message, code}], errors, warnings} for one text.
Value ProblemsJson(const std::string& src, const std::vector<Problem>& problems, int& errors, int& warnings) {
    const std::vector<std::string> lines = SplitLines(src);
    Value arr = Value::Arr();
    for (const Problem& p : problems) {
        (p.error ? errors : warnings)++;
        Value j = Value::Obj().Set("line", Value::Num(p.line)).Set("column", Value::Num(p.column))
                      .Set("severity", Value::Str(p.error ? "error" : "warning")).Set("message", Value::Str(p.message));
        if (p.line >= 1 && (std::size_t)p.line <= lines.size()) j.Set("code", Value::Str(Clip(lines[(std::size_t)p.line - 1], 160)));
        arr.Push(std::move(j));
    }
    return arr;
}

/// The check folded into an answer: problems, errors, warnings and a one-line verdict.
void AddCheck(Value& out, const std::string& src, const std::string& language) {
    int errors = 0, warnings = 0;
    Value probs = ProblemsJson(src, CheckSource(src, language), errors, warnings);
    out.Set("problems", std::move(probs)).Set("errors", Value::Num(errors)).Set("warnings", Value::Num(warnings))
        .Set("compiles", Value::Boolean(errors == 0));
}

// ---- Objects that run a file -------------------------------------------------------------------------------------------

std::vector<ScriptComponent*> ScriptsRunning(Scene& scene, const std::string& file) {
    std::vector<ScriptComponent*> out;
    for (const auto& up : scene.Objects()) {
        if (!up || up->IsDestroyed()) continue;
        for (ScriptComponent* sc : up->GetComponents<ScriptComponent>())
            if (sc && SamePath(sc->Path(), file)) out.push_back(sc);
    }
    return out;
}

/// The new text goes to every object that runs the file: a running game swaps it in (keeping its variables), an
/// edited scene takes it as the script's source. Their paths, for the answer.
Value Refresh(Call& c, const std::string& file, const std::string& text, bool compiles) {
    Value used = Value::Arr();
    Scene& scene = c.scene();
    for (ScriptComponent* sc : ScriptsRunning(scene, file)) {
        if (compiles) {   // a broken text never replaces a working one
            if (c.host().isPlaying()) sc->HotSwap(text);
            else sc->LoadSource(text);
        }
        if (!sc->gameObject) continue;
        const Value summary = ObjectSummary(*sc->gameObject);
        used.Push(summary.Get("path") ? *summary.Get("path") : Value::Str(sc->gameObject->name));
    }
    return used;
}

/// Write `text` to `file` (one undo step with the objects that run it) and answer with the change and the check.
Result WriteScript(Call& c, const std::string& file, const std::string& language, const std::string& text) {
    std::string before;
    std::error_code ec;
    const bool existed = fs::exists(fs::u8path(file), ec);
    if (existed && !ReadAssetText(file, before)) return Result::Fail(code::Failed, "The script file " + Shown(c, file) + " cannot be read.");
    std::string why;
    if (!WriteAssetText(c, file, text, &why)) return Result::Fail(code::Failed, why);
    const DiffResult d = LineDiff(before, text);
    Value out = Value::Obj().Set("file", Value::Str(Shown(c, file))).Set("path", Value::Str(file)).Set("language", Value::Str(language))
                    .Set("created", Value::Boolean(!existed)).Set("lines", Value::Num((double)SplitLines(text).size()))
                    .Set("added", Value::Num(d.added)).Set("removed", Value::Num(d.removed))
                    .Set("diff", Value::Str(d.text.empty() ? std::string("(no change)") : d.text));
    AddCheck(out, text, language);
    out.Set("usedBy", Refresh(c, file, text, out.Get("compiles")->boolean));
    if (!out.Get("compiles")->boolean) out.Set("note", Value::Str("The file was saved, but it does not compile: fix the errors (script.edit) before you play. Objects that run it keep their last working version."));
    return Result::Ok(std::move(out));
}

/// The edits of script.edit applied to `text`, all or none. "" when they apply; else what went wrong.
std::string ApplyEdits(const Value& edits, std::string& text) {
    if (!edits.IsArray() || edits.array.empty()) return "edits must be a list of {find, replace} or {line, endLine, text}.";
    if (edits.array.size() > 100) return "At most 100 edits in one call.";
    int n = 0;
    for (const Value& e : edits.array) {
        ++n;
        const std::string which = "Edit " + std::to_string(n) + ": ";
        if (!e.IsObject()) return which + "each edit is an object.";
        const Value* find = e.Get("find");
        if (find && find->IsString()) {
            const Value* rep = e.Get("replace");
            if (!rep || !rep->IsString()) return which + "give 'replace' (the new text) with 'find'.";
            if (find->string.empty()) return which + "'find' is empty.";
            const Value* all = e.Get("all");
            const bool every = all && all->IsBool() && all->boolean;
            std::size_t count = 0;
            for (std::size_t at = text.find(find->string); at != std::string::npos; at = text.find(find->string, at + find->string.size())) ++count;
            if (count == 0) {
                // Help find the place: the first line of what was looked for, ignoring spaces at its ends.
                std::string first = find->string.substr(0, find->string.find('\n'));
                first.erase(0, first.find_first_not_of(" \t"));
                while (!first.empty() && (first.back() == ' ' || first.back() == '\t' || first.back() == '\r')) first.pop_back();
                const std::vector<std::string> lines = SplitLines(text);
                for (std::size_t i = 0; !first.empty() && i < lines.size(); ++i)
                    if (lines[i].find(first) != std::string::npos)
                        return which + "the text to find is not in the file exactly as given (line " + std::to_string(i + 1) + " starts the same: \"" + Clip(lines[i], 120) + "\"). Copy it exactly, spaces included (script.read shows the lines).";
                return which + "the text to find is not in the file (script.read shows its lines).";
            }
            if (count > 1 && !every) return which + "the text to find is in the file " + std::to_string(count) + " times: give more of the text around it, or all: true to change every one.";
            std::string out;
            std::size_t from = 0;
            for (std::size_t at = text.find(find->string); at != std::string::npos; at = text.find(find->string, from)) {
                out += text.substr(from, at - from) + rep->string;
                from = at + find->string.size();
                if (!every) break;
            }
            text = out + text.substr(from);
            continue;
        }
        const Value* line = e.Get("line");
        const Value* body = e.Get("text");
        if (line && line->IsNumber() && body && body->IsString()) {
            std::vector<std::string> lines = SplitLines(text);
            const Value* endV = e.Get("endLine");
            const long long first = (long long)line->number;
            const long long last = endV && endV->IsNumber() ? (long long)endV->number : first;
            const long long count = (long long)lines.size();
            if (first < 1 || first > count + 1) return which + "line must be 1 to " + std::to_string(count + 1) + " (one past the end adds lines).";
            if (last < first - 1 || last > count) return which + "endLine must be from line - 1 (insert before line) to " + std::to_string(count) + ".";
            std::vector<std::string> put = SplitLines(body->string);
            if (body->string.empty()) put.clear();
            lines.erase(lines.begin() + (first - 1), lines.begin() + last);
            lines.insert(lines.begin() + (first - 1), put.begin(), put.end());
            std::string joined;
            for (const std::string& l : lines) joined += l + "\n";
            text = joined;
            continue;
        }
        return which + "give find and replace, or line (with endLine) and text.";
    }
    return {};
}

ScriptComponent* ScriptOn(GameObject& go, const std::string& file) {
    for (ScriptComponent* sc : go.GetComponents<ScriptComponent>()) if (sc && SamePath(sc->Path(), file)) return sc;
    return nullptr;
}

/// The file a command names that must exist already; "" with the failure in `fail`.
std::string ExistingFile(Call& c, Result& fail) {
    std::string why;
    const std::string file = ScriptFilePath(c, c.Str("file"), c.Str("language"), why);
    std::error_code ec;
    if (file.empty()) { fail = Result::Fail(code::InvalidParams, why); return {}; }
    if (!fs::exists(fs::u8path(file), ec)) { fail = Result::Fail(code::NotFound, "There is no script file " + Shown(c, file) + " (script.write makes one)."); return {}; }
    return file;
}

const Param kFile = Arg("file", ParamType::String, "The script file: a name such as Spin.okay (it goes in the project's Assets/Scripts), a path inside the project, or a full path. The ending picks the language (.okay OkayScript, .lua Lua, .js JavaScript, .cs C#).", true);

} // namespace

namespace detail {

void AddScriptFileCommands(Registry& r) {
    r.Add(MakeCommand("script.read", "Read a script file's lines, numbered (what script.edit's line numbers count), a page at a time.",
              {kFile, ArgDefault("first", ParamType::Integer, "The first line to show.", Value::Num(1)), ArgDefault("count", ParamType::Integer, "How many lines (1 to 400).", Value::Num(200))},
              "{file, language, lines, first, last, text}", 0, [](Call& c) {
                  Result fail;
                  const std::string file = ExistingFile(c, fail);
                  if (file.empty()) return fail;
                  std::string text;
                  if (!ReadAssetText(file, text)) return Result::Fail(code::Failed, "The script file " + Shown(c, file) + " cannot be read.");
                  const std::vector<std::string> lines = SplitLines(text);
                  const long long first = std::max(1LL, c.Int("first", 1)), count = std::max(1LL, std::min(400LL, c.Int("count", 200)));
                  std::string shown;
                  long long last = first - 1;
                  for (long long i = first; i < first + count && i <= (long long)lines.size(); ++i) {
                      std::string num = std::to_string(i);
                      shown += std::string(num.size() < 4 ? 4 - num.size() : 0, ' ') + num + "| " + lines[(std::size_t)i - 1] + "\n";
                      last = i;
                  }
                  return Result::Ok(Value::Obj().Set("file", Value::Str(Shown(c, file))).Set("language", Value::Str(LanguageOf(file, c.Str("language"))))
                                        .Set("lines", Value::Num((double)lines.size())).Set("first", Value::Num((double)first)).Set("last", Value::Num((double)last))
                                        .Set("text", Value::Str(shown)));
              }, {code::NotFound, code::Failed}));

    Command write = MakeCommand("script.write", "Create a script file, or replace its whole text, as one undo step: the answer shows the change as a diff and checks the new text at once (errors with line and column). With no source a new file starts from the language's starter script (on_start and on_update). Objects that run the file take the new text (a running game swaps it in and keeps its variables); text that does not compile is saved but never replaces a working script on an object.",
              {kFile, Arg("source", ParamType::String, "The whole new text of the file (default for a new file: the starter script)."),
               ArgChoice("language", {"okayscript", "lua", "javascript", "csharp"}, "The language when the file name has no ending (default okayscript).", nullptr)},
              "{file, path, language, created, lines, added, removed, diff, problems: [{line, column, severity, message, code}], errors, warnings, compiles, usedBy}",
              flag::Undoable | flag::AllowInPlay, [](Call& c) {
                  std::string why;
                  const std::string lang0 = c.Str("language");
                  const std::string file = ScriptFilePath(c, c.Str("file"), lang0.empty() ? std::string("okayscript") : lang0, why);
                  if (file.empty()) return Result::Fail(code::InvalidParams, why);
                  const std::string language = LanguageOf(file, lang0);
                  std::string text;
                  std::error_code ec;
                  if (c.Has("source")) text = c.Str("source");
                  else if (fs::exists(fs::u8path(file), ec)) return Result::Fail(code::InvalidParams, Shown(c, file) + " already exists: give its new source, or change it with script.edit.");
                  else text = StarterScriptSource(language);
                  if (!text.empty() && text.back() != '\n') text += '\n';
                  if (text.size() > 512 * 1024) return Result::Fail(code::InvalidParams, "A script may be at most 512 KB.");
                  return WriteScript(c, file, language, text);
              }, {code::NotFound, code::Failed});
    write.undoName = "Write Script";
    r.Add(std::move(write));

    Command edit = MakeCommand("script.edit", "Change a script file in place, as one undo step: each edit replaces exact text (find, copied with its spaces; it must be found once unless all is true) or a range of lines (line to endLine, from script.read). All edits apply or none. The answer shows the change as a diff and the check of the new text.",
              {kFile, Arg("edits", ParamType::Array, "[{find, replace, all}] or [{line, endLine, text}] (endLine = line - 1 inserts before line; text \"\" deletes the lines), applied in order.", true)},
              "{file, language, lines, added, removed, diff, problems, errors, warnings, compiles, usedBy}", flag::Undoable | flag::AllowInPlay, [](Call& c) {
                  Result fail;
                  const std::string file = ExistingFile(c, fail);
                  if (file.empty()) return fail;
                  std::string text;
                  if (!ReadAssetText(file, text)) return Result::Fail(code::Failed, "The script file " + Shown(c, file) + " cannot be read.");
                  const std::string bad = ApplyEdits(*c.Get("edits"), text);
                  if (!bad.empty()) return Result::Fail(code::InvalidParams, bad + " Nothing was changed.");
                  if (!text.empty() && text.back() != '\n') text += '\n';
                  return WriteScript(c, file, LanguageOf(file, c.Str("language")), text);
              }, {code::NotFound, code::Failed});
    edit.undoName = "Edit Script";
    r.Add(std::move(edit));

    r.Add(MakeCommand("script.check", "Check scripts without running them: the language's own parser (every error, with line and column), names that are not part of the OkayEngine API (Okay.<Area>.<name>, with the nearest real name), another engine's names, and event functions whose name is a letter or two off (on_clik). Give files (default: every script in the project) or source with its language.",
              {Arg("files", ParamType::Array, "Script files (names, project paths or full paths)."),
               Arg("source", ParamType::String, "Or: script text to check."),
               ArgChoice("language", {"okayscript", "lua", "javascript", "csharp"}, "The language of source (default okayscript).", nullptr)},
              "{ok, errors, warnings, files: [{file, language, problems: [{line, column, severity, message, code}]}], text}", 0, [](Call& c) {
                  struct One { std::string file, language, text; bool read = true; };
                  std::vector<One> todo;
                  if (c.Has("source")) {
                      todo.push_back({"(source)", c.Str("language", "okayscript"), c.Str("source")});
                  } else {
                      std::vector<std::string> names;
                      if (const Value* f = c.Get("files")) for (const Value& v : f->array) if (v.IsString()) names.push_back(v.string);
                      if (names.empty()) {
                          const std::string root = c.host().projectDir();
                          if (root.empty()) return Result::Fail(code::InvalidParams, "No project is open: name the files, or give source.");
                          std::error_code ec;
                          const fs::path assets = fs::u8path(root) / "Assets";
                          for (fs::recursive_directory_iterator it(assets, ec), end; !ec && it != end; it.increment(ec)) {
                              if (!it->is_regular_file(ec)) continue;
                              const std::string ext = str::LowerAscii(it->path().extension().u8string());
                              if (ext == ".okay" || ext == ".lua" || ext == ".js" || ext == ".cs") names.push_back(it->path().u8string());
                          }
                          std::sort(names.begin(), names.end());
                      }
                      for (const std::string& n : names) {
                          std::string why;
                          One o;
                          o.file = ScriptFilePath(c, n, "okayscript", why);
                          if (o.file.empty()) return Result::Fail(code::InvalidParams, why);
                          o.language = LanguageOf(o.file, c.Str("language"));
                          o.read = ReadAssetText(o.file, o.text);
                          todo.push_back(o);
                      }
                  }
                  int errors = 0, warnings = 0;
                  Value files = Value::Arr();
                  std::string text;
                  for (const One& o : todo) {
                      const std::string shown = o.file == "(source)" ? o.file : Shown(c, o.file);
                      Value probs = o.read ? ProblemsJson(o.text, CheckSource(o.text, o.language), errors, warnings)
                                           : Value::Arr().Push(Value::Obj().Set("line", Value::Num(0)).Set("column", Value::Num(0)).Set("severity", Value::Str("error")).Set("message", Value::Str("the file cannot be read")));
                      if (!o.read) ++errors;
                      for (const Value& p : probs.array)
                          text += shown + ":" + std::to_string((int)p.Get("line")->number) + ":" + std::to_string((int)p.Get("column")->number) + ": " +
                                  p.Get("severity")->string + ": " + p.Get("message")->string + "\n";
                      files.Push(Value::Obj().Set("file", Value::Str(shown)).Set("language", Value::Str(o.language)).Set("problems", std::move(probs)));
                  }
                  if (text.empty()) text = std::to_string(todo.size()) + (todo.size() == 1 ? " script is" : " scripts are") + " fine.\n";
                  return Result::Ok(Value::Obj().Set("ok", Value::Boolean(errors == 0)).Set("errors", Value::Num(errors)).Set("warnings", Value::Num(warnings))
                                        .Set("files", std::move(files)).Set("text", Value::Str(text)));
              }));

    Command attach = MakeCommand("script.attach", "Put a script file on an object (a Script component that runs the file when the game plays), as one undo step, and check the script. Settings override the script's top-level variables for this object only.",
              {Arg("object", ParamType::String, "The object: its id (GUID), a path such as Parent/Child, or a unique name.", true), kFile,
               Arg("settings", ParamType::Object, "Values for the script's variables on this object, such as {\"speed\": 4}.")},
              "{object, file, language, attached, problems, errors, warnings, compiles}", flag::Undoable, [](Call& c) {
                  Error e;
                  GameObject* go = FindObject(c.scene(), c.Str("object"), e);
                  if (!go) return Fail(e);
                  Result fail;
                  const std::string file = ExistingFile(c, fail);
                  if (file.empty()) return fail;
                  const std::string language = LanguageOf(file, c.Str("language"));
                  ScriptComponent* sc = ScriptOn(*go, file);
                  const bool added = sc == nullptr;
                  if (!sc) {
                      sc = go->AddComponent<ScriptComponent>(language);
                      if (!sc) return Result::Fail(code::Failed, "A Script component could not be added to " + go->name + ".");
                      std::string err;
                      sc->LoadFile(file, &err);   // a script that does not compile still goes on: the check below says why
                      sc->SetPath(file);
                  }
                  if (const Value* s = c.Get("settings")) {
                      for (const auto& kv : s->object) {
                          std::string t;
                          if (kv.second.IsString()) t = kv.second.string;
                          else if (!JsonToPropertyText(kv.second, t)) return Result::Fail(code::InvalidParams, "The setting " + kv.first + " must be a number, true/false or text.");
                          sc->fields[kv.first] = t;
                      }
                      sc->ApplyFieldOverrides();
                  }
                  std::string text;
                  ReadAssetText(file, text);
                  Value out = Value::Obj().Set("object", *ObjectSummary(*go).Get("path")).Set("file", Value::Str(Shown(c, file)))
                                  .Set("language", Value::Str(language)).Set("attached", Value::Boolean(added));
                  if (!added) out.Set("note", Value::Str("The object already runs this file; only its settings were changed."));
                  AddCheck(out, text, language);
                  return Result::Ok(std::move(out));
              }, {code::NotFound, code::Failed});
    attach.undoName = "Attach Script";
    r.Add(std::move(attach));

    Command detach = MakeCommand("script.detach", "Take a script file off an object (its Script component), as one undo step.",
              {Arg("object", ParamType::String, "The object: its id (GUID), a path such as Parent/Child, or a unique name.", true), kFile},
              "{object, file, detached}", flag::Undoable, [](Call& c) {
                  Error e;
                  GameObject* go = FindObject(c.scene(), c.Str("object"), e);
                  if (!go) return Fail(e);
                  std::string why;
                  const std::string file = ScriptFilePath(c, c.Str("file"), "okayscript", why);
                  if (file.empty()) return Result::Fail(code::InvalidParams, why);
                  ScriptComponent* sc = ScriptOn(*go, file);
                  if (!sc) return Result::Fail(code::NotFound, go->name + " does not run " + Shown(c, file) + ".");
                  go->RemoveComponent(sc);
                  return Result::Ok(Value::Obj().Set("object", *ObjectSummary(*go).Get("path")).Set("file", Value::Str(Shown(c, file))).Set("detached", Value::Boolean(true)));
              }, {code::NotFound});
    detach.undoName = "Detach Script";
    r.Add(std::move(detach));
}

} // namespace detail

} // namespace okay::automation
