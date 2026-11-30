// okay-winrun's msvcrt: the scanf family (msvcrt.hpp says how the C runtime files were written).
//
// Written from Microsoft's "Format specification fields: scanf and wscanf functions" and "scanf Type Field Characters"
// (the conversions d, i, u, o, x, X, c, s, [set], e, f, g, a, p, n; the * that skips an assignment; a width; the size
// prefixes h, hh, l, ll, I64, I32, L; l means 32 bits for integers and double for floating point; scanf returns the
// number of fields assigned, or EOF when the input ends before the first conversion) and the C standard's description
// of each conversion. The arguments are pointers read from a Microsoft x64 va_list (one 8-byte slot each). The wide
// family (swscanf, fwscanf, wscanf and their v forms, round 6) reads a wide format and wide text; there %s, %c and %[
// store wide characters unless written %hs / %hc, and %S / %C mean the other width, as that page documents. A wide
// stream is read one byte per character (the "C" locale); a stream in Unicode mode (_O_U16TEXT) is not handled.
// Our own code.
#include "msvcrt.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>

namespace okaywinrun {
namespace crt {
namespace {

// Where the characters come from: a string, or a stream through ReadStreamChar / UnreadStreamChar.
struct Input {
    const char* text = nullptr;      // string input
    const char16_t* wtext = nullptr;  // wide string input (swscanf)
    void* stream = nullptr;          // FILE* input
    size_t used = 0;             // characters consumed (for %n)
    int Get() {
        int c;
        if (text) c = *text ? static_cast<unsigned char>(*text++) : -1;
        else if (wtext) c = *wtext ? static_cast<int>(*wtext++) : -1;
        else c = ReadStreamChar(stream);
        if (c >= 0) ++used;
        return c;
    }
    void Unget(int c) {
        if (c < 0) return;
        --used;
        if (text) --text;
        else if (wtext) --wtext;
        else UnreadStreamChar(stream, c);
    }
    int Peek() {
        const int c = Get();
        Unget(c);
        return c;
    }
};

// A field of at most `max` characters: Peek looks at the next one (-1 past the width or the end), Take consumes it.
struct Field {
    Input& in;
    int max, n = 0;
    int Peek() { return n < max ? in.Peek() : -1; }
    void Take(std::string& text) { text += static_cast<char>(in.Get()); ++n; }  // number text: ASCII only
    void Take(std::u16string& text) { text += static_cast<char16_t>(in.Get()); ++n; }
};

bool Space(int c) { return c == ' ' || (c >= 9 && c <= 13); }

int SkipSpace(Input& in) {
    int c;
    do c = in.Get(); while (Space(c));
    return c;
}

int DigitIn(int c, int base) {
    int d = 99;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
    return d < base ? d : -1;
}

enum class Size { Default, Char, Short, Long64, LongDouble };

class Scanner {
public:
    Scanner(Input& in, const char* args) : in_(in), args_(args) {}

