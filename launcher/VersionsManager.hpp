#pragma once
// The launcher's installed-versions store and everything around it: which versions exist (versions.json), where they
// download from, installing one next to the running version, removing and pruning, keeping the current editor when the
// launcher updates, the Latest / LTS channel, and what a project card and "Open with" need to know.
//
// No SDL, ImGui or network code lives here: downloads go through an injected function, so the tests run on a temp
// folder with local files (tests/test_launcher_versions.cpp). The window is launcher/VersionsUI.cpp; the real download
// and the hand-off file are launcher/VersionsNet.cpp. See docs/release/launcher_versions.md.
//
//   <launcher dir>/Versions/<version>/Tools/OkayEngine.exe, OkaySpacePlayer.exe, SDL2.dll     a complete copy of one release
//                                          (and OkaySpaceBrowser.exe, OkaySpaceScriptEditor.exe, OkaySpaceVisualScript.exe,
//                                           OkayConsole.exe, okay.exe when it has them)
//   <launcher dir>/Versions/<version>/install.txt                                              how it got there (kept / installed)
//   <launcher dir>/Versions/<version>/.okayinstall/record.json                                 every file with its SHA-256 (Verify files reads it)
//   <launcher dir>/Versions/.partial-*  and  .removing-*                                       scratch folders, never listed
//
// Rules the code keeps (and the tests check):
//  * A version folder appears whole or not at all. Installing goes through OkayInstaller's core (installer/core,
//    launcher/VersionsInstall.cpp): files are downloaded and checked into <v>/.okayinstall/staging, then put in place by one
//    journaled transaction with the editor last and the install record (<v>/.okayinstall/record.json) after it. A failed,
//    cancelled or full-disk install is rolled back and its folder removed; a crash or a power cut is rolled back when the
//    Versions page next opens (CleanStale) or by the next install of that version, and until then ListInstalled skips it. Every other version
//    is left alone. Removing still renames the folder away first (one step: the version is gone at once or not at all).
//  * A download is only ever run (moved into place) after its size and SHA-256 match versions.json. Without a checksum
//    (no index) the size must match the server's and the person must confirm.
//  * Nothing here touches a project folder, and nothing writes outside <launcher dir>/Versions.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ProjectVersion.hpp"
#include "UpdateGuard.hpp"
#include "ProgramLink.hpp"   // shared/: the note file the --versions hand-off is written in (okaylink::Note)

