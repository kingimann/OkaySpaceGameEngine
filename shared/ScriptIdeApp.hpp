#pragma once
// Script Editor (docs/feature_map/13-scripting.md 13.5): the script editor drawn with OkayUI inside a rectangle. A project folder's
// scripts as a tree, one tab per open file (our own code widget, OkayUI::CodeEdit through scripteditor::ScriptEditorCodeEdit),
// save, Find in Files, Go to File, Local History with a diff and Restore, the checker's errors and warnings on the lines, a
// status line, and settings kept in a file of their own.
// ONE implementation for two hosts (owner, 2026-11-26: "script editor ... should also be their own separate program while also
// allowing user to use it inside"), the same way as the Browser (shared/BrowserApp.hpp):
//   * the Script Editor program (scripteditor/main.cpp, `okay-script-editor <folder|file>`) draws it over its whole window;
//   * the editor hosts it in a window of its own (editor/ScriptEditorAppHost.cpp), on the open project, with the editor's live
//     data: its language words and hover docs, its palette, the editor plugins' checks, and "show in the scene's Script Editor".
// What it decides comes from the headless model (editor/ScriptIde.hpp: the script list and tree, Go to File ranking, find in
// texts, BasicLint, Local History, LineDiff) and the engine's checkers (okay::CreateScriptVM(...)->ValidateAll). Nothing here
// knows the editor; the editor's data comes in through Config's hooks.
//
// Written from general editor behaviour (a tree beside tabs of files, a search panel, a status line); no code, names, icons or
// look taken from any other editor (rule 19a).
#include "ScriptIde.hpp"
#include "ScriptEditorCodeEdit.hpp"
#include "ScriptIdeRunKinds.hpp"   // the kinds of script files and what the okayscript command does with each

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace okay { class ScriptComponent; }

namespace scriptide {

/// What the Script Editor keeps between runs (one small JSON file, read with the engine's okay::json). Shared by the program and the
/// editor's window when both use the same file.
struct AppSettings {
    int tabSize = 4;
    bool wordWrap = false;
    bool showWhitespace = false;
    bool showTree = true;
    float codeFontPx = 15.0f;                 ///< the code's line of text, in pixels (10..32)
    bool showMinimap = true;                  ///< the overview of the whole file beside the code (click to scroll)
    bool showRuler = true;                    ///< a faint line at column 120
    bool inlineProblems = true;               ///< a line's first problem written after its code
    bool syntaxColors = true;
    bool autoClose = true;                    ///< brackets and quotes typed in pairs
    bool liveSync = true;                     ///< an open file changed outside is loaded again (a changed tab asks first)
    int density = 1;                          ///< 0 compact, 1 comfortable, 2 spacious: the space between code lines
    std::string lastFolder;                   ///< the folder that was open last (the program opens it again with no argument)
    std::vector<std::string> recentFolders;   ///< most recent first, at most 10
    // ---- the sidebar and Run (ScriptIdeAppSide.cpp, ScriptIdeAppRun.cpp) ----
    int sideTab = 0;                          ///< the sidebar's page: 0 Files, 1 Outline, 2 Problems, 3 Search, 4 Run, 5 Examples
    int sideWidth = 0;                        ///< the sidebar's width in pixels (dragged at its edge; 0 = a share of the window)
    int runFrames = 60;                       ///< a game script's Run: this many frames of 1/60 s (1..36000)
    std::string runArgs;                      ///< a program's arguments (split at spaces; "double quotes" keep spaces)
    std::string runFolder;                    ///< a program's working folder ("" = the file's folder)
    std::string okayscriptPath;               ///< the OkayScript compiler chosen by hand ("" = looked for: FindOkayScriptCompiler)
    std::map<std::string, int> runKinds;      ///< Run as, per file (a RunKind; files left on Auto are not kept), at most 200

