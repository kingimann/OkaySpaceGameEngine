// A comparative port (docs/scripting/okayscript_systems_design.md section 86): the engine's CSS colour parser
// (engine/include/okay/Core/CssColor.hpp, okay::csscolor::Parse) against its OkayScript port
// (okayscript/engine/core/css_color.okay, through the export list in css_color_c.okay). Inputs: generated colours
// (#hex of every length, rgb()/rgba()/hsl()/hsla() with numbers, units and separators of many kinds, the named colours),
// the same broken in random ways (a character changed, added or removed), random bytes, and repository text (every
// declaration value and every word of the HTML pages in tests/data/browser_pages and a few documents). The same
// true/false and the same four bytes; on false both leave the colour as it was. With OKAY_INTEROP_TIMING=1 it also
// times both. Our own code.
#include "c_abi.hpp"
#include "okay/Core/CssColor.hpp"

#include "compare_util.hpp"

#include <cctype>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace cc = okay::csscolor;

extern "C" {
OKAY_C bool okay_csscolor_parse(const uint8_t* p, uint64_t n, cc::Rgba* out);
}

namespace {

InputRandom rnd(0x3C6EF372FE94F82BULL);

bool Check(const std::string& s, long long& accepted) {
    cc::Rgba a{1, 2, 3, 4}, b{1, 2, 3, 4};
    bool okA = cc::Parse(s, a);
    bool okB = okay_csscolor_parse(reinterpret_cast<const uint8_t*>(s.data()), s.size(), &b);
    accepted += okA;
    if (okA == okB && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a) return true;
    static int shown = 0;
    if (shown++ < 10) {
        std::string t = s.substr(0, 70);
        for (auto& c : t) if (uint8_t(c) < 0x20 || uint8_t(c) >= 0x7f) c = '?';
        std::printf("  \"%s\" (%zu bytes): C++ %s %d,%d,%d,%d; OkayScript %s %d,%d,%d,%d\n", t.c_str(), s.size(),
                    okA ? "ok" : "no", a.r, a.g, a.b, a.a, okB ? "ok" : "no", b.r, b.g, b.b, b.a);
    }
    return false;
}

std::string Pick(std::initializer_list<const char*> l) { return *(l.begin() + rnd.Below(uint32_t(l.size()))); }

std::string Case(std::string t) {
    for (auto& c : t)
        if (rnd.Below(4) == 0 && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) c = char(c ^ 0x20);
    return t;
}

// A number as CSS writes it, or one of the forms a number parser has to refuse or treat carefully.
std::string Number() {
    switch (rnd.Below(12)) {
    case 0: return std::to_string(rnd.Below(300));
    case 1: return std::to_string(rnd.Below(1000)) + "." + std::to_string(rnd.Below(1000));
    case 2: return "." + std::to_string(rnd.Below(100));
    case 3: return std::to_string(rnd.Below(100)) + ".";
    case 4: return std::to_string(rnd.Below(10)) + Pick({"e", "E"}) + Pick({"", "+", "-"}) + std::to_string(rnd.Below(12));
    case 5: return Pick({"1e", "1e+", "2E-", "1e400", "1e-400", "4.9e-324", "1e308", "99999999", "-99999999", "0.000001"});
    case 6: return Pick({"inf", "nan", "infinity", "0x10", "0X1p3", "0x", "1x", "+", "-", ".", "+.", "-.5", "+5", "--1"});
    case 7: return Pick({"", "0", "00", "-0", "255", "256", "100", "360", "720", "-30", "0.5", "1", "50", "33.333333"});
    case 8: return std::string("12345678901234567890.123456789e-5");
    case 9: return std::to_string(rnd.Next() % 100000) + "." + std::to_string(rnd.Next() % 1000000000) + "e-" + std::to_string(rnd.Below(5));
    default: return (rnd.Below(4) == 0 ? "-" : "") + std::to_string(rnd.Below(400));
    }
}
std::string Unit() {
    switch (rnd.Below(6)) {
    case 0: case 1: case 2: return "";
    case 3: return "%";
    case 4: return Pick({"deg", "DEG", "Deg"});
    default:
        if (rnd.Below(8) == 0) return std::string("\0px", 3);  // a NUL byte inside the unit
        return Pick({"px", "rad", "turn", "%%", "% ", "e", "\x01", "d"});
    }
}
std::string Sep() { return Pick({" ", ",", ", ", " , ", "/", " / ", "\t", "\n", "\r\n", "\f", ",,", "  "}); }

std::string Function() {
    std::string t = Pick({"rgb", "rgba", "hsl", "hsla", "rgb ", "hs", "rgbaa", "hsla "});
    t += "(";
    if (rnd.Below(6) == 0) t += Sep();
    uint32_t n = rnd.Below(10) < 8 ? 3 + rnd.Below(2) : rnd.Below(6);
    for (uint32_t k = 0; k < n; ++k) {
        if (k) t += Sep();
        t += Number() + Unit();
    }
    if (rnd.Below(6) == 0) t += Sep();
    switch (rnd.Below(10)) {
    case 0: break;                                  // no ')'
    case 1: t += ")x"; break;                       // something after it
    case 2: t += "))"; break;
    case 3: t += ")("; break;
    default: t += ")";
    }
    return t;
}

std::string Hex() {
    static const char kChars[] = "0123456789abcdefABCDEFgxz #";
    std::string t = "#";
    uint32_t n = rnd.Below(5) == 0 ? rnd.Below(10) : Pick({"3", "4", "6", "8"})[0] - '0';
    for (uint32_t i = 0; i < n; ++i) t += kChars[rnd.Below(rnd.Below(8) == 0 ? sizeof kChars - 1 : 22)];
    return t;
}

std::string Name() {
    const auto& kn = cc::kNamed;
    std::string t = rnd.Below(20) == 0 ? "transparent" : kn[rnd.Below(sizeof kn / sizeof kn[0])].name;
    return Case(t);
}

std::string Spaces() { return Pick({"", "", "", " ", "\t", "\n ", "\r\n", "\v", "\f"}); }

std::string Generated() {
    std::string t;
    switch (rnd.Below(4)) {
    case 0: t = Hex(); break;
    case 1: t = Name(); break;
    default: t = Function();
    }
    if (rnd.Below(3) == 0) t = Case(t);
    return Spaces() + t + Spaces();
}

// `t` with one character changed, added or removed (sometimes a few).
std::string Damaged(std::string t) {
    static const char kOther[] = "#(),/%.-+e0123456789abcdefxz \t\0\xff";
    for (uint32_t r = 0, n = 1 + (rnd.Below(4) == 0 ? rnd.Below(4) : 0); r < n; ++r) {
        char c = rnd.Below(4) == 0 ? char(rnd.Next() >> 56) : kOther[rnd.Below(sizeof kOther - 1)];
        switch (rnd.Below(3)) {
        case 0: if (!t.empty()) t[rnd.Below(uint32_t(t.size()))] = c; break;
        case 1: t.insert(t.begin() + rnd.Below(uint32_t(t.size() + 1)), c); break;
        default: if (!t.empty()) t.erase(t.begin() + rnd.Below(uint32_t(t.size())));
        }
    }
    return t;
}

// The repository text read as inputs.
const char* kRepoFiles[] = {"docs/status/okayscript_migration.md", "engine/include/okay/Core/CssColor.hpp", "web/app/index.html",
                            "platform/web/shell.html", "supabase/auth-pages/reset-password/index.html"};

// From `text`: each value after a ':' up to ';', '}', '"', '<' or a line end (a CSS declaration's value, and more), and
// each word between white space, quotes and brackets of markup.
void Values(const std::string& text, std::vector<std::string>& out) {
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != ':') continue;
        size_t e = text.find_first_of(";}\"<\n", i + 1);
        if (e == std::string::npos) e = text.size();
        if (e - i - 1 <= 200) out.push_back(text.substr(i + 1, e - i - 1));
    }
    size_t a = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || std::strchr(" \t\r\n\"'<>=;{}:", text[i]) != nullptr) {
            if (i > a) out.push_back(text.substr(a, i - a));
            a = i + 1;
        }
    }
}

}  // namespace