namespace okayversions {
namespace fs = std::filesystem;

constexpr std::uint64_t kMiB = 1024ull * 1024ull;
constexpr std::uint64_t kMaxIndexBytes = 4 * kMiB;            ///< a bigger versions.json is not read
constexpr std::uint64_t kMaxFileBytes = 4096 * kMiB;          ///< no single release file is this big
constexpr std::size_t kMaxIndexVersions = 500;                ///< entries read from the index
constexpr std::uint64_t kSpaceReserve = 256 * kMiB;           ///< free space that must stay free after a copy ("nearly full")
constexpr std::uint64_t kInstallMargin = 16 * kMiB;           ///< Install needs this much more free space than it downloads (CheckSpace says it first)
constexpr int kMaxKeepPrevious = 9;
constexpr int kDefaultKeepPrevious = 1;

// ---- the files of a release ----------------------------------------------------------------------------------------------

/// The files that make a complete copy of a release's Tools folder. Asset::Sdl (SDL2.dll) belongs to releases made before
/// 2026-11-27 only: they still need it beside their exes, and it is installed when the version list has it (or the launcher has
/// a copy); the current programs use no SDL2.dll.
/// Browser, ScriptEditor and VisualScript are the programs of their own (OkaySpaceBrowser.exe, OkaySpaceScriptEditor.exe,
/// OkaySpaceVisualScript.exe; the launcher's Create and Browser pages start them, launcher/CommandLine.cpp ToolPrograms). Releases and test
/// builds list them in versions.json since 2026-11-28; an older list does not, and then they are simply not installed (never an error).
/// Console is OkayConsole.exe (console/, the launcher's "Console mode"), listed by test builds and releases since 2026-11-30; the same rules.
/// CommandLine is okay.exe (tools/okay-cli, the engine's command line; the editor's "Connect to Claude" and Claude Code start `okay mcp` from
/// it), listed by test builds and releases since 2026-12-01; the same rules.
enum class Asset { Editor, Player, Sdl, Browser, ScriptEditor, VisualScript, Console, CommandLine };
/// The tool programs above, in the order they are downloaded. Optional: installed only when the version list has them with a checksum.
inline constexpr Asset kToolAssets[] = {Asset::Browser, Asset::ScriptEditor, Asset::VisualScript, Asset::Console, Asset::CommandLine};
/// Every file a release can have, in plan order (the editor and the player first, then SDL2.dll, then the tools).
inline constexpr Asset kReleaseAssets[] = {Asset::Editor, Asset::Player, Asset::Sdl, Asset::Browser, Asset::ScriptEditor, Asset::VisualScript,
                                           Asset::Console, Asset::CommandLine};
/// True for the tool programs (kToolAssets).
constexpr bool IsToolAsset(Asset a) {
    return a == Asset::Browser || a == Asset::ScriptEditor || a == Asset::VisualScript || a == Asset::Console || a == Asset::CommandLine;
}
const char* IndexName(Asset a);          ///< the name in versions.json and on the server ("OkayEngine.exe")
std::string DiskName(Asset a);           ///< the name inside Versions/<v>/Tools (the editor uses okayver::EditorExeName())
/// Whether a version without SDL2.dll is refused. No longer: the current programs have none, and an older version's copy comes
/// from the version list when it has one.
constexpr bool kRequireSdl = false;

// ---- versions.json -------------------------------------------------------------------------------------------------------

struct FileInfo {
    std::uint64_t size = 0;
    std::string sha256;                  ///< 64 lowercase hex digits, "" when the index has none
};
struct Entry {
    std::string version;                 ///< normalized ("2.850.1")
    std::string channel;                 ///< "latest", "lts" or ""
    std::string date;
    bool inBucket = false;               ///< downloadable from the releases bucket (otherwise it cannot be downloaded: GitHub is never used)
    std::map<std::string, FileInfo> files;   ///< by index name
    // Test builds only (dev/versions.json, never in a real list): where the build came from. Cleaned text, only ever drawn, never used in a path or command.
    std::string branch, sha, note;       ///< the branch, its commit (7 to 40 hex digits) and the one-line note of whoever started the build ("" = not given)
    // Both lists: the build's place on main (owner, 2026-11-26: a test build can hold more of main than a newer-numbered release). `mainCount` is
    // `git rev-list --count` of the main commit it was built from (a branch build: the main commit it was built on top of); 0 = not known (lists
    // published before the field existed). `mainSha` is that commit ("" = not given). Compared by okay::testbuild::ContentAhead.
    std::uint64_t mainCount = 0;
    std::string mainSha;
};
struct Index {
    bool ok = false;                     ///< a usable list (schema known, versions read)
    bool fallback = false;               ///< built from VERSION.txt / LTS.txt: no checksums
    bool signatureRefused = false;       ///< a trusted key is built in and versions.json is unsigned or wrongly signed (`error` says so)
    bool signedByPublisher = false;      ///< versions.json verified against a trusted key (false when no key is built in)
    std::string error;                   ///< why `ok` is false (plain words)
    std::string note;                    ///< a plain sentence about how complete the list is ("" = nothing to say)
    int schema = 0;
    std::string latest, lts;             ///< the two channel heads, normalized ("" = none)
    std::string bucketPath = "v{version}/{file}";
    std::vector<Entry> versions;         ///< newest first
    const Entry* Find(const std::string& version) const;
};

/// Which list a versions.json is: the real one (releases), or the test builds' (dev/versions.json, docs/release/release_channels.md "Test builds").
/// Each reader sees only its own kind: a version with more than three numbers (a test build, shared/TestBuild.hpp) is skipped in a real list, and
/// only versions with exactly four numbers are kept in the test builds' list, so neither list can name the other's versions.
enum class IndexKind { Stable, TestBuilds };

/// Read versions.json. Tolerant of what it does not know (extra fields, an entry that is unusable is skipped), strict about
/// what it relies on: the schema must be exactly 1, versions are canonical, sizes are whole numbers under 4 GiB, checksums
/// are 64 hex digits, template text has no way out of its folder. Never throws; garbage gives `ok = false` and a reason.
Index ParseIndex(std::string_view text, IndexKind kind);
/// The real list (IndexKind::Stable).
inline Index ParseIndex(std::string_view text) { return ParseIndex(text, IndexKind::Stable); }
/// An index made from the two small text files when versions.json is not available: the heads only, no checksums.
/// `bucketAvailable` says whether the bucket can be used. (Nothing is ever downloaded from GitHub: owner decision 2026-11-20.)
Index FallbackIndex(const std::string& latestTxt, const std::string& ltsTxt, bool bucketAvailable);
/// The version on the first line of VERSION.txt / LTS.txt (digits and dots only), normalized; "" when it is not one.
std::string ParseVersionTxt(std::string_view text);
/// "v{version}/{file}" with the two names replaced.
std::string ExpandTemplate(const std::string& tmpl, const std::string& version, const std::string& file);
/// https only (plain http only for the local test server on 127.0.0.1 / localhost), plain URL characters, no spaces or quotes.
bool IsAcceptableUrl(const std::string& url);
/// A file name that may be joined to a folder: letters, digits, '.', '_' and '-', no dots-only name.
bool IsSafeFileName(const std::string& name);

using FetchTextFn = std::function<bool(const std::string& url, std::string& out)>;   ///< the body of a small text file; false = unreachable
struct Sources {
    std::string bucketBase;                       ///< "https://.../releases/" ("" = no releases bucket is configured)
    /// ed25519 public keys (hex, comma-separated) that must have signed versions.json (shared/UpdateSignature.hpp). Defaults to the keys
    /// built into this program (-DOKAY_UPDATE_TRUSTED_KEYS); "" = none, unsigned indexes are accepted (the transition).
    std::string trustedKeys = okayupdate::BuiltInTrustedKeys();
    /// The replay floor file (shared/UpdateGuard.hpp), "" = none. With a trusted key, a validly signed list whose newest version is older
    /// than the one remembered here is refused (an old signed list replayed), and a newer one raises it.
    std::filesystem::path floorFile;
};
/// Find out which versions exist: <bucket>/versions.json; its channel heads are then checked against <bucket>/VERSION.txt and
/// LTS.txt (the index is written last and can lag: a newer head there is added, without checksums). When there is no usable
/// index the heads of the bucket's VERSION.txt and LTS.txt make a FallbackIndex, with `note` saying why. `ok` is false only when
/// nothing at all could be read.
Index LoadIndex(const Sources& sources, const FetchTextFn& fetch);
/// The test builds that exist: <bucket>/dev/versions.json (and its signature, checked exactly like the real list's). It reads nothing outside
/// <bucket>/dev/ and never falls back to anything: no usable list, no test build (a test build without a checksum cannot be installed). `versions`
/// holds the well-formed test builds, newest first; `latest` is the newest MAIN build that can really be installed (TestBuildHead with no running
/// version: in the bucket, with a size and SHA-256 for the editor, the player and the launcher), "" when there is none; `lts` is always empty. Install one with PlanInstall(index, version, <bucket>/dev/, ...): its files are dev/v<version>/<file>.
Index LoadDevIndex(const Sources& sources, const FetchTextFn& fetch);
/// What the automatic test-build update works towards (docs/release/release_channels.md "Test builds", owner 2026-11-26): the newest test build of
/// `testBuilds` whose branch is exactly `main` (okay::testbuild::IsMainBranch) and that can really be installed (in the bucket, every checksum), and
/// only when it is newer than `running` ("" = no running version to compare). "" otherwise: no main build, or the newest one is not newer. Builds
/// of other branches are never the answer (not even when no main build exists); they are installed by hand from the Versions page.
std::string TestBuildHead(const Index& testBuilds, const std::string& running);

/// The version a launch with `--versions <requested>` should highlight: the exact version when the index lists it, else the
/// newest listed version of the same line (the LTS head when that is of the line), else "".
std::string PickHighlight(const Index& index, const std::string& requested);

// ---- the Versions page's model (launcher/VersionsUI.cpp draws it) ---------------------------------------------------------------

/// What the banner at the top of the Versions page says after a request for a version (`--versions <v>` from the editor's "Open launcher",
/// a project's "Get more versions…", a join that needs an editor).
struct RequestBanner {
    enum Kind {
        None,          ///< nothing was requested
        Running,       ///< the running editor is of the requested line: it opens those projects, nothing to install
        Installed,     ///< a version of that line is installed next to this one
        Looking,       ///< the version list is still being read
        Install,       ///< `highlight` is in the list: install it
        Unreadable,    ///< not installed, and the list can't be read
        NotListed,     ///< not installed, and not in the list
    } kind = None;
    std::string text;
    bool Satisfied() const { return kind == Running || kind == Installed; }   ///< green: nothing to install
};
/// `requested` the requested version; `running` the editor a plain Open starts (a test build's four numbers count as its line: v2.903.8.114
/// is of v2.903.x); `installed` the versions under Versions/; `listReady` the list has been read; `listOk` it could be; `highlight` the row
/// PickHighlight chose.
RequestBanner DescribeRequest(const std::string& requested, const std::string& running, const std::vector<std::string>& installed,
                              bool listReady, bool listOk, const std::string& highlight);

/// One row of "Available to install".
struct AvailableRow {
    const Entry* entry = nullptr;        ///< points into the releases or the test builds index passed in
    bool testBuild = false;              ///< from the test builds' list (dev/versions.json)
    bool downloadable = false;           ///< in the bucket: the Install button can be pressed (the plan still checks the checksums)
    bool checkable = false;              ///< the editor has a SHA-256 in the list
    std::string detail;                  ///< the grey line under the version: date, size, where from, what is missing
    bool older = false;                  ///< older than the running version (a release while a release runs): installed next to it, never instead of it
    std::uint64_t bytes = 0;             ///< what installing it downloads (the programs the list names), 0 = not known
};
/// How many of each list can be installed side by side (owner, 2026-11-26: "only allow 3 versions of release and 3 versions of test builds to
/// install"): the newest 3 releases and the newest 3 test builds (okay::testbuild::kKept, also how many the bucket keeps). Versions already
/// installed stay installed and listed under "Installed next to this version" whatever their age.
constexpr std::size_t kInstallableReleases = 3;
/// The newest `kInstallableReleases` releases of `releases`, or the newest okay::testbuild::kKept test builds of a test builds' list: the only
/// versions offered and planned. Newest first.
std::vector<const Entry*> InstallableWindow(const Index& list, bool testBuilds);
/// The versions that can be installed, in two groups: the releases of InstallableWindow(releases), then the test builds of
/// InstallableWindow(testBuilds) (an empty Index when "Get test builds" is off), each newest first, without the running version and those
/// already installed. `runningMainCount` is the running build's place on main (0 = not known): while a test build runs, a release whose place is
/// known and not after it is marked "older than your test build". `skipped` (launcher.cfg's skipped version) is marked "skipped".
std::vector<AvailableRow> AvailableRows(const Index& releases, const Index& testBuilds, const std::string& running,
                                        const std::vector<std::string>& installed, std::uint64_t runningMainCount = 0,
                                        const std::string& skipped = "");

// ---- the one place updates come from ---------------------------------------------------------------------------------------
// Owner decision 2026-11-20: the shipped programs never need GitHub at run time. Updates, the version list, old versions and
// "what's new" come only from the public Supabase "releases" bucket.

/// The plain message shown when a build has no update server built in (it is a build mistake, never a silent "up to date").
inline constexpr const char* kNoUpdateServer =
    "This build has no update server built in, so it can't check for updates. Download the newest OkaySpace again.";
/// The releases bucket ("https://<project>/storage/v1/object/public/releases/") from the OKAY_UPDATE_SERVER override (wins
/// when set) or the URL built in with OKAY_DEFAULT_ACCOUNT_URL. "" when neither is an https URL (http only for 127.0.0.1).
std::string ReleasesBucketBase(std::string_view envOverride, std::string_view builtIn);
/// True when `url` points at GitHub: github.com and its subdomains (api., codeload.), *.githubusercontent.com (raw., objects.),
/// *.github.io, *.githubassets.com, ghcr.io, and jsDelivr's /gh/ route (a mirror of GitHub). Nothing the updater fetches may.
bool IsGitHubUrl(std::string_view url);
struct LatestRelease {
    std::string version;                 ///< the newest release ("" = none)
    std::string base;                    ///< the folder its files download from: <bucket>v<version>/
    std::string error;                   ///< why `version` is empty (plain words)
};
/// The newest release, read only from <bucket>VERSION.txt. No bucket = kNoUpdateServer; unreachable = an "offline?" message.
/// A test-build version (four numbers) in VERSION.txt is never taken as the newest release.
LatestRelease ResolveLatestRelease(const std::string& bucketBase, const FetchTextFn& fetch);

// ---- where to download from, and what to check ---------------------------------------------------------------------------

struct PlanFile {
    Asset asset = Asset::Editor;
    std::string indexName, diskName;
    std::vector<std::string> urls;       ///< tried in order (the releases bucket only)
    std::uint64_t size = 0;              ///< expected size from the index (a file without one is never planned)
    std::string sha256;                  ///< expected checksum from the index (always 64 hex digits for a downloaded file)
    bool verified = false;               ///< the checksum is known (or the file is the launcher's own SDL2.dll); Install refuses a downloaded file where this is false
    fs::path localCopy;                  ///< when set: copied from here instead of downloaded (the launcher's own SDL2.dll)
};
struct InstallPlan {
    bool ok = false;
    std::string error;
    std::string version;
    std::vector<PlanFile> files;
    std::uint64_t totalBytes() const;    ///< the known sizes added up
};
/// Work out what installing `version` takes. `bucketBase` is "https://.../releases/" ("" = no bucket); `localSdl` the
/// launcher's own SDL2.dll, used when the index lists none. A checksum is REQUIRED for every downloaded file: a version that is not in the
/// index, a fallback index (no versions.json) or a file without a SHA-256 is `ok = false` with the reason, never an install anyway.
InstallPlan PlanInstall(const Index& index, const std::string& version, const std::string& bucketBase, const fs::path& localSdl,
                        bool requireSdl = kRequireSdl);
/// The same for the Versions page, which lists releases and (with "Get test builds" on) test builds: a test version (four numbers) is planned
/// only from `testBuilds` (LoadDevIndex) with its files under <bucket>/dev/, any other version only from `releases`, and only one of the
/// InstallableWindow (the newest 3 of its list). The checksum rules are PlanInstall's. Pass an empty Index for `testBuilds` when test builds are off: a test version is then refused.
InstallPlan PlanInstall(const Index& releases, const Index& testBuilds, const std::string& version, const std::string& bucketBase,
                        const fs::path& localSdl, bool requireSdl = kRequireSdl);

// ---- doing it --------------------------------------------------------------------------------------------------------------

enum class DownloadStatus { Ok, Failed, Cancelled, DiskFull };
struct DownloadResult {
    DownloadStatus status = DownloadStatus::Failed;
    std::string error;
};
/// Download `url` to `dest` (a file in a scratch folder). `onBytes` is told how many bytes are there so far; `cancelled()`
/// is polled and a true answer must stop the download soon (status Cancelled; the partial file may stay, the caller removes
/// it). `maxBytes` is a hard limit (a bigger body is a failure).
using DownloadFn = std::function<DownloadResult(const std::string& url, const fs::path& dest, std::uint64_t maxBytes,
                                                const std::function<void(std::uint64_t)>& onBytes,
                                                const std::function<bool()>& cancelled)>;

struct Progress {
    std::string file;                    ///< the file being fetched
    int fileIndex = 0, fileCount = 0;
    std::uint64_t fileBytes = 0, fileTotal = 0;      ///< this file (total 0 = unknown)
    std::uint64_t doneBytes = 0, totalBytes = 0;     ///< all files so far
};
struct IO {
    DownloadFn download;
    std::function<bool()> cancelled;                                   ///< polled between and during downloads
    std::function<void(const Progress&)> progress;
    std::function<std::uintmax_t(const fs::path&, std::error_code&)> availableSpace;   ///< default: fs::space
    std::function<bool(const std::string& step)> fail;                 ///< tests only: true = this step fails (as a full disk would)
    /// Tests only: true = stop at this point of OkayInstaller's journal ("op3:mid", "commit", "committed", ...) as a power cut would, leaving
    /// the folder as it is for the next start's recovery (CleanStale). The install then answers Failed.
    std::function<bool(const std::string& point)> crash;
};
struct InstallOptions {
    bool markKept = false;               ///< install.txt says "kept" (used by KeepCurrent) rather than "installed"
};

enum class Outcome { Installed, AlreadyInstalled, Removed, Cancelled, NotEnoughSpace, Failed, Refused, Skipped };
const char* OutcomeName(Outcome o);
struct Result {
    Outcome outcome = Outcome::Failed;
    std::string message;                 ///< plain words for the person (and the toast)
    fs::path path;                       ///< Versions/<v> when installed
    bool ok() const { return outcome == Outcome::Installed || outcome == Outcome::AlreadyInstalled || outcome == Outcome::Removed; }
};

/// Install the planned version into <launcherDir>/Versions/<version>/Tools, whole or not at all (see the rules above).
Result Install(const fs::path& launcherDir, const InstallPlan& plan, const InstallOptions& options, const IO& io);
/// The size and SHA-256 of `path` against what is expected (a 0 size or "" checksum is not checked). "" = fine, else why not.
std::string VerifyFile(const fs::path& path, std::uint64_t size, const std::string& sha256);

// ---- the store -------------------------------------------------------------------------------------------------------------

struct Installed {
    std::string version;                 ///< normalized
    fs::path dir;                        ///< <launcher dir>/Versions/<version>
    std::uint64_t bytes = 0;
    std::string source;                  ///< "kept" (copied when the launcher updated), "installed" (by the person) or "" (put there by hand)
    std::string date;
    long long lastUsed = 0;              ///< when its editor was last started from the launcher (seconds since 1970; 0 = not recorded): Versions/<v>/.last-used
};
/// Every version with an editor under Versions/, newest first, with its size and where it came from.
std::vector<Installed> ListInstalled(const fs::path& launcherDir);
/// Bytes under <launcher dir>/Versions (scratch folders included).
std::uint64_t DiskUsage(const fs::path& launcherDir);
/// The sum of every file under `dir` (0 when it is not there); stops counting after 200000 entries.
std::uint64_t DirectorySize(const fs::path& dir);
/// Remove scratch folders (.partial-*, .removing-*) left by a crash or a failed delete, and roll back a version whose install was cut off
/// (its journal is still in <v>/.okayinstall; a version folder left without an editor is then removed). Returns how many were removed. A .partial- folder in
/// which something was written less than `busyFor` ago is left alone: it may be an install, or the update's copy of the current editor
/// (KeepCurrent, on the update thread), still at work (the page's start-up clean-up used to delete those, and the kept copy never appeared).
/// `now` is the time "ago" counts from (tests pass a later time instead of back-dating folders: Windows cannot set a folder's time).
int CleanStale(const fs::path& launcherDir, std::chrono::seconds busyFor = std::chrono::seconds(0),
               fs::file_time_type now = fs::file_time_type::clock::now());

/// The version folders whose install was cut off (OkayInstaller's journal is in <v>/.okayinstall/txn). One file check per folder.
std::vector<fs::path> CutOffInstalls(const fs::path& launcherDir);
/// Roll back (or finish, when it had committed) each of them; a folder left without an editor is removed, one another install holds is
/// left alone, one with a damaged journal is left as it is (VersionsNeedingCheck). Returns how many folders were removed. CleanStale
/// runs this too.
int RecoverCutOffInstalls(const fs::path& launcherDir);

/// A version folder that only a full check can make usable again (stage 7, follow-up 13): its journal is damaged beyond reading, or a
/// damaged journal was set aside and the full check has not finished. No list shows it (okayver::HasOpenChange); the Versions page
/// shows it with "Set the damaged journal aside and check all files" (or "Check all files").
struct NeedsCheck {
    std::string version;
    fs::path dir;
    bool damagedJournal = false;         ///< true: the journal is still there and damaged; false: it was set aside already
    fs::path journalFile;
    std::string why;                     ///< plain words
};
std::vector<NeedsCheck> VersionsNeedingCheck(const fs::path& launcherDir);

/// Recovery at launcher start (stage 7, follow-up 14): before the editor's "Open with" or any list can show a half-installed version, the
/// launcher calls StartStartupRecovery once. When no version folder has a journal (the usual case) it does nothing and returns null;
/// otherwise RecoverCutOffInstalls runs on a worker thread (it may hash and move many files). The lists skip those folders meanwhile
/// (okayver::InstalledVersions and ListInstalled check for an open journal). FinishStartupRecovery waits for it and frees it.
struct StartupRecovery;
StartupRecovery* StartStartupRecovery(const fs::path& launcherDir);
bool StartupRecoveryDone(StartupRecovery* r);          ///< true for null
int FinishStartupRecovery(StartupRecovery* r);         ///< waits; returns how many folders were removed (0 for null)

struct RemoveGuards {
    std::string running;                 ///< the version of the editor/launcher in use (the one in Tools/): never removed
    std::string launcher;                ///< the version this launcher was built as: never removed
    std::vector<std::pair<std::string, std::string>> keep;   ///< other versions that must stay, with the plain reason ("it is your default editor")
    std::function<bool(const std::string& version)> inUse;   ///< true when an editor of that version is open
};
/// Remove one installed version (the confirmation is the caller's). The folder is renamed away first, so the version
/// disappears at once or not at all; what could not be deleted after that is a scratch folder CleanStale retries.
Result Remove(const fs::path& launcherDir, const std::string& version, const RemoveGuards& guards, const IO& io = {});

// ---- each installed version, for the Versions page (owner, 2026-11-30: "upgrade verify files and version to work better") ------------

/// When a version's editor was last started from the launcher: Versions/<v>/.last-used holds the time (seconds since 1970). A dot-file, so
/// Verify files treats it as the person's data (never "extra", never repaired) and the install record never lists it.
inline constexpr const char* kLastUsedFile = ".last-used";
/// Write the time `version`'s editor was started. False (nothing written, no folder made) when that version is not installed.
bool MarkUsed(const fs::path& launcherDir, const std::string& version, long long unixSeconds);
/// The time MarkUsed wrote in `versionDir` (0 = not recorded).
long long ReadLastUsed(const fs::path& versionDir);
/// "Last used today" / "Last used yesterday" / "Last used 5 days ago" / "Last used: not recorded yet".
std::string LastUsedText(long long then, long long now);

/// A project in the launcher's list and the version it was saved with ("" = none recorded).
struct ProjectStamp {
    std::string name, version;
};
/// The projects saved with `version`'s line (v2.904.x), in list order.
std::vector<std::string> ProjectsMadeWith(const std::string& version, const std::vector<ProjectStamp>& projects);
/// "Projects saved with v2.904.x: Boat, Racer, Cave and 2 more" / "No projects saved with v2.904.x in your project list".
std::string ProjectsLine(const std::string& version, const std::vector<std::string>& names, std::size_t max = 3);

/// Whether the Remove button may remove `version`, asked before the confirmation opens.
struct RemoveCheck {
    enum Kind {
        Allowed,           ///< ask "Remove vX? This frees N" and remove
        NeedsNewDefault,   ///< it is the default editor: the confirmation first asks which editor becomes the default
        Blocked,           ///< it can't be removed now: `reason` says why and what to do
    } kind = Allowed;
    std::string reason;
    std::vector<std::string> newDefaults;   ///< NeedsNewDefault: "" (this version's editor) then the other installed versions, newest first
};
RemoveCheck CheckRemove(const std::string& version, const RemoveGuards& guards, const std::string& defaultEditor,
                        const std::vector<std::string>& installed);

enum class Channel { Latest, Lts };   ///< the update channel (see "the channel" below)

/// The one status at the top of the Versions page (coordinator, 2026-11-30: one clear card with one main button).
struct TopStatus {
    enum Kind {
        UpToDate,          ///< nothing newer on the followed channel
        UpdateAvailable,   ///< `version` is newer: "Update now" (the launcher's own update, with its checks)
        NeedsRepair,       ///< the editor or the player is not this version, or a program is missing: "Repair"
        Checking,          ///< the version list is being read
        Unknown,           ///< the list could not be read: `sentence` says why
        DevBuild,          ///< a development build: nothing published to compare with
    } kind = Checking;
    std::string version;   ///< UpdateAvailable: the version
    std::string label;     ///< the short status ("Up to date", "Update available: v2.906.0", "Needs a repair")
    std::string sentence;  ///< one short sentence under it
};
/// `needsRepair`: the launcher found programs of another version or missing (Host::programsNote). `testHead`: TestBuildHead of the test builds'
/// list ("" = none or test builds off). `skipped`: the version the person skipped is never offered here (the skipped line says it).
TopStatus DescribeTop(const std::string& current, bool needsRepair, bool listReady, const Index& releases, Channel channel,
                      const std::string& testHead, const std::string& skipped);
/// What an available version's button does next to the running one: "Install beside" for every row (it is put next to this version, the
/// running one stays), except the update the top card offers ("Update to vX", the launcher's own update). Never "Roll back": the launcher
/// is never changed to an older version in place.
std::string AvailableAction(const std::string& rowVersion, const TopStatus& top);

/// Free disk space against what an install needs (plus kInstallMargin: the rule Install itself keeps, so the page never blocks an install that would work).
struct SpaceCheck {
    bool fits = true;
    std::string text;   ///< "" when it fits; else the plain sentence
};
/// `freeKnown` false: the free space could not be read; never blocks (Install checks again).
SpaceCheck CheckSpace(std::uint64_t needBytes, std::uint64_t freeBytes, bool freeKnown);
/// "Installed versions use 3.0 GB (3 versions). 45.0 GB is free on this drive."
std::string DiskSummaryText(std::uint64_t versionsBytes, std::size_t count, std::uint64_t freeBytes, bool freeKnown);
/// The What's New lines of a release (the launcher's notes history: version label -> lines, newest first). Only that version's own notes:
/// another version's are never shown under it. Empty when none are known.
std::vector<std::string> ReleaseNotesFor(const std::string& version,
                                         const std::vector<std::pair<std::string, std::vector<std::string>>>& history);

// ---- keeping the current editor when the launcher updates -----------------------------------------------------------------

/// Where the running install's files are (Tools/ first, then beside the launcher).
struct CurrentInstall {
    fs::path editor, player, sdl;
    std::vector<std::pair<Asset, fs::path>> tools;   ///< the tool programs that are there (kToolAssets order); a missing one is left out
};
CurrentInstall FindCurrentInstall(const fs::path& launcherDir);
/// Copy the current Tools files into Versions/<currentVersion>/Tools (all or nothing) before an update replaces them.
/// Skipped, with a reason, when: keepPrevious is 0, the version is not a version (a development build), it is already
/// there, the install is incomplete, or free space would drop under kSpaceReserve. A failure never blocks the update.
/// `Outcome::Installed` means a new copy was made.
Result KeepCurrent(const fs::path& launcherDir, const std::string& currentVersion, const CurrentInstall& cur, int keepPrevious,
                   bool requireSdl, const IO& io = {});

/// Which of the installed versions to remove so only `keepPrevious` automatically kept copies remain. Copies the person
/// installed (or put there by hand) are never pruned; neither is the newest installed version of the LTS line (`ltsVersion`
/// may be a version or a line), nor anything in `keep`. Newest first.
std::vector<std::string> PlanPrune(const std::vector<Installed>& installed, int keepPrevious, const std::string& ltsVersion,
                                   const std::vector<std::string>& keep);
struct PruneResult {
    std::vector<std::string> removed, failed;
};
PruneResult Prune(const fs::path& launcherDir, int keepPrevious, const std::string& ltsVersion, const RemoveGuards& guards, const IO& io = {});
/// Delete a version that KeepCurrent just made, without the guards (the update it was made for failed, so the copy only
/// duplicates the running install).
void DiscardKept(const fs::path& launcherDir, const std::string& version);

// ---- the channel -----------------------------------------------------------------------------------------------------------

const char* ChannelName(Channel c);                  ///< "latest" / "lts" (what launcher.cfg stores)
Channel ParseChannel(std::string_view text);         ///< anything but "lts" is Latest
struct ChannelDecision {
    enum Kind {
        None,                 ///< nothing to do (up to date, or the long-term-support copy is already installed)
        UpdateInPlace,        ///< the launcher updates itself to `version` (a normal update)
        InstallSideBySide,    ///< the launcher is newer than the LTS line: install `version` next to it (never a downgrade)
        UpdateSideBySide,     ///< a newer patch of the installed LTS copy
        NoInfo,               ///< the channel's head is not known (offline, or no LTS has been promoted yet)
    } kind = None;
    std::string version;
    std::string note;         ///< one plain sentence
};
/// What the update check should do. Latest: update when the head is newer (today's behaviour). LTS: only the LTS line's
/// patches are offered; a launcher that is newer than that line is never changed in place, the LTS editor is installed
/// beside it instead. `installed` are the versions under Versions/.
ChannelDecision DecideChannel(Channel channel, const std::string& local, const std::string& latestHead, const std::string& ltsHead,
                              const std::vector<std::string>& installed);

struct Settings {
    Channel channel = Channel::Latest;
    int keepPrevious = kDefaultKeepPrevious;
    std::string defaultEditor;           ///< a version under Versions/ used for projects with no stamp ("" = this launcher's editor)
    std::string ltsLine;                 ///< the LTS line last seen ("2.850"): lets pruning protect it while offline
    bool testBuilds = false;             ///< "Get test builds": also offer builds made for testing (off by default: the dev area is never read while this is off)
    std::string skippedVersion;          ///< "Skip this version": never offered or installed by itself again; a newer one is ("" = none; a release or a test build)
};
Settings& GlobalSettings();
/// launcher.cfg lines: update_channel, keep_previous, default_editor, lts_line, test_builds, skipped_version. True when the key was one of ours.
bool ApplySettingLine(Settings& s, const std::string& key, const std::string& value);
void WriteSettings(const Settings& s, std::ostream& out);

// ---- projects and "Open with" ----------------------------------------------------------------------------------------------

struct ProjectBadge {
    std::string version;       ///< "v2.850.1", or "unknown" when the project has no version recorded
    std::string text;          ///< "older: v2.850.x", "newer" or "" (the same line, or nothing to compare)
    enum Tone { None, Older, Newer } tone = None;
    std::string tip;           ///< a plain sentence for the tooltip ("" when there is no badge)
};
/// What a project card says. `currentVersion` is the editor that a plain Open starts.
ProjectBadge BadgeFor(const std::string& projectVersion, const std::string& currentVersion);

struct EditorChoice {
    std::string version;
    bool sameLine = false;     ///< of the project's line
};
/// The installed editors a project can be opened with, the project's line first, each group newest first. The editor that
/// a plain Open starts (`currentVersion`) is not repeated.
std::vector<EditorChoice> OpenWithChoices(const std::string& projectVersion, const std::vector<std::string>& installed,
                                          const std::string& currentVersion);
/// The arguments (after the program) that open `scene` with a kept editor: --launcher <pid> --open <scene> --keep-version.
std::vector<std::string> OpenWithArgs(unsigned long launcherPid, const std::string& scene);
/// One argument as a command line wants it (spaces, quotes, `$`, unicode survive): the Windows form (MSVCRT rules, double
/// quotes) and the POSIX form (single quotes). QuoteArg is the one of the platform being built for.
std::string QuoteArgWindows(const std::string& arg);
std::string QuoteArgPosix(const std::string& arg);
std::string QuoteArg(const std::string& arg);
std::string JoinArgs(const std::vector<std::string>& args);
/// What a plain Open starts: this launcher's editor, or the default editor (a version) for a project with no stamp.
struct OpenTarget {
    std::string version;       ///< "" = the current editor, otherwise an installed version under Versions/
    bool keepFlag = false;     ///< pass --keep-version
};
OpenTarget ChooseEditorForOpen(const std::string& projectVersion, const std::string& currentVersion,
                               const std::vector<std::string>& installed, const std::string& defaultEditor);
/// Does the editor that is open have to close before `targetVersion` can start? Editors share one single-instance lock, so a
/// second one only hands its project to the first. `runningVersion` is the version of the open editor ("" = not known: taken
/// to be `currentVersion`).
bool MustCloseEditorFirst(bool editorRunning, const std::string& runningVersion, const std::string& currentVersion,
                          const std::string& targetVersion);

// ---- the launcher's own command line and hand-off --------------------------------------------------------------------------

struct LauncherArgs {
    bool versions = false;     ///< --versions [<version>]: open the Versions page
    std::string version;       ///< the version to highlight (normalized), "" = none
    bool verify = false;       ///< --verify-files [<version>]: also check that install's files (the editor's Help > Verify Files); implies versions
    bool console = false;      ///< --console: start in console mode (launcher/ConsoleMode.hpp)
};
LauncherArgs ParseLauncherArgs(const std::vector<std::string>& args);
/// A second launcher cannot open a page in the first, so it leaves a note in this file and exits; the first one polls it.
fs::path HandoffFile();
bool WriteHandoff(const fs::path& file, const LauncherArgs& args, long long nowSeconds);
/// Read and delete the notes; true with the first "versions" one. Notes older than two minutes (a crash left them) are ignored.
bool TakeHandoff(const fs::path& file, long long nowSeconds, LauncherArgs* out);
/// A note taken with okaylink::TakeNotes that is a "versions" request, as LauncherArgs.
bool HandoffFromNote(const okaylink::Note& n, LauncherArgs* out);

// ---- words -----------------------------------------------------------------------------------------------------------------

std::string HumanSize(std::uint64_t bytes);              ///< "41.2 MB", "2.1 GB", "512 KB"
/// "v2.850.x is the long-term-support version: it only gets fixes."
std::string LtsSentence(const std::string& version);

}  // namespace okayversions
