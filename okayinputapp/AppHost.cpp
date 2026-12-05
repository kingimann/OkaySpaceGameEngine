// OkayInput.exe's operating-system parts (AppHost.hpp). Our own code.
#include "AppHost.hpp"
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <wtsapi32.h>
#include "../okayinput/os/win32/Win32VirtualOutput.hpp"
#else
#include <cerrno>
#include <csignal>
#include <unistd.h>
#include <sys/types.h>
#endif

namespace okay::inputapp {

namespace fs = std::filesystem;

namespace {

/// Appends the watchdog's lines next to the held file (watchdog.log), so what it did can be read afterwards.
void AppendLog(const std::string& heldFile, const std::string& line) {
    const fs::path p = fs::u8path(heldFile).parent_path() / "watchdog.log";
    std::ofstream f(p, std::ios::app);
    if (f) f << line << "\n";
}

} // namespace

#ifdef _WIN32

// The message values Watchdog.hpp classifies, checked against the SDK.
static_assert(sysmsg::WmEndSession == WM_ENDSESSION && sysmsg::WmPowerBroadcast == WM_POWERBROADCAST &&
              sysmsg::WmWtsSessionChange == WM_WTSSESSION_CHANGE, "window message values");
static_assert(sysmsg::PbtApmSuspend == PBT_APMSUSPEND && sysmsg::PbtApmResumeSuspend == PBT_APMRESUMESUSPEND &&
              sysmsg::PbtApmResumeAutomatic == PBT_APMRESUMEAUTOMATIC, "power broadcast values");
static_assert(sysmsg::WtsConsoleDisconnect == WTS_CONSOLE_DISCONNECT && sysmsg::WtsRemoteDisconnect == WTS_REMOTE_DISCONNECT &&
              sysmsg::WtsSessionLogoff == WTS_SESSION_LOGOFF && sysmsg::WtsSessionLock == WTS_SESSION_LOCK &&
              sysmsg::WtsSessionUnlock == WTS_SESSION_UNLOCK, "session change values");

namespace {

std::wstring Wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
std::string Narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

class Win32Output final : public OutputHost {
public:
    vout::OutputSink& Sink() override { return m_sink; }
    bool System() const override { return true; }
    bool StartHooks(vout::VirtualOutput& vo, std::string* error) override { return m_hooks.Start(vo, error); }
    void StopHooks() override { m_hooks.Stop(); }
    bool StartWatchdog(const std::string& heldFile, std::string* error) override {
        const std::string self = SelfExePath();
        if (self.empty()) { if (error) *error = "the program's own path is unknown"; return false; }
        // "C:\...\OkayInput.exe" --watchdog <pid> "<held file>" (paths never contain a double quote on Windows).
        std::wstring cmd = L"\"" + Wide(self) + L"\" " + Wide(kWatchdogFlag) + L" " + std::to_wstring(GetCurrentProcessId()) +
                           L" \"" + Wide(heldFile) + L"\"";
        STARTUPINFOW si;
        ZeroMemory(&si, sizeof si);
        si.cb = sizeof si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&pi, sizeof pi);
        std::wstring exe = Wide(self);
        if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            if (error) *error = "CreateProcess failed (" + std::to_string((unsigned long)GetLastError()) + ")";
            return false;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);   // it runs on its own; it ends when this process ends
        return true;
    }
    void InstallCrashRelease(vout::VirtualOutput* vo) override { vout::win32::InstallCrashRelease(vo); }

private:
    vout::win32::SendInputSink m_sink;
    vout::win32::Hooks m_hooks;
};

const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t kRunValue[] = L"OkayInput";

