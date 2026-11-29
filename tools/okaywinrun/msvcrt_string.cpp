// okay-winrun's msvcrt: strings, memory, character classes, wide characters and number parsing (msvcrt.hpp says how
// the C runtime files were written).
//
// Written from Microsoft's documentation of each function and from the C standard: the str* / mem* / wcs* families
// (wchar_t is 16 bits on Windows, so the wide functions work on 16-bit units), the is* / isw* classification functions
// and the bits they return (_UPPER 0x1, _LOWER 0x2, _DIGIT 0x4, _SPACE 0x8, _PUNCT 0x10, _CONTROL 0x20, _BLANK 0x40,
// _HEX 0x80, and 0x100 for an alphabetic wide character), strtol / strtoul (long is 32 bits on Windows; a value out of
// range gives LONG_MAX, LONG_MIN or ULONG_MAX and ERANGE), _strtoi64 / _strtoui64, the _itoa family, strerror and
// mbstowcs / wcstombs in the "C" locale (a byte is the wide character of the same number; a wide character above 255
// has no byte). Black-box comparison with Wine settled the rest: in the "C" locale only ASCII letters have a case;
// strcmp and memcmp answer -1, 0 or 1 while strncmp answers the difference of the first differing bytes; strerror's
// texts. Characters above U+00FF are classified with the host's Unicode tables (the C.UTF-8 locale), plus Unicode's
// decimal digit blocks (category Nd).
#include "msvcrt.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <locale.h>
#include <string>

