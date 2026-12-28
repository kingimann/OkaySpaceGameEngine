#pragma once
// Script Editor (ScriptIdeApp.hpp): the inside of the app, shared by its source files (ScriptIdeApp.cpp: documents, checks, the
// main layout; ScriptIdeAppScene.cpp: the host's scripts, New Script, the close prompt, reopening tabs, the language; ScriptIdeAppNav.cpp:
// find and replace, go to line / symbol / definition, references, back and forward, the switcher, bookmarks, Search Everywhere and
// the command list). Not a public header: only these files include it.
//
// Written from general editor behaviour and the OkayUI / OkayUI::CodeEdit interfaces; no code, names, icons or look from any other
// editor (rule 19a).
#include "okay/UI/OkayUIDesign.hpp"
#include "ScriptIdeApp.hpp"
#include "ChildProcess.hpp"   // Run of a program: `okayscript run`, its output read while it runs
#include "ScriptIdeLanguageServer.hpp"   // compiled OkayScript's errors, completion and hover from `okayscript lsp`
#include "OkayUIAppKit.hpp"   // the colours, the dialog box, the tab strip
#include "ScriptIdeRows.hpp"  // IdeSizes, FitFindBar: the fixed sizes at the host's UI scale (UI round 11)
#include "../editor/WorkerCall.hpp"   // a large file's checks run on a worker thread
#include "HierarchyPanelModel.hpp"   // okaypanels::HierEllipsize: text cut to a width, never inside a character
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
#include <initializer_list>
#include <map>
#include <set>
#include <sstream>

namespace scriptide {

namespace fs = std::filesystem;
namespace UI = OkayUI;

std::string EngineLanguageOf(const std::string& path);   // ScriptIdeApp.cpp
std::string LanguageTitle(const std::string& language);  // ScriptIdeAppScene.cpp: "OkayScript (.okay)" for "okayscript"

namespace appdetail {
// The colours, the dialog box and the tab strip are the OkayUI apps' shared ones (OkayUIAppKit.hpp); the colours follow the design in
// force (okayuiapp::FollowDesignColours, each frame).
using okayuiapp::Rgb;
using okayuiapp::kBack; using okayuiapp::kPanel; using okayuiapp::kStrip; using okayuiapp::kLine; using okayuiapp::kText; using okayuiapp::kDim;
using okayuiapp::kAccent; using okayuiapp::kTabOn; using okayuiapp::kHover; using okayuiapp::kError; using okayuiapp::kWarn; using okayuiapp::kAdd;
using okayuiapp::FollowDesignColours;

inline std::string FileText(const std::string& path, bool& ok, std::string* why = nullptr) {
    ok = false;
    std::error_code ec;
    const fs::path p = fs::u8path(path);
    if (!fs::is_regular_file(p, ec)) { if (why) *why = "not a file"; return std::string(); }
    const auto size = fs::file_size(p, ec);
    if (ec || size > (8u << 20)) { if (why) *why = "too big to open here (over 8 MB)"; return std::string(); }   // checked before reading
    std::ifstream f(p, std::ios::binary);
    if (!f) { if (why) *why = "cannot be read"; return std::string(); }
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (s.find('\0') != std::string::npos) { if (why) *why = "is not a text file"; return std::string(); }
    ok = true;
    return s;
}

inline bool WriteText(const std::string& path, const std::string& text) {
    const fs::path p = fs::u8path(path), tmp = fs::u8path(path + ".saving");
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(text.data(), (std::streamsize)text.size());
        if (!f) return false;
    }
    std::error_code ec;
    fs::rename(tmp, p, ec);   // the old file is only replaced by a complete new one
    if (ec) { fs::remove(tmp, ec); return false; }
    return true;
}

/// `text` cut to `maxW` pixels of the UI font, with "..." (the shared helper: whole characters only, so a name with an accented or
/// non-Latin letter never ends in a broken one; a binary search, not one measurement per byte dropped).
inline std::string Fit(const std::string& text, float maxW) {
    // a name cut right after its dot ("Enemy." and "...") would read as four dots: the name's own dot is left out there
    return okayscriptide::TidyCutName(okaypanels::HierEllipsize(text, maxW, [](const std::string& t) { return UI::CalcTextWidth(t.c_str()); }, "...", -1.0e30f));
}

using okayscriptide::TipLines;   // a long text broken into lines for a tooltip (ScriptIdeRows.hpp)

inline std::string TimeText(std::int64_t ms) {
    const std::time_t t = (std::time_t)(ms / 1000);
    char buf[40] = "";
    if (const std::tm* tmv = std::localtime(&t)) std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", tmv);   // the UI thread only
    return buf;
}

inline std::string Normal(const std::string& path) {
    std::error_code ec;
    fs::path p = fs::u8path(path);
    fs::path a = fs::weakly_canonical(p, ec);
    if (ec) a = fs::absolute(p, ec);
    return (ec ? p : a).generic_u8string();
}
} // namespace appdetail

using namespace appdetail;

struct ScriptIdeApp::Impl {
    // One large file's checks on a worker thread (startCheck): the worker touches only this, never a Doc or the hooks.
    struct FileCheck {
        std::string language, text;
        std::vector<Diagnostic> found;
    };
    struct Doc {
        std::string key, path, language, label;
        std::function<bool(const std::string&, std::string&)> saveFn;   // the host saves it (DocumentSpec::save)
        std::map<int, std::string> marks;   // the checks' line marks (1-based)
        int execLine = 0;                   // the paused script's line (1-based), 0 = none
        std::vector<int> bpSeen;            // the breakpoints the host was last told about (0-based)
        scripteditor::ScriptEditorCodeEdit code;
        std::string saved;              // the file's text as the widget holds it (newlines as '\n')
        bool crlf = false;              // the file used "\r\n": written back that way
        std::vector<Diagnostic> problems;
        unsigned seenVersion = 0, checkedVersion = ~0u;
        std::shared_ptr<FileCheck> checking;   // the worker's check whose result this tab takes (none: nothing asked, or overtaken)
        double editedAt = 0.0;
        int gotoLine = 0;
        fs::file_time_type mtime{};     // the file's time when it was last read or written here
        bool hasMtime = false, conflict = false;   // conflict: changed on disk while the tab has edits
        unsigned marksVersion = ~0u;    // the changed-line marks below are of this text version
        std::vector<char> lineMarks;    // per line: 1 changed or added since the save, 2 lines deleted above it
        unsigned outlineVersion = ~0u;
        std::vector<Symbol> outline;    // the file's symbols, for the sticky header and the breadcrumb
        std::string shownFind;          // what the widget highlights (the find bar's text; "" none)
        bool shownFindCase = false;
        // compiled OkayScript and the language server (ScriptIdeAppCompiled.cpp)
        std::string lspUri;             // what the server knows it as ("" = not sent)
        unsigned lspSent = ~0u;         // the text version last sent
        std::string lspText;            // that text (the diagnostics' columns are counted in it)
        std::vector<Diagnostic> lspProblems;   // its diagnostics for the text sent last
        bool lspChecked = false;        // they came at least once
        bool hoverOwned = false;        // the widget's hover asks the server's answers (set every frame while it does)
        mutable unsigned kindVersion = ~0u;   // Auto's answer (DetectRunKind) for this text version and language, worked out once
        mutable std::string kindLanguage;
        mutable RunKind kindDetected = RunKind::GameScript;
    };

