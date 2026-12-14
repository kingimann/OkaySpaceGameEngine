// A comparative port (docs/scripting/okayscript_systems_design.md section 87): the engine's tolerant float reader
// (engine/src/Core/TolerantNumbers.cpp, okay::ParseTolerantFloat) against its OkayScript port
// (okayscript/engine/core/tolerant_numbers.okay), and okay.text's new ParseF32Status (text to the nearest float) against
// the C library's strtof, through the export list in tolerant_numbers_c.okay. Inputs: generated texts (numbers in every
// form the stream reader sees, nan/inf words with signs, cases and payloads, white space, text after the number), the
// same damaged, random bytes; for ParseF32Status the decimal halfway points between neighbouring floats written out
// exactly, and just above and below them, random decimals, subnormals and the overflow edge. The same true/false and the
// same float bits (NaNs too); for strtof the same bits and whether it is out of range. Our own code.
#include "c_abi.hpp"
#include "okay/Core/TolerantNumbers.hpp"

// ParseTolerantFloat and its locale live in TolerantNumbers.cpp, compiled into this program.
#include "../../../engine/src/Core/TolerantNumbers.cpp"

#include "compare_util.hpp"

#include <cerrno>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

extern "C" {
OKAY_C bool okay_tolerant_parse_float(const uint8_t* p, uint64_t n, float* out);
OKAY_C int32_t okay_tolerant_parse_f32(const uint8_t* p, uint64_t n, float* out);
}

