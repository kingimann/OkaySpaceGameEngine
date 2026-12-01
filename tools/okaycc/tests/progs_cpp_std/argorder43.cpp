// The arguments of a constructor written with parentheses go last to first, as a written call's (unspecified,
// [expr.call] p8; g++'s order on x86-64): T x(a, b), T(a, b), T x = T(a, b), new T(a, b), N::T(a, b) and
// Box<int>(a, b). A braced list's go first to last ([dcl.init.list] p4). Round 43 (round 42 did written calls only:
// engine fuzz tests that draw two random numbers in one constructor took another path than g++).
#include <cstdio>
static int n = 0;
static int r(const char *w) {
    std::printf("%s%d ", w, ++n);
    return n;
}
struct P {
    int a, b;
    P(int x, int y) : a(x), b(y) {}
};
namespace ns {
struct Q {
    int a, b, c;
    Q(int x, int y, int z) : a(x), b(y), c(z) {}
};
}  // namespace ns
template <class T>
struct Box {
    T a, b;
    Box(T x, T y) : a(x), b(y) {}
};
static int f(int a, int b) { return a * 10 + b; }
int main() {
    P p(r("a"), r("b"));
    std::printf("| %d %d\n", p.a, p.b);
    P q = P(r("a"), r("b"));
    std::printf("| %d %d\n", q.a, q.b);
    P *h = new P(r("a"), r("b"));
    std::printf("| %d %d\n", h->a, h->b);
    delete h;
    int s = P(r("a"), r("b")).a;
    std::printf("| %d\n", s);
    ns::Q w = ns::Q(r("x"), r("y"), r("z"));
    std::printf("| %d %d %d\n", w.a, w.b, w.c);
    Box<int> bx = Box<int>(r("u"), r("v"));
    std::printf("| %d %d\n", bx.a, bx.b);
    int t = f(r("c"), r("d"));
    std::printf("| %d\n", t);
    P u{r("a"), r("b")};
    std::printf("| %d %d\n", u.a, u.b);
    P v = P{r("a"), r("b")};
    std::printf("| %d %d\n", v.a, v.b);
    return 0;
}
