// Visual Script app (VisualScriptApp.hpp): files and tabs, the menus, the Details pane, the panel under the canvas (Problems,
// Navigator, OkayScript, Compare), the paused debugger's bar, the dialogs and the status line. The canvas and the Add Block list
// are VisualScriptAppCanvas.cpp. The graphs are the editor's model (editor/VisualScriptModel.hpp); this file only shows them and
// calls the model's rules.
//
// Written from general editor behaviour (tabs of documents, menus, a properties pane, a problems list, a status line) and the
// OkayUI interface; no code, names, icons or look from any other editor (rule 19a).
#include "VisualScriptAppImpl.hpp"

#include "okay/Core/Json.hpp"            // okay::json::Parse / Escape: the settings file

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace vsapp {

// ---- settings ----------------------------------------------------------------------------------------------------------

std::string AppSettings::Serialize() const {
    auto b = [](bool v) { return v ? "true" : "false"; };
    std::string o = "{\n";
    o += std::string("  \"showDetails\": ") + b(showDetails) + ",\n";
    o += std::string("  \"showMinimap\": ") + b(showMinimap) + ",\n";
    o += std::string("  \"snapGrid\": ") + b(snapGrid) + ",\n";
    o += std::string("  \"scrollPans\": ") + b(scrollPans) + ",\n";
    o += std::string("  \"showOutline\": ") + b(showOutline) + ",\n";
    o += std::string("  \"liveValues\": ") + b(liveValues) + ",\n";
    o += std::string("  \"showHint\": ") + b(showHint) + ",\n";
    o += "  \"density\": " + std::to_string(density) + ",\n";
    o += "  \"panel\": " + std::to_string(panel) + ",\n";
    o += "  \"sideWidth\": " + std::to_string(sideWidth) + ",\n  \"lastFolder\": ";
    okay::json::Escape(lastFolder, o);
    o += ",\n  \"recentFiles\": [";
    for (std::size_t i = 0; i < recentFiles.size(); ++i) { if (i) o += ", "; okay::json::Escape(recentFiles[i], o); }
    return o + "]\n}\n";
}

AppSettings AppSettings::Parse(const std::string& text) {
    AppSettings s;
    okay::json::Value root;
    if (!okay::json::Parse(text, root) || !root.IsObject()) return s;
    for (auto [key, field] : {std::make_pair("showDetails", &s.showDetails), std::make_pair("showMinimap", &s.showMinimap),
                              std::make_pair("snapGrid", &s.snapGrid), std::make_pair("scrollPans", &s.scrollPans),
                              std::make_pair("showOutline", &s.showOutline), std::make_pair("liveValues", &s.liveValues),
                              std::make_pair("showHint", &s.showHint)})
        if (const okay::json::Value* v = root.Get(key); v && v->IsBool()) *field = v->boolean;
    if (const okay::json::Value* v = root.Get("panel")) {
        std::uint64_t n = 0;
        if (v->AsIndex(n) && n <= 4) s.panel = (int)n;
    }
    if (const okay::json::Value* v = root.Get("sideWidth")) {
        std::uint64_t n = 0;
        if (v->AsIndex(n) && n <= 2000) s.sideWidth = (int)n;
    }
    if (const okay::json::Value* v = root.Get("density")) {
        std::uint64_t n = 0;
        if (v->AsIndex(n) && n <= 2) s.density = (int)n;
    }
    if (const okay::json::Value* v = root.Get("lastFolder"); v && v->IsString()) s.lastFolder = v->string;
    if (const okay::json::Value* list = root.Get("recentFiles"); list && list->IsArray())
        for (const okay::json::Value& f : list->array) {
            if (!f.IsString() || f.string.empty() || s.recentFiles.size() >= 10) continue;
            if (std::find(s.recentFiles.begin(), s.recentFiles.end(), f.string) == s.recentFiles.end()) s.recentFiles.push_back(f.string);
        }
    return s;
}

void AppSettings::NoteFile(const std::string& path) {
    if (path.empty()) return;
    recentFiles.erase(std::remove(recentFiles.begin(), recentFiles.end(), path), recentFiles.end());
    recentFiles.insert(recentFiles.begin(), path);
    if (recentFiles.size() > 10) recentFiles.resize(10);
}

// ---- tabs and files -------------------------------------------------------------------------------------------------------

VisualScriptApp::Impl::Impl(Config c) : cfg(std::move(c)) {
    if (!cfg.settingsPath.empty()) {
        std::ifstream f(fs::u8path(cfg.settingsPath), std::ios::binary);
        if (f) { std::stringstream ss; ss << f.rdbuf(); settings = AppSettings::Parse(ss.str()); }
    }
    if (!cfg.editor && settings.density >= 0) oked::scriptui::SetDensity(settings.density);   // the program: the Density it was left at
}

vsed::VsEditState& VisualScriptApp::Impl::st() { return vsed::State(); }

std::string VisualScriptApp::Impl::root() const {
    if (!folder.empty()) return folder;
    const std::string& p = vsed::State().g.path;
    return p.empty() ? std::string(".") : fs::u8path(p).parent_path().u8string();
}

void VisualScriptApp::Impl::note(const std::string& line, int level) {
    notice = line;
    if (cfg.log) cfg.log(line, level);
}

void VisualScriptApp::Impl::saveSettings() {
    if (cfg.settingsPath.empty()) return;
    std::error_code ec;
    fs::create_directories(fs::u8path(cfg.settingsPath).parent_path(), ec);
    std::ofstream f(fs::u8path(cfg.settingsPath), std::ios::binary | std::ios::trunc);
    f << settings.Serialize();
}

bool VisualScriptApp::Impl::openFile(const std::string& path) {
    {   // a large graph is built over several frames with a loading bar (VisualScriptAppWork.cpp)
        std::error_code ec;
        const auto size = fs::file_size(fs::u8path(path), ec);
        if (!ec && cfg.largeGraphBytes > 0 && size >= cfg.largeGraphBytes && vsed::VsFindTabByPath(path) < 0) return startLoad(path);
    }
    vsed::OpenFile(path);
    vsed::VsEditState& s = st();
    if (s.missing) { note("Could not open " + path, 2); return false; }
    settings.NoteFile(path);
    saveSettings();
    note("Opened " + FileName(path));
    return true;
}

bool VisualScriptApp::Impl::saveTab(int index) {
    vsed::VsSession& ses = vsed::Session();
    if (index < 0 || index >= (int)ses.tabs.size()) return false;
    vsed::VsEditState& s = *ses.tabs[(std::size_t)index];
    if (s.missing) { note("This graph's file could not be read, so it is not written over", 1); return false; }
    std::string why;
    bool ok = false;
    if (cfg.save) {
        const int was = ses.active;
        ses.active = index;   // the host's save works on the shown tab (the editor's PublishOpenGraph does)
        ok = cfg.save(s, why);
        ses.active = was;
    } else {
        if (s.g.path.empty()) {   // untitled: ask where
            saveAsTab = index; saveAsBox = true; saveAsFocus = true;
            const fs::path dir = (folder.empty() ? fs::current_path() : fs::u8path(folder)) / "Assets";
            std::snprintf(saveAsBuf, sizeof saveAsBuf, "%s", (dir / "Untitled.okayvs").u8string().c_str());
            return false;
        }
        const std::string text = s.g.toText();
        ok = vsed::SaveTextFile ? vsed::SaveTextFile(s.g.path, text) : s.g.save(s.g.path);
        if (ok) { vsed::VsMarkClean(s); vsed::VsSaveTabList(); }
        else why = "it could not be written";
    }
    if (!ok) { note("Could not save " + FileName(s.g.path) + (why.empty() ? std::string() : ": " + why), 2); return false; }
    settings.NoteFile(s.g.path);
    saveSettings();
    note("Saved " + FileName(s.g.path));
    if (cfg.saved) cfg.saved(s.g.path);
    return true;
}

bool VisualScriptApp::Impl::saveTabAs(int index, const std::string& path) {
    vsed::VsSession& ses = vsed::Session();
    if (index < 0 || index >= (int)ses.tabs.size() || path.empty()) return false;
    std::string p = path;
    if (fs::u8path(p).extension().u8string() != ".okayvs") p += ".okayvs";
    std::error_code ec;
    fs::create_directories(fs::u8path(p).parent_path(), ec);
    vsed::VsEditState& s = *ses.tabs[(std::size_t)index];
    const std::string was = s.g.path;
    s.g.path = p;
    s.missing = false;
    if (!saveTab(index)) { s.g.path = was; return false; }
    saveAsBox = false;
    return true;
}

void VisualScriptApp::Impl::close(int index) {
    vsed::VsCloseTab(index, true);
}

void VisualScriptApp::Impl::requestClose(int index) {
    vsed::VsSession& ses = vsed::Session();
    if (index < 0 || index >= (int)ses.tabs.size()) return;
    if (ses.tabs[(std::size_t)index]->g.dirty) { promptOpen = true; promptQuit = false; promptMode = 0; promptTab = index; return; }
    close(index);
}

void VisualScriptApp::Impl::requestQuit() {
    if (vsed::VsAnyUnsaved()) { promptOpen = true; promptQuit = true; promptMode = 1; promptTab = -1; return; }
    quit = true;
}

void VisualScriptApp::Impl::closeMany(int keep) {
    vsed::VsSession& ses = vsed::Session();
    bool changed = false;
    for (int i = 0; i < (int)ses.tabs.size(); ++i) if (i != keep && ses.tabs[(std::size_t)i]->g.dirty) changed = true;
    if (changed) { promptOpen = true; promptQuit = false; promptMode = keep >= 0 ? 2 : 3; promptTab = keep; return; }
    for (int i = (int)ses.tabs.size() - 1; i >= 0; --i) if (i != keep) close(i);
}

void VisualScriptApp::Impl::answerPrompt(int answer) {
    if (!promptOpen) return;
    promptOpen = false;
    if (answer == 2) return;   // Cancel
    vsed::VsSession& ses = vsed::Session();
    if (promptMode >= 2) {   // Close Others / Close All: Save writes each changed one first (one that cannot be written stays open)
        const int keep = promptMode == 2 ? promptTab : -1;
        for (int i = (int)ses.tabs.size() - 1; i >= 0; --i) {
            if (i == keep || i >= (int)ses.tabs.size()) continue;
            if (answer == 0 && ses.tabs[(std::size_t)i]->g.dirty && !saveTab(i)) continue;
            close(i);
        }
        return;
    }
    if (promptQuit) {
        if (answer == 0) {
            for (int i = 0; i < (int)ses.tabs.size(); ++i)
                if (ses.tabs[(std::size_t)i]->g.dirty && !saveTab(i)) return;   // a failed (or untitled) save does not quit
        }
        quit = true;
        return;
    }
    if (answer == 0 && !saveTab(promptTab)) return;
    close(promptTab);
}

void VisualScriptApp::Impl::toggleBreakpointOn(int id) {
    vsed::VsEditState& s = st();
    const vsed::VsEditNode* n = s.g.find(id);
    if (!n) return;
    if (s.g.path.empty()) note("Save the graph to a file first: breakpoints are kept per graph file.", 1);
    else if (!vsed::VsCanBreakAt(*n)) note("Breakpoints go on steps (blocks the flow runs through). A value block runs when a step reads it.", 1);
    else okay::vs::VsDebugger::Get().ToggleBreakpoint(s.g.path, id);
}

void VisualScriptApp::Impl::checkNow() {
    vsed::VsEditState& s = st();
    if (cfg.largeCheckNodes > 0 && s.g.nodes.size() >= cfg.largeCheckNodes) {   // a large graph: checked over frames with a bar
        const std::string text = s.g.toText();
        std::string key = vsed::VsCheckKey(text);
        if (key == s.checkedText) { checkJob.reset(); return; }
        if (!checkJob || checkJobKey != key) { checkJob.reset(new vsed::VsValidateJob(s.g, root())); checkJobKey = std::move(key); }
        if (!inFrame) {   // the API asked: the results now
            checkJob->Finish();
            s.issues = checkJob->Issues();
            s.exportIssues = checkJob->ExportIssues();
            s.checkedText = checkJobKey;
            checkJob.reset();
        }
        return;   // in a frame: pumpWork does the steps
    }
    vsed::VsRefreshChecks(s, s.g, s.g.toText(), root());
}

std::vector<std::string> VisualScriptApp::Impl::compareRows() {
    std::vector<std::string> rows;
    const vsed::VsGraphDiff& d = vsed::VsIdeDiffNow(st());
    for (const auto& n : d.added) rows.push_back("+ " + n.type + " (#" + std::to_string(n.id) + ")");
    for (const auto& n : d.removed) rows.push_back("- " + n.type + " (#" + std::to_string(n.id) + ")");
    for (const auto& n : d.changed) rows.push_back("~ " + n.type + ": " + n.before + " -> " + n.after);
    for (const auto& n : d.moved) rows.push_back("> " + n.type + " moved");
    for (const auto& w : d.wiresAdded) rows.push_back("+ wire " + w);
    for (const auto& w : d.wiresRemoved) rows.push_back("- wire " + w);
    for (const auto& v : d.varsAdded) rows.push_back("+ variable " + v);
    for (const auto& v : d.varsRemoved) rows.push_back("- variable " + v);
    for (const auto& v : d.varsChanged) rows.push_back("~ variable " + v);
    return rows;
}

// UI round 13 (audit item 49): `bw` and `bh` are already in pixels (a dialog writes its 100% size through px()); the box's margins,
// padding and corners follow the UI scale here, once.
bool VisualScriptApp::Impl::beginDialog(const std::string& id, float X, float Y, float W, float H, float bw, float bh, float& bx, float& by) {
    return okayuiapp::BeginDialog(id, X, Y, W, H, bw, bh, bx, by, uiScale);
}

float VisualScriptApp::Impl::dialogHeight(int fields, float minH, float gapBeforeButtons) const {
    return okayscriptide::SimpleDialogHeight(UI::GetTextLineHeight(), UI::GetFrameHeight(), UI::GetFrameHeightWithSpacing() - UI::GetFrameHeight(),
                                             fields, gapBeforeButtons, minH, uiScale);
}

float VisualScriptApp::Impl::dialogListHeight(float bh, float below, float by, float listY) const {
    return okayscriptide::DialogListHeight(bh, below, by - px(12.0f), listY, UI::GetFrameHeight(), UI::GetFrameHeightWithSpacing() - UI::GetFrameHeight(), uiScale);
}

// ---- the menus ------------------------------------------------------------------------------------------------------------

void VisualScriptApp::Impl::drawMenu(float X, float Y, float W, float h) {
    UI::BareNextWindow();
    if (UI::Begin((cfg.idPrefix + "_menu").c_str(), X, Y, W, h)) {
        UI::GetWindowDrawList()->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + h), kStrip);
        vsed::VsEditState& s = st();
        vsed::VsSession& ses = vsed::Session();
        const bool any = !s.sel.empty() || s.selected >= 0;
        auto cmd = [&](const char* title, const char* id, const char* keys, bool enabled = true) {
            if (UI::MenuItem(title, keys, false, enabled) && !vsed::VsRunCommand(s, id, root())) note(std::string(title) + ": nothing to do here", 1);
        };
        if (UI::BeginMenuBar()) {
            if (UI::BeginMenu("File")) { menuOpenNow = true;
                if (UI::MenuItem("New Graph", "Ctrl+N")) vsed::NewGraph(true);
                if (UI::MenuItem("New Empty Graph")) vsed::NewGraph(false);
                if (UI::MenuItem("Open...", "Ctrl+O")) { openBox = true; openFocus = true; openBuf[0] = 0; openFiles = folder.empty() ? std::vector<std::string>() : vsed::VsProjectGraphFiles(folder, 2000); }
                if (UI::BeginMenu("Open Recent")) {
                    if (settings.recentFiles.empty()) UI::MenuItem("(none yet)", nullptr, false, false);
                    for (const std::string& f : std::vector<std::string>(settings.recentFiles))
                        if (UI::MenuItem(f.c_str())) openFile(f);
                    UI::EndMenu();
                }
                UI::MenuSeparator();
                if (UI::MenuItem("Save", "Ctrl+S")) saveTab(ses.active);
                if (UI::MenuItem("Save As...")) {
                    saveAsTab = ses.active; saveAsBox = true; saveAsFocus = true;
                    std::snprintf(saveAsBuf, sizeof saveAsBuf, "%s", s.g.path.c_str());
                }
                if (UI::MenuItem("Save All", "Ctrl+Shift+S")) for (int i = 0; i < (int)ses.tabs.size(); ++i) if (ses.tabs[(std::size_t)i]->g.dirty) saveTab(i);
                if (UI::MenuItem("Compare with Saved File", nullptr, false, !s.g.path.empty())) {
                    std::ifstream f(fs::u8path(s.g.path), std::ios::binary);
                    std::stringstream ss; ss << f.rdbuf();
                    vsed::VsShowDiff(s.g.path, "the saved file", ss.str());
                    settings.panel = 4;
                }
                if (UI::BeginMenu("Restore Previous Version")) {   // the editor keeps the last saves of each file (VsBackups)
                    const auto versions = vsed::VsBackups && !s.g.path.empty() ? vsed::VsBackups(s.g.path)
                                                                              : std::vector<std::pair<std::string, std::string>>();
                    if (versions.empty()) UI::MenuItem(s.g.path.empty() ? "(save the graph first)" : "(no earlier saves)", nullptr, false, false);
                    for (std::size_t i = 0; i < versions.size(); ++i)
                        if (UI::MenuItem((versions[i].first + "##vsapp_rv" + std::to_string(i)).c_str())) restoreVersion(versions[i].second);
                    if (!versions.empty() && UI::BeginMenu("Compare With")) {
                        for (std::size_t i = 0; i < versions.size(); ++i)
                            if (UI::MenuItem((versions[i].first + "##vsapp_cv" + std::to_string(i)).c_str())) {
                                vsed::VsShowDiff(s.g.path, versions[i].first, versions[i].second);
                                settings.panel = 4;
                            }
                        UI::EndMenu();
                    }
                    UI::EndMenu();
                }
                UI::MenuSeparator();
                if (UI::MenuItem("Close Tab", "Ctrl+W")) requestClose(ses.active);
                if (UI::MenuItem("Close Others", nullptr, false, ses.tabs.size() > 1)) closeMany(ses.active);
                if (UI::MenuItem("Close All")) closeMany(-1);
                if (UI::MenuItem("Reopen Closed Tab", "Ctrl+Shift+T", false, !okay::editor::docrec::ClosedStack().empty())) vsed::VsReopenClosedGraph();
                if (cfg.quitItem) { UI::MenuSeparator(); if (UI::MenuItem("Quit", "Ctrl+Q")) requestQuit(); }
                UI::EndMenu();
            }
            if (UI::BeginMenu("Edit")) { menuOpenNow = true;
                if (UI::MenuItem("Undo", "Ctrl+Z", false, !s.undo.empty())) undo();
                if (UI::MenuItem("Redo", "Ctrl+Y", false, !s.redo.empty())) redo();
                UI::MenuSeparator();
                if (UI::MenuItem("Cut", "Ctrl+X", false, any)) { UI::SetClipboardText(vsed::VsSelectionText(s.g, s.sel).c_str()); vsed::VsDeleteBlocks(s.g, s.sel, true); s.sel.clear(); s.selected = -1; }
                if (UI::MenuItem("Copy", "Ctrl+C", false, any)) UI::SetClipboardText(vsed::VsSelectionText(s.g, s.sel).c_str());
                if (UI::MenuItem("Paste", "Ctrl+V")) {
                    const UI::Vec2 c = toWorld((canvas.x0 + canvas.x1) * 0.5f, (canvas.y0 + canvas.y1) * 0.5f);
                    const char* t = UI::GetClipboardText();
                    if (t && *t) { s.sel = vsed::VsPasteText(s.g, t, c.x, c.y); s.selected = s.sel.empty() ? -1 : *s.sel.begin(); }
                }
                if (UI::MenuItem("Duplicate", "Ctrl+D", false, any)) {
                    const std::string t = vsed::VsSelectionText(s.g, s.sel);
                    float x = 0, y = 0;
                    if (const vsed::VsEditNode* n = s.g.find(s.selected >= 0 ? s.selected : *s.sel.begin())) { x = n->x + 40.0f; y = n->y + 40.0f; }
                    s.sel = vsed::VsPasteText(s.g, t, x, y);
                }
                if (UI::MenuItem("Delete", "Del", false, any)) { vsed::VsDeleteBlocks(s.g, s.sel, false); s.sel.clear(); s.selected = -1; }
                UI::MenuSeparator();
                if (UI::MenuItem("Select All", "Ctrl+A")) { s.sel.clear(); for (const auto& n : s.g.nodes) s.sel.insert(n.id); }
                if (UI::MenuItem("Comment Around Selection", "C")) {
                    const UI::Vec2 c = toWorld((canvas.x0 + canvas.x1) * 0.5f, (canvas.y0 + canvas.y1) * 0.5f);
                    vsed::VsCommentAround(s, c.x, c.y);
                    renameBox = true;
                }
                if (UI::MenuItem("Snap to Grid", nullptr, settings.snapGrid)) { settings.snapGrid = !settings.snapGrid; saveSettings(); }
                UI::EndMenu();
            }
            if (UI::BeginMenu("Graph")) { menuOpenNow = true;
                if (UI::MenuItem("Add Block...", "Space")) {
                    const float cx = (canvas.x0 + canvas.x1) * 0.5f, cy = (canvas.y0 + canvas.y1) * 0.5f;
                    const UI::Vec2 w = toWorld(cx - 100.0f, cy - 40.0f);
                    openPalette(cx - 160.0f, cy - 140.0f, w.x, w.y);
                }
                if (UI::MenuItem("Build it for me...")) openBuilder(0);
                if (UI::IsItemHovered()) UI::SetTooltip("Answer a few questions and get a visual script you can edit.");
                if (UI::MenuItem("Pick a Recipe...")) recipeBox = true;
                if (UI::MenuItem("Templates...")) { templateBox = true; tplBuf[0] = 0; }
                if (okay::editor::EditorState* e = ed()) {   // the editor: the graph runs on the selected object
                    okay::GameObject* sel = e->selected();
                    if (UI::MenuItem(sel ? ("Attach to " + sel->name).c_str() : "Attach to Selected Object", nullptr, false, sel != nullptr)) attachSelected();
                }
                UI::MenuSeparator();
                if (UI::BeginMenu("Arrange")) {
                    const std::size_t k = s.sel.size();
                    cmd("Align Left", "vs.alignLeft", "Shift+A", k >= 2);
                    cmd("Align Right", "vs.alignRight", "Shift+D", k >= 2);
                    cmd("Align Top", "vs.alignTop", "Shift+W", k >= 2);
                    cmd("Align Bottom", "vs.alignBottom", "Shift+S", k >= 2);
                    cmd("Align Centers", "vs.alignCenter", nullptr, k >= 2);
                    cmd("Align Middles", "vs.alignMiddle", nullptr, k >= 2);
                    UI::MenuSeparator();
                    cmd("Distribute Horizontally", "vs.distributeH", "Shift+H", k >= 3);
                    cmd("Distribute Vertically", "vs.distributeV", "Shift+V", k >= 3);
                    cmd("Straighten Wire", "vs.straighten", "Q", any);
                    cmd("Auto-Arrange", "vs.autoArrange", "Shift+L", k >= 2);
                    UI::EndMenu();
                }
                std::string why;
                cmd("Collapse to Function", "vs.collapseToFunction", nullptr, vsed::VsCanCollapse(s.g, s.sel, &why));
                UI::MenuSeparator();
                cmd("Toggle Bookmark", "vs.toggleBookmark", "Ctrl+B", any);
                cmd("Next Bookmark", "vs.nextBookmark", "F2");
                cmd("Previous Bookmark", "vs.prevBookmark", "Shift+F2");
                cmd("Find References", "vs.findReferences", "Shift+F12", any);
                if (UI::MenuItem("Find in All Graphs", "Ctrl+Shift+F")) { vsed::VsRunCommand(s, "vs.findInGraphs", root()); settings.panel = 2; }
                cmd("Watch Values", "vs.watchValues", nullptr, any);
                UI::MenuSeparator();
                if (UI::MenuItem("Check", "F7")) { checkNow(); settings.panel = 1; note(std::to_string(s.issues.size()) + " problems"); }
                cmd("Fix Every Problem", "vs.fixAll", nullptr, !s.issues.empty());
                UI::EndMenu();
            }
            if (UI::BeginMenu("Debug")) { menuOpenNow = true;
                if (UI::MenuItem("Toggle Breakpoint", "F9", false, any)) {
                    vsed::VsDebugView& dv = vsed::DebugView();
                    (void)dv;
                    if (s.g.path.empty()) note("Save the graph to a file first: breakpoints are kept per graph file.", 1);
                    else for (int id : s.sel) okay::vs::VsDebugger::Get().ToggleBreakpoint(s.g.path, id);
                }
                if (UI::MenuItem("Remove All Breakpoints")) okay::vs::VsDebugger::Get().ClearBreakpoints();
                const bool stopped = vsed::DebugView().stopped;
                using S = okay::vs::VsDebugger::Step;
                auto go = [&](S step) { okay::vs::VsDebugger::Get().RequestStep(step); vsed::DebugView().resume = true; };
                if (UI::MenuItem("Continue", "F5", false, stopped)) go(S::None);
                if (UI::MenuItem("Step", "F10", false, stopped)) go(S::Over);
                if (UI::MenuItem("Step Into", "F11", false, stopped)) go(S::Into);
                if (UI::MenuItem("Step Out", "Shift+F11", false, stopped)) go(S::Out);
                if (cfg.stopPlay && UI::MenuItem("Stop Play", nullptr, false, stopped)) cfg.stopPlay();
                UI::EndMenu();
            }
            if (UI::BeginMenu("View")) { menuOpenNow = true;
                bool changed = false;
                if (UI::MenuItem("Details", nullptr, settings.showDetails)) { settings.showDetails = !settings.showDetails; changed = true; }
                if (UI::MenuItem("Minimap", nullptr, settings.showMinimap)) { settings.showMinimap = !settings.showMinimap; changed = true; }
                if (UI::MenuItem("Scroll Moves the View (trackpad)", nullptr, settings.scrollPans)) { settings.scrollPans = !settings.scrollPans; changed = true; }
                if (UI::MenuItem("Outline", nullptr, settings.showOutline)) { settings.showOutline = !settings.showOutline; changed = true; }
                if (UI::MenuItem("Live Values While Playing", nullptr, settings.liveValues)) { settings.liveValues = !settings.liveValues; changed = true; }
                if (UI::MenuItem("Canvas Hint", nullptr, settings.showHint)) { settings.showHint = !settings.showHint; changed = true; }
                if (UI::BeginMenu("Density")) {   // Compact / Comfortable / Spacious: the blocks' sizes (shared with the Script Editor)
                    for (int d = 0; d < oked::scriptui::DensityCount(); ++d)
                        if (UI::MenuItem(oked::scriptui::DensityName(d), nullptr, oked::scriptui::g_scriptDensity == d)) {
                            oked::scriptui::SetDensity(d);   // the editor saves it with its settings; the program in its own
                            if (!cfg.editor) { settings.density = d; changed = true; }
                        }
                    UI::EndMenu();
                }
                UI::MenuSeparator();
                const char* names[] = {"Problems", "Navigator", "OkayScript", "Compare"};
                for (int i = 1; i <= 4; ++i)
                    if (UI::MenuItem(names[i - 1], nullptr, settings.panel == i)) { settings.panel = settings.panel == i ? 0 : i; changed = true; }
                UI::MenuSeparator();
                if (UI::MenuItem("Frame All", "Home")) frameAll(false);
                if (UI::MenuItem("Frame Selection", "F", false, any)) frameAll(true);
                if (UI::MenuItem("Zoom In", "Ctrl+=")) s.zoom = std::clamp(s.zoom * 1.12f, 0.28f, 2.2f);
                if (UI::MenuItem("Zoom Out", "Ctrl+-")) s.zoom = std::clamp(s.zoom / 1.12f, 0.28f, 2.2f);
                if (UI::MenuItem("Reset Zoom", "Ctrl+0")) s.zoom = 1.0f;
                if (cfg.windowCommands) {
                    const std::vector<AppCommand> extra = cfg.windowCommands();
                    if (!extra.empty()) UI::MenuSeparator();
                    for (const AppCommand& c : extra)
                        if (UI::MenuItem(c.title.c_str(), c.shortcut.empty() ? nullptr : c.shortcut.c_str()) && c.run) c.run();
                }
                if (changed) saveSettings();
                UI::EndMenu();
            }
            UI::EndMenuBar();
        }
    }
    UI::End();
}

