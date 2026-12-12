#pragma once
// Text helpers of the OkayScript library, for any value type V: format() templates with format specs, UTF-8, base64,
// hex and URL encoding. Used by the shared builtins (CoreBuiltins.hpp) and the string methods (ValueMethods.ipp), so
// format("{0:.2f}", x) and "{0:.2f}".format(x) are one piece of code.
//
// Written for this project from the specifications only: the format spec follows the shape of the common
// "[[fill]align][sign][0][width][,][.precision][type]" mini-language; base64 is RFC 4648 section 4 (with '='
// padding); percent-encoding is RFC 3986 section 2 (unreserved characters kept); UTF-8 is RFC 3629.
#include "okayscript/detail/Support.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace okayscript {
namespace detail {

/// One value formatted with a spec ("" = as text): fill and align (<, >, ^), sign (+, space), 0 padding, width,
/// a thousands comma, precision, and the type: f (fixed), e (exponent), % (times 100, fixed), d (whole number),
/// x / X (hex), b (binary), o (octal), s (text). A spec it cannot read leaves the value as text.
template <class V> std::string FormatOne(const V& v, const std::string& spec) {
    std::string s = v.AsString();
    if (spec.empty()) return s;
    std::size_t i = 0;
    char fill = ' ', align = 0, sign = 0, type = 0;
    bool comma = false;
    int width = 0, prec = -1;
    auto isAlign = [](char c) { return c == '<' || c == '>' || c == '^'; };
    if (spec.size() >= 2 && isAlign(spec[1])) { fill = spec[0]; align = spec[1]; i = 2; }
    else if (isAlign(spec[0])) { align = spec[0]; i = 1; }
    if (i < spec.size() && (spec[i] == '+' || spec[i] == ' ' || spec[i] == '-')) sign = spec[i++];
    if (i < spec.size() && spec[i] == '0' && !align) { fill = '0'; align = '='; ++i; }
    while (i < spec.size() && std::isdigit((unsigned char)spec[i]) && width < 100000) width = width * 10 + (spec[i++] - '0');
    if (i < spec.size() && spec[i] == ',') { comma = true; ++i; }
    if (i < spec.size() && spec[i] == '.') {
        ++i;
        prec = 0;
        while (i < spec.size() && std::isdigit((unsigned char)spec[i]) && prec < 100) prec = prec * 10 + (spec[i++] - '0');
    }
    if (i < spec.size()) type = spec[i++];
    if (i != spec.size()) return s;   // not a spec: the value as it is
    if (width > 4096) width = 4096;
    if (prec > 30) prec = 30;
    const bool number = v.IsNumber() || v.IsBool();
    std::string body;
    bool negative = false;
    if (type == 's' || (!type && !number)) {
        body = s;
        if (prec >= 0 && (std::size_t)prec < body.size()) body.resize((std::size_t)prec);
    } else if (!number && type != 0) {
        body = s;   // a spec for numbers on text: the text
    } else {
        const std::int64_t* iv = IntOf(v);
        const double d = iv ? (double)*iv : (double)v.AsFloat();
        negative = d < 0 || (iv && *iv < 0);
        char buf[512];
        if (type == 'x' || type == 'X' || type == 'b' || type == 'o' || type == 'd') {
            const std::int64_t whole = iv ? *iv : SafeInt64(d);
            std::uint64_t u = whole < 0 ? (std::uint64_t)0 - (std::uint64_t)whole : (std::uint64_t)whole;
            negative = whole < 0;
            if (type == 'd') body = std::to_string(u);
            else {
                const unsigned base = type == 'b' ? 2 : type == 'o' ? 8 : 16;
                const char* digits = type == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
                if (u == 0) body = "0";
                while (u) { body.insert(body.begin(), digits[u % base]); u /= base; }
            }
        } else if (type == 'e' || type == 'E') {
            std::snprintf(buf, sizeof buf, type == 'e' ? "%.*e" : "%.*E", prec < 0 ? 6 : prec, std::fabs(d));
            body = buf;
        } else if (type == '%') {
            std::snprintf(buf, sizeof buf, "%.*f", prec < 0 ? 0 : prec, std::fabs(d) * 100.0);
            body = std::string(buf) + "%";
        } else if (type == 'f' || type == 'F' || prec >= 0) {
            if (!std::isfinite(d)) body = std::isnan(d) ? "nan" : "inf";
            else { std::snprintf(buf, sizeof buf, "%.*f", prec < 0 ? 6 : prec, std::fabs(d)); body = buf; }
        } else {
            body = s;
            if (!body.empty() && body[0] == '-') body.erase(0, 1);
        }
        if (comma) {   // 1234567.5 -> 1,234,567.5
            std::size_t end = body.find_first_not_of("0123456789");
            if (end == std::string::npos) end = body.size();
            for (std::size_t at = end; at > 3; at -= 3) body.insert(at - 3, ",");
        }
        if (negative) body.insert(body.begin(), '-');
        else if (sign == '+') body.insert(body.begin(), '+');
        else if (sign == ' ') body.insert(body.begin(), ' ');
    }
    if ((int)body.size() >= width) return body;
    const std::size_t pad = (std::size_t)width - body.size();
    if (!align) align = number ? '>' : '<';
    if (align == '<') return body + std::string(pad, fill);
    if (align == '^') return std::string(pad / 2, fill) + body + std::string(pad - pad / 2, fill);
    if (align == '=') {   // zero padding goes after the sign
        const bool signed_ = !body.empty() && (body[0] == '-' || body[0] == '+' || body[0] == ' ');
        return signed_ ? body.substr(0, 1) + std::string(pad, fill) + body.substr(1) : std::string(pad, fill) + body;
    }
    return std::string(pad, fill) + body;
}

/// d with exactly `decimals` digits after the point (at most 30), rounded from its exact binary value as C's
/// printf("%.*f") rounds; nan, inf and -inf as those words; -0.0 keeps its sign. okay.text's AppendFixed.
inline std::string DecimalsText(double d, int decimals) {
    if (std::isnan(d)) return "nan";
    if (std::isinf(d)) return d < 0 ? "-inf" : "inf";
    char buf[512];
    std::snprintf(buf, sizeof buf, "%.*f", decimals < 0 ? 0 : decimals > 30 ? 30 : decimals, d);
    return buf;
}

/// The text one of okay.text's string appends adds (`s.AppendI64(v)` in a script is `s += __text_piece("AppendI64",
/// v)`, design note 221): Append, Push, PushByte, AppendI64, AppendU64, AppendF64, AppendF32, AppendHex (v, digits,
/// upper), AppendFixed (v, decimals); Reserve adds nothing.
template <class V> std::string AppendedText(const std::string& m, const V* a, std::size_t n) {
    auto num = [&](std::size_t k) -> double {
        if (k >= n) return 0.0;
        if constexpr (HasInt<V>::value) return a[k].AsNumber();
        else return (double)a[k].AsFloat();
    };
    auto bits = [&](std::size_t k) -> std::uint64_t {
        if (k >= n) return 0;
        if (const std::int64_t* i = IntOf(a[k])) return (std::uint64_t)*i;
        return (std::uint64_t)SafeInt64(num(k));
    };
    if (m == "Append" || m == "Push") return n ? a[0].AsString() : std::string();
    if (m == "PushByte") return std::string(1, (char)(unsigned char)bits(0));
    if (m == "AppendI64") return std::to_string((long long)(std::int64_t)bits(0));
    if (m == "AppendU64") return std::to_string((unsigned long long)bits(0));
    if (m == "AppendF64" || m == "AppendF32") {
        if constexpr (HasInt<V>::value) return V::FormatReal(num(0), m == "AppendF32");
        else return n ? a[0].AsString() : std::string();
    }
    if (m == "AppendHex") {
        std::uint64_t u = bits(0);
        const std::uint64_t digits = n > 1 ? bits(1) : 0;
        const bool upper = n > 2 && a[2].AsBool();
        const char* hex = upper ? "0123456789ABCDEF" : "0123456789abcdef";
        std::string out;
        do { out.insert(out.begin(), hex[u & 15]); u >>= 4; } while (u);
        if (digits > out.size() && digits <= 4096) out.insert(0, (std::size_t)digits - out.size(), '0');
        return out;
    }
    if (m == "AppendFixed") return DecimalsText(num(0), (int)std::min<std::uint64_t>(bits(1), 30));
    return std::string();   // Reserve
}

/// Whether `m` is written in the native compiler's format marks, in their order: x or X, +, 0, a width, .N
/// (`{v:x16}`, `{v:+08}`, `{v:.3}`; ModuleParser.cpp's ReadFormatMarks reads the same).
inline bool IsNativeMarks(const std::string& m) {
    std::size_t i = 0;
    if (i < m.size() && (m[i] == 'x' || m[i] == 'X')) ++i;
    if (i < m.size() && m[i] == '+') ++i;
    if (i < m.size() && m[i] == '0') ++i;
    while (i < m.size() && std::isdigit((unsigned char)m[i])) ++i;
    if (i < m.size() && m[i] == '.') {
        if (++i == m.size()) return false;
        while (i < m.size() && std::isdigit((unsigned char)m[i])) ++i;
    }
    return !m.empty() && i == m.size();
}

/// A hole with native format marks (`$"{v:X8}"` in the typed number model, design note 220), as the native compiler
/// writes it (okay.text's AppendHex, AppendLongMarked, AppendUnsignedMarked, AppendDoubleMarked, PadStart): hex is the
/// bits of the number at its own width, filled with zeros; `+` a sign on numbers that are not negative; `0` zeros
/// after the sign; `.N` the digits after the point of a float; a width counts UTF-8 characters and puts spaces before
/// anything else. A mark the value's type does not take stops the program (OS2152, which the native compiler gives
/// when it compiles). Other value types: FormatOne.
template <class V> std::string FormatHoleMarks(const V& v, const std::string& m) {
    if constexpr (!HasInt<V>::value) {
        return FormatOne<V>(v, m);
    } else {
        std::size_t i = 0;
        char hex = 0;
        bool plus = false, zero = false;
        if (i < m.size() && (m[i] == 'x' || m[i] == 'X')) hex = m[i++];
        if (i < m.size() && m[i] == '+') { plus = true; ++i; }
        if (i < m.size() && m[i] == '0') { zero = true; ++i; }
        int width = 0, decimals = -1;
        while (i < m.size() && std::isdigit((unsigned char)m[i]) && width < 256) width = width * 10 + (m[i++] - '0');
        if (i < m.size() && m[i] == '.') {
            decimals = 0;
            ++i;
            while (i < m.size() && std::isdigit((unsigned char)m[i]) && decimals < 31) decimals = decimals * 10 + (m[i++] - '0');
        }
        const auto* iv = v.IntValuePtr();
        const auto* rv = v.RealPtr();
        const bool isInt = iv && iv->kind != IntKind::Char;
        const bool isFloat = rv != nullptr || v.NumberPtr() != nullptr;
        auto refuse = [&](const std::string& why) -> std::string {
            throw RuntimeError("error OS2152: " + why + ", and the value is " + std::string(v.TypeName()), 0);
        };
        if (hex && !isInt) refuse(std::string("`") + hex + "` writes a whole number in hex");
        if (decimals >= 0 && !isFloat) refuse("`." + std::to_string(decimals) + "` sets the digits after the point of a float or double");
        if ((plus || zero) && !isInt && !isFloat) refuse(plus ? "`+` is for numbers" : "`0` is for numbers");
        std::string body;
        bool zeros = false;
        if (hex) {   // the bits at the number's own width
            std::uint64_t u = (std::uint64_t)iv->v;
            switch (iv->kind) {
                case IntKind::I8: case IntKind::U8: u &= 0xFFu; break;
                case IntKind::I16: case IntKind::U16: u &= 0xFFFFu; break;
                case IntKind::I32: case IntKind::U32: u &= 0xFFFFFFFFu; break;
                case IntKind::Lit: if (iv->v >= INT32_MIN && iv->v <= INT32_MAX) u &= 0xFFFFFFFFu; break;   // an int literal
                default: break;
            }
            const char* digits = hex == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            do { body.insert(body.begin(), digits[u & 15]); u >>= 4; } while (u);
            if ((int)body.size() < width) body.insert(0, (std::size_t)width - body.size(), '0');
            return body;
        }
        if (isInt) {
            const bool unsignedKind = iv->kind == IntKind::U8 || iv->kind == IntKind::U16 || iv->kind == IntKind::U32 ||
                                      iv->kind == IntKind::U64;
            body = v.AsString();
            if (plus && (unsignedKind || iv->v >= 0)) body.insert(body.begin(), '+');
            zeros = zero;
        } else if (isFloat) {
            const double d = v.AsNumber();
            if (plus && !std::signbit(d) && d == d) body = "+";
            if (decimals >= 0) {
                body += DecimalsText(d, decimals);
            } else {
                body += v.AsString();
            }
            zeros = zero && std::isfinite(d);
        } else {
            body = v.AsString();
        }
        std::size_t chars = 0;
        for (unsigned char c : body) if ((c & 0xC0) != 0x80) ++chars;
        if ((int)chars >= width) return body;
        const std::size_t pad = (std::size_t)width - chars;
        std::size_t at = 0;
        if (zeros && !body.empty() && (body[0] == '+' || body[0] == '-')) at = 1;
        body.insert(at, pad, zeros ? '0' : ' ');
        return body;
    }
}

/// format("hp={} of {}", 7, 9) and format("{0} / {1:.2f}", a, b): `{}` is the next value, `{n}` value n, either may
/// have `:spec` (FormatOne); `{{` and `}}` are braces. Anything else in braces stays as written. `args` are the
/// values after the template. Moved from the engine's format builtin (OkayScriptVM_Math.cpp), which had no specs.
template <class V> std::string FormatTemplate(const std::string& tmpl, const V* args, std::size_t n) {
    std::string out;
    std::size_t seq = 0;
    for (std::size_t i = 0; i < tmpl.size(); ++i) {
        const char ch = tmpl[i];
        if (ch == '{' && i + 1 < tmpl.size() && tmpl[i + 1] == '{') { out += '{'; ++i; continue; }
        if (ch == '}' && i + 1 < tmpl.size() && tmpl[i + 1] == '}') { out += '}'; ++i; continue; }
        if (ch != '{') { out += ch; continue; }
        const std::size_t close = tmpl.find('}', i);
        if (close == std::string::npos) { out += ch; continue; }
        const std::string inside = tmpl.substr(i + 1, close - i - 1);
        const std::size_t colon = inside.find(':');
        const std::string head = inside.substr(0, colon);
        const std::string spec = colon == std::string::npos ? std::string() : inside.substr(colon + 1);
        bool digits = !head.empty();
        for (char c : head) if (!std::isdigit((unsigned char)c)) digits = false;
        if (!head.empty() && !digits) { out += '{'; out += inside; out += '}'; i = close; continue; }   // literal
        std::size_t idx = seq;
        if (digits) {
            idx = 0;
            for (char c : head) { idx = idx * 10 + (std::size_t)(c - '0'); if (idx > (1u << 20)) break; }
        } else {
            ++seq;
        }
        if (idx < n) out += FormatOne<V>(args[idx], spec);   // an index past the values is an empty field
        CheckTextLength(out.size());
        i = close;
    }
    return out;
}

/// The UTF-8 bytes of a code point (U+FFFD for one that is not a character).
inline std::string Utf8Encode(std::uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp < 0x80) return std::string(1, (char)cp);
    // n bytes: a lead byte with n high bits set, then n - 1 bytes of 6 bits each, filled from the last one back.
    const int n = cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
    std::string s((std::size_t)n, '\0');
    for (int k = n - 1; k > 0; --k) { s[(std::size_t)k] = (char)(0x80 | (cp & 0x3F)); cp >>= 6; }
    s[0] = (char)((0xF00u >> n) | cp);   // 2: 0xC0, 3: 0xE0, 4: 0xF0
    return s;
}
/// okay.hash's HashU64 and HashStr (our own hash.okay): what `x.Hash()` gives natively for a whole number, bool, char
/// and text, and what a struct listing Hashing mixes (design notes 216, 224).
inline std::uint64_t HashU64(std::uint64_t x) {
    const std::uint64_t spread = 0x9E3779B97F4A7C15ull;
    std::uint64_t h = x ^ (x >> 31);
    h *= spread;
    h = h ^ (h >> 29);
    h *= spread;
    return h ^ (h >> 32);
}
inline std::uint64_t MixedTextHash(const std::string& s) {
    const std::uint64_t spread = 0x9E3779B97F4A7C15ull;
    std::uint64_t h = (std::uint64_t)s.size() * spread;
    for (unsigned char c : s) {
        h = (h ^ (std::uint64_t)c) * spread;
        h = h ^ (h >> 27);
    }
    return HashU64(h);
}
/// x.Hash() of a value of the typed number model, as natively; false for a value that has no Hash here.
template <class V> bool NumberOrTextHash(const V& v, std::uint64_t& h) {
    if constexpr (HasInt<V>::value) {
        if (const auto* i = v.IntValuePtr()) { h = HashU64((std::uint64_t)i->v); return true; }
        if (const auto* r = v.RealPtr()) {
            const double d = r->v + 0.0;   // 0.0 and -0.0 alike
            if (r->kind == RealKind::F32) {
                const float f = (float)d;
                std::uint32_t bits = 0;
                std::memcpy(&bits, &f, 4);
                h = HashU64(bits);
            } else {
                std::uint64_t bits = 0;
                std::memcpy(&bits, &d, 8);
                h = HashU64(bits);
            }
            return true;
        }
    }
    if (v.IsBool()) { h = HashU64(v.AsBool() ? 1 : 0); return true; }
    if (v.IsString()) { h = MixedTextHash(v.AsString()); return true; }
    return false;
}

