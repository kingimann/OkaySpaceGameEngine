// Script Editor (ScriptIdeApp.hpp): the script editor drawn with OkayUI inside a rectangle, shared by the Script Editor program
// (scripteditor/main.cpp) and the editor's window (editor/ScriptEditorAppHost.cpp). The decisions are the headless model's
// (editor/ScriptIde.hpp) and the engine checkers'; this file keeps the open files and draws them.
//
// Written from general editor behaviour (a file tree beside tabs, a search panel, a status line, a history of saved copies) and
// the OkayUI and OkayUI::CodeEdit interfaces; no code, names, icons or look from any other editor (rule 19a).
#include "okay/UI/OkayUIDesign.hpp"
#include "ScriptIdeAppImpl.hpp"
#include "ScriptIdeRows.hpp"   // the menu row, tabs and status line grow when their text would be cut (UI round 10)

#include "okay/Components/ScriptComponent.hpp"   // TestRunScript: the script on a sandbox object
#include "okay/Scene/Scene.hpp"
#include "okay/Scripting/ScriptVM.hpp"          // okay::CreateScriptVM: the engine's checker and built-in names per language
#include "okay/Lua/Lua.hpp"                     // okay::lua::kKeywords
#include "okay/Lua/LuaScriptVM.hpp"             // LuaScriptVM::Lint
#include "okay/JavaScript/JavaScript.hpp"       // okay::js::kKeywords
#include "okay/JavaScript/JavaScriptVM.hpp"     // JavaScriptVM::Lint
#include "okay/Scripting/CSharpScriptVM.hpp"    // C#: keywords, completion names and docs
#include "okay/Core/Json.hpp"            // okay::json::Parse / Escape: the settings file
#include "okay/UI/OkayUI.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace scriptide {

namespace fs = std::filesystem;
namespace UI = OkayUI;

// ---- settings ----------------------------------------------------------------------------------------------------------

std::string AppSettings::Serialize() const {
    std::string o = "{\n  \"tabSize\": " + std::to_string(tabSize) + ",\n  \"wordWrap\": " + (wordWrap ? "true" : "false") +
                    ",\n  \"showWhitespace\": " + (showWhitespace ? "true" : "false") + ",\n  \"showTree\": " + (showTree ? "true" : "false") +
                    ",\n  \"codeFontPx\": " + std::to_string((int)codeFontPx) + ",\n  \"showMinimap\": " + (showMinimap ? "true" : "false") +
                    ",\n  \"showRuler\": " + (showRuler ? "true" : "false") + ",\n  \"inlineProblems\": " + (inlineProblems ? "true" : "false") +
                    ",\n  \"syntaxColors\": " + (syntaxColors ? "true" : "false") + ",\n  \"autoClose\": " + (autoClose ? "true" : "false") +
                    ",\n  \"liveSync\": " + (liveSync ? "true" : "false") + ",\n  \"density\": " + std::to_string(density) +
                    ",\n  \"lastFolder\": ";
    okay::json::Escape(lastFolder, o);
    o += ",\n  \"recentFolders\": [";
    for (std::size_t i = 0; i < recentFolders.size(); ++i) {
        o += i ? ", " : "";
        okay::json::Escape(recentFolders[i], o);
    }
    o += "],\n  \"sideTab\": " + std::to_string(sideTab) + ",\n  \"sideWidth\": " + std::to_string(sideWidth) +
         ",\n  \"runFrames\": " + std::to_string(runFrames) + ",\n  \"runArgs\": ";
    okay::json::Escape(runArgs, o);
    o += ",\n  \"runFolder\": ";
    okay::json::Escape(runFolder, o);
    o += ",\n  \"okayscriptPath\": ";
    okay::json::Escape(okayscriptPath, o);
    o += ",\n  \"runKinds\": {";
    bool first = true;
    for (const auto& kv : runKinds) {
        o += first ? "" : ", ";
        first = false;
        okay::json::Escape(kv.first, o);
        o += ": " + std::to_string(kv.second);
    }
    return o + "}\n}\n";
}

AppSettings AppSettings::Parse(const std::string& text) {
    AppSettings s;
    okay::json::Value v;
    if (!okay::json::Parse(text, v) || !v.IsObject()) return s;
    auto whole = [&](const char* key, int lo, int hi, int fallback) {   // a whole number in range, else the default
        const okay::json::Value* n = v.Get(key);
        std::uint64_t u = 0;
        return n && n->AsIndex(u) ? (int)std::min<std::uint64_t>(std::max<std::uint64_t>(u, (std::uint64_t)lo), (std::uint64_t)hi) : fallback;
    };
    auto flag = [&](const char* key, bool fallback) { const okay::json::Value* b = v.Get(key); return b && b->IsBool() ? b->boolean : fallback; };
    s.tabSize = whole("tabSize", 1, 16, s.tabSize);
    s.codeFontPx = (float)whole("codeFontPx", 10, 32, (int)s.codeFontPx);
    s.wordWrap = flag("wordWrap", s.wordWrap);
    s.showWhitespace = flag("showWhitespace", s.showWhitespace);
    s.showTree = flag("showTree", s.showTree);
    s.showMinimap = flag("showMinimap", s.showMinimap);
    s.showRuler = flag("showRuler", s.showRuler);
    s.inlineProblems = flag("inlineProblems", s.inlineProblems);
    s.syntaxColors = flag("syntaxColors", s.syntaxColors);
    s.autoClose = flag("autoClose", s.autoClose);
    s.liveSync = flag("liveSync", s.liveSync);
    s.density = whole("density", 0, 2, s.density);
    if (const okay::json::Value* f = v.Get("lastFolder"); f && f->IsString()) s.lastFolder = f->string;
    if (const okay::json::Value* r = v.Get("recentFolders"); r && r->IsArray())
        for (const okay::json::Value& f : r->array)
            if (f.IsString() && !f.string.empty() && s.recentFolders.size() < 10 &&
                std::find(s.recentFolders.begin(), s.recentFolders.end(), f.string) == s.recentFolders.end())
                s.recentFolders.push_back(f.string);
    s.sideTab = whole("sideTab", 0, 5, s.sideTab);
    s.sideWidth = whole("sideWidth", 0, 4000, s.sideWidth);
    s.runFrames = whole("runFrames", 1, 36000, s.runFrames);
    auto str = [&](const char* key, std::string& out) { if (const okay::json::Value* t = v.Get(key); t && t->IsString()) out = t->string; };
    str("runArgs", s.runArgs);
    str("runFolder", s.runFolder);
    str("okayscriptPath", s.okayscriptPath);
    if (const okay::json::Value* k = v.Get("runKinds"); k && k->IsObject())
        for (const auto& kv : k->object) {
            std::uint64_t u = 0;
            if (!kv.first.empty() && kv.second.AsIndex(u) && u >= 1 && u <= (std::uint64_t)kRunKindLast && s.runKinds.size() < 200) s.runKinds[kv.first] = (int)u;
        }
    return s;
}

void AppSettings::NoteFolder(const std::string& folder) {
    if (folder.empty()) return;
    recentFolders.erase(std::remove(recentFolders.begin(), recentFolders.end(), folder), recentFolders.end());
    recentFolders.insert(recentFolders.begin(), folder);
    if (recentFolders.size() > 10) recentFolders.resize(10);
    lastFolder = folder;
}

// ---- checks and words without the editor ------------------------------------------------------------------------------------

// The language id the engine's VMs use for a file ("okayscript", "lua", "javascript"); "" when the engine has none.
std::string EngineLanguageOf(const std::string& path) {
    const std::string l = LanguageForPath(path);
    if (!l.empty()) return l;
    std::string ext = fs::u8path(path).extension().u8string();
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    return ext == ".js" ? "javascript" : std::string();
}

namespace {
std::vector<std::string> BuiltinNamesOf(const std::string& language) {
    if (language.empty()) return {};
    const std::unique_ptr<okay::IScriptVM> vm = okay::CreateScriptVM(language);
    return vm ? vm->BuiltinNames() : std::vector<std::string>();
}
} // namespace

std::vector<Diagnostic> CheckScript(const std::string& language, const std::string& text) {
    std::vector<Diagnostic> out;
    if (language.empty()) return out;   // C# has its checker too (our own interpreter, CSharpScriptVM)
    std::vector<okay::ScriptDiagnostic> found;
    if (std::unique_ptr<okay::IScriptVM> vm = okay::CreateScriptVM(language)) found = vm->ValidateAll(text);
    if (language == "lua") { const auto more = okay::LuaScriptVM::Lint(text); found.insert(found.end(), more.begin(), more.end()); }
    if (language == "javascript") { const auto more = okay::JavaScriptVM::Lint(text); found.insert(found.end(), more.begin(), more.end()); }
    for (const okay::ScriptDiagnostic& f : found) {
        Diagnostic d;
        d.line = f.line; d.col = f.column; d.severity = f.severity == 0 ? 0 : 1; d.message = f.message; d.source = "checker";
        d.fixes.push_back(FixFromSuggestion(d, text));
        if (d.fixes.back().title.empty()) d.fixes.clear();
        out.push_back(std::move(d));
    }
    // C#: the checker resolves every name already (with "did you mean"), so the text lint would only repeat it
    std::vector<Diagnostic> lint = language == "csharp" ? std::vector<Diagnostic>() : BasicLint(language, text, BuiltinNamesOf(language));
    for (Diagnostic& d : lint) {
        // the checker said it already (same line, same message start): keep one
        const bool dup = std::any_of(out.begin(), out.end(), [&](const Diagnostic& o) { return o.line == d.line && o.message == d.message; });
        if (!dup) out.push_back(std::move(d));
    }
    std::stable_sort(out.begin(), out.end(), [](const Diagnostic& a, const Diagnostic& b) { return a.line < b.line; });
    return out;
}

