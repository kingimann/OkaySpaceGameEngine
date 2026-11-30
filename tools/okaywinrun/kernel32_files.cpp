// okay-winrun's own kernel32: files, text, environment, time, system information, memory blocks and the last error.
//
// Each function follows Microsoft's public documentation of it on learn.microsoft.com: its parameters, return value,
// last-error codes ("System Error Codes") and the structures it fills (WIN32_FILE_ATTRIBUTE_DATA,
// BY_HANDLE_FILE_INFORMATION, WIN32_FIND_DATAW, FILETIME: 100-nanosecond intervals since 1601-01-01 UTC, SYSTEMTIME,
// TIME_ZONE_INFORMATION, SYSTEM_INFO, MEMORYSTATUSEX), and the flag values named next to the code. The code is our own,
// on Linux system calls. File names follow paths.hpp's rule; code pages are codepage.hpp's.
#include "codepage.hpp"
#include "files.hpp"
#include "handles.hpp"
#include "msvcrt.hpp"
#include "paths.hpp"
#include "share.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/resource.h>
#include <sys/sysinfo.h>
#include <unistd.h>
#include <vector>

#define WINAPI __attribute__((ms_abi))

extern char** environ;

namespace okaywinrun {

FileObject::~FileObject() {
    ShareRemove(shareToken);
    if (owns && fd > 2) {
        ForgetLocks(fd);
        close(fd);
    }
    if (deleteOnClose && !path.empty()) unlink(path.c_str());
}

int FdOfHandle(void* h) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(h);
    if (v >= kConsoleHandleBase && v <= kConsoleHandleBase + 2) return static_cast<int>(v - kConsoleHandleBase);
    auto f = HandleAs<FileObject>(h);
    return f ? f->fd : -1;
}

void* NewFileHandle(int fd, bool owns, const std::string& path) {
    auto f = std::make_shared<FileObject>();
    f->fd = fd;
    f->owns = owns;
    f->path = path;
    return NewHandle(f);
}

// ---- memory blocks (files.hpp): GlobalAlloc / LocalAlloc; fixed memory, so the handle is the pointer ----
// Each block starts with a 16-byte header holding its size, for GlobalSize / LocalSize.
// GMEM_ZEROINIT and LMEM_ZEROINIT: 0x40.
void* AllocBlock(uint32_t flags, uint64_t bytes) {
    auto* p = static_cast<uint8_t*>((flags & 0x40u) ? std::calloc(1, bytes + 16) : std::malloc(bytes + 16));
    if (!p) { SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
    std::memcpy(p, &bytes, 8);
    return p + 16;
}
void* FreeBlock(void* h) {
    if (h) std::free(static_cast<uint8_t*>(h) - 16);
    return nullptr;  // documented: null on success
}
uint64_t BlockSize(void* h) {
    uint64_t n = 0;
    if (h) std::memcpy(&n, static_cast<uint8_t*>(h) - 16, 8);
    return n;
}

namespace {

using BOOL = int;
using DWORD = uint32_t;
using HANDLE = void*;
using wchar = char16_t;

const HANDLE kInvalidHandle = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1));

// System error codes used here.
constexpr DWORD kErrorSuccess = 0, kErrorFileNotFound = 2, kErrorPathNotFound = 3, kErrorTooManyOpen = 4,
                kErrorAccessDenied = 5, kErrorNoMoreFiles = 18, kErrorSharingViolation = 32, kErrorHandleEof = 38,
                kErrorFileExists = 80, kErrorInsufficientBuffer = 122, kErrorDirNotEmpty = 145,
                kErrorAlreadyExists = 183, kErrorEnvVarNotFound = 203, kErrorNoMoreItems = 259,
                kErrorMrMidNotFound = 317, kErrorNoUnicodeTranslation = 1113, kErrorNegativeSeek = 131,
                kErrorDiskFull = 112, kErrorNotSameDevice = 17, kErrorDirectory = 267;

DWORD ErrorFromErrno(int e) {
    switch (e) {
        case 0: return kErrorSuccess;
        case ENOENT: return kErrorFileNotFound;
        case ENOTDIR: return kErrorPathNotFound;
        case EACCES: case EPERM: case EROFS: case EISDIR: return kErrorAccessDenied;
        case EEXIST: return kErrorAlreadyExists;
        case ENOTEMPTY: return kErrorDirNotEmpty;
        case EMFILE: case ENFILE: return kErrorTooManyOpen;
        case EBADF: return kErrorInvalidHandle;
        case ENOMEM: return kErrorNotEnoughMemory;
        case ENOSPC: return kErrorDiskFull;
        case EXDEV: return kErrorNotSameDevice;
        case EBUSY: return kErrorSharingViolation;
        default: return kErrorInvalidParameter;
    }
}

BOOL Fail(DWORD code) {
    SetLastErrorValue(code);
    return 0;
}
BOOL FailErrno() { return Fail(ErrorFromErrno(errno)); }

// ---- the last error ----

DWORD WINAPI GetLastError() { return LastErrorValue(); }
void WINAPI SetLastError(DWORD code) { SetLastErrorValue(code); }

// ---- times ----

constexpr int64_t kUnixEpochIn1601 = 116444736000000000LL;  // 1970-01-01 as a FILETIME

uint64_t FileTimeOf(const struct timespec& ts) {
    return static_cast<uint64_t>(kUnixEpochIn1601 + static_cast<int64_t>(ts.tv_sec) * 10000000LL + ts.tv_nsec / 100);
}
void PutFileTime(void* at, uint64_t ft) {
    const uint32_t lo = static_cast<uint32_t>(ft), hi = static_cast<uint32_t>(ft >> 32);
    std::memcpy(at, &lo, 4);
    std::memcpy(static_cast<char*>(at) + 4, &hi, 4);
}
uint64_t ReadFileTime(const void* at) {
    uint32_t lo, hi;
    std::memcpy(&lo, at, 4);
    std::memcpy(&hi, static_cast<const char*>(at) + 4, 4);
    return (static_cast<uint64_t>(hi) << 32) | lo;
}

struct SystemTime {
    uint16_t wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
};

SystemTime FromParts(const struct tm& t, long ms) {
    return SystemTime{static_cast<uint16_t>(t.tm_year + 1900), static_cast<uint16_t>(t.tm_mon + 1),
                      static_cast<uint16_t>(t.tm_wday), static_cast<uint16_t>(t.tm_mday),
                      static_cast<uint16_t>(t.tm_hour), static_cast<uint16_t>(t.tm_min),
                      static_cast<uint16_t>(t.tm_sec), static_cast<uint16_t>(ms)};
}

void WINAPI GetSystemTimeAsFileTime(void* out) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    PutFileTime(out, FileTimeOf(ts));
}

void SystemTimeNow(SystemTime* out, bool local) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm parts;
    if (local) localtime_r(&ts.tv_sec, &parts);
    else gmtime_r(&ts.tv_sec, &parts);
    *out = FromParts(parts, ts.tv_nsec / 1000000);
}
void WINAPI GetSystemTime(SystemTime* out) { if (out) SystemTimeNow(out, false); }
void WINAPI GetLocalTime(SystemTime* out) { if (out) SystemTimeNow(out, true); }

BOOL WINAPI FileTimeToSystemTime(const void* ft, SystemTime* out) {
    if (!ft || !out) return Fail(kErrorInvalidParameter);
    const uint64_t v = ReadFileTime(ft);
    if (v > 0x7FFFFFFFFFFFFFFFull) return Fail(kErrorInvalidParameter);
    const int64_t unix100 = static_cast<int64_t>(v) - kUnixEpochIn1601;
    int64_t secs = unix100 / 10000000LL, rest = unix100 % 10000000LL;
    if (rest < 0) { rest += 10000000LL; --secs; }
    const time_t tt = static_cast<time_t>(secs);
    struct tm parts;
    if (!gmtime_r(&tt, &parts)) return Fail(kErrorInvalidParameter);
    *out = FromParts(parts, static_cast<long>(rest / 10000));
    return 1;
}

BOOL WINAPI SystemTimeToFileTime(const SystemTime* st, void* ft) {
    if (!st || !ft || st->wMonth < 1 || st->wMonth > 12 || st->wDay < 1 || st->wDay > 31 || st->wHour > 23 ||
        st->wMinute > 59 || st->wSecond > 59 || st->wMilliseconds > 999 || st->wYear < 1601)
        return Fail(kErrorInvalidParameter);
    struct tm parts{};
    parts.tm_year = st->wYear - 1900;
    parts.tm_mon = st->wMonth - 1;
    parts.tm_mday = st->wDay;
    parts.tm_hour = st->wHour;
    parts.tm_min = st->wMinute;
    parts.tm_sec = st->wSecond;
    const time_t secs = timegm(&parts);
    PutFileTime(ft, static_cast<uint64_t>(kUnixEpochIn1601 + static_cast<int64_t>(secs) * 10000000LL + st->wMilliseconds * 10000LL));
    return 1;
}

// FileTimeToLocalFileTime / LocalFileTimeToFileTime: as Microsoft documents, with the zone's offset now (daylight time
// included), not the offset at the given date.
int64_t OffsetNow100ns() {
    tzset();
    const time_t now = std::time(nullptr);
    struct tm parts;
    localtime_r(&now, &parts);
    return static_cast<int64_t>(parts.tm_gmtoff) * 10000000LL;
}
BOOL WINAPI FileTimeToLocalFileTime(const void* utc, void* local) {
    if (!utc || !local) return Fail(kErrorInvalidParameter);
    PutFileTime(local, static_cast<uint64_t>(static_cast<int64_t>(ReadFileTime(utc)) + OffsetNow100ns()));
    return 1;
}
BOOL WINAPI LocalFileTimeToFileTime(const void* local, void* utc) {
    if (!local || !utc) return Fail(kErrorInvalidParameter);
    PutFileTime(utc, static_cast<uint64_t>(static_cast<int64_t>(ReadFileTime(local)) - OffsetNow100ns()));
    return 1;
}

// TIME_ZONE_INFORMATION: Bias, StandardName[32], StandardDate, StandardBias, DaylightName[32], DaylightDate,
// DaylightBias (172 bytes). A zone without daylight time answers TIME_ZONE_ID_UNKNOWN (0); else STANDARD (1) or
// DAYLIGHT (2) for now. The daylight dates are left zero: okay-winrun does not know the rules of the zone.
struct TimeZoneInformation {
    int32_t Bias;
    wchar StandardName[32];
    SystemTime StandardDate;
    int32_t StandardBias;
    wchar DaylightName[32];
    SystemTime DaylightDate;
    int32_t DaylightBias;
};
static_assert(sizeof(TimeZoneInformation) == 172, "TIME_ZONE_INFORMATION is 172 bytes");

void PutName(wchar* dst, const std::string& name) {
    const std::u16string w = Utf8ToUtf16(name);
    const size_t n = std::min<size_t>(w.size(), 31);
    std::memcpy(dst, w.data(), n * sizeof(wchar));
    dst[n] = 0;
}

DWORD WINAPI GetTimeZoneInformation(TimeZoneInformation* out) {
    if (!out) { SetLastErrorValue(kErrorInvalidParameter); return 0xFFFFFFFF; }
    std::memset(out, 0, sizeof *out);
    tzset();
    const time_t now = std::time(nullptr);
    struct tm parts;
    localtime_r(&now, &parts);
    const bool utc = parts.tm_gmtoff == 0 && daylight == 0;
    out->Bias = static_cast<int32_t>(timezone / 60);  // minutes west of UTC, as Windows' Bias
    PutName(out->StandardName, utc ? "Greenwich Standard Time" : tzname[0]);
    PutName(out->DaylightName, utc ? "Greenwich Daylight Time" : tzname[1]);
    out->DaylightBias = daylight ? -60 : 0;
    if (!daylight) return 0;
    return parts.tm_isdst > 0 ? 2 : 1;
}