    std::string Serialize() const;
    /// Read what Serialize wrote; unknown keys, bad values and a file that is not JSON are skipped (each field keeps its default),
    /// numbers are clamped.
    static AppSettings Parse(const std::string& text);
    /// Put `folder` first in recentFolders (moving it when it was there) and make it lastFolder.
    void NoteFolder(const std::string& folder);
};

/// The checks the Script Editor runs without the editor: the engine's own checker for the language (ValidateAll; Lua and
/// JavaScript also their Lint), then BasicLint with the language's built-in names as the known names. Severity 0 error, 1 warning.
std::vector<Diagnostic> CheckScript(const std::string& language, const std::string& text);

/// Run > Run without a scene: the script on a throwaway object in a scene of its own (no physics), Start and three Update frames
/// of 1/60 s, so nothing in a real scene is touched. `prepare` sets the component up first (the editor copies the Inspector's
/// field values). The message says what happened ("Test run OK ...", the compile error, the runtime error). Its print / log
/// lines go to the engine's log.
struct TestRunResult { bool ok = false; std::string message; };
TestRunResult TestRunScript(const std::string& language, const std::string& text,
                            const std::function<void(okay::ScriptComponent&)>& prepare = {});
/// The same with `frames` Update frames of 1/60 s (1..36000), and every line the engine's log got meanwhile (the script's
/// print / log lines, its errors) added to `output` when given.
TestRunResult TestRunScript(const std::string& language, const std::string& text, int frames, std::vector<std::string>* output,
                            const std::function<void(okay::ScriptComponent&)>& prepare = {});

// RunKind (Auto, GameScript, Program, ScriptVm, Module), DetectRunKind, FindOkayScriptCompiler, ParseOutputPlace and
// SplitRunArguments: ScriptIdeRunKinds.hpp.

/// The words the code is coloured with when the host gives none: the language's keywords and the engine's built-in names
/// ("okayscript", "lua", "javascript"; anything else: C-like words). Made once per language.
const scripteditor::LanguageWords& DefaultWordsFor(const std::string& language);

/// One suggestion of the completion list: what the list shows, what replaces the word before the caret, a short line beside it.
struct CompletionItem {
    std::string label, insert, detail;
    char kind = 0;            ///< what the list marks it as: 'k' keyword, 'T' type, 'f' function, 'v' variable, 'm' method, 'p' property
    std::string doc, example; ///< the details pane beside the list (empty: no pane)
    int caretBack = 0;        ///< after inserting, the caret goes this many bytes back (inside "()": 1)
};
/// The default completions: the language's keywords and known names (with the first line of their hover doc) and the words of the
/// text, matching `prefix` as a fuzzy subsequence (FuzzyScore), best first, the prefix itself left out; at most `maxItems`.
std::vector<CompletionItem> DefaultCompletions(const scripteditor::LanguageWords& words, const std::string& text,
                                               const std::string& prefix, std::size_t maxItems = 40);

/// A document a host opens that is not simply a file on disk, or whose saving the host does: the editor's Script components
/// (a component's script, saved to its file and given to the component), or any text the host keeps.
struct DocumentSpec {
    std::string key;        ///< unique among the open documents ("scene:<object guid>/<n>", or the file's path)
    std::string path;       ///< the file it is ("" when none: no Local History, no Find in Files on disk)
    std::string label;      ///< the tab's text ("" = the file name)
    std::string language;   ///< "okayscript", "lua", "javascript", "csharp" ("" = from the path)
    std::string text;       ///< the text to edit
    /// Save: the host keeps the text (true) or says why not (false and `why`). Empty: written to `path`.
    std::function<bool(const std::string& text, std::string& why)> save;
};

/// What the Debugger panel shows while a script is stopped (the host's debugger fills it: the editor from
/// okay::scriptdbg::ScriptDebugger). Values are text, so the app needs no engine types.
struct DebugVar { std::string name, value, type; };
struct DebugFrameRow { std::string function, file; int line = 0; };
struct DebugView {
    bool stopped = false;
    std::string reason, file, message;   ///< "breakpoint", "step", "pause", "error"; the error's text
    int line = 0;
    std::vector<DebugFrameRow> frames;   ///< the call stack, innermost first
    int frame = 0;                       ///< the frame whose locals are shown
    std::vector<DebugVar> locals;
    std::vector<DebugVar> watches;       ///< name = the expression; type "error" when it could not be worked out
};

/// One function of the scripting API for Insert > API Command: its name, signature ("move(x, y)") and what it does.
struct ApiEntry { std::string name, signature, doc; };

/// A command of the command list (Ctrl+Shift+P) and Search Everywhere: its title, its keys as text ("" = none), what it does.
struct AppCommand { std::string title, shortcut; std::function<void()> run; };

/// One line of the Output panel: 0 a line of ours ("Running ..."), 1 the program's standard output, 2 its standard error, 3 a
/// game script's log line. `file` and `line` when it points at a place (ParseOutputPlace; a click opens it there).
struct RunOutputLine { int stream = 1; std::string text, file; int line = 0, col = 0; };
/// One finished (or running) Run: the Run page lists the recent ones, a click shows its output again.
struct RunRecord {
    std::string file, label;   ///< the file run (its path, or the document's key) and the tab's name
    RunKind kind = RunKind::GameScript;
    bool running = false, ok = false, stopped = false;
    int exitCode = 0;
    double seconds = 0.0;       ///< how long it took
    std::vector<RunOutputLine> output;
};

/// One script of the host's scene (the editor: a Script component), listed in the tree's "Scene scripts" section.
struct SceneScript {
    std::string key;        ///< the document key the host opens it under (DocumentSpec::key)
    std::string label;      ///< the script ("Player.lua", or "(no file)")
    std::string object;     ///< the object it is on ("" = not on an object: a script opened from the project)
    std::string path;       ///< its file ("" = it lives only in the scene)
};

class ScriptIdeApp {
public:
    struct Config {
        std::string settingsPath;               ///< the settings file ("" = nothing is kept: tests)
        std::string idPrefix = "##scripteditor";   ///< prefix of the OkayUI window names (unique in the host's frame)
        bool quitItem = false;                  ///< File has Quit (Ctrl+Q): the program's own window
        bool useCodeFont = true;                ///< draw code in the embedded JetBrains Mono (false: the UI font; tests)
        // ---- hooks (all optional) ----
        /// The words of a language (keywords, types, known names with hover docs). Empty or null: DefaultWordsFor.
        std::function<const scripteditor::LanguageWords*(const std::string& language)> wordsFor;
        /// The code widget's palette (kScriptPaletteSize colours). Null: the widget's own.
        const scripteditor::ScriptPalette* palette = nullptr;
        /// The checks of a file. Empty: CheckScript.
        std::function<std::vector<Diagnostic>(const std::string& language, const std::string& path, const std::string& text)> check;
        /// More problems added after the checks (the editor: its plugins' lint).
        std::function<std::vector<Diagnostic>(const std::string& language, const std::string& path, const std::string& text,
                                              std::vector<Diagnostic> own)> moreProblems;
        /// Run > Run (F5): the host runs the document (its path, or its key when it has none). Returns a line for the status line.
        /// Empty: TestRunScript (a sandbox scene: Start and three Update frames).
        std::function<std::string(const std::string& path)> run;
        std::string runLabel = "Run";
        /// Run > "Show in <hostName>": the host shows the file in its own view at a line (the editor: its Script Editor
        /// window). Empty: no such item.
        std::function<void(const std::string& path, int line)> showInHost;
        std::string hostName;
        /// A file was saved (the editor: a line in its Console; the program: nothing).
        std::function<void(const std::string& path, const std::string& text)> saved;
        /// File > Open Folder's "Browse..." button: ask the system for a folder and call back with it (the program:
        /// okay::filedialog::FolderOne). Empty: only the typed path.
        std::function<void(const std::string& start, std::function<void(const std::string&)> chosen)> pickFolder;
        /// The completion list while typing a word (Ctrl+Space asks at once). Empty: DefaultCompletions with the language's words.
        std::function<std::vector<CompletionItem>(const std::string& language, const std::string& text, int line, int col,
                                                  const std::string& prefix)> complete;
        /// Signature help: the signature of a function `name` ("move(x, y, z)", "" = unknown) and its doc, shown above the caret
        /// while it is inside a call to it. Empty: the first line of the language's hover doc when it is a signature.
        std::function<std::string(const std::string& language, const std::string& name, std::string& doc)> signature;
        /// Format Document (Ctrl+Alt+L): true and the formatted text, or false for the built-in formatting (Lua and JavaScript by
        /// their blocks, the rest by braces). The editor: its plugins' formatters.
        std::function<bool(const std::string& language, const std::string& path, const std::string& text, std::string& out)> format;
        /// A document's breakpoints changed (a click in the gutter or F9): its key and the 1-based lines.
        std::function<void(const std::string& key, const std::vector<int>& lines)> breakpointsChanged;
        /// Run > Continue / Step Over while a document shows an execution line (SetExecutionLine): the host's debugger gets
        /// "continue" or "step". Empty: no such items.
        std::function<void(const std::string& command)> debug;
        /// The Debugger panel's contents (Run > Debugger Panel): the stop, the call stack, the locals and the watches. Its
        /// buttons and fields send `debug` commands: "continue", "step", "into", "out", "pause", "frame <n>", "watch <expr>",
        /// "unwatch <expr>". Empty: the panel says no debugger is attached.
        std::function<DebugView()> debugView;
        // ---- the host's scene (the editor's Script components) ----
        /// The scene's scripts for the tree's "Scene scripts" section (asked every frame the tree shows). Empty: no section.
        std::function<std::vector<SceneScript>()> sceneScripts;
        /// The document for a key the app was given before (a click in "Scene scripts", Ctrl+Shift+T on a closed tab). False
        /// when the host has no such script any more.
        std::function<bool(const std::string& key, DocumentSpec& out)> documentFor;
        /// The languages the language menu and New Script offer. Empty: okay::AvailableScriptLanguages().
        std::vector<std::string> languages;
        /// A document's language was changed in the app (the editor: the component's language).
        std::function<void(const std::string& key, const std::string& language)> languageChanged;
        /// New Script's "Also attach it to <name>": the name of the object the host would attach to ("" = none, no box).
        std::function<std::string()> attachTarget;
        /// Attach a script file New Script made to that object; true and the key of its document (opened with documentFor), or
        /// false (the file is then opened as a file).
        std::function<bool(const std::string& path, const std::string& language, std::string& key)> attachScript;
        /// Insert's snippets for a language (Behaviour Template, the C# snippets, the host's plugin snippets). Empty: BuiltinSnippets.
        std::function<std::vector<Snippet>(const std::string& language)> snippets;
        /// Insert > API Command's list for a language. Empty: the engine's bound names and their docs (Lua, JavaScript).
        std::function<std::vector<ApiEntry>(const std::string& language)> api;
        /// Help > Scripting Reference (the editor: its Scripting Reference window). Empty: no such item.
        std::function<void()> showDocs;
        /// File > Open in External Editor (a text editor of the system). Empty: no such item.
        std::function<void(const std::string& path)> openExternal;
        /// View > Window: the host's items for the window the app is in (the editor: Float Window, Dock Window).
        std::function<std::vector<AppCommand>()> windowCommands;
        /// More commands for the command list and Search Everywhere (the editor: its plugins' commands).
        std::function<std::vector<AppCommand>()> commands;
        /// Files > Reveal: show a file or folder in the system's file manager (the program and the editor: their Reveal). Empty: no
        /// such item.
        std::function<void(const std::string& path)> reveal;
        /// Where the Examples page looks for the shipped examples (a folder holding `okayscript_native` and the like). Empty: the
        /// `examples` folder beside the running program, one folder up from it (the Windows package: Tools\..\examples), or
        /// in a folder above it (a build tree in a checkout).
        std::string examplesFolder;
        /// The running program's folder FindOkayScriptCompiler starts from. Empty: okayproc::ExecutableFolder(). Tests set it.
        std::string exeFolder;
        /// Compiled OkayScript (programs and module files: ScriptIdeRunKinds.hpp) is checked, completed and explained by the compiler's
        /// language server (`okayscript lsp`, ScriptIdeLanguageServer.hpp), started when the first such file is open. False: never
        /// started (programs get the script checker, as game scripts do; golden tests that must not depend on an okayscript on PATH).
        bool languageServer = true;
        /// A clock in milliseconds since 1970 for Local History and for how long a run took (empty: the system clock, and the steady
        /// clock for run times). Tests pin it.
        std::function<std::int64_t()> nowMs;
        /// Files at least this big (bytes) open over several frames with a loading bar (read in pieces, then coloured line by
        /// line), so the window keeps drawing. 0: every file opens at once.
        std::size_t largeFileBytes = 256u * 1024u;
        /// How long the loading bars' work may take in one frame, in milliseconds.
        double workBudgetMs = 6.0;
    };

