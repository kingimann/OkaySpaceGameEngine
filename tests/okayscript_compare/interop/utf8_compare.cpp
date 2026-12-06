// A comparative port (docs/scripting/okayscript_systems_design.md section 59): the engine's UTF-8 helpers
// (engine/include/okay/Core/Utf8.hpp, okay::utf8) against their OkayScript port (okayscript/engine/core/utf8.okay,
// compiled with `okayscript build --emit obj` and linked here; it decodes and encodes through okay.core's Utf8Decode
// and Utf8Encode, the language's one copy). Random text: well-formed characters of every length, mixed with the
// broken kinds (a continuation byte alone, a sequence cut short, overlong forms, encoded surrogates, values above
// U+10FFFF, C0/C1/F5..FF) and plain random bytes. Every function must give the same code points, offsets, lengths and
// bytes as the C++. With OKAY_INTEROP_TIMING=1 it also times both. Our own code.
#include "c_abi.hpp"
#include "okay/Core/Utf8.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace u8 = okay::utf8;

extern "C" {
OKAY_C uint32_t okay_utf8_next(const char* p, uint64_t n, uint64_t* i);
OKAY_C uint64_t okay_utf8_length(const char* p, uint64_t n);
OKAY_C uint64_t okay_utf8_offset(const char* p, uint64_t n, uint64_t k);
OKAY_C uint64_t okay_utf8_append(char* out, uint64_t room, uint32_t cp);
OKAY_C bool okay_utf8_is_ascii(const char* p, uint64_t n);
OKAY_C bool okay_utf8_is_valid(const char* p, uint64_t n);
OKAY_C uint64_t okay_utf8_sanitize(const char* p, uint64_t n, char* out, uint64_t room);
OKAY_C uint32_t okay_utf8_prev(const char* p, uint64_t n, uint64_t* i);
OKAY_C uint64_t okay_utf8_substr(const char* p, uint64_t n, uint64_t start, uint64_t count, uint64_t* from);
OKAY_C uint64_t okay_utf8_truncate_bytes(const char* p, uint64_t n, uint64_t maxBytes);
OKAY_C int32_t okay_utf8_cell_width(uint32_t cp);
OKAY_C uint64_t okay_utf8_to_utf16(const char* p, uint64_t n, char16_t* out, uint64_t room);
OKAY_C uint64_t okay_utf8_from_utf16(const char16_t* u, uint64_t n, char* out, uint64_t room);
OKAY_C uint64_t okay_utf8_to_utf32(const char* p, uint64_t n, char32_t* out, uint64_t room);
OKAY_C uint64_t okay_utf8_from_utf32(const char32_t* c, uint64_t n, char* out, uint64_t room);
}