namespace okaywinrun {
namespace crt {

const char* ErrorText(int e) {
    static const char* const kTexts[] = {
        "Success", "Operation not permitted", "No such file or directory", "No such process",
        "Interrupted system call", "Input/output error", "No such device or address", "Argument list too long",
        "Exec format error", "Bad file descriptor", "No child processes", "Resource temporarily unavailable",
        "Cannot allocate memory", "Permission denied", "Bad address", "Unknown error", "Device or resource busy",
        "File exists", "Invalid cross-device link", "No such device", "Not a directory", "Is a directory",
        "Invalid argument", "Too many open files in system", "Too many open files", "Inappropriate ioctl for device",
        "Unknown error", "File too large", "No space left on device", "Illegal seek", "Read-only file system",
        "Too many links", "Broken pipe", "Numerical argument out of domain", "Numerical result out of range",
        "Unknown error", "Resource deadlock avoided", "Unknown error", "File name too long", "No locks available",
        "Function not implemented", "Directory not empty", "Invalid or incomplete multibyte or wide character",
    };
    if (e < 0 || e >= static_cast<int>(sizeof(kTexts) / sizeof(kTexts[0]))) return "Unknown error";
    return kTexts[e];
}

namespace {

using wchar = char16_t;

// ---- character classes ----

constexpr unsigned short kUpper = 0x1, kLower = 0x2, kDigit = 0x4, kSpace = 0x8, kPunct = 0x10, kControl = 0x20,
                         kBlank = 0x40, kHex = 0x80, kAlphaBit = 0x100;
constexpr unsigned short kAlpha = kAlphaBit | kUpper | kLower;

// The "C" locale's class of a byte (ASCII only; 128..255 have no class).
unsigned short ByteClass(int c) {
    if (c < 0 || c > 127) return 0;
    if (c < 32 || c == 127) return static_cast<unsigned short>(kControl | ((c >= 9 && c <= 13) ? kSpace : 0));
    if (c == ' ') return kSpace | kBlank;
    if (c >= '0' && c <= '9') return kDigit | kHex;
    if (c >= 'A' && c <= 'Z') return static_cast<unsigned short>(kUpper | (c <= 'F' ? kHex : 0));
    if (c >= 'a' && c <= 'z') return static_cast<unsigned short>(kLower | (c <= 'f' ? kHex : 0));
    return kPunct;
}

// _pctype: the table for EOF (-1) and 0..255; programs index it from its second entry.
struct ClassTables {
    unsigned short narrow[257];
    unsigned short wide[256];
    ClassTables();
};

// Unicode decimal digit blocks (each holds ten digits); from the Unicode Character Database, category Nd.
const char16_t kDigitBlocks[] = {0x0660, 0x06F0, 0x07C0, 0x0966, 0x09E6, 0x0A66, 0x0AE6, 0x0B66, 0x0BE6, 0x0C66,
                                 0x0CE6, 0x0D66, 0x0DE6, 0x0E50, 0x0ED0, 0x0F20, 0x1040, 0x1090, 0x17E0, 0x1810,
                                 0x1946, 0x19D0, 0x1A80, 0x1A90, 0x1B50, 0x1BB0, 0x1C40, 0x1C50, 0xA620, 0xA8D0,
                                 0xA900, 0xA9D0, 0xA9F0, 0xAA50, 0xABF0, 0xFF10};

locale_t UnicodeLocale() {
    static locale_t loc = newlocale(LC_ALL_MASK, "C.UTF-8", static_cast<locale_t>(nullptr));
    return loc;
}

unsigned short WideClass(unsigned c) {
    if (c < 128) {
        unsigned short k = ByteClass(static_cast<int>(c));
        if (k & (kUpper | kLower)) k |= kAlphaBit;
        if (c == '\t') k |= kBlank;  // the wide table counts a tab as blank; the byte table does not
        return k;
    }
    for (char16_t start : kDigitBlocks)
        if (c >= start && c < start + 10u) return static_cast<unsigned short>(kDigit | (start == 0xFF10 ? kHex : 0));
    if ((c >= 0xFF21 && c <= 0xFF26) || (c >= 0xFF41 && c <= 0xFF46)) {
        return static_cast<unsigned short>(kAlphaBit | kHex | (c < 0xFF41 ? kUpper : kLower));
    }
    if (c >= 0xD800 && c < 0xE000) return 0;
    locale_t loc = UnicodeLocale();
    if (!loc) return 0;
    const wint_t w = static_cast<wint_t>(c);
    unsigned short k = 0;
    if (iswupper_l(w, loc)) k |= kUpper;
    if (iswlower_l(w, loc)) k |= kLower;
    if (iswalpha_l(w, loc)) k |= kAlphaBit;
    if (iswspace_l(w, loc)) k |= kSpace;
    if (iswcntrl_l(w, loc)) k |= kControl;
    if (iswpunct_l(w, loc) && !(k & kAlphaBit)) k |= kPunct;
    if (c == 0x3000 || c == 0xA0) k |= kBlank;
    return k;
}

ClassTables::ClassTables() {
    narrow[0] = 0;
    for (int c = 0; c < 256; ++c) {
        narrow[c + 1] = ByteClass(c);
        wide[c] = WideClass(static_cast<unsigned>(c));
    }
}

const ClassTables& Tables() {
    static ClassTables t;
    return t;
}

int Class(int c, unsigned short mask) {
    if (c < -1 || c > 255) return 0;
    return Tables().narrow[c + 1] & mask;
}

int MSABI IsAlpha(int c) { return Class(c, kAlpha); }
int MSABI IsUpper(int c) { return Class(c, kUpper); }
int MSABI IsLower(int c) { return Class(c, kLower); }
int MSABI IsDigit(int c) { return Class(c, kDigit); }
int MSABI IsXDigit(int c) { return Class(c, kHex); }
int MSABI IsSpace(int c) { return Class(c, kSpace); }
int MSABI IsPunct(int c) { return Class(c, kPunct); }
int MSABI IsAlnum(int c) { return Class(c, kAlpha | kDigit); }
int MSABI IsPrint(int c) { return Class(c, kBlank | kPunct | kAlpha | kDigit); }
int MSABI IsGraph(int c) { return Class(c, kPunct | kAlpha | kDigit); }
int MSABI IsCntrl(int c) { return Class(c, kControl); }
int MSABI IsCType(int c, int mask) { return Class(c, static_cast<unsigned short>(mask)); }
int MSABI IsAscii(int c) { return static_cast<unsigned>(c) < 0x80; }
int MSABI ToUpper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
int MSABI ToLower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
const unsigned short* gPctype = Tables().narrow + 1;  // _pctype
const unsigned short* gPwctype = Tables().wide;      // _pwctype
const unsigned short* MSABI PctypeFunc() { return Tables().narrow + 1; }
const unsigned short* MSABI PwctypeFunc() { return Tables().wide; }

int WClass(unsigned c, unsigned short mask) { return c > 0xFFFF ? 0 : (WideClass(c) & mask); }
int MSABI IswCtype(unsigned short c, unsigned short mask) { return WClass(c, mask); }
int MSABI IswAlpha(unsigned short c) { return WClass(c, kAlpha); }
int MSABI IswUpper(unsigned short c) { return WClass(c, kUpper); }
int MSABI IswLower(unsigned short c) { return WClass(c, kLower); }
int MSABI IswDigit(unsigned short c) { return WClass(c, kDigit); }
int MSABI IswXDigit(unsigned short c) { return WClass(c, kHex); }
int MSABI IswSpace(unsigned short c) { return WClass(c, kSpace); }
int MSABI IswPunct(unsigned short c) { return WClass(c, kPunct); }
int MSABI IswAlnum(unsigned short c) { return WClass(c, kAlpha | kDigit); }
int MSABI IswPrint(unsigned short c) { return WClass(c, kBlank | kPunct | kAlpha | kDigit); }
int MSABI IswGraph(unsigned short c) { return WClass(c, kPunct | kAlpha | kDigit); }
int MSABI IswCntrl(unsigned short c) { return WClass(c, kControl); }
unsigned short MSABI TowUpper(unsigned short c) { return (c >= 'a' && c <= 'z') ? static_cast<unsigned short>(c - 32) : c; }
unsigned short MSABI TowLower(unsigned short c) { return (c >= 'A' && c <= 'Z') ? static_cast<unsigned short>(c + 32) : c; }

// ---- strings, for both widths ----

template <typename C>
size_t Len(const C* s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}
template <typename C>
C Fold(C c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<C>(c + 32) : c;
}
template <typename C>
int Unit(C c) {
    return static_cast<int>(static_cast<typename std::make_unsigned<C>::type>(c));
}
int Sign(int v) { return v < 0 ? -1 : v > 0 ? 1 : 0; }

template <typename C>
int Cmp(const C* a, const C* b, size_t n, bool fold) {
    for (size_t i = 0; i < n; ++i) {
        const int x = Unit(fold ? Fold(a[i]) : a[i]), y = Unit(fold ? Fold(b[i]) : b[i]);
        if (x != y) return x - y;
        if (!x) return 0;
    }
    return 0;
}
template <typename C>
C* Chr(const C* s, int c) {
    const C want = static_cast<C>(c);
    for (;; ++s) {
        if (*s == want) return const_cast<C*>(s);
        if (!*s) return nullptr;
    }
}
template <typename C>
C* RChr(const C* s, int c) {
    const C want = static_cast<C>(c);
    const C* found = nullptr;
    for (;; ++s) {
        if (*s == want) found = s;
        if (!*s) return const_cast<C*>(found);
    }
}
template <typename C>
C* Str(const C* hay, const C* needle) {
    const size_t n = Len(needle);
    if (!n) return const_cast<C*>(hay);
    for (; *hay; ++hay)
        if (Cmp(hay, needle, n, false) == 0) return const_cast<C*>(hay);
    return nullptr;
}
template <typename C>
size_t Span(const C* s, const C* set, bool in) {
    size_t n = 0;
    for (; s[n]; ++n) {
        bool hit = false;
        for (const C* p = set; *p; ++p) if (*p == s[n]) { hit = true; break; }
        if (hit != in) break;
    }
    return n;
}
template <typename C>
C* Copy(C* d, const C* s) {
    size_t i = 0;
    do d[i] = s[i]; while (s[i++]);
    return d;
}
template <typename C>
C* NCopy(C* d, const C* s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; ++i) d[i] = s[i];
    for (; i < n; ++i) d[i] = 0;
    return d;
}
template <typename C>
C* Cat(C* d, const C* s) {
    Copy(d + Len(d), s);
    return d;
}
template <typename C>
C* NCat(C* d, const C* s, size_t n) {
    C* end = d + Len(d);
    size_t i = 0;
    for (; i < n && s[i]; ++i) end[i] = s[i];
    end[i] = 0;
    return d;
}
template <typename C>
C* Dup(const C* s) {
    if (!s) return nullptr;
    const size_t n = Len(s) + 1;
    C* d = static_cast<C*>(std::malloc(n * sizeof(C)));
    if (!d) { Errno() = kENOMEM; return nullptr; }
    std::memcpy(d, s, n * sizeof(C));
    return d;
}
template <typename C>
C* CaseAll(C* s, bool upper) {
    for (C* p = s; *p; ++p) {
        if (upper && *p >= 'a' && *p <= 'z') *p = static_cast<C>(*p - 32);
        if (!upper && *p >= 'A' && *p <= 'Z') *p = static_cast<C>(*p + 32);
    }
    return s;
}
// strtok: the position is kept per thread, as Microsoft's runtime does.
template <typename C>
C* Tok(C* s, const C* delim, C*& saved) {
    if (!s) s = saved;
    if (!s) return nullptr;
    s += Span(s, delim, true);
    if (!*s) { saved = nullptr; return nullptr; }
    C* end = s + Span(s, delim, false);
    if (*end) { *end = 0; saved = end + 1; }
    else saved = nullptr;
    return s;
}

void* MSABI Memcpy(void* d, const void* s, size_t n) { return std::memmove(d, s, n); }
void* MSABI Memmove(void* d, const void* s, size_t n) { return std::memmove(d, s, n); }
void* MSABI Memset(void* d, int c, size_t n) { return std::memset(d, c, n); }
int MSABI Memcmp(const void* a, const void* b, size_t n) { return Sign(std::memcmp(a, b, n)); }
void* MSABI Memchr(const void* s, int c, size_t n) { return const_cast<void*>(std::memchr(s, c, n)); }
int MSABI Memicmp(const void* a, const void* b, size_t n) {
    const auto* x = static_cast<const unsigned char*>(a);
    const auto* y = static_cast<const unsigned char*>(b);
    for (size_t i = 0; i < n; ++i) {
        const int d = Fold(static_cast<int>(x[i])) - Fold(static_cast<int>(y[i]));
        if (d) return Sign(d);
    }
    return 0;
}

size_t MSABI Strlen(const char* s) { return Len(s); }
size_t MSABI Strnlen(const char* s, size_t n) { size_t i = 0; while (i < n && s[i]) ++i; return i; }
char* MSABI Strcpy(char* d, const char* s) { return Copy(d, s); }
char* MSABI Strncpy(char* d, const char* s, size_t n) { return NCopy(d, s, n); }
char* MSABI Strcat(char* d, const char* s) { return Cat(d, s); }
char* MSABI Strncat(char* d, const char* s, size_t n) { return NCat(d, s, n); }
int MSABI Strcmp(const char* a, const char* b) { return Sign(Cmp(a, b, SIZE_MAX, false)); }
int MSABI Strncmp(const char* a, const char* b, size_t n) { return Cmp(a, b, n, false); }
int MSABI Stricmp(const char* a, const char* b) { return Cmp(a, b, SIZE_MAX, true); }
int MSABI Strnicmp(const char* a, const char* b, size_t n) { return Cmp(a, b, n, true); }
char* MSABI Strchr(const char* s, int c) { return Chr(s, c); }
char* MSABI Strrchr(const char* s, int c) { return RChr(s, c); }
char* MSABI Strstr(const char* h, const char* n) { return Str(h, n); }
size_t MSABI Strspn(const char* s, const char* set) { return Span(s, set, true); }
size_t MSABI Strcspn(const char* s, const char* set) { return Span(s, set, false); }
char* MSABI Strpbrk(const char* s, const char* set) { s += Span(s, set, false); return *s ? const_cast<char*>(s) : nullptr; }
char* MSABI Strtok(char* s, const char* d) { static thread_local char* saved = nullptr; return Tok(s, d, saved); }
char* MSABI Strdup(const char* s) { return Dup(s); }
char* MSABI Strlwr(char* s) { return CaseAll(s, false); }
char* MSABI Strupr(char* s) { return CaseAll(s, true); }
char* MSABI Strrev(char* s) {
    for (size_t i = 0, j = Len(s); j > i + 1; ++i, --j) std::swap(s[i], s[j - 1]);
    return s;
}
// The "C" locale's collation is the byte order; strxfrm copies (and returns the length it needs).
int MSABI Strcoll(const char* a, const char* b) { return Strcmp(a, b); }
size_t MSABI Strxfrm(char* d, const char* s, size_t n) {
    const size_t len = Len(s);
    if (d && len < n) Copy(d, s);
    return len;
}
// strerror: one buffer per thread, which the next call overwrites (as documented).
char* MSABI Strerror(int e) {
    static thread_local char buf[96];
    std::snprintf(buf, sizeof buf, "%s", ErrorText(e));
    return buf;
}

size_t MSABI Wcslen(const wchar* s) { return Len(s); }
size_t MSABI Wcsnlen(const wchar* s, size_t n) { size_t i = 0; while (i < n && s[i]) ++i; return i; }
wchar* MSABI Wcscpy(wchar* d, const wchar* s) { return Copy(d, s); }
wchar* MSABI Wcsncpy(wchar* d, const wchar* s, size_t n) { return NCopy(d, s, n); }
wchar* MSABI Wcscat(wchar* d, const wchar* s) { return Cat(d, s); }
wchar* MSABI Wcsncat(wchar* d, const wchar* s, size_t n) { return NCat(d, s, n); }
int MSABI Wcscmp(const wchar* a, const wchar* b) { return Sign(Cmp(a, b, SIZE_MAX, false)); }
int MSABI Wcsncmp(const wchar* a, const wchar* b, size_t n) { return Cmp(a, b, n, false); }
int MSABI Wcsicmp(const wchar* a, const wchar* b) { return Cmp(a, b, SIZE_MAX, true); }
int MSABI Wcsnicmp(const wchar* a, const wchar* b, size_t n) { return Cmp(a, b, n, true); }
wchar* MSABI Wcschr(const wchar* s, unsigned short c) { return Chr(s, c); }
wchar* MSABI Wcsrchr(const wchar* s, unsigned short c) { return RChr(s, c); }
wchar* MSABI Wcsstr(const wchar* h, const wchar* n) { return Str(h, n); }
size_t MSABI Wcsspn(const wchar* s, const wchar* set) { return Span(s, set, true); }
size_t MSABI Wcscspn(const wchar* s, const wchar* set) { return Span(s, set, false); }
wchar* MSABI Wcspbrk(const wchar* s, const wchar* set) { s += Span(s, set, false); return *s ? const_cast<wchar*>(s) : nullptr; }
wchar* MSABI Wcstok(wchar* s, const wchar* d) { static thread_local wchar* saved = nullptr; return Tok(s, d, saved); }
wchar* MSABI Wcsdup(const wchar* s) { return Dup(s); }
wchar* MSABI Wcslwr(wchar* s) { return CaseAll(s, false); }
wchar* MSABI Wcsupr(wchar* s) { return CaseAll(s, true); }
int MSABI Wcscoll(const wchar* a, const wchar* b) { return Wcscmp(a, b); }
size_t MSABI Wcsxfrm(wchar* d, const wchar* s, size_t n) {
    const size_t len = Len(s);
    if (d && len < n) Copy(d, s);
    return len;
}

// ---- "C" locale multibyte conversions: a byte is the wide character of the same number ----

size_t MSABI Mbstowcs(wchar* d, const char* s, size_t n) {
    const size_t len = Len(s);
    if (!d) return len;
    size_t i = 0;
    for (; i < n && i < len; ++i) d[i] = static_cast<unsigned char>(s[i]);
    if (i < n) d[i] = 0;
    return i;
}
size_t MSABI Wcstombs(char* d, const wchar* s, size_t n) {
    size_t i = 0;
    for (; s[i]; ++i) {
        if (s[i] > 0xFF) { Errno() = kEILSEQ; return static_cast<size_t>(-1); }
        if (d) {
            if (i >= n) return n;
            d[i] = static_cast<char>(s[i]);
        }
    }
    if (d && i < n) d[i] = 0;
    return i;
}
int MSABI Mbtowc(wchar* d, const char* s, size_t n) {
    if (!s) return 0;
    if (n == 0) return -1;
    if (d) *d = static_cast<unsigned char>(*s);
    return *s ? 1 : 0;
}
int MSABI Wctomb(char* d, wchar c) {
    if (!d) return 0;
    if (c > 0xFF) { Errno() = kEILSEQ; return -1; }
    *d = static_cast<char>(c);
    return 1;
}
int MSABI Mblen(const char* s, size_t n) {
    if (!s) return 0;
    if (n == 0) return -1;
    return *s ? 1 : 0;
}
unsigned short MSABI Btowc(int c) { return (c < 0 || c > 255) ? 0xFFFF : static_cast<unsigned short>(c); }

// ---- numbers ----

template <typename C>
bool IsSpaceUnit(C c) {
    return c == ' ' || (c >= 9 && c <= 13);
}
template <typename C>
int DigitValue(C c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

// strtol's work: the magnitude (saturated at UINT64_MAX), the sign, and where it stopped. `ok` is false when no digit
// was read (end is then the start of the string).
template <typename C>
uint64_t ParseMagnitude(const C* s, C** end, int base, bool& negative, bool& overflow) {
    const C* p = s;
    negative = overflow = false;
    if (end) *end = const_cast<C*>(s);
    if (base < 0 || base == 1 || base > 36) { Errno() = kEINVAL; return 0; }
    while (IsSpaceUnit(*p)) ++p;
    if (*p == '-' || *p == '+') negative = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && DigitValue(p[2]) < 16) {
        p += 2;
        base = 16;
    } else if (base == 0) {
        base = p[0] == '0' ? 8 : 10;
    }
    uint64_t v = 0;
    const C* first = p;
    for (; DigitValue(*p) < base; ++p) {
        const uint64_t d = static_cast<uint64_t>(DigitValue(*p));
        if (v > (UINT64_MAX - d) / static_cast<uint64_t>(base)) overflow = true;
        else v = v * static_cast<uint64_t>(base) + d;
    }
    if (p == first) return 0;
    if (end) *end = const_cast<C*>(p);
    return overflow ? UINT64_MAX : v;
}

template <typename C>
int64_t ParseSigned(const C* s, C** end, int base, int64_t lo, int64_t hi) {
    bool negative, overflow;
    const uint64_t m = ParseMagnitude(s, end, base, negative, overflow);
    if (!negative && (overflow || m > static_cast<uint64_t>(hi))) { Errno() = kERANGE; return hi; }
    if (negative && (overflow || m > static_cast<uint64_t>(hi) + 1)) { Errno() = kERANGE; return lo; }
    return negative ? static_cast<int64_t>(0 - m) : static_cast<int64_t>(m);
}

template <typename C>
uint64_t ParseUnsigned(const C* s, C** end, int base, uint64_t hi) {
    bool negative, overflow;
    const uint64_t m = ParseMagnitude(s, end, base, negative, overflow);
    if (overflow || m > hi) { Errno() = kERANGE; return hi; }
    return negative ? ((0 - m) & hi) : m;
}

int32_t MSABI Strtol(const char* s, char** e, int b) { return static_cast<int32_t>(ParseSigned(s, e, b, INT32_MIN, INT32_MAX)); }
uint32_t MSABI Strtoul(const char* s, char** e, int b) { return static_cast<uint32_t>(ParseUnsigned(s, e, b, UINT32_MAX)); }
int64_t MSABI Strtoi64(const char* s, char** e, int b) { return ParseSigned(s, e, b, INT64_MIN, INT64_MAX); }
uint64_t MSABI Strtoui64(const char* s, char** e, int b) { return ParseUnsigned(s, e, b, UINT64_MAX); }
int32_t MSABI Wcstol(const wchar* s, wchar** e, int b) { return static_cast<int32_t>(ParseSigned(s, e, b, INT32_MIN, INT32_MAX)); }
uint32_t MSABI Wcstoul(const wchar* s, wchar** e, int b) { return static_cast<uint32_t>(ParseUnsigned(s, e, b, UINT32_MAX)); }
int64_t MSABI Wcstoi64(const wchar* s, wchar** e, int b) { return ParseSigned(s, e, b, INT64_MIN, INT64_MAX); }
uint64_t MSABI Wcstoui64(const wchar* s, wchar** e, int b) { return ParseUnsigned(s, e, b, UINT64_MAX); }
// atoi and friends: like strtol in base 10 (errno is set on overflow as Microsoft documents).
int32_t MSABI Atoi(const char* s) { return Strtol(s, nullptr, 10); }
int64_t MSABI Atoi64(const char* s) { return Strtoi64(s, nullptr, 10); }
int32_t MSABI Wtoi(const wchar* s) { return Wcstol(s, nullptr, 10); }
int64_t MSABI Wtoi64(const wchar* s) { return Wcstoi64(s, nullptr, 10); }

// strtod: the host's correctly rounded conversion (decimal, hexadecimal, "inf", "nan", as Wine accepts them).
double MSABI Strtod(const char* s, char** end) {
    errno = 0;
    const double v = std::strtod(s, end);
    if (errno == ERANGE) Errno() = kERANGE;
    return v;
}
double MSABI Atof(const char* s) { return Strtod(s, nullptr); }
double MSABI Wcstod(const wchar* s, wchar** end) {
    std::string narrow;
    for (const wchar* p = s; *p && *p < 128; ++p) narrow += static_cast<char>(*p);
    char* stop = nullptr;
    const double v = Strtod(narrow.c_str(), &stop);
    if (end) *end = const_cast<wchar*>(s) + (stop - narrow.c_str());
    return v;
}
double MSABI Wtof(const wchar* s) { return Wcstod(s, nullptr); }

// _itoa family: digits in `radix` (2..36), lower case; a minus sign only for radix 10.
template <typename C>
C* ToText(uint64_t magnitude, bool negative, C* out, int radix) {
    if (!out || radix < 2 || radix > 36) { Errno() = kEINVAL; if (out) *out = 0; return out; }
    char tmp[72];
    int n = 0;
    do { tmp[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[magnitude % static_cast<unsigned>(radix)]; magnitude /= static_cast<unsigned>(radix); } while (magnitude);
    size_t i = 0;
    if (negative) out[i++] = '-';
    while (n) out[i++] = static_cast<C>(tmp[--n]);
    out[i] = 0;
    return out;
}
template <typename C>
C* SignedText(int64_t v, C* out, int radix, unsigned bits) {
    const bool negative = radix == 10 && v < 0;
    uint64_t m = negative ? 0 - static_cast<uint64_t>(v) : static_cast<uint64_t>(v);
    if (!negative && bits < 64) m &= (1ull << bits) - 1;
    return ToText(m, negative, out, radix);
}
char* MSABI Itoa(int v, char* out, int radix) { return SignedText<char>(v, out, radix, 32); }
char* MSABI I64toa(int64_t v, char* out, int radix) { return SignedText<char>(v, out, radix, 64); }
char* MSABI Ultoa(uint32_t v, char* out, int radix) { return ToText<char>(v, false, out, radix); }
char* MSABI Ui64toa(uint64_t v, char* out, int radix) { return ToText<char>(v, false, out, radix); }
wchar* MSABI Itow(int v, wchar* out, int radix) { return SignedText<wchar>(v, out, radix, 32); }
wchar* MSABI I64tow(int64_t v, wchar* out, int radix) { return SignedText<wchar>(v, out, radix, 64); }

#define X(name, fn) {"msvcrt.dll", name, reinterpret_cast<void*>(fn)}
const Export kStrings[] = {
    X("isalpha", &IsAlpha), X("isupper", &IsUpper), X("islower", &IsLower), X("isdigit", &IsDigit),
    X("isxdigit", &IsXDigit), X("isspace", &IsSpace), X("ispunct", &IsPunct), X("isalnum", &IsAlnum),
    X("isprint", &IsPrint), X("isgraph", &IsGraph), X("iscntrl", &IsCntrl), X("_isctype", &IsCType),
    X("__isascii", &IsAscii), X("toupper", &ToUpper), X("tolower", &ToLower), X("_toupper", &ToUpper),
    X("_tolower", &ToLower), X("__pctype_func", &PctypeFunc), X("_pctype", &gPctype), X("_pwctype", &gPwctype), X("__pwctype_func", &PwctypeFunc),
    X("iswctype", &IswCtype), X("iswalpha", &IswAlpha), X("iswupper", &IswUpper), X("iswlower", &IswLower),
    X("iswdigit", &IswDigit), X("iswxdigit", &IswXDigit), X("iswspace", &IswSpace), X("iswpunct", &IswPunct),
    X("iswalnum", &IswAlnum), X("iswprint", &IswPrint), X("iswgraph", &IswGraph), X("iswcntrl", &IswCntrl),
    X("towupper", &TowUpper), X("towlower", &TowLower),
    X("memcpy", &Memcpy), X("memmove", &Memmove), X("memset", &Memset), X("memcmp", &Memcmp), X("memchr", &Memchr),
    X("_memicmp", &Memicmp), X("strlen", &Strlen), X("strnlen", &Strnlen), X("strcpy", &Strcpy),
    X("strncpy", &Strncpy), X("strcat", &Strcat), X("strncat", &Strncat), X("strcmp", &Strcmp),
    X("strncmp", &Strncmp), X("_stricmp", &Stricmp), X("_strcmpi", &Stricmp), X("_strnicmp", &Strnicmp),
    X("strchr", &Strchr), X("strrchr", &Strrchr), X("strstr", &Strstr), X("strspn", &Strspn), X("strcspn", &Strcspn),
    X("strpbrk", &Strpbrk), X("strtok", &Strtok), X("_strdup", &Strdup), X("_strlwr", &Strlwr), X("_strupr", &Strupr),
    X("_strrev", &Strrev), X("strcoll", &Strcoll), X("strxfrm", &Strxfrm), X("strerror", &Strerror),
    X("wcslen", &Wcslen), X("wcsnlen", &Wcsnlen), X("wcscpy", &Wcscpy), X("wcsncpy", &Wcsncpy), X("wcscat", &Wcscat),
    X("wcsncat", &Wcsncat), X("wcscmp", &Wcscmp), X("wcsncmp", &Wcsncmp), X("_wcsicmp", &Wcsicmp),
    X("_wcsnicmp", &Wcsnicmp), X("wcschr", &Wcschr), X("wcsrchr", &Wcsrchr), X("wcsstr", &Wcsstr),
    X("wcsspn", &Wcsspn), X("wcscspn", &Wcscspn), X("wcspbrk", &Wcspbrk), X("wcstok", &Wcstok), X("_wcsdup", &Wcsdup),
    X("_wcslwr", &Wcslwr), X("_wcsupr", &Wcsupr), X("wcscoll", &Wcscoll), X("wcsxfrm", &Wcsxfrm),
    X("mbstowcs", &Mbstowcs), X("wcstombs", &Wcstombs), X("mbtowc", &Mbtowc), X("wctomb", &Wctomb), X("mblen", &Mblen),
    X("btowc", &Btowc),
    X("strtol", &Strtol), X("strtoul", &Strtoul), X("_strtoi64", &Strtoi64), X("_strtoui64", &Strtoui64),
    X("wcstol", &Wcstol), X("wcstoul", &Wcstoul), X("_wcstoi64", &Wcstoi64), X("_wcstoui64", &Wcstoui64),
    X("atoi", &Atoi), X("atol", &Atoi), X("_atoi64", &Atoi64), X("_wtoi", &Wtoi), X("_wtol", &Wtoi),
    X("_wtoi64", &Wtoi64), X("strtod", &Strtod), X("atof", &Atof), X("wcstod", &Wcstod), X("_wtof", &Wtof),
    X("_itoa", &Itoa), X("_ltoa", &Itoa), X("_i64toa", &I64toa), X("_ultoa", &Ultoa), X("_ui64toa", &Ui64toa),
    X("_itow", &Itow), X("_ltow", &Itow), X("_i64tow", &I64tow),
};
#undef X
const RegisterExports<sizeof(kStrings) / sizeof(kStrings[0])> gStrings(kStrings);

}  // namespace
}  // namespace crt
}  // namespace okaywinrun