class RegistryAutostart final : public AutostartStore {
public:
    bool Supported() const override { return true; }
    bool Read(std::string& command) override {
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
        wchar_t buf[2048];
        DWORD type = 0, size = sizeof buf - sizeof(wchar_t);
        const LONG r = RegQueryValueExW(k, kRunValue, nullptr, &type, (LPBYTE)buf, &size);
        RegCloseKey(k);
        if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return false;
        buf[size / sizeof(wchar_t)] = L'\0';
        command = Narrow(buf);
        return true;
    }
    bool Write(const std::string& command) override {
        HKEY k = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
        const std::wstring w = Wide(command);
        const LONG r = RegSetValueExW(k, kRunValue, 0, REG_SZ, (const BYTE*)w.c_str(), (DWORD)((w.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
        return r == ERROR_SUCCESS;
    }
    bool Remove() override {
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return true;   // no key: nothing to remove
        const LONG r = RegDeleteValueW(k, kRunValue);
        RegCloseKey(k);
        return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
    }
};

class Win32WatchdogEnv final : public WatchdogEnv {
public:
    Win32WatchdogEnv(unsigned long pid, std::string held) : m_held(std::move(held)) {
        m_proc = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid);
    }
    ~Win32WatchdogEnv() override { if (m_proc) CloseHandle(m_proc); }
    bool WaitParentEnded(int ms) override {
        if (!m_proc) return true;   // already gone
        return WaitForSingleObject(m_proc, (DWORD)ms) != WAIT_TIMEOUT;
    }
    bool ReadHeld(std::string& text) override {
        std::ifstream f(fs::u8path(m_held), std::ios::binary);
        if (!f) return false;
        std::ostringstream s;
        s << f.rdbuf();
        text = s.str();
        return true;
    }
    void RemoveHeld() override { std::error_code ec; fs::remove(fs::u8path(m_held), ec); }
    vout::OutputSink& Sink() override { return m_sink; }
    void Log(const std::string& line) override { AppendLog(m_held, line); }
private:
    std::string m_held;
    HANDLE m_proc = nullptr;
    vout::win32::SendInputSink m_sink;
};

} // namespace

std::unique_ptr<OutputHost> MakeOutputHost(std::function<void(const std::string&)>) { return std::make_unique<Win32Output>(); }
std::unique_ptr<AutostartStore> MakeAutostartStore() { return std::make_unique<RegistryAutostart>(); }
std::string SelfExePath() {
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof buf / sizeof buf[0]));
    if (n == 0 || n >= sizeof buf / sizeof buf[0]) return std::string();
    return Narrow(std::wstring(buf, n));
}
unsigned long SelfPid() { return (unsigned long)GetCurrentProcessId(); }
int RunWatchdogProcess(unsigned long pid, const std::string& heldFile) {
    Win32WatchdogEnv env(pid, heldFile);
    const WatchdogResult r = RunWatchdog(env);
    return r.parentEnded ? 0 : 1;
}

#else   // ---- every other system: nothing is sent outside this program ----

namespace {

/// The fake sink, saying what it would send (the Linux build never sends anything system-wide).
class FakeOutput final : public OutputHost {
public:
    explicit FakeOutput(std::function<void(const std::string&)> log) {
        m_sink.onEvent = [log](const vout::OutEvent& e) { if (log) log("[okayinput] would send: " + vout::Describe(e)); };
    }
    vout::OutputSink& Sink() override { return m_sink; }
    bool System() const override { return false; }
    bool StartHooks(vout::VirtualOutput&, std::string*) override { return true; }   // no hooks: nothing real is read or sent
    void StopHooks() override {}
    bool StartWatchdog(const std::string&, std::string* error) override {
        if (error) *error = "not needed: this build sends nothing outside the program";
        return false;
    }
private:
    vout::FakeSink m_sink;
};

class PosixWatchdogEnv final : public WatchdogEnv {
public:
    PosixWatchdogEnv(unsigned long pid, std::string held) : m_pid((pid_t)pid), m_held(std::move(held)) {
        m_sink.onEvent = [](const vout::OutEvent& e) { std::printf("[okayinput-watchdog] would send: %s\n", vout::Describe(e).c_str()); };
    }
    bool WaitParentEnded(int ms) override {
        for (int waited = 0; ; waited += 20) {
            if (!(kill(m_pid, 0) == 0 || errno == EPERM)) return true;
            if (waited >= ms) return false;
            usleep(20 * 1000);
        }
    }
    bool ReadHeld(std::string& text) override {
        std::ifstream f(fs::u8path(m_held), std::ios::binary);
        if (!f) return false;
        std::ostringstream s;
        s << f.rdbuf();
        text = s.str();
        return true;
    }
    void RemoveHeld() override { std::error_code ec; fs::remove(fs::u8path(m_held), ec); }
    vout::OutputSink& Sink() override { return m_sink; }
    void Log(const std::string& line) override {
        std::printf("%s\n", line.c_str());
        std::fflush(stdout);
        AppendLog(m_held, line);
    }
private:
    pid_t m_pid;
    std::string m_held;
    vout::FakeSink m_sink;
};

} // namespace

std::unique_ptr<OutputHost> MakeOutputHost(std::function<void(const std::string&)> log) { return std::make_unique<FakeOutput>(std::move(log)); }
std::unique_ptr<AutostartStore> MakeAutostartStore() { return nullptr; }
std::string SelfExePath() {
    std::error_code ec;
    const fs::path p = fs::read_symlink("/proc/self/exe", ec);
    return ec ? std::string() : p.u8string();
}
unsigned long SelfPid() { return (unsigned long)getpid(); }
int RunWatchdogProcess(unsigned long pid, const std::string& heldFile) {
    PosixWatchdogEnv env(pid, heldFile);
    std::printf("[okayinput-watchdog] watching process %lu, held file %s\n", pid, heldFile.c_str());
    std::fflush(stdout);
    const WatchdogResult r = RunWatchdog(env, 100);
    if (r.cleanExit) std::printf("[okayinput-watchdog] OkayInput closed normally; nothing to release\n");
    return r.parentEnded ? 0 : 1;
}

#endif

} // namespace okay::inputapp
