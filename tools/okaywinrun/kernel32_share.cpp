// okay-winrun's file sharing table and byte-range locks (share.hpp says what each part follows), and kernel32's
// LockFile, LockFileEx, UnlockFile and UnlockFileEx on them. Written from Microsoft's documentation named in share.hpp
// and of the OVERLAPPED structure (x64: Internal 0, InternalHigh 8, Offset 16, OffsetHigh 20, hEvent 24), and from
// Linux's fcntl(2) man page (open file description locks). Our own code.
#include "share.hpp"

#include "files.hpp"
#include "handles.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <climits>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

struct Open {
    dev_t dev;
    ino_t ino;
    uint32_t access, share;
};

std::recursive_mutex& ShareMutex() {
    static std::recursive_mutex m;
    return m;
}
std::map<uint64_t, Open>& Opens() {
    static std::map<uint64_t, Open> t;
    return t;
}
uint64_t gNextToken = 1;
std::map<int, uint64_t>& FdTokens() {
    static std::map<int, uint64_t> t;
    return t;
}

// One lock taken through one descriptor.
struct Range {
    uint64_t offset, length;
    bool exclusive;
};
std::mutex& LockMutex() {
    static std::mutex m;
    return m;
}
std::map<int, std::vector<Range>>& FdLocks() {
    static std::map<int, std::vector<Range>> t;
    return t;
}

bool Overlap(uint64_t a, uint64_t alen, uint64_t b, uint64_t blen) {
    if (alen == 0 || blen == 0) return false;
    const uint64_t aend = a + alen < a ? UINT64_MAX : a + alen;  // a range may run to the end of the 64-bit space
    const uint64_t bend = b + blen < b ? UINT64_MAX : b + blen;
    return a < bend && b < aend;
}

// fcntl's start and length for a Windows range: Linux offsets are signed 64-bit, so a range past INT64_MAX is cut there.
bool LinuxRange(uint64_t offset, uint64_t length, struct flock& fl) {
    std::memset(&fl, 0, sizeof fl);
    if (length == 0 || offset >= static_cast<uint64_t>(INT64_MAX)) return false;
    const uint64_t room = static_cast<uint64_t>(INT64_MAX) - offset;
    fl.l_whence = SEEK_SET;
    fl.l_start = static_cast<off_t>(offset);
    fl.l_len = static_cast<off_t>(length > room ? room : length);
    return true;
}

bool SetLinuxLock(int fd, uint64_t offset, uint64_t length, short type, bool wait) {
    struct flock fl;
    if (!LinuxRange(offset, length, fl)) return true;
    fl.l_type = type;
    int r;
    do r = fcntl(fd, wait ? F_OFD_SETLKW : F_OFD_SETLK, &fl); while (r != 0 && errno == EINTR);
    return r == 0;
}

}  // namespace

uint32_t ShareAccessOf(uint32_t m) {
    constexpr uint32_t kGenericRead = 0x80000000u, kGenericWrite = 0x40000000u, kGenericExecute = 0x20000000u,
                       kGenericAll = 0x10000000u, kReadData = 0x1, kWriteData = 0x2, kAppendData = 0x4, kExecute = 0x20,
                       kDelete = 0x10000;
    uint32_t a = 0;
    if (m & (kGenericRead | kGenericExecute | kGenericAll | kReadData | kExecute)) a |= kShareRead;
    if (m & (kGenericWrite | kGenericAll | kWriteData | kAppendData)) a |= kShareWrite;
    if (m & (kGenericAll | kDelete)) a |= kShareDelete;
    return a;
}

bool ShareablePath(const char* path) {
    struct stat st;
    if (stat(path, &st) != 0) return true;
    return S_ISREG(st.st_mode) || S_ISDIR(st.st_mode);
}

void ShareLockAcquire() { ShareMutex().lock(); }
void ShareLockRelease() { ShareMutex().unlock(); }

bool ShareFits(dev_t dev, ino_t ino, uint32_t access, uint32_t share) {
    std::lock_guard<std::recursive_mutex> lock(ShareMutex());
    if ((access & 7) == 0) return true;
    for (const auto& kv : Opens()) {
        const Open& o = kv.second;
        if (o.dev != dev || o.ino != ino) continue;
        if ((access & ~o.share & 7) != 0) return false;   // asks for what an earlier open does not allow
        if ((o.access & ~share & 7) != 0) return false;   // an earlier open has what this one does not allow
    }
    return true;
}

