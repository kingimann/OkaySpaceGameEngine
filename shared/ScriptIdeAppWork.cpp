// Script Editor (ScriptIdeApp.hpp): the loading bars and the Debugger panel.
//
// Every bar counts real items: opening a large file counts the kilobytes read and then the lines whose colouring has been
// worked out (OkayUI::CodeEdit keeps each line's highlighter state, so warming them here is the work the first scroll would
// otherwise do in one go); indexing counts the project's script files read and parsed on a worker thread; Check All Scripts
// counts the files checked, one per step. The UI-thread work runs for Config::workBudgetMs per frame, so the window keeps
// drawing. The checks of a large file cannot be cut into items (the checker reads the whole text), so they run on a worker
// thread and a later frame takes what they found. Written for this project from general editor behaviour (rule 19a).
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
        notice = okayscriptide::CheckAllNotice((int)checkList.size(), errors, warnings, (int)projectProblems.size());   // "1 warning"
        panel = P_Problems;
    };
    return true;
}

// The checks of a tab, without holding the frame: a large file's (Config::largeFileBytes) on a worker thread, a small one's here
// and now. They are a parse, the lint and the API names over the whole text, more work than the rest of opening the file together,
// and used to hold one frame at the end of opening it (270 to 283 ms on a CI machine for 25 000 lines) and after every pause in typing.
void ScriptIdeApp::Impl::startCheck(Doc& d) {
    if (cfg.check || cfg.largeFileBytes == 0) { check(d); return; }   // a host's own checks may only be called on this thread
    if (checkCall.Busy()) { d.checkedVersion = ~0u; return; }         // asked again by frame() once the running one is taken
    std::string text = d.code.Edit().GetText();
    if (text.size() < cfg.largeFileBytes) { check(d); return; }
    if (compiledDoc(d) && checkCompiled(d)) return;   // the compiler's own checks (ScriptIdeAppCompiled.cpp)
    auto job = std::make_shared<FileCheck>();
    job->language = d.language;
    job->text = std::move(text);
    d.checkedVersion = d.code.Edit().Version();
    d.checking = checkRunning = job;
    checkCall.Start([job] { job->found = CheckScript(job->language, job->text); }, "script-check");   // no thread: runs here
}

// A finished check goes to the tab that asked for it, unless the tab was closed, edited or checked again meanwhile.
void ScriptIdeApp::Impl::collectCheck() {
    if (!checkCall.Collect()) return;
    const std::shared_ptr<FileCheck> job = std::move(checkRunning);
    checkRunning.reset();
    for (auto& d : docs) {
        if (d->checking != job) continue;
        d->checking.reset();
        if (d->checkedVersion != d->code.Edit().Version() || d->language != job->language) { d->checkedVersion = ~0u; return; }
        d->problems = std::move(job->found);
        if (cfg.moreProblems) d->problems = cfg.moreProblems(d->language, d->path, job->text, std::move(d->problems));
        showProblems(*d);
        return;
    }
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

    collectCheck();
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
            if (!w.warm->Pump(budgetMs)) { startCheck(*doc); notice = "Opened " + doc->label; opening.reset(); }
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
        // UI round 20 (okayscriptide::FitWorkRow): a row is a field's height and 6 px, the bar and the button a field's height, and
        // Cancel as wide as its text (they were 28, 20 and 70 px whatever the scale: at 150% the title touched the next row and
        // "Cancel" did not fit its button).
        const okayscriptide::WorkRowFit row = okayscriptide::FitWorkRow(W, UI::GetFrameHeight(), buttonW("Cancel"), uiScale);
        float y = Y + std::floor((row.rowH - row.itemH) * 0.5f);
        for (std::size_t i = 0; i < list.size(); ++i) {
            const WorkProgress& p = list[i];
            fittedText(X + px(10.0f), y + std::floor((row.itemH - UI::GetTextLineHeight()) * 0.5f), row.labelW - px(16.0f), kText, p.title);
            UI::SetCursorScreenPos(UI::Vec2(X + row.barX, y));
            const std::string overlay = p.Text() + (p.current.empty() || p.title.find(p.current) != std::string::npos ? std::string() : "  " + p.current);
            UI::ProgressBar(p.Fraction(), UI::Vec2(row.barW, row.itemH), overlay.c_str());
            if (p.cancellable) {
                UI::SetCursorScreenPos(UI::Vec2(X + row.cancelX, y));
                if (UI::Button(("Cancel##work" + std::to_string(i)).c_str(), UI::Vec2(buttonW("Cancel"), row.itemH))) cancel = p.title;
            }
            y += row.rowH;
        }
        if (!cancel.empty()) cancelWork(cancel);
    }
    UI::End();
}