// ---- the tabs -------------------------------------------------------------------------------------------------------------

void VisualScriptApp::Impl::drawTabs(float X, float Y, float W, float h, bool modal) {
    UI::BareNextWindow();
    if (UI::Begin((cfg.idPrefix + "_tabs").c_str(), X, Y, W, h)) {
        const auto& dl = UI::GetWindowDrawList();
        vsed::VsSession& ses = vsed::Session();
        vsed::State();   // there is always one tab
        std::vector<std::string> labels;
        for (const auto& t : ses.tabs) labels.push_back((t->g.dirty ? "* " : "") + vsed::VsTabTitle(*t));
        std::vector<std::string> tips;   // under the pointer: the graph file's whole path (a title cut short, two files of one name)
        for (const auto& t : ses.tabs) tips.push_back(t->g.path);
        static int s_firstShown = 0;     // where the run of drawn tabs starts when they do not all fit (one tab list: vsed::Session)
        const float plusW = px(26.0f);   // the "+" after the tabs
        okayuiapp::TabStripMore more;
        more.tips = &tips; more.firstShown = &s_firstShown; more.scale = uiScale;
        const okayuiapp::TabStripResult r = okayuiapp::DrawTabStrip(X, Y, W, h, labels, ses.active, modal, Fit, plusW + px(4.0f), more);
        if (r.clicked >= 0) ses.active = r.clicked;
        if (r.menu >= 0) { tabMenu = r.menu; const UI::Vec2 mp = UI::GetMousePos(); popX = mp.x; popY = mp.y; }
        const UI::Vec2 m = UI::GetMousePos();
        const float lh = UI::GetTextLineHeight(), x = r.endX;
        // "+": a new graph
        const bool overPlus = m.x >= x && m.x < x + plusW && m.y >= Y && m.y < Y + h;
        if (overPlus) dl->AddRectFilled(UI::Vec2(x, Y + 3), UI::Vec2(x + plusW, Y + h), kHover, 4.0f);   // it is a button: show it
        dl->AddText(UI::Vec2(x + px(8.0f), Y + (h - lh) * 0.5f + 1), overPlus ? kText : kDim, "+");
        if (overPlus && !modal) UI::SetTooltip("New graph (Ctrl+N)");
        if (overPlus && !modal && UI::IsMouseClicked(0)) vsed::NewGraph(true);
        if (r.close >= 0) requestClose(r.close);
    }
    UI::End();
}

