// OkayInstaller core: the platform backends (Platform.hpp).
//  * Windows: written from Microsoft's documentation of SHGetKnownFolderPath and KNOWNFOLDERID (FOLDERID_UserProgramFiles,
//    FOLDERID_ProgramFiles, FOLDERID_LocalAppData, FOLDERID_ProgramData, FOLDERID_Windows, FOLDERID_Profile,
//    FOLDERID_Desktop, FOLDERID_Documents), OpenProcessToken / GetTokenInformation(TokenElevation), and CreateFileW
//    (CREATE_NEW with FILE_FLAG_DELETE_ON_CLOSE to test that a folder is writable; a handle with share mode 0 as an
//    exclusive lock). Compiled with MinGW; NOT run on Windows (unverified).
//  * POSIX: the XDG Base Directory specification ($XDG_DATA_HOME, default ~/.local/share), the Filesystem Hierarchy
//    Standard (/opt for add-on programs, /var/lib for their state), access(2), geteuid(2) and flock(2).
#include "okayinstall/Platform.hpp"

#include <cstdlib>
#include <system_error>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <knownfolders.h>
#  include <shlobj.h>
#else
#  include <fcntl.h>
#  include <sys/file.h>
#  include <unistd.h>
#endif

namespace okayinstall {

namespace {

// The nearest folder at or above `p` that exists ("" when none does).
fs::path NearestExisting(const fs::path& p) {
    std::error_code ec;
    fs::path cur = p;
    while (!cur.empty() && !fs::exists(cur, ec)) {
        const fs::path up = cur.parent_path();
        if (up == cur) return {};
        cur = up;
    }
    return cur;
}

#if defined(_WIN32)

fs::path Known(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) out = fs::path(raw);
    if (raw) CoTaskMemFree(raw);
    return out;
}

class WindowsPlatform final : public Platform {
public:
    Locations Paths() const override {
        Locations l;
        l.home = Known(FOLDERID_Profile);
        l.userPrograms = Known(FOLDERID_UserProgramFiles);   // %LOCALAPPDATA%\Programs
        l.systemPrograms = Known(FOLDERID_ProgramFiles);
        l.userData = Known(FOLDERID_LocalAppData);
        l.systemData = Known(FOLDERID_ProgramData);
        const fs::path windows = Known(FOLDERID_Windows);
        if (!windows.empty()) l.forbiddenTrees.push_back(windows);
        const fs::path x86 = Known(FOLDERID_ProgramFilesX86);
        for (const fs::path& p : {l.systemPrograms, x86, l.systemData, l.home, Known(FOLDERID_Desktop),
                                  Known(FOLDERID_Documents), l.userData, l.userPrograms})
            if (!p.empty()) l.forbiddenExact.push_back(p);
        return l;
    }
    bool IsElevated() const override {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
        TOKEN_ELEVATION e{};
        DWORD got = 0;
        const bool ok = GetTokenInformation(token, TokenElevation, &e, sizeof e, &got) != 0;
        CloseHandle(token);
        return ok && e.TokenIsElevated != 0;
    }
    bool CanWrite(const fs::path& dir) const override {
        const fs::path at = NearestExisting(dir);
        if (at.empty()) return false;
        const fs::path probe = at / (L".okayinstall-probe-" + fs::u8path(RandomTag()).wstring());
        HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                               FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        CloseHandle(h);
        return true;
    }
};

#else

fs::path EnvPath(const char* name) {
    const char* v = std::getenv(name);
    return v && *v == '/' ? fs::path(v) : fs::path();
}

class PosixPlatform final : public Platform {
public:
    Locations Paths() const override {
        Locations l;
        l.home = EnvPath("HOME");
        fs::path data = EnvPath("XDG_DATA_HOME");
        if (data.empty() && !l.home.empty()) data = l.home / ".local" / "share";
        l.userData = data;
        if (!data.empty()) l.userPrograms = data / "programs";
        l.systemPrograms = "/opt";
        l.systemData = "/var/lib";
        for (const char* p : {"/bin", "/boot", "/dev", "/etc", "/lib", "/lib32", "/lib64", "/proc", "/run", "/sbin",
                              "/sys", "/usr", "/var", "/System", "/Library", "/Applications"})
            l.forbiddenTrees.emplace_back(p);
        for (const fs::path& p : {l.home, l.systemPrograms, l.userData, l.userPrograms, fs::path("/home"), fs::path("/tmp")})
            if (!p.empty()) l.forbiddenExact.push_back(p);
        return l;
    }
    bool IsElevated() const override { return ::geteuid() == 0; }
    bool CanWrite(const fs::path& dir) const override {
        const fs::path at = NearestExisting(dir);
        return !at.empty() && ::access(at.c_str(), W_OK | X_OK) == 0;
    }
};

#endif

}  // namespace

std::unique_ptr<Platform> MakeHostPlatform() {
#if defined(_WIN32)
    return std::make_unique<WindowsPlatform>();
#else
    return std::make_unique<PosixPlatform>();
#endif
}

fs::path DefaultRoot(const Platform& p, Scope scope, const Manifest& m, bool sideBySide) {
    const Locations l = p.Paths();
    const fs::path base = scope == Scope::AllUsers ? l.systemPrograms : l.userPrograms;
    if (base.empty()) return {};
    fs::path root = base / fs::u8path(m.displayName.empty() ? m.product : m.displayName);
    if (sideBySide) root /= fs::u8path(m.version);
    return root;
}

fs::path IndexFolder(const Platform& p, Scope scope) {
    const Locations l = p.Paths();
    const fs::path base = scope == Scope::AllUsers ? l.systemData : l.userData;
    return base.empty() ? fs::path() : base / "OkayInstaller";
}

bool FileLock::Acquire(const fs::path& file, std::string& err) {
    Release();
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
#if defined(_WIN32)
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = GetLastError() == ERROR_SHARING_VIOLATION ? "another installer is working on this install right now"
                                                        : "cannot create the lock file " + PathText(file);
        return false;
    }
    handle_ = (long long)(intptr_t)h;
#else
    const int fd = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0) { err = "cannot create the lock file " + PathText(file); return false; }
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        err = "another installer is working on this install right now";
        return false;
    }
    handle_ = fd;
#endif
    return true;
}

void FileLock::Release() {
    if (handle_ == kNone) return;
#if defined(_WIN32)
    CloseHandle((HANDLE)(intptr_t)handle_);
#else
    ::close(int(handle_));
#endif
    handle_ = kNone;
}

}  // namespace okayinstall