    explicit ScriptIdeApp(Config config);
    ~ScriptIdeApp();
    ScriptIdeApp(const ScriptIdeApp&) = delete;
    ScriptIdeApp& operator=(const ScriptIdeApp&) = delete;

    /// Open a project folder: its scripts show in the tree, Find in Files and Go to File search them, Local History is kept in
    /// its `.okay/history`. Open files stay open. False when it is not a folder.
    bool OpenFolder(const std::string& folder);
    /// Open a file in a tab (or show its tab) at a 1-based line (0: where it was). False when it cannot be read.
    bool OpenFile(const std::string& path, int line = 0);
    /// Open a host's document in a tab (or show its tab when one with the same key is open; its text is then left as it is).
    bool OpenDocument(const DocumentSpec& spec, int line = 0);
    /// The open document with this key: its text in the tab (with unsaved edits), whether it differs from what was saved.
    bool HasDocument(const std::string& key) const;
    std::string DocumentText(const std::string& key) const;
    bool DocumentDirty(const std::string& key) const;
    /// Put new text into an open document from outside (the file changed on disk, the host's copy changed): replaces the text
    /// and what counts as saved. False when no such document is open.
    bool ReloadDocument(const std::string& key, const std::string& text);
    /// Breakpoints (1-based lines) of an open document, set by the host or by a click in the gutter.
    bool SetBreakpoints(const std::string& key, const std::vector<int>& lines);
    std::vector<int> Breakpoints(const std::string& key) const;
    /// The line a paused script stands on (1-based; 0 clears it): marked and shown. False when no such document is open.
    bool SetExecutionLine(const std::string& key, int line);
    /// The completion list (open while typing a word, Ctrl+Space; Up / Down, Enter or Tab to take one, Esc to close).
    bool CompletionOpen() const;
    const std::vector<CompletionItem>& CompletionList() const;

