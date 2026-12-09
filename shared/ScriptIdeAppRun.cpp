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

// ---- what does not need the app --------------------------------------------------------------------------------------------

const char* RunKindName(RunKind kind) {
    switch (kind) {
        case RunKind::Auto: return "Auto";
        case RunKind::GameScript: return "Game script";
        case RunKind::Program: return "Program";
        case RunKind::ScriptVm: return "Script VM";
    }
    return "Auto";
}

RunKind DetectRunKind(const std::string& language, const std::string& text) {
    if (language != "okayscript") return RunKind::GameScript;   // Lua, JavaScript, C#: only the sandbox scene runs them
    // The names the engine calls on a script's object (docs/scripting: the script lifecycle), in the spellings scripts use.
    static const std::set<std::string> kGame = {
        "on_start", "on_update", "on_fixed_update", "on_late_update", "on_destroy", "on_enable", "on_disable", "on_awake",
        "on_collision", "on_collision_enter", "on_collision_exit", "on_trigger_enter", "on_trigger_exit", "on_message",
        "start", "update", "fixed_update", "late_update", "awake", "Start", "Update", "FixedUpdate", "LateUpdate", "Awake",
        "OnStart", "OnUpdate", "OnDestroy", "OnCollisionEnter", "OnTriggerEnter"};
    // Words a line may start with at the top level and still not be a statement that runs.
    static const std::set<std::string> kDeclare = {
        "var", "let", "const", "function", "async", "class", "struct", "enum", "event", "import", "module", "using", "export",
        "public", "private", "protected", "static", "interface", "type", "extern", "namespace", "@", "else", "}"};
    static const std::set<std::string> kRuns = {"for", "while", "if", "do", "return", "foreach", "switch", "try", "await", "emit"};
    const std::vector<char> mask = CodeMaskFor(language, text);
    bool hasMain = false, hasGame = false, usesApi = false, topStatement = false;
    int depth = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        // one line, its comments and strings blanked
        const std::size_t end = std::min(text.find('\n', i), text.size());
        std::string code;
        for (std::size_t k = i; k < end; ++k) code += (k < mask.size() && mask[k]) ? text[k] : ' ';
        const int lineDepth = depth;
        for (char c : code) { if (c == '{') ++depth; else if (c == '}') depth = std::max(0, depth - 1); }
        if (code.find("Okay.") != std::string::npos) usesApi = true;
        // the words of the line
        std::vector<std::string> words;
        for (std::size_t k = 0; k < code.size();) {
            if (std::isalnum((unsigned char)code[k]) || code[k] == '_') {
                std::size_t e = k;
                while (e < code.size() && (std::isalnum((unsigned char)code[e]) || code[e] == '_')) ++e;
                words.push_back(code.substr(k, e - k));
                k = e;
            } else ++k;
        }
        for (std::size_t w = 0; w + 1 < words.size(); ++w)
            if (words[w] == "function") {
                if (kGame.count(words[w + 1])) hasGame = true;
                if (words[w + 1] == "main" && lineDepth == 0) hasMain = true;
            }
        const std::size_t first = code.find_first_not_of(" \t\r");
        if (lineDepth == 0 && first != std::string::npos && !words.empty() && code.compare(first, words[0].size(), words[0]) == 0 &&
            !kDeclare.count(words[0])) {
            // a top-level line that does something: a call (print(...), Console.write(...)), or a loop or a branch
            const std::size_t after = code.find_first_not_of(" \t", first + words[0].size());
            const char next = after == std::string::npos ? '\0' : code[after];
            if (kRuns.count(words[0]) || next == '(' || (next == '.' && words[0] != "Okay")) topStatement = true;
        }
        i = end + 1;
    }
    if (hasGame || usesApi) return RunKind::GameScript;
    if (hasMain || topStatement) return RunKind::Program;
    return RunKind::GameScript;
}

