// okay-ms own header <io.h>: the low-level file functions of the Microsoft C runtime, declarations only, written from
// Microsoft's public C runtime reference (the pages of _open, _close, _read, _write, _lseek, _commit, _access, _dup,
// _isatty, _setmode, _get_osfhandle and the others named here: their documented prototypes, "Required header <io.h>").
// The runtime DLLs export these names (ucrtbase.dll, msvcrt.dll); okay-ms's own runtime does not define them, so a
// program that calls one links only against a library that does. The open flags are in <fcntl.h>. Round 36
// (SaveFile.cpp's `_commit(_fileno(f))`).
#pragma once
extern "C" {
int _access(const char *path, int mode);
int _waccess(const unsigned short *path, int mode);
int _chmod(const char *path, int mode);
int _close(int fd);
int _commit(int fd);
int _creat(const char *path, int mode);
int _dup(int fd);
int _dup2(int fd1, int fd2);
int _eof(int fd);
long _filelength(int fd);
long long _filelengthi64(int fd);
int _isatty(int fd);
int _locking(int fd, int mode, long nbytes);
long _lseek(int fd, long offset, int origin);
long long _lseeki64(int fd, long long offset, int origin);
int _open(const char *path, int oflag, ...);
int _wopen(const unsigned short *path, int oflag, ...);
int _read(int fd, void *buffer, unsigned int count);
int _write(int fd, const void *buffer, unsigned int count);
int _setmode(int fd, int mode);
int _sopen(const char *path, int oflag, int shflag, ...);
long _tell(int fd);
long long _telli64(int fd);
int _umask(int mode);
int _unlink(const char *path);
int _wunlink(const unsigned short *path);
long long _get_osfhandle(int fd);
int _open_osfhandle(long long handle, int flags);
// Finding files (Round 47; shared/LongPathForm.hpp's ListDir): the pages of _wfindfirst64, _wfindnext64, _findclose and
// the _wfinddata64_t structure ("File attribute constants" for the _A_ values). The structure: attrib (unsigned), the
// creation, access and write times (__time64_t), size (__int64) and name (wchar_t[260]): 560 bytes.
#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_SUBDIR 0x10
#define _A_ARCH 0x20
struct _wfinddata64_t {
    unsigned attrib;
    long long time_create;
    long long time_access;
    long long time_write;
    long long size;
    wchar_t name[260];
};
long long _wfindfirst64(const wchar_t *filespec, struct _wfinddata64_t *fileinfo);
int _wfindnext64(long long handle, struct _wfinddata64_t *fileinfo);
int _findclose(long long handle);
}