/// One character of UTF-8 text from byte i: its code point in `cp` and the bytes it takes (0 at the end). Unicode's
/// well-formed sequences (Table 3-7: after E0 the second byte is A0..BF, after ED 80..9F, after F0 90..BF, after F4
/// 80..8F); a broken sequence is one U+FFFD over its longest valid start (1 to 3 bytes), as okay.core's Utf8Decode
/// reads it natively (`foreach` over text, text.Chars; design note 222).
inline std::size_t ReadUtf8Char(const std::string& s, std::size_t i, std::uint32_t& cp) {
    if (i >= s.size()) { cp = 0; return 0; }
    const std::uint32_t b0 = (unsigned char)s[i];
    if (b0 < 0x80) { cp = b0; return 1; }
    cp = 0xFFFD;
    if (b0 < 0xC2 || b0 > 0xF4) return 1;
    const std::size_t left = s.size() - i;
    if (left < 2) return 1;
    const std::uint32_t b1 = (unsigned char)s[i + 1];
    const std::uint32_t lo = b0 == 0xE0 ? 0xA0 : b0 == 0xF0 ? 0x90 : 0x80;
    const std::uint32_t hi = b0 == 0xED ? 0x9F : b0 == 0xF4 ? 0x8F : 0xBF;
    if (b1 < lo || b1 > hi) return 1;
    if (b0 < 0xE0) { cp = ((b0 & 31) << 6) | (b1 & 63); return 2; }
    if (left < 3) return 2;
    const std::uint32_t b2 = (unsigned char)s[i + 2];
    if ((b2 & 0xC0) != 0x80) return 2;
    if (b0 < 0xF0) { cp = ((b0 & 15) << 12) | ((b1 & 63) << 6) | (b2 & 63); return 3; }
    if (left < 4) return 3;
    const std::uint32_t b3 = (unsigned char)s[i + 3];
    if ((b3 & 0xC0) != 0x80) return 3;
    cp = ((b0 & 7) << 18) | ((b1 & 63) << 12) | ((b2 & 63) << 6) | (b3 & 63);
    return 4;
}
/// Bytes from..to of the text, as natively: a range outside it stops the program ("slice range out of bounds"), and
/// with `boundary` (a slice `s[a..b]`, `s.Slice(a, b)`; not ByteRange) one that starts or ends inside a character does
/// too (design notes 221, 223).
inline std::string TextSlice(const std::string& str, long long from, long long to, bool boundary) {
    const std::string range = "(range " + std::to_string(from) + ".." + std::to_string(to) + ", length " +
                              std::to_string(str.size()) + ")";
    if (from < 0 || to < from || to > (long long)str.size()) throw PanicError("slice range out of bounds " + range, 0);
    auto inside = [&](long long at) { return at < (long long)str.size() && ((unsigned char)str[(std::size_t)at] & 0xC0) == 0x80; };
    if (boundary && (inside(from) || inside(to))) throw PanicError("string slice not on a character boundary " + range, 0);
    return str.substr((std::size_t)from, (std::size_t)(to - from));
}
/// Whether the text is UTF-8: every character reads whole (a U+FFFD only where it is written, EF BF BD).
inline bool ValidUtf8Text(const std::string& s) {
    std::uint32_t cp = 0;
    for (std::size_t i = 0, n = 0; (n = ReadUtf8Char(s, i, cp)) != 0; i += n)
        if (cp == 0xFFFD && !(n == 3 && (unsigned char)s[i] == 0xEF)) return false;
    return true;
}
/// The characters of UTF-8 text as `char` values of the typed number model, read by ReadUtf8Char.
template <class V> V Utf8Chars(const std::string& s) {
    V out = V::MakeArray();
    if constexpr (HasInt<V>::value) {
        std::uint32_t cp = 0;
        for (std::size_t i = 0, n = 0; (n = ReadUtf8Char(s, i, cp)) != 0; i += n) out.AsArray()->push_back(V::Int(cp, IntKind::Char));
    }
    return out;
}