    // ---- the host's scene, New Script, closing and reopening tabs, the language ----
    /// Open each document and show the first (the editor: the scripts of the object that was just selected).
    void ShowDocuments(const std::vector<DocumentSpec>& specs);
    /// Open the New Script box (name, language, template, attach).
    void OpenNewScript();
    /// The same box for compiled OkayScript: File > New OkayScript Program (RunKind::Program) or New OkayScript Module
    /// (RunKind::Module). GameScript is OpenNewScript().
    void OpenNewScript(RunKind kind);
    /// What its Create does for a program or a module: <folder>/Assets/Scripts/<stem>.okay from CompiledStarter (named after the
    /// file), not overwritten when it exists, opened in a tab. False with the reason in Notice().
    bool CreateCompiledFile(const std::string& typedName, RunKind kind, std::string* path = nullptr);
    bool NewScriptOpen() const;
    /// What New Script's Create does: <folder>/Assets/Scripts/<stem>.<ext> from the template (`templateIndex` into
    /// TemplatesFor(language); 0 = the starter with the class named after the file), not overwritten when it exists; then
    /// attached through the host (attachScript) or opened as a file. False with the reason in Notice() (no folder open...).
    bool CreateScript(const std::string& typedName, const std::string& language, std::size_t templateIndex, bool attach,
                      std::string* path = nullptr);
    /// Close a tab as the person does (the x, Ctrl+W, a middle click): a changed one asks first (Save, Don't Save, Cancel).
    void RequestClose(const std::string& key);
    /// The "Save changes?" box is open (closing a changed tab, or quitting with changed tabs).
    bool ClosePromptOpen() const;
    /// Answer the box: 0 Save, 1 Don't Save, 2 Cancel (what its buttons do).
    void AnswerClosePrompt(int answer);
    /// Reopen the tab closed last (Ctrl+Shift+T): a file again, a host's document through documentFor. False when there is none.
    bool ReopenClosed();
    /// Change a document's language (Edit > Script Language): its colours, checks and words follow; an empty or starter text
    /// becomes the new language's starter (one undo step); the host is told (languageChanged).
    bool SetLanguage(const std::string& key, const std::string& language);
    std::string ActiveLanguage() const;

