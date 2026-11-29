#pragma once
// Upgrading a project to a newer PROJECT FORMAT, and the question that comes first. No ImGui and no SDL in here: the editor
// draws the windows (ProjectUpgradeUI.cpp) and the tests drive the same objects. See docs/editor/project_upgrade.md.
//
//   format steps     the table of project format changes: one row per format number, each with its migration function and
//                    a one-line plain summary the upgrade window shows (BuiltinFormatSteps in the .cpp)
//   ProjectGate      the decision before a project is opened, on the project FORMAT (never on the editor version): the same
//                    format opens with no question and no backup; an older one asks (Upgrade / Keep using vX / Not now); a
//                    newer one is refused. Nothing in the project folder is written until it is answered.
//   UpgradeJob       plan, incremental backup (only the files that change, with SHA-256), rewrite, and an automatic
//                    rollback when anything fails: stepped a little each frame so the window stays alive
//   backups          listing, restore and delete are in shared/ProjectBackups.hpp (the launcher uses them too)
//
// Nothing here prints or throws: failures come back as text for the UI to show. Main thread only: a scene step loads
// scenes through the engine's loader, which is not for worker threads.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "../shared/ProjectVersion.hpp"
#include "../shared/ProjectBackups.hpp"

namespace okayup {
namespace fs = std::filesystem;

// ---- which folder is "the project" ------------------------------------------------------------------------------------

/// True when `dir` looks like a project folder: it has Assets, project.okayproj or .okay in it.
bool IsProjectRoot(const fs::path& dir);
/// The project folder a scene belongs to, found the way EditorState::Load finds it (the folder that holds the nearest
/// Assets folder above the scene); a scene that is not under an Assets folder belongs to the folder it is in when that
/// is a project (the old flat layout). "" when the scene is not part of any project (a loose file).
std::string ProjectRootForScene(const std::string& scene);
/// A path that ProjectRootForScene maps back to `projectDir`, for asking about a project by its folder (the Project
/// Upgrade window knows the folder of the open project, and the scene that is open may be a loose file somewhere else,
/// which belongs to no project). "" when `projectDir` is not a project folder.
std::string SceneKeyForProject(const std::string& projectDir);
/// A folder as a map key: absolute, normalized, no trailing separator, lower case on Windows.
std::string RootKey(const std::string& root);

// ---- the stamp in project.okayproj, as the editor writes it ---------------------------------------------------------------

/// True for a key project.okayproj's writer (ProjectState.hpp's WriteProjectSettings and ProjectLists) owns; every other
/// line of the file is somebody else's (a newer editor's setting, a note) and is carried over when the file is saved.
bool IsKnownProjectKey(const std::string& key);
/// The text to save as `path` (a project.okayproj): `generated`, the stamp for `running` (none for a development build)
/// and the lines of the file now on disk that the writer does not own.
std::string ProjectFileText(const std::string& path, const std::string& generated, const std::string& running);
/// Stamp the project's project.okayproj with `running` after a scene was saved: only the one line changes. Does nothing
/// for a development build or a project with no project.okayproj yet. False (with `error`) when the file can't be written.
bool StampProject(const std::string& projectDir, const std::string& running, std::string* error = nullptr);

// ---- the format steps --------------------------------------------------------------------------------------------------

/// What one format step does to one file. `ok` false (with `error`) stops the upgrade before anything is written.
struct StepFileResult {
    bool ok = true;
    std::string error;
    std::string text;                 ///< the new text (the input when nothing changes)
    std::vector<std::string> log;     ///< what the step did to this file
    std::vector<std::string> losses;  ///< anything the new file no longer holds, in plain words (shown, never silent)
};
/// One row of the format steps table: project format `from` -> `from + 1`.
struct FormatStep {
    int from = 0;
    std::string name;                 ///< short id, e.g. "scene-format-4"
    std::string summary;              ///< one plain line the upgrade window and the backup show
    std::function<bool(const std::string& rel)> touches;   ///< files (project-relative, '/') this step may change
    std::function<StepFileResult(const std::string& rel, const std::string& text)> apply;   ///< the migration
};
/// The registered steps, in order of `from`.
std::vector<FormatStep> FormatSteps();
/// The project format this editor writes: 1 plus the number of steps (they run 1 -> 2 -> 3 ... without gaps). Equals
/// okayver::kProjectFormat in a real build (a test checks it); tests register steps to make a newer format.
int CurrentFormat();
/// Add a step (tests, and a future format). False when `from` is not the next free number.
bool RegisterFormatStep(const FormatStep& step);
/// Remove the last step (tests). False when `from` is not the last one.
bool UnregisterFormatStep(int from);
/// A step for a scene format change: every .okayscene and .okayprefab goes through the registered okayscene migrations and
/// the loader check (CheckSceneFile), which names anything the new file would no longer hold.
FormatStep SceneFilesStep(int from, const std::string& name, const std::string& summary);

// ---- the upgrade ----------------------------------------------------------------------------------------------------------

struct Options {
    std::string projectDir;
    int fromFormat = 0;               ///< 0: read from the project
    int toFormat = 0;                 ///< 0: CurrentFormat()
    std::string runningVersion;       ///< written as engine_version ("last saved with"); a development build ("dev") writes none
    std::string legacySettings;       ///< text a project with no project.okayproj of its own starts from (the old shared file)
    std::vector<std::string> skipDirs;   ///< absolute folders never looked into (build output)
    std::string backupsDir;           ///< where the backup goes (default: <project>/.okay/backups)
    std::uintmax_t spaceMargin = 1024u * 1024u;   ///< free space wanted beyond the copies themselves
    std::function<std::uintmax_t(const fs::path&, std::error_code&)> availableSpace;   ///< default: fs::space
    std::function<std::time_t()> now;  ///< default: the clock (tests fix the backup's name)
    /// A hook for tests: stages scan, analyze, space, backup-copy, backup-verify, backup-manifest, backup-report,
    /// backup-rename, apply, stamp, restore.
    FailHook fail;
};

struct Result {
    bool ok = false;
    bool cancelled = false;
    std::string error;                ///< the first thing that went wrong, in plain words
    std::string restoreNote;          ///< what was done about it: "The project is exactly as it was." and the like
    bool rolledBack = false;          ///< every file the upgrade had already written was put back (and checked)
    int fromFormat = 0, toFormat = 0;
    std::vector<std::string> steps;   ///< "format 1 to 2: <summary>", one per step
    std::string backupDir;            ///< the finished backup ("" if none was made)
    int scenes = 0, prefabs = 0;      ///< scene and prefab files a step looked at
    int checked = 0;                  ///< files a step looked at
    int rewritten = 0;                ///< files (not project.okayproj) that change
    std::uint64_t files = 0, bytes = 0;   ///< what the backup holds: the originals of the changed files
    std::vector<std::string> changed; ///< project-relative paths that change (project.okayproj last)
    std::vector<std::string> log;     ///< what each step did, one line per file and step
    std::vector<std::string> warnings;
    std::vector<std::string> losses;  ///< "<file>: ..." for each thing an upgraded file no longer holds (also in warnings)
    std::string reportPath;           ///< the upgrade report in the backup (<backup>/report.txt), "" when none was written
};

/// What upgrading one scene or prefab file does, worked out without writing anything: the scene format steps
/// (SceneMigration::MigrateThroughEngine), then the old and the new text are both loaded with the engine's loader and
/// compared, so anything the new file would no longer hold is named in `losses` instead of going quietly.
struct FileCheck {
    bool ok = false;                  ///< false: the file can't be upgraded (`error` says why); nothing may be written
    std::string error;
    bool loadFailed = false;          ///< (with !ok) the steps worked but the result does not load
    bool changed = false;             ///< the file has to be rewritten
    std::string text;                 ///< the text to write (the input when nothing changes)
    int fromVersion = 0, toVersion = 0;
    int objectsBefore = 0, objectsAfter = 0;   ///< objects the loader makes from the old and from the new text
    int unknownBefore = 0;            ///< records this version does not know, in the old text
    int unknownKept = 0;              ///< of those, how many the new text still holds
    std::vector<std::string> log;     ///< what the steps did
    std::vector<std::string> losses;  ///< plain sentences, one per kind of loss; empty when nothing is lost
};
FileCheck CheckSceneFile(const std::string& text);

/// The upgrade report as text (what UpgradeJob writes into the backup): formats, counts, the files that change, what each
/// step did, and every warning and loss. `when` is the date line ("" leaves it out, for tests).
std::string UpgradeReportText(const Options& opt, const Result& res, const std::string& when);

enum class Phase { Scanning, Checking, Space, Backup, Verify, Applying, Done, Failed };
const char* PhaseName(Phase p);

struct Progress {
    Phase phase = Phase::Scanning;
    std::uint64_t done = 0, total = 0;   ///< of the current phase (files; the scan has no total)
    double fraction = 0.0;               ///< of the whole job, 0..1
    std::string file;                    ///< the file being worked on
};

class UpgradeJob {
public:
    explicit UpgradeJob(Options opt);
    ~UpgradeJob();
    UpgradeJob(const UpgradeJob&) = delete;
    UpgradeJob& operator=(const UpgradeJob&) = delete;