// ---- the Details pane -----------------------------------------------------------------------------------------------------

void VisualScriptApp::Impl::drawDetails(float X, float Y, float W, float H, bool modal) {
    UI::BareNextWindow();
    if (UI::Begin((cfg.idPrefix + "_details").c_str(), X, Y, W, H)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + H), kPanel);
        dl->AddLine(UI::Vec2(X, Y), UI::Vec2(X, Y + H), kLine);
        vsed::VsEditState& s = st();
        vsed::VsEditGraph& g = s.g;
        for (auto it = fieldRects.begin(); it != fieldRects.end();)   // the Details pane's fields are drawn again; "Build it for me"'s keep theirs
            it = it->first.rfind("okb.", 0) == 0 ? std::next(it) : fieldRects.erase(it);
        UI::SetCursorScreenPos(UI::Vec2(X + 16, Y + 12));   // room around the fields (the owner: "its to cramped and clamped")
        if (UI::BeginChild((cfg.idPrefix + "_detailslist").c_str(), W - 24, H - 20, false)) {
            UI::PushTextWrapPos(W - 40);
            if (vsed::DebugView().stopped) drawPaused();   // the paused game: where it stopped and what it can see
            vsed::VsEditNode* n = g.find(s.selected);
            const vsed::VsDef* d = n ? vsed::VsDefFor(g, *n) : nullptr;
            if (!n || !d) {
                UI::TextUnformatted("Graph");
                UI::TextDisabled((okayscriptide::CountOf((int)g.nodes.size(), "block", "blocks") + ", " +
                                  okayscriptide::CountOf((int)(g.execLinks.size() + g.dataLinks.size()), "wire", "wires")).c_str());
                drawSavedValues(W - 40, modal);   // the saved values with their types, scopes and start values; bundles
                UI::Spacing(6);
                UI::TextDisabled("Select a block to see what it does and set its values. Right-click the canvas, or press Space, to add one.");
            } else {
                drawBlockFields(*n, *d, W - 40, modal);
                const std::vector<vsed::VsQuickFix> fixes = vsed::VsQuickFixesFor(g, s.issues, n->id);
                if (!fixes.empty()) {
                    UI::Spacing(6);
                    UI::TextUnformatted("Problems on this block");
                    for (std::size_t i = 0; i < fixes.size(); ++i)
                        if (UI::Button(("Fix: " + fixes[i].title + "##vsapp_fix" + std::to_string(i)).c_str()) && !modal) { vsed::VsApplyQuickFix(g, fixes[i]); break; }
                }
                UI::Spacing(6);
                const bool marked = !g.path.empty() && vsed::Bookmarks().has(g.path, n->id);
                if (UI::Button(marked ? "Remove Bookmark" : "Add Bookmark") && !modal) vsed::VsRunCommand(s, "vs.toggleBookmark", root());
                UI::SameLine();
                const bool bp = !g.path.empty() && okay::vs::VsDebugger::Get().HasBreakpoint(g.path, n->id);
                if (UI::Button(bp ? "Remove Breakpoint" : "Add Breakpoint") && !modal) toggleBreakpointOn(n->id);
                if (UI::Button("Find References") && !modal) { vsed::VsRunCommand(s, "vs.findReferences", root()); settings.panel = 2; }
                if (!d->dataOut.empty()) {
                    UI::SameLine();
                    if (UI::Button(vsed::VsIde(s).watches.has(n->id, 0) ? "Stop Watching" : "Watch Values") && !modal) { vsed::VsRunCommand(s, "vs.watchValues", root()); settings.panel = 2; }
                }
                if (UI::Button("Frame This Block") && !modal) { s.focusNode = n->id; s.sel = {n->id}; }
            }
            UI::PopTextWrapPos();
        }
        UI::EndChild();
    }
    UI::End();
}

