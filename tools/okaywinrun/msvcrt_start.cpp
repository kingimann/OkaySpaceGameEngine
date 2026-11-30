// okay-winrun's msvcrt: start-up, exit, memory, environment, errno, signals, locale, threads (msvcrt.hpp says how the
// C runtime files were written).
//
// Written from Microsoft's documentation of each function: __getmainargs / __wgetmainargs (the argument and
// environment arrays a program's start-up code asks for), _initterm (calls each non-null function pointer in a table),
// _onexit / atexit / exit / _cexit / _exit (functions run last-registered first, then streams written out), _errno
// (the calling thread's errno), "errno constants" (msvcrt's numbering), signal / raise (msvcrt's signal numbers,
// SIG_DFL ends the process with exit code 3, a handler is reset to SIG_DFL before it runs), abort and _assert,
// setlocale / localeconv (struct lconv's layout in Microsoft's locale.h documentation), _beginthreadex (CreateThread's
// parameters), rand / srand (a per-thread seed), qsort and bsearch (the comparator is the program's, called in the
// Microsoft x64 convention). Wine was used as a black box for what the documentation leaves open: argv[0] is the
// program's full Windows path; the assert message's exact text; abort prints nothing; rand's sequence.
#include "codepage.hpp"
#include "msvcrt.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace okaywinrun {
namespace crt {

// ---- errno ----

int& Errno() {
    static thread_local int value = 0;
    return value;
}

int MsErrnoFromLinux(int e) {
    if (e >= 1 && e <= 34) return e;  // EPERM .. ERANGE: the same numbers
    switch (e) {
        case EDEADLK: return 36;
        case ENAMETOOLONG: return 38;
        case ENOLCK: return 39;
        case ENOSYS: return 40;
        case ENOTEMPTY: return 41;
        case EILSEQ: return kEILSEQ;
        case ELOOP: return 2;  // no such file
        case EOVERFLOW: return kERANGE;
        default: return kEINVAL;
    }
}

int FailFromLinux() {
    Errno() = MsErrnoFromLinux(errno);
    return -1;
}

namespace {

using VoidFn = void(MSABI*)();
using IntFn = int(MSABI*)();

// ---- start-up ----

int gAppType = 0;
int gFmode = 0;     // _fmode: 0 means text (the documented default)
int gCommode = 0;   // _commode
char** gInitEnv = nullptr;       // __initenv
char16_t** gWInitEnv = nullptr;  // __winitenv
char* gAcmdln = nullptr;         // _acmdln
char16_t* gWcmdln = nullptr;     // _wcmdln

struct MainArgs {
    std::vector<std::string> narrow;
    std::vector<std::u16string> wide;
    std::vector<char*> argv, envp;
    std::vector<char16_t*> wargv, wenvp;
    std::vector<std::u16string> wenvStore;
    std::string cmdline;
    std::u16string wcmdline;
    int argc = 0;
};

MainArgs& Args() {
    static MainArgs a;
    static bool made = false;
    if (made) return a;
    made = true;
    const auto& given = ProgramArguments();
    for (size_t i = 0; i < given.size(); ++i) {
        std::string s = given[i];
        if (i == 0) {  // the program's full Windows path, as Windows (and Wine) give argv[0]
            char* full = realpath(s.c_str(), nullptr);
            if (full) { s = Utf16ToUtf8(WidePathFromLinux(full).c_str()); std::free(full); }
        }
        a.narrow.push_back(s);
    }
    if (a.narrow.empty()) a.narrow.push_back("program.exe");
    for (const std::string& s : a.narrow) a.wide.push_back(Utf8ToUtf16(s));
    for (std::string& s : a.narrow) a.argv.push_back(&s[0]);
    for (std::u16string& s : a.wide) a.wargv.push_back(&s[0]);
    a.argv.push_back(nullptr);
    a.wargv.push_back(nullptr);
    a.argc = static_cast<int>(a.narrow.size());
    for (char** e = environ; e && *e; ++e) a.envp.push_back(*e);
    a.envp.push_back(nullptr);
    for (char** e = environ; e && *e; ++e) a.wenvStore.push_back(Utf8ToUtf16(*e));
    for (std::u16string& s : a.wenvStore) a.wenvp.push_back(&s[0]);
    a.wenvp.push_back(nullptr);
    // The command line: each argument written so that the rules of Microsoft's page "Parsing C command-line arguments"
    // give it back. One with a space, a tab or a double quote, or an empty one, is quoted; inside it a double quote is
    // written as \" and the backslashes just before a double quote (or before the closing quote) are doubled. argv[0]
    // is only quoted (its rule has no escapes). Round 44 of okay-ms: before, only spaces were quoted, so a program that
    // splits GetCommandLineA itself (okay-ms's runtime) got other arguments than __getmainargs gives.
    for (size_t i = 0; i < a.narrow.size(); ++i) {
        if (i) a.cmdline += ' ';
        const std::string& arg = a.narrow[i];
        const bool quote = arg.find_first_of(" \t\"") != std::string::npos || arg.empty();
        if (i == 0 || !quote) {
            a.cmdline += quote ? "\"" + arg + "\"" : arg;
            continue;
        }
        a.cmdline += '"';
        size_t slashes = 0;
        for (char c : arg) {
            if (c == '\\') {
                ++slashes;
                continue;
            }
            if (c == '"') slashes = slashes * 2 + 1;
            a.cmdline.append(slashes, '\\');
            slashes = 0;
            a.cmdline += c;
        }
        a.cmdline.append(slashes * 2, '\\');
        a.cmdline += '"';
    }
    a.wcmdline = Utf8ToUtf16(a.cmdline);
    gAcmdln = &a.cmdline[0];
    gWcmdln = &a.wcmdline[0];
    gInitEnv = a.envp.data();
    gWInitEnv = a.wenvp.data();
    return a;
}

void MSABI SetAppType(int type) { gAppType = type; }

int MSABI GetMainArgs(int* argc, char*** argv, char*** envp, int /*wildcard*/, void* /*startinfo*/) {
    MainArgs& a = Args();
    if (argc) *argc = a.argc;
    if (argv) *argv = a.argv.data();
    if (envp) *envp = a.envp.data();
    return 0;
}

int MSABI WGetMainArgs(int* argc, char16_t*** argv, char16_t*** envp, int /*wildcard*/, void* /*startinfo*/) {
    MainArgs& a = Args();
    if (argc) *argc = a.argc;
    if (argv) *argv = a.wargv.data();
    if (envp) *envp = a.wenvp.data();
    return 0;
}

int* MSABI PArgc() { return &Args().argc; }
char*** MSABI PArgv() {
    static char** p = Args().argv.data();
    return &p;
}
char16_t*** MSABI PWargv() {
    static char16_t** p = Args().wargv.data();
    return &p;
}
// _environ (the data) and __p__environ: Linux's own `environ`, which has the same layout (a null-ended array of
// "NAME=value" strings) and which _putenv's setenv keeps current, as Microsoft documents _environ to be.
char*** MSABI PEnviron() { return &environ; }
char16_t*** MSABI PWenviron() {
    static char16_t** p = Args().wenvp.data();
    return &p;
}
int* MSABI PFmode() { return &gFmode; }
int* MSABI PCommode() { return &gCommode; }
char** MSABI PAcmdln() { Args(); return &gAcmdln; }
char16_t** MSABI PWcmdln() { Args(); return &gWcmdln; }

void MSABI InitTerm(VoidFn* begin, VoidFn* end) {
    for (VoidFn* p = begin; p && p < end; ++p)
        if (*p) (*p)();
}

int MSABI InitTermE(IntFn* begin, IntFn* end) {
    for (IntFn* p = begin; p && p < end; ++p)
        if (*p) {
            const int r = (*p)();
            if (r) return r;
        }
    return 0;
}

void MSABI SetUserMathErr(void* /*handler*/) {}  // math errors are reported through errno only

// ---- exit ----

std::recursive_mutex& ExitLock() {
    static std::recursive_mutex m;
    return m;
}
std::vector<VoidFn>& OnExitList() {
    static std::vector<VoidFn> list;
    return list;
}

void RunOnExit() {
    std::lock_guard<std::recursive_mutex> lock(ExitLock());
    auto& list = OnExitList();
    while (!list.empty()) {
        VoidFn fn = list.back();
        list.pop_back();
        if (fn) fn();
    }
}

void* MSABI OnExit(void* fn) {
    if (!fn) return nullptr;
    std::lock_guard<std::recursive_mutex> lock(ExitLock());
    OnExitList().push_back(reinterpret_cast<VoidFn>(fn));
    return fn;
}

int MSABI AtExit(void* fn) { return OnExit(fn) ? 0 : -1; }

// __dllonexit: a DLL's own table (begin, end) in MinGW's older DLL start-up; the function joins the process's list,
// which runs at exit (our DLLs are never unloaded before that).
void* MSABI DllOnExit(void* fn, void*** /*begin*/, void*** /*end*/) { return OnExit(fn); }

void FlushOnProcessExit() { FlushAllStreams(); }

struct ExitHookRegistration {
    ExitHookRegistration() { AddProcessExitHook(&FlushOnProcessExit); }
} gExitHook;

[[noreturn]] void MSABI Exit(int code) { ExitProcessWith(code); }

[[noreturn]] void MSABI QuickExit(int code) {
    RunProcessExitHooks();
    _exit(code);
}

void MSABI CExit() {
    RunOnExit();
    FlushAllStreams();
}

void MSABI CQuickExit() { FlushAllStreams(); }

// ---- signals ----

constexpr int kSigInt = 2, kSigIll = 4, kSigAbortCompat = 6, kSigFpe = 8, kSigSegv = 11, kSigTerm = 15, kSigBreak = 21,
              kSigAbort = 22;
constexpr uintptr_t kSigDfl = 0, kSigIgn = 1, kSigErr = static_cast<uintptr_t>(-1);
uintptr_t gHandlers[23] = {};

bool ValidSignal(int sig) {
    return sig == kSigInt || sig == kSigIll || sig == kSigAbortCompat || sig == kSigFpe || sig == kSigSegv ||
           sig == kSigTerm || sig == kSigBreak || sig == kSigAbort;
}

uintptr_t MSABI Signal(int sig, uintptr_t handler) {
    if (!ValidSignal(sig)) { Errno() = kEINVAL; return kSigErr; }
    if (sig == kSigAbortCompat) sig = kSigAbort;
    const uintptr_t old = gHandlers[sig];
    gHandlers[sig] = handler;
    return old;
}

int MSABI Raise(int sig) {
    if (!ValidSignal(sig)) { Errno() = kEINVAL; return -1; }
    if (sig == kSigAbortCompat) sig = kSigAbort;
    const uintptr_t h = gHandlers[sig];
    if (h == kSigIgn) return 0;
    if (h == kSigDfl) QuickExit(3);  // the streams are still written out, as Wine shows
    gHandlers[sig] = kSigDfl;  // reset before the handler runs, as documented
    reinterpret_cast<void(MSABI*)(int)>(h)(sig);
    return 0;
}

[[noreturn]] void MSABI Abort() {
    if (gHandlers[kSigAbort] > kSigIgn) Raise(kSigAbort);
    QuickExit(3);
}

[[noreturn]] void MSABI AmsgExit(int code) {
    char line[64];
    const int n = std::snprintf(line, sizeof line, "\r\nruntime error R60%02d\r\n", code);
    if (n > 0) WriteAll(2, line, static_cast<size_t>(n));
    _exit(255);
}

// _assert(message, file, line): the message on stderr (through the text-mode descriptor), then abort.
[[noreturn]] void MSABI Assert(const char* message, const char* file, unsigned line) {
    FlushAllStreams();
    const std::string text = "Assertion failed: " + std::string(message ? message : "") + ", file " +
                             std::string(file ? file : "") + ", line " + std::to_string(line) + "\n\n";
    WriteFd(2, text.data(), static_cast<unsigned>(text.size()));
    Abort();
}

[[noreturn]] void MSABI WAssert(const char16_t* message, const char16_t* file, unsigned line) {
    const std::string m = Utf16ToUtf8(message), f = Utf16ToUtf8(file);
    Assert(m.c_str(), f.c_str(), line);
}

// ---- memory ----

void* MSABI Malloc(size_t n) {
    void* p = std::malloc(n ? n : 1);
    if (!p) Errno() = kENOMEM;
    return p;
}
void* MSABI Calloc(size_t count, size_t size) {
    if (size && count > SIZE_MAX / size) { Errno() = kENOMEM; return nullptr; }
    void* p = std::calloc(count ? count : 1, size ? size : 1);
    if (!p) Errno() = kENOMEM;
    return p;
}
void* MSABI Realloc(void* p, size_t n) {
    if (p && n == 0) { std::free(p); return nullptr; }  // documented: realloc(p, 0) frees p and returns NULL
    void* q = std::realloc(p, n);
    if (!q) Errno() = kENOMEM;
    return q;
}
void MSABI Free(void* p) { std::free(p); }

// _aligned_malloc: alignment must be a power of two; _aligned_free releases it.
void* MSABI AlignedMalloc(size_t n, size_t alignment) {
    if (alignment == 0 || (alignment & (alignment - 1))) { Errno() = kEINVAL; return nullptr; }
    if (alignment < sizeof(void*)) alignment = sizeof(void*);
    void* p = nullptr;
    if (posix_memalign(&p, alignment, n ? n : 1) != 0) { Errno() = kENOMEM; return nullptr; }
    return p;
}

// ---- environment ----

// Windows environment names are not case-sensitive: an exact match first, then any case.
char* FindEnv(const char* name) {
    if (!name) return nullptr;
    if (char* v = std::getenv(name)) return v;
    const size_t len = std::strlen(name);
    for (char** e = environ; e && *e; ++e)
        if (strncasecmp(*e, name, len) == 0 && (*e)[len] == '=') return *e + len + 1;
    return nullptr;
}

char* MSABI GetEnv(const char* name) { return FindEnv(name); }

char16_t* MSABI WGetEnv(const char16_t* name) {
    static thread_local std::vector<std::u16string> kept;  // the pointer stays valid, as msvcrt's own copy does
    const char* v = FindEnv(Utf16ToUtf8(name).c_str());
    if (!v) return nullptr;
    kept.push_back(Utf8ToUtf16(v));
    if (kept.size() > 64) kept.erase(kept.begin());
    return &kept.back()[0];
}

// _putenv("NAME=value"); "NAME=" removes the variable.
int PutEnvUtf8(const std::string& entry) {
    const size_t eq = entry.find('=');
    if (eq == std::string::npos || eq == 0) { Errno() = kEINVAL; return -1; }
    const std::string name = entry.substr(0, eq), value = entry.substr(eq + 1);
    const int rc = value.empty() ? unsetenv(name.c_str()) : setenv(name.c_str(), value.c_str(), 1);
    return rc == 0 ? 0 : FailFromLinux();
}
int MSABI PutEnv(const char* entry) { return entry ? PutEnvUtf8(entry) : (Errno() = kEINVAL, -1); }
// _putenv_s(name, value): returns an errno value (0 on success); an empty value removes the variable.
int MSABI PutEnvS(const char* name, const char* value) {
    if (!name || !value || !*name || std::strchr(name, '=')) { Errno() = kEINVAL; return kEINVAL; }
    return PutEnvUtf8(std::string(name) + "=" + value) == 0 ? 0 : Errno();
}
int MSABI WPutEnv(const char16_t* entry) { return entry ? PutEnvUtf8(Utf16ToUtf8(entry)) : (Errno() = kEINVAL, -1); }

// ---- locale: only the "C" locale exists ----

// struct lconv in Microsoft's layout: ten char pointers, eight chars, then the wide copies of the first group.
struct MsLconv {
    const char *decimal_point, *thousands_sep, *grouping, *int_curr_symbol, *currency_symbol, *mon_decimal_point,
        *mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
    char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space, n_cs_precedes, n_sep_by_space, p_sign_posn,
        n_sign_posn;
    const char16_t *w_decimal_point, *w_thousands_sep, *w_int_curr_symbol, *w_currency_symbol, *w_mon_decimal_point,
        *w_mon_thousands_sep, *w_positive_sign, *w_negative_sign;
};

MsLconv* MSABI LocaleConv() {
    static MsLconv l = {".", "", "", "", "", "", "", "", "", "",
                        CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
                        u".", u"", u"", u"", u"", u"", u"", u""};
    return &l;
}

// setlocale: categories LC_ALL (0) .. LC_TIME (5). "C", "POSIX" and "" (the user's locale, which is "C" here) work;
// a query (null) answers "C"; any other name fails with null.
const char* SetLocaleName(int category, const std::string* name) {
    if (category < 0 || category > 5) return nullptr;
    if (!name || name->empty() || *name == "C" || *name == "POSIX") return "C";
    return nullptr;
}
char* MSABI SetLocale(int category, const char* name) {
    std::string n = name ? name : "";
    return const_cast<char*>(SetLocaleName(category, name ? &n : nullptr));
}
char16_t* MSABI WSetLocale(int category, const char16_t* name) {
    std::string n = name ? Utf16ToUtf8(name) : "";
    return SetLocaleName(category, name ? &n : nullptr) ? const_cast<char16_t*>(u"C") : nullptr;
}

// The "C" locale's code page is 0 (as msvcrt reports it) and its characters are one byte.
unsigned MSABI LcCodepage() { return 0; }
int gMbCurMax = 1;
int MSABI MbCurMax() { return gMbCurMax; }

// _lock / _unlock: msvcrt's numbered internal locks, which MinGW's start-up code also takes.
std::recursive_mutex& NumberedLock(int n) {
    static std::recursive_mutex locks[64];
    return locks[static_cast<unsigned>(n) % 64];
}
void MSABI Lock(int n) { NumberedLock(n).lock(); }
void MSABI Unlock(int n) { NumberedLock(n).unlock(); }

// ---- threads: through our own kernel32 (kernel32_threads.cpp) ----

using CreateThreadFn = void*(MSABI*)(void*, uint64_t, void*, void*, uint32_t, uint32_t*);

uintptr_t MSABI BeginThreadEx(void* security, unsigned stack, void* start, void* arg, unsigned flags, unsigned* id) {
    auto create = reinterpret_cast<CreateThreadFn>(FindExport("kernel32.dll", "CreateThread"));
    if (!create || !start) { Errno() = kEINVAL; return 0; }
    return reinterpret_cast<uintptr_t>(create(security, stack, start, arg, flags, id));
}

[[noreturn]] void MSABI EndThreadEx(unsigned code) {
    auto exitThread = reinterpret_cast<void(MSABI*)(uint32_t)>(FindExport("kernel32.dll", "ExitThread"));
    if (exitThread) exitThread(code);
    pthread_exit(nullptr);
}

// _beginthread's routine returns nothing; a small start routine of ours calls it and returns 0.
struct PlainStart {
    void(MSABI* fn)(void*);
    void* arg;
};
uint32_t MSABI PlainThreadMain(void* p) {
    PlainStart s = *static_cast<PlainStart*>(p);
    delete static_cast<PlainStart*>(p);
    s.fn(s.arg);
    return 0;
}
uintptr_t MSABI BeginThread(void* start, unsigned stack, void* arg) {
    auto* s = new PlainStart{reinterpret_cast<void(MSABI*)(void*)>(start), arg};
    const uintptr_t h = BeginThreadEx(nullptr, stack, reinterpret_cast<void*>(&PlainThreadMain), s, 0, nullptr);
    if (!h) { delete s; return static_cast<uintptr_t>(-1); }
    return h;
}

int MSABI GetPid() { return static_cast<int>(getpid()); }

// ---- rand: a per-thread linear congruential generator (state * 214013 + 2531011, 15 bits out), seed 1 ----

uint32_t& RandState() {
    static thread_local uint32_t state = 1;
    return state;
}
void MSABI Srand(unsigned seed) { RandState() = seed; }
int MSABI Rand() {
    RandState() = RandState() * 214013u + 2531011u;
    return static_cast<int>((RandState() >> 16) & 0x7FFF);
}

// ---- qsort / bsearch: the comparator is the program's (Microsoft x64 convention) ----

using Compare = int(MSABI*)(const void*, const void*);

void SwapBytes(char* a, char* b, size_t n) {
    for (size_t i = 0; i < n; ++i) { const char t = a[i]; a[i] = b[i]; b[i] = t; }
}

// Quicksort with a middle pivot, insertion sort for short runs, and recursion on the smaller side only.
void Sort(char* base, size_t count, size_t size, Compare cmp) {
    while (count > 8) {
        char* pivot = base + (count / 2) * size;
        SwapBytes(pivot, base, size);  // pivot now at base
        size_t lo = 1, hi = count - 1;
        for (;;) {
            while (lo <= hi && cmp(base + lo * size, base) < 0) ++lo;
            while (hi >= lo && cmp(base + hi * size, base) > 0) --hi;
            if (lo >= hi) break;
            SwapBytes(base + lo * size, base + hi * size, size);
            ++lo;
            --hi;
        }
        SwapBytes(base, base + hi * size, size);
        const size_t left = hi, right = count - hi - 1;
        if (left < right) {
            Sort(base, left, size, cmp);
            base += (hi + 1) * size;
            count = right;
        } else {
            Sort(base + (hi + 1) * size, right, size, cmp);
            count = left;
        }
    }
    for (size_t i = 1; i < count; ++i)
        for (size_t j = i; j > 0 && cmp(base + (j - 1) * size, base + j * size) > 0; --j)
            SwapBytes(base + (j - 1) * size, base + j * size, size);
}

void MSABI Qsort(void* base, size_t count, size_t size, Compare cmp) {
    if (base && size && cmp) Sort(static_cast<char*>(base), count, size, cmp);
}

void* MSABI Bsearch(const void* key, const void* base, size_t count, size_t size, Compare cmp) {
    size_t lo = 0, hi = count;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const char* at = static_cast<const char*>(base) + mid * size;
        const int c = cmp(key, at);
        if (c == 0) return const_cast<char*>(at);
        if (c < 0) hi = mid;
        else lo = mid + 1;
    }
    return nullptr;
}

// ---- small integer helpers ----

int MSABI Abs(int v) { return v < 0 ? -v : v; }
int64_t MSABI Abs64(int64_t v) { return v < 0 ? -v : v; }
// div / ldiv return a two-int struct (8 bytes), which the x64 convention returns in RAX.
uint64_t MSABI Div(int num, int den) {
    const int q = num / den, r = num % den;
    return static_cast<uint32_t>(q) | (static_cast<uint64_t>(static_cast<uint32_t>(r)) << 32);
}

// kernel32's GetCommandLineA and GetCommandLineW (Microsoft's documentation: the command line of the process, kept by
// the system for its whole life): the same text as _acmdln and _wcmdln. Round 44 of okay-ms: its own runtime splits this
// line into argc and argv (tools/okayms/runtime/startup.c).
char* MSABI GetCommandLineAImpl() { return &Args().cmdline[0]; }
char16_t* MSABI GetCommandLineWImpl() { return &Args().wcmdline[0]; }

int* MSABI ErrnoPtr() { return &Errno(); }
unsigned long gDosErrno = 0;
unsigned long* MSABI DosErrnoPtr() { return &gDosErrno; }

#define X(name, fn) {"msvcrt.dll", name, reinterpret_cast<void*>(fn)}
const Export kStart[] = {
    X("__set_app_type", &SetAppType), X("__getmainargs", &GetMainArgs), X("__wgetmainargs", &WGetMainArgs),
    X("__initenv", &gInitEnv), X("__winitenv", &gWInitEnv), X("_acmdln", &gAcmdln), X("_wcmdln", &gWcmdln),
    X("_fmode", &gFmode), X("_commode", &gCommode), X("__p__fmode", &PFmode), X("__p__commode", &PCommode),
    X("__p___argc", &PArgc), X("__p___argv", &PArgv), X("__p___wargv", &PWargv), X("__p__environ", &PEnviron), X("_environ", &environ),
    X("__p__wenviron", &PWenviron), X("__p__acmdln", &PAcmdln), X("__p__wcmdln", &PWcmdln),
    X("_initterm", &InitTerm), X("_initterm_e", &InitTermE), X("__setusermatherr", &SetUserMathErr),
    X("_onexit", &OnExit), X("atexit", &AtExit), X("__dllonexit", &DllOnExit), X("exit", &Exit), X("_exit", &QuickExit),
    X("_cexit", &CExit), X("_c_exit", &CQuickExit), X("abort", &Abort), X("_amsg_exit", &AmsgExit),
    X("_assert", &Assert), X("_wassert", &WAssert), X("signal", &Signal), X("raise", &Raise),
    X("malloc", &Malloc), X("calloc", &Calloc), X("realloc", &Realloc), X("free", &Free),
    X("_aligned_malloc", &AlignedMalloc), X("_aligned_free", &Free),
    X("getenv", &GetEnv), X("_wgetenv", &WGetEnv), X("_putenv", &PutEnv), X("_putenv_s", &PutEnvS), X("_wputenv", &WPutEnv),
    X("localeconv", &LocaleConv), X("setlocale", &SetLocale), X("_wsetlocale", &WSetLocale),
    X("___lc_codepage_func", &LcCodepage), X("___mb_cur_max_func", &MbCurMax), X("__mb_cur_max", &gMbCurMax),
    X("_lock", &Lock), X("_unlock", &Unlock),
    X("_beginthreadex", &BeginThreadEx), X("_endthreadex", &EndThreadEx), X("_beginthread", &BeginThread),
    X("_getpid", &GetPid), X("rand", &Rand), X("srand", &Srand), X("qsort", &Qsort), X("bsearch", &Bsearch),
    X("abs", &Abs), X("labs", &Abs), X("llabs", &Abs64), X("_abs64", &Abs64), X("div", &Div), X("ldiv", &Div),
    X("_errno", &ErrnoPtr), X("__doserrno", &DosErrnoPtr),
    {"kernel32.dll", "GetCommandLineA", reinterpret_cast<void*>(&GetCommandLineAImpl)},
    {"kernel32.dll", "GetCommandLineW", reinterpret_cast<void*>(&GetCommandLineWImpl)},
};
#undef X
const RegisterExports<sizeof(kStart) / sizeof(kStart[0])> gStart(kStart);

}  // namespace

int& FmodeValue() { return gFmode; }

[[noreturn]] void ExitProcessWith(int code) {
    RunOnExit();
    RunProcessExitHooks();  // writes out the streams (FlushOnProcessExit), and any other exit work
    _exit(code);
}

}  // namespace crt
}  // namespace okaywinrun
