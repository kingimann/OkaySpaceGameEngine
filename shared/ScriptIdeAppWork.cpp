// Script Editor (ScriptIdeApp.hpp): the loading bars and the Debugger panel.
//
// Every bar counts real items: opening a large file counts the kilobytes read and then the lines whose colouring has been
// worked out (OkayUI::CodeEdit keeps each line's highlighter state, so warming them here is the work the first scroll would
// otherwise do in one go); indexing counts the project's script files read and parsed on a worker thread; Check All Scripts
// counts the files checked, one per step. The UI-thread work runs for Config::workBudgetMs per frame, so the window keeps
// drawing. Written for this project from general editor behaviour (rule 19a).
#include "ScriptIdeAppImpl.hpp"

namespace scriptide {

namespace {
constexpr std::size_t kReadPiece = 1024;   // one item of the read: 1 KB
constexpr std::size_t kReadPerFrame = 256;  // at most 256 KB a frame, so a large file always shows its bar for a few frames
}

bool ScriptIdeApp::Impl::startIndex() {
    if (folder.empty()) return false;
    if (indexBuilder.Busy()) { indexBuilder.Cancel(); indexBuilder.Wait(); }
    indexedScripts = scripts;
    indexStarted = std::chrono::steady_clock::now();
    return indexBuilder.Start(scripts);
}

bool ScriptIdeApp::Impl::startOpenLarge(const std::string& path, int line) {
    if (opening) cancelWork(opening->read ? opening->read->Progress().title : std::string());
    std::unique_ptr<OpenWork> w(new OpenWork());
    w->path = path;
    w->line = line;
    w->in.open(fs::u8path(path), std::ios::binary);
    if (!w->in) { notice = fs::u8path(path).filename().u8string() + " cannot be read."; return false; }
    std::error_code ec;
    const std::size_t size = (std::size_t)fs::file_size(fs::u8path(path), ec);
    w->text.reserve(size);
    const std::string name = fs::u8path(path).filename().u8string();
    OpenWork* raw = w.get();
    w->read.reset(new SlicedJob("Opening " + name, "KB", (size + kReadPiece - 1) / kReadPiece, [raw](std::size_t) {
        char buf[kReadPiece];
        raw->in.read(buf, (std::streamsize)sizeof buf);
        raw->text.append(buf, (std::size_t)raw->in.gcount());
    }));
    w->read->SetCurrent(name);
    opening = std::move(w);
    notice = "Opening " + name + "...";
    return true;
}

bool ScriptIdeApp::Impl::startCheckAll() {
    if (folder.empty() || checkAll) return false;
    checkList = scripts;
    projectProblems.clear();
    checkAll.reset(new SlicedJob("Checking project scripts", "files", checkList.size(), [this](std::size_t i) {
        const std::string& file = checkList[i];
        checkAll->SetCurrent(relative(file));
        std::string text;
        std::string language = EngineLanguageOf(file);
        bool open = false;
        for (const auto& d : docs)   // an open file is checked as it stands in its tab
            if (d->path == file) { text = d->code.Edit().GetText(); language = d->language; open = true; break; }
        if (!open) {
            bool ok = false;
            text = FileText(file, ok);
            if (!ok) return;
        }
        // a module file is compiled OkayScript: the script checker cannot read it (every line would be a "mistake"); an open one
        // has the compiler's own diagnostics, a closed one is checked when it is opened
        if (language == "okayscript" && DetectRunKind(language, text) == RunKind::Module) {
            for (const auto& d : docs)
                if (d->path == file && d->lspChecked && !d->problems.empty()) projectProblems[file] = d->problems;
            return;
        }
        std::vector<Diagnostic> p = cfg.check ? cfg.check(language, file, text) : CheckScript(language, text);
        if (cfg.moreProblems) p = cfg.moreProblems(language, file, text, std::move(p));
        if (!p.empty()) projectProblems[file] = std::move(p);
    }));
    checkAll->onFinished = [this] {
        int errors = 0, warnings = 0;
        for (const auto& kv : projectProblems)
            for (const Diagnostic& d : kv.second) (d.severity == 0 ? errors : warnings)++;
        notice = "Checked " + std::to_string(checkList.size()) + " scripts: " + std::to_string(errors) + " errors, " +
                 std::to_string(warnings) + " warnings in " + std::to_string(projectProblems.size()) + " files";
        panel = P_Problems;
    };
    return true;
}

void ScriptIdeApp::Impl::cancelWork(const std::string& title) {
    auto match = [&](const SlicedJob* j) { return j && (title.empty() || j->Progress().title == title); };
    if (opening) {
        if (match(opening->read.get()) && opening->read->Running()) {   // nothing was opened yet: forget it
            notice = "Stopped opening " + fs::u8path(opening->path).filename().u8string();
            opening.reset();
        } else if (match(opening->warm.get())) {   // the text is open; the colouring finishes as lines are drawn
            opening->warm->Cancel();
            opening.reset();
        }
    }
    if (match(checkAll.get())) {
        checkAll->Cancel();
        checkAll.reset();
        projectProblems.clear();
        notice = "Check All Scripts stopped";
    }
    if (indexBuilder.Busy() && (title.empty() || title == "Indexing scripts")) {
        indexBuilder.Cancel();
        indexBuilder.Wait();
        notice = "Indexing stopped (Go to Definition reads the files when asked)";
    }
}

void ScriptIdeApp::Impl::pumpWork(double budgetMs) {
    // the index: picked up when the worker is done; built again when the script list or a saved file changed it
    SymbolIndex built;
    if (indexBuilder.Poll(built)) { projectIndex = std::move(built); projectIndexReady = true; }
    if (!folder.empty() && !indexBuilder.Busy() && !indexBuilder.Cancelled() && indexedScripts != scripts) startIndex();

    if (opening) {
        OpenWork& w = *opening;
        if (w.read && w.read->Running()) w.read->Pump(budgetMs, kReadPerFrame);
        else if (w.read && !w.warm) {   // read: the tab opens now, its colouring is worked out next
            w.read.reset();
            if (w.text.find('\0') != std::string::npos) {
                notice = fs::u8path(w.path).filename().u8string() + " is not a text file.";
                opening.reset();
                return;
            }
            Doc& d = addDoc(w.path, w.path, fs::u8path(w.path).filename().u8string(), EngineLanguageOf(w.path), w.text, nullptr, w.line);
            recent.Push(w.path);
            if (history.Versions(w.path).empty()) history.Record(w.path, w.text, now(), "Opened");
            d.checkedVersion = d.code.Edit().Version();   // checked once its colouring is done (below), not in this frame
            w.key = d.key;
            w.text.clear();
            w.text.shrink_to_fit();
            UI::CodeEdit* e = &d.code.Edit();
            w.warm.reset(new SlicedJob("Colouring " + d.label, "lines", (std::size_t)e->LineCount(), [e](std::size_t i) {
                std::vector<UI::CodeToken> tokens;
                e->LineTokens((int)i, tokens);
            }));
            w.warm->SetCurrent(d.label);
        } else if (w.warm && w.warm->Running()) {
            Doc* doc = nullptr;
            for (auto& d : docs) if (d->key == w.key) doc = d.get();
            if (!doc) { opening.reset(); return; }   // its tab was closed meanwhile
            if (!w.warm->Pump(budgetMs)) { check(*doc); notice = "Opened " + doc->label; opening.reset(); }
        } else {
            opening.reset();
        }
    }
    if (checkAll) {
        checkAll->Pump(budgetMs);
        if (!checkAll->Running()) checkAll.reset();
    }
}

std::vector<WorkProgress> ScriptIdeApp::Impl::work() const {
    std::vector<WorkProgress> out;
    if (opening) {
        if (opening->read) out.push_back(opening->read->Progress());
        else if (opening->warm) out.push_back(opening->warm->Progress());
    }
    if (indexBuilder.Busy() && std::chrono::steady_clock::now() - indexStarted >= std::chrono::milliseconds(250)) {
        WorkProgress p;
        p.title = "Indexing scripts";
        p.unit = "files";
        p.done = indexBuilder.Done();
        p.total = indexBuilder.Total();
        out.push_back(p);
    }
    if (checkAll) out.push_back(checkAll->Progress());
    return out;
}

void ScriptIdeApp::Impl::drawWork(float X, float Y, float W, float H) {
    const std::string pre = cfg.idPrefix;
    UI::BareNextWindow();
    if (UI::Begin((pre + "_work").c_str(), X, Y, W, H)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + H), kStrip);
        dl->AddLine(UI::Vec2(X, Y), UI::Vec2(X + W, Y), kLine);
        const std::vector<WorkProgress> list = work();
        std::string cancel;
        float y = Y + 3;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const WorkProgress& p = list[i];
            const float labelW = std::min(260.0f, W * 0.3f), buttonW = 70.0f;
            dl->AddText(UI::Vec2(X + 10, y + 3), kText, Fit(p.title, labelW - 10).c_str());
            UI::SetCursorScreenPos(UI::Vec2(X + labelW, y));
            const std::string overlay = p.Text() + (p.current.empty() || p.title.find(p.current) != std::string::npos ? std::string() : "  " + p.current);
            UI::ProgressBar(p.Fraction(), UI::Vec2(std::max(40.0f, W - labelW - buttonW - 24), 20), overlay.c_str());
            if (p.cancellable) {
                UI::SetCursorScreenPos(UI::Vec2(X + W - buttonW - 10, y));
                if (UI::Button(("Cancel##work" + std::to_string(i)).c_str(), UI::Vec2(buttonW, 20))) cancel = p.title;
            }
            y += 28.0f;
        }
        if (!cancel.empty()) cancelWork(cancel);
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawDebugPanel(float X, float Y, float W, float H, bool modal) {
    const std::string pre = cfg.idPrefix;
    if (!cfg.debugView || !cfg.debug) { UI::TextDisabled("No debugger here: the editor's Script Editor debugs scripts during Play"); return; }
    const DebugView v = cfg.debugView();
    if (!v.stopped) {
        UI::TextDisabled("Running. Set a breakpoint (click the gutter or F9) and press Play; Pause stops at the next line.");
        UI::SameLine();
        if (UI::SmallButton("Pause##dbgp") && !modal) cfg.debug("pause");
    } else {
        std::string head = "Stopped (" + v.reason + ") at " + relative(v.file) + ":" + std::to_string(v.line);
        if (!v.message.empty()) head += "  " + v.message;
        UI::TextUnformatted(head.c_str());
        auto button = [&](const char* label, const char* cmd) { UI::SameLine(); if (UI::SmallButton(label) && !modal) cfg.debug(cmd); };
        button("Continue (F8)", "continue");
        button("Step Over (F10)", "step");
        button("Step Into (F11)", "into");
        button("Step Out (Shift+F11)", "out");
    }
    const float top = UI::GetCursorScreenPos().y + 2, colW = (W - 24) / 3.0f, colH = std::max(20.0f, Y + H - top - 4);
    UI::SetCursorScreenPos(UI::Vec2(X + 4, top));
    if (UI::BeginChild((pre + "_dbgstack").c_str(), colW, colH, true)) {
        UI::TextDisabled("Call stack");
        for (std::size_t i = 0; i < v.frames.size(); ++i) {
            const DebugFrameRow& f = v.frames[i];
            const std::string label = f.function + "  " + relative(f.file) + ":" + std::to_string(f.line) + "##fr" + std::to_string(i);
            if (UI::Selectable(label.c_str(), (int)i == v.frame) && !modal) {
                cfg.debug("frame " + std::to_string(i));
                if (!f.file.empty()) jumpTo(f.file, f.line);
            }
        }
    }
    UI::EndChild();
    UI::SetCursorScreenPos(UI::Vec2(X + 8 + colW, top));
    if (UI::BeginChild((pre + "_dbglocals").c_str(), colW, colH, true)) {
        UI::TextDisabled("Locals");
        for (const DebugVar& l : v.locals) UI::TextUnformatted((l.name + " = " + l.value + "   (" + l.type + ")").c_str());
    }
    UI::EndChild();
    UI::SetCursorScreenPos(UI::Vec2(X + 12 + 2 * colW, top));
    if (UI::BeginChild((pre + "_dbgwatch").c_str(), colW, colH, true)) {
        UI::TextDisabled("Watch");
        UI::SetNextItemWidth(colW - 70);
        const bool enter = UI::InputText(("##watchin" + pre).c_str(), watchBuf, (int)sizeof watchBuf, UI::InputText_EnterReturnsTrue);
        UI::SameLine();
        if ((UI::SmallButton("Add##watch") || enter) && watchBuf[0] && !modal) { cfg.debug(std::string("watch ") + watchBuf); watchBuf[0] = 0; }
        std::string drop;
        for (std::size_t i = 0; i < v.watches.size(); ++i) {
            const DebugVar& w = v.watches[i];
            if (UI::SmallButton(("x##wd" + std::to_string(i)).c_str()) && !modal) drop = w.name;
            UI::SameLine();
            UI::TextUnformatted((w.name + " = " + (w.type == "error" ? "(" + w.value + ")" : w.value)).c_str());
        }
        if (!drop.empty()) cfg.debug("unwatch " + drop);
    }
    UI::EndChild();
}