    Config cfg;
    AppSettings settings;
    // The host's UI scale (SetUiScale; the editor's, UI round 11, audit item 42): the fixed sizes below are written for 100% and
    // follow it. The standalone Script Editor leaves it at 1, so its sizes are the old numbers exactly.
    float uiScale = 1.0f;
    okayscriptide::IdeSizes sz;
    okayscriptide::FindBarRows fbRows;
    float px(float v) const { return okayscriptide::IdePx(v, uiScale); }
    // UI round 19: the app's rectangle this frame (the boxes beside the caret stay inside it), where the run of drawn tabs starts
    // when they do not all fit, and what the Run toolbar shows in this row.
    float appX = 0.0f, appY = 0.0f, appW = 0.0f, appH = 0.0f;
    int tabFirst = 0;
    okayscriptide::RunToolbarFit runFit;
    // UI round 20: the rows of the bars and the bottom panel are laid out from measured widths (ScriptIdeRows.hpp: FitFindBarRow,
    // FitFindFilesRow, FitNoticeBar, FitWorkRow, FitDebugColumns). The widths OkayUI gives its controls: a button is its text and
    // 12 px on each side, a small button 6 px, a check box its square, 8 px and its text. The square's size is learned from the
    // last check box drawn (a text line and 6 px until then, which is its size unless a host changes the frame padding).
    float checkBoxW = 0.0f;
    static float textW(const char* label) {   // the part of a label that is shown (before "##")
        const char* cut = label ? std::strstr(label, "##") : nullptr;
        return !label ? 0.0f : cut ? UI::CalcTextWidth(std::string(label, cut).c_str()) : UI::CalcTextWidth(label);
    }
    static float buttonW(const char* label) { return textW(label) + 24.0f; }
    static float smallButtonW(const char* label) { return textW(label) + 12.0f; }
    float checkW(const char* label) const { return (checkBoxW > 0.0f ? checkBoxW : UI::GetTextLineHeight() + 6.0f) + 8.0f + textW(label); }
    /// The pointer is over this rectangle of the window being drawn (for a tooltip on text drawn by hand).
    static bool hoverRect(float x, float y, float w, float h) {
        return w > 0.0f && h > 0.0f && UI::IsWindowHovered() && UI::IsMouseHoveringRect(UI::Vec2(x, y), UI::Vec2(x + w, y + h));
    }
    /// `text` drawn at (x, y) cut to `maxW` with "..."; when it had to be cut, the whole text shows in a tooltip over it.
    void fittedText(float x, float y, float maxW, UI::Color32 col, const std::string& text) const {
        if (!(maxW > 0.0f) || text.empty()) return;
        const std::string shown = Fit(text, maxW);
        UI::GetWindowDrawList()->AddText(UI::Vec2(x, y), col, shown.c_str());
        if (shown != text && hoverRect(x, y, maxW, UI::GetTextLineHeight())) UI::SetTooltip("%s", TipLines(text).c_str());
    }
    /// UI round 21: a line of text in the layout, cut to `maxW` with "..."; over a cut line the tooltip is the whole text, and
    /// `tip` (when given) is shown under the pointer either way (after the whole text when the line was cut).
    void fittedLine(const std::string& text, float maxW, const std::string& tip = std::string(), bool dim = false) const {
        const std::string shown = Fit(text, std::max(0.0f, maxW));
        if (dim) UI::TextDisabled(shown.c_str()); else UI::TextUnformatted(shown.c_str());
        if (!UI::IsItemHovered() || (shown == text && tip.empty())) return;
        const std::string all = shown == text ? tip : tip.empty() ? text : text + "\n" + tip;
        UI::SetTooltip("%s", TipLines(all, 60).c_str());   // lines of 60 letters: it stays inside a narrow window at 150% too
    }
    // The three find options, drawn by one helper in the find bar, the sidebar's Search page and Find in Files (ScriptIdeAppNav.cpp).
    void findOptionWidths(float longW[3], float shortW[3]) const;
    void drawFindOption(int which, const char* idTail, FindOptions& opt, bool shortWords, float x, float y);
    okayscriptide::FindBarFit fbFit;       // the find bar's rows for this frame's width (fitFindBar)
    okayscriptide::ReplaceRowFit fbReplace;   // and its Replace row's (fitFindBar)
    okayscriptide::NoticeBarFit cfFit;     // the "changed on disk" bar's (conflictHeight)
    float fbToggleW = 0.0f;                // the Replace toggle's width: the wider of its two labels, so it does not move
    okayscriptide::FindBarFit fitFindBar(float W);
    std::string settingsWritten;
    std::string folder;
    std::vector<std::string> scripts;
    double nextScan = 0.0;
    LocalHistory history;
    std::vector<std::unique_ptr<Doc>> docs;
    int active = -1;
    std::string notice;
    bool quit = false;

    // the bottom panel
    enum Panel { P_None, P_Find, P_Problems, P_History, P_Refs, P_Debug, P_Output };
    char watchBuf[160] = "";
    void drawDebugPanel(float X, float Y, float W, float H, bool modal);   // ScriptIdeAppWork.cpp
    int panel = P_None;
    char findBuf[256] = "";
    FindOptions findOpt;
    std::vector<FileMatch> findResults;
    std::string findError;
    bool findFocus = false;
    std::vector<HistoryVersion> versions;
    int versionSel = -1;
    std::vector<DiffLine> diff;
    // the tree
    char treeFilter[96] = "";
    std::set<std::string> collapsed;
    // Go to File
    bool goOpen = false;
    char goBuf[160] = "";
    int goSel = 0;
    RecentFiles recent{30};
    // completion
    bool acOpen = false;
    std::vector<CompletionItem> acItems;
    int acSel = 0;
    std::string acPrefix;
    // Open Folder
    bool folderOpen = false, folderFocus = false;
    char folderBuf[1024] = "";
    // New Script
    bool newOpen = false, newFocus = false, newAttach = false;
    char newName[96] = "NewScript";
    int newLang = 0, newTpl = 0;
    okayscriptide::AskOnce newExists;   // "is the file this box would make there already?", asked from the disk when the name changes
    bool newFileExists(const std::string& language);                                           // ScriptIdeAppScene.cpp, UI round 21
    float newFieldWidth(float inner, std::initializer_list<const char*> labels) const;
    void newPathLine(const std::string& path, bool exists, float inner, float bx);
    bool newCreateButton(const char* label);
    // "Save changes?" (closing a changed tab, or quitting with changed tabs)
    bool promptOpen = false, promptQuit = false;
    std::string promptKey;
    // closed tabs, newest last (Ctrl+Shift+T)
    struct Closed { std::string key, path; int line = 0; };
    std::vector<Closed> closed;

