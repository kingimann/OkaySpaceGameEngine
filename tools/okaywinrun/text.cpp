// UTF-16 and UTF-8 conversion (text.hpp says what it follows).
#include "text.hpp"

namespace okaywinrun {
namespace {

void PutUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

constexpr uint32_t kReplacement = 0xFFFD;

}  // namespace

std::string Utf16ToUtf8(const char16_t* s, long count) {
    std::string out;
    if (!s) return out;
    for (long i = 0; count < 0 ? s[i] != 0 : i < count; ++i) {
        uint32_t u = s[i];
        if (u >= 0xD800 && u <= 0xDBFF) {  // a high surrogate: needs a low one next
            const bool more = count < 0 ? s[i + 1] != 0 : i + 1 < count;
            const uint32_t lo = more ? s[i + 1] : 0;
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            } else {
                u = kReplacement;
            }
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            u = kReplacement;
        }
        PutUtf8(out, u);
    }
    return out;
}

std::u16string Utf8ToUtf16(const std::string& s) {
    std::u16string out;
    for (size_t i = 0; i < s.size();) {
        const uint8_t b = static_cast<uint8_t>(s[i]);
        uint32_t cp = kReplacement;
        size_t len = 1;
        if (b < 0x80) { cp = b; }
        else if ((b & 0xE0) == 0xC0) { len = 2; cp = b & 0x1F; }
        else if ((b & 0xF0) == 0xE0) { len = 3; cp = b & 0x0F; }
        else if ((b & 0xF8) == 0xF0) { len = 4; cp = b & 0x07; }
        else { len = 0; }
        if (len == 0 || i + len > s.size()) {
            cp = kReplacement;
            len = 1;
        } else {
            for (size_t k = 1; k < len; ++k) {
                const uint8_t c = static_cast<uint8_t>(s[i + k]);
                if ((c & 0xC0) != 0x80) { cp = kReplacement; len = k; break; }
                cp = (cp << 6) | (c & 0x3F);
            }
            // Overlong forms, surrogates and values past U+10FFFF are not valid UTF-8.
            const uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
            if (cp != kReplacement && (len > 4 || cp < least[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))) cp = kReplacement;
        }
        if (cp >= 0x10000) {
            out += static_cast<char16_t>(0xD800 + ((cp - 0x10000) >> 10));
            out += static_cast<char16_t>(0xDC00 + ((cp - 0x10000) & 0x3FF));
        } else {
            out += static_cast<char16_t>(cp);
        }
        i += len;
    }
    return out;
}

}  // namespace okaywinrun