    // CharT is char for the scanf family and char16_t for the wscanf family (the format's code units).
    template <typename CharT>
    int Run(const CharT* f) {
        wide_ = sizeof(CharT) == 2;
        auto unit = [](CharT ch) { return static_cast<int>(static_cast<std::make_unsigned_t<CharT>>(ch)); };
        int assigned = 0;
        while (*f) {
            if (Space(unit(*f))) {
                while (Space(unit(*f))) ++f;
                in_.Unget(SkipSpace(in_));
                continue;
            }
            if (*f != '%' || f[1] == '%') {
                const int want = *f == '%' ? (++f, '%') : unit(*f);
                ++f;
                const int c = want == '%' ? SkipSpace(in_) : in_.Get();
                if (c != want) {
                    in_.Unget(c);
                    return (c < 0 && assigned == 0 && in_.used == 0) ? -1 : assigned;
                }
                continue;
            }
            ++f;
            bool skip = false;
            if (*f == '*') { skip = true; ++f; }
            int width = 0;
            while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
            Size size = Size::Default;
            for (bool more = true; more;) {
                switch (*f) {
                    case 'h': size = (f[1] == 'h') ? Size::Char : Size::Short; f += (f[1] == 'h') ? 2 : 1; break;
                    case 'l': if (f[1] == 'l') { size = Size::Long64; f += 2; } else { size = Size::LongDouble; ++f; } break;
                    case 'L': case 'q': case 'j': case 'z': case 't': size = Size::Long64; ++f; break;
                    case 'I':
                        if (f[1] == '6' && f[2] == '4') { size = Size::Long64; f += 3; }
                        else if (f[1] == '3' && f[2] == '2') { size = Size::Default; f += 3; }
                        else { size = Size::Long64; ++f; }
                        break;
                    default: more = false;
                }
            }
            if (!*f) break;
            const char conv = unit(*f) < 128 ? static_cast<char>(*f) : '?';
            ++f;
            std::u16string set;
            if (conv == '[') {
                // the set ends at the first ']' that is not the first character (after an optional '^')
                const CharT* start = f;
                if (*f == '^') ++f;
                if (*f == ']') ++f;
                while (*f && *f != ']') ++f;
                for (const CharT* q = start; q < f; ++q) set += static_cast<char16_t>(unit(*q));
                if (*f) ++f;
            }
            const int r = Convert(conv, size, width, skip, set);
            if (r < 0) return (r == -2 && assigned == 0 && in_.used == 0) ? -1 : assigned;  // EOF only when nothing was read (Wine)
            assigned += r;
        }
        return assigned;
    }

private:
    Input& in_;
    const char* args_;
    bool wide_ = false;  // the wscanf family: characters are stored wide unless the format says otherwise

    void* NextPointer() {
        void* p;
        std::memcpy(&p, args_, 8);
        args_ += 8;
        return p;
    }

    // Stores an integer through the next pointer by its size: l is 32 bits on Windows, as int is.
    void StoreInt(Size size, uint64_t v) {
        void* p = NextPointer();
        if (!p) return;
        switch (size) {
            case Size::Char: { const uint8_t x = static_cast<uint8_t>(v); std::memcpy(p, &x, 1); break; }
            case Size::Short: { const uint16_t x = static_cast<uint16_t>(v); std::memcpy(p, &x, 2); break; }
            case Size::Long64: std::memcpy(p, &v, 8); break;
            default: { const uint32_t x = static_cast<uint32_t>(v); std::memcpy(p, &x, 4); break; }
        }
    }

    // Returns 1 when a field was assigned, 0 when matched but skipped, -1 on a matching failure, -2 when the input
    // ended first.
    int Convert(char conv, Size size, int width, bool skip, const std::u16string& set) {
        if (conv == 'n') {
            if (!skip) StoreInt(size, in_.used);
            return 0;
        }
        const int max = width > 0 ? width : ((conv == 'c' || conv == 'C') ? 1 : INT32_MAX);
        if (conv == 'c' || conv == 's' || conv == '[' || conv == 'C' || conv == 'S') {
            // Which width the target has: h narrow, l wide; with no prefix, the function's own width for c / s / [
            // and the other width for C / S.
            bool wideTarget = (conv == 'C' || conv == 'S') ? !wide_ : wide_;
            if (size == Size::Short || size == Size::Char) wideTarget = false;
            else if (size == Size::LongDouble) wideTarget = true;
            const char base = conv == 'C' ? 'c' : conv == 'S' ? 's' : conv;
            return Characters(base, max, skip, set, wideTarget);
        }
        const int first = SkipSpace(in_);
        if (first < 0) return -2;
        in_.Unget(first);
        Field fl{in_, max};
        if (conv == 'e' || conv == 'E' || conv == 'f' || conv == 'F' || conv == 'g' || conv == 'G' || conv == 'a' || conv == 'A')
            return Floating(fl, skip, size);
        if (!std::strchr("diuoxXp", conv)) return -1;
        int base = (conv == 'o') ? 8 : (conv == 'x' || conv == 'X' || conv == 'p') ? 16 : (conv == 'i') ? 0 : 10;
        std::string text;
        if (fl.Peek() == '-' || fl.Peek() == '+') fl.Take(text);
        bool digits = false;
        if (fl.Peek() == '0') {
            fl.Take(text);
            digits = true;  // "0", or "0x" with no digit after it, is the number 0
            if ((fl.Peek() == 'x' || fl.Peek() == 'X') && (base == 0 || base == 16)) { fl.Take(text); base = 16; }
            else if (base == 0) base = 8;
        }
        if (base == 0) base = 10;
        uint64_t v = 0;
        for (int c; (c = fl.Peek()) >= 0 && DigitIn(c, base) >= 0;) {
            v = v * static_cast<unsigned>(base) + static_cast<unsigned>(DigitIn(c, base));
            fl.Take(text);
            digits = true;
        }
        if (!digits) return -1;
        if (text[0] == '-') v = 0 - v;
        if (skip) return 0;
        if (conv == 'p') size = Size::Long64;
        StoreInt(size, v);
        return 1;
    }

