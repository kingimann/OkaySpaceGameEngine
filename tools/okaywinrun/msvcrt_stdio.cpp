// okay-winrun's msvcrt: FILE streams and the printf family (msvcrt.hpp says how the C runtime files were written).
//
// Written from Microsoft's documentation of fopen / _wfopen / _fdopen (the mode letters r, w, a, +, t, b), fread,
// fwrite, fgetc, fputc, fgets, fputs, ungetc, fseek / _fseeki64, ftell / _ftelli64, fflush, setvbuf (_IOFBF, _IOLBF,
// _IONBF), fclose, feof, ferror, clearerr, _fileno, __iob_func (the array of the standard streams), printf / fprintf /
// sprintf / _snprintf / _vscprintf (what each returns, and that _snprintf adds no terminating zero when the text fills
// the buffer). The FILE layout a MinGW program sees is Microsoft's struct _iobuf from the x64 C runtime headers:
// _ptr, _cnt, _base, _flag, _file, _charbuf, _bufsiz, _tmpfname (48 bytes); okay-winrun keeps its own buffer elsewhere
// and leaves _cnt at 0, so code that reads the structure directly always calls _filbuf / _flsbuf, which we provide.
// Text mode, as Microsoft documents it: a line feed is written as CR LF, CR LF reads as LF, Ctrl+Z ends the input.
// Buffering, matching what Wine shows: stdout is fully buffered unless it is a terminal, stderr is not buffered.
#include "files.hpp"
#include "msvcrt.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <unistd.h>
#include <vector>

