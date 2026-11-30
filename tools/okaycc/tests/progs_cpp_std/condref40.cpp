// Round 40 (silent wrong code in round 39): f(c ? y : x) with f taking a float & bound the reference
// to a copy of the chosen operand, so f set the copy ([expr.cond] p4-p5: a conditional of two
// lvalues of one type is an lvalue). Browser/Css.cpp's ParseTransform read scale(2) as 1 (two
// checks of the engine's test_browser_css failed). Class operands were already bound in place.
#include <cstdio>
#include <string>
static bool setTo(float& v, float x) { v = x; return true; }
int main() {
    float x = 1, y = 1;
    bool which = false;
    setTo(which ? y : x, 5);
    auto lam = [&](const std::string& a, float& v) { v = (float)a.size(); return true; };
    std::string name = "scale";
    lam("abc", name == "scaley" ? y : x);
    std::printf("%g %g\n", x, y);
    int a = 0, b = 0;
    (which ? a : b) = 7;
    int& r = !which ? a : b;
    r = 9;
    std::printf("%d %d\n", a, b);
    return 0;
}