// ---- the pane on the right: the Details and Blocks tabs ------------------------------------------------------------------------
// The Add Block list is the pane's Blocks tab (the owner, 2026-11-29: "make add a block menu a tab inside the visual script window
// instead of a pop up"): Space, Graph > Add Block... and a wire dropped on empty space open it; it stays open after a pick, and the
// canvas keeps working beside it.

void VisualScriptApp::Impl::drawSidePane(float X, float Y, float W, float H, bool modal) {
    const float th = UI::GetTextLineHeight() + 16;
    {   // the left edge is a handle: drag it to make the pane wider or narrower (kept in the settings)
        const UI::Vec2 m = UI::GetMousePos();
        const bool overEdge = m.x >= X - 4 && m.x <= X + 4 && m.y >= Y && m.y < Y + H;
        if (!modal && overEdge && UI::IsMouseClicked(0)) sideDrag = true;
        if (sideDrag) {
            if (!UI::IsMouseDown(0)) { sideDrag = false; saveSettings(); }
            else settings.sideWidth = (int)std::max(260.0f, X + W - m.x);
        }
        if (overEdge || sideDrag) UI::SetMouseCursor(UI::MouseCursor_ResizeEW);
    }
    UI::BareNextWindow();
    if (UI::Begin((cfg.idPrefix + "_sidetabs").c_str(), X, Y, W, th)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + th), kPanel);
        dl->AddLine(UI::Vec2(X, Y), UI::Vec2(X, Y + th), kLine);
        dl->AddLine(UI::Vec2(X, Y + th - 2), UI::Vec2(X + W, Y + th - 2), kLine);   // the window's last pixel is outside its clip (OkayUI keeps a 1-px border out of a window's clip), so the line goes one in
        const char* names[] = {"Details", "Blocks"};
        const UI::Vec2 m = UI::GetMousePos();
        float x = X + 8;
        for (int i = 0; i < 2; ++i) {
            const float tw = UI::CalcTextWidth(names[i]) + 18;
            const bool on = (i == 1) == palOpen;
            if (on) dl->AddRectFilled(UI::Vec2(x, Y + 4), UI::Vec2(x + tw, Y + th - 3), kTabOn, 4.0f);
            dl->AddText(UI::Vec2(x + 9, Y + 8), on ? kText : kDim, names[i]);
            if (!modal && !on && UI::IsMouseClicked(0) && m.x >= x && m.x < x + tw && m.y >= Y && m.y < Y + th) {
                if (i == 1) { openPalette(0, 0, 0, 0); palPlaced = false; }
                else { palOpen = false; st().linkPending = false; st().wireInsOn = false; }
            }
            x += tw + 4;
        }
    }
    UI::End();
    if (palOpen) drawPalette(X, Y + th, W, H - th);
    else drawDetails(X, Y + th, W, H - th, modal);
}

// ---- the panel under the canvas ---------------------------------------------------------------------------------------------

void VisualScriptApp::Impl::drawPanel(float X, float Y, float W, float H, bool modal) {
    if (okayuiapp::BeginFilled(cfg.idPrefix + "_panel", X, Y, W, H, kPanel, true)) {
        const auto& dl = UI::GetWindowDrawList();
        vsed::VsEditState& s = st();
        vsed::VsEditGraph& g = s.g;
        // the panel's tabs
        const char* names[] = {"Problems", "Navigator", "OkayScript", "Compare"};
        const UI::Vec2 m = UI::GetMousePos();
        float x = X + 8;
        const float th = UI::GetTextLineHeight() + 8;
        for (int i = 1; i <= 4; ++i) {
            std::string label = names[i - 1];
            if (i == 1 && !s.issues.empty()) label += " (" + std::to_string(s.issues.size()) + ")";
            const float tw = UI::CalcTextWidth(label.c_str()) + 18;
            const bool on = settings.panel == i;
            if (on) dl->AddRectFilled(UI::Vec2(x, Y + 3), UI::Vec2(x + tw, Y + th), kTabOn, 4.0f);
            dl->AddText(UI::Vec2(x + 9, Y + 6), on ? kText : kDim, label.c_str());
            if (!modal && UI::IsMouseClicked(0) && m.x >= x && m.x < x + tw && m.y >= Y && m.y < Y + th) { settings.panel = i; saveSettings(); }
            x += tw + 4;
        }
        // the close mark: a square as tall as the tab row, with a tooltip (UI round 23, VS-17; it was an 18 px zone at every scale)
        const float xz = th, xw = UI::CalcTextWidth("x");
        const bool overX = m.x >= X + W - px(6.0f) - xz && m.x < X + W - px(6.0f) && m.y >= Y && m.y < Y + th;
        if (overX) dl->AddRectFilled(UI::Vec2(X + W - px(6.0f) - xz, Y + 2), UI::Vec2(X + W - px(6.0f), Y + th), kHover, 4.0f);
        dl->AddText(UI::Vec2(X + W - px(6.0f) - (xz + xw) * 0.5f, Y + (th - UI::GetTextLineHeight()) * 0.5f), overX ? kText : kDim, "x");
        if (overX) UI::SetTooltip("Close this panel (View > Panel opens it again)");
        if (!modal && overX && UI::IsMouseClicked(0)) { settings.panel = 0; saveSettings(); }
        UI::SetCursorScreenPos(UI::Vec2(X + 10, Y + th + 6));
        if (UI::BeginChild((cfg.idPrefix + "_panellist").c_str(), W - 20, std::max(20.0f, H - th - 12), false)) {
            if (settings.panel == 1) {
                if (s.issues.empty()) UI::TextDisabled("No problems found.");
                for (std::size_t i = 0; i < s.issues.size(); ++i) {
                    const okay::vs::VsIssue& is = s.issues[i];
                    const std::string row = std::string(is.severity == 0 ? "Error: " : "Warning: ") + vsed::VsPlainIssue(is.message);
                    const bool canFix = vsed::VsFixAvailable(g, is.message, is.node, is.pin, is.pinDir);
                    // UI round 23 (VS-17): Fix it sits at the row's right by its measured width, the sentence is cut before it and
                    // shows whole in a tooltip (it was cut 150 px short of the panel's edge with Fix it at a fixed 130 px from it)
                    const float listW = W - 20.0f, fixW = UI::CalcTextWidth(vsed::VsPlainFixIt()) + 12.0f;
                    const std::string shown = Fit(row, listW - (canFix ? fixW + px(16.0f) : px(12.0f)));
                    if (UI::Selectable((shown + "##vsapp_issue" + std::to_string(i)).c_str(), false) && !modal && is.node >= 0) {
                        s.sel = {is.node}; s.selected = is.node; s.focusNode = is.node;
                    }
                    if (shown != row && UI::IsItemHovered()) UI::SetTooltip("%s", row.c_str());
                    if (canFix) {
                        UI::SameLine(std::max(0.0f, listW - fixW - px(4.0f)));
                        if (UI::SmallButton((std::string(vsed::VsPlainFixIt()) + "##vsapp_fixit" + std::to_string(i)).c_str()) && !modal) {
                            vsed::VsFixIssue(g, is.message, is.node, is.pin, is.pinDir);
                            break;   // the list is made again next frame
                        }
                    }
                }
            } else if (settings.panel == 2) {
                vsed::VsNavigator& nav = vsed::Navigator();
                UI::SetNextItemWidth(std::min(320.0f, W * 0.4f));
                if (nav.text[0] && !navBuf[0]) std::snprintf(navBuf, sizeof navBuf, "%s", nav.text);
                UI::InputTextWithHint("##vsapp_navq", "a block type, variable, event or function", navBuf, (int)sizeof navBuf);
                const char* kinds[] = {"Block type", "Variable", "Event", "Function"};
                const float listRight = X + W - 10.0f, gap = px(8.0f);
                for (int k = 0; k < 4; ++k) {   // the buttons wrap to the next line when the panel is narrow (UI round 23, VS-17)
                    if (okaypanels::FitsOnLine(UI::GetItemRectMax().x, gap, UI::CalcTextWidth(kinds[k]) + 24.0f, listRight)) UI::SameLine(0.0f, gap);
                    if (UI::Button((std::string(kinds[k]) + "##vsapp_navk").c_str()) && !modal && navBuf[0]) {
                        vsed::VsRefQuery q; q.kind = (vsed::VsFindWhat)k; q.name = navBuf;
                        vsed::VsNavigatorSearch(q, root());
                    }
                }
                if (!nav.searched.empty()) UI::TextDisabled(((nav.hits.size() == 1 ? std::string("1 place uses ") : std::to_string(nav.hits.size()) + " places use ") + nav.searched).c_str());
                for (std::size_t i = 0; i < nav.hits.size() && i < 400; ++i) {
                    const vsed::VsRefHit& h = nav.hits[i];
                    const std::string row = FileName(h.path) + ": " + h.type + (h.arg.empty() ? std::string() : " " + h.arg) + " (" + h.role + ")";
                    if (UI::Selectable((Fit(row, W - 40) + "##vsapp_ref" + std::to_string(i)).c_str(), false) && !modal) vsed::VsJumpTo(h.path, h.node);
                }
                const auto bmIt = vsed::Bookmarks().byPath.find(g.path);
                if (!g.path.empty() && bmIt != vsed::Bookmarks().byPath.end() && !bmIt->second.empty()) {
                    UI::Spacing(6);
                    UI::TextUnformatted("Bookmarks");
                    for (const vsed::VsBookmark& b : bmIt->second)
                        if (UI::Selectable(("#" + std::to_string(b.node) + " " + b.label + "##vsapp_bm").c_str(), false) && !modal) vsed::VsJumpTo(g.path, b.node);
                }
                const vsed::VsWatchList& watches = vsed::VsIde(s).watches;
                if (!watches.items.empty()) {
                    UI::Spacing(6);
                    UI::TextUnformatted("Watches");
                    const okay::vs::NodeGraph* live = cfg.liveGraph ? cfg.liveGraph(g.path) : nullptr;
                    for (const vsed::VsWatchRow& r : vsed::VsWatchRows(g, live, watches))
                        UI::TextUnformatted((r.label + " = " + (r.known ? r.value : std::string("(not run yet)"))).c_str());
                }
            } else if (settings.panel == 3) {
                std::string now = g.toText();
                if (now != codeFor) { codeText = vsed::CompileToOkayScript(g); codeFor = std::move(now); }   // made again only after an edit
                const std::string& code = codeText;
                if (UI::SmallButton("Copy##vsapp_copycode") && !modal) { UI::SetClipboardText(code.c_str()); note("The OkayScript is on the clipboard"); }
                std::size_t a = 0;
                int lines = 0;
                while (a < code.size() && lines < 2000) {
                    std::size_t e = code.find('\n', a);
                    if (e == std::string::npos) e = code.size();
                    const std::string line = code.substr(a, e - a);
                    UI::TextUnformatted(line.empty() ? " " : line.c_str());
                    a = e + 1;
                    ++lines;
                }
            } else if (settings.panel == 4) {
                const vsed::VsDiffView& v = vsed::DiffView();
                if (!v.open || v.path != g.path) UI::TextDisabled("File > Compare with Saved File shows what changed since the graph was last saved.");
                else {
                    const std::vector<std::string> rows = compareRows();
                    UI::TextDisabled(("Against " + v.label + ": " + (rows.empty() ? std::string("no changes") : okayscriptide::CountOf((int)rows.size(), "change", "changes"))).c_str());
                    for (const std::string& r : rows) UI::TextUnformatted(r.c_str());
                }
            }
        }
        UI::EndChild();
    }
    UI::End();
}

