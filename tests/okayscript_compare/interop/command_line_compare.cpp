// A comparative port (docs/scripting/okayscript_systems_design.md section 87): the engine's command-line parser
// (engine/include/okay/Core/CommandLine.hpp, engine/src/Core/CommandLine.cpp, okay::CommandLine) against its OkayScript
// port (okayscript/engine/core/command_line.okay, through the export list in command_line_c.okay). Inputs: generated
// declarations (flags, values with and without defaults, optional values, short letters, unknown options allowed or
// not) and generated argument lists (every accepted form, `--`, lone `-`, grouped short flags, `-kVALUE`, `-k=VALUE`,
// missing values, unknown options, numbers in every form strtol and strtod read: signs, white space, hexadecimal floats,
// inf, nan, out of range), and the same damaged; the real command lines of the engine's programs (their options as
// declared there). Compared: Parse's answer and error, the positionals, and for every name Has, Get, GetAll, GetInt,
// GetFloat (bits), GetBool, TryGetInt and TryGetFloat (with their errors), and Usage. Our own code.
#include "c_abi.hpp"
#include "okay/Core/CommandLine.hpp"

// The parser lives in CommandLine.cpp, compiled into this program.
#include "../../../engine/src/Core/CommandLine.cpp"

#include "compare_util.hpp"

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
OKAY_C bool okay_cmdline_int_strict(const uint8_t* p, uint64_t n, int64_t* v);
OKAY_C bool okay_cmdline_float_strict(const uint8_t* p, uint64_t n, double* v);
OKAY_C uint64_t okay_cmdline_run(const uint8_t* spec, uint64_t ns, const uint8_t* args, uint64_t na, uint8_t* out, uint64_t room);
}

namespace {

InputRandom rnd(0x1F83D9ABFB41BD6BULL);

struct Decl { char kind; std::string name, valueName, help, def; char shortName = 0; };

struct Case {
    std::vector<Decl> decls;
    bool allowUnknown = false;
    std::vector<std::string> extraNames;
    std::vector<std::string> args;
};

void AddText(std::string& out, const std::string& s) { out += std::to_string(s.size()) + ":" + s; }

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%" PRIx32, v);
    return b;
}

// The same dump as command_line_c.okay's Run, from the C++.
std::string CppRun(const Case& c) {
    okay::CommandLine cl;
    std::vector<std::string> names;
    for (const Decl& d : c.decls) {
        if (d.kind == 'F') cl.Flag(d.name, d.help);
        else if (d.kind == 'V') cl.Value(d.name, d.valueName, d.help, d.def);
        else cl.OptionalValue(d.name, d.valueName, d.help);
        names.push_back(d.name);
        if (d.shortName) cl.Short(d.shortName);
    }
    if (c.allowUnknown) cl.AllowUnknown(true);
    for (const auto& n : c.extraNames) names.push_back(n);
    std::string out;
    bool ok = cl.Parse(c.args);
    out += ok ? "P1" : "P0";
    AddText(out, cl.Error());
    out += std::to_string(cl.Positionals().size());
    for (const auto& p : cl.Positionals()) AddText(out, p);
    for (const auto& nm : names) {
        out += "\n";
        AddText(out, nm);
        out += cl.Has(nm) ? "h1" : "h0";
        AddText(out, cl.Get(nm, "dflt"));
        auto all = cl.GetAll(nm);
        out += std::to_string(all.size());
        for (const auto& a : all) AddText(out, a);
        out += " i" + std::to_string(cl.GetInt(nm, 7));
        out += " f" + Hex(Bits(cl.GetFloat(nm, 0.5f)));
        out += cl.GetBool(nm, false) ? " b1" : " b0";
        out += cl.GetBool(nm, true) ? "1" : "0";
        int iv = 3;
        out += cl.TryGetInt(nm, -5, 100, iv) ? " t1" : " t0";
        out += std::to_string(iv);
        float fv = 0.25f;
        out += cl.TryGetFloat(nm, -2.5f, 1000000.0f, fv) ? " u1" : " u0";
        out += Hex(Bits(fv));
        AddText(out, cl.Error());
    }
    out += "\n";
    out += cl.Usage("prog", "Does things.");
    return out;
}

