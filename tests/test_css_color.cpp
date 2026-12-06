// okay::csscolor::Parse (engine/include/okay/Core/CssColor.hpp): a NUL byte inside a colour function's argument. The
// unit used to be read with std::string(const char*), which stops at the NUL, so "10\0px" counted as the plain number
// 10 and the rest of the word was ignored; the unit is now the whole rest of the word ("\0px": not a unit, so no
// colour). Found by the OkayScript port's comparison (tests/okayscript_compare/interop/css_color_compare.cpp, design
// note 86). Also a few ordinary colours, so the fix changed nothing else. Our own code.
#include "test_framework.hpp"
#include "okay/Core/CssColor.hpp"
#include <string>

namespace cc = okay::csscolor;

static bool Same(const cc::Rgba& c, int r, int g, int b, int a) { return c.r == r && c.g == g && c.b == b && c.a == a; }

int main() {
    RUN_SUITE("css_color");
    cc::Rgba c;
    // A NUL inside an argument: not a colour, and `out` stays as it was.
    c = cc::Rgba{1, 2, 3, 4};
    CHECK(!cc::Parse(std::string("rgb(10\0px, 0, 0)", 17), c));
    CHECK(Same(c, 1, 2, 3, 4));
    CHECK(!cc::Parse(std::string("hsl(120\0, 100%, 50%)", 21), c));
    CHECK(!cc::Parse(std::string("rgba(1, 2, 3, 0.5\0%)", 20), c));
    // Ordinary colours still read as before.
    CHECK(cc::Parse("rgb(10, 0, 0)", c) && Same(c, 10, 0, 0, 255));
    CHECK(cc::Parse("rgb(100% 0% 50% / 50%)", c) && Same(c, 255, 0, 128, 128));
    CHECK(cc::Parse("hsl(120deg, 100%, 25%)", c) && Same(c, 0, 128, 0, 255));
    CHECK(cc::Parse("RGBA(1 2 3 / 0.5)", c) && Same(c, 1, 2, 3, 128));
    CHECK(cc::Parse("#f80", c) && Same(c, 255, 136, 0, 255));
    CHECK(cc::Parse("rebeccapurple", c) && Same(c, 102, 51, 153, 255));
    CHECK(!cc::Parse("rgb(10px, 0, 0)", c));
    TEST_MAIN_RESULT();
}