    // ---- find and navigation (ScriptIdeAppNav.cpp) ----
    // the find bar over the code (Ctrl+F, Ctrl+H with Replace)
    bool barOpen = false, barFocus = false, barReplace = false;
    char barFind[256] = "", barWith[256] = "";
    FindOptions barOpt;
    std::string barError;
    struct BarCache { std::string key, needle; unsigned version = ~0u; bool regex = false, matchCase = false, word = false; std::vector<TextMatch> hits; } barCache;
    char fifWith[256] = "";   // Find in Files: Replace with
    // a list to pick from (Go to Line, Go to Symbol, the switcher, the bookmarks, Search Everywhere, the commands)
    enum Picker { K_None, K_Line, K_Symbol, K_Switch, K_Bookmarks, K_Everywhere, K_Commands, K_Snippets, K_Api };
    int picker = K_None;
    char pickBuf[160] = "";
    int pickSel = 0;
    bool pickFocus = false;
    SymbolIndex pickIndex;   // built when Search Everywhere opens
    struct PickItem { std::string label, detail; std::function<void()> act; };
    // the references of a word (Shift+F12)
    std::vector<FileMatch> refs;
    std::string refsWord;
    // back and forward: the places jumped from
    struct Place { std::string key; int line = 0; };
    std::vector<Place> back, forward;
    std::vector<std::string> mru;   // open documents, the shown one first (Ctrl+E)
    double shiftAt = -10.0;         // Search Everywhere on Shift pressed twice
    int shiftCount = 0;

    // ---- edits (ScriptIdeAppEdit.cpp) ----
    bool renameOpen = false, renameFocus = false, renameAll = true;
    float renameBelow = 0.0f;   // UI round 12: how far the Rename box's buttons ran past its padding last frame (kept; 0 at 100%)
    char renameBuf[128] = "";
    std::string renameFrom;
    RenamePlan renamePlan;
    std::string renamePlanned;          // "<from>\n<to>\n<all>" the preview was made for
    bool fixesOpen = false, fixesFresh = false;   // fresh: opened this frame (the key that opened it is not a pick)
    std::vector<QuickFix> fixes;
    int fixSel = 0;
    std::map<std::string, int> taken;   // completion items taken this session (taken before: first)
    std::string sigText, sigDoc;        // the signature help shown this frame
    bool keysTaken = false;             // a shortcut of the app used this frame's keys: the code widget does not see them

    bool formatDocument();
    RenamePlan planRename(const std::string& from, const std::string& to, bool all);
    int applyRename(const std::string& from, const std::string& to, bool all);
    void openRename(const std::string& word);
    void drawRename(float X, float Y, float W, float H);
    std::vector<QuickFix> fixesAtCaret();
    bool applyFix(const QuickFix& f);
    void drawQuickFixes();
    void drawLightBulb(Doc& d);
    bool joinLines();
    bool expandSelection();
    void updateSignature(Doc& d);
    void drawSignature(Doc& d);
    void setText(Doc& d, const std::string& text);   // the whole text, one undo step, the caret kept on its line

    // ---- the view, the disk and Insert (ScriptIdeAppView.cpp) ----
    double nextDiskCheck = 0.0;
    bool refOpen = false;   // Help > C# Quick Reference
    void noteDiskTime(Doc& d);
    void checkDisk();
    bool reloadFromDisk(Doc& d);
    const std::vector<char>& changedMarks(Doc& d);
    const std::vector<Symbol>& outlineOf(Doc& d);
    const Symbol* enclosing(Doc& d, int line0);
    void drawOverlays(Doc& d);
    float minimapWidth() const { return settings.showMinimap ? 72.0f : 0.0f; }
    void drawMinimap(Doc& d, float X, float Y, float W, float H, bool modal);
    float conflictHeight(float W);   // works out cfFit for a bar W wide; 0 when the open tab has no conflict
    void drawConflict(float X, float Y, float W, float h, bool modal);
    void drawQuickReference(float X, float Y, float W, float H);
    void drawInsertMenu(Doc* d);
    void drawHelpMenu();
    void drawViewExtras(Doc* d, bool& changed);
    std::vector<Snippet> snippetsFor(const std::string& language);
    std::vector<ApiEntry> apiFor(const std::string& language);
    void insertAtCaret(Doc& d, const std::string& text);

    // ---- Run (ScriptIdeAppRun.cpp): a game script in a sandbox scene, a program through `okayscript run`, the Output panel ----
    std::unique_ptr<okayproc::ChildProcess> proc;   // the program running now (null: none)
    std::vector<RunRecord> runs;                    // newest first, at most 12
    int runShown = 0;                               // the run the Output panel shows (an index into runs)
    std::string runTemp;                            // a document with no file was written here to run it (removed after)
    std::string runWorkDir;                         // where the running program started: relative paths in its output are from here
    double runStarted = 0;                          // runSeconds() when the running program started
    bool outputFollow = true;                       // the Output list keeps its end in view while lines come in
    bool outputToEnd = false;                       // a run just ended while following: the list scrolls to its last line once
    // The Output list wraps its lines (BreakOutputLine): how many rows each line takes at the list's width, worked out once per line
    // (with the line's length, to see that it is still the same line) and again when the width or the shown run changes.
    struct OutputRows { std::size_t length = 0; int rows = 1; };
    std::vector<OutputRows> outputRows;
    float outputRowsWidth = -1.0f;
    const RunRecord* outputRowsRun = nullptr;
    char runArgsBuf[512] = "", runFolderBuf[1024] = "", compilerBuf[1024] = "";
    bool runBufsLoaded = false;
    bool runActive();
    bool buildActive();
    bool runGameScript(Doc& d);
    bool runProgram(Doc& d, RunKind kind, CompilerAction action = CompilerAction::Run);
    void stopRun();
    bool pumpRun();
    void addRunLine(RunRecord& r, int stream, const std::string& text);
    void finishRun(RunRecord& r);
    RunKind chosenKind(const std::string& keyOrPath) const;
    RunKind kindFor(const Doc& d) const;
    void setKind(const Doc& d, RunKind k);
    CompilerLookup compiler() const;
    bool openOutputLine(const RunOutputLine& l);
    void drawOutputPanel(float X, float Y, float W, float H, bool modal);
    void drawRunToolbar(float X, float Y, float W, float h, bool modal);
    std::string runAsPreview(const Doc& d) const;
    void drawRunPage(float X, float Y, float W, float H, bool modal);
    float runPageScrollMax = 0.0f;   // how far the Run page could be scrolled when it was last drawn (0: all of it showed)
    void loadRunBufs();