void ScriptIdeApp::Impl::drawDebugPanel(float X, float Y, float W, float H, bool modal) {
    const std::string pre = cfg.idPrefix;
    if (!cfg.debugView || !cfg.debug) { UI::TextDisabled("No debugger here: the editor's Script Editor debugs scripts during Play"); return; }
    const DebugView v = cfg.debugView();
    // UI round 20: the buttons come first, at the left, where they stay whatever the message's length (the message was first and a
    // long one, or a narrow panel, pushed Continue and the step buttons off the edge just when they were needed). The buttons wrap
    // (FitFlow); the message follows them when it fits whole, or gets a line of its own, and shows whole in a tooltip when cut.
    struct HeadButton { const char* label; const char* cmd; const char* tip; };
    std::vector<HeadButton> buttons;
    std::string head;
    if (!v.stopped) {
        buttons.push_back({"Pause##dbgp", "pause", "Stop at the next line a script runs"});
        head = "Running. Set a breakpoint (click the gutter or F9) and press Play; Pause stops at the next line.";
    } else {
        buttons.push_back({"Continue (F8)", "continue", "Run on until the next breakpoint"});
        buttons.push_back({"Step Over (F10)", "step", "Run this line and stop at the next one"});
        buttons.push_back({"Step Into (F11)", "into", "Go into the function this line calls"});
        buttons.push_back({"Step Out (Shift+F11)", "out", "Run to the end of this function and stop where it was called"});
        head = "Stopped (" + v.reason + ") at " + relative(v.file) + ":" + std::to_string(v.line);
        if (!v.message.empty()) head += "  " + v.message;
    }
    const float left = X + px(8.0f), room = std::max(0.0f, W - px(16.0f)), gap = px(6.0f);
    const float lineH = UI::GetTextLineHeight(), buttonH = lineH + 6.0f, lineStep = buttonH + px(4.0f), y0 = UI::GetCursorScreenPos().y;
    std::vector<float> widths;
    for (const HeadButton& b : buttons) widths.push_back(smallButtonW(b.label));
    const okayscriptide::FlowFit flow = okayscriptide::FitFlow(widths, gap, 0.0f, room);
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        UI::SetCursorScreenPos(UI::Vec2(left + flow.x[i], y0 + lineStep * (float)flow.line[i]));
        if (UI::SmallButton(buttons[i].label) && !modal) cfg.debug(buttons[i].cmd);
        if (UI::IsItemHovered()) UI::SetTooltip("%s", buttons[i].tip);
    }
    const float headW = UI::CalcTextWidth(head.c_str()), afterX = flow.right + px(10.0f);
    const bool beside = headW <= room - afterX + 0.5f;   // whole beside the buttons, or on a line of its own where it has the panel's width
    const float headY = y0 + lineStep * (float)(flow.lines - 1 + (beside ? 0 : 1));
    fittedText(left + (beside ? afterX : 0.0f), headY + (beside ? 3.0f : 0.0f), beside ? room - afterX : room, v.stopped ? kText : kDim, head);
    const float top = headY + (beside ? lineStep : lineH + px(4.0f)) + 2;
    const float areaH = std::max(20.0f, Y + H - top - 4);
    // Call stack, Locals and Watch: side by side while each is at least 180 px wide (times the UI scale); in a narrower panel they
    // go under one another in an area that scrolls (okayscriptide::FitDebugColumns), instead of three slivers.
    const okayscriptide::DebugColumnsFit cols = okayscriptide::FitDebugColumns(W, areaH, px(180.0f), px(96.0f));
    auto stackBox = [&](float w, float h) {
        if (UI::BeginChild((pre + "_dbgstack").c_str(), w, h, true)) {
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
    };
    auto localsBox = [&](float w, float h) {
        if (UI::BeginChild((pre + "_dbglocals").c_str(), w, h, true)) {
            UI::TextDisabled("Locals");
            for (const DebugVar& l : v.locals) UI::TextUnformatted((l.name + " = " + l.value + "   (" + l.type + ")").c_str());
        }
        UI::EndChild();
    };
    auto watchBox = [&](float w, float h) {
        if (UI::BeginChild((pre + "_dbgwatch").c_str(), w, h, true)) {
            UI::TextDisabled("Watch");
            UI::SetNextItemWidth(std::max(px(60.0f), w - smallButtonW("Add") - px(28.0f)));   // the box's padding, the gap and the Add button
            const bool enter = UI::InputText(("##watchin" + pre).c_str(), watchBuf, (int)sizeof watchBuf, UI::InputText_EnterReturnsTrue);
            UI::SameLine();
            if ((UI::SmallButton("Add##watch") || enter) && watchBuf[0] && !modal) { cfg.debug(std::string("watch ") + watchBuf); watchBuf[0] = 0; }
            std::string drop;
            for (std::size_t i = 0; i < v.watches.size(); ++i) {
                const DebugVar& w2 = v.watches[i];
                if (UI::SmallButton(("x##wd" + std::to_string(i)).c_str()) && !modal) drop = w2.name;
                UI::SameLine();
                UI::TextUnformatted((w2.name + " = " + (w2.type == "error" ? "(" + w2.value + ")" : w2.value)).c_str());
            }
            if (!drop.empty()) cfg.debug("unwatch " + drop);
        }
        UI::EndChild();
    };
    if (cols.rows == 1) {   // as before
        UI::SetCursorScreenPos(UI::Vec2(X + 4, top));
        stackBox(cols.colW, cols.colH);
        UI::SetCursorScreenPos(UI::Vec2(X + 8 + cols.colW, top));
        localsBox(cols.colW, cols.colH);
        UI::SetCursorScreenPos(UI::Vec2(X + 12 + 2 * cols.colW, top));
        watchBox(cols.colW, cols.colH);
    } else {
        UI::SetCursorScreenPos(UI::Vec2(X + 4, top));
        if (UI::BeginChild((pre + "_dbgcols").c_str(), W - 8, areaH, false)) {
            stackBox(cols.colW, cols.colH);
            if (cols.perRow == 2) UI::SameLine(0.0f, cols.gap);
            localsBox(cols.colW, cols.colH);
            watchBox(cols.perRow == 2 ? cols.colW * 2.0f + cols.gap : cols.colW, cols.colH);
        }
        UI::EndChild();
    }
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
    m->checkCall.Wait();
    m->pumpWork(0.0);   // pick up the finished index and a large file's checks
}

} // namespace scriptide