// ---- the debugger's bar while the game is paused -----------------------------------------------------------------------------

// UI round 23 (audit item VS-08): the buttons by their measured widths, on the right of the line; the key names leave the labels
// first, then the buttons wrap under the line and the bar grows (FitPausedBar). The line is cut with its whole text in a tooltip.
// Before, the buttons started at 47% of the bar and ran off its right edge in a narrow window.
namespace {
struct PausedButton { const char* label; const char* brief; const char* tip; };
std::vector<PausedButton> PausedButtons(bool openIts, bool stopPlay) {
    std::vector<PausedButton> b;
    if (openIts) b.push_back({"Open Its Graph", "Open Its Graph", "Open the graph the game stopped in"});
    b.push_back({"Continue (F5)", "Continue", "Run on to the next breakpoint (F5)"});
    b.push_back({"Step (F10)", "Step", "Run this step and stop at the next one (F10)"});
    b.push_back({"Step Into (F11)", "Step Into", "Go into a function call (F11)"});
    b.push_back({"Step Out", "Step Out", "Run to the end of this function (Shift+F11)"});
    if (stopPlay) b.push_back({"Stop Play", "Stop Play", "Stop the game"});
    return b;
}
}  // namespace

PausedBarFit VisualScriptApp::Impl::pausedBarFit(float W) const {
    const vsed::VsDebugView& dv = vsed::DebugView();
    std::vector<float> longW, shortW;
    for (const PausedButton& b : PausedButtons(dv.key != vsed::State().g.path, (bool)cfg.stopPlay)) {
        longW.push_back(SmallButtonWidth(b.label));
        shortW.push_back(SmallButtonWidth(b.brief));
    }
    return FitPausedBar(longW, shortW, px(6.0f), W, px(10.0f), px(160.0f));
}

void VisualScriptApp::Impl::drawDebugBar(float X, float Y, float W, float h) {
    vsed::VsDebugView& dv = vsed::DebugView();
    UI::BareNextWindow();
    if (UI::Begin((cfg.idPrefix + "_debug").c_str(), X, Y, W, h)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + h), Rgb(77, 61, 20));
        const PausedBarFit fit = pausedBarFit(W);
        const float rowH = h / (float)std::max(1, fit.rows);
        const vsed::VsDef* sd = vsed::FindDef(dv.nodeType);
        const std::string where = "Paused at " + std::string(sd ? sd->title : dv.nodeType.c_str()) + " (#" + std::to_string(dv.node) +
                                  ") on '" + dv.object + "', " + (dv.event.empty() ? std::string("?") : dv.event);
        const std::string shown = Fit(where, fit.textRoom);
        const UI::Vec2 tp(X + px(10.0f), Y + (rowH - UI::GetTextLineHeight()) * 0.5f);
        dl->AddText(tp, Rgb(255, 210, 76), shown.c_str());
        if (shown != where && UI::IsMouseHoveringRect(tp, UI::Vec2(tp.x + fit.textRoom, tp.y + UI::GetTextLineHeight()))) UI::SetTooltip("%s", where.c_str());
        using S = okay::vs::VsDebugger::Step;
        auto go = [&](S step) { okay::vs::VsDebugger::Get().RequestStep(step); dv.resume = true; };
        const std::vector<PausedButton> buttons = PausedButtons(dv.key != st().g.path, (bool)cfg.stopPlay);
        const float bh = UI::GetTextLineHeight() + 6.0f;
        debugButtons.clear();
        for (std::size_t i = 0; i < buttons.size() && i < fit.x.size(); ++i) {
            const PausedButton& b = buttons[i];
            const float bx = X + fit.x[i], by = Y + rowH * (float)fit.row[i] + (rowH - bh) * 0.5f;
            UI::SetCursorScreenPos(UI::Vec2(bx, by));
            const std::string label = std::string(fit.shortLabels ? b.brief : b.label) + "##vsapp_dbg" + std::to_string(i);
            const bool hit = UI::SmallButton(label.c_str());
            debugButtons.push_back(Rect{bx, by, bx + SmallButtonWidth(fit.shortLabels ? b.brief : b.label), by + bh});
            if (UI::IsItemHovered()) UI::SetTooltip("%s", b.tip);
            if (!hit) continue;
            const std::string what = b.label;
            if (what == "Open Its Graph") { vsed::OpenFile(dv.key); dv.focusPending = true; }
            else if (what == "Continue (F5)") go(S::None);
            else if (what == "Step (F10)") go(S::Over);
            else if (what == "Step Into (F11)") go(S::Into);
            else if (what == "Step Out") go(S::Out);
            else if (what == "Stop Play" && cfg.stopPlay) cfg.stopPlay();
        }
    }
    UI::End();
}

// ---- the status line --------------------------------------------------------------------------------------------------------

void VisualScriptApp::Impl::drawStatus(float X, float Y, float W, float h) {
    UI::BareNextWindow();
    if (UI::Begin((cfg.idPrefix + "_status").c_str(), X, Y, W, h)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + h), kStrip);
        const vsed::VsEditState& s = st();
        int errors = 0, warnings = 0;
        for (const auto& is : s.issues) (is.severity == 0 ? errors : warnings)++;
        // UI round 23 (VS-18): a count of one in the singular ("1 block", "1 warning"), with the Script Editor's CountOf
        using okayscriptide::CountOf;
        const std::string rightText = CountOf((int)s.g.nodes.size(), "block", "blocks") + "   " + CountOf(errors, "error", "errors") + ", " +
                                      CountOf(warnings, "warning", "warnings") + "   Zoom " + std::to_string((int)(s.zoom * 100.0f + 0.5f)) + "%";
        const char* right = rightText.c_str();
        const float rw = UI::CalcTextWidth(right);
        const float ty = Y + (h - UI::GetTextLineHeight()) * 0.5f;
        dl->AddText(UI::Vec2(X + W - rw - 10, ty), errors ? kError : kDim, right);
        std::string left = !s.refuseMsg.empty() && s.refuseTime > 0 ? s.refuseMsg : notice;
        if (left.empty()) left = s.g.path.empty() ? std::string("Untitled graph") : s.g.path;
        dl->AddText(UI::Vec2(X + 10, ty), !s.refuseMsg.empty() && s.refuseTime > 0 ? kWarn : kDim, Fit(left, W - rw - 40).c_str());
    }
    UI::End();
}

// ---- the dialogs --------------------------------------------------------------------------------------------------------------

void VisualScriptApp::Impl::drawOpenBox(float X, float Y, float W, float H) {
    float bx = 0, by = 0;
    const float bw = px(620.0f), bh = std::min(px(360.0f), std::max(px(240.0f), H - px(40.0f)));   // every size here: 100% times the UI scale, once
    if (beginDialog(cfg.idPrefix + "_open", X, Y, W, H, bw, bh, bx, by)) {
        const float iw = std::min(bw, W - px(20.0f)) - px(28.0f);   // the box's inside width (its padding both sides)
        UI::SetCursorScreenPos(UI::Vec2(bx, by));
        UI::TextUnformatted("Open a graph (.okayvs)");
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(4.0f)));
        UI::SetNextItemWidth(std::min(bw, W - px(20.0f)) - px(cfg.pickFile ? 120.0f : 30.0f));
        if (openFocus) { UI::SetKeyboardFocusHere(); openFocus = false; }
        const bool enter = UI::InputTextWithHint("##vsapp_openpath", "a file, or filter the list", openBuf, (int)sizeof openBuf, UI::InputText_EnterReturnsTrue);
        if (cfg.pickFile) {
            UI::SameLine();
            if (UI::Button("Browse...")) {
                cfg.pickFile(folder, [this](const std::string& p) { if (!p.empty()) { openFile(p); openBox = false; } });
            }
        }
        // the folder's graphs, filtered by what is typed
        const std::vector<std::string>& files = openFiles;
        std::string want = openBuf;
        for (char& c : want) c = (char)std::tolower((unsigned char)c);
        std::vector<std::string> shown;
        for (const std::string& f : files) {
            std::string low = f;
            for (char& c : low) c = (char)std::tolower((unsigned char)c);
            if (want.empty() || low.find(want) != std::string::npos) shown.push_back(f);
        }
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(4.0f)));
        // the list takes what is left above the buttons' row and the box's bottom padding
        const float listH = dialogListHeight(bh, px(110.0f), by, UI::GetCursorScreenPos().y);
        if (UI::BeginChild((cfg.idPrefix + "_openlist").c_str(), iw, listH, true)) {
            if (folder.empty()) UI::TextDisabled("No folder is open: type the path of a graph file.");
            else if (shown.empty()) UI::TextDisabled("No graph matches.");
            for (std::size_t i = 0; i < shown.size() && i < 300; ++i) {
                std::error_code ec;
                const std::string rel = fs::relative(fs::u8path(shown[i]), fs::u8path(folder), ec).generic_u8string();
                if (UI::Selectable(((ec || rel.empty() ? shown[i] : rel) + "##vsapp_of" + std::to_string(i)).c_str(), false)) { openFile(shown[i]); openBox = false; }
            }
        }
        UI::EndChild();
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(6.0f)));
        if ((UI::Button("Open") || enter) && openBuf[0]) {
            std::string p = openBuf;
            if (!fs::is_regular_file(fs::u8path(p)) && shown.size() == 1) p = shown[0];
            if (openFile(p)) openBox = false;
        }
        UI::SameLine();
        if (UI::Button("Cancel##vsapp_open") || UI::IsKeyPressed(UI::KeyId_Escape, false)) openBox = false;
    }
    UI::End();
}

void VisualScriptApp::Impl::drawSaveAsBox(float X, float Y, float W, float H) {
    float bx = 0, by = 0;
    if (beginDialog(cfg.idPrefix + "_saveas", X, Y, W, H, px(620.0f), dialogHeight(1, 120.0f), bx, by)) {
        UI::SetCursorScreenPos(UI::Vec2(bx, by));
        UI::TextUnformatted("Save the graph as");
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(4.0f)));
        UI::SetNextItemWidth(std::min(px(590.0f), W - px(50.0f)));
        if (saveAsFocus) { UI::SetKeyboardFocusHere(); saveAsFocus = false; }
        const bool enter = UI::InputText("##vsapp_saveas", saveAsBuf, (int)sizeof saveAsBuf, UI::InputText_EnterReturnsTrue);
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(6.0f)));
        if ((UI::Button("Save##vsapp_saveas") || enter) && saveAsBuf[0]) { if (saveTabAs(saveAsTab, saveAsBuf)) saveAsBox = false; }
        UI::SameLine();
        if (UI::Button("Cancel##vsapp_saveas") || UI::IsKeyPressed(UI::KeyId_Escape, false)) saveAsBox = false;
    }
    UI::End();
}

