// Script Editor (ScriptIdeApp.hpp): Run. A game script runs in a sandbox scene (TestRunScript, as many frames as the Run page
// says) with its log lines caught; an OkayScript program is built and run by the native compiler (`okayscript run <file>`) or run
// on the script VM (`okayscript script <file>`) as a child process (shared/ChildProcess.hpp), its output read on a worker thread
// and shown while it comes in, in the Output panel; a line that names a file and line ("x.okay:4:16: error ...", a panic's
// "at main (x.okay:7:15)") opens it there. The toolbar's Run and Stop buttons and the "Run as" choice, kept per file.
//
// Written from general editor behaviour (a run button, an output pane whose error lines jump to the code) and the okayscript
// command's own documentation of its commands and messages (okayscript/native/src/Driver.cpp, okayscript/cli/main.cpp); no code,
// names or look from any other editor (rule 19a).
#include "ScriptIdeAppImpl.hpp"

#include "okay/Components/ScriptComponent.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Scene/Scene.hpp"

#include "OkayThreads.hpp"   // SleepMs (CLAUDE.md rule 21a: no <thread>)

namespace scriptide {

// ---- what does not need the app: RunKindName, DetectRunKind, FindOkayScriptCompiler, ParseOutputPlace and
// SplitRunArguments are in ScriptIdeRunKinds.cpp (unit tested without the engine) ---------------------------------------------------

TestRunResult TestRunScript(const std::string& language, const std::string& text, int frames, std::vector<std::string>* output,
                            const std::function<void(okay::ScriptComponent&)>& prepare) {
    frames = std::min(std::max(frames, 1), 36000);
    TestRunResult r;
    int errors = 0;
    // the engine's log lines while it runs (the script's print and log, its errors) are caught; the host's own sink still gets them
    const okay::Log::Sink before = okay::Log::sink;
    struct Restore { const okay::Log::Sink& was; ~Restore() { okay::Log::sink = was; } } restore{before};
    okay::Log::sink = [&](okay::Log::Level level, const std::string& msg) {
        if (level == okay::Log::Level::Error) ++errors;
        if (output) {
            std::string line = msg;
            if (line.rfind("[script] ", 0) == 0) line = line.substr(9);   // print's own mark
            if (level == okay::Log::Level::Error) line = "error: " + line;
            else if (level == okay::Log::Level::Warning) line = "warning: " + line;
            output->push_back(line);
        }
        if (before) before(level, msg);
    };
    try {
        okay::Scene sandbox;
        sandbox.physicsEnabled = false;
        okay::GameObject* go = sandbox.CreateGameObject("ScriptTest");
        auto* sc = go->AddComponent<okay::ScriptComponent>(language.empty() ? std::string("okayscript") : language);
        if (prepare) prepare(*sc);
        std::string error;
        if (!sc->LoadSource(text, &error)) { r.message = "Compile error: " + error; return r; }
        sandbox.Start();
        for (int i = 0; i < frames; ++i) sandbox.Update(1.0f / 60.0f);
        r.ok = errors == 0;
        r.message = "Test run OK: start() + " + std::to_string(frames) + " update() frames (sandbox).";
        if (errors) r.message = "Test run ended with " + std::to_string(errors) + (errors == 1 ? " error" : " errors") +
                                " in the log: start() + " + std::to_string(frames) + " update() frames (sandbox).";
    } catch (const std::exception& e) {
        r.message = std::string("Runtime error: ") + e.what();
    } catch (...) {
        r.message = "Runtime error during test run.";
    }
    return r;
}

// ---- the app's Run --------------------------------------------------------------------------------------------------------------

namespace {
std::string KeyOf(const std::string& keyOrPath) { return keyOrPath; }
std::string Seconds(double s) { char b[32]; std::snprintf(b, sizeof b, "%.2f s", s); return b; }
} // namespace

RunKind ScriptIdeApp::Impl::chosenKind(const std::string& keyOrPath) const {
    const auto it = settings.runKinds.find(KeyOf(keyOrPath));
    return it == settings.runKinds.end() ? RunKind::Auto : (RunKind)std::min(std::max(it->second, 0), kRunKindLast);
}

RunKind ScriptIdeApp::Impl::kindFor(const Doc& d) const {
    const RunKind k = chosenKind(d.path.empty() ? d.key : d.path);
    if (k != RunKind::Auto) return k;
    const unsigned v = d.code.Edit().Version();   // asked every frame (the language server, the toolbar): worked out once per edit
    if (d.kindVersion != v || d.kindLanguage != d.language) {
        d.kindDetected = DetectRunKind(d.language, d.code.Edit().GetText());
        d.kindVersion = v;
        d.kindLanguage = d.language;
    }
    return d.kindDetected;
}

void ScriptIdeApp::Impl::setKind(const Doc& d, RunKind k) {
    const std::string key = d.path.empty() ? d.key : d.path;
    if (k == RunKind::Auto) settings.runKinds.erase(key);
    else {
        settings.runKinds[key] = (int)k;
        while (settings.runKinds.size() > 200) settings.runKinds.erase(settings.runKinds.begin());
    }
    saveSettings();
}

CompilerLookup ScriptIdeApp::Impl::compiler() const {
    return FindOkayScriptCompiler(settings.okayscriptPath, cfg.exeFolder.empty() ? okayproc::ExecutableFolder() : cfg.exeFolder);
}

void ScriptIdeApp::Impl::addRunLine(RunRecord& r, int stream, const std::string& text) {
    RunOutputLine l;
    l.stream = stream;
    l.text = text;
    OutputPlace place;
    if (stream != 0 && ParseOutputPlace(text, place)) {
        std::error_code ec;
        fs::path p = fs::u8path(place.file);
        if (p.is_relative() && !runWorkDir.empty()) p = fs::u8path(runWorkDir) / p;
        std::string file = Normal(p.u8string());
        if (!runTemp.empty() && file == Normal(runTemp)) file = r.file;   // the temporary copy of a document: the document
        l.file = file;
        l.line = place.line;
        l.col = place.col;
    } else if (stream == 3) {   // a game script's message that says "line N": the script that ran
        const std::size_t at = text.find("line ");
        if (at != std::string::npos && at + 5 < text.size() && std::isdigit((unsigned char)text[at + 5])) {
            l.file = r.file;
            l.line = std::atoi(text.c_str() + at + 5);
        }
    }
    r.output.push_back(std::move(l));
    if (r.output.size() > 20000) r.output.erase(r.output.begin(), r.output.begin() + 2000);   // a program that never stops talking
}

bool ScriptIdeApp::Impl::runActive() {
    Doc* d = activeDoc();
    if (!d) { notice = "Open a script to run it"; return false; }
    if (proc) { notice = "A program is still running: press Stop first"; panel = P_Output; return false; }
    const RunKind k = kindFor(*d);
    panel = P_Output;
    outputFollow = true;
    return k == RunKind::GameScript ? runGameScript(*d) : runProgram(*d, k);
}

bool ScriptIdeApp::Impl::runGameScript(Doc& d) {
    RunRecord r;
    r.file = d.path.empty() ? d.key : d.path;
    r.label = d.label;
    r.kind = RunKind::GameScript;
    if (cfg.run) {   // the host runs it its own way
        addRunLine(r, 0, "Run " + d.label + " in " + (cfg.hostName.empty() ? std::string("the host") : cfg.hostName));
        notice = cfg.run(r.file);
        addRunLine(r, 0, notice);
        r.ok = true;
    } else {
        const int frames = std::min(std::max(settings.runFrames, 1), 36000);
        addRunLine(r, 0, "Run " + d.label + " as a game script: a sandbox scene, start() and " + std::to_string(frames) +
                         " update() frames of 1/60 s (" + Seconds(frames / 60.0) + " of game time)");
        std::vector<std::string> lines;
        const double t0 = runSeconds();
        const TestRunResult res = TestRunScript(d.language, d.code.Edit().GetText(), frames, &lines);
        r.seconds = runSeconds() - t0;
        for (const std::string& l : lines) addRunLine(r, 3, l);
        if (lines.empty()) addRunLine(r, 0, "(the script printed nothing)");
        addRunLine(r, res.ok ? 0 : 2, res.message + " Took " + Seconds(r.seconds) + ".");
        r.ok = res.ok;
        notice = res.message;
    }
    runs.insert(runs.begin(), std::move(r));
    if (runs.size() > 12) runs.pop_back();
    runShown = 0;
    outputToEnd = outputFollow;
    return runs.front().ok;
}

bool ScriptIdeApp::Impl::runProgram(Doc& d, RunKind kind, CompilerAction action) {
    if (kind == RunKind::Module && action == CompilerAction::Run) action = CompilerAction::Check;   // a module has no main to run
    const char* what = action == CompilerAction::Build ? "Build " : action == CompilerAction::Check ? "Check " : "Run ";
    RunRecord r;
    r.file = d.path.empty() ? d.key : d.path;
    r.label = d.label;
    r.kind = kind;
    auto fail = [&](const std::string& why) {
        addRunLine(r, 2, why);
        notice = why;
        runs.insert(runs.begin(), std::move(r));
        if (runs.size() > 12) runs.pop_back();
        runShown = 0;
        outputToEnd = outputFollow;
        return false;
    };
    const CompilerLookup c = compiler();
    if (c.path.empty()) {
        addRunLine(r, 0, what + d.label + " as " +
                         (kind == RunKind::Program ? "a program" : kind == RunKind::Module ? "a module" : "a script on the script VM") +
                         " needs the OkayScript compiler (okayscript), and it was not found. Looked in:");
        for (const std::string& p : c.looked) addRunLine(r, 0, "  " + p);
        addRunLine(r, 0, "Choose it on the sidebar's Run page (OkayScript compiler), or put okayscript next to this program.");
        return fail("No OkayScript compiler found (looked in " + std::to_string(c.looked.size()) + " places; see the Output panel)");
    }
    std::string file = d.path;
    if (file.empty()) {   // a document with no file of its own: a temporary copy is run
        std::error_code ec;
        const fs::path tmp = fs::temp_directory_path(ec) / ("okay_script_editor_run_" + std::to_string((long long)now()) + ".okay");
        if (ec || !WriteText(tmp.u8string(), d.code.Edit().GetText())) return fail("Could not write a temporary copy of " + d.label + " to run");
        runTemp = tmp.u8string();
        file = runTemp;
    } else if (dirty(d)) {
        if (!save(d)) return fail("Could not save " + d.label + " before running it");
    }
    std::string folderSetting = settings.runFolder;
    runWorkDir = !folderSetting.empty() ? folderSetting
                                        : (d.path.empty() ? (folder.empty() ? fs::u8path(file).parent_path().u8string() : folder)
                                                          : fs::u8path(file).parent_path().u8string());
    std::vector<std::string> argv = {c.path};
    for (const std::string& a : CompilerArguments(kind, action, file, SplitRunArguments(settings.runArgs))) argv.push_back(a);
    std::string shown = "> " + fs::u8path(c.path).filename().u8string();
    for (std::size_t i = 1; i < argv.size(); ++i) shown += " " + okayproc::QuoteWindowsArgument(i == 2 ? fs::u8path(argv[i]).filename().u8string() : argv[i]);
    addRunLine(r, 0, shown + "    (in the folder " + fs::u8path(runWorkDir).filename().u8string() + ")");
    proc.reset(new okayproc::ChildProcess());
    std::string why;
    if (!proc->Start(argv, runWorkDir, why)) {
        proc.reset();
        if (!runTemp.empty()) { std::error_code ec; fs::remove(fs::u8path(runTemp), ec); runTemp.clear(); }
        return fail("Could not start the OkayScript compiler: " + why);
    }
    runStarted = runSeconds();
    r.running = true;
    notice = action == CompilerAction::Build   ? "Building " + d.label + "  (Stop ends it)"
             : action == CompilerAction::Check ? "Checking " + d.label + " with the compiler"
                                               : std::string(kind == RunKind::Program ? "Running " : "Running on the script VM: ") + d.label + "  (Stop ends it)";
    runs.insert(runs.begin(), std::move(r));
    if (runs.size() > 12) runs.pop_back();
    runShown = 0;
    return true;
}

void ScriptIdeApp::Impl::finishRun(RunRecord& r) {
    r.running = false;
    r.seconds = std::max(0.0, runSeconds() - runStarted);
    r.exitCode = proc ? proc->ExitCode() : -1;
    r.stopped = proc && proc->Stopped();
    r.ok = !r.stopped && r.exitCode == 0;
    std::string end = r.stopped ? "Stopped after " + Seconds(r.seconds)
                                : "Ended with exit code " + std::to_string(r.exitCode) + " after " + Seconds(r.seconds);
    if (!r.stopped && r.exitCode == 2) end += " (the code has a mistake: click a red line to go to it)";
    addRunLine(r, (r.ok || r.stopped) ? 0 : 2, end);   // a stop asked for is not an error
    notice = r.label + ": " + end;
    outputToEnd = outputFollow;   // the last lines and the "Ended" line show, however the lines and the frames fell
    proc.reset();
    if (!runTemp.empty()) { std::error_code ec; fs::remove(fs::u8path(runTemp), ec); runTemp.clear(); }
}

bool ScriptIdeApp::Impl::pumpRun() {
    if (!proc) return false;
    RunRecord* r = runs.empty() ? nullptr : &runs.front();
    for (const okayproc::OutputLine& l : proc->Take()) if (r) addRunLine(*r, l.stream, l.text);
    if (proc->Running()) return true;
    proc->Wait(1000);   // joins the worker
    for (const okayproc::OutputLine& l : proc->Take()) if (r) addRunLine(*r, l.stream, l.text);
    if (r) finishRun(*r);
    else proc.reset();
    return false;
}

void ScriptIdeApp::Impl::stopRun() {
    if (!proc) return;
    proc->Stop();
    pumpRun();
}

bool ScriptIdeApp::Impl::openOutputLine(const RunOutputLine& l) {
    if (l.file.empty() || l.line <= 0) return false;
    if (!jumpTo(l.file, l.line)) return false;
    if (l.col > 0)
        if (Doc* d = activeDoc()) {
            d->gotoLine = 0;
            UI::CodeEdit& e = d->code.Edit();
            e.GoToLine(l.line - 1);
            e.SetCaret(UI::CodePos{l.line - 1, std::max(0, l.col - 1)});
            e.Focus();
        }
    return true;
}

void ScriptIdeApp::Impl::loadRunBufs() {
    if (runBufsLoaded) return;
    runBufsLoaded = true;
    std::snprintf(runArgsBuf, sizeof runArgsBuf, "%s", settings.runArgs.c_str());
    std::snprintf(runFolderBuf, sizeof runFolderBuf, "%s", settings.runFolder.c_str());
    std::snprintf(compilerBuf, sizeof compilerBuf, "%s", settings.okayscriptPath.c_str());
}

// ---- drawing: the toolbar in the menu row, the Output panel, the Run page --------------------------------------------------------

// What the Run as list shows for a file: the kind chosen for it, or "Auto: " and the kind its text was taken for.
std::string ScriptIdeApp::Impl::runAsPreview(const Doc& d) const {
    const RunKind chosen = chosenKind(d.path.empty() ? d.key : d.path);
    return chosen == RunKind::Auto ? std::string("Auto: ") + RunKindName(kindFor(d)) : RunKindName(chosen);
}

void ScriptIdeApp::Impl::drawRunToolbar(float X, float Y, float W, float h, bool modal) {
    Doc* d = activeDoc();
    const auto& dl = UI::GetWindowDrawList();
    const float bh = h - px(6), by = Y + px(3);
    float x = X + W - px(8);
    // Stop: a square, red while something runs
    const float sw = sz.stopW;
    x -= sw;
    UI::SetCursorScreenPos(UI::Vec2(x, by));
    UI::BeginDisabled(!proc);
    const bool stop = UI::Button("##runstop", UI::Vec2(sw, bh));
    UI::EndDisabled();
    if (UI::IsItemHovered()) UI::SetTooltip("Stop the running program");
    {
        const float cx = x + sw * 0.5f, cy = by + bh * 0.5f, s = 5.0f * sz.iconScale;
        dl->AddRectFilled(UI::Vec2(cx - s, cy - s), UI::Vec2(cx + s, cy + s), proc ? kError : kDim, 1.0f);
    }
    // Run: a triangle and the word, green
    const float rw = sz.runW;
    x -= rw + px(4);
    UI::SetCursorScreenPos(UI::Vec2(x, by));
    UI::BeginDisabled(!d || proc != nullptr);
    const bool runNow = UI::Button("##runplay", UI::Vec2(rw, bh));
    UI::EndDisabled();
    const RunKind shownKind = d ? kindFor(*d) : RunKind::GameScript;
    if (UI::IsItemHovered())
        UI::SetTooltip("%s", shownKind == RunKind::Module ? "Check the shown module with the OkayScript compiler (F5): it has no main, so it does not run"
                                                          : "Run the shown script (F5)");
    {
        const float k = sz.iconScale, cx = x + px(14), cy = by + bh * 0.5f;
        const UI::Color32 green = (d && !proc) ? kAdd : kDim;
        dl->AddTriangleFilled(UI::Vec2(cx - 4 * k, cy - 6 * k), UI::Vec2(cx - 4 * k, cy + 6 * k), UI::Vec2(cx + 6 * k, cy), green);
        dl->AddText(UI::Vec2(cx + px(12), cy - UI::GetTextLineHeight() * 0.5f), (d && !proc) ? kText : kDim, RunVerb(shownKind));
    }
    // Run as: Auto / Game script / Program / Script VM, for the shown file
    // as wide as its text in a wide row; without "Run as: " and narrower in a narrow one; left out before Run and Stop are (runFit)
    const float cw = runFit.runAsW;
    x -= cw + px(6);
    if (d && runFit.runAs) {
        const RunKind chosen = chosenKind(d->path.empty() ? d->key : d->path);
        const RunKind meant = kindFor(*d);
        const std::string preview = runAsPreview(*d);
        UI::SetCursorScreenPos(UI::Vec2(x, by + (bh - UI::GetFrameHeight()) * 0.5f));
        UI::SetNextItemWidth(cw);
        if (UI::BeginCombo("##runas", ((runFit.prefix ? "Run as: " : "") + preview).c_str())) {
            for (int k = 0; k <= kRunKindLast; ++k) {
                std::string label = RunKindName((RunKind)k);
                if (k == 0) label += " (" + std::string(RunKindName(DetectRunKind(d->language, d->code.Edit().GetText()))) + " here)";
                if (UI::Selectable((label + "##rk" + std::to_string(k)).c_str(), (int)chosen == k) && !modal) { setKind(*d, (RunKind)k); UI::CloseCurrentPopup(); }
                if (UI::IsItemHovered()) UI::SetTooltip("%s", RunKindHelp((RunKind)k));
            }
            UI::EndCombo();
        }
        if (UI::IsItemHovered())
            UI::SetTooltip("What kind of file this is, and so how Run runs it (kept for this file): %s", RunKindHelp(meant));
    }
    if (modal) return;
    if (stop) stopRun();
    if (runNow) runActive();
}

void ScriptIdeApp::Impl::drawOutputPanel(float X, float Y, float W, float H, bool modal) {
    const std::string pre = cfg.idPrefix;
    if (runShown < 0 || runShown >= (int)runs.size()) runShown = 0;
    const RunRecord* r = runs.empty() ? nullptr : &runs[(std::size_t)runShown];
    std::string head = "Output";
    if (r) {
        head += ": " + r->label + " (" + RunKindName(r->kind) + ")";
        if (r->running) head += "  running...";
        else if (r->stopped) head += "  stopped";
        else if (r->kind != RunKind::GameScript) head += "  exit code " + std::to_string(r->exitCode);
    }
    // UI round 20: the head line has the room its three buttons leave (measured; it kept a fixed 260 px for them whatever the scale).
    const float gap = px(8.0f), buttonsW = smallButtonW("Run (F5)") + smallButtonW("Stop") + smallButtonW("Clear") + gap * 3.0f;
    const std::string headShown = Fit(head, std::max(px(60.0f), W - px(16.0f) - buttonsW));
    UI::TextUnformatted(headShown.c_str());
    if (headShown != head && UI::IsItemHovered()) UI::SetTooltip("%s", TipLines(head).c_str());
    UI::SameLine(0.0f, gap);
    UI::BeginDisabled(!activeDoc() || proc != nullptr);
    if (UI::SmallButton("Run (F5)##outrun") && !modal) runActive();
    UI::EndDisabled();
    UI::SameLine(0.0f, gap);
    UI::BeginDisabled(!proc);
    if (UI::SmallButton("Stop##outstop") && !modal) stopRun();
    UI::EndDisabled();
    UI::SameLine(0.0f, gap);
    UI::BeginDisabled(runs.empty() || proc != nullptr);
    if (UI::SmallButton("Clear##outclear") && !modal) { runs.clear(); runShown = 0; }
    UI::EndDisabled();
    r = runs.empty() ? nullptr : &runs[(std::size_t)std::min(runShown, (int)runs.size() - 1)];
    UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
    if (UI::BeginChild((pre + "_outlist").c_str(), W - 8, std::max(20.0f, Y + H - UI::GetCursorScreenPos().y - 4), false)) {
        if (!r) UI::TextDisabled("Nothing has run yet. Press Run (F5) or the Run button at the top right.");
        int pick = -1;
        if (r) {
            // UI round 20: the lines are a log, each a text line and 2 px (they took a field's height and the full item spacing,
            // about 39 px, so the panel showed three lines of a program's output). After the group 3 pictures: a line longer than
            // the list wraps onto more rows (BreakOutputLine; it was cut at the list's edge, "...or put oka"), every character kept.
            const auto& dl = UI::GetWindowDrawList();
            const float lineH = UI::GetTextLineHeight(), listW = UI::GetContentRegionAvail().x, rowGap = 2.0f;
            const float room = std::max(px(40.0f), listW - 4.0f);
            auto measure = [](const std::string& t) { return UI::CalcTextWidth(t.c_str()); };
            if (outputRowsRun != r || outputRowsWidth != room || outputRows.size() > r->output.size()) {
                outputRows.clear(); outputRowsRun = r; outputRowsWidth = room;
            }
            for (std::size_t i = 0; i < r->output.size(); ++i) {   // new lines, and a line that is not the one counted (a cut list)
                const std::string& t = r->output[i].text;
                if (i < outputRows.size() && outputRows[i].length == t.size()) continue;
                const OutputRows rows{t.size(), (int)okayscriptide::BreakOutputLine(t, room, measure).size()};
                if (i < outputRows.size()) outputRows[i] = rows; else outputRows.push_back(rows);
            }
            UI::PushStyleVar(UI::StyleVar_ItemSpacing, UI::Vec2(px(8.0f), rowGap));
            UI::PushStyleVar(UI::StyleVar_TextRowHeight, lineH);
            for (std::size_t i = 0; i < r->output.size(); ++i) {
                const RunOutputLine& l = r->output[i];
                const int n = std::max(1, outputRows[i].rows);
                const float h = lineH * (float)n + rowGap * (float)(n - 1);
                if (!UI::IsRectVisible(UI::Vec2(std::max(1.0f, listW), h))) { UI::Dummy(1.0f, h); continue; }   // off screen: its room only
                const std::vector<std::string> pieces = n == 1 ? std::vector<std::string>{l.text} : okayscriptide::BreakOutputLine(l.text, room, measure);
                const UI::Color32 col = l.stream == 2 ? kError : l.stream == 0 ? kDim : l.stream == 3 ? Rgb(206, 214, 160) : kText;
                if (!l.file.empty()) {
                    if (UI::Selectable(("##ol" + std::to_string(i)).c_str(), false, 0u, UI::Vec2(0.0f, h)) && !modal) pick = (int)i;
                    const UI::Rect ir = UI::GetItemRect();
                    const bool hovered = UI::IsItemHovered();
                    dl->PushClipRect(UI::Vec2(ir.x, ir.y), UI::Vec2(ir.x + ir.w, ir.y + ir.h + 2.0f), true);
                    for (std::size_t k = 0; k < pieces.size(); ++k) {
                        const float y = ir.y + (lineH + rowGap) * (float)k;
                        dl->AddText(UI::Vec2(ir.x + 2, y), col, pieces[k].c_str());
                        if (hovered) {   // underlined: a click goes to the place
                            const float shownW = std::min(UI::CalcTextWidth(pieces[k].c_str()), ir.w - 4.0f);
                            dl->AddLine(UI::Vec2(ir.x + 2, y + lineH - 1), UI::Vec2(ir.x + 2 + shownW, y + lineH - 1), col, 1.0f);
                        }
                    }
                    if (hovered) UI::SetTooltip("Go to %s:%d", fs::u8path(l.file).filename().u8string().c_str(), l.line);
                    dl->PopClipRect();
                } else {
                    for (const std::string& piece : pieces)
                        UI::TextColored((int)((col >> 0) & 255), (int)((col >> 8) & 255), (int)((col >> 16) & 255), piece.empty() ? " " : piece.c_str());
                }
            }
            UI::PopStyleVar(2);
            // keep the end in view while lines come in, unless the person scrolled up; when a run ends (or ended between two
            // frames) the list goes to its end once, so what is shown does not depend on how the lines and the frames fell
            if (UI::GetScrollY() < UI::GetScrollMaxY() - 4) { if (r->running && !outputToEnd) outputFollow = false; }
            else outputFollow = true;
            if ((r->running || outputToEnd) && outputFollow) UI::SetScrollY(1e9f);
            if (!r->running) outputToEnd = false;
        }
        if (pick >= 0 && r) { const RunOutputLine l = r->output[(std::size_t)pick]; openOutputLine(l); }
    }
    UI::EndChild();
}

// UI round 21: the sidebar's Run page. It was drawn straight into the sidebar: with its four fields the compiler's "Found" line and
// the whole Recent runs list were under the bottom of a 560 px window and could not be reached; Build was drawn after Run and Stop
// on one line and fell outside the page; "Game script: frames to ru" and "Auto (Program he" were cut with no tooltip. Now the page
// is one area that scrolls; the buttons wrap (okayscriptide::FitFlow); the labels are short, with the explanation under the
// pointer; and a field that the shown file's kind does not use is greyed, not hidden, so the page does not jump and nothing
// changes in what a run is given.
void ScriptIdeApp::Impl::drawRunPage(float X, float Y, float W, float H, bool modal) {
    loadRunBufs();
    Doc* d = activeDoc();
    // the area is the whole page, so its scroll bar is at the sidebar's edge and the fields keep nearly the width they had
    UI::SetCursorScreenPos(UI::Vec2(X, Y));
    if (UI::BeginChild((cfg.idPrefix + "_runpage").c_str(), std::max(20.0f, W - 1), std::max(20.0f, H), false)) {
        const float left = X + 8;
        // the fields end where the area's content ends: the room kept for its scroll bar is after that
        const float fieldW = std::max(1.0f, UI::GetCursorScreenPos().x + UI::GetContentRegionAvail().x - left);
        auto at = [&](float dy) { UI::SetCursorScreenPos(UI::Vec2(left, UI::GetCursorScreenPos().y + dy)); };
        // a field's label: short, dim, with what it means under the pointer
        auto label = [&](const char* text, const char* tip) {
            at(4);
            const std::string shown = Fit(text, fieldW);
            UI::TextDisabled(shown.c_str());
            // a tooltip does not wrap by itself: lines of 60 letters, so it stays inside a narrow window at 150% too
            if (UI::IsItemHovered()) UI::SetTooltip("%s", TipLines(shown == text ? std::string(tip) : std::string(text) + "\n" + tip, 60).c_str());
        };
        const RunKind kind = d ? kindFor(*d) : RunKind::Auto;
        // which of the fields this file's kind uses (all of them while no file is shown: they are settings for every file)
        const bool usesFrames = !d || kind == RunKind::GameScript;
        const bool usesArgs = !d || kind == RunKind::Program || kind == RunKind::ScriptVm;
        const bool usesCompiler = !d || kind != RunKind::GameScript;
        const std::string kindWord = d ? RunKindName(kind) : std::string();
        auto notUsed = [&](const char* who) {   // under the pointer on a greyed field: why, and what to do
            if (UI::IsItemHovered())
                UI::SetTooltip("%s", TipLines(std::string("Only ") + who + " use this. This file runs as: " + kindWord + ". Change Run as above to use it.", 60).c_str());
        };
        at(0);
        if (d) {
            fittedLine("Run " + d->label, fieldW, d->path.empty() ? std::string() : relative(d->path));
            const RunKind chosen = chosenKind(d->path.empty() ? d->key : d->path);
            int k = (int)chosen;
            // "Auto: Program", the words the Run toolbar's list uses (it was "Auto (Program here)", cut to "Auto (Program he")
            const std::string autoLabel = std::string("Auto: ") + RunKindName(DetectRunKind(d->language, d->code.Edit().GetText()));
            const char* items[kRunKindLast + 1] = {autoLabel.c_str(), "Game script", "Program", "Script VM", "Module"};
            label("Run as", "What kind of file this is, and so how Run runs it. Auto works it out from the text.");
            at(0);
            UI::SetNextItemWidth(fieldW);
            const std::string chosenName = items[std::min(std::max(k, 0), kRunKindLast)];   // before the list changes k
            if (UI::Combo("##runaspage", items, kRunKindLast + 1, &k) && !modal) setKind(*d, (RunKind)k);
            // the choice's whole name too: the list cuts it in a narrow sidebar ("Auto: Game")
            if (UI::IsItemHovered()) UI::SetTooltip("%s", TipLines(chosenName + ". " + RunKindHelp(kindFor(*d)), 60).c_str());
        } else {
            fittedLine("Open a script to run it", fieldW, std::string(), true);
        }
        {   // Run, Stop and (for a program or a module) Build: on one line while they fit, wrapping when they do not
            const std::string runLabel = std::string(RunVerb(d ? kind : RunKind::GameScript)) + " (F5)##runpage";
            const bool build = d && d->language == "okayscript" && kind != RunKind::GameScript;   // a program or module: made into a file
            std::vector<float> widths = {buttonW(runLabel.c_str()), buttonW("Stop##runpage")};
            if (build) widths.push_back(buttonW("Build##runpage"));
            const okayscriptide::FlowFit flow = okayscriptide::FitFlow(widths, px(4.0f), 0.0f, fieldW);   // 4 px apart, as Run and Stop are in the toolbar
            const float top = UI::GetCursorScreenPos().y + 4, step = UI::GetFrameHeight() + px(4.0f);
            auto place = [&](std::size_t i) { UI::SetCursorScreenPos(UI::Vec2(left + flow.x[i], top + step * (float)flow.line[i])); };
            place(0);
            UI::BeginDisabled(!d || proc != nullptr);
            if (UI::Button(runLabel.c_str()) && !modal) runActive();
            UI::EndDisabled();
            place(1);
            UI::BeginDisabled(!proc);
            if (UI::Button("Stop##runpage") && !modal) stopRun();
            UI::EndDisabled();
            if (UI::IsItemHovered()) UI::SetTooltip("Stop the program that is running");
            if (build) {
                place(2);
                UI::BeginDisabled(proc != nullptr);
                if (UI::Button("Build##runpage") && !modal) buildActive();
                UI::EndDisabled();
                if (UI::IsItemHovered())
                    UI::SetTooltip("%s", kind == RunKind::Module ? "Make this module's object file (okayscript build --emit obj)"
                                                                 : "Make this program into a program file (okayscript build)");
            }
            UI::SetCursorScreenPos(UI::Vec2(left, top + step * (float)flow.lines));
        }

        label("Frames to run", "How many frames a game script's test run plays. 60 frames are one second of the game.");
        at(0);
        UI::SetNextItemWidth(fieldW);
        int frames = settings.runFrames;
        UI::BeginDisabled(!usesFrames);
        if (UI::InputInt("##runframes", &frames, 60) && !modal) { settings.runFrames = std::min(std::max(frames, 1), 36000); saveSettings(); }
        UI::EndDisabled();
        if (!usesFrames) notUsed("game scripts");
        label("Arguments", "The words given to a program when it runs, with spaces between them. \"Two words\" in double quotes stay together.");
        at(0);
        UI::SetNextItemWidth(fieldW);
        UI::BeginDisabled(!usesArgs);
        if (UI::InputTextWithHint("##runargs", "none", runArgsBuf, (int)sizeof runArgsBuf) && !modal) { settings.runArgs = runArgsBuf; saveSettings(); }
        UI::EndDisabled();
        if (!usesArgs) notUsed("programs");
        label("Run in folder", "The folder a program or a module is run in (its working folder). Empty: the file's own folder.");
        at(0);
        UI::SetNextItemWidth(fieldW);
        UI::BeginDisabled(!usesCompiler);
        if (UI::InputTextWithHint("##runfolder", "the file's folder", runFolderBuf, (int)sizeof runFolderBuf) && !modal) { settings.runFolder = runFolderBuf; saveSettings(); }
        UI::EndDisabled();
        if (!usesCompiler) notUsed("programs and modules");
        label("OkayScript compiler", "Where the okayscript program that builds programs and modules is. Empty: it is looked for by itself.");
        at(0);
        UI::SetNextItemWidth(fieldW);
        if (UI::InputTextWithHint("##runcompiler", "found by itself", compilerBuf, (int)sizeof compilerBuf) && !modal) { settings.okayscriptPath = compilerBuf; saveSettings(); }
        {
            const CompilerLookup c = compiler();
            at(2);
            const fs::path cp = fs::u8path(c.path);
            if (!c.path.empty()) UI::TextDisabled(Fit("Found: " + (cp.parent_path().filename() / cp.filename()).generic_u8string(), fieldW).c_str());
            else UI::TextColored(232, 102, 92, Fit("Not found (" + std::to_string(c.looked.size()) + " places looked in)", fieldW).c_str());
            if (UI::IsItemHovered() && !c.path.empty()) UI::SetTooltip("%s", c.path.c_str());
            else if (UI::IsItemHovered()) {
                std::string all;
                for (const std::string& p : c.looked) all += p + "\n";
                UI::SetTooltip("%s", all.c_str());
            }
            // who checks programs and modules now (the compiler's language server), once such a file was open
            if (cfg.languageServer && !lspStatus.empty()) {
                at(2);
                const bool ok = lsp && lsp->GetState() == LanguageServerClient::State::Ready;
                const std::string line = ok ? "Programs and modules: checked by the compiler" : lspStatus;
                if (ok) UI::TextDisabled(Fit(line, fieldW).c_str());
                else UI::TextColored(226, 182, 76, Fit(line, fieldW).c_str());
                if (UI::IsItemHovered()) UI::SetTooltip("%s", TipLines(ok && Fit(line, fieldW) != line ? line + "\n" + lspStatus : lspStatus).c_str());
            }
        }
        label("Recent runs", "What was run, the newest first. Click one to show its output.");
        if (runs.empty()) { at(0); UI::TextDisabled("None yet"); }
        for (std::size_t i = 0; i < runs.size(); ++i) {
            const RunRecord& r = runs[i];
            const std::string state = r.running ? "running" : r.stopped ? "stopped" : r.ok ? "ok" : (r.kind == RunKind::GameScript ? "error" : "exit " + std::to_string(r.exitCode));
            const std::string whole = r.label + "  " + RunKindName(r.kind) + "  " + state;
            // the file and how it ended always show; the kind is left out when the row is too narrow for all three
            std::string shown = whole;
            if (UI::CalcTextWidth(whole.c_str()) > fieldW - px(12.0f)) {
                const float stateW = UI::CalcTextWidth(("  " + state).c_str());
                shown = Fit(r.label, std::max(0.0f, fieldW - px(12.0f) - stateW)) + "  " + state;
            }
            at(0);
            if (UI::Selectable((shown + "##run" + std::to_string(i)).c_str(), (int)i == runShown && panel == P_Output, 0u, UI::Vec2(fieldW, 0.0f)) && !modal) { runShown = (int)i; panel = P_Output; }
            if (UI::IsItemHovered()) UI::SetTooltip("%s\nClick: show its output", TipLines(whole).c_str());
        }
        at(4);
        UI::Dummy(UI::Vec2(1.0f, 1.0f));
        runPageScrollMax = UI::GetScrollMaxY();
    }
    UI::EndChild();
}

// ---- ScriptIdeApp ------------------------------------------------------------------------------------------------------------

bool ScriptIdeApp::RunActive() { return m->runActive(); }
void ScriptIdeApp::StopRun() { m->stopRun(); }
bool ScriptIdeApp::RunRunning() const { return m->proc != nullptr; }
bool ScriptIdeApp::PumpRun() { return m->pumpRun(); }
bool ScriptIdeApp::WaitRun(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (m->pumpRun()) {
        if (std::chrono::steady_clock::now() >= until) return false;
        okay::thr::SleepMs(5);
    }
    return true;
}
const std::vector<RunOutputLine>& ScriptIdeApp::RunOutput() const {
    static const std::vector<RunOutputLine> none;
    if (m->runs.empty()) return none;
    return m->runs[(std::size_t)std::min(std::max(m->runShown, 0), (int)m->runs.size() - 1)].output;
}
bool ScriptIdeApp::OpenOutputLine(std::size_t index) {
    const std::vector<RunOutputLine>& out = RunOutput();
    if (index >= out.size()) return false;
    const RunOutputLine l = out[index];
    return m->openOutputLine(l);
}
const std::vector<RunRecord>& ScriptIdeApp::RecentRuns() const { return m->runs; }
RunKind ScriptIdeApp::RunKindChosen(const std::string& key) const {
    const Impl::Doc* d = m->byKey(key);
    return m->chosenKind(d && !d->path.empty() ? d->path : key);
}
RunKind ScriptIdeApp::RunKindFor(const std::string& key) const {
    const Impl::Doc* d = m->byKey(key);
    return d ? m->kindFor(*d) : RunKind::Auto;
}
void ScriptIdeApp::SetRunKind(const std::string& key, RunKind kind) {
    if (const Impl::Doc* d = m->byKey(key)) m->setKind(*d, kind);
}
CompilerLookup ScriptIdeApp::Compiler() const { return m->compiler(); }
float ScriptIdeApp::RunPageScrollMax() const { return m->runPageScrollMax; }

} // namespace scriptide