    /// Work for about `budget`, then return. False once the job is finished (Done or Failed).
    bool Step(std::chrono::milliseconds budget);
    /// Run to the end (tests, tools).
    void Run();
    /// Stop at the next step. Only before the first file is rewritten: after that the upgrade finishes (it is short).
    void Cancel();
    bool Finished() const;
    Progress progress() const;
    const Result& result() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

/// What the upgrade would do, worked out by reading only (the same look and check as UpgradeJob, nothing written): the
/// steps, the files that change, the backup's size, anything that would be lost, or why it can't be done (`ok` false).
Result PlanUpgrade(const Options& opt);

// ---- tidying the folders (the project layout, docs/engine/project_layout.md) ----------------------------------------------
// An older project keeps its scenes and assets next to project.okayproj, and its settings in .okay/. Tidying moves them into
// the layout (Assets/<folder>, ProjectSettings/, Library/, Logs/), after a backup, and updates every reference to them.

/// One file the tidy moves; both paths are project-relative with '/' separators.
struct TidyMove { std::string from, to; };

struct TidyPlan {
    std::string projectDir;
    std::vector<TidyMove> moves;        ///< in order; a sidecar (.okaymeta, .autosave) is its own move, after its file
    std::vector<std::string> kept;        ///< "<file>: why it stays where it is" (read-only, the new place is taken, ...)
    int referrers = 0;                    ///< files whose references to moved files will be updated
    bool Empty() const { return moves.empty(); }
};
/// What tidying the project in `projectDir` would do. Reads only; writes nothing.
TidyPlan PlanTidy(const std::string& projectDir);

struct TidyOptions {
    std::string backupParent;             ///< where the backup folder goes (default: the folder the project is in)
    FailHook fail;                        ///< tests: stages tidy-backup, tidy-copy, tidy-verify, tidy-refs, tidy-remove
};

struct TidyResult {
    bool ok = false;
    std::string error;                    ///< the first thing that went wrong, in plain words
    std::string note;                     ///< what was done about it ("Nothing was changed.")
    std::string backupDir;                ///< the backup of every file moved or rewritten ("" if none was made)
    int moved = 0;                        ///< files moved
    int refsUpdated = 0;                  ///< references rewritten
    std::vector<TidyMove> done;         ///< the moves made
    std::vector<std::string> rewritten;   ///< files whose references were updated (their paths after the tidy)
    std::vector<std::string> kept;        ///< the plan's kept list, and old files that could not be removed after the copy
    std::vector<std::string> log;
};
/// Tidy the project as `plan` says: (1) work out every reference to rewrite, and refuse if a file that must change is
/// read-only; (2) copy every file that will be moved or rewritten into "<Name> (backup before tidy)" next to the project,
/// check each copy and write a manifest (RestoreBackup can put it back); (3) copy each file to its new place and check the
/// copy; (4) write the updated references; (5) only then remove the old files. A failure before (5) takes back everything
/// it made, so the project is as it was. A file is never removed unless its copy was checked. Running it on a tidied project
/// does nothing (the plan is empty).
TidyResult ApplyTidy(const TidyPlan& plan, const TidyOptions& opt = {});
/// Where `path` (absolute or project-relative) is after the tidy `r` of the project in `projectDir`; `path` when it did not move.
std::string MovedPath(const TidyResult& r, const std::string& projectDir, const std::string& path);

// ---- the question ---------------------------------------------------------------------------------------------------------

/// Older: the project is in an older format (Upgrade / Keep using vX / Not now). Newer: in a newer format than this editor
/// reads (refused: Open with vX / Update OkaySpace / Cancel). NotInstalled: the version Keep or Open with wants is not installed.
enum class PromptKind { None, Older, Newer, NotInstalled, Working, Done, Failed, Tidy, TidyDone };
/// Older: Upgrade, Keep ("Keep using vX"), Cancel ("Not now"). Newer: OpenWith, UpdateEditor, Cancel.
/// Tidy: Upgrade = "Move the files", Keep = "Not now" (nothing moves), Cancel = do not open. TidyDone: Continue.
enum class Choice { Upgrade, Keep, Cancel, OpenWith, UpdateEditor, Back, Continue, Close };

struct Prompt {
    PromptKind kind = PromptKind::None;
    std::string root, scene, projectName;
    std::string projectVersion;       ///< the version that last saved it, normalized; "" when none is recorded
    std::string runningVersion;
    int projectFormat = 1, runningFormat = 1;   ///< 0 = the project's format line is unreadable
    std::string keepTarget;           ///< Older: the installed editor "Keep using" would start (reads the project's format), "" if none
    std::string keepLabel;            ///< Older: how the buttons name that version ("v2.903.0", or the line "v2.903.x" when not installed)
    std::string openWithTarget;       ///< Newer: an installed editor at least as new as the one that saved it, "" if none
    Result plan;                      ///< Older: what the upgrade would do (PlanUpgrade), shown before the person accepts
    Progress progress;                ///< Working
    Result result;                    ///< Done / Failed
    std::string message;              ///< NotInstalled: the sentence to show
    PromptKind backTo = PromptKind::None;   ///< NotInstalled: where Back goes
    TidyPlan tidy;                    ///< Tidy: what would move
    TidyResult tidyResult;            ///< TidyDone
};

/// What the gate needs from the outside; tests fill in their own.
struct GateEnv {
    std::string running;                                          ///< this editor's version ("dev" for a development build)
    std::function<fs::path()> launcherDir;                        ///< where Versions/ is looked for ("" = no launcher around)
    std::vector<std::string> forwardArgs;                         ///< arguments passed on to a kept editor ("--launcher", "<pid>")
    std::function<std::string()> legacySettings;                  ///< the old shared project.okayproj, for a project without one
    std::function<std::vector<std::string>(const std::string& projectDir)> outputDirs;   ///< Build Settings output folders
    FailHook fail;                                                ///< tests only
    std::function<std::uintmax_t(const fs::path&, std::error_code&)> availableSpace;   ///< tests only
    int format = 0;                                               ///< this editor's project format (0 = CurrentFormat())
    /// Ask to tidy a project whose files are not in the layout before it opens (the editor sets it; off in tools and in the
    /// version tests, which open projects in the older layout on purpose).
    bool askTidy = false;
    /// After a tidy, once per moved file (absolute paths): the editor updates its recent-scenes list.
    std::function<void(const std::string& from, const std::string& to)> moved;
};

/// An editor of another version to start in place of this one ("Keep using vX", "Open with vX").
struct Launch {
    std::string exe;
    std::vector<std::string> args;
    std::string workDir;
};

class ProjectGate {
public:
    explicit ProjectGate(GateEnv env = {});