namespace okaywinrun {
namespace crt {
namespace {

struct MsFile {
    char* ptr;
    int cnt;
    char* base;
    int flag;
    int file;
    int charbuf;
    int bufsiz;
    char* tmpfname;
};
static_assert(sizeof(MsFile) == 48, "Microsoft's FILE is 48 bytes on x64");

// A stream fopen makes is a FILE followed by a CRITICAL_SECTION (40 bytes on x64): MinGW's own _lock_file locks a
// stream outside the __iob_func array by calling EnterCriticalSection on the bytes right after its FILE, and the
// standard streams with _lock(16 + index). The critical section is made and destroyed with our own kernel32's
// functions.
struct MsFileX {
    MsFile file;
    uint8_t lock[40];
};

using CsFn = void(MSABI*)(void*);
void CallCs(const char* name, void* cs) {
    if (auto fn = reinterpret_cast<CsFn>(FindExport("kernel32.dll", name))) fn(cs);
}

// _flag bits (Microsoft's stdio.h).
constexpr int kIoRead = 0x1, kIoWrt = 0x2, kIoNbf = 0x4, kIoEof = 0x10, kIoErr = 0x20, kIoRw = 0x80;
constexpr int kIoFbfMode = 0x0000, kIoLbfMode = 0x0040, kIoNbfMode = 0x0004;  // setvbuf's modes

enum class Buffering { Full, None };

struct Stream {
    MsFile* file = nullptr;
    int fd = -1;
    bool canRead = false, canWrite = false, text = true;
    bool eof = false, error = false;
    bool ownsFd = true;
    Buffering buffering = Buffering::Full;
    size_t bufferSize = 4096;
    std::string out;          // raw bytes waiting to be written (already translated)
    std::vector<char> in;     // raw bytes read ahead
    size_t inPos = 0;
    std::vector<int> ungot;   // characters pushed back by ungetc, last first
    std::recursive_mutex lock;
};

constexpr int kIobCount = 20;  // _IOB_ENTRIES
MsFile gIob[kIobCount];

std::mutex& TableLock() {
    static std::mutex m;
    return m;
}
std::map<MsFile*, Stream*>& Streams() {
    static std::map<MsFile*, Stream*> s;
    return s;
}

void SyncFlags(Stream& s) {
    int f = s.file->flag & ~(kIoEof | kIoErr);
    if (s.eof) f |= kIoEof;
    if (s.error) f |= kIoErr;
    s.file->flag = f;
    s.file->file = s.fd;
}

Stream* MakeStd(int fd) {
    auto* s = new Stream;
    s->file = &gIob[fd];
    s->fd = fd;
    s->canRead = fd == 0;
    s->canWrite = fd != 0;
    s->ownsFd = false;
    s->buffering = (fd == 2 || isatty(fd)) ? Buffering::None : Buffering::Full;
    gIob[fd].flag = (fd == 0 ? kIoRead : kIoWrt) | (s->buffering == Buffering::None ? kIoNbf : 0);
    gIob[fd].file = fd;
    return s;
}

void InitStd() {
    static std::once_flag once;
    std::call_once(once, [] {
        std::lock_guard<std::mutex> lock(TableLock());
        for (int fd = 0; fd < 3; ++fd) Streams()[&gIob[fd]] = MakeStd(fd);
    });
}

Stream* Of(MsFile* f) {
    InitStd();
    std::lock_guard<std::mutex> lock(TableLock());
    auto it = Streams().find(f);
    return it == Streams().end() ? nullptr : it->second;
}

// ---- the stream engine ----

bool FlushOut(Stream& s) {
    if (s.out.empty()) return true;
    const bool ok = WriteAll(s.fd, s.out.data(), s.out.size());
    s.out.clear();
    if (!ok) s.error = true;
    return ok;
}

// Before writing: give back bytes read ahead (the file position goes back to where the program is).
void StopReading(Stream& s) {
    const size_t unread = s.in.size() - s.inPos;
    if (unread) lseek(s.fd, -static_cast<off_t>(unread), SEEK_CUR);
    s.in.clear();
    s.inPos = 0;
    s.ungot.clear();
}

void PutRaw(Stream& s, const char* p, size_t n) {
    if (!s.in.empty() || !s.ungot.empty()) StopReading(s);
    if (!s.text) s.out.append(p, n);
    else
        for (size_t i = 0; i < n; ++i) {
            if (p[i] == '\n') s.out += '\r';
            s.out += p[i];
        }
    if (s.buffering == Buffering::None || s.out.size() >= s.bufferSize) FlushOut(s);
}

// After a whole call: an unbuffered stream writes out what that call made.
void EndCall(Stream& s) {
    if (s.buffering == Buffering::None) FlushOut(s);
    SyncFlags(s);
}

bool Refill(Stream& s) {
    FlushOut(s);
    s.in.resize(s.bufferSize ? s.bufferSize : 4096);
    s.inPos = 0;
    ssize_t n;
    do n = read(s.fd, s.in.data(), s.in.size()); while (n < 0 && errno == EINTR);
    if (n <= 0) {
        s.in.clear();
        if (n < 0) { s.error = true; FailFromLinux(); }
        else s.eof = true;
        return false;
    }
    s.in.resize(static_cast<size_t>(n));
    return true;
}

int RawByte(Stream& s) {
    if (s.inPos >= s.in.size() && !Refill(s)) return -1;
    return static_cast<unsigned char>(s.in[s.inPos++]);
}

// One character, with text-mode translation; -1 at the end or on an error.
int GetChar(Stream& s) {
    if (!s.canRead) { s.error = true; Errno() = kEBADF; return -1; }
    if (!s.ungot.empty()) {
        const int c = s.ungot.back();
        s.ungot.pop_back();
        return c;
    }
    if (s.eof) return -1;
    int c = RawByte(s);
    if (c < 0 || !s.text) return c;
    if (c == 0x1A) { s.eof = true; --s.inPos; return -1; }
    if (c == '\r') {
        const int next = RawByte(s);
        if (next == '\n') return '\n';
        if (next >= 0) --s.inPos;
        else s.eof = false;  // the CR is a character; the end shows on the next read
    }
    return c;
}

// ---- opening ----

// The mode letters: r, w, a with an optional +, then t / b (others such as c, n, S, R, T, D, N are accepted and
// ignored). False for a mode that is not valid.
bool ParseMode(const char* mode, int& flags, bool& text) {
    if (!mode) return false;
    switch (*mode) {
        case 'r': flags = kORdOnly; break;
        case 'w': flags = kOWrOnly | kOCreat | kOTrunc; break;
        case 'a': flags = kOWrOnly | kOCreat | kOAppend; break;
        default: return false;
    }
    text = (FmodeValue() & kOBinary) == 0;
    for (const char* p = mode + 1; *p && *p != ','; ++p) {
        if (*p == '+') flags = (flags & ~3) | kORdWr;
        else if (*p == 't') text = true;
        else if (*p == 'b') text = false;
        else if (*p == ' ') continue;
        else if (!std::strchr("cnSRTDNxU", *p)) return false;
    }
    return true;
}

MsFile* Attach(int fd, int flags, bool text, bool ownsFd) {
    InitStd();
    auto* s = new Stream;
    auto* fx = new MsFileX{};
    CallCs("InitializeCriticalSection", fx->lock);
    MsFile* f = &fx->file;
    s->file = f;
    s->fd = fd;
    s->canRead = (flags & 3) != kOWrOnly;
    s->canWrite = (flags & 3) != kORdOnly;
    s->text = text;
    s->ownsFd = ownsFd;
    f->flag = (s->canRead && s->canWrite) ? kIoRw : s->canRead ? kIoRead : kIoWrt;
    f->file = fd;
    SetFdText(fd, text);
    std::lock_guard<std::mutex> lock(TableLock());
    Streams()[f] = s;
    return f;
}

MsFile* OpenPath(const std::string& path, const char* mode) {
    int flags;
    bool text;
    if (!ParseMode(mode, flags, text)) { Errno() = kEINVAL; return nullptr; }
    const int fd = OpenFd(path, flags | kOBinary, 0x180);
    if (fd < 0) return nullptr;
    return Attach(fd, flags, text, true);
}

MsFile* MSABI Fopen(const char* path, const char* mode) {
    if (!path || !*path) { Errno() = kEINVAL; return nullptr; }
    return OpenPath(LinuxPathFromAnsi(path), mode);
}
MsFile* MSABI WFopen(const char16_t* path, const char16_t* mode) {
    if (!path || !*path || !mode) { Errno() = kEINVAL; return nullptr; }
    const std::string m = Utf16ToUtf8(mode);
    return OpenPath(LinuxPathFromWide(path), m.c_str());
}
MsFile* MSABI Fdopen(int fd, const char* mode) {
    int flags;
    bool text;
    if (!FdOpen(fd)) { Errno() = kEBADF; return nullptr; }
    if (!ParseMode(mode, flags, text)) { Errno() = kEINVAL; return nullptr; }
    return Attach(fd, flags, text, true);
}
MsFile* MSABI WFdopen(int fd, const char16_t* mode) {
    const std::string m = Utf16ToUtf8(mode);
    return Fdopen(fd, m.c_str());
}

int CloseStream(MsFile* f) {
    Stream* s = Of(f);
    if (!s) { Errno() = kEINVAL; return -1; }
    bool ok;
    {
        std::lock_guard<std::recursive_mutex> lock(s->lock);
        ok = FlushOut(*s);
        if (s->ownsFd || s->fd > 2) ok = CloseFd(s->fd) == 0 && ok;
    }
    const bool standard = f >= gIob && f < gIob + kIobCount;
    std::lock_guard<std::mutex> lock(TableLock());
    Streams().erase(f);
    delete s;
    if (!standard) {
        auto* fx = reinterpret_cast<MsFileX*>(f);
        CallCs("DeleteCriticalSection", fx->lock);
        delete fx;
    }
    return ok ? 0 : -1;
}

int MSABI Fclose(MsFile* f) { return CloseStream(f); }

// tmpfile: a binary read-write file that disappears when closed.
MsFile* MSABI Tmpfile() {
    const char* dir = std::getenv("TMPDIR");
    std::string pattern = std::string(dir && *dir ? dir : "/tmp") + "/okay-winrun-XXXXXX";
    const int fd = mkstemp(&pattern[0]);
    if (fd < 0) { FailFromLinux(); return nullptr; }
    unlink(pattern.c_str());
    return Attach(fd, kORdWr, false, true);
}

// freopen: the stream (which may be stdin, stdout or stderr) now names `path`.
MsFile* MSABI Freopen(const char* path, const char* mode, MsFile* f) {
    Stream* s = Of(f);
    int flags;
    bool text;
    if (!s || !path || !ParseMode(mode, flags, text)) { Errno() = kEINVAL; return nullptr; }
    const int fd = OpenFd(LinuxPathFromAnsi(path), flags | kOBinary, 0x180);
    if (fd < 0) return nullptr;
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    FlushOut(*s);
    s->in.clear();
    s->inPos = 0;
    s->ungot.clear();
    if (s->fd <= 2) { dup2(fd, s->fd); close(fd); }
    else { CloseFd(s->fd); s->fd = fd; }
    s->canRead = (flags & 3) != kOWrOnly;
    s->canWrite = (flags & 3) != kORdOnly;
    s->text = text;
    s->eof = s->error = false;
    SetFdText(s->fd, text);
    SyncFlags(*s);
    return f;
}

// ---- reading and writing ----

size_t MSABI Fwrite(const void* data, size_t size, size_t count, MsFile* f) {
    Stream* s = Of(f);
    if (!s || !data) { Errno() = kEINVAL; return 0; }
    if (size == 0 || count == 0) return 0;
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    if (!s->canWrite) { s->error = true; Errno() = kEBADF; SyncFlags(*s); return 0; }
    PutRaw(*s, static_cast<const char*>(data), size * count);
    EndCall(*s);
    return s->error ? 0 : count;
}

size_t MSABI Fread(void* data, size_t size, size_t count, MsFile* f) {
    Stream* s = Of(f);
    if (!s || !data) { Errno() = kEINVAL; return 0; }
    if (size == 0 || count == 0) return 0;
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    char* out = static_cast<char*>(data);
    const size_t want = size * count;
    size_t got = 0;
    while (got < want) {
        const int c = GetChar(*s);
        if (c < 0) break;
        out[got++] = static_cast<char>(c);
    }
    SyncFlags(*s);
    return got / size;
}

int MSABI Fputc(int c, MsFile* f) {
    Stream* s = Of(f);
    if (!s) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    if (!s->canWrite) { s->error = true; SyncFlags(*s); return -1; }
    const char ch = static_cast<char>(c);
    PutRaw(*s, &ch, 1);
    EndCall(*s);
    return s->error ? -1 : static_cast<unsigned char>(ch);
}

int MSABI Fputs(const char* text, MsFile* f) {
    Stream* s = Of(f);
    if (!s || !text) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    if (!s->canWrite) { s->error = true; SyncFlags(*s); return -1; }
    PutRaw(*s, text, std::strlen(text));
    EndCall(*s);
    return s->error ? -1 : 0;
}

int MSABI Puts(const char* text) {
    Stream* s = Of(&gIob[1]);
    if (!text) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    PutRaw(*s, text, std::strlen(text));
    PutRaw(*s, "\n", 1);
    EndCall(*s);
    return s->error ? -1 : 0;
}

int MSABI Putchar(int c) { return Fputc(c, &gIob[1]); }

int MSABI Fgetc(MsFile* f) {
    Stream* s = Of(f);
    if (!s) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    const int c = GetChar(*s);
    SyncFlags(*s);
    return c;
}

int MSABI Getchar() { return Fgetc(&gIob[0]); }

char* MSABI Fgets(char* buffer, int size, MsFile* f) {
    Stream* s = Of(f);
    if (!s || !buffer || size <= 0) { Errno() = kEINVAL; return nullptr; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    int n = 0;
    while (n < size - 1) {
        const int c = GetChar(*s);
        if (c < 0) break;
        buffer[n++] = static_cast<char>(c);
        if (c == '\n') break;
    }
    SyncFlags(*s);
    if (n == 0) return nullptr;
    buffer[n] = 0;
    return buffer;
}

int MSABI Ungetc(int c, MsFile* f) {
    Stream* s = Of(f);
    if (!s || c == -1) return -1;
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    s->ungot.push_back(static_cast<unsigned char>(c));
    s->eof = false;
    SyncFlags(*s);
    return static_cast<unsigned char>(c);
}

// _filbuf / _flsbuf: what Microsoft's getc / putc macros call when _cnt runs out (always, here).
int MSABI Filbuf(MsFile* f) { return Fgetc(f); }
int MSABI Flsbuf(int c, MsFile* f) { return Fputc(c, f); }

// fputwc / fgetwc on a narrow (text or binary) stream: the character as one byte when it fits, as msvcrt's "C"
// locale does; fputws likewise.
uint16_t MSABI Fputwc(uint16_t c, MsFile* f) {
    if (c > 0xFF) { Errno() = kEILSEQ; return 0xFFFF; }
    return Fputc(c, f) < 0 ? 0xFFFF : c;
}
uint16_t MSABI Fgetwc(MsFile* f) {
    const int c = Fgetc(f);
    return c < 0 ? 0xFFFF : static_cast<uint16_t>(c);
}
// ungetwc: puts one character back; on a narrow stream it must fit in one byte (the "C" locale), as fgetwc read it.
uint16_t MSABI Ungetwc(uint16_t c, MsFile* f) {
    if (c == 0xFFFF || c > 0xFF) return 0xFFFF;
    return Ungetc(c, f) < 0 ? 0xFFFF : c;
}
int MSABI Fputws(const char16_t* text, MsFile* f) {
    if (!text) { Errno() = kEINVAL; return -1; }
    for (; *text; ++text)
        if (Fputwc(*text, f) == 0xFFFF) return -1;
    return 0;
}

// ---- position, state and buffering ----

int64_t TellStream(Stream& s) {
    off_t pos = lseek(s.fd, 0, SEEK_CUR);
    if (pos < 0) { FailFromLinux(); return -1; }
    pos += static_cast<off_t>(s.out.size());
    pos -= static_cast<off_t>(s.in.size() - s.inPos);
    pos -= static_cast<off_t>(s.ungot.size());
    return pos < 0 ? 0 : pos;
}

int SeekStream(Stream& s, int64_t offset, int origin) {
    if (origin < 0 || origin > 2) { Errno() = kEINVAL; return -1; }
    if (origin == 1) {  // relative to where the program is, not to what was read ahead
        const int64_t here = TellStream(s);
        if (here < 0) return -1;
        offset += here;
        origin = 0;
    }
    FlushOut(s);
    s.in.clear();
    s.inPos = 0;
    s.ungot.clear();
    if (lseek(s.fd, offset, origin == 0 ? SEEK_SET : SEEK_END) < 0) return FailFromLinux();
    s.eof = false;
    return 0;
}

int MSABI FseekI64(MsFile* f, int64_t offset, int origin) {
    Stream* s = Of(f);
    if (!s) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    const int r = SeekStream(*s, offset, origin);
    SyncFlags(*s);
    return r;
}
int MSABI Fseek(MsFile* f, int32_t offset, int origin) { return FseekI64(f, offset, origin); }  // Microsoft's long: 32 bits

int64_t MSABI FtellI64(MsFile* f) {
    Stream* s = Of(f);
    if (!s) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    return TellStream(*s);
}
int32_t MSABI Ftell(MsFile* f) { return static_cast<int32_t>(FtellI64(f)); }

int MSABI Fgetpos(MsFile* f, int64_t* pos) {
    if (!pos) { Errno() = kEINVAL; return -1; }
    *pos = FtellI64(f);
    return *pos < 0 ? -1 : 0;
}
int MSABI Fsetpos(MsFile* f, const int64_t* pos) { return pos ? FseekI64(f, *pos, 0) : (Errno() = kEINVAL, -1); }

void MSABI Rewind(MsFile* f) {
    Stream* s = Of(f);
    if (!s) return;
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    SeekStream(*s, 0, 0);
    s->error = false;
    SyncFlags(*s);
}

int MSABI Feof(MsFile* f) {
    Stream* s = Of(f);
    return s && s->eof ? kIoEof : 0;
}
int MSABI Ferror(MsFile* f) {
    Stream* s = Of(f);
    return s && s->error ? kIoErr : 0;
}
void MSABI Clearerr(MsFile* f) {
    Stream* s = Of(f);
    if (!s) return;
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    s->eof = s->error = false;
    SyncFlags(*s);
}
int MSABI Fileno(MsFile* f) {
    Stream* s = Of(f);
    if (!s) { Errno() = kEINVAL; return -1; }
    return s->fd;
}

int MSABI Fflush(MsFile* f) {
    if (!f) { FlushAllStreams(); return 0; }
    Stream* s = Of(f);
    if (!s) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    const bool ok = FlushOut(*s);
    SyncFlags(*s);
    return ok ? 0 : -1;
}

int MSABI FlushAll() {
    FlushAllStreams();
    InitStd();
    std::lock_guard<std::mutex> lock(TableLock());
    return static_cast<int>(Streams().size());
}

int MSABI CloseAll() {
    std::vector<MsFile*> files;
    {
        InitStd();
        std::lock_guard<std::mutex> lock(TableLock());
        for (auto& kv : Streams())
            if (kv.first < gIob || kv.first >= gIob + kIobCount) files.push_back(kv.first);
    }
    for (MsFile* f : files) CloseStream(f);
    return static_cast<int>(files.size());
}

int MSABI Setvbuf(MsFile* f, char* /*buffer*/, int mode, size_t size) {
    Stream* s = Of(f);
    if (!s || (mode != kIoFbfMode && mode != kIoLbfMode && mode != kIoNbfMode)) { Errno() = kEINVAL; return -1; }
    if (mode != kIoNbfMode && (size < 2 || size > INT32_MAX)) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    FlushOut(*s);
    // _IOLBF is the same as _IOFBF in Microsoft's runtime, as its documentation says.
    s->buffering = mode == kIoNbfMode ? Buffering::None : Buffering::Full;
    if (mode != kIoNbfMode) s->bufferSize = size;
    s->file->flag = (s->file->flag & ~kIoNbf) | (mode == kIoNbfMode ? kIoNbf : 0);
    return 0;
}
void MSABI Setbuf(MsFile* f, char* buffer) { Setvbuf(f, buffer, buffer ? kIoFbfMode : kIoNbfMode, 4096); }

void MSABI LockFile(MsFile* f) {
    if (Stream* s = Of(f)) s->lock.lock();
}
void MSABI UnlockFile(MsFile* f) {
    if (Stream* s = Of(f)) s->lock.unlock();
}

MsFile* MSABI IobFunc() {
    InitStd();
    return gIob;
}

// ---- the printf family ----

struct StreamSink : Sink {
    Stream& s;
    explicit StreamSink(Stream& st) : s(st) {}
    void Put(const char* p, size_t n) override { PutRaw(s, p, n); }
};

int PrintTo(MsFile* f, const char* format, const char* args) {
    Stream* s = Of(f);
    if (!s || !format) { Errno() = kEINVAL; return -1; }
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    if (!s->canWrite) { s->error = true; SyncFlags(*s); return -1; }
    StreamSink sink(*s);
    const int n = FormatMs(sink, format, args);
    EndCall(*s);
    return s->error ? -1 : n;
}

// A buffer of `limit` characters (or no limit); counts everything it is offered.
struct BufferSink : Sink {
    char* buffer;
    size_t limit, used = 0;
    BufferSink(char* b, size_t l) : buffer(b), limit(l) {}
    void Put(const char* p, size_t n) override {
        for (size_t i = 0; i < n; ++i, ++used)
            if (buffer && used < limit) buffer[used] = p[i];
    }
};

int PrintBuffer(char* buffer, size_t limit, const char* format, const char* args) {
    BufferSink sink(buffer, limit);
    const int n = FormatMs(sink, format, args);
    if (n < 0) return n;
    if (static_cast<size_t>(n) < limit) buffer[n] = 0;
    return n;
}

// _snprintf: up to `count` characters; a zero only when there is room; -1 when the text did not fit.
int SnPrint(char* buffer, size_t count, const char* format, const char* args) {
    if (!format || (!buffer && count)) { Errno() = kEINVAL; return -1; }
    const int n = PrintBuffer(buffer, count, format, args);
    return (n >= 0 && static_cast<size_t>(n) > count) ? -1 : n;
}

int MSABI Printf(const char* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = PrintTo(&gIob[1], format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Fprintf(MsFile* f, const char* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = PrintTo(f, format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Sprintf(char* buffer, const char* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = buffer && format ? PrintBuffer(buffer, SIZE_MAX, format, ap) : (Errno() = kEINVAL, -1);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Snprintf(char* buffer, size_t count, const char* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = SnPrint(buffer, count, format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Scprintf(const char* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    BufferSink sink(nullptr, 0);
    const int n = format ? FormatMs(sink, format, ap) : (Errno() = kEINVAL, -1);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Vprintf(const char* format, const char* args) { return PrintTo(&gIob[1], format, args); }
int MSABI Vfprintf(MsFile* f, const char* format, const char* args) { return PrintTo(f, format, args); }
int MSABI Vsprintf(char* buffer, const char* format, const char* args) {
    return buffer && format ? PrintBuffer(buffer, SIZE_MAX, format, args) : (Errno() = kEINVAL, -1);
}
int MSABI Vsnprintf(char* buffer, size_t count, const char* format, const char* args) {
    return SnPrint(buffer, count, format, args);
}
int MSABI Vscprintf(const char* format, const char* args) {
    BufferSink sink(nullptr, 0);
    return format ? FormatMs(sink, format, args) : (Errno() = kEINVAL, -1);
}

// ---- the wide printf family ----

// To a stream: each wide character as one byte when below 256, else '?' (the "C" locale's conversion).
int WidePrintTo(MsFile* f, const char16_t* format, const char* args) {
    Stream* s = Of(f);
    std::u16string w;
    if (!s || !FormatMsWide(w, format, args)) { Errno() = kEINVAL; return -1; }
    std::string bytes;
    for (char16_t c : w) bytes += c < 256 ? static_cast<char>(c) : '?';
    std::lock_guard<std::recursive_mutex> lock(s->lock);
    if (!s->canWrite) { s->error = true; SyncFlags(*s); return -1; }
    PutRaw(*s, bytes.data(), bytes.size());
    EndCall(*s);
    return s->error ? -1 : static_cast<int>(w.size());
}

// Into a buffer of `limit` wide characters. Counted (_snwprintf): a zero only when there is room, -1 when the text did
// not fit. Not counted (the old swprintf): no limit.
int WidePrintBuffer(char16_t* buffer, size_t limit, bool counted, const char16_t* format, const char* args) {
    std::u16string w;
    if (!format || (!buffer && limit) || !FormatMsWide(w, format, args)) { Errno() = kEINVAL; return -1; }
    const size_t n = std::min(w.size(), limit);
    if (buffer) std::memcpy(buffer, w.data(), n * sizeof(char16_t));
    if (w.size() < limit) buffer[w.size()] = 0;
    if (counted && w.size() > limit) return -1;
    return static_cast<int>(w.size());
}

int MSABI Wprintf(const char16_t* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = WidePrintTo(&gIob[1], format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Fwprintf(MsFile* f, const char16_t* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = WidePrintTo(f, format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Snwprintf(char16_t* buffer, size_t count, const char16_t* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = WidePrintBuffer(buffer, count, true, format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
// msvcrt's own swprintf has no size: swprintf(buffer, format, ...).
int MSABI Swprintf(char16_t* buffer, const char16_t* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = buffer ? WidePrintBuffer(buffer, SIZE_MAX / 2, false, format, ap) : (Errno() = kEINVAL, -1);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Scwprintf(const char16_t* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    std::u16string w;
    const int n = FormatMsWide(w, format, ap) ? static_cast<int>(w.size()) : (Errno() = kEINVAL, -1);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Vwprintf(const char16_t* format, const char* args) { return WidePrintTo(&gIob[1], format, args); }
int MSABI Vfwprintf(MsFile* f, const char16_t* format, const char* args) { return WidePrintTo(f, format, args); }
int MSABI Vsnwprintf(char16_t* buffer, size_t count, const char16_t* format, const char* args) {
    return WidePrintBuffer(buffer, count, true, format, args);
}
int MSABI Vswprintf(char16_t* buffer, const char16_t* format, const char* args) {
    return buffer ? WidePrintBuffer(buffer, SIZE_MAX / 2, false, format, args) : (Errno() = kEINVAL, -1);
}
int MSABI Vscwprintf(const char16_t* format, const char* args) {
    std::u16string w;
    return FormatMsWide(w, format, args) ? static_cast<int>(w.size()) : (Errno() = kEINVAL, -1);
}

// perror: "text: message" (or just the message) and a line feed, on stderr.
void MSABI Perror(const char* text) {
    std::string line = text && *text ? std::string(text) + ": " : std::string();
    line += ErrorText(Errno());
    line += '\n';
    Fputs(line.c_str(), &gIob[2]);
}

#define X(name, fn) {"msvcrt.dll", name, reinterpret_cast<void*>(fn)}
const Export kStdio[] = {
    X("__iob_func", &IobFunc), X("_iob", gIob), X("fopen", &Fopen), X("_wfopen", &WFopen), X("_fdopen", &Fdopen),
    X("_wfdopen", &WFdopen), X("fclose", &Fclose), X("_fcloseall", &CloseAll), X("tmpfile", &Tmpfile),
    X("freopen", &Freopen), X("fwrite", &Fwrite), X("fread", &Fread), X("fputc", &Fputc), X("putc", &Fputc),
    X("fputs", &Fputs), X("puts", &Puts), X("putchar", &Putchar), X("_fputchar", &Putchar), X("fgetc", &Fgetc),
    X("getc", &Fgetc), X("getchar", &Getchar), X("_fgetchar", &Getchar), X("fgets", &Fgets), X("ungetc", &Ungetc),
    X("_filbuf", &Filbuf), X("_flsbuf", &Flsbuf), X("fputwc", &Fputwc), X("putwc", &Fputwc), X("fgetwc", &Fgetwc),
    X("getwc", &Fgetwc), X("ungetwc", &Ungetwc), X("fputws", &Fputws),
    X("fseek", &Fseek), X("_fseeki64", &FseekI64), X("ftell", &Ftell), X("_ftelli64", &FtellI64),
    X("fgetpos", &Fgetpos), X("fsetpos", &Fsetpos), X("rewind", &Rewind), X("feof", &Feof), X("ferror", &Ferror),
    X("clearerr", &Clearerr), X("_fileno", &Fileno), X("fflush", &Fflush), X("_flushall", &FlushAll),
    X("setvbuf", &Setvbuf), X("setbuf", &Setbuf), X("_lock_file", &LockFile), X("_unlock_file", &UnlockFile),
    X("printf", &Printf), X("fprintf", &Fprintf), X("sprintf", &Sprintf), X("_snprintf", &Snprintf),
    X("_scprintf", &Scprintf), X("vprintf", &Vprintf), X("vfprintf", &Vfprintf), X("vsprintf", &Vsprintf),
    X("_vsnprintf", &Vsnprintf), X("_vscprintf", &Vscprintf), X("perror", &Perror),
    X("wprintf", &Wprintf), X("fwprintf", &Fwprintf), X("_snwprintf", &Snwprintf), X("swprintf", &Swprintf),
    X("_swprintf", &Swprintf), X("_scwprintf", &Scwprintf), X("vwprintf", &Vwprintf), X("vfwprintf", &Vfwprintf),
    X("_vsnwprintf", &Vsnwprintf), X("vswprintf", &Vswprintf), X("_vswprintf", &Vswprintf), X("_vscwprintf", &Vscwprintf),
};
#undef X
const RegisterExports<sizeof(kStdio) / sizeof(kStdio[0])> gStdio(kStdio);

}  // namespace

int ReadStreamChar(void* file) { return Fgetc(static_cast<MsFile*>(file)); }
void UnreadStreamChar(void* file, int c) { Ungetc(c, static_cast<MsFile*>(file)); }
void* StandardStream(int index) {
    InitStd();
    return &gIob[index];
}

void FlushAllStreams() {
    InitStd();
    std::vector<Stream*> all;
    {
        std::lock_guard<std::mutex> lock(TableLock());
        for (auto& kv : Streams()) all.push_back(kv.second);
    }
    // A thread that ended inside a stream call (killed by ExitProcess) may still hold its lock: wait a little, then
    // leave that stream rather than hang the exit.
    for (Stream* s : all) {
        std::unique_lock<std::recursive_mutex> lock(s->lock, std::defer_lock);
        for (int tries = 0; tries < 200 && !lock.try_lock(); ++tries) usleep(1000);
        if (lock.owns_lock()) FlushOut(*s);
    }
}

}  // namespace crt
}  // namespace okaywinrun
