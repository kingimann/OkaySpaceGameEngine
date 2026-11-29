// okay-winrun's code pages (codepage.hpp says what they are written from).
#include "codepage.hpp"

#include "text.hpp"

namespace okaywinrun {
namespace {

// Unicode values of bytes 0x80..0x9F in code page 1252; the five bytes the code page leaves out map to the C1 control
// of the same number, as Windows' table does. 0xA0..0xFF are the same as Unicode.
const char16_t k1252High[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};
// Unicode values of bytes 0x80..0xFF in code page 437.
const char16_t k437High[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0,
};

// One byte of a single-byte code page as Unicode.
char16_t SingleByte(uint32_t cp, unsigned char b) {
    if (b < 0x80) return b;
    if (cp == 437) return k437High[b - 0x80];
    if (cp == 1252 && b < 0xA0) return k1252High[b - 0x80];
    return b;  // 1252's upper half, and ISO 8859-1 (28591)
}

}  // namespace

size_t WideLength(const char16_t* s) {
    size_t n = 0;
    if (s) while (s[n]) ++n;
    return n;
}

std::u16string WideString(const char16_t* s) { return s ? std::u16string(s, WideLength(s)) : std::u16string(); }

uint32_t ResolveCodePage(uint32_t cp) {
    if (cp == kCpAcp || cp == kCpThreadAcp) return kAnsiCodePage;
    if (cp == kCpOemcp) return kOemCodePage;
    if (cp == 1252 || cp == 437 || cp == 28591 || cp == 20127 || cp == kCpUtf8) return cp;
    return 0;
}

bool DecodeBytes(uint32_t cp, const char* s, size_t n, std::u16string& out, bool strict) {
    cp = ResolveCodePage(cp);
    if (cp == 0) return false;
    const auto* b = reinterpret_cast<const unsigned char*>(s);
    if (cp != kCpUtf8) {
        for (size_t i = 0; i < n; ++i) {
            if (cp == 20127 && b[i] >= 0x80) { if (strict) return false; out += u'?'; continue; }
            out += SingleByte(cp, b[i]);
        }
        return true;
    }
    const std::string bytes(s, n);
    const std::u16string w = Utf8ToUtf16(bytes);
    if (strict && w.find(static_cast<char16_t>(0xFFFD)) != std::u16string::npos && Utf16ToUtf8(w.data(), static_cast<long>(w.size())) != bytes)
        return false;
    out += w;
    return true;
}

bool EncodeWide(uint32_t cp, const char16_t* s, size_t n, std::string& out, const char* defaultChar, bool* usedDefault) {
    cp = ResolveCodePage(cp);
    if (cp == 0) return false;
    if (cp == kCpUtf8) {
        out += Utf16ToUtf8(s, static_cast<long>(n));
        return true;
    }
    for (size_t i = 0; i < n; ++i) {
        const char16_t c = s[i];
        int byte = -1;
        if (c < 0x80) byte = c;
        else if (cp != 20127) {
            for (int b = 0x80; b < 0x100 && byte < 0; ++b)
                if (SingleByte(cp, static_cast<unsigned char>(b)) == c) byte = b;
        }
        if (byte < 0) {
            out += defaultChar && *defaultChar ? *defaultChar : '?';
            if (usedDefault) *usedDefault = true;
        } else {
            out += static_cast<char>(byte);
        }
    }
    return true;
}

}  // namespace okaywinrun