/// The code points of UTF-8 text; a byte that does not start a valid sequence reads as U+FFFD.
inline std::vector<std::uint32_t> Utf8Decode(const std::string& s) {
    std::vector<std::uint32_t> out;
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        std::uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
        bool ok = len > 0 && i + (std::size_t)len <= s.size();
        for (int k = 1; ok && k < len; ++k) {
            const unsigned char cc = (unsigned char)s[i + (std::size_t)k];
            if ((cc >> 6) != 2) ok = false;
            else cp = (cp << 6) | (cc & 0x3F);
        }
        if (ok && ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
                   (cp >= 0xD800 && cp <= 0xDFFF)))
            ok = false;   // overlong forms and surrogates are not characters
        if (!ok) { out.push_back(0xFFFD); ++i; continue; }
        out.push_back(cp);
        i += (std::size_t)len;
    }
    return out;
}
/// The code point of text that is one character: one byte (its value, as before UTF-8 characters) or one whole UTF-8
/// sequence; -1 for any other text. `(int)c` of a char uses it.
inline long CharCode(const std::string& s) {
    if (s.size() == 1) return (unsigned char)s[0];
    if (s.size() < 2 || s.size() > 4) return -1;
    const std::vector<std::uint32_t> cps = Utf8Decode(s);
    if (cps.size() != 1 || (cps[0] == 0xFFFD && s != "\xEF\xBF\xBD")) return -1;
    return (long)cps[0];
}