    // ---- edits: Format Document, Rename, quick fixes, Join Lines, Expand Selection; the completion's details, signature help ----
    /// Format the shown document (one undo step). False when nothing changed.
    bool FormatDocument();
    /// The Rename box for `word` (empty: the word at the caret): a new name, this file or every script, a preview of each changed
    /// line, then Apply (open tabs change in one undo step each and are not saved; closed files are written after a Local History
    /// copy).
    void OpenRename(const std::string& word = "");
    bool RenameOpen() const;
    /// What Rename would change (`allScripts` false: the shown document only), and doing it. The count of places.
    RenamePlan PlanRenameOf(const std::string& from, const std::string& to, bool allScripts);
    int ApplyRename(const std::string& from, const std::string& to, bool allScripts);
    /// The quick fixes of the caret's line (Alt+Enter, or the light bulb in the gutter), and applying one (one undo step).
    std::vector<QuickFix> FixesAtCaret();
    void OpenQuickFixes();
    bool QuickFixesOpen() const;
    bool ApplyFix(std::size_t index);
    /// Join the caret's line (or the selected lines) with the next (Ctrl+Shift+J).
    bool JoinLinesAtCaret();
    /// Grow the selection: the word, then the whole lines, then the whole document (Alt+Shift+Up; Ctrl+W stays Close Tab).
    bool ExpandSelection();
    /// The signature help shown now ("" = none).
    std::string SignatureShown() const;