void VisualScriptApp::Impl::drawPrompt(float X, float Y, float W, float H) {
    float bx = 0, by = 0;
    if (beginDialog(cfg.idPrefix + "_prompt", X, Y, W, H, px(480.0f), dialogHeight(0, 104.0f, 10.0f), bx, by)) {
        std::string question;
        vsed::VsSession& ses = vsed::Session();
        if (promptQuit || promptMode >= 2) {
            int n = 0;
            for (int i = 0; i < (int)ses.tabs.size(); ++i) if (ses.tabs[(std::size_t)i]->g.dirty && !(promptMode == 2 && i == promptTab)) ++n;
            question = std::to_string(n) + (n == 1 ? " graph has" : " graphs have") + " changes that are not saved." +
                       (promptMode >= 2 ? " Save before closing?" : "");
        } else {
            const bool ok = promptTab >= 0 && promptTab < (int)ses.tabs.size();
            question = "Save the changes to " + (ok ? vsed::VsTabTitle(*ses.tabs[(std::size_t)promptTab]) : std::string("the graph")) + " before closing it?";
        }
        UI::SetCursorScreenPos(UI::Vec2(bx, by));
        UI::TextUnformatted(Fit(question, px(450.0f)).c_str());
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(10.0f)));
        int answer = -1;
        if (UI::Button(promptQuit ? "Save All and Quit" : "Save##vsapp_prompt")) answer = 0;
        UI::SameLine();
        if (UI::Button(promptQuit ? "Quit Without Saving" : "Don't Save")) answer = 1;   // (Close Others / Close All: close them unsaved)
        UI::SameLine();
        if (UI::Button("Cancel##vsapp_prompt") || UI::IsKeyPressed(UI::KeyId_Escape, false)) answer = 2;
        if (answer >= 0) answerPrompt(answer);
    }
    UI::End();
}

void VisualScriptApp::Impl::drawRenameBox(float X, float Y, float W, float H) {
    vsed::VsEditState& s = st();
    if (s.renameComment < 0 || s.renameComment >= (int)s.g.comments.size()) { renameBox = false; return; }
    float bx = 0, by = 0;
    if (beginDialog(cfg.idPrefix + "_rename", X, Y, W, H, px(420.0f), dialogHeight(1, 104.0f), bx, by)) {
        UI::SetCursorScreenPos(UI::Vec2(bx, by));
        UI::TextUnformatted("Comment");
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(4.0f)));
        UI::SetNextItemWidth(std::min(px(390.0f), W - px(50.0f)));
        UI::SetKeyboardFocusHere();
        const bool enter = UI::InputText("##vsapp_rename", s.renameBuf, (int)sizeof s.renameBuf, UI::InputText_EnterReturnsTrue);
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(6.0f)));
        if (UI::Button("OK##vsapp_rename") || enter) {
            s.g.comments[(std::size_t)s.renameComment].text = s.renameBuf; s.g.dirty = true;
            s.renameComment = -1; renameBox = false;
        }
        UI::SameLine();
        if (UI::Button("Cancel##vsapp_rename") || UI::IsKeyPressed(UI::KeyId_Escape, false)) { s.renameComment = -1; renameBox = false; }
    }
    UI::End();
}

// ---- shortcuts ---------------------------------------------------------------------------------------------------------------

void VisualScriptApp::Impl::shortcuts(bool modal) {
    const UI::Input& in = UI::GetFrameInput();
    const bool ctrl = in.ctrl, shift = in.shift, alt = UI::IsKeyDown(UI::KeyId_Alt);
    if (ctrl && !alt) UI::GetIO().InputQueueCharacters.resize(0);   // Ctrl+<key> is a shortcut, never typing
    if (modal) return;
    auto key = [](UI::KeyId k) { return UI::IsKeyPressed(k, false); };
    vsed::VsSession& ses = vsed::Session();
    vsed::VsEditState& s = st();
    // the file keys work wherever the keyboard is
    if (ctrl && shift && key(UI::KeyId_S)) { for (int i = 0; i < (int)ses.tabs.size(); ++i) if (ses.tabs[(std::size_t)i]->g.dirty) saveTab(i); return; }
    if (ctrl && key(UI::KeyId_S)) { saveTab(ses.active); return; }
    if (ctrl && key(UI::KeyId_N)) { vsed::NewGraph(true); return; }
    if (ctrl && key(UI::KeyId_O)) { openBox = true; openFocus = true; openBuf[0] = 0; openFiles = folder.empty() ? std::vector<std::string>() : vsed::VsProjectGraphFiles(folder, 2000); return; }
    if (ctrl && shift && key(UI::KeyId_T)) { vsed::VsReopenClosedGraph(); return; }
    if (ctrl && (key(UI::KeyId_W) || key(UI::KeyId_F4))) { requestClose(ses.active); return; }
    if (ctrl && key(UI::KeyId_Tab) && ses.tabs.size() > 1) { ses.active = (ses.active + (shift ? (int)ses.tabs.size() - 1 : 1)) % (int)ses.tabs.size(); return; }
    if (ctrl && key(UI::KeyId_Q) && cfg.quitItem) { requestQuit(); return; }
    if (vsed::DebugView().stopped) {
        using S = okay::vs::VsDebugger::Step;
        auto go = [&](S step) { okay::vs::VsDebugger::Get().RequestStep(step); vsed::DebugView().resume = true; };
        if (key(UI::KeyId_F5)) go(S::None);
        else if (key(UI::KeyId_F10)) go(S::Over);
        else if (key(UI::KeyId_F11)) go(shift ? S::Out : S::Into);
    }
    if (UI::WantsTextInput() || !keyWait.empty()) return;   // (the Blocks tab's search field has the keyboard while it is typed in)   // a field has the keyboard (or a key field waits for a key)
    if (!canvasFocused) return;
    if (ctrl && !shift && key(UI::KeyId_Z)) { undo(); return; }
    if ((ctrl && key(UI::KeyId_Y)) || (ctrl && shift && key(UI::KeyId_Z))) { redo(); return; }
    if (ctrl && key(UI::KeyId_A)) { s.sel.clear(); for (const auto& n : s.g.nodes) s.sel.insert(n.id); return; }
    const bool any = !s.sel.empty();
    if (ctrl && key(UI::KeyId_C) && any) { UI::SetClipboardText(vsed::VsSelectionText(s.g, s.sel).c_str()); note("Copied " + okayscriptide::CountOf((int)s.sel.size(), "block", "blocks")); return; }
    if (ctrl && key(UI::KeyId_X) && any) { UI::SetClipboardText(vsed::VsSelectionText(s.g, s.sel).c_str()); vsed::VsDeleteBlocks(s.g, s.sel, true); s.sel.clear(); s.selected = -1; return; }
    if (ctrl && key(UI::KeyId_V)) {
        const UI::Vec2 m = UI::GetMousePos();
        const UI::Vec2 w = canvas.in(m.x, m.y) ? toWorld(m.x, m.y) : toWorld((canvas.x0 + canvas.x1) * 0.5f, (canvas.y0 + canvas.y1) * 0.5f);
        const char* t = UI::GetClipboardText();
        if (t && *t) { s.sel = vsed::VsPasteText(s.g, t, w.x, w.y); s.selected = s.sel.empty() ? -1 : *s.sel.begin(); }
        return;
    }
    if (ctrl && key(UI::KeyId_D) && any) {
        const std::string t = vsed::VsSelectionText(s.g, s.sel);
        float x = 0, y = 0;
        if (const vsed::VsEditNode* n = s.g.find(s.selected >= 0 ? s.selected : *s.sel.begin())) { x = n->x + 40.0f; y = n->y + 40.0f; }
        s.sel = vsed::VsPasteText(s.g, t, x, y);
        s.selected = s.sel.empty() ? -1 : *s.sel.begin();
        return;
    }
    if ((key(UI::KeyId_Delete) || key(UI::KeyId_Backspace)) && any) { vsed::VsDeleteBlocks(s.g, s.sel, shift); s.sel.clear(); s.selected = -1; return; }   // Shift: cut, not join
    if (ctrl && key(UI::KeyId_Equal)) { s.zoom = std::clamp(s.zoom * 1.12f, 0.28f, 2.2f); return; }
    if (ctrl && key(UI::KeyId_Minus)) { s.zoom = std::clamp(s.zoom / 1.12f, 0.28f, 2.2f); return; }
    if (ctrl && key(UI::KeyId_0)) { s.zoom = 1.0f; return; }
    if (!ctrl && !alt && key(UI::KeyId_Home)) { frameAll(false); return; }
    if (!ctrl && !alt && !shift && key(UI::KeyId_F)) { frameAll(any); return; }
    if (!ctrl && !alt && !shift && key(UI::KeyId_C)) {
        const UI::Vec2 c = toWorld((canvas.x0 + canvas.x1) * 0.5f, (canvas.y0 + canvas.y1) * 0.5f);
        vsed::VsCommentAround(s, c.x, c.y);
        renameBox = true;
        return;
    }
    if (!ctrl && !alt && !shift && key(UI::KeyId_F7)) { checkNow(); settings.panel = 1; note(std::to_string(s.issues.size()) + " problems"); return; }
    if (!ctrl && !alt && !shift && key(UI::KeyId_F9) && any) {
        if (s.g.path.empty()) note("Save the graph to a file first: breakpoints are kept per graph file.", 1);
        else for (int id : s.sel) okay::vs::VsDebugger::Get().ToggleBreakpoint(s.g.path, id);
        return;
    }
    if (!ctrl && !alt && (key(UI::KeyId_Space) || key(UI::KeyId_Tab))) {
        const UI::Vec2 m = UI::GetMousePos();
        const bool inside = canvas.in(m.x, m.y);
        const float sx = inside ? m.x : (canvas.x0 + canvas.x1) * 0.5f, sy = inside ? m.y : (canvas.y0 + canvas.y1) * 0.5f;
        const UI::Vec2 w = toWorld(sx, sy);
        openPalette(sx, sy, w.x, w.y);
        return;
    }
    if (alt && !ctrl && key(UI::KeyId_Enter) && s.selected >= 0) {   // the block's first quick fix
        const auto fixes = vsed::VsQuickFixesFor(s.g, s.issues, s.selected);
        if (!fixes.empty()) vsed::VsApplyQuickFix(s.g, fixes.front());
        return;
    }
    // The IDE commands, by the keys VsCommands() lists for them (Shift+A align left, Q straighten, Ctrl+B bookmark, F2 ...).
    static const std::pair<UI::KeyId, const char*> kNamed[] = {
        {UI::KeyId_A, "A"}, {UI::KeyId_B, "B"}, {UI::KeyId_D, "D"}, {UI::KeyId_F, "F"}, {UI::KeyId_H, "H"}, {UI::KeyId_L, "L"},
        {UI::KeyId_Q, "Q"}, {UI::KeyId_S, "S"}, {UI::KeyId_V, "V"}, {UI::KeyId_W, "W"}, {UI::KeyId_F2, "F2"}, {UI::KeyId_F12, "F12"}};
    for (const auto& k : kNamed) {
        if (!key(k.first)) continue;
        const std::string keys = std::string(ctrl ? "Ctrl+" : "") + (shift ? "Shift+" : "") + (alt ? "Alt+" : "") + k.second;
        for (const vsed::VsCommand& c : vsed::VsCommands())
            if (keys == c.shortcut) {
                if (!vsed::VsRunCommand(s, c.id, root())) note(std::string(c.title) + ": nothing to do here", 1);
                if (std::strcmp(c.id, "vs.findReferences") == 0 || std::strcmp(c.id, "vs.findInGraphs") == 0) settings.panel = 2;
                return;
            }
    }
}