// QueryPerformanceCounter ticks at 10 MHz (QueryPerformanceFrequency's answer), from the monotonic clock.
BOOL WINAPI QueryPerformanceCounter(int64_t* out) {
    if (!out) return Fail(kErrorInvalidParameter);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    *out = static_cast<int64_t>(ts.tv_sec) * 10000000LL + ts.tv_nsec / 100;
    return 1;
}
BOOL WINAPI QueryPerformanceFrequency(int64_t* out) {
    if (!out) return Fail(kErrorInvalidParameter);
    *out = 10000000LL;
    return 1;
}
uint64_t WINAPI GetTickCount64() {
    struct timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec / 1000000);
}
DWORD WINAPI GetTickCount() { return static_cast<DWORD>(GetTickCount64()); }

// ---- files ----

// CreateFileW's numbers.
constexpr DWORD kGenericRead = 0x80000000, kGenericWrite = 0x40000000, kGenericAll = 0x10000000;
constexpr DWORD kFileReadData = 0x1, kFileWriteData = 0x2, kFileAppendData = 0x4;
constexpr DWORD kCreateNew = 1, kCreateAlways = 2, kOpenExisting = 3, kOpenAlways = 4, kTruncateExisting = 5;
constexpr DWORD kFlagDeleteOnClose = 0x04000000, kFlagBackupSemantics = 0x02000000;
constexpr DWORD kAttrReadOnly = 0x1, kAttrHidden = 0x2, kAttrDirectory = 0x10, kAttrArchive = 0x20;

std::string SpecialName(const std::string& p) {
    std::string lower;
    for (char c : p) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "nul") return "/dev/null";
    if (lower == "conout$") return "/dev/stdout";
    if (lower == "conin$") return "/dev/stdin";
    return p;
}

// FILE_FLAG_OPEN_REPARSE_POINT: a symbolic link is opened itself, not what it points at.
constexpr DWORD kFlagOpenReparsePoint = 0x00200000;

// Records an open in the sharing table (share.hpp) once it has a descriptor.
HANDLE NewSharedFileHandle(int fd, const std::string& path, uint32_t shareAccess, DWORD share, bool deleteOnClose) {
    auto f = std::make_shared<FileObject>();
    f->fd = fd;
    f->path = path;
    f->deleteOnClose = deleteOnClose;
    struct stat st;
    // Files, folders and links share; a device (NUL, the console) does not.
    if (fstat(fd, &st) == 0 && (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode)))
        f->shareToken = ShareAdd(st.st_dev, st.st_ino, shareAccess, share);
    return NewHandle(f);
}

HANDLE OpenFile(const std::string& path, DWORD access, DWORD share, DWORD disposition, DWORD flags) {
    const bool wantRead = access & (kGenericRead | kGenericAll | kFileReadData);
    const bool wantWrite = access & (kGenericWrite | kGenericAll | kFileWriteData | kFileAppendData);
    const bool deleteOnClose = (flags & kFlagDeleteOnClose) != 0;
    const uint32_t shareAccess = ShareAccessOf(access) | (deleteOnClose ? kShareDelete : 0);
    ShareGuard guard(ShareablePath(path.c_str()));  // no other thread opens this file between the check and the record
    struct stat st;
    if ((flags & kFlagOpenReparsePoint) && lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) {
        // The link itself: a descriptor that names it (for its information, times and deleting), not one to read.
        if (disposition == kCreateNew) { SetLastErrorValue(kErrorFileExists); return kInvalidHandle; }
        if (!ShareFits(st.st_dev, st.st_ino, shareAccess, share)) { SetLastErrorValue(kErrorSharingViolation); return kInvalidHandle; }
        const int fd = open(path.c_str(), O_PATH | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) { FailErrno(); return kInvalidHandle; }
        HANDLE h = NewSharedFileHandle(fd, path, shareAccess, share, deleteOnClose);
        if (!h) { close(fd); SetLastErrorValue(kErrorTooManyOpen); return kInvalidHandle; }
        SetLastErrorValue(kErrorSuccess);
        return h;
    }
    const bool exists = stat(path.c_str(), &st) == 0;
    if (exists && disposition != kCreateNew && !ShareFits(st.st_dev, st.st_ino, shareAccess, share)) {
        SetLastErrorValue(kErrorSharingViolation);  // checked before opening, so CREATE_ALWAYS truncates nothing
        return kInvalidHandle;
    }
    if (exists && S_ISDIR(st.st_mode)) {
        // A directory opens only with FILE_FLAG_BACKUP_SEMANTICS (for its information and times).
        if (!(flags & kFlagBackupSemantics)) { SetLastErrorValue(kErrorAccessDenied); return kInvalidHandle; }
        const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) { FailErrno(); return kInvalidHandle; }
        HANDLE h = NewSharedFileHandle(fd, path, shareAccess, share, false);
        if (!h) { close(fd); SetLastErrorValue(kErrorTooManyOpen); return kInvalidHandle; }
        SetLastErrorValue(kErrorSuccess);
        return h;
    }
    int oflags = O_CLOEXEC | (wantRead && wantWrite ? O_RDWR : wantWrite ? O_WRONLY : O_RDONLY);
    switch (disposition) {
        case kCreateNew: oflags |= O_CREAT | O_EXCL; break;
        case kCreateAlways: oflags |= O_CREAT | O_TRUNC; break;
        case kOpenExisting: break;
        case kOpenAlways: oflags |= O_CREAT; break;
        case kTruncateExisting:
            if (!wantWrite) { SetLastErrorValue(kErrorInvalidParameter); return kInvalidHandle; }
            oflags |= O_TRUNC;
            break;
        default: SetLastErrorValue(kErrorInvalidParameter); return kInvalidHandle;
    }
    if ((access & kFileAppendData) && !(access & (kFileWriteData | kGenericWrite | kGenericAll))) oflags |= O_APPEND;
    const int fd = open(path.c_str(), oflags, 0666);
    if (fd < 0) {
        if (errno == EEXIST) SetLastErrorValue(kErrorFileExists);
        else if (errno == ENOENT) {
            // ERROR_PATH_NOT_FOUND when the folder itself is missing.
            const size_t cut = path.find_last_of('/');
            const std::string dir = cut == std::string::npos ? "." : (cut == 0 ? "/" : path.substr(0, cut));
            struct stat ds;
            SetLastErrorValue(stat(dir.c_str(), &ds) == 0 ? kErrorFileNotFound : kErrorPathNotFound);
        } else FailErrno();
        return kInvalidHandle;
    }
    HANDLE h = NewSharedFileHandle(fd, path, shareAccess, share, deleteOnClose);
    if (!h) { close(fd); SetLastErrorValue(kErrorTooManyOpen); return kInvalidHandle; }
    // CREATE_ALWAYS and OPEN_ALWAYS on a file that was there succeed with ERROR_ALREADY_EXISTS.
    SetLastErrorValue(exists && (disposition == kCreateAlways || disposition == kOpenAlways) ? kErrorAlreadyExists : kErrorSuccess);
    return h;
}

HANDLE WINAPI CreateFileW(const wchar* name, DWORD access, DWORD share, void* /*security*/, DWORD disposition,
                          DWORD flags, HANDLE /*templateFile*/) {
    if (!name || !*name) { SetLastErrorValue(kErrorPathNotFound); return kInvalidHandle; }
    return OpenFile(SpecialName(LinuxPathFromWide(name)), access, share, disposition, flags);
}
HANDLE WINAPI CreateFileA(const char* name, DWORD access, DWORD share, void* security, DWORD disposition, DWORD flags,
                          HANDLE templateFile) {
    if (!name || !*name) { SetLastErrorValue(kErrorPathNotFound); return kInvalidHandle; }
    (void)security; (void)templateFile;
    return OpenFile(SpecialName(LinuxPathFromAnsi(name)), access, share, disposition, flags);
}

int FdOrFail(HANDLE h) {
    const int fd = FdOfHandle(h);
    if (fd < 0) SetLastErrorValue(kErrorInvalidHandle);
    return fd;
}

// ReadFile: from the file pointer, or (an OVERLAPPED on a file) from its offset, as share.hpp's OverlappedPosition says.
// A range another handle has locked (LockFileEx) gives ERROR_LOCK_VIOLATION. At the end of a file a read through an
// OVERLAPPED fails with ERROR_HANDLE_EOF; without one it succeeds with zero bytes (Microsoft's "Testing for the End of
// a File").
BOOL WINAPI ReadFile(HANDLE h, void* buffer, DWORD count, DWORD* read, void* overlapped) {
    if (read) *read = 0;
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    const int64_t at = OverlappedPosition(overlapped, fd);
    const int64_t pos = at >= 0 ? at : lseek(fd, 0, SEEK_CUR);
    if (pos >= 0 && RangeLockedAgainst(fd, static_cast<uint64_t>(pos), count, false)) return Fail(33);
    ssize_t n;
    do n = at >= 0 ? ::pread(fd, buffer, count, at) : ::read(fd, buffer, count); while (n < 0 && errno == EINTR);
    if (n < 0) return FailErrno();
    if (read) *read = static_cast<DWORD>(n);
    if (at >= 0) {
        lseek(fd, at + n, SEEK_SET);
        if (n == 0 && count > 0) {
            OverlappedDone(overlapped, 0xC0000011u, 0);  // STATUS_END_OF_FILE
            return Fail(kErrorHandleEof);
        }
        OverlappedDone(overlapped, 0, static_cast<uint64_t>(n));
        return 1;
    }
    if (n == 0 && count > 0) {  // the end of a pipe (its writer gone) is ERROR_BROKEN_PIPE, as documented for pipes
        struct stat st;
        if (fstat(fd, &st) == 0 && S_ISFIFO(st.st_mode)) return Fail(109);
    }
    if (overlapped) OverlappedDone(overlapped, 0, static_cast<uint64_t>(n));
    return 1;  // the end of the file is a successful read of zero bytes
}

int64_t Seek(int fd, int64_t distance, DWORD method) {
    if (method > 2) { SetLastErrorValue(kErrorInvalidParameter); return -1; }
    const int whence = method == 0 ? SEEK_SET : method == 1 ? SEEK_CUR : SEEK_END;
    const off_t r = lseek(fd, distance, whence);
    if (r < 0) { SetLastErrorValue(errno == EINVAL ? kErrorNegativeSeek : ErrorFromErrno(errno)); return -1; }
    return r;
}

DWORD WINAPI SetFilePointer(HANDLE h, int32_t low, int32_t* high, DWORD method) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0xFFFFFFFF;
    const int64_t distance = high ? (static_cast<int64_t>(*high) << 32) | static_cast<uint32_t>(low) : low;
    const int64_t r = Seek(fd, distance, method);
    if (r < 0) return 0xFFFFFFFF;  // INVALID_SET_FILE_POINTER
    if (high) *high = static_cast<int32_t>(r >> 32);
    SetLastErrorValue(kErrorSuccess);
    return static_cast<DWORD>(r);
}

BOOL WINAPI SetFilePointerEx(HANDLE h, int64_t distance, int64_t* newPos, DWORD method) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    const int64_t r = Seek(fd, distance, method);
    if (r < 0) return 0;
    if (newPos) *newPos = r;
    return 1;
}

BOOL WINAPI SetEndOfFile(HANDLE h) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    const off_t here = lseek(fd, 0, SEEK_CUR);
    if (here < 0 || ftruncate(fd, here) != 0) return FailErrno();
    return 1;
}