    // ---- the view, the disk and Insert ----
    /// Read the shown file again from the disk (its unsaved edits go; one undo step brings them back).
    bool ReloadFromDisk();
    /// Look at the open files on the disk now (also done every second): one changed outside is loaded again when its tab has no
    /// edits, else its tab shows "changed on disk" with Load External and Keep Mine.
    void CheckDiskNow();
    bool ConflictOpen() const;
    void ResolveConflict(bool loadExternal);
    /// The shown document's lines (1-based) that differ from its saved text (the bars beside the line numbers).
    std::vector<int> ChangedLines();
    /// The header line pinned at the top while the view is inside a block ("" = none), and where the caret is ("Update").
    std::string StickyHeader();
    std::string Breadcrumb();
    /// Every open document: its key, file, tab label, language, whether it has unsaved edits and its text's version (it changes
    /// with every edit).
    struct DocumentInfo { std::string key, path, label, language; bool dirty = false; unsigned version = 0; };
    std::vector<DocumentInfo> Documents() const;
    /// Save one document by its key (a file is written, a host's document goes to its save hook). False when it could not be.
    bool SaveDocument(const std::string& key);
    /// Put text at the shown document's caret (over the selection), or replace its whole text; one undo step each (the editor
    /// plugins' script_insert and script_set_text).
    bool InsertText(const std::string& text);
    bool SetActiveText(const std::string& text);
    /// Help > C# Quick Reference.
    void ShowQuickReference();
    bool QuickReferenceOpen() const;

    // ---- find and navigation ----
    /// The find bar over the code (Ctrl+F; with Replace: Ctrl+H): what to find, the replacement, the options.
    void OpenFindBar(const std::string& needle, bool replace = false, const FindOptions& options = FindOptions(),
                     const std::string& with = "");
    bool FindBarOpen() const;
    /// Select the next / previous match in the shown document (F3 / Shift+F3), wrapping round. False when there is none.
    bool FindNext(bool forward = true);
    /// The matches of the bar's text in the shown document, and which one is selected (-1: none).
    std::size_t FindCount();
    int FindCurrent();
    /// Replace the selected match and select the next one / replace every match in the shown document (one undo step).
    bool ReplaceNext();
    int ReplaceAllInDocument();
    /// Find in Files' "Replace in All Files": every project script and open document; open ones change in their tab (not
    /// saved), the others are written (a Local History copy first). The count replaced.
    std::size_t ReplaceInFiles(const std::string& needle, const std::string& with, const FindOptions& options = FindOptions());
    /// Go to a 1-based line (and column) of the shown document; the place before is kept for Back.
    bool GoToLine(int line, int col = 0);
    /// Go to where `word` is defined (empty: the word at the caret): this document first, then every project script. False
    /// when it is defined nowhere.
    bool GoToDefinition(const std::string& word = "");
    /// Every use of `word` (empty: the word at the caret) in the project's scripts and the open documents, shown in the
    /// References panel. The count.
    std::size_t FindReferences(const std::string& word = "");
    const std::vector<FileMatch>& References() const;
    bool OpenReference(std::size_t index);
    /// Back / Forward (Alt+Left / Alt+Right) through the places jumped from.
    bool GoBack();
    bool GoForward();
    /// The lists to pick from: 1 Go to Line (Ctrl+G), 2 Go to Symbol (Ctrl+Shift+O), 3 switch tabs (Ctrl+E), 4 bookmarks
    /// (Shift+F11), 5 Search Everywhere (Shift twice), 6 the commands (Ctrl+Shift+P), 7 Insert > Behaviour Template, 8 Insert >
    /// API Command. 0 closes.
    void OpenPicker(int which, const std::string& query = "");
    int PickerOpen() const;
    /// The picker's rows for its query as they are shown: "label" (detail left out).
    std::vector<std::string> PickerRows();
    /// Take the row `index` (Enter or a click does the same).
    bool PickRow(std::size_t index);
    /// Every command: the app's own and the host's.
    std::vector<AppCommand> Commands();
    /// Toggle a bookmark on the caret's line (F11; the gutter marks are the breakpoints' marks).
    void ToggleBookmark();

