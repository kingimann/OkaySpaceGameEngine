// okay-winrun's msvcrt: file descriptors, file information, directories and file finding (msvcrt.hpp says how the C
// runtime files were written).
//
// Written from Microsoft's documentation of _open / _wopen (the _O_* flags), _read and _write (text mode: a line feed
// is written as carriage return + line feed; on reading, carriage return + line feed becomes a line feed and Ctrl+Z
// ends the file), _lseeki64, _setmode, _get_osfhandle / _open_osfhandle, _stat64 / _fstat64 (struct _stat64's layout:
// st_dev, st_ino, st_mode, st_nlink, st_uid, st_gid, st_rdev, st_size, st_atime, st_mtime, st_ctime; the _S_IFDIR,
// _S_IFREG, _S_IREAD, _S_IWRITE and _S_IEXEC mode bits; st_dev as the drive number), _findfirst64 / _wfindfirst64
// (struct _finddata64_t / _wfinddata64_t: attrib, the three times, size, name[260]; the _A_* attribute bits; "*" and
// "?" wildcards), _utime64, _access, _mkdir, _rmdir, _chdir, _getcwd, _fullpath, _chmod, _unlink, rename. POSIX for
// the Linux calls underneath. File names follow paths.hpp's rule. C runtime descriptors are the Linux descriptor
// numbers themselves.
#include "files.hpp"
#include "handles.hpp"
#include "msvcrt.hpp"
#include "paths.hpp"
#include "share.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <climits>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>