// GetFileTime / SetFileTime (Microsoft's documentation): creation, last-access and last-write FILETIMEs of an open
// file. A null pointer leaves that time alone, as does 0xFFFFFFFF'FFFFFFFF (which only stops later updates on Windows).
// Linux keeps no creation time to set: it is accepted and not stored (GetFileTime reports the status-change time).
BOOL WINAPI GetFileTime(HANDLE h, void* creation, void* access, void* write) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) != 0) return FailErrno();
    if (creation) PutFileTime(creation, FileTimeOf(st.st_ctim));
    if (access) PutFileTime(access, FileTimeOf(st.st_atim));
    if (write) PutFileTime(write, FileTimeOf(st.st_mtim));
    return 1;
}
BOOL WINAPI SetFileTime(HANDLE h, const void* /*creation*/, const void* access, const void* write) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    struct timespec times[2];
    const void* given[2] = {access, write};
    for (int i = 0; i < 2; ++i) {
        times[i].tv_sec = 0;
        times[i].tv_nsec = UTIME_OMIT;
        if (!given[i]) continue;
        const uint64_t ft = ReadFileTime(given[i]);
        if (ft == 0xFFFFFFFFFFFFFFFFull) continue;
        const int64_t t = static_cast<int64_t>(ft) - kUnixEpochIn1601;
        times[i].tv_sec = static_cast<time_t>(t >= 0 ? t / 10000000LL : (t - 9999999) / 10000000LL);
        times[i].tv_nsec = static_cast<long>((t - static_cast<int64_t>(times[i].tv_sec) * 10000000LL) * 100);
    }
    if (futimens(fd, times) != 0) return FailErrno();
    return 1;
}

BOOL WINAPI FlushFileBuffers(HANDLE h) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    if (fsync(fd) != 0 && errno != EINVAL) return FailErrno();
    return 1;
}

BOOL WINAPI GetFileSizeEx(HANDLE h, int64_t* size) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) != 0) return FailErrno();
    if (size) *size = st.st_size;
    return 1;
}

DWORD WINAPI GetFileSize(HANDLE h, DWORD* high) {
    int64_t size = 0;
    if (!GetFileSizeEx(h, &size)) return 0xFFFFFFFF;
    if (high) *high = static_cast<DWORD>(size >> 32);
    SetLastErrorValue(kErrorSuccess);
    return static_cast<DWORD>(size);
}

// FILE_TYPE_UNKNOWN 0, DISK 1, CHAR 2, PIPE 3.
DWORD WINAPI GetFileType(HANDLE h) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) != 0) { FailErrno(); return 0; }
    SetLastErrorValue(kErrorSuccess);
    if (S_ISCHR(st.st_mode)) return 2;
    if (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode)) return 3;
    return 1;
}

DWORD AttributesOf(const struct stat& st, const std::string& path) {
    DWORD a = S_ISDIR(st.st_mode) ? kAttrDirectory : kAttrArchive;
    if (!(st.st_mode & S_IWUSR)) a |= kAttrReadOnly;
    const size_t cut = path.find_last_of('/');
    const std::string base = cut == std::string::npos ? path : path.substr(cut + 1);
    if (base.size() > 1 && base[0] == '.' && base != "..") a |= kAttrHidden;
    return a;
}

bool LinkToFolder(const std::string& path);

// FILE_ATTRIBUTE_REPARSE_POINT and IO_REPARSE_TAG_SYMLINK: how Windows shows a symbolic link (the link's own attributes,
// with FILE_ATTRIBUTE_DIRECTORY when it leads to a folder, and the tag in WIN32_FIND_DATAW's dwReserved0).
constexpr DWORD kAttrReparsePoint = 0x400, kTagSymlink = 0xA000000Cu;

// The attributes of the entry itself, a symbolic link not followed (GetFileAttributesW, GetFileAttributesExW and
// FindFirstFileW report a link, not what it points at). `st` is the entry's own lstat.
DWORD EntryAttributes(const std::string& path, const struct stat& st) {
    if (!S_ISLNK(st.st_mode)) return AttributesOf(st, path);
    DWORD a = kAttrReparsePoint | (LinkToFolder(path) ? kAttrDirectory : kAttrArchive);
    const size_t cut = path.find_last_of('/');
    const std::string base = cut == std::string::npos ? path : path.substr(cut + 1);
    if (base.size() > 1 && base[0] == '.' && base != "..") a |= kAttrHidden;
    return a;
}

bool StatOrFail(const std::string& path, struct stat& st, bool followLink = true) {
    if ((followLink ? stat(path.c_str(), &st) : lstat(path.c_str(), &st)) == 0) return true;
    if (errno == ENOENT) {
        const size_t cut = path.find_last_of('/');
        const std::string dir = cut == std::string::npos ? "." : (cut == 0 ? "/" : path.substr(0, cut));
        struct stat ds;
        SetLastErrorValue(stat(dir.c_str(), &ds) == 0 ? kErrorFileNotFound : kErrorPathNotFound);
    } else {
        FailErrno();
    }
    return false;
}

DWORD WINAPI GetFileAttributesW(const wchar* name) {
    struct stat st;
    if (!name) { SetLastErrorValue(kErrorInvalidParameter); return 0xFFFFFFFF; }
    const std::string path = LinuxPathFromWide(name);
    if (!StatOrFail(path, st, false)) return 0xFFFFFFFF;  // INVALID_FILE_ATTRIBUTES
    return EntryAttributes(path, st);
}
DWORD WINAPI GetFileAttributesA(const char* name) {
    struct stat st;
    if (!name) { SetLastErrorValue(kErrorInvalidParameter); return 0xFFFFFFFF; }
    const std::string path = LinuxPathFromAnsi(name);
    if (!StatOrFail(path, st, false)) return 0xFFFFFFFF;
    return EntryAttributes(path, st);
}

// WIN32_FILE_ATTRIBUTE_DATA: dwFileAttributes, ftCreationTime, ftLastAccessTime, ftLastWriteTime, nFileSizeHigh,
// nFileSizeLow (36 bytes; the FILETIMEs are two DWORDs, so there is no padding).
BOOL WINAPI GetFileAttributesExW(const wchar* name, int level, void* out) {
    if (!name || !out || level != 0) return Fail(kErrorInvalidParameter);  // GetFileExInfoStandard only
    struct stat st;
    const std::string path = LinuxPathFromWide(name);
    if (!StatOrFail(path, st, false)) return 0;
    auto* p = static_cast<uint8_t*>(out);
    const DWORD attrs = EntryAttributes(path, st);
    std::memcpy(p, &attrs, 4);
    PutFileTime(p + 4, FileTimeOf(st.st_ctim));
    PutFileTime(p + 12, FileTimeOf(st.st_atim));
    PutFileTime(p + 20, FileTimeOf(st.st_mtim));
    const uint64_t size = S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) ? 0 : static_cast<uint64_t>(st.st_size);
    const DWORD hi = static_cast<DWORD>(size >> 32), lo = static_cast<DWORD>(size);
    std::memcpy(p + 28, &hi, 4);
    std::memcpy(p + 32, &lo, 4);
    return 1;
}
// CompareFileTime: -1, 0 or 1 as the first FILETIME (low then high 32 bits) is earlier, the same or later.
int32_t WINAPI CompareFileTime(const uint32_t* a, const uint32_t* b) {
    if (!a || !b) return 0;
    const uint64_t x = (static_cast<uint64_t>(a[1]) << 32) | a[0], y = (static_cast<uint64_t>(b[1]) << 32) | b[0];
    return x < y ? -1 : x > y ? 1 : 0;
}
// SetFileAttributesW / A: FILE_ATTRIBUTE_READONLY (1) takes the write permissions away, its absence gives the owner
// write permission back; the other attributes (hidden, system, archive, ...) have no Linux meaning and are accepted.
BOOL SetAttributesUtf8(const std::string& path, DWORD attrs) {
    struct stat st;
    if (!StatOrFail(path, st)) return 0;
    mode_t mode = st.st_mode & 07777;
    mode = (attrs & 0x1) ? (mode & ~static_cast<mode_t>(0222)) : (mode | S_IWUSR);
    if (chmod(path.c_str(), mode) != 0) return FailErrno();
    return 1;
}
BOOL WINAPI SetFileAttributesW(const wchar* name, DWORD attrs) {
    if (!name) return Fail(kErrorInvalidParameter);
    return SetAttributesUtf8(LinuxPathFromWide(name), attrs);
}
BOOL WINAPI SetFileAttributesA(const char* name, DWORD attrs) {
    if (!name) return Fail(kErrorInvalidParameter);
    return SetAttributesUtf8(LinuxPathFromAnsi(name), attrs);
}
BOOL WINAPI GetFileAttributesExA(const char* name, int level, void* out) {
    if (!name) return Fail(kErrorInvalidParameter);
    const std::u16string w = Utf8ToUtf16(name);
    return GetFileAttributesExW(w.c_str(), level, out);
}

// BY_HANDLE_FILE_INFORMATION (52 bytes): attributes, three FILETIMEs, volume serial number, size high/low, number of
// links, file index high/low (the Linux inode number).
BOOL WINAPI GetFileInformationByHandle(HANDLE h, void* out) {
    const int fd = FdOrFail(h);
    if (fd < 0) return 0;
    if (!out) return Fail(kErrorInvalidParameter);
    struct stat st;
    if (fstat(fd, &st) != 0) return FailErrno();
    auto f = HandleAs<FileObject>(h);
    auto* p = static_cast<uint8_t*>(out);
    const DWORD attrs = S_ISLNK(st.st_mode) && f ? EntryAttributes(f->path, st) : AttributesOf(st, f ? f->path : std::string());
    const DWORD serial = static_cast<DWORD>(st.st_dev);
    const uint64_t size = S_ISDIR(st.st_mode) ? 0 : static_cast<uint64_t>(st.st_size);
    const DWORD sizeHi = static_cast<DWORD>(size >> 32), sizeLo = static_cast<DWORD>(size);
    const DWORD links = static_cast<DWORD>(st.st_nlink);
    const DWORD indexHi = static_cast<DWORD>(static_cast<uint64_t>(st.st_ino) >> 32), indexLo = static_cast<DWORD>(st.st_ino);
    std::memcpy(p, &attrs, 4);
    PutFileTime(p + 4, FileTimeOf(st.st_ctim));
    PutFileTime(p + 12, FileTimeOf(st.st_atim));
    PutFileTime(p + 20, FileTimeOf(st.st_mtim));
    std::memcpy(p + 28, &serial, 4);
    std::memcpy(p + 32, &sizeHi, 4);
    std::memcpy(p + 36, &sizeLo, 4);
    std::memcpy(p + 40, &links, 4);
    std::memcpy(p + 44, &indexHi, 4);
    std::memcpy(p + 48, &indexLo, 4);
    return 1;
}

// Whether a symbolic link leads to a folder (a "directory link" on Windows, which carries FILE_ATTRIBUTE_DIRECTORY).
bool LinkToFolder(const std::string& path) {
    struct stat t;
    return stat(path.c_str(), &t) == 0 && S_ISDIR(t.st_mode);
}

// DeleteFileW: a file, or a symbolic link to a file (the link goes, not what it points at). A folder, a link to a
// folder and a read-only file give ERROR_ACCESS_DENIED; a file another handle has open without FILE_SHARE_DELETE gives
// ERROR_SHARING_VIOLATION, as Microsoft documents.
BOOL WINAPI DeleteFileW(const wchar* name) {
    if (!name) return Fail(kErrorInvalidParameter);
    const std::string path = LinuxPathFromWide(name);
    struct stat st;
    if (!StatOrFail(path, st, false)) return 0;
    if (S_ISLNK(st.st_mode)) {
        if (LinkToFolder(path)) return Fail(kErrorAccessDenied);
    } else {
        if (S_ISDIR(st.st_mode)) return Fail(kErrorAccessDenied);
        if (!(st.st_mode & S_IWUSR)) return Fail(kErrorAccessDenied);  // a read-only file is not deleted on Windows
    }
    ShareGuard guard;
    if (!ShareAllowsDelete(path.c_str())) return Fail(kErrorSharingViolation);
    return unlink(path.c_str()) == 0 ? 1 : FailErrno();
}
BOOL WINAPI DeleteFileA(const char* name) {
    if (!name) return Fail(kErrorInvalidParameter);
    const std::u16string w = Utf8ToUtf16(name);
    return DeleteFileW(w.c_str());
}

