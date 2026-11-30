// Brace elision into std::array of a class with constructors ([dcl.init.aggr] p16, [array.overview]):
// every element is initialized, in a declaration, a temporary and push_back({..}).
#include <cstdio>
#include <array>
#include <string>
#include <vector>
static int live = 0;
struct D {
    int v;
    std::string s;
    D(int x) : v(x), s(std::to_string(x)) { ++live; }
    D(const D &o) : v(o.v), s(o.s) { ++live; }
    ~D() { --live; }
};
struct V {
    float x = 0, y = 0, z = 0;
    V() = default;
    V(float a, float b, float c) : x(a), y(b), z(c) {}
};
struct Cell { int x, y, z; };
static int Count() {
    static const std::array<Cell, 3> N{{{1, 0, 0}, {-1, 0, 0}, {0, 2, 0}}};  // (a constant: stays plain data)
    return N[0].x + N[1].x + N[2].y;
}
int main() {
    auto P = [&](int i, int j) { return V((float)i, (float)j, 0); };
    std::array<V, 3> g = {P(5, 5), P(6, 6), P(7, 7)};
    std::array<V, 2> h{V(1, 2, 3), V(4, 5, 6)};
    std::printf("%g %g %g %g\n", g[0].x, g[2].x, h[0].z, h[1].y);
    std::vector<std::array<V, 3>> out;
    out.push_back({P(0, 1), P(1, 1), P(0, 2)});
    std::vector<std::array<V, 3>> f;
    f.assign(2, std::array<V, 3>{V{0, 0, 0}, V{1, 1, 1}, V{2, 2, 2}});
    std::printf("%g %g %g %d\n", out[0][1].x, out[0][2].y, f[1][2].z, (int)f.size());
    std::array<std::string, 3> s = {"a", "bb", "ccc"};
    std::printf("%s %s %d\n", s[1].c_str(), s[2].c_str(), (int)s[0].size());
    {
        std::array<D, 2> a = {D(1), D(2)};
        std::array<std::string, 4> s4 = {"p", "q"};
        std::printf("%d %d %s %d %s|%s|\n", a[1].v, live, a[0].s.c_str(), (int)s4[3].size(), s4[1].c_str(), s4[2].c_str());
    }
    std::printf("%d %d\n", live, Count());
    return 0;
}