    /// The editor wants to open `scene`. `proceed` runs when the project may be opened: at once when there is nothing to
    /// ask, otherwise after the person's answer. `cancel` runs when it may not (or when a question is already open: one
    /// at a time). A scene that is not part of a project, and a project that was already opened this session, never ask.
    void Open(const std::string& scene, std::function<void()> proceed, std::function<void()> cancel = {});
    /// File > Project Upgrade...: the person asks for the upgrade of the project `scene` belongs to (an open one): the
    /// backup and upgrade start at once (the window already showed the plan), and `done` runs after the result window is
    /// dismissed with Continue. Does nothing while a window is open, or when the project is not in an older format.
    void Upgrade(const std::string& scene, std::function<void()> done = {});
    /// True while a question, the upgrade or its result is on screen.
    bool Busy() const { return prompt_.kind != PromptKind::None; }
    const Prompt& prompt() const { return prompt_; }
    /// A button of the current window.
    void Answer(Choice c);
    /// Once per frame: runs the upgrade for about `budget`.
    void Tick(std::chrono::milliseconds budget = std::chrono::milliseconds(8));

    /// A project that is open (made in this session, upgraded, or answered): it is not asked about again.
    void MarkCleared(const std::string& root);
    bool IsCleared(const std::string& root) const;
    /// `--keep-version`: the person chose this editor's version for the project that `scene` belongs to. `forVersion` is
    /// the version the flag was given for ("" = the version of whoever reads it); a flag for another version is ignored.
    /// Only the status bar's "(kept)" uses it: the format rules decide whether the project opens.
    void NoteKeepRequest(const std::string& scene, const std::string& forVersion = {});
    bool IsKept(const std::string& root) const;
    /// The safety net under EditorState::Load: may this scene be opened now? Projects of this editor's format, and ones
    /// already answered, yes (and are remembered); everything else no, with the reason.
    bool MayLoad(const std::string& scene, std::string* why);

