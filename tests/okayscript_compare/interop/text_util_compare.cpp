// A comparative port (docs/scripting/okayscript_systems_design.md section 86): the engine's small text helpers
// (engine/include/okay/Core/StringUtil.hpp okay::str, PathSafety.hpp okay::pathsafety::Check and Describe, and
// StringId.hpp/StringId.cpp StringId::HashOf and the "#hex" name of an id that was never interned) against their
// OkayScript port (okayscript/engine/core/text_util.okay, through the export list in text_util_c.okay). Inputs:
// generated texts (random bytes, and texts made of the characters each helper treats specially), every byte for the
// one-character helpers, and repository files (the documents, sources and pages named below, cut into lines and
// words, and the relative paths of the files under a few folders). The same bytes, lengths and answers on every input.
// With OKAY_INTEROP_TIMING=1 it also times both. Our own code.
#include "c_abi.hpp"
#include "okay/Core/PathSafety.hpp"
#include "okay/Core/StringId.hpp"
#include "okay/Core/StringUtil.hpp"

// StringId::Name lives in the engine's StringId.cpp; it is compiled into this program (the table stays empty, so every
// id is "never interned" and Name gives the "#hex" form the port writes).
#include "../../../engine/src/Core/StringId.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_textutil_lower(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_textutil_upper(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_textutil_xml_escape(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint8_t okay_textutil_lower_char(uint8_t c);
OKAY_C bool okay_textutil_equals_nocase(const uint8_t* a, uint64_t na, const uint8_t* b, uint64_t nb);
OKAY_C uint64_t okay_textutil_trim(const uint8_t* p, uint64_t n, uint64_t* start);
OKAY_C uint64_t okay_textutil_skip_spaces_tabs(const uint8_t* p, uint64_t n);
OKAY_C uint64_t okay_textutil_split_trimmed(const uint8_t* p, uint64_t n, uint8_t sep, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_textutil_split_exact(const uint8_t* p, uint64_t n, uint8_t sep, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_textutil_key_value_lines(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C int32_t okay_textutil_hex_digit(uint8_t c);
OKAY_C int32_t okay_textutil_path_check(const uint8_t* p, uint64_t n, int32_t mode);
OKAY_C uint64_t okay_textutil_path_describe(int32_t why, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_textutil_sid_hash(const uint8_t* p, uint64_t n);
OKAY_C uint64_t okay_textutil_sid_unknown_name(uint64_t id, uint8_t* out, uint64_t room);
}

namespace {

namespace ps = okay::pathsafety;
InputRandom rnd(0x9E3779B97F4A7C15ULL);

const uint8_t* P(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

// A text the port writes into a buffer: first with little room (so the "too small, ask again" answer is used too),
// then with the whole length it reported.
template <class F>
std::string Written(F f) {
    std::string out(16, '\0');
    uint64_t n = f(reinterpret_cast<uint8_t*>(&out[0]), out.size());
    if (n > out.size()) {
        std::string first = out;
        out.assign(size_t(n), '\0');
        uint64_t again = f(reinterpret_cast<uint8_t*>(&out[0]), out.size());
        if (again != n || out.compare(0, first.size(), first) != 0) return "<the two calls differ>";
    }
    out.resize(size_t(n));
    return out;
}

// The pieces of a list the port wrote: each a 4-byte little-endian length and then its bytes.
std::vector<std::string> Pieces(const std::string& all) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i + 4 <= all.size()) {
        uint32_t n = uint32_t(uint8_t(all[i])) | uint32_t(uint8_t(all[i + 1])) << 8 | uint32_t(uint8_t(all[i + 2])) << 16 |
                     uint32_t(uint8_t(all[i + 3])) << 24;
        i += 4;
        if (i + n > all.size()) { out.push_back("<cut short>"); return out; }
        out.push_back(all.substr(i, n));
        i += n;
    }
    if (i != all.size()) out.push_back("<bytes left over>");
    return out;
}

// Prints the first 10 differences of any kind.
bool Same(bool same, const char* what, const std::string& input) {
    static int shown = 0;
    if (!same && shown++ < 10) {
        std::string s = input.substr(0, 60);
        for (auto& c : s) if (uint8_t(c) < 0x20 || uint8_t(c) >= 0x7f) c = '?';
        std::printf("  %s differs on \"%s\" (%zu bytes)\n", what, s.c_str(), input.size());
    }
    return same;
}

// All the helpers on one text; the number of differences (0 or more).
int CheckText(const std::string& s) {
    int bad = 0;
    bad += !Same(Written([&](uint8_t* o, uint64_t r) { return okay_textutil_lower(P(s), s.size(), o, r); }) ==
                     okay::str::LowerAscii(s), "LowerAscii", s);
    bad += !Same(Written([&](uint8_t* o, uint64_t r) { return okay_textutil_upper(P(s), s.size(), o, r); }) ==
                     okay::str::UpperAscii(s), "UpperAscii", s);
    bad += !Same(Written([&](uint8_t* o, uint64_t r) { return okay_textutil_xml_escape(P(s), s.size(), o, r); }) ==
                     okay::str::XmlEscape(s), "XmlEscape", s);
    uint64_t start = 99;
    uint64_t len = okay_textutil_trim(P(s), s.size(), &start);
    bad += !Same(start <= s.size() && len <= s.size() - start && s.substr(size_t(start), size_t(len)) == okay::str::Trim(s),
                 "Trim", s);
    bad += !Same(okay_textutil_skip_spaces_tabs(P(s), s.size()) == s.size() - okay::str::SkipSpacesTabs(s).size(),
                 "SkipSpacesTabs", s);
    for (char sep : {',', ' ', '\n', '=', '\t'}) {
        bad += !Same(Pieces(Written([&](uint8_t* o, uint64_t r) { return okay_textutil_split_trimmed(P(s), s.size(), uint8_t(sep), o, r); })) ==
                         okay::str::SplitTrimmed(s, sep), "SplitTrimmed", s);
        bad += !Same(Pieces(Written([&](uint8_t* o, uint64_t r) { return okay_textutil_split_exact(P(s), s.size(), uint8_t(sep), o, r); })) ==
                         okay::str::SplitExact(s, sep), "SplitExact", s);
    }
    std::vector<std::string> kv;
    okay::str::ForEachKeyValueLine(s, [&](const std::string& k, const std::string& v) { kv.push_back(k); kv.push_back(v); });
    bad += !Same(Pieces(Written([&](uint8_t* o, uint64_t r) { return okay_textutil_key_value_lines(P(s), s.size(), o, r); })) == kv,
                 "ForEachKeyValueLine", s);
    for (int mode = 0; mode < 3; ++mode)
        bad += !Same(okay_textutil_path_check(P(s), s.size(), mode) == int32_t(ps::Check(s, ps::Mode(mode))), "pathsafety::Check", s);
    bad += !Same(okay_textutil_sid_hash(P(s), s.size()) == okay::StringId::HashOf(s), "StringId::HashOf", s);
    return bad;
}

// Two texts compared without case.
int CheckPair(const std::string& a, const std::string& b) {
    return !Same(okay_textutil_equals_nocase(P(a), a.size(), P(b), b.size()) == okay::str::EqualsNoCaseAscii(a, b),
                 "EqualsNoCaseAscii", a + " | " + b);
}

std::string RandomText(const char* chars, size_t nchars, uint32_t maxLen) {
    std::string t;
    for (uint32_t i = 0, n = rnd.Below(maxLen + 1); i < n; ++i)
        t += rnd.Below(8) == 0 ? char(rnd.Next() >> 56) : chars[rnd.Below(uint32_t(nchars))];
    return t;
}

// A path-like name: parts from a list of hard cases joined by '/' or '\'.
std::string PathText() {
    static const char* kParts[] = {"a", "save", "..", ".", "", "con", "CON.txt", "nul ", "com1", "COM9.log", "lpt0", "lpt5",
                                   "conin$", "CONOUT$.x", "aux.", "prn  .txt", "dir.", "x ", "c:", "file:stream", "a<b",
                                   "q?", "star*", "pipe|", "quote\"", "tab\t", "del\x7f", "nul\x01", "ok_name.png",
                                   "Levels", "Ünïcode", " lead", "com10", "lpt", "con.", "..."};
    std::string t;
    if (rnd.Below(10) == 0) t += rnd.Below(2) ? '/' : '\\';
    for (uint32_t i = 0, n = 1 + rnd.Below(5); i < n; ++i) {
        if (i) t += rnd.Below(3) ? '/' : '\\';
        t += kParts[rnd.Below(sizeof kParts / sizeof kParts[0])];
    }
    if (rnd.Below(40) == 0) t.append(230 + rnd.Below(20), 'x');  // near and over the 240-byte limit
    if (rnd.Below(50) == 0) t.insert(t.begin() + rnd.Below(uint32_t(t.size() + 1)), '\0');
    return t;
}

// The case of some letters flipped, and sometimes one character changed or one added.
std::string Varied(std::string t) {
    for (auto& c : t)
        if (rnd.Below(3) == 0 && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) c = char(c ^ 0x20);
    uint32_t k = rnd.Below(6);
    if (k == 0 && !t.empty()) t[rnd.Below(uint32_t(t.size()))] = char(rnd.Next() >> 56);
    if (k == 1) t += 'x';
    if (k == 2 && !t.empty()) t[rnd.Below(uint32_t(t.size()))] ^= 0x20;  // '@' and '`', '[' and '{' are not one letter
    return t;
}

// The repository files read as inputs: documents, sources, settings-like text and HTML pages.
const char* kRepoFiles[] = {
    "CMakeLists.txt", "ROADMAP.md", "dist/CHANGELOG.txt", "docs/status/okayscript_migration.md", "docs/try_it.md",
    "engine/include/okay/Core/StringUtil.hpp", "engine/include/okay/Core/PathSafety.hpp",
    "engine/include/okay/Core/CssColor.hpp", "okayscript/okay/collections.okay", "okayscript/okay/text.okay",
    "tests/data/browser_pages/settings.html", "tests/data/browser_pages/data_table.html",
    "tests/data/browser_pages/legacy_charset.html", "scripts/build-windows-dist.sh", ".gitignore",
};

}  // namespace

int main() {
    okay::StringId::ClearTable();
    // Every byte: the one-character helpers.
    {
        int bad = 0;
        for (int c = 0; c < 256; ++c) {
            bad += !SameIntShown(okay_textutil_lower_char(uint8_t(c)), uint8_t(okay::str::LowerAsciiChar(char(c))), "LowerAsciiChar", c);
            bad += !SameIntShown(okay_textutil_hex_digit(uint8_t(c)), okay::str::HexDigitValue(char(c)), "HexDigitValue", c);
        }
        ReportCount("every byte", 256, bad);
    }
    {
        int bad = 0;
        for (int w = 0; w <= int(ps::Why::DeviceName); ++w)
            bad += !Same(Written([&](uint8_t* o, uint64_t r) { return okay_textutil_path_describe(w, o, r); }) ==
                             ps::Describe(ps::Why(w)), "pathsafety::Describe", std::to_string(w));
        ReportCount("path answers described", int(ps::Why::DeviceName) + 1, bad);
    }
    const int kCount = 20000;
    {
        static const char kChars[] = "aZ09 \t\r\n\v\f,=<>&\"'#;:/\\.-_xX";
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += CheckText(RandomText(kChars, sizeof kChars - 1, 80)) != 0;
        ReportCount("generated texts", kCount, bad);
    }
    {
        // Settings-like text: lines of key=value with spaces, empty lines, lines without '=', "\r\n" and a last line
        // with no newline.
        int bad = 0;
        static const char kChars[] = "key=value \t\r\n==ab";
        for (int i = 0; i < kCount; ++i) bad += CheckText(RandomText(kChars, sizeof kChars - 1, 120)) != 0;
        ReportCount("generated settings text", kCount, bad);
    }
    {
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += CheckText(PathText()) != 0;
        ReportCount("generated paths", kCount, bad);
    }
    {
        int bad = 0;
        static const char kChars[] = "abcXYZ@[`{09 ";
        for (int i = 0; i < kCount; ++i) {
            std::string a = RandomText(kChars, sizeof kChars - 1, 20);
            bad += CheckPair(a, Varied(a));
        }
        ReportCount("generated pairs", kCount, bad);
    }
    {
        int bad = 0;
        for (int i = 0; i < kCount; ++i) {
            uint64_t id = rnd.Below(4) == 0 ? uint64_t(rnd.Below(300)) : rnd.Next();
            std::string want = okay::StringId::FromValue(id).Name();
            bad += !Same(Written([&](uint8_t* o, uint64_t r) { return okay_textutil_sid_unknown_name(id, o, r); }) == want,
                         "StringId::Name of an unknown id", want);
        }
        ReportCount("unknown ids named", kCount, bad);
    }

    if (!RepoHere()) RepoNotHere();
    else {
        // Repository inputs: each file whole, each of its lines and each of its words; pairs of lines.
        {
            long long compared = 0, bad = 0, files = 0;
            for (const char* rel : kRepoFiles) {
                std::string text;
                if (!ReadRepoFile(rel, text)) { std::printf("  cannot read %s\n", rel); ++bad; continue; }
                ++files;
                bad += CheckText(text) != 0;
                ++compared;
                std::vector<std::string> lines = okay::str::SplitExact(text, '\n');
                for (size_t i = 0; i < lines.size(); ++i) {
                    bad += CheckText(lines[i]) != 0;
                    bad += CheckPair(lines[i], okay::str::UpperAscii(lines[i]));
                    if (i + 1 < lines.size()) bad += CheckPair(lines[i], lines[i + 1]);
                    compared += 1;
                    for (const std::string& w : okay::str::SplitTrimmed(lines[i], ' ')) { bad += CheckText(w) != 0; ++compared; }
                }
            }
            ReportRepo("repository files, lines and words", compared, bad, 10000);
            std::printf("  (%lld of %zu files read)\n", files, sizeof kRepoFiles / sizeof kRepoFiles[0]);
        }
        {
            // The relative paths of the files under these folders, as written with '/' and with '\'.
            long long compared = 0, bad = 0;
            namespace fs = std::filesystem;
            for (const char* dir : {"docs", "engine/include", "okayscript/okay", "examples", "tests/data"}) {
                std::error_code ec;
                for (fs::recursive_directory_iterator it(fs::path(RepoRoot()) / dir, ec), end; !ec && it != end; it.increment(ec)) {
                    std::string rel = fs::relative(it->path(), RepoRoot(), ec).generic_string();
                    if (ec) break;
                    std::string back = rel;
                    for (auto& c : back) if (c == '/') c = '\\';
                    bad += CheckText(rel) != 0;
                    bad += CheckText(back) != 0;
                    compared += 2;
                }
            }
            ReportRepo("repository paths", compared, bad, 1000);
        }
    }

    if (TimingWanted()) {
        std::string text;
        ReadRepoFile("docs/try_it.md", text);
        volatile uint64_t sink = 0;
        std::string buf(text.size() * 6 + 16, '\0');
        uint8_t* o = reinterpret_cast<uint8_t*>(&buf[0]);
        double a = BestSeconds([&] { sink = okay::str::LowerAscii(text).size(); });
        double b = BestSeconds([&] { sink = okay_textutil_lower(P(text), text.size(), o, buf.size()); });
        TimingLine("LowerAscii", a, b, double(text.size()), "byte");
        a = BestSeconds([&] { sink = okay::str::XmlEscape(text).size(); });
        b = BestSeconds([&] { sink = okay_textutil_xml_escape(P(text), text.size(), o, buf.size()); });
        TimingLine("XmlEscape", a, b, double(text.size()), "byte");
        a = BestSeconds([&] { sink = okay::str::SplitExact(text, '\n').size(); });
        b = BestSeconds([&] { sink = okay_textutil_split_exact(P(text), text.size(), '\n', o, buf.size()); });
        TimingLine("SplitExact", a, b, double(text.size()), "byte");
        a = BestSeconds([&] { sink = okay::StringId::HashOf(text); });
        b = BestSeconds([&] { sink = okay_textutil_sid_hash(P(text), text.size()); });
        TimingLine("StringId hash", a, b, double(text.size()), "byte");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