uint64_t ShareAdd(dev_t dev, ino_t ino, uint32_t access, uint32_t share) {
    if ((access & 7) == 0) return 0;
    std::lock_guard<std::recursive_mutex> lock(ShareMutex());
    const uint64_t token = gNextToken++;
    Opens()[token] = Open{dev, ino, access & 7, share & 7};
    return token;
}

void ShareRemove(uint64_t token) {
    if (!token) return;
    std::lock_guard<std::recursive_mutex> lock(ShareMutex());
    Opens().erase(token);
}

bool ShareAllowsDelete(const char* path) {
    struct stat st;
    if (lstat(path, &st) != 0) return true;
    return ShareFits(st.st_dev, st.st_ino, kShareDelete, kShareRead | kShareWrite | kShareDelete);
}

void ShareSetFdToken(int fd, uint64_t token) {
    std::lock_guard<std::recursive_mutex> lock(ShareMutex());
    if (token) FdTokens()[fd] = token;
    else FdTokens().erase(fd);
}

void ShareCloseFd(int fd) {
    uint64_t token = 0;
    {
        std::lock_guard<std::recursive_mutex> lock(ShareMutex());
        auto it = FdTokens().find(fd);
        if (it == FdTokens().end()) return;
        token = it->second;
        FdTokens().erase(it);
    }
    ShareRemove(token);
}

uint32_t ShareOfMsvcrtFlag(int shflag) {
    switch (shflag) {
        case 0x10: return 0;            // _SH_DENYRW
        case 0x20: return kShareRead;   // _SH_DENYWR
        case 0x30: return kShareWrite;  // _SH_DENYRD
        default: return kShareRead | kShareWrite;  // _SH_DENYNO (0x40), and _open / fopen
    }
}

uint32_t LockRange(int fd, uint64_t offset, uint64_t length, bool exclusive, bool failImmediately) {
    constexpr uint32_t kLockViolation = 33;
    {
        std::lock_guard<std::mutex> lock(LockMutex());
        for (const Range& r : FdLocks()[fd])
            if (Overlap(r.offset, r.length, offset, length) && (exclusive || r.exclusive)) return kLockViolation;
    }
    if (!SetLinuxLock(fd, offset, length, exclusive ? F_WRLCK : F_RDLCK, !failImmediately)) {
        if (errno == EBADF || errno == EINVAL) return kErrorInvalidParameter;
        return kLockViolation;
    }
    std::lock_guard<std::mutex> lock(LockMutex());
    FdLocks()[fd].push_back(Range{offset, length, exclusive});
    return 0;
}

uint32_t UnlockRange(int fd, uint64_t offset, uint64_t length) {
    std::lock_guard<std::mutex> lock(LockMutex());
    auto& list = FdLocks()[fd];
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].offset != offset || list[i].length != length) continue;
        list.erase(list.begin() + static_cast<long>(i));
        SetLinuxLock(fd, offset, length, F_UNLCK, false);
        // Linux unlocked the whole range: shared locks of this descriptor that overlapped it are put back.
        for (const Range& r : list)
            if (Overlap(r.offset, r.length, offset, length)) SetLinuxLock(fd, r.offset, r.length, r.exclusive ? F_WRLCK : F_RDLCK, false);
        return 0;
    }
    return 158;  // ERROR_NOT_LOCKED
}

void ForgetLocks(int fd) {
    std::lock_guard<std::mutex> lock(LockMutex());
    FdLocks().erase(fd);
}

bool RangeLockedAgainst(int fd, uint64_t offset, uint64_t length, bool write) {
    if (length == 0) return false;
    if (write) {
        std::lock_guard<std::mutex> lock(LockMutex());
        auto it = FdLocks().find(fd);
        if (it != FdLocks().end())
            for (const Range& r : it->second)
                if (!r.exclusive && Overlap(r.offset, r.length, offset, length)) return true;
    }
    struct flock fl;
    if (!LinuxRange(offset, length, fl)) return false;
    fl.l_type = write ? F_WRLCK : F_RDLCK;
    if (fcntl(fd, F_OFD_GETLK, &fl) != 0) return false;  // not a file that takes locks (a pipe, a terminal)
    return fl.l_type != F_UNLCK;
}

