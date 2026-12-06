// A comparative port (docs/scripting/okayscript_systems_design.md section 87): the engine's JSON reader and writer
// (engine/include/okay/Core/Json.hpp, okay::json) against its OkayScript port (okayscript/engine/core/json.okay, through
// the export list in json_c.okay). Inputs: generated JSON texts (every kind of value, strings with every escape and
// surrogate case, numbers in every form, nesting near the depth limit, white space), the same damaged in random ways,
// random bytes, and the repository's JSON files (each also damaged); read with three depth limits, with and without
// number texts, written back compact and indented. Also WriteNumber on generated doubles, Escape on random bytes and
// AsIndex. The same true/false, error text, value (every number's bits) and written text. With OKAY_INTEROP_TIMING=1 it
// also times both. Our own code.
#include "c_abi.hpp"
#include "okay/Core/Json.hpp"

#include "compare_util.hpp"

#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace js = okay::json;

extern "C" {
OKAY_C uint64_t okay_json_read(const uint8_t* p, uint64_t n, int32_t maxDepth, bool keepNumberText, int32_t indent,
                               uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_json_write_number(double v, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_json_escape(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C bool okay_json_as_index(double v, uint64_t* out);
}

namespace {

InputRandom rnd(0x510E527FADE682D1ULL);

const uint8_t* P(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

template <class F>
std::string Written(F f) {
    std::string out(64, '\0');
    uint64_t n = f(reinterpret_cast<uint8_t*>(&out[0]), out.size());
    if (n > out.size()) {
        out.assign(size_t(n), '\0');
        f(reinterpret_cast<uint8_t*>(&out[0]), out.size());
    }
    out.resize(size_t(n));
    return out;
}

void DumpText(const std::string& s, std::string& out) { out += std::to_string(s.size()) + ":" + s; }

// The same dump as json_c.okay's Dump.
void Dump(const js::Value& v, std::string& out) {
    switch (v.type) {
    case js::Type::Null: out += 'n'; break;
    case js::Type::Bool: out += v.boolean ? "b1" : "b0"; break;
    case js::Type::Number: {
        uint64_t bits;
        std::memcpy(&bits, &v.number, 8);
        char buf[24];
        std::snprintf(buf, sizeof buf, "%" PRIx64, bits);
        out += '#';
        out += buf;
        out += ':';
        DumpText(v.string, out);
        break;
    }
    case js::Type::String: out += 's'; DumpText(v.string, out); break;
    case js::Type::Array: out += '['; for (const auto& x : v.array) Dump(x, out); out += ']'; break;
    case js::Type::Object:
        out += '{';
        for (const auto& kv : v.object) { DumpText(kv.first, out); Dump(kv.second, out); }
        out += '}';
        break;
    }
}

std::string CppRead(const std::string& text, int maxDepth, bool keep, int indent) {
    js::Limits lim;
    lim.maxDepth = maxDepth;
    lim.keepNumberText = keep;
    js::Value v;
    std::string why;
    if (!js::Parse(text, v, &why, lim)) return "E" + why;
    std::string out = "D";
    Dump(v, out);
    out += '\n';
    js::Write(v, out, 0, indent);
    return out;
}

std::string Shown(const std::string& s) {
    std::string t = s.substr(0, 90);
    for (auto& c : t) if (uint8_t(c) < 0x20 || uint8_t(c) >= 0x7f) c = '?';
    return t;
}

// One text read both ways with the given options; true when the same.
bool CheckRead(const std::string& text, int maxDepth, bool keep, int indent, long long& accepted) {
    std::string a = CppRead(text, maxDepth, keep, indent);
    std::string b = Written([&](uint8_t* o, uint64_t r) { return okay_json_read(P(text), text.size(), maxDepth, keep, indent, o, r); });
    accepted += a[0] == 'D';
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 10)
        std::printf("  \"%s\" (%zu bytes, depth %d, keep %d, indent %d):\n    C++        %s\n    OkayScript %s\n", Shown(text).c_str(),
                    text.size(), maxDepth, int(keep), indent, Shown(a).c_str(), Shown(b).c_str());
    return false;
}

// Random options for one read.
bool CheckReadAny(const std::string& text, long long& accepted) {
    static const int kDepth[] = {128, 3, 1000};
    return CheckRead(text, kDepth[rnd.Below(3)], rnd.Below(2) != 0, rnd.Below(3) == 0 ? int(rnd.Below(5)) : 0, accepted);
}

std::string Pick(std::initializer_list<const char*> l) { return *(l.begin() + rnd.Below(uint32_t(l.size()))); }

std::string Space() { return rnd.Below(3) ? "" : Pick({" ", "\n", "\t", "\r\n  ", "  "}); }

std::string Hex4(uint32_t v) {
    char b[8];
    std::snprintf(b, sizeof b, rnd.Below(2) ? "%04x" : "%04X", v & 0xFFFF);
    return b;
}

std::string GenString() {
    std::string s = "\"";
    for (uint32_t i = 0, n = rnd.Below(12); i < n; ++i) {
        switch (rnd.Below(10)) {
        case 0: s += Pick({"\\\"", "\\\\", "\\/", "\\b", "\\f", "\\n", "\\r", "\\t"}); break;
        case 1: s += "\\u" + Hex4(rnd.Below(0x10000)); break;
        case 2: s += "\\u" + Hex4(0xD800 + rnd.Below(0x400)) + "\\u" + Hex4(0xDC00 + rnd.Below(0x400)); break;  // a pair
        case 3: s += Pick({"\\u0000", "\\uD800", "\\uDFFF", "\\uD800x", "\\uD83D\\u0041", "\\u12", "\\u00G0", "\\x", "\\"}); break;
        case 4: s += Pick({"\xC3\xA9", "\xE2\x82\xAC", "\xF0\x9F\x98\x80", "\x01", "\x1F", "\x7F", "\xFF"}); break;
        default: s += char('a' + rnd.Below(26));
        }
    }
    if (rnd.Below(30)) s += '"';
    return s;
}

std::string GenNumber() {
    switch (rnd.Below(10)) {
    case 0: return std::to_string(rnd.Below(1000));
    case 1: return "-" + std::to_string(rnd.Next() % 100000000000ULL);
    case 2: return std::to_string(rnd.Below(100)) + "." + std::to_string(rnd.Next() % 1000000);
    case 3: return std::to_string(1 + rnd.Below(9)) + Pick({"e", "E"}) + Pick({"", "+", "-"}) + std::to_string(rnd.Below(400));
    case 4: return Pick({"0", "-0", "0.0", "-0.0", "1e308", "1.8e308", "1e309", "-1e400", "1e-400", "4.9e-324", "2.5e-324",
                         "2.4e-324", "1e-310", "2.2250738585072014e-308", "9007199254740993", "9007199254740992",
                         "123456789012345678901234567890", "0.1", "1.7976931348623157e308", "1.7976931348623159e308"});
    case 5: return Pick({"01", "-", "1.", ".5", "1e", "1e+", "+1", "--1", "0x10", "1.5.2", "NaN", "Infinity", "-a", "1E5"});
    case 6: {
        char b[40];
        uint64_t bits = rnd.Next();
        double d;
        std::memcpy(&d, &bits, 8);
        if (d != d || d - d != 0) d = 0.5;
        std::snprintf(b, sizeof b, "%.17g", d);
        return b;
    }
    default: return std::to_string(rnd.Below(10)) + "." + std::to_string(rnd.Next() % 1000000000000ULL) + "e-" + std::to_string(rnd.Below(30));
    }
}

std::string GenValue(int depth) {
    uint32_t k = rnd.Below(depth > 6 ? 5 : 9);
    std::string s = Space();
    switch (k) {
    case 0: s += Pick({"null", "true", "false", "nul", "tru", "falsey", "NULL"}); break;
    case 1: case 2: s += GenNumber(); break;
    case 3: case 4: s += GenString(); break;
    case 5: case 6: {
        s += '[';
        for (uint32_t i = 0, n = rnd.Below(5); i < n; ++i) { if (i) s += ','; s += GenValue(depth + 1); }
        if (rnd.Below(40) == 0) s += ',';
        s += Space() + "]";
        break;
    }
    default: {
        s += '{';
        for (uint32_t i = 0, n = rnd.Below(5); i < n; ++i) {
            if (i) s += ',';
            s += Space() + (rnd.Below(40) ? GenString() : "key") + Space() + (rnd.Below(40) ? ":" : "=") + GenValue(depth + 1);
        }
        s += Space() + "}";
    }
    }
    return s + Space();
}

// Nesting near the limits: n arrays or objects open, closed or not.
std::string Deep() {
    uint32_t n = 120 + rnd.Below(20);
    if (rnd.Below(4) == 0) n = rnd.Below(6);
    std::string s;
    for (uint32_t i = 0; i < n; ++i) s += rnd.Below(2) ? "[" : "{\"k\":";
    s += "1";
    for (size_t i = s.size(); i-- > 0;) {
        if (s[i] == '[') s += ']';
        else if (s[i] == '{') s += '}';
    }
    if (rnd.Below(8) == 0) s.pop_back();
    return s;
}

std::string Damaged(std::string t) {
    static const char kOther[] = "{}[],:\"\\ 0123456789.eE+-tfnu";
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

double GenDouble() {
    double d;
    switch (rnd.Below(8)) {
    case 0: { uint64_t b = rnd.Next(); std::memcpy(&d, &b, 8); return d; }                   // any bits (NaN, inf too)
    case 1: return double(int64_t(rnd.Next() % 20000000000000000ULL) - 10000000000000000LL);  // whole, near 2^53
    case 2: return double(rnd.Next() % 1000000) / double(1 + rnd.Below(1000));
    case 3: { int e = int(rnd.Below(60)) - 30; d = 1; for (int i = 0; i < (e < 0 ? -e : e); ++i) d = e < 0 ? d / 10 : d * 10; return d * (1 + rnd.Below(9)); }
    case 4: { uint64_t b = rnd.Next() & 0x000FFFFFFFFFFFFFULL; std::memcpy(&d, &b, 8); return d; }  // subnormal
    case 5: return (rnd.Below(2) ? 1 : -1) * std::ldexp(double(rnd.Next() >> 11), int(rnd.Below(200)) - 100);
    case 6: return double(rnd.Next() >> 11) * 1e10;
    default: return std::ldexp(1.0, int(rnd.Below(2100)) - 1075);
    }
}

}  // namespace

int main() {
    const int kCount = 30000;
    {
        long long accepted = 0;
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !CheckReadAny(GenValue(0), accepted);
        ReportCount("generated texts", kCount, bad);
        std::printf("  (%s of them read)\n", accepted > kCount / 10 && accepted < kCount - kCount / 10 ? "some" : "too few or too many");
    }
    {
        long long accepted = 0;
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !CheckReadAny(Damaged(GenValue(0)), accepted);
        ReportCount("damaged texts", kCount, bad);
    }
    {
        long long accepted = 0;
        int bad = 0;
        for (int i = 0; i < kCount; ++i) {
            std::string t;
            for (uint32_t k = 0, n = rnd.Below(20); k < n; ++k) t += char(rnd.Next() >> 56);
            bad += !CheckReadAny(t, accepted);
        }
        ReportCount("random bytes", kCount, bad);
    }
    {
        long long accepted = 0;
        int bad = 0;
        for (int i = 0; i < 2000; ++i) bad += !CheckReadAny(Deep(), accepted);
        ReportCount("deep nesting", 2000, bad);
    }
    {
        int bad = 0;
        for (int i = 0; i < 200000; ++i) {
            double d = GenDouble();
            std::string a;
            js::WriteNumber(d, a);
            std::string b = Written([&](uint8_t* o, uint64_t r) { return okay_json_write_number(d, o, r); });
            if (a != b) {
                ++bad;
                static int shown = 0;
                if (shown++ < 10) std::printf("  WriteNumber(%.17g): C++ %s, OkayScript %s\n", d, a.c_str(), b.c_str());
            }
            uint64_t ia = 7, ib = 7;
            js::Value v = js::Value::Num(d);
            bool oa = v.AsIndex(ia), ob = okay_json_as_index(d, &ib);
            bad += !SameIntShown(oa ? (long long)ia : -1, ob ? (long long)ib : -1, "AsIndex", i);
        }
        ReportCount("numbers written", 200000, bad);
    }
    {
        int bad = 0;
        for (int i = 0; i < kCount; ++i) {
            std::string s;
            for (uint32_t k = 0, n = rnd.Below(30); k < n; ++k) s += char(rnd.Below(3) ? rnd.Below(40) + 'Z' - 39 : rnd.Next() >> 56);
            std::string a = js::Quoted(s);
            std::string b = Written([&](uint8_t* o, uint64_t r) { return okay_json_escape(P(s), s.size(), o, r); });
            bad += a != b;
        }
        ReportCount("texts escaped", kCount, bad);
    }
    if (!RepoHere()) RepoNotHere();
    else {
        long long compared = 0, bad = 0, accepted = 0;
        namespace fs = std::filesystem;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(fs::path(RepoRoot()), fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            const fs::path& p = it->path();
            std::string name = p.filename().string();
            if (it->is_directory(ec) && (name == ".git" || name == "build" || name == "node_modules" || name.rfind("build-", 0) == 0 ||
                                         name == ".agent-logs" || name == "out")) {
                it.disable_recursion_pending();
                continue;
            }
            if (p.extension() != ".json" || !it->is_regular_file(ec) || it->file_size(ec) > (4u << 20)) continue;
            std::string text;
            if (!ReadRepoFile(fs::relative(p, RepoRoot(), ec).generic_string(), text)) continue;
            bad += !CheckRead(text, 128, false, 0, accepted);
            bad += !CheckRead(text, 128, true, 2, accepted);
            bad += !CheckRead(Damaged(text), 128, false, 0, accepted);
            compared += 3;
        }
        ReportRepo("repository JSON files", compared, bad, 60);
        std::printf("  (%s of them read)\n", accepted > 30 ? "some" : "too few");
    }

    if (TimingWanted()) {
        std::string big = "[";
        for (int i = 0; i < 3000;) {   // valid values only, as the C++ writes them back
            js::Value one;
            if (!js::Parse(GenValue(3), one)) continue;
            if (i++) big += ',';
            big += js::Write(one, 1);
        }
        big += "]";
        std::string a = CppRead(big, 128, false, 0);
        if (a[0] == 'D') {
            volatile uint64_t sink = 0;
            std::vector<uint8_t> buf(big.size() * 8 + 1024);
            double ta = BestSeconds([&] { sink = sink + CppRead(big, 128, false, 0).size(); });
            double tb = BestSeconds([&] { sink = sink + okay_json_read(P(big), big.size(), 128, false, 0, buf.data(), buf.size()); });
            TimingLine("read+dump+write", ta, tb, double(big.size()), "byte");
            (void)sink;
        }
        std::vector<double> ds;
        for (int i = 0; i < 100000; ++i) ds.push_back(GenDouble());
        char buf[64];
        volatile uint64_t sink = 0;
        double ta = BestSeconds([&] { for (double d : ds) { std::string s; js::WriteNumber(d, s); sink = sink + s.size(); } });
        double tb = BestSeconds([&] { for (double d : ds) sink = sink + okay_json_write_number(d, reinterpret_cast<uint8_t*>(buf), sizeof buf); });
        TimingLine("WriteNumber", ta, tb, double(ds.size()), "call");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