TestRunResult TestRunScript(const std::string& language, const std::string& text,
                            const std::function<void(okay::ScriptComponent&)>& prepare) {
    return TestRunScript(language, text, 3, nullptr, prepare);   // ScriptIdeAppRun.cpp
}

const scripteditor::LanguageWords& DefaultWordsFor(const std::string& language) {
    static std::map<std::string, scripteditor::LanguageWords> made;
    const auto it = made.find(language);
    if (it != made.end()) return it->second;
    scripteditor::LanguageWords w;
    if (language == "lua") {
        w.keywords.assign(std::begin(okay::lua::kKeywords), std::end(okay::lua::kKeywords));
        w.lineComments = {"--"};
        w.blockStart = "--[["; w.blockEnd = "]]";
        const scripteditor::LanguageWords blocks = scripteditor::LuaBlockWords();
        w.blockOpenWords = blocks.blockOpenWords; w.blockCloseWords = blocks.blockCloseWords; w.dedentWords = blocks.dedentWords;
        w.foldByIndent = blocks.foldByIndent;
    } else if (language == "javascript") {
        w.keywords.assign(okay::js::kKeywords, okay::js::kKeywords + okay::js::kKeywordCount);
        w.lineComments = {"//"};
        w.blockStart = "/*"; w.blockEnd = "*/";
    } else if (language == "csharp") {
        w.keywords = okay::CSharpScriptVM::Keywords();
        for (const char* t : {"Okay", "Script", "GameObject", "Vector3", "List", "Dictionary", "Action", "Func", "Exception", "Math"})
            w.types.push_back(t);
        w.lineComments = {"//"};
        w.blockStart = "/*"; w.blockEnd = "*/";
        std::sort(w.keywords.begin(), w.keywords.end());
        std::sort(w.types.begin(), w.types.end());
    } else {
        const UI::CodeLanguage l = language == "okayscript" ? UI::OkayScriptLanguage() : UI::CLikeLanguage();
        w.keywords.assign(l.keywords.begin(), l.keywords.end());
        w.types.assign(l.types.begin(), l.types.end());
        w.lineComments = l.lineComments;
        w.blockStart = l.blockStart; w.blockEnd = l.blockEnd;
        std::sort(w.keywords.begin(), w.keywords.end());
        std::sort(w.types.begin(), w.types.end());
    }
    w.known = BuiltinNamesOf(language);
    // Lua and JavaScript: the engine's bound names too, with their docs (hover, the completion's details, signature help)
    std::vector<std::string> bound;
    std::string (*doc)(const std::string&) = nullptr;
    if (language == "lua") { bound = okay::LuaScriptVM::CompletionNames(); doc = okay::LuaScriptVM::CompletionDoc; }
    if (language == "javascript") { bound = okay::JavaScriptVM::CompletionNames(); doc = okay::JavaScriptVM::CompletionDoc; }
    if (language == "csharp") { bound = okay::CSharpScriptVM::CompletionNames(); doc = okay::CSharpScriptVM::CompletionDoc; }
    for (const std::string& n : bound) {
        if (std::find(w.known.begin(), w.known.end(), n) == w.known.end()) w.known.push_back(n);
        const std::string d = doc ? doc(n) : std::string();
        if (!d.empty()) w.docs.emplace(n, d);
    }
    return made.emplace(language, std::move(w)).first->second;
}

std::vector<CompletionItem> DefaultCompletions(const scripteditor::LanguageWords& words, const std::string& text,
                                               const std::string& prefix, std::size_t maxItems) {
    // Three tiers: names that start with the prefix as typed, then ones that start with it in any case, then (only when there is
    // nothing in the first two) fuzzy matches. Shorter names first within a prefix tier, the better fuzzy score first in the last.
    // Between two names of the same length, one this file already uses comes first (the file's own `Script` before the
    // engine's `Screen`), then the alphabet.
    struct Scored { int tier, score; CompletionItem item; bool inFile = false; };
    std::vector<Scored> out;
    std::set<std::string> seen{prefix};
    std::string lowPrefix = prefix;
    for (char& c : lowPrefix) c = (char)std::tolower((unsigned char)c);
    auto docOf = [&](const std::string& name) {
        const auto it = words.docs.find(name);
        return it == words.docs.end() ? std::string() : it->second;
    };
    auto offer = [&](const std::string& name, char kind, const std::string& detail) {
        if (name.empty() || !seen.insert(name).second) return;
        int tier = 2, score = 0;
        if (name.compare(0, prefix.size(), prefix) == 0) tier = 0;
        else {
            std::string low = name.substr(0, prefix.size());
            for (char& c : low) c = (char)std::tolower((unsigned char)c);
            if (low == lowPrefix) tier = 1;
            else if ((score = FuzzyScore(prefix, name)) < 0) return;
        }
        CompletionItem it;
        it.label = it.insert = name;
        it.kind = kind;
        it.doc = docOf(name);
        it.detail = detail.empty() ? it.doc.substr(0, it.doc.find('\n')) : detail;
        out.push_back({tier, -score, std::move(it)});
    };
    for (const std::string& k : words.keywords) offer(k, 'k', "keyword");
    for (const std::string& t : words.types) offer(t, 'T', std::string());
    for (const std::string& k : words.known) offer(k, 'f', std::string());
    // the words of the text (identifiers), one pass
    std::set<std::string> fileWords;
    for (std::size_t i = 0; i < text.size();) {
        const unsigned char c = (unsigned char)text[i];
        if (std::isalpha(c) || c == '_') {
            std::size_t j = i + 1;
            while (j < text.size() && (std::isalnum((unsigned char)text[j]) || text[j] == '_')) ++j;
            if (j - i <= 64) { fileWords.insert(text.substr(i, j - i)); offer(text.substr(i, j - i), 'v', "in this file"); }
            i = j;
        } else if (std::isdigit(c)) {
            while (i < text.size() && (std::isalnum((unsigned char)text[i]) || text[i] == '_')) ++i;
        } else ++i;
    }
    for (Scored& s : out) s.inFile = fileWords.count(s.item.label) > 0;
    const bool anyPrefix = std::any_of(out.begin(), out.end(), [](const Scored& s) { return s.tier < 2; });
    if (anyPrefix) out.erase(std::remove_if(out.begin(), out.end(), [](const Scored& s) { return s.tier == 2; }), out.end());
    std::stable_sort(out.begin(), out.end(), [](const Scored& a, const Scored& b) {
        if (a.tier != b.tier) return a.tier < b.tier;
        if (a.tier == 2 && a.score != b.score) return a.score < b.score;
        if (a.item.label.size() != b.item.label.size()) return a.item.label.size() < b.item.label.size();
        if (a.inFile != b.inFile) return a.inFile;
        return a.item.label < b.item.label;
    });
    std::vector<CompletionItem> items;
    for (std::size_t i = 0; i < out.size() && items.size() < maxItems; ++i) items.push_back(std::move(out[i].item));
    return items;
}

// ---- the app ----------------------------------------------------------------------------------------------------------------

