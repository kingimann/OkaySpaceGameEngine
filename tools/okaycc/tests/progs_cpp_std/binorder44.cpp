// The operands of an overloaded binary operator: g++ on x86-64 evaluates the right one first (the
// order is unspecified, [expr.call] p8); << and >> go left first and = and @= right first (C++17,
// [expr.shift] p4, [expr.ass] p1, [over.match.oper] p2). Round 44.
#include <cstdio>
#include <string>
#include <sstream>
struct V { int x; };
V operator+(V a, V b) { return V{a.x * 10 + b.x}; }
bool operator<(const V &a, const V &b) { return a.x < b.x; }
struct M {
    int x;
    M operator-(M o) const { return M{x * 10 + o.x}; }
    bool operator==(const M &o) const { return x == o.x; }
    M &operator+=(const M &o) { x = x * 10 + o.x; return *this; }
    M &operator=(int v) { x = x * 10 + v; return *this; }
};
struct L { int x; L &operator<<(int v) { x = x * 10 + v; return *this; } };
static int n = 0;
V mk() { return V{++n}; }
M mm() { return M{++n}; }
int ni() { return ++n; }
std::string s(const char *p) { std::printf("%s ", p); return p; }
M g;
M &gm() { std::printf("g "); return g; }
int main() {
    V r = mk() + mk();
    std::printf("%d\n", r.x);
    M q = mm() - mm();
    std::printf("%d\n", q.x);
    bool b = mk() < mk();
    std::printf("%d %d\n", b, n);
    std::string t = s("a") + s("b");
    std::printf("%s\n", t.c_str());
    std::string u = s("x") + "y" + s("z");
    std::printf("%s\n", u.c_str());
    bool w = s("p") == s("q");
    std::printf("%d\n", w);
    n = 0;
    V three = mk() + mk() + mk();
    std::printf("%d\n", three.x);
    M m{0};
    n = 0;
    M d = m - mm();
    std::printf("%d %d\n", d.x, n);
    n = 0;
    gm() += mm();
    std::printf("%d\n", g.x);
    gm() = ni();
    std::printf("%d\n", g.x);
    L l{0};
    n = 0;
    l << ni() << ni() << ni();
    std::printf("%d\n", l.x);
    std::ostringstream os;
    os << s("one") << s("two");
    std::printf("%s\n", os.str().c_str());
    std::string cat;
    cat += s("c1") + s("c2");
    std::printf("%s\n", cat.c_str());
    return 0;
}