    // ---- compiled OkayScript: the language server (ScriptIdeAppCompiled.cpp) ----
    std::unique_ptr<LanguageServerClient> lsp;      // started when the first program or module file is open
    bool lspMissingSaid = false;                    // the status line said once that no compiler was found
    double lspNextLook = 0.0;                       // when to look for the compiler again (it may be chosen or installed meanwhile)
    std::string lspStatus;                          // CompiledChecksStatus
    std::set<std::string> lspOpenUris;              // the documents the server was told about
    int acRequest = 0;                              // the completion asked of the server (its id; 0 none)
    std::string acReqKey;                           // ...for this document, on this line, asked with Ctrl+Space or not
    int acReqLine = -1;
    bool acReqAsked = false;
    int hoverRequest = 0;                           // the hover asked of the server
    std::string hoverAsked, hoverReqDoc, hoverReqWord;   // what was asked ("<doc>\n<line>\n<start>\n<version>"), for which doc and word
    std::string hoverDoc, hoverWord, hoverText;     // the last answer: for this document and word
    double hoverRestAt = 0.0;                       // when the pointer last moved over the code
    float hoverMx = -1.0f, hoverMy = -1.0f;
    int newKind = (int)RunKind::GameScript;         // the New Script box: what it makes (Program and Module: compiled files)
    bool compiledDoc(const Doc& d) const;           // an OkayScript program or module file
    bool compiledChecks() const;                    // the server checks such files now (or is on its way)
    void pumpLanguageServer();                      // every frame: start it, send the texts, take its answers
    void lspSync(Doc& d, bool now);                 // send the doc's text when it changed (`now`: even while typing)
    std::string uriFor(const Doc& d) const;
    void askCompletion(Doc& d, int line0, int col, bool asked);
    void takeCompletion(const okay::json::Value& result);
    void hoverCompiled(Doc& d, bool modal);         // after the code is drawn: ask the server what the word under the pointer is
    bool createCompiled(const std::string& typed, RunKind kind, std::string* outPath);   // New OkayScript Program / Module
    void drawNewCompiled(float X, float Y, float W, float H);   // their box
    bool checkCompiled(Doc& d);                     // check() for a program or module (false: the script checker's checks)
    std::vector<std::unique_ptr<LanguageServerClient>> lspRetired;   // servers put aside (a changed compiler), shutting down on their own

    // ---- the sidebar (ScriptIdeAppSide.cpp) ----
    std::string treeSel;                            // the Files page's selected row (a file or a folder)
    std::set<std::string> madeFolders;              // folders made here that hold no script yet (shown in the tree all the same)
    int fileOp = 0;                                 // the box open: 1 New File, 2 New Folder, 3 Rename, 4 Delete
    std::string fileOpPath;
    char fileOpBuf[512] = "";
    bool fileOpFocus = false;
    bool sideDragging = false;
    float sideDragStartX = 0.0f, sideDragStartW = 0.0f;
    int outlineSel = -1;
    float sideWidthFor(float W) const;
    void drawSide(float X, float Y, float W, float H, bool modal);
    void drawSideSplitter(float X, float Y, float H, float W, bool modal);
    void drawOutlinePage(float X, float Y, float W, float H, bool modal);
    void drawProblemsList(const std::string& id, float X, float W, float bottom, bool modal);
    void drawSearchPage(float X, float Y, float W, float H, bool modal);
    void drawFindResults(const std::string& id, float X, float W, float bottom, bool modal);
    void drawExamplesPage(float X, float Y, float W, float H, bool modal);
    void drawFileOp(float X, float Y, float W, float H);
    /// One row of the Problems list, Find results or Uses (ScriptIdeAppSide.cpp): true when it was clicked.
    bool drawListRow(const std::string& id, const okayscriptide::ListRowWords& w, bool selected = false);
    /// In a narrow list of places in several files: `file` (its path in the project) on a dim line of its own when it is not the
    /// file of the row before (`last`); the rows under it show their line number alone.
    void drawListFile(const std::string& file, std::string& last);
    void treeRowMenu(const TreeRow& r);
    void openFileOp(int op, const std::string& path);
    std::vector<std::string> outlineRows(std::vector<int>* lines);
    std::vector<std::string> exampleFiles() const;
    std::string examplesRoot() const;
    std::string relativeIn(const std::string& path) const;   // relative to the project folder ("" for the folder itself)
    bool insideProject(const std::string& path) const;
    bool createFileAt(const std::string& rel);
    bool createFolderAt(const std::string& rel);
    bool renamePath(const std::string& path, const std::string& rel);
    bool deletePath(const std::string& path);

    bool modalOpen() const { return goOpen || folderOpen || newOpen || promptOpen || picker != K_None || renameOpen || refOpen || fileOp != 0; }
    void openFindBar(bool replace);
    const std::vector<TextMatch>& barHits(Doc& d);
    bool findStep(bool forward);
    bool replaceOne();
    int replaceAllInDoc();
    std::size_t replaceInFiles(const std::string& needle, const std::string& with, const FindOptions& opt);
    void drawFindBar(float X, float Y, float W, float h, bool modal);
    float findBarHeight() const { return barOpen ? okayscriptide::FindBarHeight(fbRows, fbFit.lines + (barReplace && fbReplace.below ? 1 : 0), barReplace) : 0.0f; }   // after fitFindBar
    std::string wordAt(const Doc& d, UI::CodePos p) const;
    SymbolIndex buildIndex() const;
    bool jumpTo(const std::string& keyOrPath, int line, bool record = true);
    void notePlace();
    bool goBack(bool fwd);
    bool goToDefinition(const std::string& word);
    std::size_t findReferences(const std::string& word);
    void openPicker(int which);
    std::vector<PickItem> pickItems();
    void drawPicker(float X, float Y, float W, float H);
    std::vector<AppCommand> commands();
    void noteShown();
    // The languages the language menu and New Script offer.
    std::vector<std::string> languages() const;
    // ScriptIdeAppScene.cpp
    void requestClose(int index);
    void requestQuit();
    void answerPrompt(int answer);
    bool reopenClosed();
    bool setLanguage(Doc& d, const std::string& language);
    bool createScript(const std::string& typed, const std::string& language, std::size_t tpl, bool attach, std::string* outPath);
    void openNewScript();
    void drawSceneScripts(float X, float W, bool modal);
    void drawNewScript(float X, float Y, float W, float H);
    void drawClosePrompt(float X, float Y, float W, float H);
    void drawLanguageMenu(Doc* d);
    // A dimmed cover over the app with a box of `bw` x `bh` in the middle; (bx, by) is the box's inside top-left. Between Begin
    // and End of the caller's window (named `id`).
    bool beginDialog(const std::string& id, float X, float Y, float W, float H, float bw, float bh, float& bx, float& by);

    // ---- loading bars: work spread over frames or a worker, with real counts (ScriptIdeAppWork.cpp) ----
    SymbolIndexBuilder indexBuilder;    // the project's scripts read and parsed on a worker ("n of N files")
    SymbolIndex projectIndex;           // the last finished build (files on disk); open documents go over it
    bool projectIndexReady = false;
    std::chrono::steady_clock::time_point indexStarted{};   // its bar shows once it has run a quarter second (a small project never flashes one)
    std::vector<std::string> indexedScripts;   // the script list the index was built from
    struct OpenWork {                   // a large file: read in 1 KB pieces, then its colouring worked out line by line
        std::string path, key;
        int line = 0;
        std::ifstream in;
        std::string text;
        std::unique_ptr<SlicedJob> read, warm;
    };
    std::unique_ptr<OpenWork> opening;
    std::unique_ptr<SlicedJob> checkAll;                          // Check All Scripts: one file per item
    std::map<std::string, std::vector<Diagnostic>> projectProblems;   // its results, by file
    std::vector<std::string> checkList;
    bool startIndex();
    bool startOpenLarge(const std::string& path, int line);
    bool startCheckAll();
    void cancelWork(const std::string& title);
    void pumpWork(double budgetMs);
    oked::WorkerCall checkCall;                 // a large file's checks: one at a time, collected by pumpWork
    std::shared_ptr<FileCheck> checkRunning;    // what checkCall works on
    void startCheck(Doc& d);
    void collectCheck();
    std::vector<WorkProgress> work() const;
    float workHeight() const {   // a row each, a field's height and 6 px (okayscriptide::FitWorkRow)
        const std::size_t n = work().size();
        return n == 0 ? 0.0f : okayscriptide::FitWorkRow(0.0f, UI::GetFrameHeight(), 0.0f, uiScale).rowH * (float)n;
    }
    void drawWork(float X, float Y, float W, float H);

