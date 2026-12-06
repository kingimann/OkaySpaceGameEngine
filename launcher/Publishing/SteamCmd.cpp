// Publishing Manager, Steam: SteamCMD tool management, runs and diagnostics (SteamCmd.hpp). Our own code, written from Valve's
// SteamCMD wiki and SteamPipe page. Processes go through okaycli::Child (tools/okay-cli/Process.hpp); downloads go through
// LauncherFetch / LauncherExtract (SteamCmdDownload.cpp) unless a caller gives its own.
#include "SteamCmd.hpp"

#include "Process.hpp"          // tools/okay-cli: okaycli::Child, FindOnPath, Run

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace okaypub::steam {

namespace {
void NapMs(int ms) {
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000);
#endif
}
std::string EnvOr(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}
std::string Lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
std::string NowText() {
    const std::time_t t = std::time(nullptr);
    char buf[32] = {0};
    std::tm tmv{};
#if defined(_WIN32)
    gmtime_s(&tmv, &t);
#else
    gmtime_r(&t, &tmv);
#endif
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S UTC", &tmv);
    return buf;
}
}  // namespace

const char* SteamCmdFileName() {
#if defined(_WIN32)
    return "steamcmd.exe";
#else
    return "steamcmd.sh";
#endif
}

std::vector<ToolLocation> CandidateLocations(const std::string& configured, const fs::path& toolsDir) {
    std::vector<ToolLocation> out;
    if (!configured.empty()) out.push_back({configured, "your setting"});
    out.push_back({(toolsDir / "steamcmd" / SteamCmdFileName()).string(), "downloaded by the launcher"});
    const std::string onPath = okaycli::FindOnPath("steamcmd");
    if (!onPath.empty()) out.push_back({onPath, "PATH"});
#if defined(_WIN32)
    out.push_back({"C:\\steamcmd\\steamcmd.exe", "a usual install folder"});
    const std::string pf86 = EnvOr("ProgramFiles(x86)");
    if (!pf86.empty()) out.push_back({pf86 + "\\Steam\\steamcmd.exe", "a usual install folder"});
#else
    const std::string home = EnvOr("HOME");
    if (!home.empty()) {
        out.push_back({home + "/Steam/steamcmd.sh", "a usual install folder"});
        out.push_back({home + "/steamcmd/steamcmd.sh", "a usual install folder"});
    }
    out.push_back({"/usr/games/steamcmd", "a usual install folder"});
#endif
    return out;
}

ToolLocation FindSteamCmd(const std::string& configured, const fs::path& toolsDir, const std::function<bool(const std::string&)>& exists) {
    for (const ToolLocation& c : CandidateLocations(configured, toolsDir)) {
        bool ok = false;
        if (exists) ok = exists(c.path);
        else { std::error_code ec; ok = fs::is_regular_file(fs::u8path(c.path), ec); }
        if (ok) return c;
    }
    return {};
}

InstallResult InstallSteamCmd(const fs::path& toolsDir, const FetchFn& fetchIn, const ExtractFn& extractIn,
                              const std::function<void(long long, long long)>& progress, const std::function<bool()>& stop) {
    InstallResult r;
#if defined(_WIN32)
    const std::string url = kSteamCmdWindowsUrl;
    const char* archiveName = "steamcmd.zip";
#elif defined(__APPLE__)
    const std::string url = kSteamCmdMacUrl;
    const char* archiveName = "steamcmd_osx.tar.gz";
#else
    const std::string url = kSteamCmdLinuxUrl;
    const char* archiveName = "steamcmd_linux.tar.gz";
#endif
    const fs::path dir = toolsDir / "steamcmd";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) { r.error = "Could not make the folder " + dir.string() + " (" + ec.message() + ")."; return r; }
    const fs::path archive = dir / archiveName;
    const FetchFn fetch = fetchIn ? fetchIn : LauncherFetch();
    const ExtractFn extract = extractIn ? extractIn : LauncherExtract();
    const int got = fetch(url, archive, progress ? progress : [](long long, long long) {}, stop ? stop : [] { return false; });
    if (got == 2) { fs::remove(archive, ec); r.error = "The download was stopped."; return r; }
    if (got != 0 || !fs::is_regular_file(archive, ec)) {
        fs::remove(archive, ec);
        r.error = "Could not download SteamCMD from Valve (" + url + "). Check the internet connection, or install it yourself and set its path.";
        return r;
    }
    if (!extract(archive.string(), dir.string())) {
        r.error = "SteamCMD was downloaded but could not be unpacked into " + dir.string() + ".";
        return r;
    }
    fs::remove(archive, ec);
    const fs::path exe = dir / SteamCmdFileName();
    if (!fs::is_regular_file(exe, ec)) { r.error = "The download did not hold " + std::string(SteamCmdFileName()) + "."; return r; }