// ---- one frame ----------------------------------------------------------------------------------------------------------------

// Custom nodes: the project's scripts that declare nodes are found (when the folder changes, then every few seconds for new
// files) and the loaded ones reloaded when saved (hot reload: the open graphs' nodes, the palette and the checks follow).
void VisualScriptApp::Impl::followCustomNodes(bool rescan) {
    const double now = UI::GetTime();
    if (rescan || customScanAt < 0 || now - customScanAt > 5.0) {
        customScanAt = now;
        const std::string p = project();
        if (!p.empty()) okay::vs::ScanCustomNodeFolder(p);
    }
    okay::vs::PollCustomNodeScripts();
    static int seen = -1;
    if (const int rev = okay::vs::CustomNodesRevision(); rev != seen) {
        seen = rev;
        for (auto& tab : vsed::Session().tabs) if (tab) tab->checkedText.clear();   // the pins may have changed: check again
        palBuiltFor = "\x01";
    }
}

void VisualScriptApp::Impl::frame(float X, float Y, float W, float H) {
    struct InFrame { bool& b; explicit InFrame(bool& x) : b(x) { b = true; } ~InFrame() { b = false; } } inFrameScope(inFrame);
    app = Rect{X, Y, X + W, Y + H};
    lastMenu = Rect{};      // what a test reads back of this frame: set again when drawn
    pickRows.clear();
    pumpWork(cfg.workBudgetMs);   // the loading bars' work: a slice of it every frame
    const bool modal = modalOpen();
    // UI round 23 (VS-19): the canvas has the keys from the start, and takes them back when a graph is opened or made, a dialog
    // closes or a menu command ran, while no text field has the keyboard. Before, Space and Delete did nothing until the canvas was
    // clicked once.
    if (!UI::WantsTextInput() && keyWait.empty()) {
        if (st().tabId != focusTab || (wasModal && !modal) || menuClosed) canvasFocused = true;
    }
    focusTab = st().tabId;
    wasModal = modal;
    menuClosed = false;
    shortcuts(modal);
    followCustomNodes(false);
    vsed::VsEditState& s = st();   // only until the panels are drawn: they can close this tab (see VsTrackUndo below)
    if (UI::GetTime() - lastCheckAt > 0.25) { lastCheckAt = UI::GetTime(); checkNow(); }   // checked again only when the graph changed
    if (s.refuseTime > 0) s.refuseTime -= UI::GetIO().DeltaTime > 0 ? UI::GetIO().DeltaTime : 1.0f / 60.0f;
    vsed::VsDebugView& dv = vsed::DebugView();
    if (dv.stopped && dv.focusPending && dv.key == s.g.path) { s.focusNode = dv.node; s.sel = {dv.node}; s.selected = dv.node; dv.focusPending = false; }
    // the editor: names and paths in the file become references once the scene says what they point at (older files still run)
    if (okay::editor::EditorState* e = ed()) if (vsed::VsUpgradeGraph(s.g, e->scene())) s.g.dirty = true;
    okay::vs::NodeGraph::Tracing() = true;   // run counts and the last values, so a running graph can be watched
    refreshLive();
    vsed::VsUpdateFlashes(s, live, UI::GetIO().DeltaTime > 0 ? UI::GetIO().DeltaTime : 1.0f / 60.0f);

    // The menu row, the tab strip and the status line grow when their text would be cut (UI round 12, audit item 47; the same rule as
    // the Script Editor's, ScriptIdeRows.hpp FitFixedRows): in the editor at 150% the menu bar is 48 px, so the 26 px menu row cut its
    // words in half. The other sizes are written for 100% and follow the host's UI scale (px); at 1 every number is the old one.
    const okayscriptide::FixedRows fixedRows = okayscriptide::FitFixedRows(UI::GetTextLineHeight(), UI::GetFrameHeight());
    const float workH = workRowH() * (float)work().size();
    // the paused bar: one row, or more when its buttons wrap in a narrow window (UI round 23, VS-08)
    const float dbgRow = std::max(px(30.0f), std::ceil(UI::GetFrameHeight() + px(6.0f)));
    const float menuH = fixedRows.menu, tabH = fixedRows.tabs, stH = fixedRows.status, statusH = stH + workH,
                dbgH = dv.stopped ? dbgRow * (float)pausedBarFit(W).rows : 0.0f;
    // The Details / Blocks pane: roomy by default (the owner: "its to cramped and clamped"), and as wide as its left edge was dragged
    // (kept in the settings). UI round 23 (VS-06): the canvas keeps at least 240 px times the scale (LayVsPanes). The 100% widths too
    // (UI round 16: Frame All's floor needs the canvas's width with the panes at 100%; a dragged pane keeps its width).
    const VsPaneWidths panes = LayVsPanes(W, uiScale, settings.showDetails, settings.showOutline, palOpen, (float)settings.sideWidth);
    const VsPaneWidths panes100 = LayVsPanes(W, 1.0f, settings.showDetails, settings.showOutline, palOpen, (float)settings.sideWidth);
    const float detailsW = panes.side, outlineW = panes.outline;
    canvasMore100 = std::max(0.0f, (panes.side + panes.outline) - (panes100.side + panes100.outline));
    const float panelH = settings.panel == 0 ? 0.0f : std::min(px(260.0f), std::max(px(130.0f), H * 0.3f));
    const float bodyY = Y + menuH + tabH + dbgH, bodyH = std::max(40.0f, H - menuH - tabH - dbgH - statusH);
    drawMenu(X, Y, W, menuH);
    drawTabs(X, Y + menuH, W, tabH, modal);
    if (dbgH > 0) drawDebugBar(X, Y + menuH + tabH, W, dbgH);
    const float cw = std::max(1.0f, panes.canvas);
    if (outlineW > 0) drawOutline(X, bodyY, outlineW, bodyH - panelH, modal);
    drawCanvas(X + outlineW, bodyY, cw, std::max(30.0f, bodyH - panelH), modal);
    if (detailsW > 0) drawSidePane(X + outlineW + cw, bodyY, detailsW, bodyH - panelH, modal);
    if (panelH > 0) drawPanel(X, bodyY + bodyH - panelH, W, panelH, modal);
    if (workH > 0) drawWork(X, Y + H - statusH, W, workH);
    drawStatus(X, Y + H - stH, W, stH);
    if (!modal) drawHelpCard(modal);
    if (nodeMenu >= 0) drawNodeMenu();
    if (tabMenu >= 0) drawTabMenu();
    if (commentMenu >= 0) drawCommentMenu();
    if (connectNode >= 0) drawConnectMenu();
    if (recipeBox) drawRecipeBox(X, Y, W, H);
    if (templateBox) drawTemplateBox(X, Y, W, H);
    if (builderBox) drawBuilderBox(X, Y, W, H);
    if (openBox) drawOpenBox(X, Y, W, H);
    if (saveAsBox) drawSaveAsBox(X, Y, W, H);
    if (renameBox) drawRenameBox(X, Y, W, H);
    if (promptOpen) drawPrompt(X, Y, W, H);
    // The tab on screen now, not `s`: the tab strip, the menus or the save prompt above may have closed the tab this frame started
    // with (its x, a middle click, Don't Save), and `s` then points at freed memory (crash 9189c5556c2cf192, v2.904.0.781).
    vsed::VsTrackUndo(st(), !UI::IsMouseDown(0) && !UI::IsAnyItemActive());
    wantsKeys = canvasFocused || UI::WantsTextInput() || modalOpen() || !keyWait.empty();
    menuClosed = menuOpenLast && !menuOpenNow;
    menuOpenLast = menuOpenNow;
    menuOpenNow = false;
}

// ---- VisualScriptApp ------------------------------------------------------------------------------------------------------------

VisualScriptApp::VisualScriptApp(Config config) : m(new Impl(std::move(config))) {}
VisualScriptApp::~VisualScriptApp() { m->saveSettings(); }

bool VisualScriptApp::OpenFolder(const std::string& folder) {
    std::error_code ec;
    if (!fs::is_directory(fs::u8path(folder), ec)) return false;
    const fs::path a = fs::weakly_canonical(fs::u8path(folder), ec);
    m->folder = (ec ? fs::u8path(folder) : a).generic_u8string();
    m->settings.lastFolder = m->folder;
    m->saveSettings();
    m->customScanAt = -1.0;   // its custom-node scripts are looked for on the next frame
    return true;
}
bool VisualScriptApp::OpenFile(const std::string& path) { return m->openFile(path); }
bool VisualScriptApp::BeginOpenFile(const std::string& path) {
    m->inFrame = true;   // as a frame's Open does: a large graph is built by the next frames
    const bool ok = m->openFile(path);
    m->inFrame = false;
    return ok;
}
bool VisualScriptApp::OpenPath(const std::string& path) {
    std::error_code ec;
    if (fs::is_directory(fs::u8path(path), ec)) return OpenFolder(path);
    if (!fs::is_regular_file(fs::u8path(path), ec)) return false;
    if (m->folder.empty()) OpenFolder(fs::u8path(path).parent_path().u8string());
    return OpenFile(path);
}
void VisualScriptApp::NewGraph(bool starter) { okay::editor::vsed::NewGraph(starter); }
bool VisualScriptApp::Save() { return m->saveTab(vsed::Session().active); }
bool VisualScriptApp::SaveAs(const std::string& path) { return m->saveTabAs(vsed::Session().active, path); }
int VisualScriptApp::SaveAll() {
    int n = 0;
    vsed::VsSession& ses = vsed::Session();
    for (int i = 0; i < (int)ses.tabs.size(); ++i) if (ses.tabs[(std::size_t)i]->g.dirty && m->saveTab(i)) ++n;
    return n;
}
void VisualScriptApp::RequestClose(int tab) { m->requestClose(tab); }
bool VisualScriptApp::ClosePromptOpen() const { return m->promptOpen; }
void VisualScriptApp::AnswerClosePrompt(int answer) { m->answerPrompt(answer); }
bool VisualScriptApp::ReopenClosed() { return vsed::VsReopenClosedGraph(); }
int VisualScriptApp::TabCount() const { vsed::State(); return (int)vsed::Session().tabs.size(); }
int VisualScriptApp::ActiveTab() const { vsed::State(); return vsed::Session().active; }
void VisualScriptApp::SetActiveTab(int index) { if (index >= 0 && index < TabCount()) vsed::Session().active = index; }
vsed::VsEditState& VisualScriptApp::Active() { return vsed::State(); }