    /// What the command line names: a folder opens as the project, a file opens in a tab (its folder becomes the project when
    /// none is open). False when it is neither.
    bool OpenPath(const std::string& path);

    // ---- loading bars (each counts real items done: files, KB, lines) ----
    /// The work running now, one loading bar each: opening a large file, indexing the project's scripts for completion and
    /// Go to Definition, checking every project script. Empty when nothing runs.
    std::vector<WorkProgress> Work() const;
    /// Build the project's script index again now (also done when a folder opens and when the script list changes). It is read
    /// and parsed on a worker thread; Go to Definition, Find References, Rename and Search Everywhere use it once it is ready.
    bool IndexProject();
    bool IndexReady() const;
    /// The index build's own counts (files read and parsed of the total), also while its bar is not shown yet.
    WorkProgress IndexProgress() const;
    /// Run > Check All Scripts: the checks of every project script, one file per step, spread over frames. The results are in
    /// ProjectProblems() when it finishes (the Problems panel lists them).
    bool CheckAllScripts();
    const std::map<std::string, std::vector<Diagnostic>>& ProjectProblems() const;
    /// Cancel the work with this title ("" = all of it). A cancelled index or check keeps nothing half done; a large file
    /// whose reading is cancelled is not opened.
    void CancelWork(const std::string& title = "");
    /// Do `budgetMs` milliseconds of the running work (Frame does this every frame with Config::workBudgetMs). False when
    /// nothing is left. FinishWork runs everything to the end (hosts that need a result now, tests).
    bool PumpWork(double budgetMs);
    void FinishWork();

    /// Draw the Script Editor in (x, y, w, h) and act on what the person did. Between OkayUI::BeginFrame and EndFrame.
    void Frame(float x, float y, float w, float h);

    /// Save the shown file / every changed file. False when a write failed (the status line says which).
    bool Save();
    bool SaveAll();
    /// Close a tab by its key (a file's path; a changed document is closed without saving: the host asks first).
    void Close(const std::string& key);

    /// Find in Files over the project's scripts (open files with their unsaved text). Fills the results the panel shows.
    std::size_t FindInFiles(const std::string& needle, const FindOptions& options = FindOptions());
    const std::vector<FileMatch>& FindResults() const;
    /// Open a Find in Files result in its tab, at its line.
    bool OpenResult(std::size_t index);

    /// The Local History versions of the shown file, newest first; Restore puts one back into its tab (one undo step).
    std::vector<HistoryVersion> HistoryOfActive() const;
    bool RestoreVersion(const HistoryVersion& v);

    // ---- Run (ScriptIdeAppRun.cpp): the toolbar's Run and Stop, F5, the Output panel ----
    /// Run the shown document the way its Run as says (Auto: DetectRunKind). A program is saved first when it has unsaved
    /// edits (a document with no file is written to a temporary file) and started without waiting; its output comes in while it
    /// runs (PumpRun, done every frame). False with the reason in Notice() and the Output panel (no compiler found...).
    bool RunActive();
    /// Run > Build (Ctrl+F5 is not taken: the menu and the Run page): the shown program made into a program file by `okayscript
    /// build`, a module into an object file (`--emit obj`), the compiler's messages in the Output panel. False for a game script
    /// (nothing to build), or with the reason in Notice().
    bool BuildActive();
    /// End the running program (and what it started). Nothing when none runs.
    void StopRun();
    bool RunRunning() const;
    /// Read the running program's new output now (Frame does this every frame); true while it still runs. WaitRun pumps until
    /// it ends or `ms` milliseconds pass (tests, hosts that need the result now); true when it ended.
    bool PumpRun();
    bool WaitRun(int ms);
    /// The Output panel's lines: the run shown (the last one, or one picked on the Run page).
    const std::vector<RunOutputLine>& RunOutput() const;
    /// Open the place an Output line points at (a click on it does the same). False when it points at none.
    bool OpenOutputLine(std::size_t index);
    /// The recent runs, newest first (at most 12).
    const std::vector<RunRecord>& RecentRuns() const;
    /// Run as for a document (its key): what was chosen (Auto when nothing was), and what it means for its text now.
    RunKind RunKindChosen(const std::string& key) const;
    RunKind RunKindFor(const std::string& key) const;
    /// Choose Run as for a document; kept per file in the settings (Auto forgets it).
    void SetRunKind(const std::string& key, RunKind kind);
    /// The compiler Run would use now and the places it looked (FindOkayScriptCompiler with the settings and Config::exeFolder).
    CompilerLookup Compiler() const;
    /// The sidebar's Run page is one area that scrolls (UI round 21): how far it could be scrolled when it was last drawn, in
    /// pixels (0 when all of it showed, or it has not been drawn). For tests: its last rows can be reached in a short window.
    float RunPageScrollMax() const;
    /// What checks compiled OkayScript (programs and modules) now, in a plain line: "" while no such file is open or
    /// Config::languageServer is off; else the language server's state (starting, ready, why it stopped) or that no compiler was
    /// found. PumpLanguageServer reads its answers now (Frame does it every frame); tests wait with it.
    std::string CompiledChecksStatus() const;
    void PumpLanguageServer();

