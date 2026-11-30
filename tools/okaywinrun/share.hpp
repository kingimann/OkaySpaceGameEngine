#pragma once
// okay-winrun's file sharing and byte-range locks (kernel32_share.cpp): what makes a second CreateFileW of a file fail
// with ERROR_SHARING_VIOLATION, DeleteFileW and MoveFileExW refuse a file open without FILE_SHARE_DELETE, and
// LockFileEx keep other handles out of a range.
//
// Written from Microsoft's documentation: "Creating and Opening Files" (the sharing table: an open asks for read, write
// and delete access and allows others read, write and delete; it fails when an earlier open of the same file did not
// allow what it asks for, or asks for what it does not allow), CreateFileW's dwShareMode (FILE_SHARE_READ 1,
// FILE_SHARE_WRITE 2, FILE_SHARE_DELETE 4), DeleteFileW ("fails if an application attempts to delete a file that has
// other handles open for normal I/O" unless they allowed deleting), the _sopen / _wsopen share flags (_SH_DENYRW 0x10,
// _SH_DENYWR 0x20, _SH_DENYRD 0x30, _SH_DENYNO 0x40; _open and fopen open with _SH_DENYNO), and LockFile, LockFileEx,
// UnlockFile, UnlockFileEx ("Locking a region of a file gives the locking process exclusive access to the specified
// region"; an exclusive lock cannot overlap a locked region, shared locks may overlap shared locks; unlocking names
// exactly a region that was locked, else ERROR_NOT_LOCKED; LOCKFILE_FAIL_IMMEDIATELY 1, LOCKFILE_EXCLUSIVE_LOCK 2).
// Our own design, on Linux's open file description locks (fcntl F_OFD_SETLK, man 2 fcntl), which belong to an open
// file as a Windows lock belongs to a handle, and are seen by other processes too.
//
// The sharing table lives in this process only: another okay-winrun process does not see this one's share modes
// (locks it does see).
#include <cstdint>
#include <sys/types.h>

namespace okaywinrun {

// What an open asks for and allows: bits of these.
constexpr uint32_t kShareRead = 1, kShareWrite = 2, kShareDelete = 4;

// The read / write / delete access an access mask asks for (GENERIC_*, FILE_READ_DATA, FILE_WRITE_DATA,
// FILE_APPEND_DATA, FILE_EXECUTE, DELETE), as kShare* bits.
uint32_t ShareAccessOf(uint32_t accessMask);

// Whether an open of the file (dev, ino) asking for `access` and allowing `share` fits with every open there is now.
// Hold ShareLock() from the check until ShareAdd, so no other thread opens in between.
bool ShareFits(dev_t dev, ino_t ino, uint32_t access, uint32_t share);
// Records an open; the token goes to ShareRemove when it closes. An open with no read, write or delete access takes part
// in no sharing check (as on Windows) and gets token 0.
uint64_t ShareAdd(dev_t dev, ino_t ino, uint32_t access, uint32_t share);
void ShareRemove(uint64_t token);
// The lock every sharing check and open holds.
void ShareLockAcquire();
void ShareLockRelease();
struct ShareGuard {
    explicit ShareGuard(bool take = true) : held(take) { if (held) ShareLockAcquire(); }
    ~ShareGuard() { if (held) ShareLockRelease(); }
    ShareGuard(const ShareGuard&) = delete;
    ShareGuard& operator=(const ShareGuard&) = delete;
    bool held;
};
// Whether an open of `path` takes part in sharing and may hold ShareLock() while it opens: a file, a folder, or a name
// that is not there yet. Not a device or a FIFO, whose open can wait for another thread (that would then wait for the
// lock).
bool ShareablePath(const char* path);
// Whether the file at `path` (not following a final link) may be deleted or renamed: no open of it withholds
// FILE_SHARE_DELETE. True for a file that is not there.
bool ShareAllowsDelete(const char* path);

// msvcrt's descriptors: the token of the open behind a descriptor, removed when the descriptor closes.
void ShareSetFdToken(int fd, uint64_t token);
void ShareCloseFd(int fd);
// msvcrt's share flag (_SH_*) as kShare* bits (anything else: _SH_DENYNO, read and write).
uint32_t ShareOfMsvcrtFlag(int shflag);

// Byte-range locks of one open file (a FileObject's descriptor): LockFileEx and UnlockFileEx's work. Each returns 0 or
// a Win32 error code (ERROR_LOCK_VIOLATION 33, ERROR_NOT_LOCKED 158, ERROR_INVALID_PARAMETER 87).
uint32_t LockRange(int fd, uint64_t offset, uint64_t length, bool exclusive, bool failImmediately);
uint32_t UnlockRange(int fd, uint64_t offset, uint64_t length);
// Drops the record of a descriptor's locks (Linux drops the locks themselves when the open file closes).
void ForgetLocks(int fd);
// Whether reading (write = false) or writing [offset, offset + length) through `fd` is kept out by a lock: another
// open's exclusive lock for a read, any other open's lock or this open's shared lock for a write ("Locking a region
// ... denies all other processes both read and write access"; "a shared lock ... denies all processes write access").
bool RangeLockedAgainst(int fd, uint64_t offset, uint64_t length, bool write);

// ReadFile and WriteFile with an OVERLAPPED on a file (ReadFile's "synchronous file handles" rules): the transfer
// starts at the structure's Offset / OffsetHigh, and afterwards the file pointer is just past it, Internal holds the
// status (0, or STATUS_END_OF_FILE 0xC0000011) and InternalHigh the bytes moved, and hEvent, when given, is set.
// OverlappedPosition gives the offset for a regular file, or -1 when the handle has no position (a pipe, the console),
// where the OVERLAPPED is ignored. OverlappedDone records the result.
int64_t OverlappedPosition(const void* ov, int fd);
void OverlappedDone(void* ov, uint32_t status, uint64_t bytes);

}  // namespace okaywinrun