void VisualScriptApp::OpenPalette(float worldX, float worldY) {
    const UI::Vec2 p = m->toScreen(worldX, worldY);
    m->openPalette(p.x, p.y, worldX, worldY);
}
bool VisualScriptApp::PaletteOpen() const { return m->palOpen; }
int VisualScriptApp::PaletteFirstShown() const { return m->palFirst; }
bool VisualScriptApp::MenuOnScreen(float& x0, float& y0, float& x1, float& y1, bool& scrolls) const {
    const Impl::Rect& r = m->lastMenu;
    if (r.x1 <= r.x0) return false;
    x0 = r.x0; y0 = r.y0; x1 = r.x1; y1 = r.y1; scrolls = m->lastMenuScrolls;
    return true;
}
std::vector<std::string> VisualScriptApp::PickerRows() const { return m->pickRows; }
std::string VisualScriptApp::PickerQuery() const { return m->pickQ; }
bool VisualScriptApp::PausedButtonOnScreen(int i, float& x0, float& y0, float& x1, float& y1) const {
    if (i < 0 || i >= (int)m->debugButtons.size() || !vsed::DebugView().stopped) return false;
    const Impl::Rect& r = m->debugButtons[(std::size_t)i];
    x0 = r.x0; y0 = r.y0; x1 = r.x1; y1 = r.y1;
    return true;
}
int VisualScriptApp::PaletteHighlight() const { return m->palSel; }
int VisualScriptApp::SideTab() const { return m->palOpen ? 1 : 0; }
void VisualScriptApp::ShowSideTab(int tab) {
    if (tab == 1 && !m->palOpen) m->openPalette(0, 0, 0, 0), m->palPlaced = false;
    else if (tab == 0) { m->palOpen = false; m->st().linkPending = false; m->st().wireInsOn = false; }
}
void VisualScriptApp::SetPaletteQuery(const std::string& query) {
    std::snprintf(m->palBuf, sizeof m->palBuf, "%s", query.c_str());
    m->palSel = 0;
    m->buildPalette();
}
bool VisualScriptApp::ShowPaletteTopic(const std::string& topic) {
    const int i = vsed::VsPaletteCategoryIndex(topic.c_str());
    if (i < 0) return false;
    m->palBuf[0] = 0;
    m->palSide = i;
    m->palSel = 0;
    m->buildPalette();
    return true;
}
std::vector<std::string> VisualScriptApp::PaletteRows() const {
    m->buildPalette();
    std::vector<std::string> out;
    for (const auto& r : m->palRows) out.push_back(r.title);
    return out;
}
std::vector<std::string> VisualScriptApp::PaletteTypes() const {
    m->buildPalette();
    std::vector<std::string> out;
    for (const auto& r : m->palRows) out.push_back(r.def && r.def->type ? r.def->type : "");
    return out;
}
bool VisualScriptApp::PickPaletteRow(std::size_t index) { m->buildPalette(); return m->pickPalette(index); }
int VisualScriptApp::AddBlock(const std::string& type, float x, float y) {
    const vsed::VsDef* d = vsed::FindDef(type);
    if (!d) return -1;
    vsed::VsEditState& s = m->st();
    s.paletteWorld = vsed::VsPoint(x, y);
    return vsed::VsAddFromPalette(s, *d);
}
bool VisualScriptApp::OpenDialog(const std::string& which) {
    Impl& i = *m;
    vsed::VsSession& ses = vsed::Session();
    if (which == "open") {
        i.openBox = true; i.openFocus = true; i.openBuf[0] = 0;
        i.openFiles = i.folder.empty() ? std::vector<std::string>() : vsed::VsProjectGraphFiles(i.folder, 2000);
    } else if (which == "saveas") {
        i.saveAsTab = ses.active; i.saveAsBox = true; i.saveAsFocus = true;
        std::snprintf(i.saveAsBuf, sizeof i.saveAsBuf, "%s", i.st().g.path.empty() ? "Assets/Untitled.okayvs" : i.st().g.path.c_str());
    } else if (which == "prompt") {
        i.promptOpen = true; i.promptQuit = false; i.promptTab = ses.active; i.promptMode = 0;
    } else if (which == "rename") {
        const UI::Vec2 c = i.toWorld((i.canvas.x0 + i.canvas.x1) * 0.5f, (i.canvas.y0 + i.canvas.y1) * 0.5f);
        vsed::VsCommentAround(i.st(), c.x, c.y);
        i.renameBox = true;
    } else if (which == "recipes") {
        i.recipeBox = true;
    } else if (which == "templates") {
        i.templateBox = true; i.tplBuf[0] = 0;
    } else if (which == "builder") {
        i.openBuilder(0);
    } else {
        return false;
    }
    return true;
}
bool VisualScriptApp::RunCommand(const std::string& id) { return vsed::VsRunCommand(m->st(), id, m->root()); }
bool VisualScriptApp::Undo() { const std::size_t n = m->st().undo.size(); m->undo(); return m->st().undo.size() != n; }
bool VisualScriptApp::Redo() { const std::size_t n = m->st().redo.size(); m->redo(); return m->st().redo.size() != n; }
void VisualScriptApp::SelectAll() { vsed::VsEditState& s = m->st(); s.sel.clear(); for (const auto& n : s.g.nodes) s.sel.insert(n.id); }
bool VisualScriptApp::CopySelection() {
    vsed::VsEditState& s = m->st();
    if (s.sel.empty()) return false;
    UI::SetClipboardText(vsed::VsSelectionText(s.g, s.sel).c_str());
    return true;
}
bool VisualScriptApp::PasteClipboard() {
    vsed::VsEditState& s = m->st();
    const char* t = UI::GetClipboardText();
    if (!t || !*t) return false;
    const UI::Vec2 c = m->toWorld((m->canvas.x0 + m->canvas.x1) * 0.5f, (m->canvas.y0 + m->canvas.y1) * 0.5f);
    s.sel = vsed::VsPasteText(s.g, t, c.x, c.y);
    s.selected = s.sel.empty() ? -1 : *s.sel.begin();
    return !s.sel.empty();
}
bool VisualScriptApp::DuplicateSelection() {
    vsed::VsEditState& s = m->st();
    if (s.sel.empty()) return false;
    const std::string t = vsed::VsSelectionText(s.g, s.sel);
    const vsed::VsEditNode* n = s.g.find(*s.sel.begin());
    s.sel = vsed::VsPasteText(s.g, t, n ? n->x + 40.0f : 0.0f, n ? n->y + 40.0f : 0.0f);
    s.selected = s.sel.empty() ? -1 : *s.sel.begin();
    return !s.sel.empty();
}
int VisualScriptApp::DeleteSelection() {
    vsed::VsEditState& s = m->st();
    const int n = vsed::VsDeleteBlocks(s.g, s.sel, false);
    s.sel.clear(); s.selected = -1;
    return n;
}
bool VisualScriptApp::CommentSelection() {
    vsed::VsEditState& s = m->st();
    if (s.sel.empty()) return false;
    vsed::VsCommentAround(s, 0, 0);
    s.renameComment = -1;
    return true;
}
void VisualScriptApp::FrameAll() { m->st().frameAll = true; }         // done in the next frame, when the canvas's size is known
void VisualScriptApp::FrameSelection() { m->st().frameSel = true; }
std::vector<std::string> VisualScriptApp::NodeMenuRows(int node) {
    std::vector<std::string> out;
    for (const auto& it : m->nodeMenuItems(node)) out.push_back(it.first);
    return out;
}
bool VisualScriptApp::PickNodeMenuRow(int node, const std::string& title) {
    for (const auto& it : m->nodeMenuItems(node))
        if (it.first == title && !it.second.empty()) { m->runNodeMenu(node, it.second); return true; }
    return false;
}
void VisualScriptApp::OpenNodeMenu(int node, float x, float y) {
    if (!m->st().g.find(node)) return;
    m->nodeMenu = node; m->menuX = x; m->menuY = y;
}
bool VisualScriptApp::EditCustomNode(int node) { return m->editCustomNode(node); }
bool VisualScriptApp::MakeCustomVersion(int node, const std::string& language) { return m->makeCustomVersion(node, language); }
const std::string& VisualScriptApp::LastScriptOpened() const { return m->lastScriptOpened; }

bool VisualScriptApp::PlugOnScreen(int node, bool exec, bool output, int pin, float& x, float& y) const {
    for (const auto& p : m->plugs)
        if (p.node == node && p.exec == exec && p.output == output && p.pin == pin) { x = p.x; y = p.y; return true; }
    return false;
}
bool VisualScriptApp::BlockOnScreen(int node, float& x0, float& y0, float& x1, float& y1) const {
    const auto it = m->blockRects.find(node);
    if (it == m->blockRects.end()) return false;
    x0 = it->second.x0; y0 = it->second.y0; x1 = it->second.x1; y1 = it->second.y1;
    return true;
}
std::size_t VisualScriptApp::CheckNow() { m->checkNow(); return m->st().issues.size(); }
std::vector<std::string> VisualScriptApp::Impl::problemLines() {
    checkNow();
    std::vector<std::string> out;
    for (const auto& is : st().issues) out.push_back(std::string(is.severity == 0 ? "Error: " : "Warning: ") + vsed::VsPlainIssue(is.message));
    return out;
}
std::vector<std::string> VisualScriptApp::ProblemLines() { return m->problemLines(); }
bool VisualScriptApp::FixProblem(std::size_t index) {
    m->checkNow();
    vsed::VsEditState& s = m->st();
    if (index >= s.issues.size()) return false;
    const okay::vs::VsIssue is = s.issues[index];
    return vsed::VsFixIssue(s.g, is.message, is.node, is.pin, is.pinDir);
}
std::string VisualScriptApp::OkayScriptText() { return vsed::CompileToOkayScript(m->st().g); }
bool VisualScriptApp::CompareWithSaved() {
    vsed::VsEditState& s = m->st();
    if (s.g.path.empty()) return false;
    std::ifstream f(fs::u8path(s.g.path), std::ios::binary);
    if (!f) return false;
    std::stringstream ss; ss << f.rdbuf();
    vsed::VsShowDiff(s.g.path, "the saved file", ss.str());
    m->settings.panel = 4;
    return true;
}
std::vector<std::string> VisualScriptApp::CompareRows() { return m->compareRows(); }
std::vector<std::string> VisualScriptApp::NavigatorRows() const {
    std::vector<std::string> out;
    for (const vsed::VsRefHit& h : vsed::Navigator().hits) out.push_back(FileName(h.path) + ": " + h.type + (h.arg.empty() ? std::string() : " " + h.arg));
    return out;
}
void VisualScriptApp::ShowPanel(int panel) { m->settings.panel = std::clamp(panel, 0, 4); }
int VisualScriptApp::Panel() const { return m->settings.panel; }
bool VisualScriptApp::ToggleBreakpoint() {
    vsed::VsEditState& s = m->st();
    if (s.g.path.empty() || s.selected < 0) return false;
    okay::vs::VsDebugger::Get().ToggleBreakpoint(s.g.path, s.selected);
    return okay::vs::VsDebugger::Get().HasBreakpoint(s.g.path, s.selected);
}
void VisualScriptApp::Frame(float x, float y, float w, float h) { detail::FollowDesignColours(); m->frame(x, y, w, h); }
void VisualScriptApp::SetUiScale(float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    m->uiScale = std::min(scale, 8.0f);
}
bool VisualScriptApp::WantsQuit() const { return m->quit; }
std::string VisualScriptApp::WindowTitle() const {
    const vsed::VsEditState& s = vsed::State();
    std::string t = (s.g.dirty ? "*" : "") + vsed::VsTabTitle(s) + " - ";
    if (!m->folder.empty()) t += fs::u8path(m->folder).filename().u8string() + " - ";
    return t + "Visual Script";
}
void VisualScriptApp::SaveSettings() { m->saveSettings(); }
const std::string& VisualScriptApp::Folder() const { return m->folder; }
const std::string& VisualScriptApp::Notice() const { return m->notice; }
AppSettings& VisualScriptApp::Settings() { return m->settings; }
bool VisualScriptApp::WantsKeyboard() const { return m->wantsKeys; }
bool VisualScriptApp::FieldOnScreen(const std::string& id, float& x0, float& y0, float& x1, float& y1) const {
    const auto it = m->fieldRects.find(id);
    if (it == m->fieldRects.end()) return false;
    x0 = it->second.x0; y0 = it->second.y0; x1 = it->second.x1; y1 = it->second.y1;
    return true;
}

}  // namespace vsapp
