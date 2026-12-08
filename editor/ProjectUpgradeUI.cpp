// The editor's windows for "upgrade project": the version question, the progress and the result, File > Project Upgrade...
// (re-run and restore from a backup). The decisions are okayup::ProjectGate's and the work okayup::UpgradeJob's
// (ProjectUpgrade.hpp, no ImGui); this file only draws them and wires them into the editor. See docs/editor/project_upgrade.md.
#include "ProjectUpgradeUI.hpp"
#include "ModalGuard.hpp"   // OpenModalWhenFree: one question at a time
#include "EditorCommon.hpp"
#include "EditorWidgets.hpp"
#include "ConsolePanel.hpp"
#include "ProjectUpgrade.hpp"
#include "ProjectState.hpp"
#include "AppRestart.hpp"
#include "okayscript/Migrate.hpp"   // the OkayScript upgrade (okayscript migrate): File > Project Upgrade... > Upgrade scripts
#include "okay/Core/Jobs.hpp"         // the scan runs on a job-system worker (no <future>: MinGW win32 threads)

#include <cstdlib>
#include <memory>
#include <optional>

namespace oked {

// defined in main.cpp
void ShowErrorPopup(const std::string& title, const std::string& text);
void RunAfterSavePrompt(okay::editor::EditorState& ed, const std::string& doing, std::function<void()> action, std::function<void()> onCancel = {});
namespace extide { void RevealInFiles(const std::string& path); }

ProjectUpgradeHooks g_upgradeHooks;

namespace {
namespace fs = std::filesystem;

okayup::ProjectGate g_gate;
bool g_keepFlag = false;                          // --keep-version was on this process's command line
std::optional<okay::restart::Request> g_exitLaunch;   // an editor to start once this process is gone
bool g_openWindow = false;                        // File > Project Upgrade... asked for
std::string g_restoreSummary;                     // the "Restored" window's text ("" = not showing)
okayup::BackupInfo g_restoreAsk;                  // the backup the confirm window is about
bool g_restoreAskOpen = false;
okayup::BackupInfo g_deleteAsk;                   // the backup the "Delete backup?" window is about
bool g_deleteAskOpen = false;
bool g_exitNow = false;                           // the editor leaves now (Keep started another one, or a restore asked for a restart)
struct OutsideSave {                              // Save Scene As picked a place outside the project's Assets folder
    bool open = false;
    std::string path, inside;                     // where it was going, and the place inside the project offered instead
    bool outsideProject = false;                  // outside the project folder (else: in it, but not in Assets)
    std::function<void(const std::string&)> save;
};
OutsideSave g_outside;

// ---- OkayScript in the older syntax (okayscript/src/Migrate.cpp, the code of `okayscript migrate`) ----------------------
// When a project opens, its .okay files and scene scripts are looked at on a worker thread (nothing is written). When some
// are in the older syntax the Console says so and the editor offers the upgrade once; File > Project Upgrade... lists them
// and "Upgrade scripts" writes them after a backup in <project>/.okayscript-backup/<time>/. OKAY_NO_SCRIPT_UPGRADE_OFFER=1:
// the Console line only, no window.
struct ScriptUpgrade {
    std::string dir;                                        // the project the scan is for
    okay::JobHandle pending;                                // the scan on a job-system worker (okay/Core/Jobs.hpp)
    std::shared_ptr<okayscript::migrate::ProjectResult> pendingResult;   // what that job fills
    bool have = false;                                      // scan holds a finished look
    okayscript::migrate::ProjectResult scan;
    bool announced = false;                                 // the Console line and the offer were given for this project
    bool offer = false;                                     // the "OkayScript upgrade" question is due
    std::string result;                                     // what the last upgrade did ("" = none)
    std::string backupDir;
};
ScriptUpgrade g_scripts;

void StartScriptScan(const std::string& dir) {
    g_scripts.dir = dir;
    g_scripts.have = false;
    auto out = std::make_shared<okayscript::migrate::ProjectResult>();
    g_scripts.pendingResult = out;
    g_scripts.pending = okay::JobSystem::Global().Submit([dir, out] { *out = okayscript::migrate::ScanProject(dir); });
}

// Picks up a finished scan; on the first one for a project, the Console line and the offer.
void PollScriptScan() {
    if (!g_scripts.pending.Valid() || !g_scripts.pending.IsDone() || !g_scripts.pendingResult) return;
    auto out = std::move(g_scripts.pendingResult);
    const bool ran = g_scripts.pending.Completed();
    g_scripts.pending = okay::JobHandle();
    if (!ran) return;   // cancelled or failed: no scan this time
    g_scripts.scan = std::move(*out);
    g_scripts.have = true;
    const auto& sc = g_scripts.scan;
    if (g_scripts.announced || !sc.error.empty()) return;
    g_scripts.announced = true;
    if (sc.changes) {
        ConsoleLog("OkayScript: " + std::to_string(sc.changes) + (sc.changes == 1 ? " file" : " files") +
                       " in this project use the older syntax. File > Project Upgrade... > Upgrade scripts upgrades them (a backup is made first).",
                   1);
        const char* no = std::getenv("OKAY_NO_SCRIPT_UPGRADE_OFFER");
        g_scripts.offer = !(no && no[0] && no[0] != '0');
    }
    if (sc.refused)
        ConsoleLog("OkayScript: " + std::to_string(sc.refused) + (sc.refused == 1 ? " file" : " files") +
                       " could not be checked for the older syntax (File > Project Upgrade... says why).", 1);
}

const ImVec4 kRed(0.96f, 0.55f, 0.50f, 1.0f), kAmber(0.95f, 0.80f, 0.35f, 1.0f), kGreen(0.45f, 0.82f, 0.56f, 1.0f);

std::string Plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// A long path keeps its end (the part that differs).
std::string FitEnd(const std::string& s, float maxW) {
    if (ImGui::CalcTextSize(s.c_str()).x <= maxW) return s;
    const std::string dots = "\xE2\x80\xA6";
    std::size_t cut = 0;
    while (cut < s.size()) {
        for (int n = 0; n < 3 && cut < s.size(); ++n) {
            ++cut;
            while (cut < s.size() && ((unsigned char)s[cut] & 0xC0) == 0x80) ++cut;
        }
        if (ImGui::CalcTextSize((dots + s.substr(cut)).c_str()).x <= maxW) break;
    }
    return dots + s.substr(cut);
}

bool Accent(const char* label, float w = 0.0f) {
    ImGui::PushStyleColor(ImGuiCol_Button,        AccentCol(0.85f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, AccentCol(1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  AccentCol(0.75f));
    ImGui::PushStyleColor(ImGuiCol_Text,          ImVec4(1, 1, 1, 1));
    const bool b = ImGui::Button(label, ImVec2(w, 0));
    ImGui::PopStyleColor(4);
    return b;
}

// A button sized to its text, put on the same line when it fits and on the next one when it doesn't.
bool Btn(const char* label, bool& first, bool primary = false, bool disabled = false) {
    const float w = ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f + 14.0f;
    if (!first) {
        const float sp = ImGui::GetStyle().ItemSpacing.x;
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
        if (ImGui::GetItemRectMax().x + sp + w <= right) ImGui::SameLine(0, sp);
    }
    first = false;
    ImGui::BeginDisabled(disabled);
    const bool pressed = primary ? Accent(label, w) : ImGui::Button(label, ImVec2(w, 0));
    ImGui::EndDisabled();
    return pressed;
}

void OpenFolder(const std::string& dir) { if (!dir.empty()) extide::RevealInFiles(dir); }

std::vector<std::string> OutputDirs(const std::string& projectDir) {
    std::vector<std::string> out;
    auto add = [&](const std::string& d) {
        if (d.empty()) return;
        fs::path p(d);
        out.push_back(p.is_absolute() ? p.string() : (fs::path(projectDir) / p).string());
        if (!p.is_absolute()) out.push_back(okayproj::Absolute(p).string());   // older editors built into the working folder
    };
    std::string text;
    if (okayproj::ReadText(BuildProfilesFile(projectDir), text)) for (const BuildProfile& p : ParseBuildProfiles(text)) add(p.outputDir);
    BuildProfile live; std::string sel;
    if (okayproj::ReadText(BuildLiveFile(projectDir), text) && ParseBuildLive(text, live, sel)) add(live.outputDir);
    return out;
}

okayup::GateEnv MakeEnv(const std::vector<std::string>& args) {
    okayup::GateEnv env;
    env.running = RunningVersion();
    env.launcherDir = [] {
        const fs::path self = okay::restart::CurrentExecutable();
        return self.empty() ? fs::path() : okayver::LauncherDirOf(self.parent_path());
    };
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--launcher" && i + 1 < args.size()) { env.forwardArgs.push_back(args[i]); env.forwardArgs.push_back(args[i + 1]); ++i; }
        else if (args[i].rfind("--launcher=", 0) == 0 || args[i] == "--dev") env.forwardArgs.push_back(args[i]);
    }
    env.legacySettings = [] { std::string t; okayproj::ReadText(okayproj::SettingsFileName(), t); return t; };
    env.outputDirs = OutputDirs;
    env.askTidy = true;   // an older project's loose files: ask to move them into the standard folders (docs/engine/project_layout.md)
    env.moved = [](const std::string& from, const std::string& to) { if (g_upgradeHooks.pathMoved) g_upgradeHooks.pathMoved(from, to); };
    return env;
}

// The editor to start after this one has closed. `args` are the arguments after the program.
void QueueLaunch(const std::string& exe, const std::vector<std::string>& args, const std::string& workDir) {
    okay::restart::Request req;
    req.executable = fs::path(exe);
    req.arguments = args;
    req.workingDirectory = fs::path(workDir);
    req.waitForPid = okay::restart::CurrentPid();
    std::error_code ec;
    req.logFile = fs::temp_directory_path(ec) / "okayspace_editor_launch.log";
    g_exitLaunch = std::move(req);
}

// The launcher's exe when this editor sits in a launcher's folder (Tools/, or a kept copy under Versions/<v>/Tools); "" when there is none.
fs::path LauncherExe() {
    const fs::path self = okay::restart::CurrentExecutable();
    if (self.empty()) return {};
#if defined(_WIN32)
    const fs::path p = okayver::LauncherDirOf(self.parent_path()) / "OkaySpace.exe";
#else
    const fs::path p = okayver::LauncherDirOf(self.parent_path()) / "OkaySpace";
#endif
    std::error_code ec;
    return fs::is_regular_file(p, ec) ? p : fs::path();
}
// Show the launcher's Versions page with `version` highlighted (a launcher that is already running comes forward instead of a second one).
void OpenLauncherVersions(const std::string& version) {
    const fs::path exe = LauncherExe();
    if (exe.empty()) return;
    okay::restart::Request req;
    req.executable = exe;
    req.arguments = {"--versions"};
    if (!okayver::NormalizeVersion(version).empty()) req.arguments.push_back(okayver::NormalizeVersion(version));
    req.workingDirectory = exe.parent_path();
    std::error_code ec;
    req.logFile = fs::temp_directory_path(ec) / "okayspace_editor_launch.log";
    std::string err;
    if (!okay::restart::StartHelper(req, err)) std::fprintf(stderr, "Couldn't open the launcher: %s\n", err.c_str());
}

std::string FirstSceneOf(const std::string& projectDir) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(fs::path(projectDir) / "Assets", ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && it->path().extension() == ".okayscene") return it->path().string();
    return {};
}

// ---- the question, the progress, the result ------------------------------------------------------------------------------

void Heading(const char* text, const ImVec4& col) {
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, oked::UiPx(2.0f)));
}