namespace okaywinrun {
namespace crt {

namespace {

struct FdInfo {
    bool text = true;
    int pending = -1;  // a byte read ahead while looking for CR LF on a descriptor that cannot seek back
    bool atCtrlZ = false;
};

std::mutex& FdLock() {
    static std::mutex m;
    return m;
}
std::map<int, FdInfo>& FdTable() {
    static std::map<int, FdInfo> t;
    return t;
}
// Handles given out by _get_osfhandle, one per descriptor, closed with it.
std::map<int, void*>& OsHandles() {
    static std::map<int, void*> h;
    return h;
}

FdInfo& Info(int fd) {
    auto& t = FdTable();
    auto it = t.find(fd);
    if (it == t.end()) it = t.emplace(fd, FdInfo{(FmodeValue() & kOBinary) == 0, -1, false}).first;
    return it->second;
}

bool BadFd(int fd) {
    if (fd < 0 || fcntl(fd, F_GETFD) < 0) { Errno() = kEBADF; return true; }
    return false;
}

}  // namespace

bool FdOpen(int fd) { return fd >= 0 && fcntl(fd, F_GETFD) >= 0; }

bool FdText(int fd) {
    std::lock_guard<std::mutex> lock(FdLock());
    return Info(fd).text;
}

void SetFdText(int fd, bool text) {
    std::lock_guard<std::mutex> lock(FdLock());
    Info(fd).text = text;
}

bool WriteAll(int fd, const char* data, size_t count) {
    size_t done = 0;
    while (done < count) {
        const ssize_t n = write(fd, data + done, count - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { FailFromLinux(); return false; }
        done += static_cast<size_t>(n);
    }
    return true;
}

int OpenFd(const std::string& linuxPath, int msFlags, int permission, int shflag) {
    int flags = O_CLOEXEC;
    switch (msFlags & 3) {
        case kOWrOnly: flags |= O_WRONLY; break;
        case kORdWr: flags |= O_RDWR; break;
        default: flags |= O_RDONLY;
    }
    if (msFlags & kOAppend) flags |= O_APPEND;
    if (msFlags & kOCreat) flags |= O_CREAT;
    if (msFlags & kOTrunc) flags |= O_TRUNC;
    if (msFlags & kOExcl) flags |= O_EXCL;
    // _S_IWRITE (0x80) absent from the permission makes a read-only file; _S_IREAD is always there on Windows.
    const mode_t mode = (permission & 0x80) ? 0666 : 0444;
    const uint32_t access = (msFlags & 3) == kOWrOnly ? kShareWrite : (msFlags & 3) == kORdWr ? kShareRead | kShareWrite : kShareRead;
    const uint32_t share = ShareOfMsvcrtFlag(shflag);
    ShareGuard guard(ShareablePath(linuxPath.c_str()));  // the sharing check, the open and its record together
    struct stat st;
    if (!(msFlags & kOExcl) && stat(linuxPath.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
        !ShareFits(st.st_dev, st.st_ino, access, share)) {
        Errno() = kEACCES;  // another open does not allow this one (checked before _O_TRUNC empties the file)
        return -1;
    }
    const int fd = open(linuxPath.c_str(), flags, mode);
    if (fd < 0) return FailFromLinux();
    if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {  // Windows does not open a directory as a file
        close(fd);
        Errno() = kEACCES;
        return -1;
    }
    if (S_ISREG(st.st_mode)) ShareSetFdToken(fd, ShareAdd(st.st_dev, st.st_ino, access, share));
    std::lock_guard<std::mutex> lock(FdLock());
    FdInfo info;
    info.text = (msFlags & kOBinary) ? false : (msFlags & kOText) ? true : (FmodeValue() & kOBinary) == 0;
    FdTable()[fd] = info;
    return fd;
}

int WriteFd(int fd, const void* data, unsigned count) {
    if (BadFd(fd)) return -1;
    const char* p = static_cast<const char*>(data);
    if (!FdText(fd)) return WriteAll(fd, p, count) ? static_cast<int>(count) : -1;
    std::string out;
    out.reserve(count + count / 8);
    for (unsigned i = 0; i < count; ++i) {
        if (p[i] == '\n') out += '\r';
        out += p[i];
    }
    return WriteAll(fd, out.data(), out.size()) ? static_cast<int>(count) : -1;
}

int ReadFd(int fd, void* data, unsigned count) {
    if (BadFd(fd)) return -1;
    if (count == 0) return 0;
    char* out = static_cast<char*>(data);
    std::unique_lock<std::mutex> lock(FdLock());
    FdInfo& info = Info(fd);
    if (!info.text) {
        lock.unlock();
        ssize_t n;
        do n = read(fd, out, count); while (n < 0 && errno == EINTR);
        return n < 0 ? FailFromLinux() : static_cast<int>(n);
    }
    if (info.atCtrlZ) return 0;
    std::vector<char> raw(count);
    size_t have = 0;
    if (info.pending >= 0) { raw[have++] = static_cast<char>(info.pending); info.pending = -1; }
    if (have < count) {
        ssize_t n;
        do n = read(fd, raw.data() + have, count - have); while (n < 0 && errno == EINTR);
        if (n < 0 && have == 0) return FailFromLinux();
        if (n > 0) have += static_cast<size_t>(n);
    }
    size_t produced = 0;
    for (size_t i = 0; i < have; ++i) {
        const char c = raw[i];
        if (c == 0x1A) {  // Ctrl+Z: the end of a text file; what follows it is not read
            info.atCtrlZ = true;
            if (lseek(fd, static_cast<off_t>(i) + 1 - static_cast<off_t>(have), SEEK_CUR) < 0) {}
            break;
        }
        if (c != '\r') { out[produced++] = c; continue; }
        if (i + 1 < have) {
            if (raw[i + 1] == '\n') { out[produced++] = '\n'; ++i; }
            else out[produced++] = '\r';
            continue;
        }
        // A CR at the end of what was read: look at one more byte.
        char next;
        ssize_t n;
        do n = read(fd, &next, 1); while (n < 0 && errno == EINTR);
        if (n == 1 && next == '\n') { out[produced++] = '\n'; continue; }
        out[produced++] = '\r';
        if (n == 1 && lseek(fd, -1, SEEK_CUR) < 0) info.pending = static_cast<unsigned char>(next);
    }
    return static_cast<int>(produced);
}

int CloseFd(int fd) {
    if (BadFd(fd)) return -1;
    void* handle = nullptr;
    {
        std::lock_guard<std::mutex> lock(FdLock());
        FdTable().erase(fd);
        auto it = OsHandles().find(fd);
        if (it != OsHandles().end()) { handle = it->second; OsHandles().erase(it); }
    }
    if (handle) CloseHandleImpl(handle);
    ShareCloseFd(fd);
    ForgetLocks(fd);
    if (fd <= 2) return 0;  // the standard descriptors stay open for okay-winrun's own messages
    return close(fd) == 0 ? 0 : FailFromLinux();
}

namespace {

using wchar = char16_t;

// ---- descriptors ----

int OpenWith(const std::string& path, int flags, int permission) { return OpenFd(path, flags, permission); }

int MSABI Open(const char* path, int flags, int permission) {
    if (!path) { Errno() = kEINVAL; return -1; }
    return OpenWith(LinuxPathFromAnsi(path), flags, permission);
}
int MSABI WOpen(const wchar* path, int flags, int permission) {
    if (!path) { Errno() = kEINVAL; return -1; }
    return OpenWith(LinuxPathFromWide(path), flags, permission);
}
// _sopen / _wsopen: the share flag (_SH_*) is kept and checked against this process's other opens (share.hpp).
int MSABI SOpen(const char* path, int flags, int share, int permission) {
    if (!path) { Errno() = kEINVAL; return -1; }
    return OpenFd(LinuxPathFromAnsi(path), flags, permission, share);
}
int MSABI WSOpen(const wchar* path, int flags, int share, int permission) {
    if (!path) { Errno() = kEINVAL; return -1; }
    return OpenFd(LinuxPathFromWide(path), flags, permission, share);
}
int MSABI Creat(const char* path, int permission) { return Open(path, kOWrOnly | kOCreat | kOTrunc, permission); }

int MSABI Read(int fd, void* buffer, unsigned count) { return ReadFd(fd, buffer, count); }
int MSABI Write(int fd, const void* buffer, unsigned count) { return WriteFd(fd, buffer, count); }
int MSABI Close(int fd) { return CloseFd(fd); }

int64_t SeekFd(int fd, int64_t offset, int origin) {
    if (BadFd(fd)) return -1;
    if (origin < 0 || origin > 2) { Errno() = kEINVAL; return -1; }
    const off_t r = lseek(fd, offset, origin == 0 ? SEEK_SET : origin == 1 ? SEEK_CUR : SEEK_END);
    if (r < 0) return FailFromLinux();
    std::lock_guard<std::mutex> lock(FdLock());
    Info(fd).pending = -1;
    Info(fd).atCtrlZ = false;
    return r;
}
int64_t MSABI LseekI64(int fd, int64_t offset, int origin) { return SeekFd(fd, offset, origin); }
// Microsoft's long is 32 bits (Linux x86-64's is 64): every long parameter and result here is int32_t, or a negative
// offset would arrive as a large positive one.
int32_t MSABI Lseek(int fd, int32_t offset, int origin) {
    const int64_t r = SeekFd(fd, offset, origin);
    if (r > INT_MAX) { Errno() = kEINVAL; return -1; }
    return static_cast<int32_t>(r);
}
int64_t MSABI TellI64(int fd) { return SeekFd(fd, 0, 1); }
int32_t MSABI Tell(int fd) { return Lseek(fd, 0, 1); }

int64_t MSABI FileLengthI64(int fd) {
    struct stat st;
    if (BadFd(fd)) return -1;
    return fstat(fd, &st) == 0 ? st.st_size : FailFromLinux();
}
int32_t MSABI FileLength(int fd) { return static_cast<int32_t>(FileLengthI64(fd)); }

int MSABI Eof(int fd) {
    if (BadFd(fd)) return -1;
    const off_t here = lseek(fd, 0, SEEK_CUR), end = lseek(fd, 0, SEEK_END);
    if (here < 0 || end < 0) return FailFromLinux();
    lseek(fd, here, SEEK_SET);
    return here >= end ? 1 : 0;
}

int MSABI Commit(int fd) {
    if (BadFd(fd)) return -1;
    return fsync(fd) == 0 || errno == EINVAL ? 0 : FailFromLinux();
}

int MSABI ChsizeS(int fd, int64_t size) {
    if (BadFd(fd)) return kEBADF;
    if (size < 0) return Errno() = kEINVAL;
    return ftruncate(fd, size) == 0 ? 0 : (FailFromLinux(), Errno());
}
int MSABI Chsize(int fd, int32_t size) { return ChsizeS(fd, size) == 0 ? 0 : -1; }

int MSABI Dup(int fd) {
    if (BadFd(fd)) return -1;
    const int n = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    if (n < 0) return FailFromLinux();
    const bool text = FdText(fd);
    SetFdText(n, text);
    return n;
}
int MSABI Dup2(int from, int to) {
    if (BadFd(from)) return -1;
    if (dup2(from, to) < 0) return FailFromLinux();
    SetFdText(to, FdText(from));
    return 0;
}

// _setmode: returns the previous mode (_O_TEXT or _O_BINARY).
int MSABI SetMode(int fd, int mode) {
    if (BadFd(fd)) return -1;
    if (!(mode & (kOText | kOBinary | 0x70000))) { Errno() = kEINVAL; return -1; }
    const bool was = FdText(fd);
    SetFdText(fd, (mode & kOBinary) == 0);
    return was ? kOText : kOBinary;
}

int MSABI IsAtty(int fd) { return isatty(fd) ? 1 : 0; }

// _get_osfhandle: a handle for the descriptor (the console handles for 0, 1 and 2), the same one each time.
intptr_t MSABI GetOsfHandle(int fd) {
    if (BadFd(fd)) return -1;
    if (fd <= 2) return static_cast<intptr_t>(kConsoleHandleBase + static_cast<uintptr_t>(fd));
    std::lock_guard<std::mutex> lock(FdLock());
    void*& h = OsHandles()[fd];
    if (!h) h = NewFileHandle(fd, false);
    return reinterpret_cast<intptr_t>(h);
}

// _open_osfhandle: a descriptor for a file handle; the C runtime then owns the file.
int MSABI OpenOsfHandle(intptr_t handle, int flags) {
    const int fd = FdOfHandle(reinterpret_cast<void*>(handle));
    if (fd < 0) { Errno() = kEBADF; return -1; }
    const int n = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    if (n < 0) return FailFromLinux();
    CloseHandleImpl(reinterpret_cast<void*>(handle));
    SetFdText(n, (flags & kOText) != 0);
    return n;
}

// ---- file information ----

// Microsoft's struct _stat64 (56 bytes) and struct _stat64i32 (48 bytes: a 32-bit size).
struct MsStat64 {
    uint32_t st_dev;
    uint16_t st_ino, st_mode;
    int16_t st_nlink, st_uid, st_gid;
    uint32_t st_rdev;
    int64_t st_size, st_atime_, st_mtime_, st_ctime_;
};
static_assert(sizeof(MsStat64) == 56, "struct _stat64 is 56 bytes");
struct MsStat64i32 {
    uint32_t st_dev;
    uint16_t st_ino, st_mode;
    int16_t st_nlink, st_uid, st_gid;
    uint32_t st_rdev;
    int32_t st_size;
    int64_t st_atime_, st_mtime_, st_ctime_;
};
static_assert(sizeof(MsStat64i32) == 48, "struct _stat64i32 is 48 bytes");

constexpr uint16_t kSIfDir = 0x4000, kSIfReg = 0x8000, kSIfChr = 0x2000, kSIfIfo = 0x1000;
constexpr uint16_t kSIRead = 0x100, kSIWrite = 0x80, kSIExec = 0x40;
constexpr uint32_t kDriveZ = 25;  // st_dev: the drive number, 0 for A:, so Z: (paths.hpp) is 25

bool EndsWithNoCase(const std::string& s, const char* tail) {
    const size_t n = std::strlen(tail);
    return s.size() >= n && strcasecmp(s.c_str() + s.size() - n, tail) == 0;
}

// The Windows view of a Linux stat: mode bits replicated to group and other, as msvcrt reports them.
MsStat64 FromLinux(const struct stat& st, const std::string& path, bool fromFd, int fd) {
    MsStat64 m{};
    uint16_t mode = kSIRead;
    if (st.st_mode & S_IWUSR) mode |= kSIWrite;
    const bool exe = EndsWithNoCase(path, ".exe") || EndsWithNoCase(path, ".com") || EndsWithNoCase(path, ".bat") ||
                     EndsWithNoCase(path, ".cmd");
    if (S_ISDIR(st.st_mode)) { mode |= kSIfDir | kSIExec; }
    else if (S_ISCHR(st.st_mode)) { mode = kSIfChr | kSIRead | kSIWrite; }
    else if (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode)) { mode = kSIfIfo | kSIRead | kSIWrite; }
    else { mode |= kSIfReg; if (exe) mode |= kSIExec; }
    m.st_mode = static_cast<uint16_t>(mode | ((mode & 0x1C0) >> 3) | ((mode & 0x1C0) >> 6));
    m.st_nlink = static_cast<int16_t>(st.st_nlink > 32767 ? 32767 : st.st_nlink);
    const bool device = S_ISCHR(st.st_mode) || S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode);
    m.st_dev = m.st_rdev = fromFd ? (device ? static_cast<uint32_t>(fd) : 0) : kDriveZ;
    m.st_size = (S_ISREG(st.st_mode)) ? st.st_size : 0;
    m.st_atime_ = st.st_atime;
    m.st_mtime_ = st.st_mtime;
    m.st_ctime_ = st.st_ctime;
    return m;
}

int StatPath(const std::string& path, MsStat64& out) {
    // Windows refuses a file name ending in a separator unless it is a directory.
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return FailFromLinux();
    if (!path.empty() && path.back() == '/' && !S_ISDIR(st.st_mode) ) { Errno() = 2; return -1; }
    out = FromLinux(st, path, false, -1);
    return 0;
}

int StatFd(int fd, MsStat64& out) {
    if (BadFd(fd)) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0) return FailFromLinux();
    out = FromLinux(st, "", true, fd);
    return 0;
}

void Narrow(const MsStat64& s, MsStat64i32* out) {
    out->st_dev = s.st_dev; out->st_ino = s.st_ino; out->st_mode = s.st_mode; out->st_nlink = s.st_nlink;
    out->st_uid = s.st_uid; out->st_gid = s.st_gid; out->st_rdev = s.st_rdev;
    out->st_size = static_cast<int32_t>(s.st_size);
    out->st_atime_ = s.st_atime_; out->st_mtime_ = s.st_mtime_; out->st_ctime_ = s.st_ctime_;
}

int MSABI Stat64(const char* path, MsStat64* out) {
    if (!path || !out) { Errno() = kEINVAL; return -1; }
    return StatPath(LinuxPathFromAnsi(path), *out);
}
int MSABI WStat64(const wchar* path, MsStat64* out) {
    if (!path || !out) { Errno() = kEINVAL; return -1; }
    return StatPath(LinuxPathFromWide(path), *out);
}
int MSABI FStat64(int fd, MsStat64* out) {
    if (!out) { Errno() = kEINVAL; return -1; }
    return StatFd(fd, *out);
}
int MSABI Stat64i32(const char* path, MsStat64i32* out) {
    MsStat64 s;
    if (!out || Stat64(path, &s) != 0) return -1;
    Narrow(s, out);
    return 0;
}
int MSABI WStat64i32(const wchar* path, MsStat64i32* out) {
    MsStat64 s;
    if (!out || WStat64(path, &s) != 0) return -1;
    Narrow(s, out);
    return 0;
}
int MSABI FStat64i32(int fd, MsStat64i32* out) {
    MsStat64 s;
    if (!out || FStat64(fd, &s) != 0) return -1;
    Narrow(s, out);
    return 0;
}

// _access: mode 0 exists, 2 writable, 4 readable, 6 both.
int AccessPath(const std::string& path, int mode) {
    if (mode & ~6) { Errno() = kEINVAL; return -1; }
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return FailFromLinux();
    if ((mode & 2) && !(st.st_mode & S_IWUSR)) { Errno() = kEACCES; return -1; }
    return 0;
}
int MSABI Access(const char* path, int mode) { return path ? AccessPath(LinuxPathFromAnsi(path), mode) : (Errno() = kEINVAL, -1); }
int MSABI WAccess(const wchar* path, int mode) { return path ? AccessPath(LinuxPathFromWide(path), mode) : (Errno() = kEINVAL, -1); }

// _chmod: only _S_IWRITE matters on Windows (read-only or not).
int ChmodPath(const std::string& path, int mode) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return FailFromLinux();
    mode_t m = st.st_mode & 07777;
    m = (mode & kSIWrite) ? (m | S_IWUSR) : (m & ~static_cast<mode_t>(S_IWUSR | S_IWGRP | S_IWOTH));
    return chmod(path.c_str(), m) == 0 ? 0 : FailFromLinux();
}
int MSABI Chmod(const char* path, int mode) { return path ? ChmodPath(LinuxPathFromAnsi(path), mode) : (Errno() = kEINVAL, -1); }
int MSABI WChmod(const wchar* path, int mode) { return path ? ChmodPath(LinuxPathFromWide(path), mode) : (Errno() = kEINVAL, -1); }

// _utime64: struct __utimbuf64 { __time64_t actime, modtime; }; null means now.
int UtimePath(const std::string& path, const int64_t* times) {
    struct timeval tv[2];
    if (times) {
        tv[0].tv_sec = times[0]; tv[0].tv_usec = 0;
        tv[1].tv_sec = times[1]; tv[1].tv_usec = 0;
    }
    return utimes(path.c_str(), times ? tv : nullptr) == 0 ? 0 : FailFromLinux();
}
int MSABI Utime64(const char* path, const int64_t* t) { return path ? UtimePath(LinuxPathFromAnsi(path), t) : (Errno() = kEINVAL, -1); }
int MSABI WUtime64(const wchar* path, const int64_t* t) { return path ? UtimePath(LinuxPathFromWide(path), t) : (Errno() = kEINVAL, -1); }
int MSABI FUtime64(int fd, const int64_t* t) {
    if (BadFd(fd)) return -1;
    struct timeval tv[2];
    if (t) { tv[0] = {t[0], 0}; tv[1] = {t[1], 0}; }
    return futimes(fd, t ? tv : nullptr) == 0 ? 0 : FailFromLinux();
}

// ---- files and directories by name ----

// remove / _unlink / rename / _rmdir: a file or folder open without FILE_SHARE_DELETE (an fopen'd file, say) is not
// removed or renamed (EACCES), as on Windows (share.hpp).
int Unlink(const std::string& path) {
    struct stat st;
    if (lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) { Errno() = kEACCES; return -1; }
    ShareGuard guard;
    if (!ShareAllowsDelete(path.c_str())) { Errno() = kEACCES; return -1; }
    return unlink(path.c_str()) == 0 ? 0 : FailFromLinux();
}
int MSABI Remove(const char* path) { return path ? Unlink(LinuxPathFromAnsi(path)) : (Errno() = kEINVAL, -1); }
int MSABI WRemove(const wchar* path) { return path ? Unlink(LinuxPathFromWide(path)) : (Errno() = kEINVAL, -1); }

// rename: Windows refuses to replace an existing file (EEXIST, as Wine shows; Microsoft's page names EACCES); Linux
// would replace it.
int RenamePath(const std::string& from, const std::string& to) {
    struct stat st;
    if (lstat(to.c_str(), &st) == 0) { Errno() = kEEXIST; return -1; }
    ShareGuard guard;
    if (!ShareAllowsDelete(from.c_str())) { Errno() = kEACCES; return -1; }
    return rename(from.c_str(), to.c_str()) == 0 ? 0 : FailFromLinux();
}
int MSABI Rename(const char* from, const char* to) {
    return from && to ? RenamePath(LinuxPathFromAnsi(from), LinuxPathFromAnsi(to)) : (Errno() = kEINVAL, -1);
}
int MSABI WRename(const wchar* from, const wchar* to) {
    return from && to ? RenamePath(LinuxPathFromWide(from), LinuxPathFromWide(to)) : (Errno() = kEINVAL, -1);
}

int MSABI Mkdir(const char* path) { return path && mkdir(LinuxPathFromAnsi(path).c_str(), 0777) == 0 ? 0 : FailFromLinux(); }
int MSABI WMkdir(const wchar* path) { return path && mkdir(LinuxPathFromWide(path).c_str(), 0777) == 0 ? 0 : FailFromLinux(); }
int RmdirPath(const std::string& path) {
    ShareGuard guard;
    if (!ShareAllowsDelete(path.c_str())) { Errno() = kEACCES; return -1; }
    return rmdir(path.c_str()) == 0 ? 0 : FailFromLinux();
}
int MSABI Rmdir(const char* path) { return path ? RmdirPath(LinuxPathFromAnsi(path)) : (Errno() = kEINVAL, -1); }
int MSABI WRmdir(const wchar* path) { return path ? RmdirPath(LinuxPathFromWide(path)) : (Errno() = kEINVAL, -1); }
int MSABI Chdir(const char* path) { return path && chdir(LinuxPathFromAnsi(path).c_str()) == 0 ? 0 : FailFromLinux(); }
int MSABI WChdir(const wchar* path) { return path && chdir(LinuxPathFromWide(path).c_str()) == 0 ? 0 : FailFromLinux(); }

std::u16string CurrentDir() {
    std::vector<char> buf(PATH_MAX);
    if (!getcwd(buf.data(), buf.size())) return std::u16string();
    return WidePathFromLinux(buf.data());
}

// _getcwd(buffer, size): a null buffer means a malloc'd one of at least `size` bytes.
template <typename Char>
Char* PutString(const std::basic_string<Char>& s, Char* buffer, int size) {
    if (!buffer) {
        const size_t n = std::max<size_t>(s.size() + 1, size > 0 ? static_cast<size_t>(size) : 0);
        buffer = static_cast<Char*>(std::malloc(n * sizeof(Char)));
        if (!buffer) { Errno() = kENOMEM; return nullptr; }
    } else if (size <= 0 || s.size() + 1 > static_cast<size_t>(size)) {
        Errno() = kERANGE;
        return nullptr;
    }
    std::memcpy(buffer, s.c_str(), (s.size() + 1) * sizeof(Char));
    return buffer;
}

char* MSABI Getcwd(char* buffer, int size) {
    const std::u16string w = CurrentDir();
    if (w.empty()) { FailFromLinux(); return nullptr; }
    return PutString(Utf16ToUtf8(w.c_str()), buffer, size);
}
wchar* MSABI WGetcwd(wchar* buffer, int size) {
    const std::u16string w = CurrentDir();
    if (w.empty()) { FailFromLinux(); return nullptr; }
    return PutString(w, buffer, size);
}

// _fullpath: an absolute Windows path, with "." and ".." resolved by name (the file need not exist).
std::u16string FullPath(const std::string& linuxPath) { return WidePathFromLinux(AbsoluteLinuxPath(linuxPath)); }

char* MSABI FullPathA(char* buffer, const char* path, size_t size) {
    const std::u16string w = FullPath(path && *path ? LinuxPathFromAnsi(path) : std::string("."));
    if (w.empty()) { FailFromLinux(); return nullptr; }
    return PutString(Utf16ToUtf8(w.c_str()), buffer, buffer ? static_cast<int>(size) : 0);
}
wchar* MSABI WFullPath(wchar* buffer, const wchar* path, size_t size) {
    const std::u16string w = FullPath(path && *path ? LinuxPathFromWide(path) : std::string("."));
    if (w.empty()) { FailFromLinux(); return nullptr; }
    return PutString(w, buffer, buffer ? static_cast<int>(size) : 0);
}

// ---- _findfirst / _findnext ----

constexpr unsigned kARdOnly = 0x01, kAHidden = 0x02, kASubdir = 0x10, kAArch = 0x20;

struct FindState {
    std::string dir;
    std::vector<std::string> names;  // paths.hpp's MatchingNames
    size_t next = 0;
};

// Microsoft's struct _finddata64_t / _wfinddata64_t: attrib, three __time64_t, __int64 size, name[260].
template <typename Char>
struct MsFindData64 {
    uint32_t attrib;
    int64_t time_create, time_access, time_write;
    int64_t size;
    Char name[260];
};
static_assert(sizeof(MsFindData64<char>) == 304, "struct _finddata64_t");
static_assert(sizeof(MsFindData64<wchar>) == 560, "struct _wfinddata64_t");

template <typename Char>
bool Fill(FindState& f, MsFindData64<Char>* out) {
    while (f.next < f.names.size()) {
        const std::string& name = f.names[f.next++];
        struct stat st;
        if (stat((f.dir + "/" + name).c_str(), &st) != 0) continue;
        std::memset(out, 0, sizeof *out);
        uint32_t attrib = S_ISDIR(st.st_mode) ? kASubdir : kAArch;
        if (!(st.st_mode & S_IWUSR)) attrib |= kARdOnly;
        if (name.size() > 1 && name[0] == '.' && name != "..") attrib |= kAHidden;
        out->attrib = attrib;
        out->time_create = st.st_ctime;
        out->time_access = st.st_atime;
        out->time_write = st.st_mtime;
        out->size = S_ISDIR(st.st_mode) ? 0 : st.st_size;
        std::basic_string<Char> n;
        if (sizeof(Char) == 1) for (char c : name) n += static_cast<Char>(c);
        else for (char16_t c : Utf8ToUtf16(name)) n += static_cast<Char>(c);
        if (n.size() > 259) n.resize(259);
        std::memcpy(out->name, n.c_str(), (n.size() + 1) * sizeof(Char));
        return true;
    }
    return false;
}

template <typename Char>
intptr_t FindFirst(const std::string& linuxSpec, MsFindData64<Char>* out) {
    if (!out) { Errno() = kEINVAL; return -1; }
    auto* f = new FindState;
    if (!MatchingNames(linuxSpec, f->dir, f->names)) {
        FailFromLinux();
        delete f;
        return -1;
    }
    if (!Fill(*f, out)) {  // ENOENT: nothing matches; Win32's last error as FindFirstFile leaves it
        delete f;
        Errno() = 2;
        SetLastErrorValue(2);  // ERROR_FILE_NOT_FOUND
        return -1;
    }
    return reinterpret_cast<intptr_t>(f);
}

template <typename Char>
int FindNext(intptr_t handle, MsFindData64<Char>* out) {
    if (handle == -1 || handle == 0 || !out) { Errno() = kEINVAL; return -1; }
    if (!Fill(*reinterpret_cast<FindState*>(handle), out)) {
        // The end: errno ENOENT (documented), and Win32's last error ERROR_NO_MORE_FILES, which the FindNextFile call
        // underneath Microsoft's _findnext leaves. MinGW's readdir reads it to tell the end from a failure.
        Errno() = 2;
        SetLastErrorValue(18);
        return -1;
    }
    return 0;
}

intptr_t MSABI FindFirst64(const char* spec, MsFindData64<char>* out) {
    return spec ? FindFirst(LinuxPathFromAnsi(spec), out) : (Errno() = kEINVAL, -1);
}
intptr_t MSABI WFindFirst64(const wchar* spec, MsFindData64<wchar>* out) {
    return spec ? FindFirst(LinuxPathFromWide(spec), out) : (Errno() = kEINVAL, -1);
}
int MSABI FindNext64(intptr_t h, MsFindData64<char>* out) { return FindNext(h, out); }
int MSABI WFindNext64(intptr_t h, MsFindData64<wchar>* out) { return FindNext(h, out); }
int MSABI FindClose(intptr_t h) {
    if (h == -1 || h == 0) { Errno() = kEINVAL; return -1; }
    delete reinterpret_cast<FindState*>(h);
    return 0;
}

#define X(name, fn) {"msvcrt.dll", name, reinterpret_cast<void*>(fn)}
const Export kIo[] = {
    X("_open", &Open), X("_wopen", &WOpen), X("_sopen", &SOpen), X("_wsopen", &WSOpen), X("_creat", &Creat),
    X("_read", &Read), X("_write", &Write), X("_close", &Close), X("_lseek", &Lseek), X("_lseeki64", &LseekI64),
    X("_tell", &Tell), X("_telli64", &TellI64), X("_filelength", &FileLength), X("_filelengthi64", &FileLengthI64),
    X("_eof", &Eof), X("_commit", &Commit), X("_chsize", &Chsize), X("_chsize_s", &ChsizeS), X("_dup", &Dup),
    X("_dup2", &Dup2), X("_setmode", &SetMode), X("_isatty", &IsAtty), X("_get_osfhandle", &GetOsfHandle),
    X("_open_osfhandle", &OpenOsfHandle),
    X("_stat64", &Stat64), X("_wstat64", &WStat64), X("_fstat64", &FStat64), X("_stat64i32", &Stat64i32),
    X("_wstat64i32", &WStat64i32), X("_fstat64i32", &FStat64i32), X("_access", &Access), X("_waccess", &WAccess),
    X("_chmod", &Chmod), X("_wchmod", &WChmod), X("_utime64", &Utime64), X("_wutime64", &WUtime64),
    X("_futime64", &FUtime64),
    X("remove", &Remove), X("_wremove", &WRemove), X("_unlink", &Remove), X("_wunlink", &WRemove),
    X("rename", &Rename), X("_wrename", &WRename), X("_mkdir", &Mkdir), X("_wmkdir", &WMkdir), X("_rmdir", &Rmdir),
    X("_wrmdir", &WRmdir), X("_chdir", &Chdir), X("_wchdir", &WChdir), X("_getcwd", &Getcwd), X("_wgetcwd", &WGetcwd),
    X("_fullpath", &FullPathA), X("_wfullpath", &WFullPath),
    X("_findfirst64", &FindFirst64), X("_wfindfirst64", &WFindFirst64), X("_findnext64", &FindNext64),
    X("_wfindnext64", &WFindNext64), X("_findclose", &FindClose),
};
#undef X
const RegisterExports<sizeof(kIo) / sizeof(kIo[0])> gIo(kIo);

}  // namespace
}  // namespace crt
}  // namespace okaywinrun
