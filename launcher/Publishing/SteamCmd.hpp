#pragma once
// Publishing Manager, Steam: finding, downloading and running SteamCMD, Valve's command-line uploader (CLAUDE.md rule 24f:
// it is run as an outside program, downloaded from Valve only when the admin asks, and never shipped).
//
// The job runs steamcmd through okay's one process starter (okaycli::Child, tools/okay-cli/Process.hpp): an argument list,
// never a shell string. Poll() is called once a frame (no thread, no <mutex>: CLAUDE.md rule 21a). The password goes only
// into the program's argument list; every log line and the logged command line are masked.
//
// Written from Valve's SteamCMD wiki (download addresses, "+quit", the first start updating itself, config.vdf keeping the
// sign-in) and the SteamPipe page; our own code.
#include "PublishingModel.hpp"
#include "SteamPipe.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okaycli { class Child; }

namespace okaypub::steam {

/// Valve's download of SteamCMD for Windows (Valve Developer Community wiki, "SteamCMD"; confirmed by search 2026-12-06).
inline constexpr const char* kSteamCmdWindowsUrl = "https://steamcdn-a.akamaihd.net/client/installer/steamcmd.zip";
/// The Linux and macOS downloads: same host and file names as the wiki gives; the exact paths are unverified.
inline constexpr const char* kSteamCmdLinuxUrl = "https://steamcdn-a.akamaihd.net/client/installer/steamcmd_linux.tar.gz";
inline constexpr const char* kSteamCmdMacUrl = "https://steamcdn-a.akamaihd.net/client/installer/steamcmd_osx.tar.gz";

/// The program's file name on this system: "steamcmd.exe" on Windows, "steamcmd.sh" elsewhere (Valve's archive holds a script).
const char* SteamCmdFileName();

struct ToolLocation {
    std::string path;      ///< "" = not found
    std::string source;    ///< "your setting", "downloaded by the launcher", "PATH", "a usual install folder"
};

/// The places looked at, in order: the configured path, `toolsDir`/steamcmd/<file>, PATH, then the usual folders
/// (C:\steamcmd, %ProgramFiles(x86)%\Steam, ~/Steam, ~/steamcmd, /usr/games/steamcmd).
std::vector<ToolLocation> CandidateLocations(const std::string& configured, const fs::path& toolsDir);
/// The first candidate that is a file. `exists` replaces the file check in tests (nullptr = the file system).
ToolLocation FindSteamCmd(const std::string& configured, const fs::path& toolsDir,
                          const std::function<bool(const std::string&)>& exists = nullptr);

/// How a file is fetched: the same shape as okaydl::Fetch (shared/DownloadQueue.hpp): 0 done, 1 failed, 2 stopped.
using FetchFn = std::function<int(const std::string& url, const fs::path& dest,
                                  const std::function<void(long long, long long)>& progress, const std::function<bool()>& stop)>;
/// How an archive is unpacked: okaydl::ExtractZip's shape (tar handles .zip and .tar.gz).
using ExtractFn = std::function<bool(const std::string& archive, const std::string& destDir)>;

struct InstallResult {
    bool ok = false;
    std::string path;      ///< the steamcmd program when ok
    std::string error;     ///< plain words
};
/// The launcher's own fetch and unpack: okaydl::DefaultFetch (the engine's HTTP client) and okaydl::ExtractZip
/// (shared/DownloadQueue.hpp). In SteamCmdDownload.cpp, so the rest of the Publishing Manager builds without them.
FetchFn LauncherFetch();
ExtractFn LauncherExtract();
/// Download SteamCMD from Valve into `toolsDir`/steamcmd and unpack it. Only when the admin asked (rule 24f).
/// `fetch` / `extract` nullptr = LauncherFetch / LauncherExtract.
InstallResult InstallSteamCmd(const fs::path& toolsDir, const FetchFn& fetch, const ExtractFn& extract,
                              const std::function<void(long long, long long)>& progress = nullptr,
                              const std::function<bool()>& stop = nullptr);

// ---- a running steamcmd ---------------------------------------------------------------------------------------------
struct RunSpec {
    std::vector<std::string> argv;       ///< UploadArgv / CheckArgv
    std::string workDir;                 ///< "" = the steamcmd folder
    std::vector<std::string> secrets;    ///< masked in every line and in the logged command line (the password, a code)
    fs::path logFile;                    ///< "" = no log; else the full masked output goes here
    /// Typed into steamcmd's "password:" prompt through its standard input (once), when it asks. "" = never.
    std::string promptPassword;
};

/// One steamcmd run. Start, then Poll() once a frame until it returns false. Not copyable.
class Job {
public:
    Job();
    ~Job();   ///< a run still going is stopped
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;