void ScriptIdeApp::Impl::drawMenu(float X, float Y, float W, float h) {
    const std::string pre = cfg.idPrefix;
    UI::BareNextWindow();
    if (UI::Begin((pre + "_menu").c_str(), X, Y, W, h)) {
        UI::GetWindowDrawList()->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + h), kStrip);
        Doc* d = activeDoc();
        if (UI::BeginMenuBar()) {
            if (UI::BeginMenu("File")) {
                if (UI::MenuItem("New Game Script...", nullptr, false, !folder.empty())) openNewScript();
                if (UI::IsItemHovered()) UI::SetTooltip("A script for an object: the engine runs it in the game (OkayScript, Lua, JavaScript or C#)");
                if (UI::MenuItem("New OkayScript Program...", nullptr, false, !folder.empty())) { openNewScript(); newKind = (int)RunKind::Program; std::snprintf(newName, sizeof newName, "%s", "NewProgram"); }
                if (UI::IsItemHovered()) UI::SetTooltip("%s", RunKindHelp(RunKind::Program));
                if (UI::MenuItem("New OkayScript Module...", nullptr, false, !folder.empty())) { openNewScript(); newKind = (int)RunKind::Module; std::snprintf(newName, sizeof newName, "%s", "NewModule"); }
                if (UI::IsItemHovered()) UI::SetTooltip("%s", RunKindHelp(RunKind::Module));
                if (UI::MenuItem("Open Folder...", "Ctrl+O")) { folderOpen = true; folderFocus = true; std::snprintf(folderBuf, sizeof folderBuf, "%s", folder.c_str()); }
                if (UI::MenuItem("Go to File...", "Ctrl+Shift+N", false, !folder.empty())) { goOpen = true; goBuf[0] = 0; goSel = 0; }
                if (UI::BeginMenu("Open Recent Folder")) {
                    if (settings.recentFolders.empty()) UI::MenuItem("(none yet)", nullptr, false, false);
                    for (const std::string& f : settings.recentFolders)
                        if (UI::MenuItem(f.c_str())) openFolder(f);
                    UI::EndMenu();
                }
                UI::MenuSeparator();
                if (UI::MenuItem("Save", "Ctrl+S", false, d != nullptr)) { if (d) save(*d); }
                if (UI::MenuItem("Save All", "Ctrl+Shift+S", false, !docs.empty())) saveAll();
                if (UI::MenuItem("Close Tab", "Ctrl+W", false, d != nullptr)) requestClose(active);
                if (UI::MenuItem("Reopen Closed Tab", "Ctrl+Shift+T", false, !closed.empty())) reopenClosed();
                if (UI::MenuItem("Reload from Disk", nullptr, false, d && !d->path.empty())) reloadFromDisk(*d);
                if (cfg.openExternal && UI::MenuItem("Open in External Editor", nullptr, false, d && !d->path.empty())) cfg.openExternal(d->path);
                if (UI::MenuItem("Load Outside Changes", nullptr, settings.liveSync)) { settings.liveSync = !settings.liveSync; saveSettings(); }
                if (cfg.quitItem) { UI::MenuSeparator(); if (UI::MenuItem("Quit", "Ctrl+Q")) requestQuit(); }
                UI::EndMenu();
            }
            if (UI::BeginMenu("Edit")) {
                UI::CodeEdit* e = d ? &d->code.Edit() : nullptr;
                if (UI::MenuItem("Undo", "Ctrl+Z", false, e && e->CanUndo())) e->Undo();
                if (UI::MenuItem("Redo", "Ctrl+Y", false, e && e->CanRedo())) e->Redo();
                UI::MenuSeparator();
                if (UI::MenuItem("Toggle Comment", "Ctrl+/", false, e != nullptr)) e->ToggleLineComment(LineCommentFor(d->language));
                if (UI::MenuItem("Duplicate Lines", "Ctrl+Shift+D", false, e != nullptr)) e->DuplicateLines();
                UI::MenuSeparator();
                drawLanguageMenu(d);
                UI::MenuSeparator();
                if (UI::MenuItem("Format Document", "Ctrl+Alt+L", false, d != nullptr)) formatDocument();
                if (UI::MenuItem("Rename Symbol...", "F2", false, d != nullptr)) openRename(std::string());
                if (UI::MenuItem("Quick Fixes...", "Alt+Enter", false, d != nullptr)) { fixes = fixesAtCaret(); fixSel = 0; fixesOpen = !fixes.empty(); fixesFresh = true; if (!fixesOpen) notice = "No quick fixes on this line"; }
                if (UI::MenuItem("Join Lines", "Ctrl+Shift+J", false, d != nullptr)) joinLines();
                if (UI::MenuItem("Expand Selection", "Alt+Shift+Up", false, d != nullptr)) expandSelection();
                UI::MenuSeparator();
                if (UI::MenuItem("Find...", "Ctrl+F", false, d != nullptr)) openFindBar(false);
                if (UI::MenuItem("Replace...", "Ctrl+H", false, d != nullptr)) openFindBar(true);
                if (UI::MenuItem("Find in Files", "Ctrl+Shift+F", panel == P_Find)) openPanel(P_Find);
                UI::EndMenu();
            }
            if (UI::BeginMenu("Go")) {
                if (UI::MenuItem("Search Everywhere", "Shift Shift")) openPicker(K_Everywhere);
                if (UI::MenuItem("Commands...", "Ctrl+Shift+P")) openPicker(K_Commands);
                UI::MenuSeparator();
                if (UI::MenuItem("Go to File...", "Ctrl+Shift+N", false, !folder.empty())) { goOpen = true; goBuf[0] = 0; goSel = 0; }
                if (UI::MenuItem("Go to Line...", "Ctrl+G", false, d != nullptr)) openPicker(K_Line);
                if (UI::MenuItem("Go to Symbol...", "Ctrl+Shift+O", false, d != nullptr)) openPicker(K_Symbol);
                if (UI::MenuItem("Go to Definition", "F12", false, d != nullptr)) goToDefinition(std::string());
                if (UI::MenuItem("Find All References", "Shift+F12", false, d != nullptr)) findReferences(std::string());
                UI::MenuSeparator();
                if (UI::MenuItem("Back", "Alt+Left", false, !back.empty())) goBack(false);
                if (UI::MenuItem("Forward", "Alt+Right", false, !forward.empty())) goBack(true);
                if (UI::MenuItem("Switch Tab...", "Ctrl+E", false, !docs.empty())) openPicker(K_Switch);
                {   // the keys that work right now (bookmarkKeys): F11 and Shift+F11, or F9 and none while a script is paused
                    const BookmarkKeys bk = bookmarkKeys();
                    if (UI::MenuItem("Toggle Bookmark", bk.toggle, false, d != nullptr)) d->code.Edit().ToggleBreakpoint(d->code.Edit().Caret().line);
                    if (UI::MenuItem("Bookmarks...", bk.list)) openPicker(K_Bookmarks);
                }
                UI::EndMenu();
            }
            if (UI::BeginMenu("View")) {
                bool changed = false;
                if (UI::MenuItem("Sidebar", "Alt+1", settings.showTree)) { settings.showTree = !settings.showTree; changed = true; }
                if (UI::BeginMenu("Sidebar Page")) {
                    static const char* const kPages[] = {"Files", "Outline", "Problems", "Search", "Run", "Examples"};
                    for (int t = 0; t < ScriptIdeApp::Side_Count; ++t)
                        if (UI::MenuItem(kPages[t], nullptr, settings.showTree && settings.sideTab == t)) { settings.sideTab = t; settings.showTree = true; changed = true; }
                    UI::EndMenu();
                }
                if (UI::MenuItem("Output", nullptr, panel == P_Output)) openPanel(P_Output);
                if (UI::MenuItem("Problems", nullptr, panel == P_Problems)) openPanel(P_Problems);
                if (UI::MenuItem("Local History", nullptr, panel == P_History, d != nullptr)) openPanel(P_History);
                UI::MenuSeparator();
                if (UI::MenuItem("Word Wrap", nullptr, settings.wordWrap)) { settings.wordWrap = !settings.wordWrap; changed = true; }
                if (UI::MenuItem("Show Whitespace", nullptr, settings.showWhitespace)) { settings.showWhitespace = !settings.showWhitespace; changed = true; }
                if (UI::MenuItem("Larger Code Text", "Ctrl+=")) { settings.codeFontPx = std::min(32.0f, settings.codeFontPx + 1.0f); changed = true; }
                if (UI::MenuItem("Smaller Code Text", "Ctrl+-")) { settings.codeFontPx = std::max(10.0f, settings.codeFontPx - 1.0f); changed = true; }
                UI::MenuSeparator();
                drawViewExtras(d, changed);
                if (changed) { for (auto& doc : docs) applyView(*doc); saveSettings(); }
                UI::EndMenu();
            }
            if (UI::BeginMenu("Run")) {
                if (UI::MenuItem("Check", "F7", false, d != nullptr)) { if (d) { check(*d); notice = std::to_string(d->problems.size()) + " problems"; } }
                if (UI::MenuItem(cfg.runLabel.c_str(), "F5", false, d != nullptr && !proc)) run();
                {   // a program or a module: made into a file by the compiler
                    const bool canBuild = d && !proc && d->language == "okayscript" && kindFor(*d) != RunKind::GameScript;
                    if (UI::MenuItem("Build", nullptr, false, canBuild)) buildActive();
                    if (UI::IsItemHovered())
                        UI::SetTooltip("%s", d && kindFor(*d) == RunKind::Module
                                                 ? "Make this module's object file with the OkayScript compiler (okayscript build --emit obj)"
                                                 : "Make this program into a program file with the OkayScript compiler (okayscript build)");
                }
                if (UI::MenuItem("Stop", "Shift+F5", false, proc != nullptr)) stopRun();
                if (UI::MenuItem("Output Panel", nullptr, panel == P_Output)) openPanel(P_Output);
                if (UI::MenuItem("Run Settings (sidebar)")) { settings.sideTab = ScriptIdeApp::Side_Run; settings.showTree = true; saveSettings(); }
                const bool paused = d && d->execLine > 0;
                if (d && UI::MenuItem("Toggle Breakpoint", "F9")) d->code.Edit().ToggleBreakpoint(d->code.Edit().Caret().line);
                if (cfg.debug && UI::MenuItem("Continue", "F8", false, paused)) cfg.debug("continue");
                if (cfg.debug && UI::MenuItem("Step Over", "F10", false, paused)) cfg.debug("step");
                if (cfg.debug && UI::MenuItem("Step Into", "F11", false, paused)) cfg.debug("into");
                if (cfg.debug && UI::MenuItem("Step Out", "Shift+F11", false, paused)) cfg.debug("out");
                if (cfg.debug && UI::MenuItem("Pause", "Ctrl+F8", false, !paused)) cfg.debug("pause");
                if (cfg.debug && UI::MenuItem("Debugger Panel", nullptr, panel == P_Debug)) openPanel(P_Debug);
                UI::Separator();
                if (UI::MenuItem("Check All Scripts", "Ctrl+F7", false, !folder.empty() && !checkAll)) startCheckAll();
                if (UI::MenuItem("Index Scripts Again", nullptr, false, !folder.empty() && !indexBuilder.Busy())) startIndex();
                if (cfg.showInHost && UI::MenuItem(("Show in " + cfg.hostName).c_str(), nullptr, false, d != nullptr))
                    cfg.showInHost(d->path.empty() ? d->key : d->path, d->code.Edit().Caret().line + 1);
                UI::EndMenu();
            }
            drawInsertMenu(d);
            drawHelpMenu();
            UI::EndMenuBar();
        }
        // Run as, Run and Stop at the right. A narrow row gives the toolbar what the menu's words leave: the Run as list loses its
        // "Run as: " and gets narrower before it is left out, and Run and Stop stay (okayscriptide::FitRunToolbar; UI round 19: at
        // 100% the whole toolbar used to vanish at 680 px and under, and the list cut its own text at every width).
        const float words = UI::CalcTextWidth("FileEditGoViewRunInsertHelp") + 8.0f * px(16.0f);
        const float boxExtra = UI::GetFrameHeight() + px(20.0f);   // the list's arrow and the padding on both sides of its text
        runFit = okayscriptide::FitRunToolbar(sz, uiScale, W, words, d ? UI::CalcTextWidth(runAsPreview(*d).c_str()) : 0.0f,
                                              UI::CalcTextWidth("Run as: "), boxExtra);
        if (runFit.show) drawRunToolbar(X + W - runFit.width, Y, runFit.width, h, modalOpen());
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawTree(float X, float Y, float W, float H, bool modal) {
    const std::string pre = cfg.idPrefix;
    UI::BareNextWindow();
    if (UI::Begin((pre + "_tree").c_str(), X, Y, W, H)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + H), kPanel);
        dl->AddLine(UI::Vec2(X + W - 2, Y), UI::Vec2(X + W - 2, Y + H), kLine);   // the window's last pixel is outside its clip (OkayUI keeps a 1-px border out of a window's clip), so the line goes one in
        UI::SetCursorScreenPos(UI::Vec2(X + 8, Y + 6));
        const std::string head = folder.empty() ? std::string("No folder open") : fs::u8path(folder).filename().u8string();
        UI::TextUnformatted(Fit(head, W - (folder.empty() ? 16 : px(72))).c_str());
        UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y + 2));
        if (folder.empty()) {
            UI::TextDisabled("File > Open Folder");
            UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y + 6));
            drawSceneScripts(X, W, modal);
        } else {
            // the head line's "+" (New File, New Folder) and "..." (the selected row's Rename, Delete, Reveal; a row's
            // right-click menu has the same)
            {
                const UI::Vec2 back = UI::GetCursorScreenPos();
                const float bw = sz.headButtonW, by = Y + px(4);
                UI::SetCursorScreenPos(UI::Vec2(X + W - px(8) - bw * 2 - px(4), by));
                if (UI::SmallButton("+##treenew") && !modal) UI::OpenPopup("##treenewpop");
                if (UI::IsItemHovered()) UI::SetTooltip("New File or New Folder");
                UI::SetCursorScreenPos(UI::Vec2(X + W - px(8) - bw, by));
                UI::BeginDisabled(treeSel.empty() || !insideProject(treeSel));
                if (UI::SmallButton("...##treemore") && !modal) UI::OpenPopup("##treemorepop");
                UI::EndDisabled();
                if (UI::IsItemHovered()) UI::SetTooltip("Rename, Delete or Reveal the selected file or folder");
                if (UI::BeginPopup("##treenewpop")) {
                    if (UI::MenuItem("New File...")) openFileOp(1, treeSel);
                    if (UI::MenuItem("New Folder...")) openFileOp(2, treeSel);
                    UI::EndPopup();
                }
                if (UI::BeginPopup("##treemorepop")) {
                    if (UI::MenuItem("Rename...")) openFileOp(3, treeSel);
                    if (UI::MenuItem("Delete...")) openFileOp(4, treeSel);
                    if (cfg.reveal && UI::MenuItem("Reveal in File Manager")) cfg.reveal(treeSel);
                    UI::EndPopup();
                }
                UI::SetCursorScreenPos(back);
            }
            UI::SetNextItemWidth(W - 16);
            UI::InputTextWithHint("##treefilter", "Filter", treeFilter, (int)sizeof treeFilter);
            UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
            if (UI::BeginChild((pre + "_treelist").c_str(), W - 8, std::max(20.0f, Y + H - UI::GetCursorScreenPos().y - 4), false)) {
                drawSceneScripts(X, W, modal);
                std::vector<std::string> listed = scripts;   // folders made here with no script yet show with an "(empty)" row
                for (const std::string& f : madeFolders) {
                    std::error_code fec;
                    if (!fs::is_directory(fs::u8path(f), fec)) continue;
                    const bool has = std::any_of(scripts.begin(), scripts.end(), [&](const std::string& sp) { return sp.size() > f.size() && sp.compare(0, f.size(), f) == 0 && sp[f.size()] == '/'; });
                    if (!has) listed.push_back(f + "/(empty)");
                }
                const std::vector<TreeRow> rows = BuildFileTree(listed, folder, treeFilter);
                const std::string activePath = activeDoc() ? activeDoc()->path : std::string();
                int hiddenBelow = -1;   // rows deeper than this are inside a closed folder
                const float treeLeadW = UI::CalcTextWidth("      ");   // the room a row keeps for its chevron before the name
                const float listRight = X + 4 + (W - 8);                   // the list's right edge (the child begun above)
                for (const TreeRow& r : rows) {
                    if (hiddenBelow >= 0 && r.depth > hiddenBelow) continue;
                    hiddenBelow = -1;
                    const bool shut = r.folder && treeFilter[0] == 0 && collapsed.count(r.path) != 0;
                    UI::Indent((float)r.depth * sz.treeIndent);
                    // Room for a chevron before the name; folders get the design's chevron (down when open) and every row
                    // faint indent guides under its parents' chevrons.
                    // UI round 21: the name is fitted (a long name ran past the row's highlight and was cut at the page's edge
                    // with no "..."), and the row's tooltip is the file's or folder's path in the project. While the list does
                    // not scroll, the name may use the room the list keeps for its scroll bar, up to 2 px before the list's
                    // edge, so a name that showed whole still does; while it scrolls, it ends with the row (and its 6 px inset).
                    const float rowW = UI::GetContentRegionAvail().x, rowRight = UI::GetCursorScreenPos().x + rowW;
                    const float afterRow = UI::GetScrollMaxY() > 0.0f ? 4.0f : listRight - 2.0f - rowRight;
                    const std::string shownName = Fit(r.name, okayscriptide::TreeNameRoom(rowW, treeLeadW, 6.0f, afterRow));
                    const std::string label = "      " + shownName + "##" + r.path;
                    const bool placeholder = !r.folder && r.name == "(empty)";
                    UI::BeginDisabled(placeholder);
                    if (UI::Selectable(label.c_str(), (!r.folder && r.path == activePath) || (r.folder && r.path == treeSel)) && !modal) {
                        treeSel = r.path;
                        if (r.folder) { if (shut) collapsed.erase(r.path); else collapsed.insert(r.path); }
                        else openFile(r.path, 0);
                    }
                    UI::EndDisabled();
                    if (!placeholder && UI::IsItemHovered()) UI::SetTooltip("%s", TipLines(relative(r.path)).c_str());
                    if (!placeholder && !modal) treeRowMenu(r);
                    {
                        const UI::Rect ir = UI::GetItemRect();
                        const auto& tdl = UI::GetWindowDrawList();
                        const float cy = ir.y + ir.h * 0.5f;
                        if (r.folder) UI::DrawChevron(tdl, UI::Vec2(ir.x + px(15.0f), cy), px(8.0f), shut ? 0 : 1, kDim);
                        for (int d = 0; d < r.depth; ++d) {
                            const float gx = ir.x + px(15.0f) - sz.treeIndent * (float)(r.depth - d);
                            tdl->AddLine(UI::Vec2(gx, ir.y), UI::Vec2(gx, ir.y + ir.h), (kLine & 0x00ffffffu) | 0xc0000000u, 1.0f);
                        }
                    }
                    UI::Unindent((float)r.depth * sz.treeIndent);
                    if (shut) hiddenBelow = r.depth;
                }
                if (rows.empty()) UI::TextDisabled(treeFilter[0] ? "Nothing matches" : "No scripts in this folder");
            }
            UI::EndChild();
        }
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawTabs(float X, float Y, float W, float h, bool modal) {
    const std::string pre = cfg.idPrefix;
    UI::BareNextWindow();
    if (UI::Begin((pre + "_tabs").c_str(), X, Y, W, h)) {
        std::vector<std::string> labels;
        for (const auto& d : docs) labels.push_back((dirty(*d) ? "* " : "") + d->label);
        std::vector<std::string> tips;   // under the pointer: the file's place in the project (two files may share a name)
        for (const auto& d : docs) tips.push_back(d->path.empty() ? std::string() : relative(d->path));
        okayuiapp::TabStripMore more;
        more.tips = &tips; more.firstShown = &tabFirst; more.scale = uiScale;
        const okayuiapp::TabStripResult r = okayuiapp::DrawTabStrip(X, Y, W, h, labels, active, modal, Fit, px(4.0f), more);
        if (r.clicked >= 0) active = r.clicked;
        if (r.close >= 0) requestClose(r.close);
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawCode(float X, float Y, float W, float H, bool modal) {
    const std::string pre = cfg.idPrefix;
    UI::BareNextWindow();
    if (UI::Begin((pre + "_code").c_str(), X, Y, W, H)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + H), kBack);
        Doc* d = activeDoc();
        if (!d) {
            // UI round 21: a line of two or three shortcuts that does not fit the code area is drawn one shortcut per line
            // (okayscriptide::SplitHintLine; the longest line is about 420 px at 100% and 630 at 150%, and was cut at the right in
            // a narrow panel), and a single one that still does not fit is cut with "...".
            float y = Y + std::max(30.0f, H * 0.3f);
            const float room = std::max(0.0f, W - px(32.0f));
            auto line = [&](const char* t, UI::Color32 c) {
                for (const std::string& part : okayscriptide::SplitHintLine(t, room, [](const std::string& x) { return UI::CalcTextWidth(x.c_str()); })) {
                    const std::string shown = Fit(part, room);
                    dl->AddText(UI::Vec2(X + std::max(px(16.0f), std::floor((W - UI::CalcTextWidth(shown.c_str())) * 0.5f)), y), c, shown.c_str());
                    y += UI::GetTextLineHeight() + 8;
                }
            };
            line(folder.empty() ? "Open a folder: File > Open Folder (Ctrl+O)" : "Pick a script in the tree", kText);
            line("Go to File: Ctrl+Shift+N    Find in Files: Ctrl+Shift+F", kDim);
            line("Save: Ctrl+S    Close tab: Ctrl+W    Project tree: Alt+1", kDim);
        } else {
            UI::CodeEdit& e = d->code.Edit();
            if (d->gotoLine > 0) { e.GoToLine(d->gotoLine - 1); e.Focus(); d->gotoLine = 0; }
            // the completion list owns Up, Down, Enter, Tab and Esc while it is open (typing still goes to the code)
            const bool acKeys = acOpen && !modal && completionKeys(*d);
            {   // the find bar's matches are highlighted (plain text; a regex is not)
                const std::string want = barOpen && !barOpt.regex ? std::string(barFind) : std::string();
                if (want != d->shownFind || barOpt.matchCase != d->shownFindCase) {
                    d->shownFind = want;
                    d->shownFindCase = barOpt.matchCase;
                    e.SetFind(want, barOpt.matchCase);
                }
            }
            e.SetReadOnly(modal);
            e.SetHandleKeyboardInput(!acKeys && !fixesOpen && !keysTaken);
            UI::SetCursorScreenPos(UI::Vec2(X, Y));
            const float mmW = W > 300 ? minimapWidth() : 0.0f;
            e.Draw((pre + "_edit").c_str(), W - mmW, H);
            e.SetReadOnly(false);
            e.SetHandleKeyboardInput(true);
            drawOverlays(*d);
            hoverCompiled(*d, modal);   // a program or module: the word under the pointer explained by the compiler
            if (mmW > 0) drawMinimap(*d, X + W - mmW, Y, mmW, H, modal);
            {   // Ctrl+wheel over the code: bigger or smaller code text
                const UI::Input& zi = UI::GetFrameInput();
                const UI::Vec2 zp = UI::GetMousePos();
                if (!modal && zi.ctrl && zi.wheel != 0 && zp.x >= X && zp.x < X + W && zp.y >= Y && zp.y < Y + H) {
                    settings.codeFontPx = std::min(32.0f, std::max(10.0f, settings.codeFontPx + (zi.wheel > 0 ? 1.0f : -1.0f)));
                    for (auto& doc : docs) applyView(*doc);
                    saveSettings();
                }
            }
            {   // Ctrl+click on a name: go to where it is defined (a name defined nowhere keeps the widget's extra caret)
                const UI::Input& ci = UI::GetFrameInput();
                const UI::Rect v = e.ViewRect();
                const UI::Vec2 mp = UI::GetMousePos();
                if (!modal && ci.ctrl && !ci.shift && UI::IsMouseClicked(0) && mp.x >= v.x && mp.x < v.x + v.w && mp.y >= v.y && mp.y < v.y + v.h) {
                    const std::string w = wordAt(*d, e.ScreenToPos(mp.x, mp.y));
                    const std::string before = notice;
                    UI::CodeEdit* from = &e;
                    if (!w.empty() && goToDefinition(w)) {
                        from->ClearExtraCarets();
                        if (Doc* to = activeDoc()) to->code.Edit().ClearExtraCarets();
                        d = activeDoc();
                    } else notice = before;
                }
            }
            if (d != activeDoc() || !d) { UI::End(); return; }
            const bool typed = e.Version() != d->seenVersion;
            if (typed) {
                d->seenVersion = e.Version();
                d->editedAt = UI::GetTime();
                if (!d->path.empty()) history.MaybeRecord(d->path, diskText(*d), now());
            }
            if (e.Breakpoints() != d->bpSeen) {   // a click in the gutter
                d->bpSeen = e.Breakpoints();
                if (cfg.breakpointsChanged) {
                    std::vector<int> lines;
                    for (int l : d->bpSeen) lines.push_back(l + 1);
                    cfg.breakpointsChanged(d->key, lines);
                }
            }
            if (!modal && e.Focused()) {
                const UI::Input& in = UI::GetFrameInput();
                if (in.ctrl && UI::IsKeyPressed(UI::KeyId_Space, false)) startCompletion(*d, true);
                else if (typed && acOpen) startCompletion(*d, false);
                else if (typed && in.text && in.text[0] && !in.ctrl) {
                    const char c = in.text[std::strlen(in.text) - 1];
                    if (std::isalnum((unsigned char)c) || c == '_') startCompletion(*d, false);
                }
            } else if (!e.Focused()) acOpen = false;
            caretList.on = false;   // set again by the list drawn at the caret this frame; signature help keeps clear of it
            if (acOpen) drawCompletion(*d);
            else acSide = 0;
            if (!modal) {
                drawLightBulb(*d);
                if (fixesOpen) drawQuickFixes();
                updateSignature(*d);
                drawSignature(*d);
            }
        }
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawPanel(float X, float Y, float W, float H, bool modal) {
    const std::string pre = cfg.idPrefix;
    if (okayuiapp::BeginFilled(pre + "_panel", X, Y, W, H, kPanel, true)) {
        UI::SetCursorScreenPos(UI::Vec2(X + 8, Y + 6));
        if (panel == P_Find) {
            // UI round 20 (okayscriptide::FitFindFilesRow): Search comes right after the field (it was last, and cut off in a
            // 900 px window); the field takes the room left; the options wrap to the next line when they do not fit. In a panel
            // too narrow for a field between the label and Search, the field and Search go under the label (ff.fieldLine).
            const float left = X + px(8.0f), top = Y + px(6.0f), gap = px(8.0f), lineStep = UI::GetFrameHeight() + px(4.0f);
            float longW[3], shortW[3];
            findOptionWidths(longW, shortW);
            const okayscriptide::FindFilesFit ff = okayscriptide::FitFindFilesRow(W - px(16.0f), gap, UI::CalcTextWidth("Find in Files"), px(160.0f),
                                                                                  px(360.0f), buttonW("Search"), longW, shortW);
            UI::SetCursorScreenPos(UI::Vec2(left, top));
            UI::TextUnformatted("Find in Files");
            const float fieldTop = top + lineStep * (float)ff.fieldLine;
            UI::SetCursorScreenPos(UI::Vec2(left + ff.fieldX, fieldTop));
            UI::SetNextItemWidth(ff.fieldW);
            if (findFocus) { UI::SetKeyboardFocusHere(); findFocus = false; }
            const bool enter = UI::InputText("##fif", findBuf, (int)sizeof findBuf, UI::InputText_EnterReturnsTrue);
            UI::SetCursorScreenPos(UI::Vec2(left + ff.searchX, fieldTop));
            const bool search = UI::Button("Search");
            if (UI::IsItemHovered()) UI::SetTooltip("Find this text in every script of the project (Enter)");
            for (int i = 0; i < 3; ++i)   // the last one drawn is on the last line, so the row after starts under it
                drawFindOption(i, "fif", findOpt, ff.opts.shortWords, left + ff.opts.flow.x[(std::size_t)i], fieldTop + lineStep * (float)ff.opts.flow.line[(std::size_t)i]);
            if ((search || enter) && !modal) findInFiles(findBuf, findOpt);
            UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y + 2));
            UI::TextDisabled("Replace with");
            UI::SameLine();
            UI::SetNextItemWidth(std::min(360.0f, W * 0.4f));
            UI::InputText("##fifwith", fifWith, (int)sizeof fifWith);
            UI::SameLine();
            if (UI::Button("Replace in All Files") && !modal) replaceInFiles(findBuf, fifWith, findOpt);
            drawFindResults(pre + "_fiflist", X, W, Y + H, modal);
        } else if (panel == P_Refs) {
            fittedLine("Uses of " + refsWord + " (" + std::to_string(refs.size()) + ")", W - px(16.0f));
            UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
            if (UI::BeginChild((pre + "_refslist").c_str(), W - 8, std::max(20.0f, Y + H - UI::GetCursorScreenPos().y - 4), false)) {
                int pick = -1;
                const bool byFile = okayscriptide::ListGroupsByFile(UI::GetContentRegionAvail().x, uiScale);   // a narrow panel
                std::string lastFile;
                for (std::size_t i = 0; i < refs.size(); ++i) {
                    const FileMatch& r = refs[i];
                    const Doc* t = byKey(r.file);
                    const std::string where = t && t->path.empty() ? t->label : relative(r.file);
                    okayscriptide::ListRowWords words = okayscriptide::MakePlaceRow(where, r.match.line, r.lineText);
                    if (byFile) { drawListFile(where, lastFile); words.right = words.rightShort; }
                    if (drawListRow("##rf" + std::to_string(i), words) && !modal) pick = (int)i;
                }
                if (pick >= 0) { const FileMatch r = refs[(std::size_t)pick]; jumpTo(r.file, r.match.line); }
            }
            UI::EndChild();
        } else if (panel == P_Debug) {
            drawDebugPanel(X, Y, W, H, modal);
        } else if (panel == P_Output) {
            drawOutputPanel(X, Y, W, H, modal);
        } else if (panel == P_Problems) {
            const Doc* d = activeDoc();
            fittedLine(d ? "Problems in " + d->label : std::string("Problems"), W - px(16.0f));
            drawProblemsList(pre + "_problist", X, W, Y + H, modal);
        } else if (panel == P_History) {
            const Doc* d = activeDoc();
            // UI round 21: a short heading that is fitted (the explanation that stood in it is its tooltip), the list's width at
            // the UI scale, and the hint under "Restore this copy" on a line of its own, fitted too.
            fittedLine(d ? "Local History of " + d->label : std::string("Local History"), W - px(16.0f),
                       "A copy is kept on every save and every 5 minutes of edits. Pick one to compare it or put it back.");
            const float top = UI::GetCursorScreenPos().y + 2;
            const float listW = std::min(px(260.0f), W * 0.35f);
            UI::SetCursorScreenPos(UI::Vec2(X + 4, top));
            if (UI::BeginChild((pre + "_histlist").c_str(), listW, std::max(20.0f, Y + H - top - 4), false)) {
                if (versions.empty()) UI::TextDisabled(folder.empty() ? "Open a folder to keep copies" : "No copies yet: save the file");
                int pick = -1;
                for (std::size_t i = 0; i < versions.size(); ++i) {
                    // the hour stays in a narrow list: without the year and the seconds, then without the label (HistoryRowText)
                    const std::string time = TimeText(versions[i].time), whole = time + "  " + versions[i].label;
                    const float rowRoom = UI::GetContentRegionAvail().x - px(16.0f);
                    const std::string shown = Fit(okayscriptide::HistoryRowText(time, versions[i].label, rowRoom, [](const std::string& t) { return UI::CalcTextWidth(t.c_str()); }), rowRoom);
                    if (UI::Selectable((shown + "##hv" + std::to_string(i)).c_str(), (int)i == versionSel) && !modal) pick = (int)i;
                    if (shown != whole && UI::IsItemHovered()) UI::SetTooltip("%s", TipLines(whole).c_str());
                }
                if (pick >= 0) showVersion(pick);
            }
            UI::EndChild();
            UI::SetCursorScreenPos(UI::Vec2(X + listW + 12, top));
            if (UI::BeginChild((pre + "_histdiff").c_str(), W - listW - 20, std::max(20.0f, Y + H - top - 4), false)) {
                if (versionSel >= 0 && versionSel < (int)versions.size()) {
                    if (UI::Button("Restore this copy") && !modal) restore(versions[(std::size_t)versionSel]);
                    if (UI::IsItemHovered()) UI::SetTooltip("Put this copy's text into the tab.\nCtrl+Z takes it back; the file changes only when you save.");
                    fittedLine("Lines with - are only in the copy, lines with + only in the tab", UI::GetContentRegionAvail().x, std::string(), true);
                    for (const DiffLine& l : diff) {
                        const std::string t = std::string(1, l.op) + " " + l.text;
                        if (l.op == '-') UI::TextColored(232, 102, 92, t.c_str());
                        else if (l.op == '+') UI::TextColored(98, 180, 110, t.c_str());
                        else UI::TextDisabled(t.c_str());
                    }
                } else UI::TextDisabled("Pick a copy to compare it with the tab");
            }
            UI::EndChild();
        }
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawStatus(float X, float Y, float W, float h) {
    const std::string pre = cfg.idPrefix;
    UI::BareNextWindow();
    if (UI::Begin((pre + "_status").c_str(), X, Y, W, h)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + h), kStrip);
        dl->AddLine(UI::Vec2(X, Y), UI::Vec2(X + W, Y), kLine);
        const float ty = Y + (h - UI::GetTextLineHeight()) * 0.5f;
        const Doc* d = activeDoc();
        float rx = X + W - 10;
        // The left text keeps 40 px, as it always did (results are reported only there). It kept them by drawing over the right
        // side's words; now a word on the right that would take them is left out, and the ones after it
        // (okayscriptide::StatusRightWordFits).
        const float leftLeast = px(40.0f);
        bool rightFull = false;
        auto right = [&](const std::string& t, UI::Color32 c) {
            const float w = UI::CalcTextWidth(t.c_str());
            if (rightFull || !okayscriptide::StatusRightWordFits(rx - X, w, leftLeast)) { rightFull = true; return; }
            rx -= w;
            dl->AddText(UI::Vec2(rx, ty), c, t.c_str());
            rx -= 18;
        };
        if (d) {
            const UI::CodePos c = d->code.Edit().Caret();
            right("Ln " + std::to_string(c.line + 1) + ", Col " + std::to_string(d->code.Edit().ByteToColumn(c.line, c.col) + 1), kDim);
            // the language by the name the Language menu shows ("OkayScript (.okay)"), not the internal id ("okayscript"); without
            // the file ending, which the tab shows already: the notice at the left needs the room
            std::string language = d->language.empty() ? std::string("Plain text") : LanguageTitle(d->language);
            if (const std::size_t ending = language.find(" (."); ending != std::string::npos) language.erase(ending);
            right(language, kDim);
            int errors = 0, warnings = 0;
            for (const Diagnostic& p : d->problems) (p.severity == 0 ? errors : warnings)++;
            if (warnings) right(std::to_string(warnings) + (warnings == 1 ? " warning" : " warnings"), kWarn);
            if (errors) right(std::to_string(errors) + (errors == 1 ? " error" : " errors"), kError);
            if (!errors && !warnings) right("no problems", kAdd);
        }
        // The left text has the room the right side's words leave (okayscriptide::StatusLeftRoom), and never under its 40 px while
        // the line is that wide. A notice that is cut shows whole in a tooltip: results are reported only here. Without a notice
        // the block the caret is in is left out before the file's name is cut.
        const float room = std::max(okayscriptide::StatusLeftRoom(rx + 18 - X), std::min(leftLeast, W - 20.0f));
        if (!notice.empty()) fittedText(X + 10, ty, room, kText, notice);
        else {
            const std::string file = d ? (d->path.empty() ? d->label : relative(d->path)) : folder;
            std::string both = file;
            if (d) {   // the breadcrumb: the block the caret is in
                if (const Symbol* s = enclosing(*const_cast<Doc*>(d), d->code.Edit().Caret().line)) both += "  >  " + s->display;
            }
            const int parts = okayscriptide::StatusLeftParts(room, both.size() == file.size() ? 0.0f : UI::CalcTextWidth(both.c_str()));
            if (parts) fittedText(X + 10, ty, room, kDim, parts == 2 ? both : file);
        }
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawGoToFile(float X, float Y, float W, float H) {
    const std::string pre = cfg.idPrefix;
    UI::BareNextWindow();
    if (UI::Begin((pre + "_goto").c_str(), X, Y, W, H)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + H), Rgb(0, 0, 0, 90));
        const float bw = std::min(px(560.0f), W - 40), bh = std::min(px(360.0f), H - 60);
        const float bx = X + (W - bw) * 0.5f, by = Y + 40;
        dl->AddRectFilled(UI::Vec2(bx, by), UI::Vec2(bx + bw, by + bh), kPanel, 6.0f);
        dl->AddRect(UI::Vec2(bx, by), UI::Vec2(bx + bw, by + bh), kLine, 6.0f, 1.0f);
        UI::SetCursorScreenPos(UI::Vec2(bx + 12, by + 10));
        UI::TextUnformatted("Go to File (name, or name:line)");
        UI::SetCursorScreenPos(UI::Vec2(bx + 12, UI::GetCursorScreenPos().y + 2));
        UI::SetNextItemWidth(bw - 24);
        UI::SetKeyboardFocusHere();
        const bool enter = UI::InputText("##gotofile", goBuf, (int)sizeof goBuf, UI::InputText_EnterReturnsTrue);
        const QuickOpenQuery q = ParseQuickOpenQuery(goBuf);
        const std::vector<QuickOpenItem> items = RankQuickOpen(q.text, scripts, recent.Items(), folder, 12);
        if (UI::IsKeyPressed(UI::KeyId_Down)) goSel = std::min(goSel + 1, (int)items.size() - 1);
        if (UI::IsKeyPressed(UI::KeyId_Up)) goSel = std::max(goSel - 1, 0);
        if (goSel >= (int)items.size()) goSel = std::max(0, (int)items.size() - 1);
        int pick = -1;
        UI::SetCursorScreenPos(UI::Vec2(bx + 8, UI::GetCursorScreenPos().y + 4));
        for (std::size_t i = 0; i < items.size(); ++i) {
            UI::SetCursorScreenPos(UI::Vec2(bx + 8, UI::GetCursorScreenPos().y));
            const std::string label = items[i].label + (items[i].recent ? "   (recent)" : "") + "##go" + std::to_string(i);
            if (UI::Selectable(label.c_str(), (int)i == goSel)) pick = (int)i;
        }
        if (items.empty()) { UI::SetCursorScreenPos(UI::Vec2(bx + 12, UI::GetCursorScreenPos().y)); UI::TextDisabled("No script matches"); }
        if (enter && !items.empty()) pick = goSel;
        if (pick >= 0 && pick < (int)items.size()) { openFile(items[(std::size_t)pick].path, q.line); goOpen = false; }
        if (UI::IsKeyPressed(UI::KeyId_Escape, false)) goOpen = false;
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawOpenFolder(float X, float Y, float W, float H) {
    const std::string pre = cfg.idPrefix;
    UI::BareNextWindow();
    if (UI::Begin((pre + "_openfolder").c_str(), X, Y, W, H)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + H), Rgb(0, 0, 0, 90));
        const float bw = std::min(px(620.0f), W - 40), bh = px(120.0f);
        const float bx = X + (W - bw) * 0.5f, by = Y + 60;
        dl->AddRectFilled(UI::Vec2(bx, by), UI::Vec2(bx + bw, by + bh), kPanel, 6.0f);
        dl->AddRect(UI::Vec2(bx, by), UI::Vec2(bx + bw, by + bh), kLine, 6.0f, 1.0f);
        UI::SetCursorScreenPos(UI::Vec2(bx + 12, by + 10));
        UI::TextUnformatted("Open Folder: the folder with your scripts (a project folder)");
        UI::SetCursorScreenPos(UI::Vec2(bx + 12, UI::GetCursorScreenPos().y + 4));
        UI::SetNextItemWidth(bw - 24);
        if (folderFocus) { UI::SetKeyboardFocusHere(); folderFocus = false; }
        const bool enter = UI::InputText("##folderpath", folderBuf, (int)sizeof folderBuf, UI::InputText_EnterReturnsTrue);
        UI::SetCursorScreenPos(UI::Vec2(bx + 12, UI::GetCursorScreenPos().y + 6));
        if (UI::Button("Open") || enter) { if (openFolder(folderBuf)) folderOpen = false; }
        UI::SameLine();
        if (cfg.pickFolder && UI::Button("Browse...")) {
            Impl* self = this;
            cfg.pickFolder(folderBuf, [self](const std::string& chosen) {
                std::snprintf(self->folderBuf, sizeof self->folderBuf, "%s", chosen.c_str());
                if (self->openFolder(chosen)) self->folderOpen = false;
            });
        }
        UI::SameLine();
        if (UI::Button("Cancel") || UI::IsKeyPressed(UI::KeyId_Escape, false)) folderOpen = false;
    }
    UI::End();
}