BOOL CopyUtf8(const std::string& from, const std::string& to, bool failIfExists);

// Makes a rename or a replacement durable: the folder entries of both names (one fsync when they share a folder).
void SyncNames(const std::string& from, const std::string& to) {
    auto folder = [](const std::string& p) {
        const size_t cut = p.find_last_of('/');
        return cut == std::string::npos ? std::string(".") : (cut == 0 ? std::string("/") : p.substr(0, cut));
    };
    const std::string a = folder(to), b = folder(from);
    for (const std::string* dir : {&a, &b}) {
        if (dir == &b && b == a) break;
        const int fd = open(dir->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd >= 0) { fsync(fd); close(fd); }
    }
}

// MoveFileExW's flags: MOVEFILE_REPLACE_EXISTING 0x1, MOVEFILE_COPY_ALLOWED 0x2 (to another volume: copy, then delete
// the source; files only, as documented), MOVEFILE_DELAY_UNTIL_REBOOT 0x4 (there is no restart here: refused with
// ERROR_NOT_SUPPORTED rather than reported as done), MOVEFILE_WRITE_THROUGH 0x8 (returns once the move is on the disk).
// The source must allow deleting (FILE_SHARE_DELETE) to every handle open on it; so must a target that is replaced.
BOOL MoveUtf8(const std::string& from, const std::string& to, DWORD flags) {
    if (flags & 0x4) return Fail(50);  // ERROR_NOT_SUPPORTED
    struct stat st;
    if (!StatOrFail(from, st, false)) return 0;
    ShareGuard guard;
    if (!ShareAllowsDelete(from.c_str())) return Fail(kErrorSharingViolation);
    struct stat target;
    if (lstat(to.c_str(), &target) == 0) {
        const bool same = target.st_dev == st.st_dev && target.st_ino == st.st_ino;
        if (!same) {
            if (!(flags & 0x1)) return Fail(kErrorAlreadyExists);
            if (S_ISDIR(target.st_mode)) return Fail(kErrorAccessDenied);
            if (!ShareAllowsDelete(to.c_str())) return Fail(kErrorAccessDenied);
        }
    }
    if (rename(from.c_str(), to.c_str()) != 0) {
        if (errno != EXDEV) return FailErrno();
        if (!(flags & 0x2) || !S_ISREG(st.st_mode)) return Fail(kErrorNotSameDevice);
        if (!CopyUtf8(from, to, false)) return 0;
        if (unlink(from.c_str()) != 0) return FailErrno();
    }
    if (flags & 0x8) SyncNames(from, to);
    return 1;
}
BOOL WINAPI MoveFileExW(const wchar* from, const wchar* to, DWORD flags) {
    if (!from || !to) return Fail(kErrorInvalidParameter);
    return MoveUtf8(LinuxPathFromWide(from), LinuxPathFromWide(to), flags);
}
BOOL WINAPI MoveFileExA(const char* from, const char* to, DWORD flags) {
    if (!from || !to) return Fail(kErrorInvalidParameter);
    return MoveUtf8(LinuxPathFromAnsi(from), LinuxPathFromAnsi(to), flags);
}
BOOL WINAPI MoveFileW(const wchar* from, const wchar* to) { return MoveFileExW(from, to, 0); }
BOOL WINAPI MoveFileA(const char* from, const char* to) { return MoveFileExA(from, to, 0); }

// ReplaceFileW (Microsoft's documentation): `replacement` takes the place of `replaced`, keeping the replaced file's
// attributes (here its permissions); with a backup name the replaced file is kept under it first. Its errors:
// ERROR_UNABLE_TO_REMOVE_REPLACED (1175: nothing changed), ERROR_UNABLE_TO_MOVE_REPLACEMENT (1176: the replacement is
// still under its own name; with a backup name both files keep their names), ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 (1177:
// the replaced file is now under the backup name, the replacement under its own). REPLACEFILE_WRITE_THROUGH (1) makes it
// durable before returning; the merge and ACL flags (2, 4) have nothing to do here.
BOOL ReplaceUtf8(const std::string& replaced, const std::string& replacement, const std::string* backup, DWORD flags) {
    constexpr DWORD kUnableToRemoveReplaced = 1175, kUnableToMoveReplacement = 1176, kUnableToMoveReplacement2 = 1177;
    struct stat old, repl;
    if (!StatOrFail(replaced, old)) return 0;
    if (!StatOrFail(replacement, repl)) return 0;
    if (S_ISDIR(old.st_mode) || S_ISDIR(repl.st_mode)) return Fail(kErrorAccessDenied);
    ShareGuard guard;
    if (!ShareAllowsDelete(replaced.c_str())) return Fail(kErrorSharingViolation);
    if (!ShareAllowsDelete(replacement.c_str())) return Fail(kErrorSharingViolation);
    chmod(replacement.c_str(), old.st_mode & 07777);
    if (backup) {
        if (rename(replaced.c_str(), backup->c_str()) != 0) return Fail(kUnableToRemoveReplaced);
        if (rename(replacement.c_str(), replaced.c_str()) != 0) return Fail(kUnableToMoveReplacement2);
        if (flags & 1) SyncNames(*backup, replaced);
    } else {
        if (rename(replacement.c_str(), replaced.c_str()) != 0) return Fail(kUnableToMoveReplacement);
    }
    if (flags & 1) SyncNames(replacement, replaced);
    return 1;
}
BOOL WINAPI ReplaceFileW(const wchar* replaced, const wchar* replacement, const wchar* backup, DWORD flags, void* /*exclude*/,
                         void* /*reserved*/) {
    if (!replaced || !replacement) return Fail(kErrorInvalidParameter);
    const std::string b = backup ? LinuxPathFromWide(backup) : std::string();
    return ReplaceUtf8(LinuxPathFromWide(replaced), LinuxPathFromWide(replacement), backup ? &b : nullptr, flags);
}
BOOL WINAPI ReplaceFileA(const char* replaced, const char* replacement, const char* backup, DWORD flags, void* /*exclude*/,
                         void* /*reserved*/) {
    if (!replaced || !replacement) return Fail(kErrorInvalidParameter);
    const std::string b = backup ? LinuxPathFromAnsi(backup) : std::string();
    return ReplaceUtf8(LinuxPathFromAnsi(replaced), LinuxPathFromAnsi(replacement), backup ? &b : nullptr, flags);
}

// CopyFile / CopyFileEx (Microsoft's documentation): the contents, the permissions and the last-write time; with
// failIfExists (COPY_FILE_FAIL_IF_EXISTS) an existing target fails with ERROR_FILE_EXISTS, else it is replaced. A folder
// cannot be copied (ERROR_ACCESS_DENIED). CopyFileEx's progress routine is never called and its cancel flag not read.
BOOL CopyUtf8(const std::string& from, const std::string& to, bool failIfExists) {
    struct stat st;
    if (!StatOrFail(from, st)) return 0;
    if (S_ISDIR(st.st_mode)) return Fail(kErrorAccessDenied);
    const int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) return FailErrno();
    const int out = open(to.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | (failIfExists ? O_EXCL : O_TRUNC), st.st_mode & 0777);
    if (out < 0) {
        const int e = errno;
        close(in);
        if (e == EEXIST) return Fail(kErrorFileExists);
        errno = e;
        return FailErrno();
    }
    char buf[65536];
    bool ok = true;
    for (;;) {
        const ssize_t n = read(in, buf, sizeof buf);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        for (ssize_t done = 0; done < n;) {
            const ssize_t w = write(out, buf + done, static_cast<size_t>(n - done));
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) { ok = false; break; }
            done += w;
        }
        if (!ok) break;
    }
    const int e = errno;
    if (ok) {
        const struct timespec times[2] = {st.st_atim, st.st_mtim};
        futimens(out, times);
        fchmod(out, st.st_mode & 0777);
    }
    close(in);
    if (close(out) != 0) ok = false;
    if (!ok) {
        errno = e;
        return FailErrno();
    }
    return 1;
}
BOOL WINAPI CopyFileW(const wchar* from, const wchar* to, BOOL failIfExists) {
    if (!from || !to) return Fail(kErrorInvalidParameter);
    return CopyUtf8(LinuxPathFromWide(from), LinuxPathFromWide(to), failIfExists != 0);
}
BOOL WINAPI CopyFileA(const char* from, const char* to, BOOL failIfExists) {
    if (!from || !to) return Fail(kErrorInvalidParameter);
    return CopyUtf8(LinuxPathFromAnsi(from), LinuxPathFromAnsi(to), failIfExists != 0);
}
BOOL WINAPI CopyFileExW(const wchar* from, const wchar* to, void* /*progress*/, void* /*data*/, BOOL* /*cancel*/, DWORD flags) {
    if (!from || !to) return Fail(kErrorInvalidParameter);
    return CopyUtf8(LinuxPathFromWide(from), LinuxPathFromWide(to), (flags & 0x1) != 0);
}

BOOL WINAPI CreateHardLinkW(const wchar* newName, const wchar* existing, void* /*security*/) {
    if (!newName || !existing) return Fail(kErrorInvalidParameter);
    if (link(LinuxPathFromWide(existing).c_str(), LinuxPathFromWide(newName).c_str()) != 0) return FailErrno();
    return 1;
}

// CreateSymbolicLinkW / A (Microsoft's documentation): a symbolic link `link` that points at `target`, which keeps its
// form: an absolute target ("C:\\dir") becomes an absolute Linux path, a relative one stays relative to the link's folder.
// Returns a BOOLEAN. SYMBOLIC_LINK_FLAG_DIRECTORY (1) and SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE (2) are accepted;
// other bits are ERROR_INVALID_PARAMETER. Own simplification: a Linux link has no kind of its own, so a link is a
// folder link when it leads to a folder, whatever the flag said; no privilege is asked for.
// The one volume's GUID name (GetVolumeNameForVolumeMountPointW, FindFirstVolumeW, GetFinalPathNameByHandleW).
const char16_t kVolumeName[] = u"\\\\?\\Volume{6f6b6179-7769-6e72-756e-000000000001}\\";

uint8_t LinkUtf8(const std::string& link, const std::string& target, DWORD flags) {
    if (flags & ~DWORD(3)) return static_cast<uint8_t>(Fail(kErrorInvalidParameter));
    if (target.empty() || link.empty()) return static_cast<uint8_t>(Fail(kErrorInvalidParameter));
    if (symlink(target.c_str(), link.c_str()) != 0) {
        if (errno == EEXIST) return static_cast<uint8_t>(Fail(kErrorAlreadyExists));
        if (errno == ENOENT || errno == ENOTDIR) return static_cast<uint8_t>(Fail(kErrorPathNotFound));
        return static_cast<uint8_t>(FailErrno());
    }
    SetLastErrorValue(kErrorSuccess);
    return 1;
}
uint8_t WINAPI CreateSymbolicLinkW(const wchar* link, const wchar* target, DWORD flags) {
    if (!link || !target) return static_cast<uint8_t>(Fail(kErrorInvalidParameter));
    return LinkUtf8(LinuxPathFromWide(link), LinuxPathFromWide(target), flags);
}
uint8_t WINAPI CreateSymbolicLinkA(const char* link, const char* target, DWORD flags) {
    if (!link || !target) return static_cast<uint8_t>(Fail(kErrorInvalidParameter));
    return LinkUtf8(LinuxPathFromAnsi(link), LinuxPathFromAnsi(target), flags);
}