/// RFC 4648 Base64 of the bytes: section 4's alphabet with '=' padding by default, section 5's URL-safe alphabet with
/// `url`, and section 3.2's text without '=' when `pad` is false (okay.base64's EncodeText, design note 228).
/// The 64 characters of the standard or (`url`) URL-safe alphabet, in value order (okay.base64's Chars).
inline const char* Base64Chars(bool url) {
    return url ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_" : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";   // dup-allow: okayscript_lang may not depend on the engine (okayscript_no_engine), so it cannot use the engine's copy
}
inline std::string Base64Encode(const std::string& in, bool url = false, bool pad = true) {
    const char* t = Base64Chars(url);
    std::string out;
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const std::uint32_t n = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8) | (unsigned char)in[i + 2];
        out += t[(n >> 18) & 63]; out += t[(n >> 12) & 63]; out += t[(n >> 6) & 63]; out += t[n & 63];
    }
    if (i + 1 == in.size()) {
        const std::uint32_t n = (unsigned char)in[i] << 16;
        out += t[(n >> 18) & 63]; out += t[(n >> 12) & 63];
        if (pad) out += "==";
    } else if (i + 2 == in.size()) {
        const std::uint32_t n = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8);
        out += t[(n >> 18) & 63]; out += t[(n >> 12) & 63]; out += t[(n >> 6) & 63];
        if (pad) out += '=';
    }
    return out;
}
/// The value 0..63 of a character in the standard or (`url`) URL-safe alphabet, or -1 (okay.base64's Value).
inline int Base64Value(unsigned char c, bool url) {
    if (c >= 'A' && c <= 'Z') return c - 'A';   // dup-allow: okayscript_lang may not depend on the engine (okayscript_no_engine), so it cannot use the engine's copy
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == (url ? '-' : '+')) return 62;
    if (c == (url ? '_' : '/')) return 63;
    return -1;
}
/// okay.base64's strict DecodeText: with `pad`, DecodePadded's rules (only alphabet characters, then at most two '=' at
/// the very end, a length that is a multiple of 4); without, DecodeUnpadded's (no '=', a length that is not 1 more
/// than a multiple of 4, the unused low bits of the last character zero). False on broken text.
inline bool Base64DecodeStrict(const std::string& in, std::string& out, bool url, bool pad) {
    out.clear();
    std::uint32_t acc = 0;
    if (pad) {
        int have = 0, eq = 0;
        for (unsigned char c : in) {
            int v = 0;
            if (c == '=') { if (++eq > 2) return false; }
            else if ((v = Base64Value(c, url)) < 0 || eq != 0) return false;
            acc = (acc << 6) | (std::uint32_t)v;
            if (++have == 4) {
                out += (char)((acc >> 16) & 255);
                if (eq < 2) out += (char)((acc >> 8) & 255);
                if (eq < 1) out += (char)(acc & 255);
                have = 0;
                acc = 0;
            }
        }
        return have == 0 && in.size() % 4 == 0;
    }
    if (in.size() % 4 == 1) return false;
    unsigned bits = 0;
    for (unsigned char c : in) {
        const int v = Base64Value(c, url);
        if (v < 0) return false;
        acc = (acc << 6) | (std::uint32_t)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out += (char)((acc >> bits) & 255); }
    }
    return (acc & ((1u << bits) - 1)) == 0;
}
/// False when `in` is not base64 (spaces and line breaks are skipped).
inline bool Base64Decode(const std::string& in, std::string& out) {
    auto val = [](char c) -> int {   // either alphabet (RFC 4648 sections 4 and 5)
        const int v = Base64Value((unsigned char)c, false);
        return v >= 0 ? v : Base64Value((unsigned char)c, true);
    };
    out.clear();
    std::uint32_t acc = 0;
    int bits = 0, pad = 0;
    for (char c : in) {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        if (c == '=') { ++pad; continue; }
        const int v = val(c);
        if (v < 0 || pad) return false;
        acc = (acc << 6) | (std::uint32_t)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out += (char)((acc >> bits) & 0xFF); }
    }
    return pad <= 2;
}