    int Characters(char conv, int max, bool skip, const std::u16string& set, bool wideTarget) {
        if (conv == 's') in_.Unget(SkipSpace(in_));
        if (in_.Peek() < 0) return -2;
        const bool negate = conv == '[' && !set.empty() && set[0] == '^';
        auto inSet = [&](int ch) {
            bool hit = false;
            for (size_t i = negate ? 1 : 0; i < set.size() && !hit; ++i) {
                if (i + 2 < set.size() && set[i + 1] == '-') {  // a-z: a range when '-' stands between two characters
                    hit = ch >= set[i] && ch <= set[i + 2];
                    i += 2;
                } else {
                    hit = ch == set[i];
                }
            }
            return hit != negate;
        };
        Field fl{in_, max};
        std::u16string got;  // code units: bytes for the scanf family, UTF-16 units for the wscanf family
        for (int c; (c = fl.Peek()) >= 0;) {
            if (conv == 's' && Space(c)) break;
            if (conv == '[' && !inSet(c)) break;
            fl.Take(got);
        }
        if (got.empty()) return -1;
        if (skip) return 0;
        void* p = NextPointer();
        if (!p) return 1;
        if (wideTarget) {  // a byte becomes the wide character of the same number ("C" locale)
            std::memcpy(p, got.data(), got.size() * 2);
            if (conv != 'c') static_cast<char16_t*>(p)[got.size()] = 0;
        } else {  // a wide character above 255 has no byte in the "C" locale: '?' stands for it
            auto* b = static_cast<char*>(p);
            for (size_t i = 0; i < got.size(); ++i) b[i] = got[i] < 256 ? static_cast<char>(got[i]) : '?';
            if (conv != 'c') b[got.size()] = 0;
        }
        return 1;
    }