#if !defined(_WIN32)
    fs::permissions(exe, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::add, ec);
#endif
    r.ok = true;
    r.path = exe.string();
    return r;
}

// ---- Job -------------------------------------------------------------------------------------------------------------------
Job::Job() = default;
Job::~Job() {
    if (child_ && running_) child_->Stop();
}

void Job::Log(const std::string& text) {
    if (spec_.logFile.empty()) return;
    std::ofstream f(spec_.logFile, std::ios::binary | std::ios::app);
    f << text;
}

bool Job::Start(const RunSpec& spec, std::string& error) {
    if (running_) { error = "steamcmd is still running."; return false; }
    if (spec.argv.empty()) { error = "Nothing to run."; return false; }
    spec_ = spec;
    cancelled_ = false;
    exitCode_ = -1;
    pending_.clear();
    reader_.reset(new OutputReader(spec.secrets));
    commandLine_ = MaskedCommandLine(spec.argv, spec.secrets);
    if (!spec_.logFile.empty()) {
        std::error_code ec;
        fs::create_directories(spec_.logFile.parent_path(), ec);
        Log("== " + NowText() + "\n$ " + commandLine_ + "\n");
    }
    std::string cwd = spec.workDir;
    if (cwd.empty()) cwd = fs::u8path(spec.argv[0]).parent_path().string();
    child_.reset(new okaycli::Child());
    if (!child_->StartWithInput(spec.argv, cwd, error)) {
        Log("Could not start: " + MaskSecrets(error, spec.secrets) + "\n");
        error = MaskSecrets(error, spec.secrets);
        child_.reset();
        return false;
    }
    running_ = true;
    return true;
}

bool Job::Poll() {
    if (!running_ || !child_) return false;
    std::string out, err;
    const bool still = child_->Poll(out, err);
    if (!out.empty()) reader_->Feed(out);
    if (!err.empty()) reader_->Feed(err);
    for (std::string& l : reader_->TakeLines()) { Log(l + "\n"); pending_.push_back(std::move(l)); }
    if (!still) {
        running_ = false;
        exitCode_ = child_->ExitCode();
        reader_->Finish(exitCode_, cancelled_ || child_->Stopped());
        for (std::string& l : reader_->TakeLines()) { Log(l + "\n"); pending_.push_back(std::move(l)); }
        const Progress& p = reader_->State();
        Log(std::string("== ") + PhaseName(p.phase) + (p.buildId ? ", build " + std::to_string(p.buildId) : std::string()) +
            (p.errorText.empty() ? std::string() : ": " + p.errorText) + " (exit code " + std::to_string(exitCode_) + ")\n");
    }
    return running_;
}

void Job::Cancel() {
    if (!running_ || !child_) return;
    cancelled_ = true;
    child_->Stop();
}

bool Job::SupplyGuardCode(const std::string& code) {
    if (!running_ || !child_ || code.empty()) return false;
    spec_.secrets.push_back(code);
    reader_->AddSecret(code);   // a code steamcmd echoes back is masked too
    Log("(Steam Guard code sent)\n");
    if (!child_->WriteInput(code + "\n")) return false;
    reader_->CodeSent();
    return true;
}

bool Job::Running() const { return running_; }
const Progress& Job::State() const {
    static const Progress none;
    return reader_ ? reader_->State() : none;
}
std::vector<std::string> Job::TakeLines() {
    std::vector<std::string> out;
    out.swap(pending_);
    return out;
}

