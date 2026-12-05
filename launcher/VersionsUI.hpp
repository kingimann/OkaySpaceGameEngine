#pragma once
// The launcher's Versions page (nav: "Versions"): the running version, the Latest / LTS channel, the versions installed next to it
// (size, Remove, default editor), the versions available to install (progress, Cancel), "Keep previous versions: N" and "Open
// install folder". All the rules live in VersionsManager.cpp; this file only draws them and runs the two background jobs (reading
// the version list, and one install). See docs/release/launcher_versions.md.
//
// main.cpp calls Tick() once per frame, DrawPage() while the page is showing, and Shutdown() before it closes; it hands over what the
// page needs through Host (the launcher's own toast, folder opener, HTTP helpers and colours), so nothing here reaches into main.cpp.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "okay/UI/OkayUIImGuiNames.hpp"   // OkayUI, in Dear ImGui's names
#include "VersionsManager.hpp"

namespace okayversionsui {

/// A settings card (the Versions page and Settings): a rounded panel in `bg` that grows to fit, with an optional small-caps
/// title. CardEnd closes it and leaves a 10 px gap under it.
void CardBegin(const ImVec4& bg, const char* id, const char* title);
void CardEnd();

struct Host {
    std::filesystem::path launcherDir;           ///< <launcher dir>/Versions is where everything goes
    std::string currentVersion;                  ///< the editor in Tools/ (what a plain Open starts)
    std::string launcherVersion;                 ///< this launcher, as built
    okayversions::Sources sources;               ///< the releases bucket (never GitHub)
    std::string runningEditorVersion;            ///< version of the editor that is open ("" = unknown)
    bool editorRunning = false;
    ImVec4 accent{0.26f, 0.59f, 0.98f, 1.0f}, accentDim{0.19f, 0.43f, 0.72f, 1.0f}, cardBg{0.15f, 0.163f, 0.2f, 1.0f};
    std::function<void(const std::string& message, int kind)> toast;        ///< kind: 0 info, 1 done, 2 error
    std::function<void(const std::string& path)> openFolder;
    std::function<void()> savePrefs;
    std::function<void()> startUpdate;           ///< the launcher's own update (the sidebar's "Install now")
    /// "Skip this version" (owner, 2026-11-26): the newer version the person skipped ("" = none), shown as "v2.904.0 is available (skipped)" with
    /// Install, which runs installSkipped (the launcher's own update of that version, the skip undone).
    std::string skippedUpdate;
    std::function<void(const std::string& version)> installSkipped;
    std::uint64_t runningMainCount = 0;          ///< this build's place on main (OKAY_MAIN_COUNT; 0 = not known): releases behind a running test build say so
    std::function<void()> channelChanged;        ///< the channel was switched: look for updates again
    /// "" when the editor and the player next to this launcher are its version; otherwise the plain sentence saying which one is not and how to
    /// fix it (okayupdater::MismatchSentence, from the programs' own version resource), and the tool programs missing from this install
    /// (okayupdater::MissingToolsSentence: OkayConsole after an install made before it shipped).
    std::string programsNote;
    std::function<void()> repair;                ///< download this version's editor, player and missing tool programs again (the "Repair" button under programsNote)
    std::function<void()> testBuildsChanged;     ///< "Get test builds" was switched on the page: save it and look for updates again (as Settings > Behavior does)
    /// An editor download finished (ok) or failed (`message` says why). Set: it tells the person (a desktop notification
    /// or the toast, launcher/DesktopNotify.hpp) instead of the plain toast.
    std::function<void(const std::string& version, bool ok, const std::string& message)> downloadDone;
    okayversions::FetchTextFn fetchText;         ///< a small text file ("" url or unreachable: false)
    // "Verify files" (launcher/InstallVerify.cpp, launcher/VerifyFilesJob.cpp): check every installed file and repair the bad ones.
    std::filesystem::path selfExe;               ///< the running launcher's own file (repaired through the self-update restart path)
    bool updateBusy = false;                     ///< the launcher's own update is checking or installing: no repair meanwhile
    std::function<void()> launcherRepaired;      ///< the running launcher's file was replaced: restart it the way an update does
    std::function<void(const std::string& line)> log;   ///< a line for okay_update.log
    // Read every few seconds with the installed list (not every frame). Unset: not shown.
    std::function<std::vector<okayversions::ProjectStamp>()> projects;   ///< the launcher's projects and the version each was saved with
    /// The release notes the launcher has seen (What's New history: version label, lines), newest first.
    std::function<std::vector<std::pair<std::string, std::vector<std::string>>>()> releaseNotes;
    /// Free bytes on the launcher's drive; false = not known. Unset: asked of the file system (tests set a fixed answer).
    std::function<bool(std::uint64_t& freeBytes)> freeSpace;
};

/// `--versions <version>` (or the editor's "Open launcher"): the page is shown and that version highlighted. "" = just the page.
void RequestPage(const std::string& version);
/// True once after RequestPage: the caller switches to the Versions page.
bool TakePageRequest();
/// `--verify-files [<version>]` (the editor's Help > Verify Files): show the page and check the files of that version's install (an editor
/// version under Versions/ when it is one of those, else the launcher's own install).
void RequestVerify(const std::string& version);
/// A "Verify files" check or repair is running.
bool VerifyRunning();
/// Once per frame (whatever page is showing): collects a finished download or version-list job and tells the person.
void Tick(const Host& host);
/// The page body, under the launcher's section header.
void DrawPage(const Host& host);
/// A download is running.
bool InstallRunning();
/// The version lookup (a worker thread, started by the first DrawPage): true while it runs, and true until Tick has taken its result. IndexLoaded: Tick has taken a
/// result (good or not). For tests that must draw the page only after the lookup ended.
bool IndexBusy();
bool IndexLoaded();
/// Settings > Behavior: the channel as a combo box. True when it changed.
bool DrawChannelCombo(const Host& host, float width);
/// The versions under Versions/ (newest first), cached for a couple of seconds so the project menu can ask every frame.
const std::vector<std::string>& InstalledVersionsCached(const std::filesystem::path& launcherDir);
void InvalidateInstalled();
/// Cancels a running download and joins the threads. Call before the launcher closes.
void Shutdown();
/// At launcher start, before the first frame (stage 7, follow-up 14): recover version installs a crash or a power cut cut off. Nothing at all
/// when no version folder has a journal; otherwise the recovery runs on a worker thread, Tick collects it, and until then every list skips
/// those folders.
void BeginStartupRecovery(const std::filesystem::path& launcherDir);

}  // namespace okayversionsui
