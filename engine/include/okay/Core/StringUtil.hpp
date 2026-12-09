#pragma once
// The engine's one place for small text helpers (CLAUDE.md rule 19c, docs/engine/shared_code.md "string helpers").
// Add to this file instead of writing another Trim/Lower/Split next to your code. Header-only, std only.
// Written from scratch for this engine.
#include <string>
#include <string_view>
#include <vector>

namespace okay::str {

// ASCII-only lowercase: bytes 'A'..'Z' become 'a'..'z', every other byte (UTF-8 included) is left as it is.
// Locale-independent, unlike std::tolower with a non-"C" locale.
/// The extension of a file name, the way std::filesystem::path::extension reads a POSIX path: the last part after a '/'
/// (and after a '\\' too when `backslashSplits`), from its last '.' unless that '.' starts the part; "." and ".." have none.
/// Plain bytes, so it gives the same answer on every platform and never throws on text that is not UTF-8 (building a
/// std::filesystem::path from such text throws on Windows).
inline std::string_view NameExtension(std::string_view name, bool backslashSplits = false) {
    std::size_t start = 0;
    for (std::size_t i = name.size(); i > 0; --i)
        if (name[i - 1] == '/' || (backslashSplits && name[i - 1] == '\\')) { start = i; break; }
    const std::string_view part = name.substr(start);
    if (part == "." || part == "..") return {};
    const std::size_t dot = part.rfind('.');
    if (dot == std::string_view::npos || dot == 0) return {};
    return part.substr(dot);
}

inline std::string LowerAscii(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// ASCII-only uppercase: bytes 'a'..'z' become 'A'..'Z', every other byte is left as it is (the DOM's tagName).
inline std::string UpperAscii(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}

// Text for an XML attribute or element: & < > " ' as entities, the control characters XML 1.0 does not allow (everything
// below 0x20 but tab, newline and carriage return) dropped, every other byte as it is. The one copy for the manifests and
// property lists the platform code writes (the Xbox AppxManifest, Android's AndroidManifest.xml, the iOS Info.plist).
// Written from the XML 1.0 specification (section 2.2 Characters, 2.4 Character Data).
inline std::string XmlEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            case '\'': o += "&apos;"; break;
            default:
                if ((unsigned char)c < 0x20 && c != '\t' && c != '\n' && c != '\r') break;   // not allowed in XML 1.0
                o += c;
        }
    }
    return o;
}

// One byte of LowerAscii (for readers that fold as they scan).
inline char LowerAsciiChar(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

// ASCII-only case-blind compare: "Jump" equals "jUMP" (no copy, no allocation).
inline bool EqualsNoCaseAscii(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

// `s` without the spaces, tabs, carriage returns and newlines at its two ends (ASCII whitespace only).
inline std::string Trim(const std::string& s) {
    std::size_t b = 0, e = s.size();
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; };
    while (b < e && space(s[b])) ++b;
    while (e > b && space(s[e - 1])) --e;
    return s.substr(b, e - b);
}

// `s` without the spaces and tabs at its start (a view into `s`, no copy): Markdown and other indented text.
inline std::string_view SkipSpacesTabs(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    return s;
}

// Calls `fn(key, value)` for each `key=value` line of `text` (split at the first '='; a line ending "\r\n" loses its
// '\r'; lines with no '=' are skipped). Simple settings files: `ForEachKeyValueLine(text, [&](auto& k, auto& v) {...});`
template <class Fn>
inline void ForEachKeyValueLine(const std::string& text, Fn&& fn) {
    std::size_t s = 0;
    while (s < text.size()) {
        std::size_t e = text.find('\n', s);
        if (e == std::string::npos) e = text.size();
        std::size_t end = e;
        if (end > s && text[end - 1] == '\r') --end;
        const std::size_t eq = text.find('=', s);
        if (eq != std::string::npos && eq < end) fn(text.substr(s, eq - s), text.substr(eq + 1, end - eq - 1));
        s = e + 1;
    }
}

// `s` cut at every `sep`, each piece trimmed (Trim), the empty pieces left out: "a, b,,c " -> {"a", "b", "c"}.
inline std::vector<std::string> SplitTrimmed(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::size_t a = 0;
    while (a <= s.size()) {
        std::size_t b = s.find(sep, a);
        if (b == std::string::npos) b = s.size();
        std::string piece = Trim(s.substr(a, b - a));
        if (!piece.empty()) out.push_back(std::move(piece));
        a = b + 1;
    }
    return out;
}

// `s` cut at every `sep`, every piece kept as it is (empty ones too): "a\t\tb" -> {"a", "", "b"}; "" -> {""}. For lines of
// fields where an empty field means something (the notification feed's and the download queue's files).
inline std::vector<std::string> SplitExact(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::size_t a = 0;
    for (std::size_t i = 0; i <= s.size(); ++i)
        if (i == s.size() || s[i] == sep) { out.push_back(s.substr(a, i - a)); a = i + 1; }
    return out;
}

// The value of one hexadecimal digit (0-9, a-f, A-F), or -1 for any other character.
inline int HexDigitValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace okay::str