namespace {

InputRandom rnd(0x9B05688C2B3E6C1FULL);

const uint8_t* P(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

std::string Shown(const std::string& s) {
    std::string t = s.substr(0, 70);
    for (auto& c : t) if (uint8_t(c) < 0x20 || uint8_t(c) >= 0x7f) c = '?';
    return t;
}

bool CheckTolerant(const std::string& s) {
    float a = 1.25f, b = 1.25f;
    bool oa = okay::ParseTolerantFloat(s, a), ob = okay_tolerant_parse_float(P(s), s.size(), &b);
    if (oa == ob && Bits(a) == Bits(b)) return true;
    static int shown = 0;
    if (shown++ < 10)
        std::printf("  ParseTolerantFloat(\"%s\"): C++ %d %08x, OkayScript %d %08x\n", Shown(s).c_str(), int(oa), Bits(a), int(ob), Bits(b));
    return false;
}

// strtof as ParseF32Status describes it: 1 not read whole (or not a number), 2 ERANGE, else 0.
int CStrtof(const std::string& s, float& out) {
    if (s.empty()) return 1;
    errno = 0;
    char* end = nullptr;
    float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || end != s.c_str() + s.size()) return 1;
    out = v;
    return errno == ERANGE ? 2 : 0;
}

// The C library's strtof is the reference, but it can be wrong: MinGW's (the Windows build; libstdc++ there turns on
// __USE_MINGW_ANSI_STDIO, so strtof is mingw-w64's own, not Microsoft's) gave the smallest normal float, 2^-126, without
// ERANGE for some long texts at the halfway points between tiny subnormal floats (the Windows runner, 2026-12-07: 54 of
// 100,000). A correct strtof can only give one of the two floats around strtod's correctly rounded double d (the text
// and d are within half a double apart, and no float lies strictly between them). When strtof's answer is outside that
// pair, the C library is wrong there: OkayScript is checked against the pair instead (its float one of the two; ERANGE
// when it is infinite, or below 2^-126 and not d itself) and the input is counted, and the count is printed.
int g_crtWrong = 0;

bool InPair(float r, double d) {
    float f = float(d);
    if (double(f) == d) return Bits(r) == Bits(f);
    float lo = double(f) < d ? f : std::nextafter(f, -INFINITY), hi = double(f) < d ? std::nextafter(f, INFINITY) : f;
    return Bits(r) == Bits(lo) || Bits(r) == Bits(hi);
}

bool CheckF32(const std::string& s) {
    float a = 1.25f, b = 1.25f;
    int sa = CStrtof(s, a), sb = okay_tolerant_parse_f32(P(s), s.size(), &b);
    if (sa == sb && Bits(a) == Bits(b)) return true;
    if (sa != 1 && sb != 1) {
        double d = std::strtod(s.c_str(), nullptr);
        if (!InPair(a, d)) {   // the C library's strtof is wrong here
            ++g_crtWrong;
            bool rangeOk;
            if (std::isinf(b)) rangeOk = sb == 2;
            else if (std::fabs(b) < FLT_MIN && double(b) != d) rangeOk = sb == 2;
            else if (std::fabs(b) == FLT_MIN || double(b) == d) rangeOk = true;   // tininess before rounding, or exact
            else rangeOk = sb == 0;
            if (InPair(b, d) && rangeOk) return true;
        }
    }
    static int shown = 0;
    if (shown++ < 10) std::printf("  ParseF32Status(\"%s\"): strtof %d %08x, OkayScript %d %08x\n", Shown(s).c_str(), sa, Bits(a), sb, Bits(b));
    return false;
}

// The count line for one strtof section, when the C library was wrong in it (only on Windows so far).
void ReportCrtWrong(const char* name) {
    if (g_crtWrong) std::printf("%s: %d where the C library's strtof is wrong, checked against strtod instead\n", name, g_crtWrong);
    g_crtWrong = 0;
}

std::string Pick(std::initializer_list<const char*> l) { return *(l.begin() + rnd.Below(uint32_t(l.size()))); }

std::string Digits(uint32_t n) {
    std::string s;
    for (uint32_t i = 0; i < n; ++i) s += char('0' + rnd.Below(10));
    return s;
}

// A decimal as strtof reads it (ParseF32Status's grammar).
std::string Decimal() {
    std::string s = rnd.Below(4) == 0 ? "-" : "";
    switch (rnd.Below(5)) {
    case 0: s += Digits(1 + rnd.Below(10)); break;
    case 1: s += Digits(1 + rnd.Below(5)) + "." + Digits(rnd.Below(12)); break;
    case 2: s += "." + Digits(1 + rnd.Below(8)); break;
    case 3: s += Digits(1 + rnd.Below(3)) + "." + Digits(rnd.Below(5)) + "e" + Pick({"", "+", "-"}) + std::to_string(rnd.Below(50)); break;
    default: s += Digits(1 + rnd.Below(30)) + "e-" + std::to_string(rnd.Below(80));
    }
    return s;
}

// The text the stream reader is given: numbers, words and mistakes, with white space and text around them.
std::string Tolerant() {
    std::string s = Pick({"", "", " ", "\t", "\n ", "\v\f\r"});
    s += Pick({"", "", "", "-", "+", "--", "-+", "+-"});
    switch (rnd.Below(6)) {
    case 0: case 1: s += Decimal().substr(0); if (!s.empty() && s.back() == '-') {} break;
    case 2: s += Pick({"nan", "NaN", "NAN", "inf", "INF", "Infinity", "infinity", "infinit", "nana", "in", "n", "i",
                       "nan(123)", "nan(", "nan()x", "inf(1)", "NaN(abc) ", "infx", "Inf1", "nAn"}); break;
    case 3: s += Pick({"1e", "1e+", "1E-", ".", ".e5", "e5", "5.", "5.e3", "1.5.2", "1e5e", "0x10", "1,5", "1 2", "00012",
                       "3.4028235e38", "3.4028236e38", "3.40282357e38", "1e39", "-1e39", "1e-46", "1e-45", "1.4e-45",
                       "7e-46", "0.0", "-0", "1.17549435e-38", "1e-38"}); break;
    case 4: s += Digits(1 + rnd.Below(40)); break;
    default: s += Digits(1 + rnd.Below(3)) + "." + Digits(1 + rnd.Below(9)) + Pick({"e", "E"}) + Pick({"", "+", "-"}) + Digits(1 + rnd.Below(3));
    }
    s += Pick({"", "", "", " ", "\t\n", "x", " x", "%", "f", "(", ")"});
    return s;
}

std::string Damaged(std::string t) {
    static const char kOther[] = "0123456789.eE+-nNiIaAfF() \t";
    return DamagedText(rnd, std::move(t), kOther, sizeof kOther - 1, false);
}

// A float's neighbour's halfway point, written out exactly (%.*e of a double is exact with enough digits), and that
// text moved a little up or down: the cases where reading through a double could round twice.
std::string Midpoint() {
    uint32_t b = uint32_t(rnd.Next() >> 32) & 0x7FFFFFFFu;
    if (rnd.Below(3) == 0) b = rnd.Below(2000);              // subnormals
    if (rnd.Below(8) == 0) b = 0x7F7FFFFFu - rnd.Below(3);   // the largest floats
    if (b >= 0x7F800000u) b = 0x7F7FFFFFu;
    float f, g;
    std::memcpy(&f, &b, 4);
    uint32_t b2 = b + 1;
    std::memcpy(&g, &b2, 4);
    double m = (double(f) + (b2 == 0x7F800000u ? 340282366920938463463374607431768211456.0 : double(g))) / 2.0;
    char buf[400];
    std::snprintf(buf, sizeof buf, "%.200e", m);
    std::string s = buf;
    // drop the trailing zeros of the mantissa
    size_t e = s.find('e');
    size_t last = s.find_last_not_of('0', e - 1);
    std::string mant = s.substr(0, last + 1), ex = s.substr(e);
    if (!mant.empty() && mant.back() == '.') mant.pop_back();
    switch (rnd.Below(4)) {
    case 0: break;                                            // exactly halfway
    case 1: mant += (mant.find('.') == std::string::npos ? ".0" : "") + std::string(rnd.Below(20), '0') + "1"; break;  // just above
    case 2: if (mant.size() > 3) mant.pop_back(); break;     // cut short: just below (for these digits)
    default: mant += Digits(rnd.Below(5)); break;
    }
    std::string t = (rnd.Below(3) == 0 ? "-" : "") + mant + ex;
    return t;
}

}  // namespace