namespace {

InputRandom rnd(0x510E527FADE682D1ULL);

// A code point: mostly real characters of each UTF-8 length, sometimes a surrogate or a value above U+10FFFF.
uint32_t CodePoint() {
    switch (rnd.Below(8)) {
    case 0: return rnd.Below(0x80);
    case 1: return 0x80 + rnd.Below(0x800 - 0x80);
    case 2: return 0x800 + rnd.Below(0x10000 - 0x800);
    case 3: return 0x10000 + rnd.Below(0x110000 - 0x10000);
    case 4: return 0xD800 + rnd.Below(0x800);                       // a surrogate (not a scalar)
    case 5: return rnd.Below(4) ? 0xFFFD : 0x110000 + rnd.Below(1000);  // a real U+FFFD, or above U+10FFFF
    case 6: { const uint32_t edges[] = {0x7F, 0x80, 0x7FF, 0x800, 0xFFFF, 0x10000, 0x10FFFF, 0xD7FF, 0xE000, 0x300, 0xFEFF, 0x1F600};
              return edges[rnd.Below(12)]; }
    default: return 0x20 + rnd.Below(0x5F);
    }
}
// Well-formed text of up to `parts` characters (each a Unicode scalar).
std::string GoodText(uint32_t parts) {
    std::string s;
    for (uint32_t k = 0, n = rnd.Below(parts); k < n; ++k) {
        uint32_t cp = CodePoint();
        if (cp < 0xD800 || (cp > 0xDFFF && cp <= 0x10FFFF)) u8::Append(s, cp);
    }
    return s;
}

// Text with broken pieces in it.
std::string Text() {
    std::string s;
    uint32_t parts = rnd.Below(24);
    for (uint32_t k = 0; k < parts; ++k) {
        switch (rnd.Below(10)) {
        case 0: s += char(0x80 + rnd.Below(0x40)); break;                       // a continuation byte alone
        case 1: { std::string c; u8::Append(c, 0x800 + rnd.Below(0x10FFFF - 0x800)); s += c.substr(0, 1 + rnd.Below(uint32_t(c.size() - 1))); break; }  // cut short
        case 2: s += char(0xC0 + rnd.Below(2)); s += char(0x80 + rnd.Below(0x40)); break;   // overlong (C0, C1)
        case 3: s += char(0xE0); s += char(0x80 + rnd.Below(0x20)); s += char(0x80 + rnd.Below(0x40)); break;  // overlong 3
        case 4: s += char(0xED); s += char(0xA0 + rnd.Below(0x20)); s += char(0x80 + rnd.Below(0x40)); break;  // surrogate
        case 5: s += char(0xF4); s += char(0x90 + rnd.Below(0x30)); s += char(0x80); s += char(0x80); break;  // > U+10FFFF
        case 6: s += char(0xF5 + rnd.Below(11)); break;                         // never a start byte
        case 7: s += char(rnd.Next() >> 56); break;                             // any byte
        default: s += GoodText(2);
        }
    }
    return s;
}

constexpr int kCount = 50000;
std::vector<std::string> texts;

template <class Fn>
void Check(const char* name, Fn same) {
    int bad = 0;
    for (int i = 0; i < kCount; ++i)
        if (!same(texts[size_t(i)])) {
            if (bad < 3) {
                std::printf("  %s #%d:", name, i);
                for (unsigned char c : texts[size_t(i)]) std::printf(" %02x", c);
                std::printf("\n");
            }
            ++bad;
        }
    ReportCount(name, kCount, bad);
}

}  // namespace

