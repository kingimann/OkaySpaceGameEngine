// Round 42: the arguments of a written call are evaluated last to first, as g++ does on x86-64
// (their order is unspecified, [expr.call] p8); the object of a member call comes first, and the
// operands of + and * stay left to right. Round 41 went first to last, so engine fuzz tests whose
// mutations call a random generator twice in one call (std::swap(w[r()], w[r()])) differed from g++.
#include <cstdio>
#include <string>
#include <utility>
#include <vector>
static int n = 0;
static int g(int x) { std::printf("g%d ", x); return ++n; }
static void f3(int a, int b, int c) { std::printf("| %d %d %d\n", a, b, c); }
struct S { void m(int a, int b) { std::printf("| m %d %d\n", a, b); } int v[4] = {0, 1, 2, 3}; };
static std::string str(int x) { std::printf("s%d ", x); return std::to_string(x); }
static void fs(std::string a, int b, const std::string &c) { std::printf("| %s %d %s\n", a.c_str(), b, c.c_str()); }
struct S2 { int k = 0; S2 &self(int t) { std::printf("self%d ", t); return *this; } void m(int a, int b) { std::printf("| m %d %d\n", a, b); } };
static S2 s0;
static S2 &get() { std::printf("get "); return s0; }
static unsigned long h(int x) { std::printf("h%d ", x); return (unsigned long)(++n % 3); }
static void strings() {
    std::string w = "abcdefghij";
    w.erase(h(1), 1 + h(2));
    w.insert(h(3), "XY", 1);
    w.insert(h(4), w.substr(h(5), h(6)));
    w[h(7)] = char('A' + h(8));
    std::printf("| %s\n", w.c_str());
}
static int main2() {
    get().m(g(1), g(2));
    s0.self(g(3)).m(g(4), g(5));
    std::vector<int> v;
    v.insert(v.begin(), g(6));
    std::printf("| %d\n", v[0]);
    return 0;
}

int main() {
    f3(g(1), g(2), g(3));
    S s;
    s.m(g(4), g(5));
    fs(str(6), g(7), str(8));
    std::swap(s.v[g(9) % 4], s.v[g(10) % 4]);
    int x = g(11) + g(12) * g(13);
    std::printf("| %d\n", x);
    strings();
    return main2();
}
