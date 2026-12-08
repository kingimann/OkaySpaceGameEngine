// Script Editor (ScriptIdeApp.hpp): compiled OkayScript in the app. Programs and module files (ScriptIdeRunKinds.hpp) are checked,
// completed and explained by the compiler's own language server (`okayscript lsp`, ScriptIdeLanguageServer.hpp): it is started
// when the first such file is open, gets each file's text a moment after typing stops (and at once before a completion or hover
// question), and its answers are taken once a frame, so the window never waits for it. Game scripts keep the script VM's checks
// and the host's completion. With no compiler found the status line says so once, with where it looked, and programs fall back
// to the script checker (module files, which that checker cannot read, then show no checks).
//
// Written from general editor behaviour (errors under the code, a completion list, a word's tooltip) and the Language Server
// Protocol specification 3.17; no code, names or look from any other editor or client (rule 19a).
#include "ScriptIdeAppImpl.hpp"

namespace scriptide {

namespace {
double Clock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
bool IsWordChar(char c) { return std::isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80; }
} // namespace

bool ScriptIdeApp::Impl::compiledDoc(const Doc& d) const { return d.language == "okayscript" && IsCompiledKind(kindFor(d)); }

bool ScriptIdeApp::Impl::compiledChecks() const {
    if (!cfg.languageServer || !lsp) return false;
    const LanguageServerClient::State s = lsp->GetState();
    return s == LanguageServerClient::State::Off || s == LanguageServerClient::State::Starting || s == LanguageServerClient::State::Ready;
}

bool ScriptIdeApp::Impl::checkCompiled(Doc& d) {
    const bool module = kindFor(d) == RunKind::Module;
    if (!compiledChecks() && !module) return false;   // a program with no language server: the script checker, as before
    // the server's diagnostics for the text it was sent last (they come a moment after an edit); a module file without a server
    // shows none (the script checker does not read module files: it would call every line a mistake)
    d.problems = compiledChecks() ? d.lspProblems : std::vector<Diagnostic>();
    if (cfg.moreProblems) d.problems = cfg.moreProblems(d.language, d.path, d.code.Edit().GetText(), std::move(d.problems));
    showProblems(d);
    return true;
}

std::string ScriptIdeApp::Impl::uriFor(const Doc& d) const {
    if (!d.path.empty()) return lsp::FileUri(d.path);
    // a document with no file (a scene's script): a name in the project folder, so its imports are found from there; nothing is
    // written to it
    std::string name;
    for (char c : d.key) name += (std::isalnum((unsigned char)c) || c == '_') ? c : '_';
    std::error_code ec;
    const fs::path base = folder.empty() ? fs::temp_directory_path(ec) : fs::u8path(folder);
    return lsp::FileUri((base / (name + ".unsaved.okay")).generic_u8string());
}

void ScriptIdeApp::Impl::lspSync(Doc& d, bool now) {
    if (!lsp) return;
    const unsigned v = d.code.Edit().Version();
    if (!d.lspUri.empty() && v == d.lspSent) return;
    if (!d.lspUri.empty() && !now && UI::GetTime() - d.editedAt < 0.35) return;   // still typing: wait for a pause
    d.lspText = d.code.Edit().GetText();
    d.lspSent = v;
    if (d.lspUri.empty()) {
        d.lspUri = uriFor(d);
        lsp->Open(d.lspUri, d.lspText);
    } else {
        lsp->Change(d.lspUri, d.lspText);
    }
}

void ScriptIdeApp::Impl::pumpLanguageServer() {
    if (!cfg.languageServer) return;
    for (std::size_t i = 0; i < lspRetired.size();)   // servers put aside end on their own; only the finished ones are freed
        if (lspRetired[i]->Finished()) lspRetired.erase(lspRetired.begin() + (std::ptrdiff_t)i);
        else ++i;
    bool want = false;
    for (const auto& d : docs) if (compiledDoc(*d)) { want = true; break; }
    const double t = Clock();
    if (want && t >= lspNextLook) {   // look for the compiler now and then: it may be chosen on the Run page or installed meanwhile
        lspNextLook = t + 5.0;
        const CompilerLookup c = compiler();
        if (lsp && lsp->Program() != c.path) {   // another compiler (or none): this server is put aside
            lsp->RequestStop();
            lspRetired.push_back(std::move(lsp));
            for (auto& d : docs) { d->lspUri.clear(); d->lspSent = ~0u; d->lspProblems.clear(); d->lspChecked = false; }
            lspOpenUris.clear();
        }
        if (c.path.empty()) {
            std::string where;
            for (std::size_t i = 0; i < c.looked.size(); ++i) where += (i ? ", " : "") + c.looked[i];
            lspStatus = "No OkayScript compiler (okayscript) found, so programs and modules are not checked by it. Looked in: " + where;
            if (!lspMissingSaid) {   // once in the status line; the Run page keeps saying it
                lspMissingSaid = true;
                notice = "No OkayScript compiler found for checking programs and modules (looked in " + where +
                         "). Choose it on the Run page.";
                for (auto& d : docs) if (compiledDoc(*d)) check(*d);
            }
        } else if (!lsp) {
            LanguageServerClient::Options o;
            o.program = c.path;
            o.workDir = folder;
            lsp.reset(new LanguageServerClient());
            lsp->Start(o);
            lspMissingSaid = false;
            lspStatus = "Starting the OkayScript language server (" + c.path + ")";
        }
    }
    if (!lsp) return;

    // its answers
    for (LanguageServerClient::Event& e : lsp->Take()) {
        if (e.kind == LanguageServerClient::Event::Diagnostics) {
            for (auto& d : docs) {
                if (d->lspUri != e.uri) continue;
                d->lspProblems = lsp::DiagnosticsFrom(e.value, d->lspText, kindFor(*d) == RunKind::Module);
                d->lspChecked = true;
                check(*d);
            }
        } else if (e.kind == LanguageServerClient::Event::Response) {
            if (e.id == acRequest) takeCompletion(e.value);
            if (e.id == hoverRequest) {
                hoverRequest = 0;
                hoverText = lsp::HoverTextFrom(e.value);
                hoverDoc = hoverReqDoc;
                hoverWord = hoverReqWord;
            }
        } else {
            lspStatus = e.text;
            if (lsp->GetState() == LanguageServerClient::State::Failed) {
                notice = e.text + " (programs and modules get the script checker's checks for now)";
                for (auto& d : docs) if (compiledDoc(*d)) check(*d);
            }
        }
    }
    // the texts: every program and module, sent a moment after typing stops; files that are no longer one are closed
    std::set<std::string> live;
    for (auto& dp : docs) {
        Doc& d = *dp;
        if (compiledDoc(d)) {
            lspSync(d, false);
            live.insert(d.lspUri);
        } else if (!d.lspUri.empty()) {   // it became a game script (Run as, or its text): the script checker again
            d.lspUri.clear();
            d.lspSent = ~0u;
            d.lspProblems.clear();
            d.lspChecked = false;
            check(d);
        }
    }
    for (const std::string& u : lspOpenUris) if (!live.count(u)) lsp->Close(u);
    lspOpenUris.swap(live);
}

// ---- completion and hover ---------------------------------------------------------------------------------------------------

void ScriptIdeApp::Impl::askCompletion(Doc& d, int line0, int col, bool asked) {
    if (!lsp || lsp->GetState() != LanguageServerClient::State::Ready) return;
    lspSync(d, true);   // the server answers for the text as it is now
    acRequest = lsp->Request("textDocument/completion", d.lspUri, line0, lsp::Utf16Units(d.code.Edit().Line(line0), col));
    acReqKey = d.key;
    acReqLine = line0;
    acReqAsked = asked;
}

void ScriptIdeApp::Impl::takeCompletion(const okay::json::Value& result) {
    acRequest = 0;
    Doc* d = activeDoc();
    if (!d || d->key != acReqKey || d->code.Edit().Caret().line != acReqLine || !d->code.Edit().Focused()) return;
    int start = 0;
    const std::string prefix = wordBeforeCaret(*d, start);
    const std::string& line = d->code.Edit().Line(acReqLine);
    const bool member = start > 0 && start <= (int)line.size() && line[(std::size_t)start - 1] == '.';
    if (!acOpen && !acReqAsked && !member && prefix.size() < 2) return;   // closed meanwhile (Esc, or the word was deleted)
    std::vector<CompletionItem> items;
    for (const lsp::Completion& c : lsp::CompletionsFrom(result)) {
        if (!prefix.empty() && FuzzyScore(prefix, c.label) < 0) continue;   // typed on since it was asked
        if (c.label == prefix) continue;
        CompletionItem it;
        it.label = c.label;
        it.detail = c.detail;
        it.kind = c.kind;
        items.push_back(std::move(it));
    }
    if (items.empty()) return;   // nothing better than the list shown
    std::stable_sort(items.begin(), items.end(), [this](const CompletionItem& x, const CompletionItem& y) {
        const auto ix = taken.find(x.label), iy = taken.find(y.label);
        return (ix == taken.end() ? 0 : ix->second) > (iy == taken.end() ? 0 : iy->second);
    });
    acItems = std::move(items);
    acPrefix = prefix;
    acSel = 0;
    acOpen = true;
}

void ScriptIdeApp::Impl::hoverCompiled(Doc& d, bool modal) {
    UI::CodeEdit& e = d.code.Edit();
    const bool ready = lsp && compiledDoc(d) && lsp->GetState() == LanguageServerClient::State::Ready;
    if (!ready) {
        if (d.hoverOwned) { d.code.SetLanguage(wordsFor(d.language)); d.hoverOwned = false; }   // the language's own tooltips again
        return;
    }
    // the word's tooltip: the server's answer for it once it came, else the language's own doc (set every frame: the language
    // menu sets the widget's words again)
    const scripteditor::LanguageWords* words = &wordsFor(d.language);
    Impl* self = this;
    const std::string key = d.key;
    e.SetHoverInfo([self, key, words](const std::string& word) {
        if (self->hoverDoc == key && self->hoverWord == word && !self->hoverText.empty()) return self->hoverText;
        const auto it = words->docs.find(word);
        return it == words->docs.end() ? std::string() : it->second;
    });
    d.hoverOwned = true;
    if (modal) return;
    // ask once the pointer has rested on a word for a moment
    const UI::Vec2 mp = UI::GetMousePos();
    const UI::Rect v = e.ViewRect();
    if (!(mp.x >= v.x && mp.x < v.x + v.w && mp.y >= v.y && mp.y < v.y + v.h)) return;
    if (mp.x != hoverMx || mp.y != hoverMy) { hoverMx = mp.x; hoverMy = mp.y; hoverRestAt = UI::GetTime(); return; }
    if (UI::GetTime() - hoverRestAt < 0.3 || hoverRequest != 0) return;
    const UI::CodePos p = e.ScreenToPos(mp.x, mp.y);
    if (d.marks.count(p.line + 1)) return;   // the line's mistake is what its tooltip shows
    const std::string& line = e.Line(p.line);
    int a = std::min(std::max(p.col, 0), (int)line.size()), b = a;
    while (a > 0 && IsWordChar(line[(std::size_t)a - 1])) --a;
    while (b < (int)line.size() && IsWordChar(line[(std::size_t)b])) ++b;
    if (a == b) return;
    const std::string ask = d.key + "\n" + std::to_string(p.line) + "\n" + std::to_string(a) + "\n" + std::to_string(e.Version());
    if (ask == hoverAsked) return;
    lspSync(d, true);
    hoverAsked = ask;
    hoverReqDoc = d.key;
    hoverReqWord = line.substr((std::size_t)a, (std::size_t)(b - a));
    hoverRequest = lsp->Request("textDocument/hover", d.lspUri, p.line, lsp::Utf16Units(line, a));
}

// ---- Build, New OkayScript Program / Module ---------------------------------------------------------------------------------

bool ScriptIdeApp::Impl::buildActive() {
    Doc* d = activeDoc();
    if (!d) { notice = "Open a program or a module to build it"; return false; }
    if (proc) { notice = "A program is still running: press Stop first"; panel = P_Output; return false; }
    const RunKind k = kindFor(*d);
    if (k == RunKind::GameScript) {
        notice = "A game script is not built on its own: the engine runs it in the game (Run tries it in a test scene)";
        return false;
    }
    panel = P_Output;
    outputFollow = true;
    return runProgram(*d, k, CompilerAction::Build);
}

bool ScriptIdeApp::Impl::createCompiled(const std::string& typed, RunKind kind, std::string* outPath) {
    if (folder.empty()) { notice = "Open a folder first: the new file goes in its Assets/Scripts"; return false; }
    const std::string stem = ScriptStem(typed);
    const std::string path = DefaultScriptPath(folder, stem, "okayscript");
    std::error_code ec;
    const bool exists = fs::exists(fs::u8path(path), ec);
    if (!exists) {
        fs::create_directories(fs::u8path(path).parent_path(), ec);
        if (!WriteText(path, CompiledStarter(kind, ClassIdentifier(stem)))) { notice = "Could not write " + path; return false; }
        scan();
    }
    if (outPath) *outPath = path;
    const bool shown = openFile(path, 0);
    notice = (exists ? "Opened " : "Created ") + relative(path) + (kind == RunKind::Module ? " (an OkayScript module)" : " (an OkayScript program)");
    return shown;
}

void ScriptIdeApp::Impl::drawNewCompiled(float X, float Y, float W, float H) {
    const RunKind kind = (RunKind)newKind;
    float bx = 0, by = 0;
    const std::string stem = ScriptStem(newName);
    const std::string path = folder.empty() ? std::string() : DefaultScriptPath(folder, stem, "okayscript");
    std::error_code ec;
    const bool exists = !path.empty() && fs::exists(fs::u8path(path), ec);
    const float bh = okayscriptide::NewScriptDialogHeight(UI::GetTextLineHeight(), UI::GetFrameHeight(), (UI::GetFrameHeightWithSpacing() - UI::GetFrameHeight()),
                                                          false, exists, uiScale);
    if (beginDialog(cfg.idPrefix + "_newcompiled", X, Y, W, H, px(460.0f), bh, bx, by)) {
        UI::SetCursorScreenPos(UI::Vec2(bx, by));
        UI::TextUnformatted(kind == RunKind::Module ? "New OkayScript Module: code that programs import"
                                                    : "New OkayScript Program: compiled and run by okayscript");
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(6.0f)));
        UI::SetNextItemWidth(px(300.0f));
        if (newFocus) { UI::SetKeyboardFocusHere(); newFocus = false; }
        const bool enter = UI::InputText("Name##newcompiled", newName, (int)sizeof newName, UI::InputText_EnterReturnsTrue);
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y));
        UI::TextDisabled(Fit(kind == RunKind::Module ? "No main: Run checks it, Run > Build makes its object file"
                                                     : "Run (F5) builds it and runs it; Run > Build makes the program file", px(430.0f)).c_str());
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y));
        UI::TextDisabled(folder.empty() ? "Open a folder first" : ("Assets/Scripts/" + stem + ".okay").c_str());
        if (exists) { UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y)); UI::TextColored(226, 182, 76, "That file exists: it will be opened."); }
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(6.0f)));
        const bool create = UI::Button(exists ? "Open##newcompiled" : "Create##newcompiled") || enter;
        UI::SameLine();
        if (UI::Button("Cancel##newcompiled") || UI::IsKeyPressed(UI::KeyId_Escape, false)) newOpen = false;
        else if (create && !folder.empty()) {
            createCompiled(newName, kind, nullptr);
            newOpen = false;
        }
    }
    UI::End();
}

// ---- ScriptIdeApp ----------------------------------------------------------------------------------------------------------

bool ScriptIdeApp::BuildActive() { return m->buildActive(); }
std::string ScriptIdeApp::CompiledChecksStatus() const {
    if (!m->cfg.languageServer) return std::string();
    return m->lspStatus;
}
void ScriptIdeApp::PumpLanguageServer() { m->pumpLanguageServer(); }
void ScriptIdeApp::OpenNewScript(RunKind kind) {
    m->openNewScript();
    m->newKind = IsCompiledKind(kind) ? (int)kind : (int)RunKind::GameScript;
    if (IsCompiledKind(kind)) std::snprintf(m->newName, sizeof m->newName, "%s", kind == RunKind::Module ? "NewModule" : "NewProgram");
}
bool ScriptIdeApp::CreateCompiledFile(const std::string& typedName, RunKind kind, std::string* path) {
    if (!IsCompiledKind(kind)) { m->notice = "A program or a module: game scripts are made with New Script"; return false; }
    return m->createCompiled(typedName, kind, path);
}

} // namespace scriptide
