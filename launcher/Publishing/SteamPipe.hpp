#pragma once
// Publishing Manager, Steam: the SteamPipe build scripts, the steamcmd command line, and the reader of steamcmd's output.
//
// The VDF writing was brought over from the Store Kit (origin/claude2/archive c691622b2, engine/src/Platform/StoreExport.cpp:
// SteamAppBuildVdf, SteamDepotBuildVdf and its VdfText escape) and extended: several depots, each with its own content folder
// and exclusions, Preview, a refused SetLive for the default branch, and a build output folder of its own.
//
// Written from Valve's SteamPipe documentation (partner.steamgames.com/doc/sdk/uploading): the AppBuild keys AppID, Desc,
// ContentRoot (relative to the script), BuildOutput, Preview, SetLive (a beta branch only; "the default branch cannot be set
// live automatically"), Depots; the DepotBuild keys DepotID, FileMapping (LocalPath, DepotPath, Recursive), FileExclusion;
// and the command "steamcmd +login <account> <password> +run_app_build <file> +quit". The error texts ("status = 6",
// "Failed to get application info", "Account Login Denied") are from the same pages and Valve's SteamCMD wiki. The success
// line and the progress lines are from memory: they are marked unverified in KnownLines() and in the design note.
// No <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingModel.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okaypub::steam {

// ---- build scripts ------------------------------------------------------------------------------------------------
struct ScriptOptions {
    std::string description;      ///< shown on the Steamworks Builds page ("" = "<name> <version>")
    std::string setLiveBranch;    ///< a beta branch to set live after the upload ("" = upload only). "default" is refused.
    bool preview = false;         ///< Preview "1": build without uploading
};

struct ScriptFile {
    std::string name;             ///< "app_build_1172560.vdf"
    std::string text;
};

struct Scripts {
    ScriptFile app;
    std::vector<ScriptFile> depots;
};

/// "" when `branch` may be set live by an upload; otherwise why not, in plain words (the default branch, a bad name).
std::string SetLiveRefusal(const std::string& branch);

/// Text inside a VDF "..." value: a double quote becomes ', line breaks and tabs become spaces (from the Store Kit).
std::string VdfText(const std::string& s);

/// `contentRoot` as the build script writes it: relative to `scriptDir` when it can be, else absolute, with this
/// system's separators and a trailing separator.
std::string ScriptPath(const fs::path& scriptDir, const std::string& contentRoot);

/// The app_build and depot_build texts for `p`'s Steam settings. False with plain errors when the product cannot be
/// uploaded as set up (no app id, no depots, a refused SetLive branch, a depot with no content folder).
bool MakeScripts(const Product& p, const ScriptOptions& o, const fs::path& scriptDir, Scripts& out, std::vector<std::string>& errors);
/// Write them into `scriptDir` (made when missing). False with a reason. Returns the app build file's path in `appFile`.
bool WriteScripts(const Scripts& s, const fs::path& scriptDir, fs::path& appFile, std::string& error);

// ---- the steamcmd command line ------------------------------------------------------------------------------------
struct LoginInfo {
    std::string account;          ///< the build account's name
    std::string password;         ///< "" = use steamcmd's saved sign-in (config.vdf)
    std::string guardCode;        ///< "" = none; else passed first as +set_steam_guard_code <code>
    /// How the password reaches steamcmd. false (the default): `+login <account>` alone, and the password is typed into
    /// steamcmd's own "password:" prompt through its standard input, so it never sits in the program's argument list where
    /// other programs on the PC could read it. true: Valve's documented form `+login <account> <password>` (the fallback switch,
    /// for a steamcmd that does not read its prompt from a pipe). That steamcmd reads the prompt from a pipe is unverified.
    bool passwordInArguments = false;
};

