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
    TEST_MAIN_RESULT();
}