std::string OkayRun(const Case& c) {
    std::string spec, args;
    auto rec = [&](std::initializer_list<std::string> fields) {
        if (!spec.empty()) spec += '\x1e';
        bool first = true;
        for (const auto& f : fields) { if (!first) spec += '\x1f'; spec += f; first = false; }
    };
    for (const Decl& d : c.decls) {
        if (d.kind == 'F') rec({"F", d.name, d.help});
        else if (d.kind == 'V') rec({"V", d.name, d.valueName, d.help, d.def});
        else rec({"O", d.name, d.valueName, d.help});
        if (d.shortName) rec({"S", std::string(1, d.shortName)});
    }
    if (c.allowUnknown) rec({"U"});
    for (const auto& n : c.extraNames) rec({"Q", n});
    for (const auto& a : c.args) args += a + '\x1e';   // each argument ends with 0x1E (so an empty one is seen)
    std::string out(256, '\0');
    auto call = [&] {
        return okay_cmdline_run(reinterpret_cast<const uint8_t*>(spec.data()), spec.size(), reinterpret_cast<const uint8_t*>(args.data()),
                                args.size(), reinterpret_cast<uint8_t*>(&out[0]), out.size());
    };
    uint64_t n = call();
    if (n > out.size()) { out.assign(size_t(n), '\0'); call(); }
    out.resize(size_t(n));
    return out;
}

std::string Pick(std::initializer_list<const char*> l) { return *(l.begin() + rnd.Below(uint32_t(l.size()))); }

// A value as a person (or a mistake) writes one: numbers of every form, words, nothing.
// A hexadecimal float with any digits and any exponent (subnormals, the overflow edge, rounding at every bit).
std::string HexFloat() {
    static const char kHex[] = "0123456789abcdefABCDEF";
    std::string s = rnd.Below(4) == 0 ? "-0x" : "0x";
    for (uint32_t i = 0, n = 1 + rnd.Below(18); i < n; ++i) s += kHex[rnd.Below(22)];
    if (rnd.Below(2)) { s += '.'; for (uint32_t i = 0, n = rnd.Below(6); i < n; ++i) s += kHex[rnd.Below(22)]; }
    s += "p" + std::to_string(int(rnd.Below(2200)) - 1150);
    return s;
}

std::string GenValue() {
    if (rnd.Below(8) == 0) return HexFloat();
    switch (rnd.Below(6)) {
    case 0: return std::to_string(int(rnd.Below(300)) - 100);
    case 1: return Pick({"0", "1", "-1", "+5", " 7", "7 ", "007", "2147483647", "2147483648", "-2147483648", "-2147483649",
                         "9223372036854775807", "9223372036854775808", "-9223372036854775809", "99999999999999999999", "",
                         "12abc", "0x10", "1e3", "- 5", "--5", "\t-3"});
    case 2: return Pick({"0.5", "-2.5", "-2.6", "1e6", "1000000.0001", "1e-310", "1e-400", "1e309", "-1e309", "inf", "-INF",
                         "Infinity", "infinit", "nan", "NaN(1)", "0x1p-2", "0X1.8P3", "0x.8", "0x", "0x1p", "0x1p+", "-0x10",
                         "0x1p-1074", "0x1p-1075", "0x1.0000000000001p-1022", "0x1p1024", "0xFFFFFFFFFFFFFFFFFFp0",
                         "3.4028235e38", "3.5e38", " 2.5", ".5", "5.", "1e", "1,5", "0.000001", "1.17549435e-38"});
    case 3: return Pick({"true", "false", "FALSE", "Off", "no", "NO", "yes", "on", "0", "1", "x"});
    case 4: {   // any bytes but the two the test's own encoding uses (0x1E, 0x1F)
        std::string s;
        for (uint32_t i = 0, n = rnd.Below(6); i < n; ++i) {
            char ch = rnd.Below(2) ? char('a' + rnd.Below(26)) : char(rnd.Next() >> 56);
            s += (ch == '\x1e' || ch == '\x1f') ? 'z' : ch;
        }
        return s;
    }
    default: return std::to_string(rnd.Below(100)) + "." + std::to_string(rnd.Below(100000)) + (rnd.Below(3) ? "" : "e" + std::to_string(int(rnd.Below(80)) - 40));
    }
}