// GetFinalPathNameByHandleW / A (Microsoft's documentation): the name of the open file with every link followed (the
// kernel's own record of what the descriptor opened). The flags: FILE_NAME_NORMALIZED 0 / FILE_NAME_OPENED 8 (the same
// here), and the volume part: VOLUME_NAME_DOS 0 ("\\?\Z:\dir\file"), VOLUME_NAME_GUID 1 ("\\?\Volume{...}\dir\file", the
// one volume's name), VOLUME_NAME_NT 2 ("\Device\HarddiskVolume1\dir\file"), VOLUME_NAME_NONE 4 ("\dir\file"). The result
// is the length without the terminating zero; when the buffer is too small, the size needed with it, and nothing written.
std::u16string FinalName(HANDLE h, DWORD flags, bool& ok) {
    ok = false;
    const auto f = HandleAs<FileObject>(h);
    if (!f || f->fd < 0) { SetLastErrorValue(kErrorInvalidHandle); return {}; }
    if (flags & ~DWORD(0xF) || (flags & 7) == 3 || (flags & 7) > 4) { SetLastErrorValue(kErrorInvalidParameter); return {}; }
    char buf[PATH_MAX + 16];
    const std::string proc = "/proc/self/fd/" + std::to_string(f->fd);
    const ssize_t n = readlink(proc.c_str(), buf, sizeof buf - 1);
    if (n <= 0 || buf[0] != '/') { SetLastErrorValue(kErrorInvalidParameter); return {}; }  // a pipe or a socket
    std::string onDisk(buf, static_cast<size_t>(n));
    const std::string deleted = " (deleted)";
    if (onDisk.size() > deleted.size() && onDisk.compare(onDisk.size() - deleted.size(), deleted.size(), deleted) == 0)
        onDisk.resize(onDisk.size() - deleted.size());
    const std::u16string dos = WidePathFromLinux(onDisk);  // "Z:\dir\file"
    const std::u16string rest = dos.size() >= 2 && dos[1] == u':' ? dos.substr(2) : dos;  // "\dir\file"
    ok = true;
    switch (flags & 7) {
        case 1: {
            std::u16string v = kVolumeName;
            if (!v.empty() && v.back() == u'\\') v.pop_back();
            return v + rest;
        }
        case 2: return u"\\Device\\HarddiskVolume1" + rest;
        case 4: return rest;
        default: return u"\\\\?\\" + dos;
    }
}
DWORD WINAPI GetFinalPathNameByHandleW(HANDLE h, wchar* buffer, DWORD size, DWORD flags) {
    bool ok = false;
    const std::u16string name = FinalName(h, flags, ok);
    if (!ok) return 0;
    if (!buffer || name.size() + 1 > size) return static_cast<DWORD>(name.size() + 1);
    std::memcpy(buffer, name.c_str(), (name.size() + 1) * sizeof(wchar));
    return static_cast<DWORD>(name.size());
}
DWORD WINAPI GetFinalPathNameByHandleA(HANDLE h, char* buffer, DWORD size, DWORD flags) {
    bool ok = false;
    const std::u16string name = FinalName(h, flags, ok);
    if (!ok) return 0;
    const std::string narrow = Utf16ToUtf8(name.c_str(), static_cast<long>(name.size()));
    if (!buffer || narrow.size() + 1 > size) return static_cast<DWORD>(narrow.size() + 1);
    std::memcpy(buffer, narrow.c_str(), narrow.size() + 1);
    return static_cast<DWORD>(narrow.size());
}

BOOL WINAPI CreateDirectoryW(const wchar* name, void* /*security*/) {
    if (!name) return Fail(kErrorInvalidParameter);
    if (mkdir(LinuxPathFromWide(name).c_str(), 0777) != 0) return errno == ENOENT ? Fail(kErrorPathNotFound) : FailErrno();
    return 1;
}

BOOL WINAPI CreateDirectoryA(const char* name, void* /*security*/) {
    if (!name) return Fail(kErrorInvalidParameter);
    if (mkdir(LinuxPathFromAnsi(name).c_str(), 0777) != 0) return errno == ENOENT ? Fail(kErrorPathNotFound) : FailErrno();
    return 1;
}

// RemoveDirectoryW: an empty folder, or a symbolic link to a folder (the link goes, as on Windows). A folder another
// handle has open without FILE_SHARE_DELETE gives ERROR_SHARING_VIOLATION.
BOOL WINAPI RemoveDirectoryW(const wchar* name) {
    if (!name) return Fail(kErrorInvalidParameter);
    const std::string path = LinuxPathFromWide(name);
    struct stat st;
    if (!StatOrFail(path, st, false)) return 0;
    if (S_ISLNK(st.st_mode)) {
        if (!LinkToFolder(path)) return Fail(kErrorDirectory);
        return unlink(path.c_str()) == 0 ? 1 : FailErrno();
    }
    if (!S_ISDIR(st.st_mode)) return Fail(kErrorDirectory);
    ShareGuard guard;
    if (!ShareAllowsDelete(path.c_str())) return Fail(kErrorSharingViolation);
    return rmdir(path.c_str()) == 0 ? 1 : FailErrno();
}

// Copies `s` (and its terminating zero) when it fits in `size` characters: the length without the zero. Else the
// size needed, with the zero, and nothing written. The documented contract of GetFullPathNameW, GetTempPathW,
// GetCurrentDirectoryW and GetEnvironmentVariableW.
DWORD PutWide(const std::u16string& s, wchar* buffer, DWORD size) {
    if (!buffer || s.size() + 1 > size) return static_cast<DWORD>(s.size() + 1);
    std::memcpy(buffer, s.c_str(), (s.size() + 1) * sizeof(wchar));
    return static_cast<DWORD>(s.size());
}

std::string Cwd() {
    std::vector<char> buf(PATH_MAX);
    return getcwd(buf.data(), buf.size()) ? std::string(buf.data()) : std::string("/");
}

DWORD WINAPI GetFullPathNameW(const wchar* name, DWORD size, wchar* buffer, wchar** filePart) {
    if (!name || !*name) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const std::string full = AbsoluteLinuxPath(LinuxPathFromWide(name));  // "." and ".." by name; need not exist
    const std::u16string w = WidePathFromLinux(full);
    const DWORD r = PutWide(w, buffer, size);
    if (filePart && buffer && r < size) {
        const size_t cut = w.find_last_of(u'\\');
        *filePart = (cut == std::u16string::npos || cut + 1 >= w.size()) ? nullptr : buffer + cut + 1;
    }
    return r;
}

// The folder for temporary files, ending in a backslash: TMP, TEMP, then TMPDIR, else /tmp.
DWORD WINAPI GetTempPathW(DWORD size, wchar* buffer) {
    std::string dir = "/tmp";
    for (const char* name : {"TMP", "TEMP", "TMPDIR"}) {
        const char* v = std::getenv(name);
        if (v && *v) { dir = LinuxPathFromAnsi(v); break; }
    }
    std::u16string w = WidePathFromLinux(dir);
    if (w.empty() || w.back() != u'\\') w += u'\\';
    return PutWide(w, buffer, size);
}

DWORD WINAPI GetCurrentDirectoryW(DWORD size, wchar* buffer) { return PutWide(WidePathFromLinux(Cwd()), buffer, size); }

// The A forms: the ANSI code page is UTF-8 here (codepage.hpp), so the text is the UTF-8 of the wide form; the sizes
// count bytes, the terminating zero included when the buffer is too small, as for the W form.
DWORD WINAPI GetCurrentDirectoryA(DWORD size, char* buffer) {
    const std::string text = Utf16ToUtf8(WidePathFromLinux(Cwd()).c_str());
    const DWORD len = static_cast<DWORD>(text.size());
    if (!buffer || size <= len) return len + 1;
    std::memcpy(buffer, text.c_str(), len + 1);
    return len;
}
BOOL WINAPI SetCurrentDirectoryA(const char* name) {
    if (!name) return Fail(kErrorInvalidParameter);
    return chdir(LinuxPathFromAnsi(name).c_str()) == 0 ? 1 : FailErrno();
}

BOOL WINAPI SetCurrentDirectoryW(const wchar* name) {
    if (!name) return Fail(kErrorInvalidParameter);
    return chdir(LinuxPathFromWide(name).c_str()) == 0 ? 1 : FailErrno();
}

BOOL WINAPI GetDiskFreeSpaceExW(const wchar* dir, uint64_t* freeToCaller, uint64_t* total, uint64_t* totalFree) {
    const std::string path = dir ? LinuxPathFromWide(dir) : std::string(".");
    struct statvfs vs;
    if (statvfs(path.empty() ? "." : path.c_str(), &vs) != 0) return FailErrno();
    if (freeToCaller) *freeToCaller = static_cast<uint64_t>(vs.f_bavail) * vs.f_frsize;
    if (total) *total = static_cast<uint64_t>(vs.f_blocks) * vs.f_frsize;
    if (totalFree) *totalFree = static_cast<uint64_t>(vs.f_bfree) * vs.f_frsize;
    return 1;
}

// One volume (the whole Linux tree as drive Z:): no label, a serial number from the device, 255-character names,
// "NTFS" with the flags of a case-preserving, Unicode file system (FILE_CASE_SENSITIVE_SEARCH 0x1,
// FILE_CASE_PRESERVED_NAMES 0x2, FILE_UNICODE_ON_DISK 0x4, FILE_PERSISTENT_ACLS 0x8).
BOOL WINAPI GetVolumeInformationW(const wchar* root, wchar* name, DWORD nameSize, DWORD* serial, DWORD* maxComponent,
                                  DWORD* fsFlags, wchar* fsName, DWORD fsNameSize) {
    const std::string path = root ? LinuxPathFromWide(root) : std::string("/");
    struct stat st;
    if (stat(path.empty() ? "/" : path.c_str(), &st) != 0) return FailErrno();
    if (name) {
        if (nameSize < 1) return Fail(kErrorInsufficientBuffer);
        name[0] = 0;
    }
    if (serial) *serial = static_cast<DWORD>(st.st_dev);
    if (maxComponent) *maxComponent = 255;
    if (fsFlags) *fsFlags = 0x1 | 0x2 | 0x4 | 0x8;
    if (fsName) {
        if (PutWide(u"NTFS", fsName, fsNameSize) >= fsNameSize) return Fail(kErrorInsufficientBuffer);
    }
    return 1;
}

// The one volume's GUID path; FindFirstVolumeW names it, FindNextVolumeW has no more.
struct VolumeFind : KernelObject {};

BOOL WINAPI GetVolumeNameForVolumeMountPointW(const wchar* mountPoint, wchar* buffer, DWORD size) {
    if (!mountPoint || !buffer) return Fail(kErrorInvalidParameter);
    const bool root = mountPoint[0] && mountPoint[1] == u':' && mountPoint[2] == u'\\' && !mountPoint[3];
    if (!root) return Fail(kErrorInvalidParameter);
    if (PutWide(kVolumeName, buffer, size) >= size) return Fail(206);
    return 1;
}