    explicit Impl(Config c) : cfg(std::move(c)) {
        if (!cfg.settingsPath.empty()) {
            bool ok = false;
            const std::string text = FileText(cfg.settingsPath, ok);
            if (ok) settings = AppSettings::Parse(text);
        }
        settingsWritten = settings.Serialize();
    }

    std::int64_t now() const {
        if (cfg.nowMs) return cfg.nowMs();
        return (std::int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }
    /// The clock a run's time is measured on, in seconds: the pinned clock when a test pins one (so the time shown is the same on
    /// every run), else the steady clock (it never jumps when the system time is changed).
    double runSeconds() const {
        if (cfg.nowMs) return (double)cfg.nowMs() / 1000.0;
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void saveSettings() {
        const std::string text = settings.Serialize();
        if (cfg.settingsPath.empty() || text == settingsWritten) return;
        std::error_code ec;
        fs::create_directories(fs::u8path(cfg.settingsPath).parent_path(), ec);
        if (WriteText(cfg.settingsPath, text)) settingsWritten = text;
    }

    Doc* activeDoc() { return active >= 0 && active < (int)docs.size() ? docs[(std::size_t)active].get() : nullptr; }
    const Doc* activeDoc() const { return active >= 0 && active < (int)docs.size() ? docs[(std::size_t)active].get() : nullptr; }
    // F11 and Shift+F11 are Step Into and Step Out right now (the open script is paused in the debugger), not the bookmark keys.
    bool stepKeysNow() const { const Doc* d = activeDoc(); return cfg.debug && d && d->execLine > 0; }
    // The keys shown beside "Toggle Bookmark" and "Bookmarks..." (the Go menu and the command list): the ones that work right now.
    // F9 toggles the same mark on the caret's line at all times, so it is the key shown while F11 steps; `list` is null then.
    struct BookmarkKeys { const char* toggle; const char* list; };
    BookmarkKeys bookmarkKeys() const { return stepKeysNow() ? BookmarkKeys{"F9", nullptr} : BookmarkKeys{"F11", "Shift+F11"}; }

    std::string relative(const std::string& path) const {
        if (!folder.empty() && path.size() > folder.size() + 1 && path.compare(0, folder.size(), folder) == 0 && path[folder.size()] == '/')
            return path.substr(folder.size() + 1);
        return fs::u8path(path).filename().u8string();
    }

    void scan() {
        scripts = folder.empty() ? std::vector<std::string>() : ListProjectScripts(folder);
        for (std::string& s : scripts) s = fs::u8path(s).generic_u8string();
        nextScan = UI::GetTime() + 3.0;
    }

    bool openFolder(const std::string& path) {
        std::error_code ec;
        if (path.empty() || !fs::is_directory(fs::u8path(path), ec)) { notice = "Not a folder: " + path; return false; }
        folder = Normal(path);
        history.SetProject(folder);
        scan();
        startIndex();
        settings.NoteFolder(folder);
        saveSettings();
        notice = "Opened " + folder + " (" + std::to_string(scripts.size()) + " scripts)";
        return true;
    }

    const scripteditor::LanguageWords& wordsFor(const std::string& language) {
        if (cfg.wordsFor) if (const scripteditor::LanguageWords* w = cfg.wordsFor(language)) return *w;
        return DefaultWordsFor(language);
    }

    void applyView(Doc& d) {
        d.code.SetTabSize(settings.tabSize);
        d.code.SetWordWrap(settings.wordWrap);
        d.code.SetShowWhitespace(settings.showWhitespace);
        d.code.SetColorizerEnable(settings.syntaxColors);
        d.code.SetAutoClose(settings.autoClose);
        static const float kSpacing[3] = {1.3f, 1.55f, 1.85f};   // compact, comfortable, spacious
        d.code.SetLineSpacing(kSpacing[std::min(std::max(settings.density, 0), 2)]);
        if (cfg.useCodeFont) d.code.UseCodeFont(okayscriptide::FitIdeSizes(uiScale, settings.codeFontPx).codeFontPx);   // at the host's UI scale
    }

    bool openFile(const std::string& rawPath, int line) {
        const std::string path = Normal(rawPath);
        if (showKey(path, line)) return true;
        if (opening && opening->path == path) { opening->line = line; return true; }   // already on its way in
        {   // a large file comes in over several frames, with a loading bar (ScriptIdeAppWork.cpp)
            std::error_code ec;
            const auto size = fs::file_size(fs::u8path(path), ec);
            if (!ec && cfg.largeFileBytes > 0 && size >= cfg.largeFileBytes && size <= (8u << 20)) return startOpenLarge(path, line);
        }
        bool ok = false;
        std::string why;
        const std::string text = FileText(path, ok, &why);
        if (!ok) { notice = fs::u8path(path).filename().u8string() + " " + why + "."; return false; }
        addDoc(path, path, fs::u8path(path).filename().u8string(), EngineLanguageOf(path), text, nullptr, line);
        recent.Push(path);
        // Local History starts with the file as it was opened, so the first edits can always be undone from there (and the
        // first keystroke does not count as five minutes of edits)
        if (history.Versions(path).empty()) history.Record(path, text, now(), "Opened");
        else history.MaybeRecord(path, text, now());
        check(*docs.back());
        notice.clear();
        return true;
    }

    // Show the tab with this key (at a line); false when none is open.
    bool showKey(const std::string& key, int line) {
        for (std::size_t i = 0; i < docs.size(); ++i)
            if (docs[i]->key == key) { active = (int)i; if (line > 0) docs[i]->gotoLine = line; return true; }
        return false;
    }

    Doc& addDoc(const std::string& key, const std::string& path, const std::string& label, const std::string& language,
                const std::string& text, std::function<bool(const std::string&, std::string&)> saveFn, int line) {
        std::unique_ptr<Doc> d(new Doc());
        d->key = key;
        d->path = path;
        d->label = label;
        d->language = language;
        d->saveFn = std::move(saveFn);
        d->crlf = text.find("\r\n") != std::string::npos;
        d->code.SetLanguage(wordsFor(d->language));
        if (cfg.palette) d->code.SetPalette(*cfg.palette);
        else d->code.Edit().SetPalette(UI::DesignCodePalette());   // the design in force (frame() follows a change)
        d->code.Edit().SetFolding(true);
        applyView(*d);
        d->code.SetText(text);
        d->saved = d->code.Edit().GetText();
        d->seenVersion = d->code.Edit().Version();
        d->gotoLine = line;
        if (!d->path.empty()) noteDiskTime(*d);
        docs.push_back(std::move(d));
        active = (int)docs.size() - 1;
        return *docs.back();
    }

    bool openDocument(const DocumentSpec& spec, int line) {
        if (spec.key.empty()) return false;
        if (showKey(spec.key, line)) return true;
        const std::string path = spec.path.empty() ? std::string() : Normal(spec.path);
        const std::string label = !spec.label.empty() ? spec.label : (path.empty() ? spec.key : fs::u8path(path).filename().u8string());
        const std::string language = !spec.language.empty() ? spec.language : EngineLanguageOf(path);
        Doc& d = addDoc(spec.key, path, label, language, spec.text, spec.save, line);
        if (!path.empty()) {
            recent.Push(path);
            if (history.Versions(path).empty()) history.Record(path, spec.text, now(), "Opened");
            else history.MaybeRecord(path, spec.text, now());
        }
        check(d);
        notice.clear();
        return true;
    }

    Doc* byKey(const std::string& key) {
        for (auto& d : docs) if (d->key == key) return d.get();
        return nullptr;
    }
    const Doc* byKey(const std::string& key) const {
        for (const auto& d : docs) if (d->key == key) return d.get();
        return nullptr;
    }

    // The checks' marks, then the paused line on top (a wash and a note in the gutter's tooltip).
    void applyMarks(Doc& d) {
        d.code.SetErrorMarkers(d.marks);
        if (d.execLine <= 0) return;
        std::vector<UI::CodeMarker> m = d.code.Edit().Markers();
        UI::CodeMarker x;
        x.line = d.execLine - 1;
        x.message = "Paused here (line " + std::to_string(d.execLine) + ")";
        x.color = Rgb(240, 200, 80);
        x.lineColor = Rgb(240, 200, 80, 60);
        m.push_back(x);
        d.code.Edit().SetMarkers(m);
    }

    bool openPath(const std::string& path) {
        std::error_code ec;
        const fs::path p = fs::u8path(path);
        if (fs::is_directory(p, ec)) return openFolder(path);
        if (fs::is_regular_file(p, ec)) {
            if (folder.empty()) openFolder(Normal(path).substr(0, Normal(path).find_last_of('/')));
            return openFile(path, 0);
        }
        notice = "Not found: " + path;
        return false;
    }

    std::string diskText(const Doc& d) const {
        std::string t = d.code.Edit().GetText();
        if (!d.crlf) return t;
        std::string out;
        out.reserve(t.size() + t.size() / 16);
        for (char c : t) { if (c == '\n') out += '\r'; out += c; }
        return out;
    }

    bool dirty(const Doc& d) const { return d.code.Edit().GetText() != d.saved; }

    bool save(Doc& d) {
        const std::string text = diskText(d);
        if (d.saveFn) {
            std::string why;
            if (!d.saveFn(text, why)) { notice = "Could not save " + d.label + (why.empty() ? std::string() : ": " + why); return false; }
        } else if (d.path.empty() || !WriteText(d.path, text)) { notice = "Could not save " + (d.path.empty() ? d.label : d.path); return false; }
        d.saved = d.code.Edit().GetText();
        d.conflict = false;
        if (!d.path.empty()) { history.Record(d.path, text, now(), "Saved"); noteDiskTime(d); }
        check(d);
        if (!d.path.empty()) indexedScripts.clear();   // the project index goes stale: built again when the worker is free
        notice = "Saved " + (d.path.empty() ? d.label : relative(d.path));
        if (cfg.saved) cfg.saved(d.path.empty() ? d.key : d.path, text);
        if (panel == P_History && activeDoc() == &d) loadVersions();
        return true;
    }

    bool saveAll() {
        bool ok = true;
        int n = 0;
        for (auto& d : docs) if (dirty(*d)) { ok = save(*d) && ok; ++n; }
        if (ok) notice = n ? "Saved " + std::to_string(n) + (n == 1 ? " file" : " files") : "Nothing to save";
        return ok;
    }

    void close(int index) {
        if (index < 0 || index >= (int)docs.size()) return;
        const Doc& gone = *docs[(std::size_t)index];
        closed.push_back(Closed{gone.key, gone.path, gone.code.Edit().Caret().line + 1});
        if (closed.size() > 30) closed.erase(closed.begin());
        if (promptKey == gone.key) { promptOpen = false; promptKey.clear(); }
        docs.erase(docs.begin() + index);
        if (active >= (int)docs.size()) active = (int)docs.size() - 1;
        else if (active > index) --active;
        if (panel == P_History) loadVersions();
    }

    // The checks now, in this frame: a small file, a save, and F7 (which says how many problems there are). startCheck
    // (ScriptIdeAppWork.cpp) is the one for a file that may be large.
    void check(Doc& d) {
        if (compiledDoc(d) && checkCompiled(d)) return;   // the compiler's own checks (ScriptIdeAppCompiled.cpp)
        const std::string text = d.code.Edit().GetText();
        d.problems = cfg.check ? cfg.check(d.language, d.path, text) : CheckScript(d.language, text);
        if (cfg.moreProblems) d.problems = cfg.moreProblems(d.language, d.path, text, std::move(d.problems));
        showProblems(d);
    }

    // The problems' marks on the lines (and the paused line over them).
    void showProblems(Doc& d) {
        d.checking.reset();   // a worker's check of this tab still running is overtaken by these
        d.checkedVersion = d.code.Edit().Version();
        std::map<int, std::string> marks;   // one per line, an error over a warning
        for (const Diagnostic& p : d.problems) {
            if (p.line < 1) continue;
            auto it = marks.find(p.line);
            const std::string msg = (p.severity == 0 ? "" : "warning: ") + p.message;
            if (it == marks.end()) marks[p.line] = msg;
            else if (p.severity == 0 && it->second.rfind("warning: ", 0) == 0) it->second = msg;   // an error wins over a warning
        }
        d.marks = std::move(marks);
        applyMarks(d);
    }

    std::size_t findInFiles(const std::string& needle, const FindOptions& opt) {
        findResults.clear();
        findError.clear();
        if (needle.empty()) return 0;
        std::map<std::string, std::string> texts;
        for (const std::string& s : scripts) {
            bool ok = false;
            std::string t = FileText(s, ok);
            if (ok) texts[s] = std::move(t);
        }
        for (const auto& d : docs) if (!d->path.empty()) texts[d->path] = d->code.Edit().GetText();   // open files: what the tab holds
        findResults = FindInTexts(texts, needle, opt, 2000, &findError);
        notice = findError.empty() ? std::to_string(findResults.size()) + " matches in the project" : "Bad pattern: " + findError;
        return findResults.size();
    }

    void loadVersions() {
        versions.clear(); diff.clear(); versionSel = -1;
        if (const Doc* d = activeDoc(); d && !d->path.empty()) versions = history.Versions(d->path);
    }

    void showVersion(int i) {
        versionSel = i;
        diff.clear();
        const Doc* d = activeDoc();
        if (!d || i < 0 || i >= (int)versions.size()) return;
        diff = LineDiff(history.Load(versions[(std::size_t)i]), d->code.Edit().GetText());
    }

    bool restore(const HistoryVersion& v) {
        Doc* d = activeDoc();
        if (!d || v.file.empty()) return false;
        std::string text = history.Load(v);
        text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
        UI::CodeEdit& e = d->code.Edit();
        e.SelectAll();
        e.BreakUndoGroup();
        e.InsertText(text.c_str());   // one undo step: Ctrl+Z brings the text before the restore back
        e.BreakUndoGroup();
        notice = "Restored the copy of " + TimeText(v.time) + " (not saved yet)";
        return true;
    }

    void openPanel(int p) {
        panel = panel == p ? P_None : p;
        if (panel == P_History) loadVersions();
        if (panel == P_Find) findFocus = true;
    }

    void run() { runActive(); }   // ScriptIdeAppRun.cpp

    // The word before the caret (letters, digits, '_') and where it starts.
    std::string wordBeforeCaret(const Doc& d, int& startCol) const {
        const UI::CodePos c = d.code.Edit().Caret();
        const std::string& line = d.code.Edit().Line(c.line);
        int a = std::min(c.col, (int)line.size());
        while (a > 0 && (std::isalnum((unsigned char)line[(std::size_t)a - 1]) || line[(std::size_t)a - 1] == '_')) --a;
        startCol = a;
        return line.substr((std::size_t)a, (std::size_t)(std::min(c.col, (int)line.size()) - a));
    }

    // Open (or refresh) the list for the word before the caret. A typed word needs 2 letters; Ctrl+Space asks with any. Never
    // inside a comment or a string.
    void startCompletion(Doc& d, bool asked) {
        int start = 0;
        const std::string prefix = wordBeforeCaret(d, start);
        const UI::CodePos c = d.code.Edit().Caret();
        const std::string text = d.code.Edit().GetText();
        const std::size_t at = OffsetOf(text, c.line + 1, c.col);
        // after a '.' or ':' (members) any prefix will do
        const std::size_t wordStart = OffsetOf(text, c.line + 1, start);
        const bool member = wordStart > 0 && (text[wordStart - 1] == '.' || text[wordStart - 1] == ':');
        if (!asked && !member && prefix.size() < 2) { acOpen = false; return; }
        if (!prefix.empty() && std::isdigit((unsigned char)prefix[0])) { acOpen = false; return; }
        if (at > 0) {
            const std::vector<char> mask = CodeMaskFor(d.language, text.substr(0, at));
            if (!mask.empty() && !mask.back() && text[at - 1] != '\n') { acOpen = false; return; }
        }
        acItems = cfg.complete ? cfg.complete(d.language, text, c.line + 1, c.col, prefix)
                               : DefaultCompletions(wordsFor(d.language), text, prefix);
        // a program or module: the compiler's list replaces this one when it comes (ScriptIdeAppCompiled.cpp)
        if (compiledDoc(d)) askCompletion(d, c.line, c.col, asked);
        takenFirst(acItems);
        acPrefix = prefix;
        acSel = 0;
        acOpen = !acItems.empty();
    }

    // Items taken before come first, in the order the provider gave (the host's list, and the compiler's when it comes).
    void takenFirst(std::vector<CompletionItem>& items) const {
        std::stable_sort(items.begin(), items.end(), [this](const CompletionItem& x, const CompletionItem& y) {
            const auto ix = taken.find(x.label), iy = taken.find(y.label);
            return (ix == taken.end() ? 0 : ix->second) > (iy == taken.end() ? 0 : iy->second);
        });
    }

    // Replace the word before the caret with the item's text: one undo step.
    void acceptCompletion(Doc& d, std::size_t i) {
        if (i >= acItems.size()) return;
        const CompletionItem item = acItems[i];
        UI::CodeEdit& e = d.code.Edit();
        int start = 0;
        wordBeforeCaret(d, start);
        const UI::CodePos c = e.Caret();
        e.BreakUndoGroup();
        e.SetSelection(UI::CodePos{c.line, start}, c);
        e.InsertText((item.insert.empty() ? item.label : item.insert).c_str());
        e.BreakUndoGroup();
        if (item.caretBack > 0) {
            const UI::CodePos p = e.Caret();
            e.SetCaret(UI::CodePos{p.line, std::max(0, p.col - item.caretBack)});
        }
        ++taken[item.label];
        d.seenVersion = e.Version();
        d.editedAt = UI::GetTime();
        acOpen = false;
    }

    // Up / Down / Enter / Tab / Esc this frame: handled here (true), so the code widget does not see them.
    bool completionKeys(Doc& d) {
        auto key = [](UI::KeyId k) { return UI::IsKeyPressed(k, true); };
        const int n = (int)acItems.size();
        if (key(UI::KeyId_Escape)) { acOpen = false; return true; }
        if (key(UI::KeyId_Down)) { acSel = n ? (acSel + 1) % n : 0; return true; }
        if (key(UI::KeyId_Up)) { acSel = n ? (acSel + n - 1) % n : 0; return true; }
        if (key(UI::KeyId_Enter) || key(UI::KeyId_Tab)) { acceptCompletion(d, (std::size_t)acSel); return true; }
        return false;
    }

    // A box drawn over everything (lists and notes beside the caret): its fill and edge; the draw list to draw its inside on.
    static const UI::DrawListHandle& PopupBox(float x, float y, float w, float h) {
        const auto& fg = UI::GetForegroundDrawList();
        fg->AddRectFilled(UI::Vec2(x, y), UI::Vec2(x + w, y + h), kPanel, 4.0f);
        fg->AddRect(UI::Vec2(x, y), UI::Vec2(x + w, y + h), kLine, 4.0f, 1.0f);
        return fg;
    }
    // Where a box of (w, h) beside the caret of `e` goes: under the caret's line, or above it when it would leave the app's
    // rectangle; never past the rectangle's right edge (okayscriptide::PlaceCaretPopup). `preferAbove`: signature help. A box above
    // the line stops at the top of the code (it never covers the tabs or the menu row).
    // `keep`: the side the box had last frame while it stays open (it stays there while it fits; okayscriptide::CaretSide).
    okayscriptide::CaretPopup caretBox(UI::CodeEdit& e, float w, float h, bool preferAbove = false, float gap = 0.0f, int keep = 0) const {
        const UI::Vec2 at = e.CaretScreenPosBelow();
        const float top = std::min(appY + appH, std::max(appY, e.ViewRect().y));
        return okayscriptide::PlaceCaretPopup(at.x, at.y, e.LineHeight(), w, h, appX, top, appW, appY + appH - top, preferAbove, gap, keep);
    }
    // A note beside the caret (signature help) while a list is open there too this frame (`caretList`): never on top of the list.
    okayscriptide::CaretPopup caretNote(UI::CodeEdit& e, float w, float h, float gap) const {
        if (!caretList.on) return caretBox(e, w, h, true, gap);
        const UI::Vec2 at = e.CaretScreenPosBelow();
        const float top = std::min(appY + appH, std::max(appY, e.ViewRect().y));
        return okayscriptide::PlaceCaretNote(at.x, at.y, e.LineHeight(), w, h, appX, top, appW, appY + appH - top, gap, caretList.at, caretList.h);
    }
    // The list drawn at the caret this frame (the completion list or the quick fixes), for caretNote; cleared before each frame's boxes.
    struct CaretList { bool on = false; okayscriptide::CaretPopup at; float h = 0.0f; } caretList;
    int acSide = 0;   // the side of the caret's line the completion list is on while it stays open (okayscriptide::CaretSide; 0 closed)
    // The row under the pointer in a list: a lighter fill than the chosen row's (which the keyboard moves).
    static UI::Color32 RowHoverFill() { return (kHover & 0x00FFFFFFu) | (((kHover >> 24) / 2u) << 24); }   // half as solid
    // A list that holds more rows than it shows: a thin bar at its right edge, its lit part the rows shown.
    static void MoreRowsBar(const UI::DrawListHandle& dl, float x, float y, float trackH, int first, int shown, int total, float w) {
        const okayscriptide::MoreRowsMark mk = okayscriptide::FitMoreRowsMark(first, shown, total, trackH, w * 4.0f);
        if (mk.len <= 0.0f) return;
        dl->AddRectFilled(UI::Vec2(x, y), UI::Vec2(x + w, y + trackH), kLine, w * 0.5f);
        dl->AddRectFilled(UI::Vec2(x, y + mk.y0), UI::Vec2(x + w, y + mk.y0 + mk.len), kDim, w * 0.5f);
    }

    static UI::Color32 KindColor(char k) {
        switch (k) {
        case 'k': return Rgb(204, 120, 50);
        case 'T': return Rgb(78, 201, 176);
        case 'f': case 'm': return Rgb(255, 198, 109);
        case 'p': return Rgb(150, 190, 230);
        default: return Rgb(160, 160, 170);
        }
    }

    // The list under the caret, each row with its kind letter and detail; the selected item's doc and example beside it.
    void drawCompletion(Doc& d) {
        const float lh = UI::GetTextLineHeight(), rowH = lh + 6.0f;
        const int shown = std::min((int)acItems.size(), 10);
        const int first = std::max(0, std::min(acSel - shown + 1, (int)acItems.size() - shown));
        float w = px(220.0f);
        for (int i = first; i < first + shown; ++i)
            w = std::max(w, UI::CalcTextWidth(acItems[(std::size_t)i].label.c_str()) + UI::CalcTextWidth(acItems[(std::size_t)i].detail.c_str()) + 60.0f);
        w = std::min(w, std::max(px(220.0f), std::min(px(520.0f), appW)));
        const float h = rowH * (float)shown + 8.0f;
        // under the caret; above it at the app's bottom edge. It keeps its side while it stays open: typing makes it shorter, and a
        // list that then fits under the line must not jump there from above it
        const okayscriptide::CaretPopup at = caretBox(d.code.Edit(), w, h, false, 0.0f, acSide);
        acSide = at.above ? okayscriptide::CaretSide_Above : okayscriptide::CaretSide_Under;
        caretList.on = true; caretList.at = at; caretList.h = h;
        const auto& fg = PopupBox(at.x, at.y, w, h);
        const UI::Vec2 m = UI::GetMousePos();
        int click = -1;
        for (int i = first; i < first + shown; ++i) {
            const CompletionItem& it = acItems[(std::size_t)i];
            const float ry = at.y + 4.0f + rowH * (float)(i - first);
            const bool hover = m.x >= at.x && m.x < at.x + w && m.y >= ry && m.y < ry + rowH;
            if (i == acSel) fg->AddRectFilled(UI::Vec2(at.x + 3, ry), UI::Vec2(at.x + w - 3, ry + rowH), kHover, 3.0f);
            else if (hover) fg->AddRectFilled(UI::Vec2(at.x + 3, ry), UI::Vec2(at.x + w - 3, ry + rowH), RowHoverFill(), 3.0f);
            float tx = at.x + 10;
            if (it.kind) {
                const char letter[2] = {it.kind, 0};
                fg->AddText(UI::Vec2(tx, ry + 3), KindColor(it.kind), letter);
                tx += 16;
            }
            fg->AddText(UI::Vec2(tx, ry + 3), kText, it.label.c_str());
            if (!it.detail.empty()) {
                const float lw = UI::CalcTextWidth(it.label.c_str());
                fg->AddText(UI::Vec2(tx + 14 + lw, ry + 3), kDim, Fit(it.detail, std::max(20.0f, at.x + w - tx - lw - 24)).c_str());
            }
            if (hover && UI::IsMouseClicked(0)) click = i;
        }
        MoreRowsBar(fg, at.x + w - 5.0f, at.y + 4.0f, h - 8.0f, first, shown, (int)acItems.size(), 2.0f);
        // the details pane
        if (acSel >= 0 && acSel < (int)acItems.size()) {
            const CompletionItem& it = acItems[(std::size_t)acSel];
            if (!it.doc.empty() || !it.example.empty()) {
                const float pw = px(340.0f), dispW = UI::GetFrameInput().displayW;
                float paneX = at.x + w + 6;
                if (dispW > 0 && paneX + pw > dispW) paneX = at.x - pw - 6 >= 0 ? at.x - pw - 6 : std::max(0.0f, dispW - pw);   // keep it on screen
                std::vector<std::string> lines;   // the doc wrapped to the pane, then the example's lines
                auto wrap = [&](const std::string& text) {
                    std::istringstream in(text);
                    std::string para;
                    while (std::getline(in, para)) {
                        std::string cur;
                        std::istringstream words(para);
                        std::string wd;
                        while (words >> wd) {
                            const std::string next = cur.empty() ? wd : cur + " " + wd;
                            if (!cur.empty() && UI::CalcTextWidth(next.c_str()) > pw - 20) { lines.push_back(cur); cur = wd; }
                            else cur = next;
                        }
                        lines.push_back(cur);
                    }
                };
                wrap(it.doc);
                const std::size_t docLines = lines.size();
                std::vector<std::string> ex;
                if (!it.example.empty()) { std::istringstream in(it.example); std::string l; while (std::getline(in, l)) ex.push_back(l); }
                const float ph = 12 + rowH * (float)(docLines + (ex.empty() ? 0 : ex.size() + 1));
                const float dispH = UI::GetFrameInput().displayH;
                const float paneY = dispH > 0 && at.y + ph > dispH ? std::max(0.0f, dispH - ph) : at.y;   // and not off its bottom
                PopupBox(paneX, paneY, pw, ph);
                float y = paneY + 6;
                for (std::size_t i = 0; i < docLines; ++i, y += rowH) fg->AddText(UI::Vec2(paneX + 10, y), i == 0 ? kText : kDim, lines[i].c_str());
                if (!ex.empty()) {
                    fg->AddText(UI::Vec2(paneX + 10, y), kDim, "Example");
                    y += rowH;
                    fg->AddRectFilled(UI::Vec2(paneX + 8, y - 2), UI::Vec2(paneX + pw - 8, y + rowH * (float)ex.size()), kBack, 3.0f);
                    for (const std::string& l : ex) { fg->AddText(UI::Vec2(paneX + 14, y), Rgb(206, 214, 160), l.c_str()); y += rowH; }
                }
            }
        }
        if (click >= 0) acceptCompletion(d, (std::size_t)click);
    }

    void frame(float X, float Y, float W, float H);
    void drawMenu(float X, float Y, float W, float h);
    void drawTree(float X, float Y, float W, float H, bool modal);
    void drawTabs(float X, float Y, float W, float h, bool modal);
    void drawCode(float X, float Y, float W, float H, bool modal);
    void drawPanel(float X, float Y, float W, float H, bool modal);
    void drawStatus(float X, float Y, float W, float h);
    void drawGoToFile(float X, float Y, float W, float H);
    void drawOpenFolder(float X, float Y, float W, float H);
};


} // namespace scriptide