void DrawGatePrompt() {
    using okayup::PromptKind;
    using okayup::Choice;
    const okayup::Prompt& pr = g_gate.prompt();
    const bool wanted = pr.kind != PromptKind::None;
    if (wanted) okayed::modalguard::OpenModalWhenFree("Project version");   // one question at a time (editor/ModalGuard.hpp)
    if (!wanted && !ImGui::IsPopupOpen("Project version")) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(oked::UiDialogWidth(620.0f), 0), ImGuiCond_Always);
    if (!ImGui::BeginPopupModal("Project version", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar)) return;
    const std::string pv = pr.projectVersion, rv = pr.runningVersion;
    const std::string pvLabel = pv.empty() ? std::string() : "v" + pv;
    const bool esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    bool first = true;
    const float textW = ImGui::GetContentRegionAvail().x;

    switch (wanted ? pr.kind : PromptKind::None) {
        case PromptKind::Older: {
            const std::string pf = std::to_string(pr.projectFormat), rf = std::to_string(pr.runningFormat);
            const std::string keepLabel = !pr.keepTarget.empty() ? "v" + pr.keepTarget : (pvLabel.empty() ? std::string("an older editor") : pvLabel);
            ImGui::TextDisabled("UPGRADE PROJECT FORMAT");
            Heading((pr.projectName + " uses project format " + pf + ". This editor uses format " + rf + ".").c_str(), ImVec4(1, 1, 1, 1));
            ImGui::TextDisabled("%s", FitEnd(pr.root, textW).c_str());
            if (!pvLabel.empty()) ImGui::TextDisabled("Last saved with %s.", pvLabel.c_str());
            ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
            ImGui::TextUnformatted("What the upgrade changes:");
            for (const std::string& c : pr.changes) ImGui::TextWrapped("  - %s", c.c_str());
            ImGui::Dummy(ImVec2(0, oked::UiPx(2.0f)));
            ImGui::TextWrapped("A backup copy of the project is made first, next to it. If anything fails, every file is put back. "
                               "Editors that use format %s will not open the project after the upgrade.", pf.c_str());
            ImGui::TextWrapped("Nothing is changed until you press Upgrade.");
            if (!pr.keepTarget.empty()) ImGui::TextColored(kGreen, "v%s is installed and opens it as it is.", pr.keepTarget.c_str());
            else ImGui::TextColored(kAmber, "No installed editor reads format %s.", pf.c_str());
            ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
            if (Btn(("Upgrade to format " + rf).c_str(), first, true)) g_gate.Answer(Choice::Upgrade);
            if (Btn(("Keep using " + keepLabel).c_str(), first)) g_gate.Answer(Choice::Keep);
            if (Btn("Not now", first) || esc) g_gate.Answer(Choice::Cancel);
            break;
        }
        case PromptKind::Newer: {
            ImGui::TextDisabled("PROJECT FORMAT");
            if (!pr.formatProblem.empty()) Heading(("This editor can't tell which project format " + pr.projectName + " uses.").c_str(), kAmber);
            else Heading(("This project uses project format " + std::to_string(pr.projectFormat) + (pvLabel.empty() ? std::string() : ", made by " + pvLabel) +
                          ". This editor (v" + rv + ") reads format " + std::to_string(pr.runningFormat) + " and older.").c_str(), kAmber);
            ImGui::TextDisabled("%s", FitEnd(pr.root, textW).c_str());
            ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
            if (!pr.formatProblem.empty()) ImGui::TextWrapped("%s Fix or remove that line in ProjectSettings/project.okayproj, then open the project again.", pr.formatProblem.c_str());
            else ImGui::TextWrapped("It can't open it safely: it could lose what it does not understand when it saves. Update OkaySpace to open it.");
            ImGui::TextWrapped("Nothing was changed.");
            ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
            if (pr.formatProblem.empty() && Btn("Update OkaySpace", first, true)) g_gate.Answer(Choice::UpdateEditor);
            if (Btn("Cancel", first, !pr.formatProblem.empty()) || esc) g_gate.Answer(Choice::Cancel);
            break;
        }
        case PromptKind::NotInstalled: {
            ImGui::TextDisabled("KEEP USING AN OLDER EDITOR");
            Heading(pr.message.c_str(), kAmber);
            ImGui::TextWrapped("Nothing was changed. The launcher keeps earlier versions side by side, so a project can be opened with the editor it was made with.");
            ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
            if (Btn("Back", first, true)) g_gate.Answer(Choice::Back);
            if (!LauncherExe().empty() && Btn("Open launcher", first)) OpenLauncherVersions(pr.projectVersion);   // the launcher's Versions page, that version highlighted
            if (Btn("Cancel", first) || esc) g_gate.Answer(Choice::Cancel);
            break;
        }
        case PromptKind::Working: {
            const okayup::Progress& p = pr.progress;
            ImGui::TextDisabled("UPGRADING");
            Heading(("Upgrading " + pr.projectName + " to project format " + std::to_string(pr.runningFormat)).c_str(), ImVec4(1, 1, 1, 1));
            std::string line = okayup::PhaseName(p.phase);
            if (p.total > 0) line += "   " + std::to_string(p.done) + " / " + std::to_string(p.total) + " files";
            ImGui::TextUnformatted(line.c_str());
            ImGui::ProgressBar((float)p.fraction, ImVec2(-1, 0));
            ImGui::TextDisabled("%s", p.file.empty() ? " " : FitEnd(p.file, textW).c_str());
            ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
            ImGui::TextWrapped("Nothing in the project is changed until the backup is complete and checked. If anything fails, everything is put back.");
            ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
            if (Btn("Cancel", first, false, p.phase == okayup::Phase::Applying)) g_gate.Answer(Choice::Cancel);
            break;
        }
        case PromptKind::Done: {
            const okayup::Result& r = pr.result;
            ImGui::TextDisabled("UPGRADED");
            Heading(("Upgraded " + Plural(r.scenes, "scene", "scenes") + ", " + Plural(r.prefabs, "prefab", "prefabs") + "; " +
                          (r.rewritten == 0 ? std::string("nothing needed rewriting") : Plural(r.rewritten, "file", "files") + " rewritten") + ".").c_str(), kGreen);
            ImGui::TextWrapped("Backup at %s", r.backupDir.c_str());
            ImGui::TextDisabled("%s in the backup: a complete copy of the project.", Plural((int)r.files, "file", "files").c_str());
            ImGui::TextDisabled("The project now uses project format %d.", pr.runningFormat);
            {
                if (r.losses.empty()) ImGui::TextColored(kGreen, "Nothing was lost: every object and record is in the upgraded files.");
                else ImGui::TextColored(kAmber, "%s", (Plural((int)r.losses.size(), "thing", "things") + " could not be kept. They are listed below and in the report.").c_str());
            }
            for (const std::string& w : r.warnings) { ImGui::TextColored(kAmber, "%s", FitEnd(w, textW).c_str()); }
            if (!r.changed.empty() || !r.log.empty()) {
                // What changed, file by file: the same lines as the report the backup holds.
                if (ImGui::CollapsingHeader(("What changed (" + Plural((int)r.changed.size(), "file", "files") + ")").c_str())) {
                    ImGui::BeginChild("##upchanges", ImVec2(0, oked::UiPx(160.0f)), true);
                    for (const std::string& c : r.changed) ImGui::TextUnformatted(("Rewritten: " + c).c_str());
                    for (const std::string& l : r.log) ImGui::TextWrapped("%s", l.c_str());
                    ImGui::EndChild();
                }
            }
            if (!r.reportPath.empty()) ImGui::TextDisabled("%s", ("Report: " + FitEnd(r.reportPath, textW - 60.0f)).c_str());
            ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
            if (Btn("Open project", first, true)) g_gate.Answer(Choice::Continue);
            if (Btn("Open backup folder", first)) OpenFolder(r.backupDir);
            break;
        }
        case PromptKind::Failed: {
            const okayup::Result& r = pr.result;
            ImGui::TextDisabled("UPGRADE STOPPED");
            Heading("The upgrade could not be finished.", kRed);
            ImGui::PushStyleColor(ImGuiCol_Text, kRed);
            ImGui::TextWrapped("%s", r.error.c_str());
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
            if (!r.restoreNote.empty()) ImGui::TextWrapped("%s", r.restoreNote.c_str());
            if (!r.backupDir.empty()) ImGui::TextWrapped("The backup is at %s", r.backupDir.c_str());
            ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
            if (Btn("Close", first, true) || esc) g_gate.Answer(Choice::Close);
            if (!r.backupDir.empty() && Btn("Open backup folder", first)) OpenFolder(r.backupDir);
            break;
        }
        case PromptKind::Tidy: {
            const okayup::TidyPlan& lp = pr.tidy;
            ImGui::TextDisabled("PROJECT FOLDERS");
            Heading(("Some of " + pr.projectName + "'s files are not in the project's standard folders.").c_str(), ImVec4(1, 1, 1, 1));
            ImGui::TextDisabled("%s", FitEnd(pr.root, textW).c_str());
            ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
            ImGui::TextWrapped("Scenes and assets go in Assets, settings in ProjectSettings, caches in Library and logs in Logs. "
                               "Moving puts %s there and updates %s that name them. A backup copy of every file that moves or changes is made first, next to the project.",
                               Plural((int)lp.moves.size(), "file", "files").c_str(), Plural(lp.referrers, "file", "files").c_str());
            if (ImGui::CollapsingHeader(("What moves (" + Plural((int)lp.moves.size(), "file", "files") + ")").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::BeginChild("##tidymoves", ImVec2(0, oked::UiPx(150.0f)), true);
                for (const okayup::TidyMove& m : lp.moves) ImGui::TextUnformatted((m.from + "  ->  " + m.to).c_str());
                ImGui::EndChild();
            }
            if (!lp.kept.empty() && ImGui::CollapsingHeader(("What stays (" + Plural((int)lp.kept.size(), "file", "files") + ")").c_str())) {
                ImGui::BeginChild("##tidykept", ImVec2(0, oked::UiPx(90.0f)), true);
                for (const std::string& k : lp.kept) ImGui::TextWrapped("%s", k.c_str());
                ImGui::EndChild();
            }
            ImGui::TextDisabled("Not now: nothing moves, and the project opens as it is.");
            ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
            if (Btn("Move the files", first, true)) g_gate.Answer(Choice::Upgrade);
            if (Btn("Not now", first) || esc) g_gate.Answer(Choice::Keep);
            if (Btn("Cancel", first)) g_gate.Answer(Choice::Cancel);
            break;
        }
        case PromptKind::TidyDone: {
            const okayup::TidyResult& r = pr.tidyResult;
            ImGui::TextDisabled(r.ok ? "PROJECT FOLDERS TIDIED" : "NOTHING WAS MOVED");
            if (r.ok) Heading(("Moved " + Plural(r.moved, "file", "files") + " and updated " + Plural(r.refsUpdated, "reference", "references") + ".").c_str(), kGreen);
            else {
                Heading("The files could not be moved.", kRed);
                ImGui::PushStyleColor(ImGuiCol_Text, kRed);
                ImGui::TextWrapped("%s", r.error.c_str());
                ImGui::PopStyleColor();
                ImGui::TextWrapped("%s", r.note.c_str());
            }
            if (!r.backupDir.empty()) ImGui::TextWrapped("Backup at %s", r.backupDir.c_str());
            if ((!r.log.empty() || !r.kept.empty()) && ImGui::CollapsingHeader("Details")) {
                ImGui::BeginChild("##tidylog", ImVec2(0, oked::UiPx(150.0f)), true);
                for (const std::string& l : r.log) ImGui::TextWrapped("%s", l.c_str());
                for (const std::string& k : r.kept) ImGui::TextColored(kAmber, "Stayed: %s", k.c_str());
                ImGui::EndChild();
            }
            ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
            if (Btn("Open project", first, true)) g_gate.Answer(Choice::Continue);
            if (!r.backupDir.empty() && Btn("Open backup folder", first)) OpenFolder(r.backupDir);
            break;
        }
        case PromptKind::None: break;
    }
    if (g_gate.prompt().kind == PromptKind::None) ImGui::CloseCurrentPopup();   // answered (or finished by itself): the window goes with it
    ImGui::EndPopup();
}