HANDLE WINAPI FindFirstVolumeW(wchar* buffer, DWORD size) {
    if (!buffer || PutWide(kVolumeName, buffer, size) >= size) {
        SetLastErrorValue(kErrorInsufficientBuffer);  // ERROR_FILENAME_EXCED_RANGE on Windows; close enough to say why
        return kInvalidHandle;
    }
    return NewHandle(std::make_shared<VolumeFind>());
}
BOOL WINAPI FindNextVolumeW(HANDLE h, wchar* /*buffer*/, DWORD /*size*/) {
    if (!HandleAs<VolumeFind>(h)) return Fail(kErrorInvalidHandle);
    return Fail(kErrorNoMoreFiles);
}
BOOL WINAPI FindVolumeClose(HANDLE h) {
    if (!HandleAs<VolumeFind>(h)) return Fail(kErrorInvalidHandle);
    return CloseHandleImpl(h) ? 1 : Fail(kErrorInvalidHandle);
}

// GetVolumePathNameW: the root of the volume a path is on. Every path is on the one volume, so the answer is the drive
// of the full path, "Z:\" for a Linux path (round 6, for the engine's drive-kind check in Hardware.cpp).
BOOL WINAPI GetVolumePathNameW(const wchar* name, wchar* buffer, DWORD size) {
    if (!name || !*name || !buffer) return Fail(kErrorInvalidParameter);
    const std::u16string full = WidePathFromLinux(AbsoluteLinuxPath(LinuxPathFromWide(name)));
    std::u16string root = u"Z:\\";
    if (name[0] && name[1] == u':') root[0] = name[0];
    else if (full.size() >= 2 && full[1] == u':') root[0] = full[0];
    if (size <= root.size()) return Fail(206);  // ERROR_FILENAME_EXCED_RANGE, as documented for a short buffer
    PutWide(root, buffer, size);
    return 1;
}
// GetDriveTypeW: DRIVE_FIXED (3) for the one volume's roots; DRIVE_NO_ROOT_DIR (1) for a path that is not a folder.
uint32_t WINAPI GetDriveTypeW(const wchar* root) {
    if (!root) return 3;
    const std::string path = LinuxPathFromWide(root);
    struct stat st;
    return (stat(path.empty() ? "/" : path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) ? 3 : 1;
}
uint32_t WINAPI GetDriveTypeA(const char* root) {
    if (!root) return 3;
    const std::u16string w = Utf8ToUtf16(root);
    return GetDriveTypeW(w.c_str());
}
// GetVolumeNameForVolumeMountPointW: a drive root ("X:\", the trailing backslash is required) gives the one volume's
// GUID path; anything else ERROR_INVALID_PARAMETER. Opening that GUID path as a device is not possible here, so a
// program asking the disk for its bus type (IOCTL_STORAGE_QUERY_PROPERTY) gets a failed CreateFileW.
BOOL WINAPI GetVolumeNameForVolumeMountPointW(const wchar* mountPoint, wchar* buffer, DWORD size);
// DeviceIoControl: no handle here is a device, so every control code fails with ERROR_INVALID_FUNCTION (1).
BOOL WINAPI DeviceIoControl(HANDLE h, DWORD /*code*/, void* /*in*/, DWORD /*inSize*/, void* /*out*/, DWORD /*outSize*/,
                            DWORD* returned, void* /*overlapped*/) {
    if (returned) *returned = 0;
    if (!h || h == kInvalidHandle) return Fail(kErrorInvalidHandle);
    return Fail(1);
}
// GetLongPathNameW: Linux names have no short 8.3 forms, so the long form of an existing path is the path itself.
DWORD WINAPI GetLongPathNameW(const wchar* name, wchar* buffer, DWORD size) {
    if (!name) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    struct stat st;
    if (stat(LinuxPathFromWide(name).c_str(), &st) != 0) { FailErrno(); return 0; }
    return PutWide(std::u16string(name), buffer, size);
}
// GetTempFileNameW: dir\ + up to three characters of the prefix + the number in hexadecimal + ".TMP". With unique 0 a
// number is chosen from the time and the file is made (CREATE_NEW: the next number when one exists); otherwise the
// name is only built. Returns the number used, 0 on failure.
uint32_t WINAPI GetTempFileNameW(const wchar* dir, const wchar* prefix, uint32_t unique, wchar* out) {
    if (!dir || !out) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    std::u16string base(dir);
    if (!base.empty() && base.back() != u'\\' && base.back() != u'/') base += u'\\';
    if (prefix) for (int i = 0; i < 3 && prefix[i]; ++i) base += prefix[i];
    auto nameFor = [&](uint32_t n) {
        char hex[16];
        std::snprintf(hex, sizeof(hex), "%X.TMP", n & 0xFFFFu);
        std::u16string w = base;
        for (const char* c = hex; *c; ++c) w += static_cast<char16_t>(*c);
        return w;
    };
    if (unique != 0) {
        const std::u16string w = nameFor(unique);
        if (w.size() >= 260) { SetLastErrorValue(206); return 0; }
        std::memcpy(out, w.c_str(), (w.size() + 1) * 2);
        return unique & 0xFFFFu;
    }
    uint32_t n = static_cast<uint32_t>(time(nullptr) ^ getpid()) & 0xFFFFu;
    for (int tries = 0; tries < 0x10000; ++tries, n = (n + 1) & 0xFFFFu) {
        if (n == 0) continue;
        const std::u16string w = nameFor(n);
        if (w.size() >= 260) { SetLastErrorValue(206); return 0; }
        const int fd = open(LinuxPathFromWide(w.c_str()).c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
        if (fd >= 0) {
            close(fd);
            std::memcpy(out, w.c_str(), (w.size() + 1) * 2);
            return n;
        }
        if (errno != EEXIST) { FailErrno(); return 0; }
    }
    SetLastErrorValue(kErrorFileExists);
    return 0;
}

// FindFirstFileW / FindNextFileW / FindClose: WIN32_FIND_DATAW (592 bytes): attributes, three FILETIMEs, size
// high/low, two reserved DWORDs, cFileName[260], cAlternateFileName[14].
struct FileFind : KernelObject {
    std::string dir;
    std::vector<std::string> names;
    size_t next = 0;
};

bool FillFind(FileFind& f, uint8_t* out) {
    while (f.next < f.names.size()) {
        const std::string& name = f.names[f.next++];
        struct stat st;
        const std::string full = f.dir + "/" + name;
        if (lstat(full.c_str(), &st) != 0) continue;
        std::memset(out, 0, 592);
        const DWORD attrs = EntryAttributes(full, st);
        std::memcpy(out, &attrs, 4);
        if (S_ISLNK(st.st_mode)) std::memcpy(out + 36, &kTagSymlink, 4);  // dwReserved0: the reparse tag
        PutFileTime(out + 4, FileTimeOf(st.st_ctim));
        PutFileTime(out + 12, FileTimeOf(st.st_atim));
        PutFileTime(out + 20, FileTimeOf(st.st_mtim));
        const uint64_t size = S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) ? 0 : static_cast<uint64_t>(st.st_size);
        const DWORD hi = static_cast<DWORD>(size >> 32), lo = static_cast<DWORD>(size);
        std::memcpy(out + 28, &hi, 4);
        std::memcpy(out + 32, &lo, 4);
        std::u16string w = Utf8ToUtf16(name);
        if (w.size() > 259) w.resize(259);
        std::memcpy(out + 44, w.c_str(), (w.size() + 1) * sizeof(wchar));
        return true;
    }
    return false;
}

HANDLE WINAPI FindFirstFileW(const wchar* spec, void* out) {
    if (!spec || !out) { SetLastErrorValue(kErrorInvalidParameter); return kInvalidHandle; }
    auto f = std::make_shared<FileFind>();
    if (!MatchingNames(LinuxPathFromWide(spec), f->dir, f->names)) {
        SetLastErrorValue(errno == ENOENT || errno == ENOTDIR ? kErrorPathNotFound : ErrorFromErrno(errno));
        return kInvalidHandle;
    }
    if (!FillFind(*f, static_cast<uint8_t*>(out))) { SetLastErrorValue(kErrorFileNotFound); return kInvalidHandle; }
    return NewHandle(f);
}
BOOL WINAPI FindNextFileW(HANDLE h, void* out) {
    auto f = HandleAs<FileFind>(h);
    if (!f || !out) return Fail(kErrorInvalidHandle);
    return FillFind(*f, static_cast<uint8_t*>(out)) ? 1 : Fail(kErrorNoMoreFiles);
}
BOOL WINAPI FindClose(HANDLE h) {
    if (!HandleAs<FileFind>(h)) return Fail(kErrorInvalidHandle);
    return CloseHandleImpl(h) ? 1 : Fail(kErrorInvalidHandle);
}

// ---- text ----

constexpr DWORD kMbErrInvalidChars = 0x8;

int WINAPI MultiByteToWideChar(uint32_t cp, DWORD flags, const char* src, int srcLen, wchar* dst, int dstLen) {
    if (!src || srcLen == 0 || dstLen < 0 || (dstLen && !dst)) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const size_t n = srcLen < 0 ? std::strlen(src) + 1 : static_cast<size_t>(srcLen);
    std::u16string w;
    if (!ResolveCodePage(cp)) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    if (!DecodeBytes(cp, src, n, w, (flags & kMbErrInvalidChars) != 0)) {
        SetLastErrorValue(kErrorNoUnicodeTranslation);
        return 0;
    }
    if (dstLen == 0) return static_cast<int>(w.size());
    if (w.size() > static_cast<size_t>(dstLen)) { SetLastErrorValue(kErrorInsufficientBuffer); return 0; }
    std::memcpy(dst, w.data(), w.size() * sizeof(wchar));
    return static_cast<int>(w.size());
}

int WINAPI WideCharToMultiByte(uint32_t cp, DWORD /*flags*/, const wchar* src, int srcLen, char* dst, int dstLen,
                               const char* defaultChar, BOOL* usedDefault) {
    if (!src || srcLen == 0 || dstLen < 0 || (dstLen && !dst)) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const uint32_t real = ResolveCodePage(cp);
    if (!real) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    // For UTF-8 the default character and its flag must be null (documented).
    if (real == kCpUtf8 && (defaultChar || usedDefault)) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const size_t n = srcLen < 0 ? WideLength(src) + 1 : static_cast<size_t>(srcLen);
    std::string out;
    bool used = false;
    EncodeWide(cp, src, n, out, defaultChar, &used);
    if (usedDefault) *usedDefault = used ? 1 : 0;
    if (dstLen == 0) return static_cast<int>(out.size());
    if (out.size() > static_cast<size_t>(dstLen)) { SetLastErrorValue(kErrorInsufficientBuffer); return 0; }
    std::memcpy(dst, out.data(), out.size());
    return static_cast<int>(out.size());
}

// No code page okay-winrun knows has lead bytes (UTF-8 is not a double-byte character set).
BOOL WINAPI IsDBCSLeadByteEx(uint32_t /*cp*/, uint8_t /*byte*/) { return 0; }
BOOL WINAPI IsDBCSLeadByte(uint8_t /*byte*/) { return 0; }
uint32_t WINAPI GetACP() { return kAnsiCodePage; }
uint32_t WINAPI GetOEMCP() { return kOemCodePage; }

// ---- environment (the process's own, shared with msvcrt's getenv) ----

DWORD WINAPI GetEnvironmentVariableW(const wchar* name, wchar* buffer, DWORD size) {
    if (!name) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const std::string n = Utf16ToUtf8(name);
    const char* v = std::getenv(n.c_str());
    if (!v) {
        const size_t len = n.size();
        for (char** e = environ; e && *e && !v; ++e)  // Windows names are not case-sensitive
            if (strncasecmp(*e, n.c_str(), len) == 0 && (*e)[len] == '=') v = *e + len + 1;
    }
    if (!v) { SetLastErrorValue(kErrorEnvVarNotFound); return 0; }
    return PutWide(Utf8ToUtf16(v), buffer, size);
}

BOOL WINAPI SetEnvironmentVariableW(const wchar* name, const wchar* value) {
    if (!name || !*name) return Fail(kErrorInvalidParameter);
    const std::string n = Utf16ToUtf8(name);
    if (n.find('=') != std::string::npos) return Fail(kErrorInvalidParameter);
    const int rc = value ? setenv(n.c_str(), Utf16ToUtf8(value).c_str(), 1) : unsetenv(n.c_str());
    return rc == 0 ? 1 : FailErrno();
}
BOOL WINAPI SetEnvironmentVariableA(const char* name, const char* value) {
    if (!name || !*name || std::strchr(name, '=')) return Fail(kErrorInvalidParameter);
    const int rc = value ? setenv(name, value, 1) : unsetenv(name);
    return rc == 0 ? 1 : FailErrno();
}

// The environment block: NAME=value strings one after another, each ending in a zero, and one more zero at the end.
wchar* WINAPI GetEnvironmentStringsW() {
    std::u16string block;
    for (char** e = environ; e && *e; ++e) { block += Utf8ToUtf16(*e); block += u'\0'; }
    block += u'\0';
    auto* out = static_cast<wchar*>(std::malloc(block.size() * sizeof(wchar)));
    if (out) std::memcpy(out, block.data(), block.size() * sizeof(wchar));
    return out;
}
BOOL WINAPI FreeEnvironmentStringsW(wchar* block) {
    std::free(block);
    return 1;
}

// ---- memory blocks: GlobalAlloc / LocalAlloc on AllocBlock (above) ----

void* WINAPI GlobalAlloc(DWORD flags, uint64_t bytes) { return AllocBlock(flags, bytes); }
void* WINAPI GlobalFree(void* h) { return FreeBlock(h); }
void* WINAPI GlobalLock(void* h) { return h; }
BOOL WINAPI GlobalUnlock(void* /*h*/) {
    SetLastErrorValue(kErrorSuccess);  // zero with NO_ERROR: the block is unlocked
    return 0;
}
uint64_t WINAPI GlobalSize(void* h) { return BlockSize(h); }
void* WINAPI LocalAlloc(DWORD flags, uint64_t bytes) { return AllocBlock(flags, bytes); }
void* WINAPI LocalFree(void* h) { return FreeBlock(h); }

// HeapLock / HeapUnlock / HeapWalk / GetProcessHeaps for the one process heap (kernel32.cpp's GetProcessHeap).
std::recursive_mutex& HeapMutex() {
    static std::recursive_mutex m;
    return m;
}
HANDLE ProcessHeap() {
    auto get = reinterpret_cast<HANDLE(WINAPI*)()>(FindExport("kernel32.dll", "GetProcessHeap"));
    return get ? get() : nullptr;
}
BOOL WINAPI HeapLock(HANDLE heap) {
    if (heap != ProcessHeap()) return Fail(kErrorInvalidHandle);
    HeapMutex().lock();
    return 1;
}
BOOL WINAPI HeapUnlock(HANDLE heap) {
    if (heap != ProcessHeap()) return Fail(kErrorInvalidHandle);
    HeapMutex().unlock();
    return 1;
}
// HeapWalk over PROCESS_HEAP_ENTRY (40 bytes: lpData, cbData, cbOverhead, iRegionIndex, wFlags, then the Block or
// Region union). The heap's blocks live in the host's allocator, which cannot be walked, so the walk is a summary: one
// region (PROCESS_HEAP_REGION, 0x1) standing for the heap, then one busy block (PROCESS_HEAP_ENTRY_BUSY, 0x4) inside
// it, then the documented end (ERROR_NO_MORE_ITEMS). Start with lpData null, as documented.
alignas(16) uint8_t gWalkArea[64];
BOOL WINAPI HeapWalk(HANDLE heap, void* entry) {
    if (heap != ProcessHeap() || !entry) return Fail(kErrorInvalidParameter);
    auto* e = static_cast<uint8_t*>(entry);
    void* data;
    std::memcpy(&data, e, 8);
    uint8_t* const region = gWalkArea;
    uint8_t* const block = gWalkArea + 16;
    std::memset(e + 8, 0, 32);
    if (!data) {
        const DWORD size = sizeof gWalkArea, committed = sizeof gWalkArea;
        const uint16_t flags = 0x1;
        std::memcpy(e, &region, 8);
        std::memcpy(e + 8, &size, 4);
        std::memcpy(e + 14, &flags, 2);
        std::memcpy(e + 16, &committed, 4);
        std::memcpy(e + 24, &block, 8);
        std::memcpy(e + 32, &block, 8);
        return 1;
    }
    if (data == region) {
        const DWORD size = 16;
        const uint16_t flags = 0x4;
        std::memcpy(e, &block, 8);
        std::memcpy(e + 8, &size, 4);
        std::memcpy(e + 14, &flags, 2);
        return 1;
    }
    return Fail(kErrorNoMoreItems);
}
DWORD WINAPI GetProcessHeaps(DWORD count, HANDLE* heaps) {
    if (count >= 1 && heaps) heaps[0] = ProcessHeap();
    return 1;
}

// ---- process and system ----

HANDLE WINAPI GetCurrentProcess() { return reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1)); }
DWORD WINAPI GetCurrentProcessId() { return static_cast<DWORD>(getpid()); }

