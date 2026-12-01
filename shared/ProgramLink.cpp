// Program link (ProgramLink.hpp): the launcher's single-instance lock and its note hand-off, moved here from
// launcher/main.cpp and launcher/VersionsManager.cpp and extended to OkayConsole. Written from Microsoft's CreateMutexW,
// OpenMutexW, RegisterWindowMessageW, PostMessageW and AllowSetForegroundWindow pages and the POSIX flock(2) page.
#include "ProgramLink.hpp"
#include "FileLock.hpp"
#include "LongPathForm.hpp"

#include <sstream>
#include <system_error>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace okaylink {
namespace {

fs::path& TestFolder() { static fs::path d; return d; }
fs::path Folder() {
    if (!TestFolder().empty()) return TestFolder();
    std::error_code ec;
    return fs::temp_directory_path(ec);
}
fs::path LockFile(Program p) { return Folder() / (p == Program::Launcher ? "okayspace_launcher.lock" : "okayconsole.lock"); }
#if defined(_WIN32)
// The launcher's mutex keeps its old name, so an older launcher and a newer one still see each other.
const wchar_t* MutexName(Program p) { return p == Program::Launcher ? L"Local\\OkaySpaceLauncherSingleton" : L"Local\\OkayConsoleSingleton"; }
const wchar_t* MessageName(Program p) { return p == Program::Launcher ? L"OkaySpaceLauncherShowWindow" : L"OkayConsoleShowWindow"; }
#endif
bool UseMutex() {
#if defined(_WIN32)
    return TestFolder().empty();   // tests on Windows use the file lock in their folder
#else
    return false;
#endif
}

}  // namespace

const char* Name(Program p) { return p == Program::Launcher ? "OkaySpace" : "OkayConsole"; }

void SetFolderForTests(const fs::path& dir) { TestFolder() = dir; }

Instance::Instance() : lock_(new okayfile::FileLock()) {}
Instance::~Instance() { Release(); }
bool Instance::Held() const { return mutex_ != nullptr || lock_->Held(); }
void Instance::Release() {
#if defined(_WIN32)
    if (mutex_) { CloseHandle((HANDLE)mutex_); mutex_ = nullptr; }
#endif
    lock_->Release();
}
bool Instance::Hold(Program p) {
    Release();
#if defined(_WIN32)
    if (UseMutex()) {
        HANDLE h = CreateMutexW(nullptr, FALSE, MutexName(p));
        if (!h) return true;   // cannot tell: never block the start
        if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(h); return false; }
        mutex_ = (void*)h;
        return true;
    }
#endif
    std::string err;
    bool busy = false;
    if (lock_->TryAcquire(LockFile(p), err, &busy)) return true;
    return !busy;   // a lock that cannot be made (no temporary folder) never blocks the start
}

bool IsRunning(Program p) {
#if defined(_WIN32)
    if (UseMutex()) {
        HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, MutexName(p));
        if (!h) return false;
        CloseHandle(h);
        return true;
    }
#endif
    okayfile::FileLock probe;
    std::string err;
    bool busy = false;
    if (probe.TryAcquire(LockFile(p), err, &busy)) return false;   // nobody holds it (released again at once)
    return busy;
}

fs::path NoteFile(Program p) { return Folder() / (p == Program::Launcher ? "okayspace_launcher_open.txt" : "okayconsole_open.txt"); }

bool AppendNote(const fs::path& file, const Note& n) {
    std::string kind = n.kind, arg = n.arg.empty() ? std::string("-") : n.arg, extra = n.extra;
    for (std::string* s : {&kind, &arg, &extra})
        for (char& c : *s) if (c == ' ' || c == '\n' || c == '\r' || c == '\t') c = '_';
    if (kind.empty()) return false;
    std::error_code ec;
    if (file.has_parent_path() && !fs::is_directory(file.parent_path(), ec)) return false;   // a note never makes folders
    const std::string line = kind + " " + arg + " " + std::to_string(n.when) + (extra.empty() ? std::string() : " " + extra) + "\n";
    return okayfile::RewriteLocked(file, [&](std::string& text) {
        if (!text.empty() && text.back() != '\n') text += '\n';
        text += line;
        return true;
    });
}

std::vector<Note> TakeNotes(const fs::path& file, long long now) {
    std::vector<Note> out;
    std::error_code ec;
    if (!fs::is_regular_file(okaylongpath::SysPath(file), ec)) return out;
    std::string text;
    {
        okayfile::FileLock lock;
        std::string err;
        lock.Acquire(okayfile::LockPathFor(file), 500, err);   // (taken without it when it does not come: a note may then be read twice)
        text = okayfile::ReadAll(file);
        fs::remove(okaylongpath::SysPath(file), ec);
    }
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ss(line);
        Note n;
        if (!(ss >> n.kind >> n.arg >> n.when)) continue;
        if (n.when < now - 120 || n.when > now + 120) continue;   // stale (a crash left it) or from a wrong clock
        if (n.arg == "-") n.arg.clear();
        ss >> n.extra;
        out.push_back(n);
    }
    return out;
}

unsigned ShowMessage(Program p) {
#if defined(_WIN32)
    return (unsigned)RegisterWindowMessageW(MessageName(p));
#else
    (void)p;
    return 0;
#endif
}

bool Ask(Program to, const std::string& kind, const std::string& arg, long long now, const std::string& extra) {
#if defined(_WIN32)
    AllowSetForegroundWindow(ASFW_ANY);   // the program we ask may take the foreground (we have it now)
#endif
    Note n; n.kind = kind; n.arg = arg; n.when = now; n.extra = extra;
    const bool ok = AppendNote(NoteFile(to), n);
#if defined(_WIN32)
    if (UseMutex() && kind == "show") if (const unsigned m = ShowMessage(to)) PostMessageW(HWND_BROADCAST, m, 0, 0);
#endif
    return ok;
}

fs::path SharedDataFolder(const fs::path& programDir) {
    std::error_code ec;
    if (!LauncherProgram(programDir).empty() || fs::exists(programDir / "launcher.cfg", ec)) return programDir;
    if (programDir.filename() == "Tools" && programDir.has_parent_path()) return programDir.parent_path();
    return programDir;
}

fs::path LauncherProgram(const fs::path& dataFolder) {
    std::error_code ec;
    for (const char* n : {"OkaySpace.exe", "OkaySpace"})
        if (fs::is_regular_file(dataFolder / n, ec)) return dataFolder / n;
    return {};
}

}  // namespace okaylink