// ---- File > Project Upgrade... ------------------------------------------------------------------------------------------

void DoRestore(okay::editor::EditorState& ed, const okayup::BackupInfo& b) {
    const std::string dir = ed.projectDir();
    const okayup::RestoreResult r = okayup::RestoreBackup(b, dir);
    if (!r.ok) { ShowErrorPopup("Couldn't restore the backup", r.error); return; }
    // The files on disk are the old ones now: nothing in memory may be written over them, and the editor starts again on the
    // project so it asks the version question afresh.
    if (g_upgradeHooks.reloadProjectFiles) g_upgradeHooks.reloadProjectFiles();
    ed.MarkClean();
    ConsoleLog("Restored " + b.name + ": " + std::to_string(r.restored) + " files.");
    std::string scene = ed.path();
    std::error_code ec;
    if (scene.empty() || !fs::exists(scene, ec)) scene = FirstSceneOf(dir);
    std::vector<std::string> args;
    const std::vector<std::string>& cur = okay::restart::CurrentArguments();
    for (std::size_t i = 0; i < cur.size(); ++i) {
        const std::string& a = cur[i];
        if ((a == "--open" || a == "--new-project" || a == "--template") && i + 1 < cur.size()) { ++i; continue; }
        if (a.rfind("--open=", 0) == 0 || a.rfind("--new-project=", 0) == 0 || a.rfind("--template=", 0) == 0 || a.rfind("--keep-version", 0) == 0) continue;
        args.push_back(a);
    }
    if (!scene.empty()) { args.push_back("--open"); args.push_back(scene); }
    const fs::path self = okay::restart::CurrentExecutable();
    QueueLaunch(self.string(), args, fs::current_path(ec).string());
    g_restoreSummary = r.note;
}

