// Link-and-run test of the model readers' shared text helpers (Round 39): engine/src/Render/TextReaderUtil.hpp (token
// splitting, the number readers ToDouble, ScanToDouble and ToInt, UTF-16 to UTF-8 and the byte-order marks, the parent
// ordering of bones), NumParse.hpp and DecimalToDouble.hpp (the exact fast decimal reader: a 64 x 64 -> 128-bit product,
// on okay-cl the _umul128 and _BitScanReverse64 path, on g++ the __int128 one) and PolygonTriangulate.hpp (fans and ear
// clipping). Built by okay-cl (/O0 /O1 /O2) and by MinGW g++, run under Wine; every double is printed as its bits, so the
// two outputs must be the same text, byte for byte. Written for this test; the expected values are worked out from the
// IEEE 754 binary64 format (the nearest double to each decimal) and checked by both builds agreeing.
#include "mini.hpp"
#include "Render/PolygonTriangulate.hpp"
#include "Render/TextReaderUtil.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::detail::txt;
using okay::detail::TriangulatePolygon;

namespace {
unsigned long long Bits(double d) {
    unsigned long long u = 0;
    std::memcpy(&u, &d, 8);
    return u;
}
void ShowDouble(const char* text) {
    double v = 0.0;
    const bool ok = ToDouble(text, v);
    std::printf("%s -> %d %016llx\n", text, ok ? 1 : 0, ok ? Bits(v) : 0ull);
}
// sscanf (Round 40: okay-ms's runtime had none, and ImageDecode.cpp's HDR reader names it), in the forms the engine
// uses (dates, "%f %f %f", "%d x %d", "(%d)%n", "%lld:%lld:%lld%c%lld") and the rest of ISO/IEC 9899 7.21.6.2 that the
// runtime has: widths, %*, %i with a prefix, %x, %o, %s, %c, scan sets, %n, %%, and where matching stops.
void TestSscanf() {
    RUN_SUITE("sscanf");
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
    int n = std::sscanf("2026-11-28T09:05:59Z", "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se);
    std::printf("date %d: %d %d %d %d %d %d\n", n, y, mo, d, h, mi, se);
    CHECK(n == 6 && y == 2026 && mo == 11 && se == 59);
    float f1 = 0, f2 = 0, f3 = 0;
    n = std::sscanf("  1.5 -2.25e1\t3", "%f %f %f", &f1, &f2, &f3);
    std::printf("floats %d: %016llx %016llx %016llx\n", n, Bits(f1), Bits(f2), Bits(f3));
    CHECK(n == 3 && f1 == 1.5f && f2 == -22.5f && f3 == 3.0f);
    double dv = 0;
    n = std::sscanf("6.02214076e23x", "%lf", &dv);
    std::printf("double %d: %016llx\n", n, Bits(dv));
    CHECK(n == 1 && dv == 6.02214076e23);
    int w = 0, hh = 0;
    n = std::sscanf("640 x 480", "%d x %d", &w, &hh);
    CHECK(n == 2 && w == 640 && hh == 480);
    n = std::sscanf("-Y 12 +X 34", "-Y %d +X %d", &hh, &w);
    CHECK(n == 2 && hh == 12 && w == 34);
    int a = 0, b = 0, used = 0;
    n = std::sscanf("(3)(41)rest", "(%d)(%d)%n", &a, &b, &used);
    std::printf("parens %d: %d %d %d\n", n, a, b, used);
    CHECK(n == 2 && a == 3 && b == 41 && used == 7);
    long long t1 = 0, t2 = 0, t3 = 0, t4 = 0;
    char sep = 0;
    n = std::sscanf("12:34:56.789", "%lld:%lld:%lld%c%lld", &t1, &t2, &t3, &sep, &t4);
    std::printf("time %d: %lld %lld %lld %c %lld\n", n, t1, t2, t3, sep, t4);
    CHECK(n == 5 && t3 == 56 && sep == '.' && t4 == 789);
    unsigned x = 0, o = 0;
    int i1 = 0, i2 = 0, i3 = 0;
    n = std::sscanf("ff 0x1A 017 -12 077", "%x %i %i %i %o", &x, &i1, &i2, &i3, &o);
    std::printf("bases %d: %u %d %d %d %u\n", n, x, i1, i2, i3, o);
    CHECK(n == 5 && x == 255 && i1 == 26 && i2 == 15 && i3 == -12 && o == 63);
    char word[16] = {0}, rest[16] = {0}, two[3] = {0};
    int skipped = 0;
    n = std::sscanf("12345 hello-world tail", "%*d %5s%[^ ] %2c", word, rest, two);
    std::printf("text %d: [%s] [%s] [%c%c]\n", n, word, rest, two[0], two[1]);
    CHECK(n == 3 && std::strcmp(word, "hello") == 0 && std::strcmp(rest, "-world") == 0 && two[0] == 't');
    n = std::sscanf("100%done", "%d%%%n", &skipped, &used);
    CHECK(n == 1 && skipped == 100 && used == 4);
    n = std::sscanf("abc", "%d", &a);
    CHECK(n == 0);
    n = std::sscanf("", "%d", &a);
    CHECK(n == -1);
    n = std::sscanf("   ", "%d", &a);
    CHECK(n == -1);
    n = std::sscanf("7 apples", "%d oranges", &a);
    CHECK(n == 1 && a == 7);
    n = std::sscanf("123456", "%3d%2d", &a, &b);
    CHECK(n == 2 && a == 123 && b == 45);
    short sh = 0;
    unsigned char uc = 0;
    n = std::sscanf("-300 200", "%hd %hhu", &sh, &uc);
    CHECK(n == 2 && sh == -300 && uc == 200);
    std::printf("sscanf done %d %d\n", a, b);
}
// snprintf of floating values (Round 40): the binary64 value converted exactly and rounded half to even, in every
// conversion of ISO/IEC 9899 7.21.6.1 (f F e E g G with the flags, widths and precisions), and the length snprintf
// returns when the text does not fit (7.21.6.5). Before, okay-ms's runtime truncated ("%.4f" of 0.12345 was 0.1234),
// read the whole part as an int and had no %e or %g; the text here must be the same as MinGW's.
void TestPrintf() {
    RUN_SUITE("printf");
    static const double kValues[] = {0.0, -0.0, 1.0, -1.0, 0.5, 1.5, 2.5, 0.125, 0.12345, 2.675, 1.0 / 3.0, 2.0 / 3.0,
                                     123.456, 1e10, 3000000000.0, 9007199254740993.0, 1e21, 1.7976931348623157e308,
                                     -1e-7, 4.9e-324, 2.2250738585072014e-308, 0.1, 0.3, 99.995, 999999.5, 1e-5,
                                     123456789.0, 6.02214076e23, 1e100, 0.000123456};
    static const char* const kFormats[] = {"%f", "%.0f", "%.2f", "%.4f", "%.10f", "%e", "%.0e", "%.3e", "%E", "%g",
                                           "%.0g", "%.3g", "%.10g", "%.17g", "%G", "%#g", "%#.0f", "%+.2e", "% .3f",
                                           "%12.4f", "%-12.3e|", "%012.3f", "%+g"};
    char buf[512];
    for (const char* f : kFormats) {
        std::printf("%-6s", f);
        for (double v : kValues) {
            std::snprintf(buf, sizeof(buf), f, v);
            std::printf(" %s", buf);
        }
        std::printf("\n");
    }
    std::snprintf(buf, sizeof(buf), "%.3f", 1e308);
    std::printf("big %s\n", buf);
    std::snprintf(buf, sizeof(buf), "%.30e", 4.9e-324);
    std::printf("tiny %s\n", buf);
    const double inf = 1e308 * 10.0;
    std::snprintf(buf, sizeof(buf), "%f %e %g %F %E %G %8.2f|", inf, -inf, inf, inf, -inf, inf, inf);
    std::printf("inf %s\n", buf);
    char small[8];
    const int n = std::snprintf(small, sizeof(small), "%d and %.3f", 123456, 2.5);
    std::printf("cut %d [%s]\n", n, small);
    CHECK(n == 16 && std::strcmp(small, "123456 ") == 0);
    std::snprintf(buf, sizeof(buf), "%.4f %.0f %.2f %g %e", 0.12345, 2.5, 99.995, 100000.0, 0.0);
    std::printf("%s\n", buf);
    CHECK(std::strcmp(buf, "0.1235 2 100.00 100000 0.000000e+00") == 0);
}
}  // namespace

int main() {
    RUN_SUITE("text readers");
    // Plain decimals of every length the fast path takes, signs, exponents, and ones it hands to strtod.
    static const char* const kNumbers[] = {
        "0", "1", "-1", "0.5", "0.1", "0.2", "0.3", "1.5", "-2.25", "3.14159265358979", "2.718281828459045",
        "123456789", "1234567890123456789", "12345678901234567890", "0.000001", "1e10", "1e-10", "6.02214076e23",
        "-1.7976931348623157e308", "4.9e-324", "1e15", "1e16", "-1e15", "999999999999999.9", "0.30000000000000004",
        "100", "1.0", "+7", "007", "1.", ".5", "-.25", "5e-1", "2.5E+3", "1e", "abc", "1x", "--1", "", "1.2.3",
        "9007199254740993", "0.1000000000000000055511151231257827", "1.00000000000000011102230246251565404236316680908203125"};
    for (const char* t : kNumbers) ShowDouble(t);
    double v = 0.0;
    CHECK(ToDouble("0.5", v) && v == 0.5);
    CHECK(ToDouble("-2.25", v) && v == -2.25);
    CHECK(!ToDouble("1e16", v));  // outside +-1e15
    CHECK(!ToDouble("abc", v) && !ToDouble("", v));
    // ScanToDouble reads one token and leaves the pointer after it.
    const std::string line = "1.25 -3 4e2 x 0.0625";
    const char* p = line.data();
    const char* e = line.data() + line.size();
    std::vector<unsigned long long> seen;
    while (p < e) {
        while (p < e && IsWs(*p)) ++p;
        if (p >= e) break;
        double d = 0.0;
        if (ScanToDouble(p, e, d)) seen.push_back(Bits(d));
        else seen.push_back(1);
    }
    CHECK(seen.size() == 5);
    for (unsigned long long b : seen) std::printf("scan %016llx\n", b);
    long long n = 0;
    CHECK(ToInt("-42", n) && n == -42);
    CHECK(ToInt("+2147483647", n) && n == 2147483647);
    CHECK(!ToInt("12a", n) && !ToInt("", n) && !ToInt("-", n));
    // Splitting on white space.
    const std::vector<std::string> parts = Split("  v 1.0\t2.0  3.0 \r\n");
    CHECK(parts.size() == 4 && parts[0] == "v" && parts[3] == "3.0");
    std::printf("split %d [%s]\n", (int)parts.size(), parts.empty() ? "" : parts[1].c_str());
    CHECK(Lower("MiXeD Case") == "mixed case");
    std::size_t pos = 0, lineNo = 1;
    const std::string commented = "  # one\n\n # two\n  x";
    SkipSpaceAndLineComments(commented, pos, lineNo);
    std::printf("skip %d %d\n", (int)pos, (int)lineNo);
    // UTF-16 with a byte-order mark becomes UTF-8; a UTF-8 mark is dropped.
    std::string le;
    le += (char)0xFF; le += (char)0xFE;
    const unsigned short units[] = {'h', 'i', 0x00E9, 0x20AC, 0xD83D, 0xDE00};
    for (unsigned short u : units) { le += (char)(u & 0xFF); le += (char)(u >> 8); }
    bool converted = false;
    std::string why;
    CHECK(NormalizeEncoding(le, converted, why, 1 << 20) && converted);
    std::printf("utf8 %d:", (int)le.size());
    for (char c : le) std::printf(" %02x", (unsigned)(unsigned char)c);
    std::printf("\n");
    std::string bom = "\xEF\xBB\xBFtext";
    CHECK(NormalizeEncoding(bom, converted, why, 1 << 20) && bom == "text");
    std::string odd = "\xFF\xFE" "a";
    CHECK(!NormalizeEncoding(odd, converted, why, 1 << 20) && !why.empty());
    // Bones: parents first, a loop cut.
    std::vector<int> par = {2, -1, 1, 4, 3, 1};
    std::vector<int> order;
    const int cut = OrderParentsFirst(par, order);
    std::printf("order cut %d:", cut);
    for (int i : order) std::printf(" %d", i);
    std::printf("\n");
    CHECK(cut == 1 && order.size() == 6);
    // Triangulation: a convex quad is fanned, a concave L-shape is ear clipped.
    std::vector<std::array<int, 3>> tris;
    TriangulatePolygon({Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(1, 1, 0), Vec3(0, 1, 0)}, tris);
    CHECK(tris.size() == 2);
    const std::vector<Vec3> ell = {Vec3(0, 0, 0), Vec3(2, 0, 0), Vec3(2, 1, 0), Vec3(1, 1, 0), Vec3(1, 2, 0), Vec3(0, 2, 0)};
    std::vector<std::array<int, 3>> ltris;
    TriangulatePolygon(ell, ltris);
    CHECK(ltris.size() == 4);
    for (const auto& t : ltris) std::printf("tri %d %d %d\n", t[0], t[1], t[2]);
    double area = 0.0;
    for (const auto& t : ltris) {
        const Vec3 a = ell[(size_t)t[0]], b = ell[(size_t)t[1]], c = ell[(size_t)t[2]];
        area += 0.5 * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    }
    CHECK_NEAR(area, 3.0, 1e-9);
    std::printf("area %lld\n", mini::Micro(area));
    TestSscanf();
    TestPrintf();
    TEST_MAIN_RESULT();
}