CompilerLookup FindOkayScriptCompiler(const std::string& setting, const std::string& exeFolder) {
#if defined(_WIN32)
    const std::string name = "okayscript.exe";
#else
    const std::string name = "okayscript";
#endif
    CompilerLookup r;
    auto tryPath = [&](const fs::path& p) {
        const std::string s = p.u8string();
        r.looked.push_back(s);
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) { r.path = s; return true; }
        return false;
    };
    if (!setting.empty()) {
        std::error_code ec;
        const fs::path p = fs::u8path(setting);
        if (tryPath(fs::is_directory(p, ec) ? p / name : p)) return r;
    }
    if (!exeFolder.empty()) {
        if (tryPath(fs::u8path(exeFolder) / name)) return r;
        if (tryPath(fs::u8path(exeFolder) / "Tools" / name)) return r;
    }
    for (const std::string& dir : okayproc::PathFolders())
        if (tryPath(fs::u8path(dir) / name)) return r;
    return r;
}

bool ParseOutputPlace(const std::string& text, OutputPlace& out) {
    for (std::size_t p = text.find(':'); p != std::string::npos; p = text.find(':', p + 1)) {
        std::size_t k = p + 1;
        int line = 0;
        while (k < text.size() && std::isdigit((unsigned char)text[k]) && line < 100000000) line = line * 10 + (text[k++] - '0');
        if (k == p + 1 || line <= 0) continue;
        int col = 0;
        if (k + 1 < text.size() && text[k] == ':' && std::isdigit((unsigned char)text[k + 1])) {
            ++k;
            while (k < text.size() && std::isdigit((unsigned char)text[k]) && col < 100000000) col = col * 10 + (text[k++] - '0');
        }
        if (k < text.size() && text[k] != ':' && text[k] != ')' && text[k] != ' ' && text[k] != ',') continue;
        // the file: from the last '(' before it (a panic's "at main (file:7:15)"), else from the line's first non-space
        std::size_t start = text.rfind('(', p);
        start = start == std::string::npos ? text.find_first_not_of(" \t") : start + 1;
        if (start >= p) continue;
        std::string file = text.substr(start, p - start);
        if (file.rfind("at ", 0) == 0) file = file.substr(3);
        const std::size_t dot = file.find_last_of('.');
        if (file.empty() || dot == std::string::npos || dot + 1 >= file.size() || file.find_first_of("<>|\"*?") != std::string::npos) continue;
        out.file = file;
        out.line = line;
        out.col = col;
        return true;
    }
    return false;
}

std::vector<std::string> SplitRunArguments(const std::string& text) {   // dup-allow: quote-aware argument splitting, not a plain Split
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false, any = false;
    for (char c : text) {
        if (c == '"') { quoted = !quoted; any = true; continue; }
        if (!quoted && (c == ' ' || c == '\t')) {
            if (any) out.push_back(cur);
            cur.clear();
            any = false;
            continue;
        }
        cur += c;
        any = true;
    }
    if (any) out.push_back(cur);
    return out;
}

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
    return it == settings.runKinds.end() ? RunKind::Auto : (RunKind)std::min(std::max(it->second, 0), 3);
}

