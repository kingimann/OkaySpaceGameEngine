// OkayLive text helpers (okay/Stream/StreamText.hpp). Written for this engine from RFC 3629 (UTF-8, walked with the
// engine's okay/Core/Utf8.hpp) and the Unicode code charts for Latin-1, Greek, Cyrillic and the full-width forms.
#include "okay/Stream/StreamText.hpp"
#include "okay/Core/Utf8.hpp"

namespace okay::stream {

namespace {
bool Blank(char32_t cp) {
    return cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F) ||   // C0, DEL, C1
           (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069);   // bidi overrides and isolates
}
} // namespace

std::string SanitizeText(std::string_view in, std::size_t maxBytes) {
    std::string out;
    out.reserve(in.size() < maxBytes ? in.size() : maxBytes);
    const char* p = in.data();
    const char* end = p + in.size();
    while (p < end) {
        char32_t cp = utf8::Next(p, end);
        if (Blank(cp)) cp = U' ';
        const std::size_t before = out.size();
        utf8::Append(out, cp);
        if (out.size() > maxBytes) { out.resize(before); break; }
    }
    return out;
}

std::string SafeDisplayName(std::string_view in, std::size_t maxCodePoints) {
    std::string s = SanitizeText(in, in.size() * 3 + 3);   // U+FFFD is 3 bytes: room for every byte becoming one
    std::size_t a = 0, b = s.size();
    while (a < b && s[a] == ' ') ++a;
    while (b > a && s[b - 1] == ' ') --b;
    s = utf8::Truncate(s.substr(a, b - a), maxCodePoints);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s.empty() ? std::string("viewer") : s;
}

char32_t FoldCodePoint(char32_t cp) {
    if (cp >= U'A' && cp <= U'Z') return cp + 0x20;
    if (cp < 0x80) return cp;
    if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 0x20;            // Latin-1 capitals (not the times sign)
    if (cp >= 0x391 && cp <= 0x3A9 && cp != 0x3A2) return cp + 0x20;         // Greek capitals
    if (cp >= 0x410 && cp <= 0x42F) return cp + 0x20;                        // Cyrillic А..Я
    if (cp >= 0x400 && cp <= 0x40F) return cp + 0x50;                        // Cyrillic Ѐ..Џ
    if (cp >= 0xFF01 && cp <= 0xFF5E) return FoldCodePoint(cp - 0xFF01 + 0x21);   // full-width ASCII
    return cp;
}

std::string FoldCase(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    const char* p = in.data();
    const char* end = p + in.size();
    while (p < end) {
        const unsigned char c = (unsigned char)*p;
        if (c < 0x80) { out += (c >= 'A' && c <= 'Z') ? (char)(c + 0x20) : (char)c; ++p; continue; }
        utf8::Append(out, FoldCodePoint(utf8::Next(p, end)));
    }
    return out;
}

} // namespace okay::stream