void ScriptIdeApp::Impl::frame(float X, float Y, float W, float H) {
    {   // the design changed (Settings, Edit > Appearance or another program): the code widgets follow
        static unsigned s_rev = 0;
        if (!cfg.palette && s_rev != OkayUI::design::Revision()) {
            s_rev = OkayUI::design::Revision();
            for (auto& d : docs) d->code.Edit().SetPalette(UI::DesignCodePalette());
        }
    }
    const UI::Input& in = UI::GetFrameInput();
    const bool ctrl = in.ctrl, shift = in.shift, alt = UI::IsKeyDown(UI::KeyId_Alt);
    if (ctrl && !alt) UI::GetIO().InputQueueCharacters.resize(0);   // Ctrl+<key> is a shortcut, never typing
    const bool modal = modalOpen();
    keysTaken = false;
    appX = X; appY = Y; appW = W; appH = H;   // the boxes beside the caret stay inside this rectangle
    auto key = [](UI::KeyId k) { return UI::IsKeyPressed(k, false); };
    Doc* d = activeDoc();
    if (!modal) {
        if (ctrl && shift && key(UI::KeyId_S)) saveAll();
        else if (ctrl && key(UI::KeyId_S)) { if (d) save(*d); }
        else if (ctrl && shift && key(UI::KeyId_N) && !folder.empty()) { goOpen = true; goBuf[0] = 0; goSel = 0; }
        else if (ctrl && shift && key(UI::KeyId_F)) { panel = P_Find; findFocus = true; }
        else if (ctrl && shift && key(UI::KeyId_T)) reopenClosed();
        else if (ctrl && shift && key(UI::KeyId_O) && d) openPicker(K_Symbol);
        else if (ctrl && alt && key(UI::KeyId_L) && d) formatDocument();
        else if (ctrl && shift && key(UI::KeyId_J) && d) joinLines();
        else if (alt && shift && key(UI::KeyId_Up) && d) { expandSelection(); keysTaken = true; }
        else if (!ctrl && !shift && key(UI::KeyId_F2) && d) openRename(std::string());
        else if (alt && key(UI::KeyId_Enter) && d) { keysTaken = true; fixes = fixesAtCaret(); fixSel = 0; fixesOpen = !fixes.empty(); fixesFresh = true; if (!fixesOpen) notice = "No quick fixes on this line"; }
        else if (ctrl && shift && key(UI::KeyId_P)) openPicker(K_Commands);
        else if (ctrl && !shift && key(UI::KeyId_F) && d) openFindBar(false);
        else if (ctrl && !shift && key(UI::KeyId_H) && d) openFindBar(true);
        else if (ctrl && !shift && key(UI::KeyId_G) && d) openPicker(K_Line);
        else if (ctrl && !shift && key(UI::KeyId_E) && !docs.empty()) openPicker(K_Switch);
        else if (!ctrl && key(UI::KeyId_F3) && d) findStep(!shift);
        else if (!ctrl && shift && key(UI::KeyId_F12) && d) findReferences(std::string());
        else if (!ctrl && !shift && key(UI::KeyId_F12) && d) goToDefinition(std::string());
        else if (alt && key(UI::KeyId_Left)) { goBack(false); keysTaken = true; }
        else if (alt && key(UI::KeyId_Right)) { goBack(true); keysTaken = true; }
        // F11 and Shift+F11 are the debugger's Step Into and Step Out while a script is paused (the Run menu and the Debugger panel
        // say so); at any other time they are the bookmark keys. The bookmark keys used to come first, so the step keys never worked.
        // F9 (further down) toggles the same mark on the caret's line at all times, paused or not.
        else if (shift && key(UI::KeyId_F11) && stepKeysNow()) cfg.debug("out");
        else if (key(UI::KeyId_F11) && stepKeysNow()) cfg.debug("into");
        else if (shift && key(UI::KeyId_F11)) openPicker(K_Bookmarks);
        else if (key(UI::KeyId_F11) && d) d->code.Edit().ToggleBreakpoint(d->code.Edit().Caret().line);
        else if (ctrl && !shift && key(UI::KeyId_O)) { folderOpen = true; folderFocus = true; std::snprintf(folderBuf, sizeof folderBuf, "%s", folder.c_str()); }
        else if (ctrl && (key(UI::KeyId_W) || key(UI::KeyId_F4))) requestClose(active);
        else if (ctrl && key(UI::KeyId_Tab) && !docs.empty()) active = (active + (shift ? (int)docs.size() - 1 : 1)) % (int)docs.size();
        else if (ctrl && key(UI::KeyId_Q) && cfg.quitItem) requestQuit();
        else if (ctrl && key(UI::KeyId_Equal)) { settings.codeFontPx = std::min(32.0f, settings.codeFontPx + 1.0f); for (auto& doc : docs) applyView(*doc); saveSettings(); }
        else if (ctrl && key(UI::KeyId_Minus)) { settings.codeFontPx = std::max(10.0f, settings.codeFontPx - 1.0f); for (auto& doc : docs) applyView(*doc); saveSettings(); }
        else if (alt && key(UI::KeyId_1)) { settings.showTree = !settings.showTree; saveSettings(); }
        else if (ctrl && key(UI::KeyId_F8) && cfg.debug) cfg.debug("pause");
        else if (key(UI::KeyId_F8) && cfg.debug && d && d->execLine > 0) cfg.debug("continue");
        else if (key(UI::KeyId_F10) && cfg.debug && d && d->execLine > 0) cfg.debug("step");
        else if (ctrl && key(UI::KeyId_F7) && !folder.empty()) startCheckAll();
        else if (key(UI::KeyId_F7) && d) { check(*d); notice = std::to_string(d->problems.size()) + " problems"; }
        else if (shift && key(UI::KeyId_F5)) stopRun();
        else if (key(UI::KeyId_F5)) { if (!proc) run(); }
        else if (key(UI::KeyId_F9) && d) {   // a breakpoint on the caret's line
            UI::CodeEdit& e = d->code.Edit();
            e.ToggleBreakpoint(e.Caret().line);
        }
        else if (key(UI::KeyId_Escape) && barOpen) barOpen = false;
        else if (key(UI::KeyId_Escape) && panel != P_None && !UI::WantsTextInput()) panel = P_None;
        // Shift pressed twice, with nothing else between: Search Everywhere
        if (!ctrl && !alt && UI::IsKeyPressed(UI::KeyId_Shift, false)) {
            const double t = UI::GetTime();
            shiftCount = (t - shiftAt < 0.45 && shiftCount == 1) ? 2 : 1;
            shiftAt = t;
            if (shiftCount == 2) { shiftCount = 0; openPicker(K_Everywhere); }
        } else if (ctrl || alt || (in.text && in.text[0])) shiftCount = 0;
    }
    noteShown();

    // the script list follows the disk now and then, and a file is checked a short while after its last edit
    if (!folder.empty() && UI::GetTime() >= nextScan) scan();
    if (settings.liveSync && UI::GetTime() >= nextDiskCheck) { nextDiskCheck = UI::GetTime() + 1.0; checkDisk(); }
    d = activeDoc();
    if (d && d->checkedVersion != d->code.Edit().Version() && UI::GetTime() - d->editedAt > 0.4) startCheck(*d);

    pumpWork(cfg.workBudgetMs);   // the loading bars' work: a slice of it every frame
    pumpRun();                    // a running program's new output
    pumpLanguageServer();         // compiled OkayScript: the texts to the compiler's language server, its answers back
    // The menu row, the tab strip and the status line grow when their text would be cut (UI round 10, audit item 40, ScriptIdeRows.hpp):
    // in the editor at 150% the text line is 27 px and the menu bar 48, so the 26 px menu row cut the menu's words in half.
    const okayscriptide::FixedRows rows = okayscriptide::FitFixedRows(UI::GetTextLineHeight(), UI::GetFrameHeight());
    // The other fixed sizes follow the host's UI scale (UI round 11, audit item 42, ScriptIdeRows.hpp): the same numbers at 1.
    sz = okayscriptide::FitIdeSizes(uiScale, settings.codeFontPx);
    fbRows = okayscriptide::FitFindBar(UI::GetFrameHeight(), uiScale);
    const float menuH = rows.menu, tabH = rows.tabs, stH = rows.status, statusH = stH + workHeight();
    const float panelH = panel == P_None ? 0.0f : std::min(sz.panelMax, std::max(sz.panelMin, H * 0.3f));
    const float treeW = sideWidthFor(W);   // the sidebar (ScriptIdeAppSide.cpp): a thin rail when it is collapsed
    const float bodyY = Y + menuH, bodyH = std::max(40.0f, H - menuH - statusH);
    drawMenu(X, Y, W, menuH);
    if (treeW > 0) drawSide(X, bodyY, treeW, bodyH, modal);
    const float cx = X + treeW, cw = std::max(40.0f, W - treeW);
    drawTabs(cx, bodyY, cw, tabH, modal);
    if (barOpen) fbFit = fitFindBar(cw);   // the find bar's rows at this width (UI round 20): its height follows them
    const float fbH = activeDoc() ? findBarHeight() : 0.0f, cfH = conflictHeight(cw);
    drawCode(cx, bodyY + tabH + fbH + cfH, cw, std::max(20.0f, bodyH - tabH - panelH - fbH - cfH), modal);
    if (fbH > 0) drawFindBar(cx, bodyY + tabH, cw, fbH, modal);   // after the code, so its field can take the keyboard from it
    if (cfH > 0) drawConflict(cx, bodyY + tabH + fbH, cw, cfH, modal);
    if (panelH > 0) drawPanel(cx, bodyY + bodyH - panelH, cw, panelH, modal);
    if (settings.showTree && treeW > 0) drawSideSplitter(X + treeW, bodyY, bodyH, treeW, modal);   // over the code's edge, so it gets the pointer
    if (statusH > stH) drawWork(X, Y + H - statusH, W, statusH - stH);
    drawStatus(X, Y + H - stH, W, stH);
    if (goOpen) drawGoToFile(X, Y, W, H);
    if (folderOpen) drawOpenFolder(X, Y, W, H);
    if (newOpen) drawNewScript(X, Y, W, H);
    if (promptOpen) drawClosePrompt(X, Y, W, H);
    if (picker != K_None) drawPicker(X, Y, W, H);
    if (renameOpen) drawRename(X, Y, W, H);
    if (refOpen) drawQuickReference(X, Y, W, H);
    if (fileOp) drawFileOp(X, Y, W, H);
}