/// argv for an upload: {steamcmd, [+set_steam_guard_code, code,] +login, account, [password,] +run_app_build, file, +quit}.
/// The password is in the list only with LoginInfo::passwordInArguments.
std::vector<std::string> UploadArgv(const std::string& steamcmd, const LoginInfo& login, const std::string& appBuildFile);
/// argv that only starts steamcmd and quits (its first start updates itself): {steamcmd, +quit}.
std::vector<std::string> CheckArgv(const std::string& steamcmd);
/// The command line for a log: every word that equals one of `secrets` (and the word after +set_steam_guard_code) is
/// shown as ********. Words with spaces are quoted.
std::string MaskedCommandLine(const std::vector<std::string>& argv, const std::vector<std::string>& secrets);
/// `text` with every occurrence of each non-empty secret replaced by ********.
std::string MaskSecrets(std::string text, const std::vector<std::string>& secrets);

// ---- reading steamcmd's output ------------------------------------------------------------------------------------
enum class Phase {
    Starting,
    Updating,            ///< steamcmd updating itself (first start)
    LoggingIn,
    WaitingForGuardCode, ///< it asked for a Steam Guard code: give it with UploadJob::SupplyGuardCode
    Building,            ///< reading the scripts, building a depot
    Scanning,            ///< scanning the content folder
    Uploading,
    Succeeded,
    Failed,
    Cancelled,
};
const char* PhaseName(Phase p);   ///< "Signing in", "Uploading", ...

struct Progress {
    Phase phase = Phase::Starting;
    double percent = -1;           ///< the last percent steamcmd printed (-1 = none yet)
    std::uint64_t bytesDone = 0;   ///< the last byte count it printed (0 = none)
    double bytesPerSecond = 0;     ///< the last speed it printed (0 = none)
    std::uint64_t buildId = 0;     ///< the build id from the success line (0 = not seen)
    std::string errorId;           ///< a KnownError id ("status6", "no_app_info", "bad_password", ...), "" = none
    std::string errorText;         ///< plain words
    std::string fixText;           ///< what to do about it
    std::string lastLine;          ///< the last non-empty line, masked
    int lines = 0;
};

struct KnownError {
    const char* id;
    const char* match;             ///< text looked for in a line (case-insensitive)
    const char* message;
    const char* fix;
    bool unverified;               ///< the matched text is from memory, not from Valve's pages
};
const std::vector<KnownError>& KnownErrors();

/// Reads steamcmd's output a piece at a time (pieces may split lines; "\r" and "\n" both end a line).
class OutputReader {
public:
    /// Lines are masked with these secrets before they are kept or handed on.
    explicit OutputReader(std::vector<std::string> secrets = {}) : secrets_(std::move(secrets)) {}
    void Feed(const std::string& bytes);
    /// The program ended: `exitCode` (-1 = unknown), `cancelled` when the admin stopped it. Sets Succeeded / Failed / Cancelled.
    void Finish(int exitCode, bool cancelled);
    /// Mask this too from now on (a Steam Guard code typed during the run).
    void AddSecret(const std::string& s) { if (!s.empty()) secrets_.push_back(s); }
    /// steamcmd printed its password prompt (text from memory, unverified: "password:" on the line being written).
    bool PasswordPrompted() const { return passwordPrompt_; }
    /// The password was typed in: wait for the next prompt.
    void PasswordSent() { passwordPrompt_ = false; partial_.clear(); }
    /// The Steam Guard code was sent: back to signing in.
    void CodeSent() { if (p_.phase == Phase::WaitingForGuardCode) p_.phase = Phase::LoggingIn; partial_.clear(); }
    const Progress& State() const { return p_; }
    /// The complete, masked lines read since the last call.
    std::vector<std::string> TakeLines();
    /// Read one whole line (also used by Feed). Public for tests.
    void Line(const std::string& rawLine);

private:
    std::vector<std::string> secrets_;
    std::string partial_;
    std::vector<std::string> fresh_;
    Progress p_;
    bool passwordPrompt_ = false;
    bool sawSuccess_ = false;
    bool sawFailure_ = false;
};

/// Number helpers used by the reader (public for tests): "12.5 MB" -> bytes; "1.2 MB/s" -> bytes per second.
bool ParseByteAmount(const std::string& text, std::uint64_t& bytes);
bool ParseSpeed(const std::string& text, double& bytesPerSecond);

}  // namespace okaypub::steam