Case GenCase() {
    Case c;
    static const char* kNames[] = {"width", "height", "windowed", "vsync", "scene", "cvar", "find-match", "log", "x", "fps"};
    std::string letters = "whvslcfxa";
    uint32_t n = rnd.Below(7);
    for (uint32_t i = 0; i < n; ++i) {
        Decl d;
        uint32_t k = rnd.Below(3);
        d.kind = k == 0 ? 'F' : k == 1 ? 'V' : 'O';
        d.name = kNames[rnd.Below(10)];
        if (rnd.Below(10) == 0) d.name = "";
        d.valueName = rnd.Below(3) ? Pick({"N", "NAME=VALUE", "MODE", "PATH"}) : "";
        d.help = rnd.Below(4) ? Pick({"window width in pixels", "run in a window", "set a console variable (repeatable)", "x"}) : "";
        if (d.kind == 'V' && rnd.Below(2)) d.def = GenValue();
        if (rnd.Below(2)) d.shortName = letters[rnd.Below(uint32_t(letters.size()))];
        c.decls.push_back(d);
    }
    c.allowUnknown = rnd.Below(3) == 0;
    if (rnd.Below(2)) c.extraNames.push_back(kNames[rnd.Below(10)]);
    if (rnd.Below(3) == 0) c.extraNames.push_back("unknown-thing");
    for (uint32_t i = 0, m = rnd.Below(8); i < m; ++i) {
        std::string name = rnd.Below(5) ? kNames[rnd.Below(10)] : "unknown-thing";
        switch (rnd.Below(12)) {
        case 0: c.args.push_back("--" + name); break;
        case 1: c.args.push_back("--" + name + "=" + GenValue()); break;
        case 2: c.args.push_back("--" + name); c.args.push_back(GenValue()); break;
        case 3: c.args.push_back(std::string("-") + letters[rnd.Below(uint32_t(letters.size()))]); break;
        case 4: { std::string s = "-"; for (uint32_t k = 0, q = 1 + rnd.Below(4); k < q; ++k) s += letters[rnd.Below(uint32_t(letters.size()))]; c.args.push_back(s); break; }
        case 5: c.args.push_back(std::string("-") + letters[rnd.Below(uint32_t(letters.size()))] + (rnd.Below(2) ? "=" : "") + GenValue()); break;
        case 6: c.args.push_back(Pick({"--", "-", "", "---", "--=", "--=x", "-=", "-1", "-5.5"})); break;
        case 7: c.args.push_back(Pick({"level1.okayscene", "C:\\games\\x", "file with spaces", "--"})); break;
        case 8: c.args.push_back(GenValue()); break;
        case 9: c.args.push_back(std::string("--") + name + "=" + std::string("5\0x", 3)); break;   // a NUL inside a value
        default: c.args.push_back(std::string(rnd.Below(2) ? "-" : "--") + letters[rnd.Below(uint32_t(letters.size()))]); c.args.push_back(GenValue());
        }
    }
    return c;
}

bool Check(const Case& c) {
    std::string a = CppRun(c), b = OkayRun(c);
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 6) {
        size_t k = 0;
        while (k < a.size() && k < b.size() && a[k] == b[k]) ++k;
        size_t from = k > 60 ? k - 60 : 0;
        auto cut = [&](const std::string& s) { std::string t = s.substr(from, 140); for (auto& ch : t) if (uint8_t(ch) < 0x20 || uint8_t(ch) >= 0x7f) ch = '?'; return t; };
        std::string args;
        for (const auto& x : c.args) { args += " ["; for (char ch : x) args += (uint8_t(ch) < 0x20 || uint8_t(ch) >= 0x7f) ? '?' : ch; args += "]"; }
        std::printf("  args%s\n    C++        ...%s\n    OkayScript ...%s\n", args.c_str(), cut(a).c_str(), cut(b).c_str());
    }
    return false;
}

}  // namespace

