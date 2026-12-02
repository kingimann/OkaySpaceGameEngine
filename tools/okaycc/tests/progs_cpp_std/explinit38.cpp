// Direct-initialization T x(e); ([dcl.init] p16-p17): of a scalar it is (T)e and may use an explicit
// conversion function ([class.conv.fct] p2); of a class, the copy constructor's reference binds to
// the result of a conversion function of e's class, explicit ones included ([over.match.copy] p1.2).
// Copy-initialization T x = e; of a class without constructors uses a non-explicit conversion
// function to it ([dcl.init] p17.6.3). And a conversion function to a class named by its bare name.
#include <cstdio>
#include <string>
struct W {
    int v;
    explicit operator std::string() const { return "w" + std::to_string(v); }
    explicit operator int() const { return v * 3; }
};
struct P {
    int x;
    P(int a) : x(a) {}
};
struct Q {
    int q;
    explicit operator P() const { return P(q + 100); }
};
struct Agg {
    int a, b;
};
struct R {
    int r;
    operator Agg() const { return Agg{r, r * 2}; }
};
int main() {
    W w{7};
    std::string s(w);
    int n(w);
    Q q{5};
    P p(q);
    std::printf("%s %d %d\n", s.c_str(), n, p.x);
    std::string t{w};
    std::printf("%s\n", t.c_str());
    int k = 4;
    int m(5), m2(k + 1), m3((k));
    long l(k);
    double d(k / 3.0);
    char c('x');
    const int ci(m * 2);
    auto au(k * 10);
    std::printf("%d %d %d %ld %.3f %c %d %d\n", m, m2, m3, l, d, c, ci, au);
    R r{6};
    Agg g = r;
    Agg g2(r);
    std::printf("%d %d %d %d\n", g.a, g.b, g2.a, g2.b);
    P p2(p);
    std::printf("%d\n", p2.x);
    return 0;
}
