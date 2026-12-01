// File lock (FileLock.hpp): moved out of OkayInstaller's okayinstall::FileLock and given a wait and the locked rewrite.
// Written from Microsoft's CreateFileW (dwShareMode 0, OPEN_ALWAYS, ERROR_SHARING_VIOLATION) and MoveFileExW
// (MOVEFILE_REPLACE_EXISTING) pages and the POSIX flock(2), open(2) and rename(2) pages. Our own code.
#include "FileLock.hpp"
#include "LongPathForm.hpp"  // okaylongpath::SysPath / MakeDirs: install folders past 260 characters (#1490)
#include "OkayThreads.hpp"   // okay::thr::SleepMs (no <thread>: rule 21a)

#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <sys/file.h>
#  include <unistd.h>
#endif

namespace okayfile {

bool FileLock::TryAcquire(const fs::path& file, std::string& err, bool* busy) {
    Release();
    if (busy) *busy = false;
    std::error_code ec;
    if (file.has_parent_path()) okaylongpath::MakeDirs(file.parent_path(), ec);
#if defined(_WIN32)
    HANDLE h = CreateFileW(okaylongpath::SysPath(file).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION) {
            if (busy) *busy = true;
            err = "another program holds " + file.u8string();
        } else {
            err = "cannot create the lock file " + file.u8string();
        }
        return false;
    }
    handle_ = (long long)(intptr_t)h;
#else
    const int fd = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0) { err = "cannot create the lock file " + file.u8string(); return false; }
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        if (busy) *busy = true;
        err = "another program holds " + file.u8string();
        return false;
    }
    handle_ = fd;
#endif
    return true;
}

bool FileLock::Acquire(const fs::path& file, int timeoutMs, std::string& err) {
    int waited = 0;
    for (;;) {
        bool busy = false;
        if (TryAcquire(file, err, &busy)) return true;
        if (!busy || waited >= timeoutMs) return false;   // a lock that cannot be made at all is not waited for
        okay::thr::SleepMs(5);
        waited += 5;
    }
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

fs::path LockPathFor(const fs::path& file) { fs::path p = file; p += ".lock"; return p; }

std::string ReadAll(const fs::path& file) {
    std::ifstream in(okaylongpath::SysPath(file), std::ios::binary);
    if (!in) return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool ReplaceFile(const fs::path& file, const std::string& text, std::string* err) {
    std::error_code ec;
    fs::path tmp = file; tmp += ".tmp";
    {
        std::ofstream f(okaylongpath::SysPath(tmp), std::ios::binary | std::ios::trunc);
        if (!f) { if (err) *err = "cannot write " + tmp.u8string(); return false; }
        f << text;
        f.flush();
        if (!f) { f.close(); fs::remove(okaylongpath::SysPath(tmp), ec); if (err) *err = "cannot write " + tmp.u8string(); return false; }
    }
#if defined(_WIN32)
    // A reader that has the file open without FILE_SHARE_DELETE makes the replace fail for a moment: try a few times.
    for (int i = 0; i < 40; ++i) {
        if (MoveFileExW(okaylongpath::SysPath(tmp).c_str(), okaylongpath::SysPath(file).c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
        okay::thr::SleepMs(10);
    }
    fs::remove(okaylongpath::SysPath(tmp), ec);
    if (err) *err = "cannot replace " + file.u8string();
    return false;
#else
    fs::rename(okaylongpath::SysPath(tmp), okaylongpath::SysPath(file), ec);
    if (ec) { fs::remove(okaylongpath::SysPath(tmp), ec); if (err) *err = "cannot replace " + file.u8string(); return false; }
    return true;
#endif
}

bool RewriteLocked(const fs::path& file, const std::function<bool(std::string& text)>& edit, std::string* err, int timeoutMs) {
    FileLock lock;
    std::string lockErr;
    const bool locked = lock.Acquire(LockPathFor(file), timeoutMs, lockErr);
    std::string text = ReadAll(file);
    if (!edit(text)) return true;
    std::string werr;
    const bool ok = ReplaceFile(file, text, &werr);
    if (err) *err = !ok ? werr : !locked ? "written without the lock: " + lockErr : std::string();
    return ok;
}

}  // namespace okayfile