    // ---- the sidebar (ScriptIdeAppSide.cpp): Files, Outline, Problems, Search, Run, Examples ----
    enum SideTab { Side_Files = 0, Side_Outline, Side_Problems, Side_Search, Side_Run, Side_Examples, Side_Count };
    /// Show a page of the sidebar (and the sidebar, when it was hidden). Kept in the settings.
    void ShowSideTab(int tab);
    int SideTabShown() const;
    /// The Outline page's rows for the shown document: "<kind letter> <name>  :<line>", members indented by two spaces.
    std::vector<std::string> OutlineRows();
    /// Go to the Outline row `index` (a click does the same).
    bool OpenOutlineRow(std::size_t index);
    /// The Examples page's files (the shipped OkayScript examples; see Config::examplesFolder), and opening one in a tab.
    std::vector<std::string> ExampleFiles();
    bool OpenExample(std::size_t index);
    /// Files page: make a file or folder (`relative` to the project folder; a new file starts empty and opens in a tab), rename
    /// or move one inside the project, delete one (a folder with everything in it; open tabs of it are closed; the person is
    /// asked first in the window). False with the reason in Notice().
    bool CreateFileAt(const std::string& relative);
    bool CreateFolderAt(const std::string& relative);
    bool RenamePath(const std::string& path, const std::string& newRelative);
    bool DeletePath(const std::string& path);
    /// The row the Files page has selected (a file or a folder; "" none): what New File, Rename and Delete act on.
    std::string SelectedTreePath() const;
    void SelectTreePath(const std::string& path);

    /// Ctrl+Q or File > Quit (only with Config::quitItem).
    bool WantsQuit() const;
    /// The window's title: "<file> - <folder> - Script Editor" ("*" before a changed file).
    std::string WindowTitle() const;
    /// Write the settings now (also done when they change and at the end).
    void SaveSettings();

    // ---- what the hosts and the tests read ----
    const std::string& Folder() const;
    const std::vector<std::string>& ProjectScripts() const;
    std::vector<std::string> OpenFiles() const;
    std::string ActivePath() const;
    /// The shown document's key (its path for a file).
    std::string ActiveKey() const;
    /// The shown file's text in its tab (with unsaved edits) and whether it differs from the file.
    std::string ActiveText() const;
    bool ActiveDirty() const;
    /// The shown file's code widget (tests drive it; the host may set its caret).
    OkayUI::CodeEdit* ActiveEdit();
    /// The checks of the shown file as of the last check (made a short while after the last edit, and at once on open and save; a
    /// file of Config::largeFileBytes or more is checked on a worker thread when opened and edited, FinishWork waits for it).
    const std::vector<Diagnostic>& ActiveProblems() const;
    /// Re-check the shown file now.
    void CheckActiveNow();
    /// The line at the bottom ("" when none): what happened last.
    const std::string& Notice() const;
    AppSettings& Settings();
    /// Apply Settings() to every open tab now, after a host changed them (the editor's shared Density sets `density`).
    void ApplySettings();
    /// The host's UI scale (the editor's, which it sets every frame; UI round 11): the app's fixed sizes (the page rail, the sidebar,
    /// the run toolbar, the find bar, the bottom panel) and the code text are written for 100% and follow it. 1 (the default, and
    /// what the standalone Script Editor keeps) draws them as before. A bad scale counts as 1. (The find bar's rows follow the fields'
    /// height at every scale, and the "changed on disk" bar and the loading bars the buttons' height: FitFindBar, FitNoticeBar and
    /// FitWorkRow in ScriptIdeRows.hpp.)
    void SetUiScale(float scale);

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};

} // namespace scriptide
