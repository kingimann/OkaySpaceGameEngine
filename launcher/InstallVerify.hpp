#pragma once
// "Verify files" (owner, 2026-11-29: "for launcher and editor can you add verify files"): check every installed file of the launcher's
// install and of each editor version under Versions/, report what is missing or changed, and repair only those files from the same
// version's release. Like a game store's "verify integrity of game files".
//
// No UI, no network here: downloads come through an injected function, so the tests use a fake install folder and a fake server
// (tests/test_install_verify.cpp). The Versions page (launcher/VerifyFilesUI.cpp) runs it on a worker thread.
//
// What is checked against what:
//  * The launcher's install folder: the per-file list of the release, install-manifest.json (scripts/install_manifest.py writes it in
//    release.yml, publish-supabase.sh publishes it in v<version>/ and puts its size and SHA-256 in versions.json, so it is covered by the
//    signed index like the programs are). Every file of the release zip: the launcher, the editor and the programs in Tools/, the examples,
//    the starter assets.
//  * A version without that list (older releases, test builds): only the programs, from versions.json ("full check not available").
//  * An editor version under Versions/<v>/: its programs, from versions.json. That folder holds nothing else, so this is its full check.
//
// Rules the code keeps (and the tests check):
//  * Only files the list names are ever written. A list entry that points at user data (Versions/, Games/, Projects/, saves, settings and
//    logs: IsUserData) is ignored, and every path must stay inside the install folder (okayofficial::SafeRelPath / ResolveInside).
//  * Files the list does not name are only listed ("extra"), never deleted. The one exception is our own leftovers: a "<file>.verify-new"
//    a crashed repair left behind.
//  * A repair downloads each bad file to "<file>.verify-new", checks its size and SHA-256 against the list, and only then swaps it in
//    (okay::restart::SwapFile: the old file is moved aside first and put back if the swap fails). A download that does not match is
//    deleted and the installed file is left as it was.
//  * Scanning and repairing can be cancelled between (and during) files; what was already repaired stays repaired and is correct.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "VersionsManager.hpp"