int main() {
    const int kCount = 100000;
    {
        long long accepted = 0;
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !Check(Generated(), accepted);
        ReportCount("generated colours", kCount, bad);
        std::printf("  (%s of them accepted)\n", accepted > kCount / 10 && accepted < kCount - kCount / 10 ? "some" : "too few or too many");
    }
    {
        long long accepted = 0;
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !Check(Damaged(Generated()), accepted);
        ReportCount("damaged colours", kCount, bad);
        std::printf("  (%s of them accepted)\n", accepted > kCount / 50 && accepted < kCount - kCount / 10 ? "some" : "too few or too many");
    }
    {
        long long accepted = 0;
        int bad = 0;
        for (int i = 0; i < kCount; ++i) {
            std::string t;
            for (uint32_t k = 0, n = rnd.Below(24); k < n; ++k) t += char(rnd.Next() >> 56);
            bad += !Check(t, accepted);
        }
        ReportCount("random bytes", kCount, bad);
    }
    {
        // Every named colour exactly, in capitals and with spaces around it.
        long long accepted = 0;
        int bad = 0, n = 0;
        for (const auto& c : cc::kNamed) {
            std::string up = c.name;
            for (auto& ch : up) ch = char(std::toupper(uint8_t(ch)));
            for (const std::string& t : {std::string(c.name), up, " " + std::string(c.name) + "\t", std::string(c.name) + "x"}) {
                bad += !Check(t, accepted);
                ++n;
            }
        }
        ReportCount("named colours", n, bad);
    }
    if (!RepoHere()) RepoNotHere();
    else {
        {
            long long compared = 0, bad = 0, accepted = 0;
            std::vector<std::string> values;
            int files = 0;
            namespace fs = std::filesystem;
            std::error_code ec;
            std::vector<std::string> paths(std::begin(kRepoFiles), std::end(kRepoFiles));
            for (fs::directory_iterator it(fs::path(RepoRoot()) / "tests/data/browser_pages", ec), end; !ec && it != end; it.increment(ec))
                paths.push_back("tests/data/browser_pages/" + it->path().filename().string());
            for (const std::string& rel : paths) {
                std::string text;
                if (!ReadRepoFile(rel, text)) { std::printf("  cannot read %s\n", rel.c_str()); ++bad; continue; }
                ++files;
                Values(text, values);
            }
            for (const std::string& v : values) {
                bad += !Check(v, accepted);
                bad += !Check(Damaged(v), accepted);
                compared += 2;
            }
            ReportRepo("repository values and words", compared, bad, 20000);
            std::printf("  (%s of them accepted; %s)\n", accepted > 50 ? "some" : "too few",
                        files >= int(std::size(kRepoFiles)) + 10 ? "all the files read" : "files missing");
        }
    }

    if (TimingWanted()) {
        std::vector<std::string> inputs;
        for (int i = 0; i < 10000; ++i) inputs.push_back(Generated());
        volatile uint64_t sink = 0;
        double a = BestSeconds([&] {
            for (auto& s : inputs) { cc::Rgba c; sink = sink + cc::Parse(s, c); }
        });
        double b = BestSeconds([&] {
            for (auto& s : inputs) { cc::Rgba c; sink = sink + okay_csscolor_parse(reinterpret_cast<const uint8_t*>(s.data()), s.size(), &c); }
        });
        TimingLine("Parse", a, b, double(inputs.size()), "call");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