int main() {
    for (int i = 0; i < kCount; ++i) texts.push_back(i % 4 == 0 ? GoodText(20) : Text());
    std::vector<char> out(4096);
    Check("next", [](const std::string& s) {  // a whole forward walk, and reading at and past the end
        size_t i = 0;
        uint64_t j = 0;
        while (i < s.size()) {
            uint32_t a = u8::Next(s, i);
            uint32_t b = okay_utf8_next(s.data(), s.size(), &j);
            if (a != b || i != j) return false;
        }
        i = j = s.size() + 5;  // past the end: 0, and the position goes back to the end
        return u8::Next(s, i) == okay_utf8_next(s.data(), s.size(), &j) && i == j;
    });
    Check("length", [](const std::string& s) { return u8::Length(s) == okay_utf8_length(s.data(), s.size()); });
    Check("offset", [](const std::string& s) {
        for (size_t k = 0; k < 30; k += 3)
            if (u8::Offset(s, k) != okay_utf8_offset(s.data(), s.size(), k)) return false;
        return true;
    });
    Check("is_ascii", [](const std::string& s) { return u8::IsAscii(s) == okay_utf8_is_ascii(s.data(), s.size()); });
    int valid = 0;
    Check("is_valid", [&valid](const std::string& s) {
        valid += u8::IsValid(s);
        return u8::IsValid(s) == okay_utf8_is_valid(s.data(), s.size());
    });
    std::printf("  (is_valid: %s)\n", valid > 1000 && valid < kCount - 1000 ? "valid and broken text both seen" : "too few of one kind");
    Check("sanitize", [&out](const std::string& s) {
        uint64_t n = okay_utf8_sanitize(s.data(), s.size(), out.data(), out.size());
        return u8::Sanitize(s) == std::string(out.data(), n);
    });
    Check("prev", [](const std::string& s) {  // a whole backward walk from past the end
        size_t i = s.size() + 3;
        uint64_t j = i;
        for (;;) {
            uint32_t a = u8::Prev(s, i);
            uint32_t b = okay_utf8_prev(s.data(), s.size(), &j);
            if (a != b || i != j) return false;
            if (i == 0) return u8::Prev(s, i) == okay_utf8_prev(s.data(), s.size(), &j) && i == j;
        }
    });
    Check("substr", [](const std::string& s) {
        for (size_t start = 0; start < 12; start += 4)
            for (size_t count : {size_t(0), size_t(1), size_t(5), size_t(-1)}) {
                uint64_t from = 99;
                uint64_t n = okay_utf8_substr(s.data(), s.size(), start, count, &from);
                if (u8::Substr(s, start, count) != s.substr(from, n)) return false;
            }
        uint64_t from = 0;  // Truncate is Substr from 0
        return u8::Truncate(s, 3) == s.substr(0, okay_utf8_substr(s.data(), s.size(), 0, 3, &from));
    });
    Check("truncate_bytes", [](const std::string& s) {
        for (size_t m : {size_t(0), size_t(1), size_t(2), size_t(3), size_t(7), size_t(32), size_t(1000)})
            if (u8::TruncateBytes(s, m) != s.substr(0, okay_utf8_truncate_bytes(s.data(), s.size(), m))) return false;
        return true;
    });
    Check("append", [&out](const std::string&) {
        uint32_t cp = rnd.Below(3) ? CodePoint() : uint32_t(rnd.Next());
        std::string want;
        u8::Append(want, cp);
        return want == std::string(out.data(), okay_utf8_append(out.data(), out.size(), cp));
    });
    Check("cell_width", [](const std::string&) {
        uint32_t cp = rnd.Below(2) ? CodePoint() : rnd.Below(0x40000);
        return u8::CellWidth(cp) == okay_utf8_cell_width(cp);
    });
    Check("to_utf16", [](const std::string& s) {
        std::vector<char16_t> o(s.size() + 1);
        return u8::ToUtf16(s) == std::u16string(o.data(), okay_utf8_to_utf16(s.data(), s.size(), o.data(), o.size()));
    });
    Check("from_utf16", [&out](const std::string& s) {  // the text's UTF-16 with some units replaced by lone surrogates
        std::u16string w = u8::ToUtf16(s);
        for (char16_t& c : w)
            if (rnd.Below(8) == 0) c = char16_t(0xD800 + rnd.Below(0x800));
        return u8::FromUtf16(w) == std::string(out.data(), okay_utf8_from_utf16(w.data(), w.size(), out.data(), out.size()));
    });
    Check("to_utf32", [](const std::string& s) {
        std::vector<char32_t> o(s.size() + 1);
        return u8::ToUtf32(s) == std::u32string(o.data(), okay_utf8_to_utf32(s.data(), s.size(), o.data(), o.size()));
    });
    Check("from_utf32", [&out](const std::string& s) {
        std::u32string w = u8::ToUtf32(s);
        for (char32_t& c : w)
            if (rnd.Below(8) == 0) c = char32_t(rnd.Next());  // anything, most not a scalar
        return u8::FromUtf32(w) == std::string(out.data(), okay_utf8_from_utf32(w.data(), w.size(), out.data(), out.size()));
    });

    if (TimingWanted()) {
        std::string big;
        while (big.size() < (1u << 20)) big += GoodText(64);
        std::vector<char32_t> o32(big.size());
        volatile uint64_t sink = 0;
        double a = BestSeconds([&] { sink = u8::Length(big); });
        double b = BestSeconds([&] { sink = okay_utf8_length(big.data(), big.size()); });
        TimingLine("length 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = u8::IsValid(big); });
        b = BestSeconds([&] { sink = okay_utf8_is_valid(big.data(), big.size()); });
        TimingLine("is_valid 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = u8::ToUtf32(big).size(); });
        b = BestSeconds([&] { sink = okay_utf8_to_utf32(big.data(), big.size(), o32.data(), o32.size()); });
        TimingLine("to_utf32 1 MiB", a, b, double(big.size()), "byte");
        // the rest of the whole-text functions, and the ones called once per character (a walk of 1 MiB by Next and
        // by Prev, Append and CellWidth per code point): what each costs through the C boundary
        std::string broken;
        while (broken.size() < (1u << 20)) broken += Text();
        std::vector<char> o8((broken.size() + big.size()) * 4 + 16);
        std::vector<char16_t> o16(big.size() + 1);
        const std::u16string w16 = u8::ToUtf16(big);
        const std::u32string w32 = u8::ToUtf32(big);
        a = BestSeconds([&] { sink = u8::Offset(big, size_t(-1)); });
        b = BestSeconds([&] { sink = okay_utf8_offset(big.data(), big.size(), uint64_t(-1)); });
        TimingLine("offset 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = u8::IsAscii(big); });
        b = BestSeconds([&] { sink = okay_utf8_is_ascii(big.data(), big.size()); });
        TimingLine("is_ascii 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = u8::Sanitize(broken).size(); });
        b = BestSeconds([&] { sink = okay_utf8_sanitize(broken.data(), broken.size(), o8.data(), o8.size()); });
        TimingLine("sanitize 1 MiB", a, b, double(broken.size()), "byte");
        a = BestSeconds([&] { sink = u8::Substr(big, 1000, 200000).size(); });
        b = BestSeconds([&] { uint64_t f; sink = okay_utf8_substr(big.data(), big.size(), 1000, 200000, &f); });
        TimingLine("substr 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = u8::TruncateBytes(big, big.size() - 7).size(); });
        b = BestSeconds([&] { sink = okay_utf8_truncate_bytes(big.data(), big.size(), big.size() - 7); });
        TimingLine("truncate_bytes 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = u8::ToUtf16(big).size(); });
        b = BestSeconds([&] { sink = okay_utf8_to_utf16(big.data(), big.size(), o16.data(), o16.size()); });
        TimingLine("to_utf16 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = u8::FromUtf16(w16).size(); });
        b = BestSeconds([&] { sink = okay_utf8_from_utf16(w16.data(), w16.size(), o8.data(), o8.size()); });
        TimingLine("from_utf16 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = u8::FromUtf32(w32).size(); });
        b = BestSeconds([&] { sink = okay_utf8_from_utf32(w32.data(), w32.size(), o8.data(), o8.size()); });
        TimingLine("from_utf32 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { uint64_t t = 0; for (size_t i = 0; i < big.size();) t += u8::Next(big, i); sink = t; });
        b = BestSeconds([&] { uint64_t t = 0; for (uint64_t i = 0; i < big.size();) t += okay_utf8_next(big.data(), big.size(), &i); sink = t; });
        TimingLine("next, per char", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { uint64_t t = 0; for (size_t i = big.size(); i > 0;) t += u8::Prev(big, i); sink = t; });
        b = BestSeconds([&] { uint64_t t = 0; for (uint64_t i = big.size(); i > 0;) t += okay_utf8_prev(big.data(), big.size(), &i); sink = t; });
        TimingLine("prev, per char", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { std::string o; for (char32_t c : w32) u8::Append(o, uint32_t(c)); sink = o.size(); });
        b = BestSeconds([&] { std::string o; char t[4]; for (char32_t c : w32) o.append(t, okay_utf8_append(t, 4, uint32_t(c))); sink = o.size(); });
        TimingLine("append, per char", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { uint64_t t = 0; for (char32_t c : w32) t += u8::CellWidth(uint32_t(c)); sink = t; });
        b = BestSeconds([&] { uint64_t t = 0; for (char32_t c : w32) t += okay_utf8_cell_width(uint32_t(c)); sink = t; });
        TimingLine("cell_width, per char", a, b, double(big.size()), "byte");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