int main() {
    const int kCount = 30000;
    int bad = 0;
    for (int i = 0; i < kCount; ++i) bad += !Check(GenCase());
    ReportCount("generated command lines", kCount, bad);
    {
        // The number readers alone (CommandLine.cpp's ParseIntStrict and ParseFloatStrict: strtol and strtod on the whole
        // text), where the getters' casts to int and float would hide a difference: the same answer and the same bits.
        int bad2 = 0;
        for (int i = 0; i < 200000; ++i) {
            std::string v = rnd.Below(3) == 0 ? HexFloat() : GenValue();
            long long ia = 11;
            int64_t ib = 11;
            bool oa = okay::ParseIntStrict(v, ia), ob = okay_cmdline_int_strict(reinterpret_cast<const uint8_t*>(v.data()), v.size(), &ib);
            bad2 += !SameIntShown(oa ? (long long)ia : -77, ob ? (long long)ib : -77, "ParseIntStrict", i);
            double da = 0.125, db = 0.125;
            oa = okay::ParseFloatStrict(v, da);
            ob = okay_cmdline_float_strict(reinterpret_cast<const uint8_t*>(v.data()), v.size(), &db);
            uint64_t ba, bb;
            std::memcpy(&ba, &da, 8);
            std::memcpy(&bb, &db, 8);
            if (oa != ob || (oa && ba != bb)) {   // on false the C++ leaves strtod's value in v; callers ignore it
                ++bad2;
                static int shown = 0;
                if (shown++ < 10) std::printf("  ParseFloatStrict(\"%s\"): C++ %d %.17g, OkayScript %d %.17g\n", v.c_str(), int(oa), da, int(ob), db);
            }
        }
        ReportCount("strtol and strtod, whole texts", 200000, bad2);
    }
    // The player's own declarations (engine/src/Player/PlayerMain.cpp style) with typical command lines.
    bad = 0;
    int n = 0;
    std::vector<std::vector<std::string>> lines = {
        {}, {"--windowed"}, {"-w", "--width", "1920", "--height=1080"}, {"--width"}, {"--vsync=off", "game.okaypak"},
        {"--cvar", "r_fps=1", "--cvar", "god=1", "--", "--not-an-option"}, {"-wv"}, {"--fps", "-5"}, {"--width", "abc"},
        {"--find-match"}, {"--find-match", "ranked"}, {"--find-match", "--windowed"}, {"--bogus"}, {"-q"}, {"-", "x"},
    };
    for (const auto& args : lines) {
        Case c;
        c.decls = {{'F', "windowed", "", "run in a window", "", 'w'}, {'F', "vsync", "", "wait for the display", "", 'v'},
                   {'V', "width", "N", "window width in pixels", "1280", 0}, {'V', "height", "N", "window height", "720", 0},
                   {'V', "cvar", "NAME=VALUE", "set a console variable (repeatable)", "", 0}, {'V', "fps", "N", "", "60", 'f'},
                   {'O', "find-match", "MODE", "look for a match", "", 0}};
        c.args = args;
        bad += !Check(c);
        ++n;
    }
    ReportCount("player-like command lines", n, bad);
    if (TimingWanted()) {
        std::vector<Case> cs;
        for (int i = 0; i < 2000; ++i) cs.push_back(GenCase());
        volatile uint64_t sink = 0;
        double ta = BestSeconds([&] { for (auto& c : cs) sink = sink + CppRun(c).size(); });
        double tb = BestSeconds([&] { for (auto& c : cs) sink = sink + OkayRun(c).size(); });
        TimingLine("parse+getters", ta, tb, double(cs.size()), "case");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