// ---- ScriptIdeApp ----------------------------------------------------------------------------------------------------------

std::vector<WorkProgress> ScriptIdeApp::Work() const { return m->work(); }
bool ScriptIdeApp::IndexProject() { return m->startIndex(); }
bool ScriptIdeApp::IndexReady() const { return m->projectIndexReady; }
WorkProgress ScriptIdeApp::IndexProgress() const {
    WorkProgress p;
    p.title = "Indexing scripts";
    p.unit = "files";
    p.done = m->indexBuilder.Done();
    p.total = m->indexBuilder.Total();
    p.finished = !m->indexBuilder.Busy() && !m->indexBuilder.Cancelled() && p.total > 0;
    p.cancelled = m->indexBuilder.Cancelled();
    return p;
}
bool ScriptIdeApp::CheckAllScripts() { return m->startCheckAll(); }
const std::map<std::string, std::vector<Diagnostic>>& ScriptIdeApp::ProjectProblems() const { return m->projectProblems; }
void ScriptIdeApp::CancelWork(const std::string& title) { m->cancelWork(title); }
bool ScriptIdeApp::PumpWork(double budgetMs) {
    m->pumpWork(budgetMs);
    return !m->work().empty();
}
void ScriptIdeApp::FinishWork() {
    m->indexBuilder.Wait();
    for (int guard = 0; guard < 10000000 && PumpWork(1000.0); ++guard) {}
    m->pumpWork(0.0);   // pick up the finished index
}

} // namespace scriptide
