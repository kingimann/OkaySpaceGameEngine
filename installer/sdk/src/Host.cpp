// The real system for the providers, opening the vendor's page, and the saved choice of targets (Host.hpp). The Windows
// parts were compiled with MinGW and run under Wine only: UNVERIFIED on a real Windows PC.
#include "okayinstall/sdk/Host.hpp"

#include <cstdlib>
#include <system_error>

#include "XboxSdkProbe.hpp"   // okay::xbox::RealFs, ProbeThisPc (vswhere with a 5 second limit and a cache), reused
#include "okayinstall/Durable.hpp"
#include "okayinstall/win/Registry.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>   // ShellExecuteW

#include "okayinstall/win/WinText.hpp"
#else
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace okayinstall::sdk {

HostView::HostView() = default;
HostView::~HostView() = default;

namespace {

std::string EnvUtf8(const char* name) {
#ifdef _WIN32
    const std::wstring w = win::detail::Wide(name);
    const DWORD n = GetEnvironmentVariableW(w.c_str(), nullptr, 0);
    if (n == 0) return "";
    std::wstring buf(n, L'\0');
    const DWORD got = GetEnvironmentVariableW(w.c_str(), &buf[0], n);
    if (got == 0 || got >= n) return "";
    buf.resize(got);
    return win::detail::Utf8(buf);
#else
    const char* v = std::getenv(name);
    return v ? v : "";
#endif
}

}  // namespace

std::unique_ptr<HostView> MakeHostView(const std::filesystem::path& userData) {
    std::unique_ptr<HostView> h(new HostView());
    SystemView& v = h->view;
    v.fs = okay::xbox::RealFs();
    v.fileExists = [](const std::string& p) {
        std::error_code ec;
        return std::filesystem::is_regular_file(std::filesystem::u8path(p), ec);
    };
    v.readFile = [](const std::string& p) {
        std::string out, err;
        if (!ReadSmallFile(std::filesystem::u8path(p), out, 256 * 1024, err)) return std::string();
        return out;
    };
    v.pathEnv = EnvUtf8("PATH");
    for (const char* name : {"EMSDK", "GameDK", "ProgramFiles(x86)", "ProgramFiles", "ProgramW6432"}) {
        const std::string val = EnvUtf8(name);
        if (!val.empty()) v.env[name] = val;
    }
    v.userData = CleanPath(userData.u8string());
#ifdef _WIN32
    v.pathSep = ';';
    h->registry = win::MakeHostRegistry();
    v.registry = h->registry.get();
    const okay::xbox::SdkInputs in = okay::xbox::ProbeThisPc(false);
    v.programFilesX86 = in.programFilesX86;
    v.vswhereFound = in.vswhereFound;
    v.vsInstalls = in.installs;
    v.vswhereProblem = in.probeNote;
#else
    v.pathSep = ':';
    v.vswhereFound = false;   // vswhere and the registry exist only on Windows
#endif
    return h;
}

bool OpenInBrowser(const std::string& url, std::string& err) {
    if (!IsOpenableUrl(url)) { err = "only https:// pages are opened"; return false; }
#ifdef _WIN32
    const std::wstring w = win::detail::Wide(url);
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(r) <= 32) { err = "Windows could not open the browser"; return false; }
    return true;
#else
    // xdg-open with the address as its one argument (no shell). We wait for xdg-open itself, which returns once the browser
    // was asked to open the page.
    pid_t pid = 0;
    char prog[] = "xdg-open";
    std::string arg = url;
    char* argv[] = {prog, &arg[0], nullptr};
    if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) != 0) { err = "xdg-open could not be started"; return false; }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) { err = "xdg-open could not open the page"; return false; }
    return true;
#endif
}

std::filesystem::path TargetsFilePath(const std::filesystem::path& userData) { return userData / "OkayInstaller" / "dev_targets.json"; }

unsigned LoadTargets(const std::filesystem::path& userData) {
    std::string text, err;
    unsigned t = kDefaultTargets;
    if (!ReadSmallFile(TargetsFilePath(userData), text, 64 * 1024, err)) return kDefaultTargets;
    if (!ParseTargetsFile(text, t)) return kDefaultTargets;
    return t;
}

bool SaveTargets(const std::filesystem::path& userData, unsigned targets, std::string& err) {
    return WriteDurable(TargetsFilePath(userData), WriteTargetsFile(targets), err);
}

}  // namespace okayinstall::sdk