// SYSTEM_INFO (48 bytes): wProcessorArchitecture (9, AMD64), dwPageSize, the lowest and highest application
// addresses, dwActiveProcessorMask, dwNumberOfProcessors, dwProcessorType (8664), dwAllocationGranularity (64 KiB),
// wProcessorLevel, wProcessorRevision.
void WINAPI GetSystemInfo(void* out) {
    if (!out) return;
    auto* p = static_cast<uint8_t*>(out);
    std::memset(p, 0, 48);
    const uint16_t arch = 9;
    const DWORD page = static_cast<DWORD>(sysconf(_SC_PAGESIZE));
    const uint64_t lowest = 0x10000, highest = 0x7FFFFFFEFFFFull;
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n < 1) n = 1;
    const uint64_t mask = n >= 64 ? ~0ull : ((1ull << n) - 1);
    const DWORD count = static_cast<DWORD>(n), type = 8664, granularity = 0x10000;
    const uint16_t level = 6, revision = 0;
    std::memcpy(p, &arch, 2);
    std::memcpy(p + 4, &page, 4);
    std::memcpy(p + 8, &lowest, 8);
    std::memcpy(p + 16, &highest, 8);
    std::memcpy(p + 24, &mask, 8);
    std::memcpy(p + 32, &count, 4);
    std::memcpy(p + 36, &type, 4);
    std::memcpy(p + 40, &granularity, 4);
    std::memcpy(p + 44, &level, 2);
    std::memcpy(p + 46, &revision, 2);
}

// MEMORYSTATUSEX (64 bytes); the caller sets dwLength to 64 first.
BOOL WINAPI GlobalMemoryStatusEx(void* out) {
    if (!out) return Fail(kErrorInvalidParameter);
    auto* p = static_cast<uint8_t*>(out);
    DWORD length;
    std::memcpy(&length, p, 4);
    if (length != 64) return Fail(kErrorInvalidParameter);
    struct sysinfo si;
    if (sysinfo(&si) != 0) return FailErrno();
    const uint64_t unit = si.mem_unit ? si.mem_unit : 1;
    const uint64_t total = si.totalram * unit, avail = (si.freeram + si.bufferram) * unit;
    const uint64_t pageTotal = total + si.totalswap * unit, pageAvail = avail + si.freeswap * unit;
    const uint64_t virtTotal = 0x7FFFFFFE0000ull, virtAvail = virtTotal - 0x10000000ull, extended = 0;
    const DWORD load = total ? static_cast<DWORD>(100 - (avail * 100) / total) : 0;
    std::memcpy(p + 4, &load, 4);
    std::memcpy(p + 8, &total, 8);
    std::memcpy(p + 16, &avail, 8);
    std::memcpy(p + 24, &pageTotal, 8);
    std::memcpy(p + 32, &pageAvail, 8);
    std::memcpy(p + 40, &virtTotal, 8);
    std::memcpy(p + 48, &virtAvail, 8);
    std::memcpy(p + 56, &extended, 8);
    return 1;
}

// GetProcessTimes for this process: the start time (from /proc: clock ticks after boot, plus the boot time), no exit
// time, and the kernel and user time used so far (FILETIME durations, 100 ns units).
BOOL WINAPI GetProcessTimes(HANDLE process, void* creation, void* exitTime, void* kernel, void* user) {
    if (process != GetCurrentProcess() && reinterpret_cast<uintptr_t>(process) != static_cast<uintptr_t>(getpid()))
        return Fail(kErrorInvalidHandle);
    uint64_t start = 0;
    if (FILE* f = std::fopen("/proc/self/stat", "r")) {
        char line[1024];
        const size_t n = std::fread(line, 1, sizeof line - 1, f);
        std::fclose(f);
        line[n] = 0;
        const char* p = std::strrchr(line, ')');
        unsigned long long ticks = 0;
        int field = 2;
        for (; p && *p && field < 22; ++p)
            if (*p == ' ') ++field;
        if (p) ticks = std::strtoull(p, nullptr, 10);
        unsigned long long boot = 0;
        if (FILE* s = std::fopen("/proc/stat", "r")) {
            char l[256];
            while (std::fgets(l, sizeof l, s))
                if (std::strncmp(l, "btime ", 6) == 0) boot = std::strtoull(l + 6, nullptr, 10);
            std::fclose(s);
        }
        const long hz = sysconf(_SC_CLK_TCK);
        if (boot && hz > 0)
            start = static_cast<uint64_t>(kUnixEpochIn1601) + boot * 10000000ull + (ticks * 10000000ull) / static_cast<unsigned long long>(hz);
    }
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    auto dur = [](const struct timeval& tv) { return static_cast<uint64_t>(tv.tv_sec) * 10000000ull + static_cast<uint64_t>(tv.tv_usec) * 10u; };
    if (creation) PutFileTime(creation, start);
    if (exitTime) PutFileTime(exitTime, 0);
    if (kernel) PutFileTime(kernel, dur(ru.ru_stime));
    if (user) PutFileTime(user, dur(ru.ru_utime));
    return 1;
}

// ---- FormatMessage ----

constexpr DWORD kFmAllocate = 0x100, kFmIgnoreInserts = 0x200, kFmFromString = 0x400, kFmFromSystem = 0x1000,
                kFmArgumentArray = 0x2000, kFmMaxWidth = 0xFF;

// The texts of the system error codes okay-winrun reports (Microsoft's "System Error Codes" documentation).
const char* SystemMessage(DWORD code) {
    switch (code) {
        case 0: return "The operation completed successfully.";
        case 1: return "Incorrect function.";
        case 2: return "The system cannot find the file specified.";
        case 3: return "The system cannot find the path specified.";
        case 4: return "The system cannot open the file.";
        case 5: return "Access is denied.";
        case 6: return "The handle is invalid.";
        case 8: return "Not enough memory resources are available to process this command.";
        case 17: return "The system cannot move the file to a different disk drive.";
        case 18: return "There are no more files.";
        case 32: return "The process cannot access the file because it is being used by another process.";
        case 38: return "Reached the end of the file.";
        case 80: return "The file exists.";
        case 87: return "The parameter is incorrect.";
        case 112: return "There is not enough space on the disk.";
        case 122: return "The data area passed to a system call is too small.";
        case 126: return "The specified module could not be found.";
        case 127: return "The specified procedure could not be found.";
        case 131: return "An attempt was made to move the file pointer before the beginning of the file.";
        case 145: return "The directory is not empty.";
        case 183: return "Cannot create a file when that file already exists.";
        case 203: return "The system could not find the environment option that was entered.";
        case 259: return "No more data is available.";
        case 267: return "The directory name is invalid.";
        case 1113: return "No mapping for the Unicode character exists in the target multi-byte code page.";
        case 1460: return "This operation returned because the timeout period expired.";
        default: return nullptr;
    }
}