inline std::string HexEncode(const std::string& in) {
    static const char* d = "0123456789abcdef";
    std::string out;
    for (unsigned char c : in) { out += d[c >> 4]; out += d[c & 15]; }
    return out;
}
inline int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
/// False when `in` is not hex pairs.
inline bool HexDecode(const std::string& in, std::string& out) {
    out.clear();
    if (in.size() % 2) return false;
    for (std::size_t i = 0; i < in.size(); i += 2) {
        const int a = HexDigit(in[i]), b = HexDigit(in[i + 1]);
        if (a < 0 || b < 0) return false;
        out += (char)(a * 16 + b);
    }
    return true;
}
/// Percent-encoding: letters, digits and - . _ ~ stay; every other byte is %XX.
inline std::string UrlEncode(const std::string& in) {
    static const char* d = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : in) {
        if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') out += (char)c;
        else { out += '%'; out += d[c >> 4]; out += d[c & 15]; }
    }
    return out;
}
/// %XX back to its byte, and '+' to a space (form encoding); a '%' not followed by two hex digits stays.
inline std::string UrlDecode(const std::string& in) {
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            const int a = HexDigit(in[i + 1]), b = HexDigit(in[i + 2]);
            if (a >= 0 && b >= 0) { out += (char)(a * 16 + b); i += 2; continue; }
        }
        out += in[i] == '+' ? ' ' : in[i];
    }
    return out;
}

} // namespace detail
} // namespace okayscript