RunKind ScriptIdeApp::Impl::kindFor(const Doc& d) const {
    const RunKind k = chosenKind(d.path.empty() ? d.key : d.path);
    return k == RunKind::Auto ? DetectRunKind(d.language, d.code.Edit().GetText()) : k;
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

bool ScriptIdeApp::Impl::runProgram(Doc& d, RunKind kind) {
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
        addRunLine(r, 0, "Run " + d.label + " as " + (kind == RunKind::Program ? "a program" : "a script on the script VM") +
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
    std::vector<std::string> argv = {c.path, kind == RunKind::Program ? "run" : "script", file};
    for (const std::string& a : SplitRunArguments(settings.runArgs)) argv.push_back(a);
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
    notice = std::string(kind == RunKind::Program ? "Running " : "Running on the script VM: ") + d.label + "  (Stop ends it)";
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

float ScriptIdeApp::Impl::runToolbarWidth() const { return sz.runToolbarW; }   // 300 px at 100% (UI round 11: follows the UI scale)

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
    if (UI::IsItemHovered()) UI::SetTooltip("Run the shown script (F5)");
    {
        const float k = sz.iconScale, cx = x + px(14), cy = by + bh * 0.5f;
        const UI::Color32 green = (d && !proc) ? kAdd : kDim;
        dl->AddTriangleFilled(UI::Vec2(cx - 4 * k, cy - 6 * k), UI::Vec2(cx - 4 * k, cy + 6 * k), UI::Vec2(cx + 6 * k, cy), green);
        dl->AddText(UI::Vec2(cx + px(12), cy - UI::GetTextLineHeight() * 0.5f), (d && !proc) ? kText : kDim, "Run");
    }
    // Run as: Auto / Game script / Program / Script VM, for the shown file
    const float cw = std::min(sz.runAsW, W - (px(8) + sw + px(4) + rw + px(6)) - px(24));   // 170 px at 100%; less in a narrow row
    x -= cw + px(6);
    if (d) {
        const RunKind chosen = chosenKind(d->path.empty() ? d->key : d->path);
        const RunKind meant = kindFor(*d);
        std::string preview = chosen == RunKind::Auto ? std::string("Auto: ") + RunKindName(meant) : RunKindName(chosen);
        UI::SetCursorScreenPos(UI::Vec2(x, by + (bh - UI::GetFrameHeight()) * 0.5f));
        UI::SetNextItemWidth(cw);
        if (UI::BeginCombo("##runas", ("Run as: " + preview).c_str())) {
            for (int k = 0; k <= 3; ++k) {
                std::string label = RunKindName((RunKind)k);
                if (k == 0) label += " (" + std::string(RunKindName(DetectRunKind(d->language, d->code.Edit().GetText()))) + " here)";
                if (UI::Selectable((label + "##rk" + std::to_string(k)).c_str(), (int)chosen == k) && !modal) { setKind(*d, (RunKind)k); UI::CloseCurrentPopup(); }
            }
            UI::EndCombo();
        }
        if (UI::IsItemHovered()) UI::SetTooltip("How Run runs this file (kept for this file)");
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
    UI::TextUnformatted(Fit(head, std::max(60.0f, W - 260)).c_str());
    UI::SameLine();
    UI::BeginDisabled(!activeDoc() || proc != nullptr);
    if (UI::SmallButton("Run (F5)##outrun") && !modal) runActive();
    UI::EndDisabled();
    UI::SameLine();
    UI::BeginDisabled(!proc);
    if (UI::SmallButton("Stop##outstop") && !modal) stopRun();
    UI::EndDisabled();
    UI::SameLine();
    UI::BeginDisabled(runs.empty() || proc != nullptr);
    if (UI::SmallButton("Clear##outclear") && !modal) { runs.clear(); runShown = 0; }
    UI::EndDisabled();
    r = runs.empty() ? nullptr : &runs[(std::size_t)std::min(runShown, (int)runs.size() - 1)];
    UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
    if (UI::BeginChild((pre + "_outlist").c_str(), W - 8, std::max(20.0f, Y + H - UI::GetCursorScreenPos().y - 4), false)) {
        if (!r) UI::TextDisabled("Nothing has run yet. Press Run (F5) or the Run button at the top right.");
        int pick = -1;
        if (r) {
            const auto& dl = UI::GetWindowDrawList();
            for (std::size_t i = 0; i < r->output.size(); ++i) {
                const RunOutputLine& l = r->output[i];
                const UI::Color32 col = l.stream == 2 ? kError : l.stream == 0 ? kDim : l.stream == 3 ? Rgb(206, 214, 160) : kText;
                if (!l.file.empty()) {
                    if (UI::Selectable(("##ol" + std::to_string(i)).c_str(), false) && !modal) pick = (int)i;
                    const UI::Rect ir = UI::GetItemRect();
                    dl->AddText(UI::Vec2(ir.x + 2, ir.y), col, l.text.c_str());
                    const float tw = UI::CalcTextWidth(l.text.c_str());
                    if (UI::IsItemHovered()) {
                        dl->AddLine(UI::Vec2(ir.x + 2, ir.y + ir.h - 2), UI::Vec2(ir.x + 2 + tw, ir.y + ir.h - 2), col, 1.0f);
                        UI::SetTooltip("Go to %s:%d", fs::u8path(l.file).filename().u8string().c_str(), l.line);
                    }
                } else {
                    UI::TextColored((int)((col >> 0) & 255), (int)((col >> 8) & 255), (int)((col >> 16) & 255), l.text.empty() ? " " : l.text.c_str());
                }
            }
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

void ScriptIdeApp::Impl::drawRunPage(float X, float Y, float W, float H, bool modal) {
    loadRunBufs();
    Doc* d = activeDoc();
    const float fieldW = W - 20;
    auto label = [&](const char* t) { UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y + 4)); UI::TextDisabled(t); };
    UI::SetCursorScreenPos(UI::Vec2(X + 8, Y + 6));
    if (d) {
        UI::TextUnformatted(Fit("Run " + d->label, fieldW).c_str());
        const RunKind chosen = chosenKind(d->path.empty() ? d->key : d->path);
        int k = (int)chosen;
        const std::string autoLabel = std::string("Auto (") + RunKindName(DetectRunKind(d->language, d->code.Edit().GetText())) + " here)";
        const char* items[4] = {autoLabel.c_str(), "Game script", "Program", "Script VM"};
        label("Run as");
        UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y));
        UI::SetNextItemWidth(fieldW);
        if (UI::Combo("##runaspage", items, 4, &k) && !modal) setKind(*d, (RunKind)k);
    } else {
        UI::TextDisabled("Open a script to run it");
    }
    UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y + 4));
    UI::BeginDisabled(!d || proc != nullptr);
    if (UI::Button("Run (F5)##runpage") && !modal) runActive();
    UI::EndDisabled();
    UI::SameLine();
    UI::BeginDisabled(!proc);
    if (UI::Button("Stop##runpage") && !modal) stopRun();
    UI::EndDisabled();

    label("Game script: frames to run (60 = 1 s)");
    UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y));
    UI::SetNextItemWidth(fieldW);
    int frames = settings.runFrames;
    if (UI::InputInt("##runframes", &frames, 60) && !modal) { settings.runFrames = std::min(std::max(frames, 1), 36000); saveSettings(); }
    label("Program: arguments");
    UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y));
    UI::SetNextItemWidth(fieldW);
    if (UI::InputTextWithHint("##runargs", "none", runArgsBuf, (int)sizeof runArgsBuf) && !modal) { settings.runArgs = runArgsBuf; saveSettings(); }
    label("Program: working folder");
    UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y));
    UI::SetNextItemWidth(fieldW);
    if (UI::InputTextWithHint("##runfolder", "the file's folder", runFolderBuf, (int)sizeof runFolderBuf) && !modal) { settings.runFolder = runFolderBuf; saveSettings(); }
    label("OkayScript compiler");
    UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y));
    UI::SetNextItemWidth(fieldW);
    if (UI::InputTextWithHint("##runcompiler", "found by itself", compilerBuf, (int)sizeof compilerBuf) && !modal) { settings.okayscriptPath = compilerBuf; saveSettings(); }
    {
        const CompilerLookup c = compiler();
        UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y + 2));
        const fs::path cp = fs::u8path(c.path);
        if (!c.path.empty()) UI::TextDisabled(Fit("Found: " + (cp.parent_path().filename() / cp.filename()).generic_u8string(), fieldW).c_str());
        else UI::TextColored(232, 102, 92, Fit("Not found (" + std::to_string(c.looked.size()) + " places looked in)", fieldW).c_str());
        if (UI::IsItemHovered() && !c.path.empty()) UI::SetTooltip("%s", c.path.c_str());
        else if (UI::IsItemHovered()) {
            std::string all;
            for (const std::string& p : c.looked) all += p + "\n";
            UI::SetTooltip("%s", all.c_str());
        }
    }
    label("Recent runs (click: show the output)");
    UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
    if (UI::BeginChild((cfg.idPrefix + "_runlist").c_str(), W - 8, std::max(20.0f, Y + H - UI::GetCursorScreenPos().y - 4), false)) {
        if (runs.empty()) UI::TextDisabled("None yet");
        for (std::size_t i = 0; i < runs.size(); ++i) {
            const RunRecord& r = runs[i];
            std::string state = r.running ? "running" : r.stopped ? "stopped" : r.ok ? "ok" : (r.kind == RunKind::GameScript ? "error" : "exit " + std::to_string(r.exitCode));
            const std::string row = r.label + "  " + RunKindName(r.kind) + "  " + state + "##run" + std::to_string(i);
            if (UI::Selectable(row.c_str(), (int)i == runShown && panel == P_Output) && !modal) { runShown = (int)i; panel = P_Output; }
        }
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

} // namespace scriptide
