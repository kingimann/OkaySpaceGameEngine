// Round 34: an operator function named in full in a member access, x.operator+(y),
// p->operator[](i), f.operator()(a) ([over.oper] p1: the call is the same as the operator form).
#include <cstdio>
#include <string>
#include <vector>

struct V {
    int x;
    V operator+(const V &o) const { return V{x + o.x}; }
    bool operator==(const V &o) const { return x == o.x; }
    V &operator+=(int k) { x += k; return *this; }
    int operator[](int i) const { return x * 10 + i; }
    int operator()(int a, int b) const { return x * a - b; }
    bool operator<(const V &o) const { return x < o.x; }
};

int main() {
    V a{2}, b{5};
    V c = a.operator+(b);
    std::printf("%d %d %d\n", c.x, (int)a.operator==(b), (int)c.operator==(V{7}));
    a.operator+=(3).operator+=(4);
    std::printf("%d\n", a.x);
    V *p = &b;
    std::printf("%d %d %d\n", p->operator[](3), b.operator()(3, 1), (int)p->operator<(a));
    std::string s = "ab";
    s.operator+=("cd");
    std::vector<int> v{4, 5, 6};
    std::printf("%s %d\n", s.c_str(), v.operator[](2));
    return 0;
}
