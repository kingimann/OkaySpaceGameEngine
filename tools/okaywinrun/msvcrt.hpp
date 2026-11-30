#pragma once
// okay-winrun's own msvcrt.dll, the C runtime MinGW programs import: what its files (msvcrt_*.cpp) share.
//
// The parts: msvcrt_start.cpp (start-up, exit, memory, environment, errno, signals, locale), msvcrt_format.cpp (our
// printf formatter), msvcrt_stdio.cpp (FILE streams and the printf family), msvcrt_io.cpp (file descriptors, stat,
// directories, find), msvcrt_string.cpp (strings, ctype, wide characters, number parsing), msvcrt_math.cpp (math and
// time). Each file says what it was written from: Microsoft's documentation of each function and data layout on
// learn.microsoft.com, the C standard, and POSIX for the Linux calls underneath. Where Microsoft's documentation leaves
// a detail open (the exact text of a message, the look of infinity in printf), the behaviour was found by running the
// same test program under Wine as a black box and comparing the output. Nothing was taken from any other C runtime.
#include <cstddef>
#include <cstdint>
#include <string>

#define MSABI __attribute__((ms_abi))

namespace okaywinrun {
namespace crt {

// ---- errno (msvcrt_start.cpp) ----
// The calling thread's errno, in msvcrt's numbering (Microsoft's errno constants; 1..34 equal Linux's).
int& Errno();
// A Linux errno value in msvcrt's numbering.
int MsErrnoFromLinux(int linuxErrno);
// Errno() = the msvcrt number of the current Linux errno; returns -1 for the caller's convenience.
int FailFromLinux();
// msvcrt's errno constants used across files.
constexpr int kEBADF = 9, kENOMEM = 12, kEACCES = 13, kEEXIST = 17, kEINVAL = 22, kEMFILE = 24, kENOSPC = 28,
              kERANGE = 34, kEILSEQ = 42;

// The program's _fmode (0 or _O_TEXT: text by default; _O_BINARY: binary), which MinGW's start-up code may set.
int& FmodeValue();

// strerror's text for an msvcrt errno value (msvcrt_string.cpp).
const char* ErrorText(int msErrno);

// ---- file descriptors (msvcrt_io.cpp) ----
// msvcrt's open flags (_O_* in Microsoft's documentation of _open).
constexpr int kORdOnly = 0x0000, kOWrOnly = 0x0001, kORdWr = 0x0002, kOAppend = 0x0008, kOCreat = 0x0100,
              kOTrunc = 0x0200, kOExcl = 0x0400, kOText = 0x4000, kOBinary = 0x8000;
// Opens a Linux path with msvcrt flags; the descriptor, or -1 with Errno() set. `shflag` is _sopen's share flag
// (_SH_DENYNO 0x40 for _open and fopen): an open that does not fit the file's other opens fails with EACCES, as
// Microsoft's _sopen documents (share.hpp).
int OpenFd(const std::string& linuxPath, int msFlags, int permission, int shflag = 0x40);
// The Linux descriptor behind a C runtime descriptor (they are the same numbers), or -1 when it is not open.
bool FdOpen(int fd);
// Whether a descriptor is in text mode (LF <-> CR LF on write and read, Ctrl+Z ends a read).
bool FdText(int fd);
void SetFdText(int fd, bool text);
// Writes and reads with text-mode translation; -1 with Errno() set on failure.
int WriteFd(int fd, const void* data, unsigned count);
int ReadFd(int fd, void* data, unsigned count);
int CloseFd(int fd);
// Whole-buffer write with no translation (the stream layer translates itself); false on failure.
bool WriteAll(int fd, const char* data, size_t count);

// ---- streams (msvcrt_stdio.cpp) ----
// Writes out every stream's buffer (exit, _cexit, fflush(NULL)).
void FlushAllStreams();

// One character from a FILE (text-mode translation included), -1 at the end; and its push-back (scanf, msvcrt_scan.cpp).
int ReadStreamChar(void* file);
void UnreadStreamChar(void* file, int c);
// stdin (0), stdout (1) or stderr (2) as a FILE*.
void* StandardStream(int index);

// ---- formatter (msvcrt_format.cpp) ----
struct Sink {
    virtual ~Sink() = default;
    virtual void Put(const char* s, size_t n) = 0;
};
// Formats like msvcrt's printf, reading the arguments from a Microsoft x64 va_list (one 8-byte slot per argument, as
// the x64 calling convention lays out a variadic call). Returns the number of characters produced.
int FormatMs(Sink& out, const char* format, const char* args);
// The same for the wide family (wprintf, swprintf, ...): %s and %c take wide arguments unless written %hs / %hc, %S and
// %C narrow ones. False for a null format.
bool FormatMsWide(std::u16string& out, const char16_t* format, const char* args);

// ---- process (msvcrt_start.cpp) ----
// Runs the _onexit / atexit functions (last registered first), writes out the streams, then ends the process.
[[noreturn]] void ExitProcessWith(int code);

// ---- time (msvcrt_math.cpp) ----
// Microsoft's struct tm: nine ints, as in the C standard.
struct MsTm {
    int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst;
};
// strftime's work into `out`; false when a directive is not valid (msvcrt then returns 0).
bool FormatTime(std::string& out, const char* format, const MsTm& tm);

}  // namespace crt
}  // namespace okaywinrun
