// okay::CommandLine's number getters (engine/src/Core/CommandLine.cpp): a value with a NUL byte inside. The number used
// to be read with strtol/strtod and accepted when they stopped at a NUL (`*end == '\0'`), so "5\0x" counted as 5 and the
// rest was ignored; now the whole value must be the number. Found by the OkayScript port's comparison
// (tests/okayscript_compare/interop/command_line_compare.cpp, design note 87). Also ordinary values, so the fix changed
// nothing else. And the range rules, the same on every platform (they were the C library's: MinGW's strtod accepted a
// hexadecimal subnormal glibc refuses, and `long` is 32 bits on Windows): subnormal results, nonzero texts that round to
// zero and finite texts that overflow are refused; whole numbers are 64-bit. Found by the comparison running on real
// Windows. Our own code.
#include "test_framework.hpp"
#include "okay/Core/CommandLine.hpp"
#include <string>
#include <vector>

int main() {
    RUN_SUITE("command_line_strict");
    okay::CommandLine cl;
    cl.Value("width", "N").Value("scale", "X").Value("good", "N").Value("half", "X");
    CHECK(cl.Parse(std::vector<std::string>{"--width=" + std::string("5\0x", 3), "--scale=" + std::string("2.5\0", 4),
                                            "--good=12", "--half=0.5"}));
    CHECK(cl.GetInt("width", 7) == 7);
    CHECK(cl.GetFloat("scale", 1.0f) == 1.0f);
    int w = 3;
    CHECK(!cl.TryGetInt("width", 0, 100, w) && w == 3);
    float s = 0.25f;
    CHECK(!cl.TryGetFloat("scale", 0.0f, 10.0f, s) && s == 0.25f);
    // ordinary values still read
    CHECK(cl.GetInt("good", 7) == 12);
    CHECK(cl.GetFloat("half", 1.0f) == 0.5f);
    int g = 0;
    CHECK(cl.TryGetInt("good", 0, 100, g) && g == 12);

    // Floats: one rule on every platform, judged from the value (not from the C library's ERANGE).
    auto readsAs = [](const std::string& text, float def) {
        okay::CommandLine c;
        c.Value("v", "X");
        c.Parse(std::vector<std::string>{"--v=" + text});
        return c.GetFloat("v", def);
    };
    // subnormal results are out of range, exact or not (MinGW's strtod accepted these three without ERANGE)
    CHECK(readsAs("-0xb8b596ecbC733A0Fp-1098", 0.5f) == 0.5f);
    CHECK(readsAs("0x8B.bb92p-1076", 0.5f) == 0.5f);
    CHECK(readsAs("-0x2C38p-1081", 0.5f) == 0.5f);
    CHECK(readsAs("0x1p-1074", 0.5f) == 0.5f);   // exact: glibc's strtod gives no ERANGE; still refused
    CHECK(readsAs("1e-310", 0.5f) == 0.5f);
    // a nonzero text that rounds to zero; an overflow
    CHECK(readsAs("1e-400", 0.5f) == 0.5f);
    CHECK(readsAs("-0x1p-1200", 0.5f) == 0.5f);
    CHECK(readsAs("1e309", 0.5f) == 0.5f);
    CHECK(readsAs("-0x1p1024", 0.5f) == 0.5f);
    // in range: the smallest normal double, zeros written as zeros, the infinity words, ordinary numbers
    CHECK(readsAs("0x1p-1022", 0.5f) == 0.0f);   // 2^-1022 as a float is 0
    CHECK(readsAs("2.2250738585072014e-308", 0.5f) == 0.0f);
    CHECK(readsAs("0x0.000p-5000", 0.5f) == 0.0f);
    CHECK(readsAs("-0.000e-999", 0.5f) == 0.0f);
    CHECK(readsAs("inf", 0.5f) > 3.0e38f);
    CHECK(readsAs("-Infinity", 0.5f) < -3.0e38f);
    CHECK(readsAs("0X1.8P3", 0.5f) == 12.0f);
    CHECK(readsAs(" 2.5", 0.5f) == 2.5f);
    CHECK(readsAs("nan", 0.5f) == 0.5f);

    // Whole numbers: 64-bit on every platform (long is 32 bits on Windows); GetInt still keeps to the int range.
    okay::CommandLine n;
    n.Value("big", "N").Value("neg", "N").Value("huge", "N");
    CHECK(n.Parse(std::vector<std::string>{"--big=2147483648", "--neg=-2147483648", "--huge=9223372036854775808"}));
    CHECK(n.GetInt("big", 7) == 7);
    CHECK(n.GetInt("neg", 7) == -2147483647 - 1);
    CHECK(n.GetInt("huge", 7) == 7);
    int b = 3;
    CHECK(!n.TryGetInt("big", 0, 2147483647, b) && b == 3);
    TEST_MAIN_RESULT();
}