CheckResult RunCheck(const std::string& steamcmd, int timeoutMs) {
    CheckResult r;
    okaycli::Child c;
    const std::string cwd = fs::u8path(steamcmd).parent_path().string();
    if (!c.Start(CheckArgv(steamcmd), cwd, r.error)) return r;
    r.started = true;
    OutputReader reader;
    int waited = 0;
    for (;;) {
        std::string out, err;
        const bool still = c.Poll(out, err);
        reader.Feed(out);
        reader.Feed(err);
        if (!still) break;
        if (waited >= timeoutMs) { c.Stop(); while (c.Poll(out, err)) NapMs(10); r.error = "steamcmd did not finish in time."; break; }
        NapMs(50);
        waited += 50;
    }
    r.finished = !c.Stopped();
    r.exitCode = c.ExitCode();
    reader.Finish(r.exitCode, c.Stopped());
    r.lines = reader.TakeLines();
    for (const std::string& l : r.lines) {
        const std::string low = Lower(l);
        if (low.find("update complete") != std::string::npos || low.find("downloading update") != std::string::npos) r.updated = true;
        if (r.version.empty() && low.find("version") != std::string::npos) r.version = l;
    }
    return r;
}

// ---- diagnostics -------------------------------------------------------------------------------------------------
const char* CheckStateName(CheckState s) {
    switch (s) {
        case CheckState::Pass: return "OK";
        case CheckState::Warn: return "Check";
        case CheckState::Fail: return "Problem";
        case CheckState::Skipped: return "Not checked";
    }
    return "";
}

bool WildcardMatch(const std::string& pattern, const std::string& name) {
    const std::string p = Lower(pattern), n = Lower(name);
    std::size_t pi = 0, ni = 0, star = std::string::npos, mark = 0;
    while (ni < n.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == n[ni])) { ++pi; ++ni; }
        else if (pi < p.size() && p[pi] == '*') { star = pi++; mark = ni; }
        else if (star != std::string::npos) { pi = star + 1; ni = ++mark; }
        else return false;
    }
    while (pi < p.size() && p[pi] == '*') ++pi;
    return pi == p.size();
}

FolderSize MeasureContent(const std::string& folder, const std::vector<std::string>& exclusions) {
    FolderSize s;
    std::error_code ec;
    const fs::path root = fs::u8path(folder);
    if (!fs::is_directory(root, ec)) return s;
    s.exists = true;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::string name = it->path().filename().string();
        bool skip = false;
        for (const std::string& x : exclusions) if (WildcardMatch(x, name)) { skip = true; break; }
        if (skip) continue;
        ++s.files;
        s.bytes += (std::uint64_t)it->file_size(ec);
    }
    return s;
}