    /// What the answers asked the editor to do next (each is handed out once).
    bool TakeQuitRequest() { const bool r = quit_; quit_ = false; return r; }
    bool TakeUpdateRequest() { const bool r = update_; update_ = false; return r; }
    std::optional<Launch> TakeLaunch() { auto r = std::move(launch_); launch_.reset(); return r; }

    /// Where `scene` is now: a tidy may have moved it (an old project's scene next to project.okayproj goes to Assets/Scenes).
    /// `scene` when it did not move. The editor opens this path in `proceed`.
    std::string ScenePathNow(const std::string& scene) const;

    /// Changes whenever the cleared or kept projects change (so a label made from them can be cached).
    unsigned revision() const { return revision_; }

    const GateEnv& env() const { return env_; }
    void SetEnv(GateEnv env) { env_ = std::move(env); }

private:
    int RunningFormat() const;
    void Ask(PromptKind k, const std::string& root, const std::string& scene, const okayver::Stamp& st);
    Options JobOptions() const;
    void StartJob();
    void Finish(bool proceed);
    void LaunchOther(const std::string& version, bool choose);
    /// The project may be opened: ask about tidying it first when it needs it (once a session), else go on.
    void ProceedOrTidy(const std::string& root, const std::string& scene);
    void RunTidy();

    GateEnv env_;
    Prompt prompt_;
    std::function<void()> proceed_, cancel_;
    std::unique_ptr<UpgradeJob> job_;
    std::set<std::string> cleared_, kept_, tidyAsked_;
    std::vector<std::pair<std::string, std::string>> movedScenes_;   ///< RootKey-style keys: old scene path -> new
    bool quit_ = false, update_ = false;
    unsigned revision_ = 0;
    std::optional<Launch> launch_;
};

}  // namespace okayup