namespace okayverify {
namespace fs = std::filesystem;

/// The per-file list's name, in the version's folder on the server and in versions.json.
inline constexpr const char* kManifestName = "install-manifest.json";
inline constexpr int kManifestSchema = 1;
/// The suffix a repair downloads to (and the only extra file a scan deletes: a leftover of a repair that did not finish).
inline constexpr const char* kStageSuffix = ".verify-new";
/// The suffix a replaced file is moved to before the swap (removed after it, unless it is the running launcher).
inline constexpr const char* kBackupSuffix = ".verify-old";

struct ExpectedFile {
    std::string path;                  ///< relative to the install folder, forward slashes ("Tools/OkayEngine.exe")
    std::uint64_t size = 0;
    std::string sha256;                ///< 64 lowercase hex digits
    std::string source;                ///< its name in the version's folder on the server ("OkayEngine.exe"); "" = it comes out of the release zip
    std::string part;                  ///< "launcher" or "editor" (Tools/)
};

struct Expected {
    std::string version;               ///< normalized
    bool full = false;                 ///< every file of the install is listed (false: only the programs, from versions.json)
    std::string package;               ///< the release zip's name in the version's folder ("" = none: files without a source cannot be repaired)
    std::string packageRoot;           ///< the folder inside the zip that holds the install ("OkaySpace-windows-v2.905.0/"), may be ""
    std::vector<ExpectedFile> files;
    std::string note;                  ///< one plain sentence when the check is not complete ("" = nothing to say)
    int ignored = 0;                   ///< list entries left out because they point at user data
};

/// User data that a verify never reads as "extra" and a repair never writes: the editor versions (they have their own check), the official
/// game, projects, saves, settings and logs. `rel` is relative to the install folder, forward slashes.
bool IsUserData(std::string_view rel);

/// Read install-manifest.json (untrusted until its SHA-256 matched versions.json; even then every path is checked). False with a plain
/// reason for anything malformed. `full` is true on success.
bool ParseManifest(std::string_view text, Expected& out, std::string& err);

/// The programs of a versions.json entry, for an install that has no per-file list. `place(name)` says where the program named `name`
/// (as in versions.json) lives, relative to the install folder ("" = leave it out). The per-file list itself is never one of them.
Expected FromIndexEntry(const okayversions::Entry& entry, const std::function<std::string(const std::string& name)>& place);
/// Where the launcher's install keeps a program: OkaySpace.exe beside the launcher; the others in Tools/ (or beside the launcher when an
/// old install has them there), "Tools/<name>" when it is not there at all.
std::string MainInstallPlace(const fs::path& root, const std::string& name);
/// An editor version under Versions/<v>/: Tools/<its name on disk> for each program Install puts there; "" for the launcher.
std::string SideBySidePlace(const std::string& name);

/// Every program versions.json lists for this version must have the same size and SHA-256 in the per-file list. "" = they agree.
std::string CheckAgainstIndex(const Expected& manifest, const okayversions::Entry& entry);

/// What to check an install against. `sideBySide`: an editor version under Versions/<v>/ (its programs from versions.json: complete for that
/// folder). Otherwise the launcher's install folder `root`: the per-file list when `manifestText` holds it (already checked against the
/// SHA-256 versions.json lists for it), else the programs from versions.json with a note saying why the check is not complete.
/// `manifestProblem` is why the list could not be had ("" = this version was published without one).
Expected ChooseExpected(const okayversions::Entry& entry, bool sideBySide, const fs::path& root, const std::string* manifestText,
                        const std::string& manifestProblem);
/// The address of `file` of `version`: <bucket>[dev/]<bucketPath with the names filled in>. A test build (four numbers) is under dev/.
/// "" when there is no bucket or the result is not an address the updater may fetch.
std::string FileUrl(const std::string& bucketBase, const std::string& bucketPath, const std::string& version, const std::string& file);

// ---- scanning ---------------------------------------------------------------------------------------------------------------------

enum class State { Ok, Missing, Changed, Unreadable };
const char* StateWord(State s);       ///< "OK", "missing", "changed", "could not be read"

struct FileCheck {
    std::size_t index = 0;             ///< into Expected::files
    State state = State::Ok;
    std::string detail;                ///< plain words ("12 KB, expected 14 KB")
};

struct ScanProgress {
    std::size_t index = 0, count = 0;
    std::uint64_t doneBytes = 0, totalBytes = 0;
    std::string path;
};

/// The SHA-256 of a file in pieces. `cancelled` is asked between pieces. False when the file cannot be read (or it was cancelled).
using HashFn = std::function<bool(const fs::path& file, std::string& sha256, const std::function<bool()>& cancelled,
                                  const std::function<void(std::uint64_t)>& onBytes)>;
bool HashFile(const fs::path& file, std::string& sha256, const std::function<bool()>& cancelled,
              const std::function<void(std::uint64_t)>& onBytes);

struct ScanIO {
    std::function<bool()> cancelled;
    std::function<void(const ScanProgress&)> progress;
    HashFn hash;                       ///< default HashFile (tests make one file unreadable)
};

struct Report {
    std::string version;
    bool full = false;
    bool cancelled = false;
    std::size_t checked = 0, ok = 0;   ///< files looked at, files that are fine
    std::vector<FileCheck> bad;        ///< missing, changed or unreadable, in list order
    std::vector<std::string> extra;    ///< files beside the listed ones that the list does not name: only listed, never touched
    std::vector<std::string> leftovers;///< our own "<file>.verify-new" from a repair that did not finish: removed
    std::uint64_t bytes = 0;           ///< bytes hashed
    std::string note;                  ///< Expected::note
};

/// Check every file of `expected` under `root`. Extra files are looked for only in folders that hold listed files (never in user data),
/// and never deleted.
Report Scan(const fs::path& root, const Expected& expected, const ScanIO& io = {});

// ---- repairing ----------------------------------------------------------------------------------------------------------------------

struct RepairProgress {
    std::size_t index = 0, count = 0;  ///< the bad file being repaired
    std::string path;
    std::uint64_t fileBytes = 0, fileTotal = 0;
};

/// Download the published copy of `file` to `dest` (a "<file>.verify-new" beside it). False with a plain reason.
using FetchFn = std::function<bool(const ExpectedFile& file, const fs::path& dest, std::string& error)>;

struct RepairIO {
    FetchFn fetch;
    std::function<bool()> cancelled;
    std::function<void(const RepairProgress&)> progress;
    /// True when this file belongs to a program that is running (the editor): it is skipped with "close it first".
    std::function<bool(const ExpectedFile&)> inUse;
    /// Where the installed copy is moved before the swap (default "<file>.verify-old", deleted after it).
    std::function<fs::path(const fs::path& file)> backupFor;
    /// Keep that copy after the swap (the running launcher: Windows cannot delete it until it exits; the restart cleans it up).
    std::function<bool(const fs::path& file)> keepBackup;
};

struct RepairResult {
    std::vector<std::string> repaired;                          ///< paths
    std::vector<std::pair<std::string, std::string>> failed;    ///< path, plain reason
    bool cancelled = false;
    std::size_t notTried = 0;                                   ///< bad files left after a cancel
    bool ok() const { return failed.empty() && !cancelled && notTried == 0; }
};

/// Repair the bad files of `report` (missing, changed or unreadable). Only those files are written.
RepairResult Repair(const fs::path& root, const Expected& expected, const Report& report, const RepairIO& io);

// ---- the release zip --------------------------------------------------------------------------------------------------------------

/// Open the release zip (`zipBytes`, read whole) and take `entry` out of it ("<packageRoot><path>"). False with a reason. Uses the engine's
/// own zip reader (engine/src/Render/ZipLite.hpp) and deflate decoder; the result is checked against the list by Repair, not here.
bool ExtractFromZip(const std::string& zipBytes, const std::string& entry, std::string& out, std::string& error);

// ---- words --------------------------------------------------------------------------------------------------------------------------

/// "All 214 files OK." / "3 of 214 files are missing or damaged." (+ the extras, + "full check not available").
std::string ScanSummary(const Report& r);
/// "3 files were damaged and have been repaired." / "2 of 3 damaged files were repaired; 1 could not be: ...".
std::string RepairSummary(const Report& r, const RepairResult& rr);
/// One line per bad file for the log and the page: "Tools/OkayEngine.exe: changed (12.0 MB, expected 41.2 MB)".
std::vector<std::string> DetailLines(const Expected& e, const Report& r, std::size_t max = 50);

}  // namespace okayverify