// The scripts part of File > Project Upgrade...: what the scan found, and "Upgrade scripts".
void DrawScriptSection(okay::editor::EditorState& ed, float textW) {
    namespace mig = okayscript::migrate;
    ImGui::TextDisabled("OKAYSCRIPT IN THIS PROJECT");
    if (!g_scripts.have) {
        ImGui::TextDisabled("  Looking at the project's .okay files and scene scripts...");
        return;
    }
    const mig::ProjectResult& sc = g_scripts.scan;
    if (!sc.error.empty()) { ImGui::TextColored(kAmber, "%s", sc.error.c_str()); return; }
    if (!sc.changes && !sc.refused) ImGui::TextColored(kGreen, "Up to date: %d OkayScript file(s), none in the older syntax.", (int)sc.scanned);
    if (sc.changes)
        ImGui::TextColored(kAmber, "%d file(s) use the older OkayScript syntax (type names like i32, `void F()` declarations, std. modules...).", (int)sc.changes);
    if (sc.refused) ImGui::TextColored(kRed, "%d file(s) are not understood by the upgrade and stay as they are.", (int)sc.refused);
    if (sc.changes || sc.refused) {
        ImGui::BeginChild("##scriptfiles", ImVec2(0, std::min(oked::UiPx(150.0f), oked::UiPx(22.0f) * (float)(sc.changes + sc.refused) + oked::UiPx(8.0f))), true);
        for (const mig::FileResult& f : sc.files) {
            if (f.state == mig::FileResult::State::Changes) {
                std::string steps;
                for (const std::string& n : mig::StepNames(f.steps)) steps += (steps.empty() ? "" : ", ") + n;
                ImGui::TextWrapped("%s  (%s)", FitEnd(f.path, textW - 40).c_str(), steps.c_str());
            } else if (f.state == mig::FileResult::State::Refused) {
                ImGui::TextColored(kRed, "%s: %s", f.path.c_str(), f.reason.c_str());
            }
        }
        ImGui::EndChild();
    }
    if (!g_scripts.result.empty()) ImGui::TextWrapped("%s", g_scripts.result.c_str());
    const bool can = sc.changes && !ed.isPlaying() && !g_gate.Busy();
    ImGui::BeginDisabled(!can);
    const bool go = Accent("Upgrade scripts");
    ImGui::EndDisabled();
    if (!can && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(sc.changes ? "Stop Play first." : "No file needs the upgrade.");
    ImGui::SameLine();
    if (ImGui::Button("Look again")) StartScriptScan(ed.projectDir());
    if (!g_scripts.backupDir.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Open scripts backup")) OpenFolder(g_scripts.backupDir);
    }
    ImGui::TextDisabled("A copy of each file is kept in .okayscript-backup first; the same as `okayscript migrate <folder> --apply`.");
    if (go) {
        RunAfterSavePrompt(ed, "upgrading the scripts", [&ed] {
            const mig::ProjectResult before = g_scripts.scan;
            const mig::ApplyResult a = mig::ApplyProject(before, "", true);   // the refused files stay as they are
            if (!a.ok) {
                g_scripts.result = "The upgrade stopped: " + a.error;
                ConsoleLog("OkayScript upgrade: " + a.error, 2);
            } else {
                g_scripts.backupDir = a.backupDir;
                g_scripts.result = "Upgraded " + std::to_string(a.written) + " file(s). The old files are in " + a.backupDir + ".";
                ConsoleLog("OkayScript upgrade: " + std::to_string(a.written) + " file(s) upgraded; the old files are in " + a.backupDir);
            }
            StartScriptScan(ed.projectDir());
            const std::string open = ed.path();   // the open scene's scripts may have been rewritten: open it again
            std::error_code ec;
            std::string err;
            if (a.written && !open.empty() && fs::exists(open, ec) && !ed.Load(open, &err)) ShowErrorPopup("Couldn't reopen the scene", err);
        });
    }
}

// Asked once per project, when it opens with scripts in the older syntax.
void DrawScriptOffer() {
    if (!g_scripts.offer || g_gate.Busy()) return;
    if (!okayed::modalguard::OpenModalWhenFree("OkayScript upgrade")) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(oked::UiDialogWidth(560.0f), 0), ImGuiCond_Always);
    if (!ImGui::BeginPopupModal("OkayScript upgrade", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) return;
    Heading("This project's scripts use the older OkayScript syntax.", kAmber);
    ImGui::TextWrapped("%d file(s) can be upgraded to today's syntax (type names such as i32 become int, `void F()` becomes "
                       "`function F()`, std. modules become okay. ...). Nothing is changed until you choose to; a copy of each "
                       "file is kept first.", (int)g_scripts.scan.changes);
    ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
    bool first = true;
    if (Btn("Show and upgrade...", first, true)) { g_scripts.offer = false; g_openWindow = true; ImGui::CloseCurrentPopup(); }
    if (Btn("Not now", first)) { g_scripts.offer = false; ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

void DrawUpgradeWindow(okay::editor::EditorState& ed) {
    // OKAY_UI_UPGRADE=1 (UI round 18, a developer setting for screenshots): open this window once, as File > Project Upgrade... does
    if (static bool devOnce = false; !devOnce && std::getenv("OKAY_UI_UPGRADE") && ImGui::GetFrameCount() > 40 && !ed.projectDir().empty()) {
        devOnce = true;
        g_openWindow = true;
    }
    if (g_openWindow) { g_openWindow = false; ImGui::OpenPopup("Project Upgrade"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(oked::UiDialogWidth(660.0f), 0), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(oked::UiDialogWidth(660.0f), 0), ImVec2(oked::UiDialogWidth(660.0f), ImGui::GetMainViewport()->Size.y - 24.0f));
    if (!ImGui::BeginPopupModal("Project Upgrade", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) return;
    const std::string dir = ed.projectDir();
    const float textW = ImGui::GetContentRegionAvail().x;
    const std::string running = RunningVersion();
    const std::string rv = okayver::NormalizeVersion(running);
    const okayver::Stamp st = okayver::ReadProjectStamp(dir);
    const int runFormat = okayver::kProjectFormat;
    const okayver::FormatDecision d = okayver::DecideFormat(st.format, runFormat);
    ImGui::TextDisabled("PROJECT");
    ImGui::TextUnformatted(fs::path(dir).filename().string().c_str());
    ImGui::TextDisabled("%s", FitEnd(dir, textW).c_str());
    ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
    ImGui::TextDisabled("Project format"); ImGui::SameLine(oked::UiPx(150));
    ImGui::TextUnformatted(st.format <= 0 ? "can't be read" : (std::to_string(st.format) + (st.hasFormat ? "" : "  (no format line yet: worked out from the version that saved it)")).c_str());
    ImGui::TextDisabled("This editor");    ImGui::SameLine(oked::UiPx(150));
    ImGui::TextUnformatted(((rv.empty() ? std::string("a development build") : "v" + rv) + ", format " + std::to_string(runFormat)).c_str());
    ImGui::TextDisabled("Last saved with"); ImGui::SameLine(oked::UiPx(150)); ImGui::TextUnformatted(st.version.empty() ? "no version recorded" : ("v" + st.version).c_str());
    switch (d) {
        case okayver::FormatDecision::Same: ImGui::TextColored(kGreen, "Up to date: same project format. Nothing to upgrade, and no backup is needed."); break;
        case okayver::FormatDecision::Older: ImGui::TextColored(kAmber, "An older project format: it can be upgraded to format %d.", runFormat); break;
        case okayver::FormatDecision::Newer: ImGui::TextColored(kAmber, st.format <= 0 ? "The project's format line can't be read." : "A newer project format than this editor reads."); break;
    }
    ImGui::Dummy(ImVec2(0, oked::UiPx(6.0f)));
    if (d == okayver::FormatDecision::Older) {
        ImGui::TextUnformatted("What the upgrade changes:");
        for (const std::string& c : okayver::FormatChangeLines(st.format, runFormat)) ImGui::TextWrapped("  - %s", c.c_str());
        ImGui::TextWrapped("A backup copy of the project is made first, next to it. If anything fails, every file is put back.");
        ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
    }
    const bool canUpgrade = d == okayver::FormatDecision::Older && !g_gate.Busy();
    ImGui::BeginDisabled(!canUpgrade);
    const bool upgrade = Accent(("Upgrade to format " + std::to_string(runFormat) + "...").c_str());
    ImGui::EndDisabled();
    if (upgrade) {
        const std::string scene = okayup::SceneKeyForProject(dir);   // the project's own folder, never the open scene's (a loose scene belongs to no project)
        ImGui::CloseCurrentPopup();
        RunAfterSavePrompt(ed, "upgrading the project", [&ed, scene] {
            g_gate.Upgrade(scene, [&ed] {   // the scene on disk may have been rewritten: open it again
                const std::string open = ed.path();
                std::error_code ec;
                std::string err;
                if (!open.empty() && fs::exists(open, ec) && !ed.Load(open, &err)) ShowErrorPopup("Couldn't reopen the scene", err);
            });
        });
    }
    if (!canUpgrade && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(d == okayver::FormatDecision::Same ? "The project already uses this editor's project format." : "A project in a newer format is not upgraded by an older editor.");

    ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
    DrawScriptSection(ed, textW);

    ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
    ImGui::TextDisabled("BACKUPS NEXT TO THIS PROJECT");
    const std::vector<okayup::BackupInfo> list = okayup::ListBackups(dir);
    if (list.empty()) ImGui::TextDisabled("  None. A backup is made only before a project format upgrade.");
    else ImGui::TextWrapped("Older editors made a full copy at every update. These folders are kept until you delete them here.");
    // Only a list that has rows gets a child, and always with a fixed height: a child of height 0 fills the rest of the
    // window, and this window sizes itself to its contents, so the two grew each other every frame (2.904.0.756: the
    // window scrolled without end and its Close button was never reached).
    if (!list.empty()) ImGui::BeginChild("##backups", ImVec2(0, okayup::BackupListHeight(list.size())));
    const float rowW = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const okayup::BackupInfo& b = list[i];
        ImGui::PushID((int)i);
        ImGui::BeginGroup();
        ImGui::TextUnformatted(FitEnd(b.name, rowW - oked::UiPx(312)).c_str());
        std::string sub;
        if (!b.restorable) sub = "Not made by the editor: open the folder to copy files by hand.";
        else if (b.mode == "backup") sub = "A safety copy made before opening a newer project.  " + Plural((int)b.files, "file", "files") + ", " + okayup::Megabytes(b.bytes);
        else sub = (b.fromVersion.empty() ? std::string("unknown version") : "v" + b.fromVersion) + " to v" + b.toVersion + "  \xC2\xB7  " +
                   Plural((int)b.files, "file", "files") + ", " + okayup::Megabytes(b.bytes) + "  \xC2\xB7  " + Plural((int)(b.changed.size()), "file", "files") + " rewritten";
        ImGui::TextDisabled("%s", FitEnd(sub, rowW - oked::UiPx(312)).c_str());
        ImGui::EndGroup();
        ImGui::SameLine(rowW - oked::UiPx(300));   // the three buttons (104 + 88 + 88 and gaps at 100%)
        if (ImGui::Button("Open folder", ImVec2(oked::UiPx(104), 0))) OpenFolder(b.dir.string());
        ImGui::SameLine();
        ImGui::BeginDisabled(!b.restorable || b.mode == "backup" || g_gate.Busy());
        if (ImGui::Button("Restore...", ImVec2(oked::UiPx(88), 0))) { g_restoreAsk = b; g_restoreAskOpen = true; }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!b.restorable || g_gate.Busy());
        if (ImGui::Button("Delete...", ImVec2(oked::UiPx(88), 0))) { g_deleteAsk = b; g_deleteAskOpen = true; }
        ImGui::EndDisabled();
        if (!b.restorable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Only backups the editor made (they carry its marker) can be deleted from here.");
        ImGui::Dummy(ImVec2(0, oked::UiPx(6.0f)));
        ImGui::PopID();
    }
    if (!list.empty()) ImGui::EndChild();
    ImGui::Dummy(ImVec2(0, oked::UiPx(6.0f)));
    if (ImGui::Button("Close", ImVec2(oked::UiPx(110), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

    // the confirmation, on top
    if (g_restoreAskOpen) { g_restoreAskOpen = false; ImGui::OpenPopup("Restore from backup?"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(oked::UiDialogWidth(580.0f), 0), ImGuiCond_Always);
    if (ImGui::BeginPopupModal("Restore from backup?", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        const okayup::BackupInfo& b = g_restoreAsk;
        ImGui::TextWrapped("Put back the %s the upgrade rewrote (scenes, prefabs and the project file) from \"%s\"?", Plural((int)b.changed.size(), "file", "files").c_str(), b.name.c_str());
        ImGui::Dummy(ImVec2(0, oked::UiPx(2.0f)));
        ImGui::TextWrapped("Changes you made to those files since the upgrade are not lost: each one is kept in the project's .okay/backups folder first. "
                           "Files you made since are left alone. The editor then restarts on the project and asks about its version again.");
        ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
        bool first = true;
        if (Btn("Restore", first, true)) {
            ImGui::CloseCurrentPopup();
            const okayup::BackupInfo pick = b;
            RunAfterSavePrompt(ed, "restoring the backup", [&ed, pick] { DoRestore(ed, pick); });
        }
        if (Btn("Cancel", first) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (g_deleteAskOpen) { g_deleteAskOpen = false; ImGui::OpenPopup("Delete backup?"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(oked::UiDialogWidth(580.0f), 0), ImGuiCond_Always);
    if (ImGui::BeginPopupModal("Delete backup?", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        const okayup::BackupInfo& b = g_deleteAsk;
        ImGui::TextWrapped("Delete the backup folder \"%s\" (%s, %s) for good?", b.name.c_str(), Plural((int)b.files, "file", "files").c_str(), okayup::Megabytes(b.bytes).c_str());
        ImGui::TextDisabled("%s", FitEnd(b.dir.string(), ImGui::GetContentRegionAvail().x).c_str());
        ImGui::Dummy(ImVec2(0, oked::UiPx(2.0f)));
        ImGui::TextWrapped("The project itself is not touched. You can't restore from this backup afterwards.");
        ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
        bool first = true;
        if (Btn("Delete", first)) {
            std::string err;
            if (okayup::DeleteBackup(b, dir, &err)) ConsoleLog("Deleted the backup " + b.name + ".");
            else ShowErrorPopup("Couldn't delete the backup", err);
            ImGui::CloseCurrentPopup();
        }
        if (Btn("Cancel", first, true) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::EndPopup();
}

void DrawRestored() {
    if (g_restoreSummary.empty()) return;
    if (!okayed::modalguard::OpenModalWhenFree("Backup restored")) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(oked::UiDialogWidth(580.0f), 0), ImGuiCond_Always);
    if (!ImGui::BeginPopupModal("Backup restored", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) return;
    Heading("The backup is restored.", kGreen);
    ImGui::TextWrapped("%s", g_restoreSummary.c_str());
    ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
    ImGui::TextWrapped("The editor restarts now to open the project again.");
    ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
    if (Accent("Restart editor", 160)) { g_restoreSummary.clear(); g_exitNow = true; ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

}  // namespace

// ---- the calls main.cpp makes ---------------------------------------------------------------------------------------------

std::string OpenLauncherVerifyFiles() {
    const fs::path exe = LauncherExe();
    if (exe.empty()) return "Verify Files is done by the launcher, and this editor is not in a launcher's folder (a development build?).";
    okay::restart::Request req;
    req.executable = exe;
    req.arguments = {"--verify-files"};
    if (!okayver::NormalizeVersion(OKAY_ENGINE_VERSION).empty()) req.arguments.push_back(okayver::NormalizeVersion(OKAY_ENGINE_VERSION));
    req.workingDirectory = exe.parent_path();
    std::error_code ec;
    req.logFile = fs::temp_directory_path(ec) / "okayspace_editor_launch.log";
    std::string err;
    if (!okay::restart::StartHelper(req, err)) return "Couldn't open the launcher" + (err.empty() ? std::string(".") : ": " + err);
    return {};
}

std::string RunningVersion() {
    const char* dev = std::getenv("OKAY_DEV");
    if (dev && dev[0] && dev[0] != '0')
        if (const char* f = std::getenv("OKAY_FAKE_VERSION"); f && *f) return f;   // development builds only: pretend to be another version
    return OKAY_ENGINE_VERSION;
}

void ProjectUpgradeInit(int argc, char** argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) if (argv[i]) args.emplace_back(argv[i]);
    g_gate.SetEnv(MakeEnv(args));
    std::string open, keepFor;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--open" && i + 1 < args.size()) open = args[++i];
        else if (a.rfind("--open=", 0) == 0) open = a.substr(7);
        else if (a == okayver::KeepVersionFlag()) g_keepFlag = true;
        else if (a.rfind(std::string(okayver::KeepVersionFlag()) + "=", 0) == 0) { g_keepFlag = true; keepFor = a.substr(std::strlen(okayver::KeepVersionFlag()) + 1); }
    }
    if (g_keepFlag && !open.empty()) g_gate.NoteKeepRequest(open, keepFor);
    okay::editor::EditorState::beforeLoad = [](const std::string& path, std::string* why) { return g_gate.MayLoad(path, why); };
}

bool ProjectMayOpenSilently(const std::string& scene) { return g_gate.MayLoad(scene, nullptr); }

void RunAfterProjectCheck(okay::editor::EditorState&, const std::string& scene, std::function<void()> go, std::function<void()> cancel) {
    g_gate.Open(scene, std::move(go), std::move(cancel));
}

void NoteProjectCreated(const std::string& root) { g_gate.MarkCleared(root); }

std::string ScenePathAfterTidy(const std::string& scene) { return g_gate.ScenePathNow(scene); }

void SaveInsideProjectOrAsk(const std::string& projectDir, const std::string& path, std::function<void(const std::string&)> save) {
    using okayproj::layout::SaveTarget;
    const SaveTarget where = okayproj::layout::CheckSaveTarget(projectDir, path);
    if (where == SaveTarget::InAssets || where == SaveTarget::NoProject || g_outside.open) { if (save) save(path); return; }
    g_outside.open = true;
    g_outside.path = path;
    g_outside.inside = okayproj::layout::InsideCopyPath(fs::path(projectDir), path).string();
    g_outside.outsideProject = where == SaveTarget::Outside;
    g_outside.save = std::move(save);
}

std::string StampedNewProjectText(const std::string& generated) {
    return okayver::ComposeProjectFile(generated, "", okayver::NormalizeVersion(RunningVersion()), okayup::IsKnownProjectKey, okayver::kProjectFormat);
}

std::string ProjectFileTextForSave(const std::string& path, const std::string& generated) {
    return okayup::ProjectFileText(path, generated, RunningVersion());
}

void StampProjectAfterSave(const std::string& projectDir) {
    std::string err;
    if (!okayup::StampProject(projectDir, RunningVersion(), &err)) ConsoleLog("Couldn't mark the project with this version: " + err, 1);
}

std::string EditorVersionLabel(const std::string& projectDir) {
    static std::string cachedDir, cachedLabel;      // asked every frame: the disk is only looked at when the project changes
    static unsigned cachedRevision = ~0u;
    if (cachedRevision == g_gate.revision() && cachedDir == projectDir && !cachedLabel.empty()) return cachedLabel;
    std::string s = okayver::DisplayVersion(RunningVersion());
    if (!projectDir.empty() && g_gate.IsKept(projectDir)) s += " (kept)";
    cachedDir = projectDir; cachedLabel = s; cachedRevision = g_gate.revision();
    return s;
}

bool ProjectGateBusy() { return g_gate.Busy(); }

void NoteKeepVersionHandoff(const std::string& scene, const std::string& version) { g_gate.NoteKeepRequest(scene, version); }

bool KeepVersionRequested() { return g_keepFlag; }

void DrawOutsideSave() {
    const bool wanted = g_outside.open;
    if (wanted) okayed::modalguard::OpenModalWhenFree("Save outside the project");   // one question at a time
    if (!wanted && !ImGui::IsPopupOpen("Save outside the project")) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(oked::UiDialogWidth(560.0f), 0), ImGuiCond_Always);
    if (!ImGui::BeginPopupModal("Save outside the project", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar)) return;
    const float textW = ImGui::GetContentRegionAvail().x;
    bool first = true;
    auto done = [](const std::string& where) {
        auto save = std::move(g_outside.save);
        g_outside = OutsideSave{};
        if (save && !where.empty()) save(where);
    };
    if (wanted) {
        ImGui::TextDisabled("SAVE SCENE");
        Heading(g_outside.outsideProject ? "That place is outside the project." : "That place is in the project folder, but not in Assets.", kAmber);
        ImGui::TextDisabled("%s", FitEnd(g_outside.path, textW).c_str());
        ImGui::Dummy(ImVec2(0, oked::UiPx(4.0f)));
        ImGui::TextWrapped("Scenes and assets belong in the project's Assets folder: the Project panel shows them there, a build finds them, "
                           "and the project can be moved or shared as one folder.");
        ImGui::TextDisabled("%s", ("Inside the project: " + FitEnd(g_outside.inside, textW - 130.0f)).c_str());
        ImGui::Dummy(ImVec2(0, oked::UiPx(8.0f)));
        const bool esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (Btn("Save inside the project", first, true)) done(g_outside.inside);
        else if (Btn("Save there anyway", first)) done(g_outside.path);
        else if (Btn("Cancel", first) || esc) done(std::string());
    }
    if (!g_outside.open) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void ProjectUpgradeDraw(okay::editor::EditorState& ed) {
    g_gate.Tick(std::chrono::milliseconds(10));
    DrawGatePrompt();
    // a project opened (or another one): look at its OkayScript once the version question is answered
    const std::string dir = ed.projectDir();
    const bool newProject = !dir.empty() && dir != g_scripts.dir && !g_gate.Busy();
    if (newProject) { g_scripts = ScriptUpgrade(); StartScriptScan(dir); }
    PollScriptScan();
    DrawScriptOffer();
    DrawUpgradeWindow(ed);
    DrawRestored();
    DrawOutsideSave();
    // what the answers asked for (taken after the windows, so an answer is acted on in the frame it was given)
    if (auto l = g_gate.TakeLaunch()) QueueLaunch(l->exe, l->args, l->workDir);
    if (g_gate.TakeQuitRequest()) g_exitNow = true;
    if (g_gate.TakeUpdateRequest() && g_upgradeHooks.openUpdateDialog) g_upgradeHooks.openUpdateDialog();
}

bool ProjectUpgradeExitRequested() { return g_exitNow; }

void ProjectUpgradeMenuItem(okay::editor::EditorState& ed) {
    if (ImGui::MenuItem("Project Upgrade...", nullptr, false, !ed.projectDir().empty() && !ed.isPlaying())) g_openWindow = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("See this project's format, upgrade it when it is in an older format (a backup is made first),\nand see, restore or delete the backup folders next to it.");
}

void ProjectUpgradeAtExit() {
    if (!g_exitLaunch) return;
    std::string err;
    if (!okay::restart::StartHelper(*g_exitLaunch, err)) std::fprintf(stderr, "Couldn't start %s: %s\n", g_exitLaunch->executable.string().c_str(), err.c_str());
    g_exitLaunch.reset();
}

}  // namespace oked