std::vector<Diagnostic> RunDiagnostics(const DiagnosticsInput& in) {
    std::vector<Diagnostic> out;
    // 1. the tool
    Diagnostic tool{"tool", "SteamCMD found", CheckState::Fail, "", ""};
    if (!in.tool.path.empty()) { tool.state = CheckState::Pass; tool.result = in.tool.path + " (" + in.tool.source + ")"; }
    else {
        tool.result = "steamcmd was not found in your setting, the launcher's tools folder, PATH or the usual folders.";
        tool.fix = "Click \"Download SteamCMD\" (it comes from Valve), or install it and set its path.";
    }
    out.push_back(tool);
    // 2. it runs
    Diagnostic runs{"runs", "SteamCMD starts", CheckState::Skipped, "Not checked yet.", "Click \"Check SteamCMD\"."};
    if (in.tool.path.empty()) { runs.result = "No steamcmd to start."; runs.fix = ""; }
    else if (in.run) {
        if (!in.run->started) { runs.state = CheckState::Fail; runs.result = "It did not start: " + in.run->error; runs.fix = "Check the path, or download SteamCMD again."; }
        else if (!in.run->finished) { runs.state = CheckState::Warn; runs.result = "It was still running at the time limit (the first start updates itself and can take minutes)."; runs.fix = "Check again in a minute."; }
        else if (in.run->exitCode == 0 || in.run->exitCode == 7) {   // 7: steamcmd's exit code after it updated itself (unverified)
            runs.state = CheckState::Pass;
            runs.result = std::string(in.run->updated ? "It updated itself and quit normally." : "It started and quit normally.") +
                          (in.run->version.empty() ? std::string() : " " + in.run->version);
            runs.fix = "";
        } else { runs.state = CheckState::Fail; runs.result = "It quit with exit code " + std::to_string(in.run->exitCode) + "."; runs.fix = "Read the check's output; download SteamCMD again if it is damaged."; }
    }
    out.push_back(runs);
    // 3. a saved sign-in (steamcmd keeps it in config/config.vdf next to itself)
    Diagnostic login{"login_cache", "Saved Steam sign-in", CheckState::Skipped, "", ""};
    if (!in.tool.path.empty()) {
        std::error_code ec;
        const fs::path cfg = fs::u8path(in.tool.path).parent_path() / "config" / "config.vdf";
        if (fs::is_regular_file(cfg, ec)) {
            login.state = CheckState::Pass;
            login.result = "steamcmd has a saved sign-in file (config/config.vdf), so it may sign in without the password. Whether it is still valid shows on the next upload.";
        } else {
            login.state = CheckState::Warn;
            login.result = "No saved sign-in yet.";
            login.fix = "The first upload needs the build account's password and a Steam Guard code; after that steamcmd remembers this PC.";
        }
    }
    out.push_back(login);
    // 4. the app on Steam
    Diagnostic app{"app_reachable", "App reachable on Steam", CheckState::Skipped, "Not checked (needs the publisher Web API key).", ""};
    if (in.product && in.product->steam.appId == 0) { app.state = CheckState::Fail; app.result = "No app id is set."; app.fix = "Type the app id from Steamworks."; }
    else if (in.appReachableHttpStatus == 200) { app.state = CheckState::Pass; app.result = "Steam answered for app " + std::to_string(in.product ? in.product->steam.appId : 0) + "."; }
    else if (in.appReachableHttpStatus != 0) {
        app.state = CheckState::Fail;
        app.result = in.appReachableError.empty() ? "Steam answered with HTTP " + std::to_string(in.appReachableHttpStatus) + "." : in.appReachableError;
        app.fix = "Check the app id and that the key's group holds this app (Steamworks > Users & Permissions > Manage Groups).";
    }
    out.push_back(app);
    // 5. content folders
    Diagnostic content{"content", "Content folders", CheckState::Skipped, "", ""};
    std::uint64_t total = 0;
    if (in.product) {
        if (in.product->steam.depots.empty()) { content.state = CheckState::Fail; content.result = "No depots are set."; content.fix = "Add a depot with its content folder."; }
        else {
            content.state = CheckState::Pass;
            for (const SteamDepot& d : in.product->steam.depots) {
                const FolderSize fsz = MeasureContent(d.contentRoot, d.exclusions);
                std::string line = "Depot " + std::to_string(d.depotId) + ": ";
                if (!fsz.exists) { content.state = CheckState::Fail; line += "the folder " + d.contentRoot + " does not exist."; content.fix = "Export the game (or pick the right folder) first."; }
                else if (fsz.files == 0) { content.state = CheckState::Fail; line += "the folder is empty (after the exclusions)."; content.fix = "Export the game into it first; an empty depot fails with status 6."; }
                else line += std::to_string(fsz.files) + " files, " + std::to_string(fsz.bytes / (1024 * 1024)) + " MB.";
                total += fsz.bytes;
                content.result += (content.result.empty() ? "" : " ") + line;
            }
        }
    }
    out.push_back(content);
    // 6. disk space for the build output (chunk caches and manifests)
    Diagnostic disk{"disk", "Free disk space", CheckState::Skipped, "", ""};
    if (!in.buildOutputDir.empty()) {
        fs::path probe = in.buildOutputDir;
        std::error_code ec;
        while (!probe.empty() && !fs::exists(probe, ec) && probe.has_parent_path() && probe.parent_path() != probe) probe = probe.parent_path();
        std::uint64_t freeB = 0;
        if (in.freeBytes) freeB = in.freeBytes(probe);
        else { const fs::space_info si = fs::space(probe, ec); if (!ec) freeB = si.available; }
        const std::uint64_t need = in.needFreeBytes ? in.needFreeBytes : total * 2;
        disk.result = std::to_string(freeB / (1024 * 1024)) + " MB free at " + probe.string() + ".";
        if (need == 0 || freeB >= need) disk.state = CheckState::Pass;
        else { disk.state = CheckState::Warn; disk.fix = "SteamPipe keeps build output beside the scripts; free at least " + std::to_string(need / (1024 * 1024)) + " MB."; }
    }
    out.push_back(disk);
    return out;
}

}  // namespace okaypub::steam