int main() {
    const int kCount = 100000;
    {
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !CheckTolerant(Tolerant());
        ReportCount("generated texts", kCount, bad);
    }
    {
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !CheckTolerant(Damaged(Tolerant()));
        ReportCount("damaged texts", kCount, bad);
    }
    {
        int bad = 0;
        for (int i = 0; i < kCount; ++i) {
            std::string t;
            for (uint32_t k = 0, n = rnd.Below(12); k < n; ++k) t += char(rnd.Next() >> 56);
            bad += !CheckTolerant(t);
        }
        ReportCount("random bytes", kCount, bad);
    }
    {
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !CheckF32(Decimal());
        ReportCount("strtof: decimals", kCount, bad);
        ReportCrtWrong("strtof: decimals");
    }
    {
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !CheckF32(Midpoint());
        ReportCount("strtof: halfway points", kCount, bad);
        ReportCrtWrong("strtof: halfway points");
    }
    {
        // Every float written with 9 significant digits (always enough to read back) and with the shortest %g.
        int bad = 0, n = 0;
        for (int i = 0; i < kCount; ++i) {
            uint32_t b = uint32_t(rnd.Next() >> 33);
            if (b >= 0x7F800000u) continue;
            float f;
            std::memcpy(&f, &b, 4);
            char buf[64];
            std::snprintf(buf, sizeof buf, rnd.Below(2) ? "%.9g" : "%.8e", double(f));
            bad += !CheckF32(buf);
            ++n;
        }
        ReportCount("strtof: floats written out", n, bad);
        ReportCrtWrong("strtof: floats written out");
    }
    if (TimingWanted()) {
        std::vector<std::string> in;
        for (int i = 0; i < 10000; ++i) in.push_back(Decimal());
        volatile uint64_t sink = 0;
        double ta = BestSeconds([&] { for (auto& s : in) { float v = 0; sink = sink + okay::ParseTolerantFloat(s, v); } });
        double tb = BestSeconds([&] { for (auto& s : in) { float v = 0; sink = sink + okay_tolerant_parse_float(P(s), s.size(), &v); } });
        TimingLine("TolerantFloat", ta, tb, double(in.size()), "call");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