int64_t OverlappedPosition(const void* ov, int fd) {
    if (!ov) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    uint32_t low = 0, high = 0;
    std::memcpy(&low, static_cast<const uint8_t*>(ov) + 16, 4);
    std::memcpy(&high, static_cast<const uint8_t*>(ov) + 20, 4);
    const uint64_t at = (static_cast<uint64_t>(high) << 32) | low;
    return at > static_cast<uint64_t>(INT64_MAX) ? INT64_MAX : static_cast<int64_t>(at);
}

void OverlappedDone(void* ov, uint32_t status, uint64_t bytes) {
    if (!ov) return;
    auto* p = static_cast<uint8_t*>(ov);
    const uint64_t internal = status;
    std::memcpy(p, &internal, 8);
    std::memcpy(p + 8, &bytes, 8);
    void* event = nullptr;
    std::memcpy(&event, p + 24, 8);
    if (event) {
        // The low bit of hEvent asks for no completion port notice; the event is the rest.
        void* h = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(event) & ~uintptr_t(1));
        if (auto e = EventObjectOf(h)) SignalEventObject(e);
    }
}

namespace {

using BOOL = int;
using DWORD = uint32_t;

int LockFd(void* h) {
    const int fd = FdOfHandle(h);
    if (fd < 0) SetLastErrorValue(kErrorInvalidHandle);
    return fd;
}
uint64_t Join(DWORD low, DWORD high) { return (static_cast<uint64_t>(high) << 32) | low; }
uint64_t OverlappedOffset(const void* ov) {
    DWORD low = 0, high = 0;
    std::memcpy(&low, static_cast<const uint8_t*>(ov) + 16, 4);
    std::memcpy(&high, static_cast<const uint8_t*>(ov) + 20, 4);
    return Join(low, high);
}
BOOL Result(uint32_t code) {
    if (code == 0) return 1;
    SetLastErrorValue(code);
    return 0;
}

BOOL WINAPI LockFile(void* h, DWORD offLow, DWORD offHigh, DWORD lenLow, DWORD lenHigh) {
    const int fd = LockFd(h);
    if (fd < 0) return 0;
    return Result(LockRange(fd, Join(offLow, offHigh), Join(lenLow, lenHigh), true, true));
}
BOOL WINAPI UnlockFile(void* h, DWORD offLow, DWORD offHigh, DWORD lenLow, DWORD lenHigh) {
    const int fd = LockFd(h);
    if (fd < 0) return 0;
    return Result(UnlockRange(fd, Join(offLow, offHigh), Join(lenLow, lenHigh)));
}
// LOCKFILE_FAIL_IMMEDIATELY 0x1, LOCKFILE_EXCLUSIVE_LOCK 0x2; the reserved argument must be zero.
BOOL WINAPI LockFileEx(void* h, DWORD flags, DWORD reserved, DWORD lenLow, DWORD lenHigh, void* ov) {
    const int fd = LockFd(h);
    if (fd < 0) return 0;
    if (reserved != 0 || !ov) return Result(kErrorInvalidParameter);
    return Result(LockRange(fd, OverlappedOffset(ov), Join(lenLow, lenHigh), (flags & 2) != 0, (flags & 1) != 0));
}
BOOL WINAPI UnlockFileEx(void* h, DWORD reserved, DWORD lenLow, DWORD lenHigh, void* ov) {
    const int fd = LockFd(h);
    if (fd < 0) return 0;
    if (reserved != 0 || !ov) return Result(kErrorInvalidParameter);
    return Result(UnlockRange(fd, OverlappedOffset(ov), Join(lenLow, lenHigh)));
}

#define X(name) {"kernel32.dll", #name, reinterpret_cast<void*>(&name)}
const Export kLockExports[] = {X(LockFile), X(UnlockFile), X(LockFileEx), X(UnlockFileEx)};
#undef X
const RegisterExports<sizeof(kLockExports) / sizeof(kLockExports[0])> gLockExports(kLockExports);

}  // namespace
}  // namespace okaywinrun