// ---- ScriptIdeApp -----------------------------------------------------------------------------------------------------------

ScriptIdeApp::ScriptIdeApp(Config config) : m(new Impl(std::move(config))) {}
ScriptIdeApp::~ScriptIdeApp() {
    m->stopRun();
    m->lsp.reset();          // asks the language server to shut down (a second at most) and waits for its worker
    m->lspRetired.clear();
    m->checkCall.Wait();     // a large file's checks end before the program does (they read the engine's script tables)
    m->saveSettings();
}

bool ScriptIdeApp::OpenFolder(const std::string& folder) { return m->openFolder(folder); }
bool ScriptIdeApp::OpenFile(const std::string& path, int line) { return m->openFile(path, line); }
bool ScriptIdeApp::OpenPath(const std::string& path) { return m->openPath(path); }
bool ScriptIdeApp::OpenDocument(const DocumentSpec& spec, int line) { return m->openDocument(spec, line); }
bool ScriptIdeApp::HasDocument(const std::string& key) const { return m->byKey(key) != nullptr; }
std::string ScriptIdeApp::DocumentText(const std::string& key) const { const Impl::Doc* d = m->byKey(key); return d ? d->code.Edit().GetText() : std::string(); }
bool ScriptIdeApp::DocumentDirty(const std::string& key) const { const Impl::Doc* d = m->byKey(key); return d && m->dirty(*d); }
bool ScriptIdeApp::ReloadDocument(const std::string& key, const std::string& text) {
    Impl::Doc* d = m->byKey(key);
    if (!d) return false;
    d->crlf = text.find("\r\n") != std::string::npos;
    d->code.SetText(text);
    d->saved = d->code.Edit().GetText();
    d->seenVersion = d->code.Edit().Version();
    m->check(*d);
    return true;
}
bool ScriptIdeApp::SetBreakpoints(const std::string& key, const std::vector<int>& lines) {
    Impl::Doc* d = m->byKey(key);
    if (!d) return false;
    std::vector<int> z;
    for (int l : lines) if (l >= 1) z.push_back(l - 1);
    d->code.Edit().SetBreakpoints(z);
    d->bpSeen = d->code.Edit().Breakpoints();   // the host set them: nothing to report back
    return true;
}
std::vector<int> ScriptIdeApp::Breakpoints(const std::string& key) const {
    std::vector<int> out;
    if (const Impl::Doc* d = m->byKey(key)) for (int l : d->code.Edit().Breakpoints()) out.push_back(l + 1);
    return out;
}
bool ScriptIdeApp::SetExecutionLine(const std::string& key, int line) {
    for (std::size_t i = 0; i < m->docs.size(); ++i) {
        Impl::Doc& d = *m->docs[i];
        if (d.key != key) continue;
        d.execLine = std::max(0, line);
        m->applyMarks(d);
        if (line > 0) { m->active = (int)i; d.gotoLine = line; }
        return true;
    }
    return false;
}
bool ScriptIdeApp::CompletionOpen() const { return m->acOpen; }
const std::vector<CompletionItem>& ScriptIdeApp::CompletionList() const { return m->acItems; }
void ScriptIdeApp::Frame(float x, float y, float w, float h) { appdetail::FollowDesignColours(); m->frame(x, y, w, h); }
bool ScriptIdeApp::Save() { Impl::Doc* d = m->activeDoc(); return d && m->save(*d); }
bool ScriptIdeApp::SaveAll() { return m->saveAll(); }
void ScriptIdeApp::Close(const std::string& key) {
    for (std::size_t i = 0; i < m->docs.size(); ++i) if (m->docs[i]->key == key) { m->close((int)i); return; }
    const std::string p = Normal(key);   // a file's path as the caller wrote it
    for (std::size_t i = 0; i < m->docs.size(); ++i) if (m->docs[i]->key == p) { m->close((int)i); return; }
}
std::size_t ScriptIdeApp::FindInFiles(const std::string& needle, const FindOptions& options) {
    std::snprintf(m->findBuf, sizeof m->findBuf, "%s", needle.c_str());
    m->findOpt = options;
    m->panel = Impl::P_Find;
    return m->findInFiles(needle, options);
}
const std::vector<FileMatch>& ScriptIdeApp::FindResults() const { return m->findResults; }
bool ScriptIdeApp::OpenResult(std::size_t index) {
    if (index >= m->findResults.size()) return false;
    const FileMatch r = m->findResults[index];
    return m->openFile(r.file, r.match.line);
}
std::vector<HistoryVersion> ScriptIdeApp::HistoryOfActive() const {
    const Impl::Doc* d = m->activeDoc();
    return d && !d->path.empty() ? m->history.Versions(d->path) : std::vector<HistoryVersion>();
}
bool ScriptIdeApp::RestoreVersion(const HistoryVersion& v) { return m->restore(v); }
bool ScriptIdeApp::WantsQuit() const { return m->quit; }
std::string ScriptIdeApp::WindowTitle() const {
    std::string t;
    if (const Impl::Doc* d = m->activeDoc()) t = (m->dirty(*d) ? "*" : "") + d->label + " - ";
    if (!m->folder.empty()) t += fs::u8path(m->folder).filename().u8string() + " - ";
    return t + "Script Editor";
}
void ScriptIdeApp::SaveSettings() { m->saveSettings(); }
const std::string& ScriptIdeApp::Folder() const { return m->folder; }
const std::vector<std::string>& ScriptIdeApp::ProjectScripts() const { return m->scripts; }
std::vector<std::string> ScriptIdeApp::OpenFiles() const {
    std::vector<std::string> out;
    for (const auto& d : m->docs) out.push_back(d->path.empty() ? d->key : d->path);
    return out;
}
std::string ScriptIdeApp::ActiveKey() const { const Impl::Doc* d = m->activeDoc(); return d ? d->key : std::string(); }
std::string ScriptIdeApp::ActivePath() const { const Impl::Doc* d = m->activeDoc(); return d ? d->path : std::string(); }
std::string ScriptIdeApp::ActiveText() const { const Impl::Doc* d = m->activeDoc(); return d ? d->code.Edit().GetText() : std::string(); }
bool ScriptIdeApp::ActiveDirty() const { const Impl::Doc* d = m->activeDoc(); return d && m->dirty(*d); }
OkayUI::CodeEdit* ScriptIdeApp::ActiveEdit() { Impl::Doc* d = m->activeDoc(); return d ? &d->code.Edit() : nullptr; }
const std::vector<Diagnostic>& ScriptIdeApp::ActiveProblems() const {
    static const std::vector<Diagnostic> none;
    const Impl::Doc* d = m->activeDoc();
    return d ? d->problems : none;
}
void ScriptIdeApp::CheckActiveNow() { if (Impl::Doc* d = m->activeDoc()) m->check(*d); }
const std::string& ScriptIdeApp::Notice() const { return m->notice; }
AppSettings& ScriptIdeApp::Settings() { return m->settings; }
void ScriptIdeApp::ApplySettings() { for (auto& doc : m->docs) m->applyView(*doc); }
void ScriptIdeApp::SetUiScale(float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    scale = std::min(scale, 8.0f);
    if (scale == m->uiScale) return;
    m->uiScale = scale;
    for (auto& doc : m->docs) m->applyView(*doc);   // the code text at the new scale
}

} // namespace scriptide