    /// False with a plain reason when steamcmd could not start.
    bool Start(const RunSpec& spec, std::string& error);
    /// Read what steamcmd printed. True while it runs.
    bool Poll();
    /// Stop it now (and what it started). Poll then reports Cancelled.
    void Cancel();
    /// Answer the Steam Guard prompt (Phase::WaitingForGuardCode) through steamcmd's standard input. False when steamcmd no
    /// longer reads it; then run again with LoginInfo::guardCode set (+set_steam_guard_code). The code is masked in the log.
    bool SupplyGuardCode(const std::string& code);
    bool Running() const;
    const Progress& State() const;
    /// The masked lines read since the last call (for the UI's log view).
    std::vector<std::string> TakeLines();
    /// The masked command line as logged.
    const std::string& CommandLine() const { return commandLine_; }
    int ExitCode() const { return exitCode_; }

private:
    void Log(const std::string& text);
    std::unique_ptr<okaycli::Child> child_;
    std::unique_ptr<OutputReader> reader_;
    RunSpec spec_;
    std::string commandLine_;
    std::vector<std::string> pending_;
    bool running_ = false, cancelled_ = false, passwordSent_ = false;
    int exitCode_ = -1;
};

/// Run `argv` to the end (or `timeoutMs`), for the diagnostics' "does it start" check. Blocks: call it from a worker.
struct CheckResult {
    bool started = false;
    bool finished = false;   ///< false: still running at the time limit (stopped)
    int exitCode = -1;
    bool updated = false;    ///< it printed that it updated itself
    std::string version;     ///< a version line it printed, when there was one ("" = none seen)
    std::string error;
    std::vector<std::string> lines;
};
CheckResult RunCheck(const std::string& steamcmd, int timeoutMs);

// ---- diagnostics ------------------------------------------------------------------------------------------------------
enum class CheckState { Pass, Warn, Fail, Skipped };
const char* CheckStateName(CheckState s);   ///< "OK", "Check", "Problem", "Not checked"

struct Diagnostic {
    std::string id;          ///< "tool", "runs", "login_cache", "app_reachable", "content", "disk"
    std::string title;
    CheckState state = CheckState::Skipped;
    std::string result;      ///< what was found
    std::string fix;         ///< what to do ("" when nothing)
};

struct DiagnosticsInput {
    const Product* product = nullptr;
    ToolLocation tool;                         ///< from FindSteamCmd
    const CheckResult* run = nullptr;          ///< RunCheck's result, nullptr = not run yet
    int appReachableHttpStatus = 0;            ///< from a Web API GetAppBuilds call: 200 ok, 403 refused, 0 = not tried
    std::string appReachableError;             ///< its plain error, if any
    fs::path buildOutputDir;                   ///< where the scripts and the build output go (disk space is measured here)
    std::uint64_t needFreeBytes = 0;           ///< 0 = twice the content size
    /// Free bytes at a folder (tests replace it; nullptr = std::filesystem::space).
    std::function<std::uint64_t(const fs::path&)> freeBytes;
};
/// Every check, in a fixed order, with plain results and fixes.
std::vector<Diagnostic> RunDiagnostics(const DiagnosticsInput& in);

struct FolderSize { std::uint64_t bytes = 0; std::uint64_t files = 0; bool exists = false; };
/// Size and file count of a folder, leaving out files that match `exclusions` ("*.pdb" style, on file names).
FolderSize MeasureContent(const std::string& folder, const std::vector<std::string>& exclusions);
/// A "*"/"?" pattern match on a file name, case-insensitive (SteamPipe wildcards).
bool WildcardMatch(const std::string& pattern, const std::string& name);

}  // namespace okaypub::steam