// Expands a message: %1..%99 (with an optional !printf-format!) from the arguments, %n a line break, %% a percent,
// %0 the end without a final line break. With IGNORE_INSERTS the %n forms stay as they are.
bool ExpandMessage(const std::string& text, DWORD flags, void* args, std::string& out) {
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c != '%' || i + 1 >= text.size()) { out += c; continue; }
        const char n = text[i + 1];
        if (flags & kFmIgnoreInserts) {
            if (n == '0') break;
            out += c;
            continue;
        }
        if (n == '0') break;
        if (n == 'n') { out += "\r\n"; ++i; continue; }
        if (n < '1' || n > '9') { out += n; ++i; continue; }
        int index = n - '0';
        ++i;
        if (i + 1 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '9') index = index * 10 + (text[++i] - '0');
        std::string fmt = "%s";
        if (i + 1 < text.size() && text[i + 1] == '!') {
            const size_t end = text.find('!', i + 2);
            if (end == std::string::npos) return false;
            fmt = "%" + text.substr(i + 2, end - i - 2);
            i = end;
        }
        if (!args) return false;
        uint64_t value;
        if (flags & kFmArgumentArray) value = static_cast<const uint64_t*>(args)[index - 1];
        else value = reinterpret_cast<const uint64_t*>(*static_cast<char**>(args))[index - 1];  // a va_list*
        struct ToString : crt::Sink {
            std::string& s;
            explicit ToString(std::string& t) : s(t) {}
            void Put(const char* p, size_t len) override { s.append(p, len); }
        } sink(out);
        crt::FormatMs(sink, fmt.c_str(), reinterpret_cast<const char*>(&value));
    }
    return true;
}

DWORD FormatMessageUtf8(DWORD flags, const char* source, DWORD id, void* args, std::string& out) {
    std::string text;
    if (flags & kFmFromString) {
        if (!source) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
        text = source;
    } else if (flags & kFmFromSystem) {
        const char* m = SystemMessage(id);
        if (!m) { SetLastErrorValue(kErrorMrMidNotFound); return 0; }
        text = std::string(m) + "%n";
    } else {
        SetLastErrorValue(kErrorMrMidNotFound);  // message tables in modules are not read
        return 0;
    }
    if (!ExpandMessage(text, flags, args, out)) {
        SetLastErrorValue(kErrorInvalidParameter);
        return 0;
    }
    if ((flags & kFmIgnoreInserts) && (flags & kFmFromSystem)) {
        // The system texts above end in %n: still a line break with IGNORE_INSERTS.
        const size_t at = out.rfind("%n");
        if (at != std::string::npos && at + 2 == out.size()) out.replace(at, 2, "\r\n");
    }
    if ((flags & kFmMaxWidth) == kFmMaxWidth) {  // FORMAT_MESSAGE_MAX_WIDTH_MASK: line breaks become spaces
        std::string flat;
        for (size_t i = 0; i < out.size(); ++i) {
            if (out[i] == '\r' && i + 1 < out.size() && out[i + 1] == '\n') { flat += ' '; ++i; }
            else flat += out[i];
        }
        out = flat;
    }
    return 1;
}

DWORD WINAPI FormatMessageA(DWORD flags, const void* source, DWORD id, DWORD /*lang*/, char* buffer, DWORD size, void* args) {
    std::string out;
    if (!FormatMessageUtf8(flags, static_cast<const char*>(source), id, args, out)) return 0;
    if (flags & kFmAllocate) {
        auto* block = static_cast<char*>(LocalAlloc(0, std::max<size_t>(out.size() + 1, size)));
        if (!block || !buffer) return 0;
        std::memcpy(block, out.c_str(), out.size() + 1);
        *reinterpret_cast<char**>(buffer) = block;
        return static_cast<DWORD>(out.size());
    }
    if (!buffer || out.size() + 1 > size) { SetLastErrorValue(kErrorInsufficientBuffer); return 0; }
    std::memcpy(buffer, out.c_str(), out.size() + 1);
    return static_cast<DWORD>(out.size());
}

DWORD WINAPI FormatMessageW(DWORD flags, const void* source, DWORD id, DWORD /*lang*/, wchar* buffer, DWORD size, void* args) {
    std::string src = (flags & kFmFromString) && source ? Utf16ToUtf8(static_cast<const wchar*>(source)) : std::string();
    std::string out;
    if (!FormatMessageUtf8(flags, (flags & kFmFromString) ? src.c_str() : nullptr, id, args, out)) return 0;
    const std::u16string w = Utf8ToUtf16(out);
    if (flags & kFmAllocate) {
        auto* block = static_cast<wchar*>(LocalAlloc(0, std::max<size_t>(w.size() + 1, size) * sizeof(wchar)));
        if (!block || !buffer) return 0;
        std::memcpy(block, w.c_str(), (w.size() + 1) * sizeof(wchar));
        *reinterpret_cast<wchar**>(buffer) = block;
        return static_cast<DWORD>(w.size());
    }
    if (!buffer || w.size() + 1 > size) { SetLastErrorValue(kErrorInsufficientBuffer); return 0; }
    std::memcpy(buffer, w.c_str(), (w.size() + 1) * sizeof(wchar));
    return static_cast<DWORD>(w.size());
}

#define X(name, fn) {"kernel32.dll", name, reinterpret_cast<void*>(fn)}
const Export kFiles[] = {
    X("GetLastError", &GetLastError), X("SetLastError", &SetLastError),
    X("GetSystemTimeAsFileTime", &GetSystemTimeAsFileTime), X("GetSystemTimePreciseAsFileTime", &GetSystemTimeAsFileTime),
    X("GetSystemTime", &GetSystemTime), X("GetLocalTime", &GetLocalTime), X("FileTimeToSystemTime", &FileTimeToSystemTime),
    X("SystemTimeToFileTime", &SystemTimeToFileTime), X("GetTimeZoneInformation", &GetTimeZoneInformation),
    X("QueryPerformanceCounter", &QueryPerformanceCounter), X("QueryPerformanceFrequency", &QueryPerformanceFrequency),
    X("GetTickCount", &GetTickCount), X("GetTickCount64", &GetTickCount64),
    X("CreateFileW", &CreateFileW), X("CreateFileA", &CreateFileA), X("ReadFile", &ReadFile),
    X("SetFilePointer", &SetFilePointer), X("SetFilePointerEx", &SetFilePointerEx), X("SetEndOfFile", &SetEndOfFile),
    X("FlushFileBuffers", &FlushFileBuffers), X("GetFileSizeEx", &GetFileSizeEx), X("GetFileSize", &GetFileSize),
    X("GetFileType", &GetFileType), X("GetFileAttributesW", &GetFileAttributesW),
    X("GetFileAttributesA", &GetFileAttributesA), X("GetFileAttributesExW", &GetFileAttributesExW),
    X("GetFileAttributesExA", &GetFileAttributesExA), X("CompareFileTime", &CompareFileTime), X("GetFileTime", &GetFileTime),
    X("SetFileTime", &SetFileTime), X("SetFileAttributesW", &SetFileAttributesW), X("SetFileAttributesA", &SetFileAttributesA),
    X("FileTimeToLocalFileTime", &FileTimeToLocalFileTime), X("LocalFileTimeToFileTime", &LocalFileTimeToFileTime),
    X("GetFileInformationByHandle", &GetFileInformationByHandle), X("DeleteFileW", &DeleteFileW),
    X("DeleteFileA", &DeleteFileA), X("MoveFileExW", &MoveFileExW), X("MoveFileW", &MoveFileW),
    X("MoveFileExA", &MoveFileExA), X("MoveFileA", &MoveFileA), X("ReplaceFileW", &ReplaceFileW), X("ReplaceFileA", &ReplaceFileA),
    X("CopyFileW", &CopyFileW), X("CopyFileA", &CopyFileA), X("CopyFileExW", &CopyFileExW),
    X("CreateHardLinkW", &CreateHardLinkW), X("CreateSymbolicLinkW", &CreateSymbolicLinkW),
    X("CreateSymbolicLinkA", &CreateSymbolicLinkA), X("GetFinalPathNameByHandleW", &GetFinalPathNameByHandleW),
    X("GetFinalPathNameByHandleA", &GetFinalPathNameByHandleA), X("CreateDirectoryW", &CreateDirectoryW),
    X("CreateDirectoryA", &CreateDirectoryA),
    X("RemoveDirectoryW", &RemoveDirectoryW), X("GetFullPathNameW", &GetFullPathNameW),
    X("GetTempPathW", &GetTempPathW), X("GetCurrentDirectoryW", &GetCurrentDirectoryW),
    X("SetCurrentDirectoryW", &SetCurrentDirectoryW), X("GetCurrentDirectoryA", &GetCurrentDirectoryA),
    X("SetCurrentDirectoryA", &SetCurrentDirectoryA), X("GetDiskFreeSpaceExW", &GetDiskFreeSpaceExW),
    X("GetVolumeInformationW", &GetVolumeInformationW), X("GetVolumePathNameW", &GetVolumePathNameW),
    X("GetDriveTypeW", &GetDriveTypeW), X("GetDriveTypeA", &GetDriveTypeA),
    X("GetVolumeNameForVolumeMountPointW", &GetVolumeNameForVolumeMountPointW), X("DeviceIoControl", &DeviceIoControl),
    X("GetLongPathNameW", &GetLongPathNameW), X("GetTempFileNameW", &GetTempFileNameW), X("FindFirstVolumeW", &FindFirstVolumeW),
    X("FindNextVolumeW", &FindNextVolumeW), X("FindVolumeClose", &FindVolumeClose),
    X("FindFirstFileW", &FindFirstFileW), X("FindNextFileW", &FindNextFileW), X("FindClose", &FindClose),
    X("MultiByteToWideChar", &MultiByteToWideChar), X("WideCharToMultiByte", &WideCharToMultiByte),
    X("IsDBCSLeadByteEx", &IsDBCSLeadByteEx), X("IsDBCSLeadByte", &IsDBCSLeadByte), X("GetACP", &GetACP),
    X("GetOEMCP", &GetOEMCP), X("GetEnvironmentVariableW", &GetEnvironmentVariableW),
    X("SetEnvironmentVariableW", &SetEnvironmentVariableW), X("SetEnvironmentVariableA", &SetEnvironmentVariableA),
    X("GetEnvironmentStringsW", &GetEnvironmentStringsW), X("FreeEnvironmentStringsW", &FreeEnvironmentStringsW),
    X("GlobalAlloc", &GlobalAlloc), X("GlobalFree", &GlobalFree), X("GlobalLock", &GlobalLock),
    X("GlobalUnlock", &GlobalUnlock), X("GlobalSize", &GlobalSize), X("LocalAlloc", &LocalAlloc),
    X("LocalFree", &LocalFree), X("HeapLock", &HeapLock), X("HeapUnlock", &HeapUnlock), X("HeapWalk", &HeapWalk),
    X("GetProcessHeaps", &GetProcessHeaps), X("GetCurrentProcess", &GetCurrentProcess),
    X("GetCurrentProcessId", &GetCurrentProcessId), X("GetSystemInfo", &GetSystemInfo),
    X("GetNativeSystemInfo", &GetSystemInfo), X("GlobalMemoryStatusEx", &GlobalMemoryStatusEx),
    X("GetProcessTimes", &GetProcessTimes), X("FormatMessageA", &FormatMessageA), X("FormatMessageW", &FormatMessageW),
};
#undef X
const RegisterExports<sizeof(kFiles) / sizeof(kFiles[0])> gFiles(kFiles);

}  // namespace
}  // namespace okaywinrun