    // Collects the longest prefix that looks like a decimal or hexadecimal number, "inf" or "nan", and converts it.
    int Floating(Field& fl, bool skip, Size size) {
        std::string text;
        if (fl.Peek() == '+' || fl.Peek() == '-') fl.Take(text);
        bool hex = false, digits = false;
        if (fl.Peek() == '0') {
            fl.Take(text);
            digits = true;
            if (fl.Peek() == 'x' || fl.Peek() == 'X') { hex = true; fl.Take(text); }
        }
        auto isDigit = [&](int ch) { return ch >= 0 && (hex ? DigitIn(ch, 16) >= 0 : (ch >= '0' && ch <= '9')); };
        while (isDigit(fl.Peek())) { fl.Take(text); digits = true; }
        if (fl.Peek() == '.') { fl.Take(text); while (isDigit(fl.Peek())) { fl.Take(text); digits = true; } }
        const int e = fl.Peek();
        if (digits && (hex ? (e == 'p' || e == 'P') : (e == 'e' || e == 'E'))) {
            fl.Take(text);
            if (fl.Peek() == '+' || fl.Peek() == '-') fl.Take(text);
            while (fl.Peek() >= '0' && fl.Peek() <= '9') fl.Take(text);
        }
        if (!digits) {
            for (const char* word : {"inf", "nan"})
                for (int k = 0; k < 3 && std::tolower(fl.Peek()) == word[k]; ++k) fl.Take(text);
        }
        char* end = nullptr;
        const double v = std::strtod(text.c_str(), &end);
        if (text.empty() || end == text.c_str()) return -1;
        if (skip) return 0;
        void* p = NextPointer();
        if (!p) return 1;
        if (size == Size::LongDouble || size == Size::Long64) std::memcpy(p, &v, 8);  // %lf; %Lf is double on Windows
        else { const float x = static_cast<float>(v); std::memcpy(p, &x, 4); }
        return 1;
    }
};

int ScanString(const char* text, const char* format, const char* args) {
    if (!text || !format) { Errno() = kEINVAL; return -1; }
    Input in;
    in.text = text;
    Scanner s(in, args);
    return s.Run(format);
}

int ScanStream(void* stream, const char* format, const char* args) {
    if (!stream || !format) { Errno() = kEINVAL; return -1; }
    Input in;
    in.stream = stream;
    Scanner s(in, args);
    return s.Run(format);
}

int ScanWideString(const char16_t* text, const char16_t* format, const char* args) {
    if (!text || !format) { Errno() = kEINVAL; return -1; }
    Input in;
    in.wtext = text;
    Scanner s(in, args);
    return s.Run(format);
}

int ScanWideStream(void* stream, const char16_t* format, const char* args) {
    if (!stream || !format) { Errno() = kEINVAL; return -1; }
    Input in;
    in.stream = stream;
    Scanner s(in, args);
    return s.Run(format);
}

int MSABI Sscanf(const char* text, const char* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = ScanString(text, format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Fscanf(void* stream, const char* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = ScanStream(stream, format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Scanf(const char* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = ScanStream(StandardStream(0), format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Vsscanf(const char* text, const char* format, const char* args) { return ScanString(text, format, args); }
int MSABI Vfscanf(void* stream, const char* format, const char* args) { return ScanStream(stream, format, args); }
int MSABI Vscanf(const char* format, const char* args) { return ScanStream(StandardStream(0), format, args); }

int MSABI Swscanf(const char16_t* text, const char16_t* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = ScanWideString(text, format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Fwscanf(void* stream, const char16_t* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = ScanWideStream(stream, format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Wscanf(const char16_t* format, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, format);
    const int n = ScanWideStream(StandardStream(0), format, ap);
    __builtin_ms_va_end(ap);
    return n;
}
int MSABI Vswscanf(const char16_t* text, const char16_t* format, const char* args) {
    return ScanWideString(text, format, args);
}
int MSABI Vfwscanf(void* stream, const char16_t* format, const char* args) { return ScanWideStream(stream, format, args); }
int MSABI Vwscanf(const char16_t* format, const char* args) { return ScanWideStream(StandardStream(0), format, args); }

#define X(name, fn) {"msvcrt.dll", name, reinterpret_cast<void*>(fn)}
const Export kScan[] = {
    X("sscanf", &Sscanf), X("fscanf", &Fscanf), X("scanf", &Scanf), X("vsscanf", &Vsscanf), X("vfscanf", &Vfscanf),
    X("vscanf", &Vscanf), X("swscanf", &Swscanf), X("fwscanf", &Fwscanf), X("wscanf", &Wscanf),
    X("vswscanf", &Vswscanf), X("vfwscanf", &Vfwscanf), X("vwscanf", &Vwscanf),
};
#undef X
const RegisterExports<sizeof(kScan) / sizeof(kScan[0])> gScan(kScan);

}  // namespace
}  // namespace crt
}  // namespace okaywinrun
