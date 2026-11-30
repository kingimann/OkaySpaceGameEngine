// Default arguments added by a later declaration or by the definition ([dcl.fct.default] p4): static f(a, b);
// then static f(a, b = 7) {..} and a call f(3).
#include <cstdio>
static int f(int a, int b);
int g(int a, int b, int c);
int g(int a, int b, int c = 30);
int g(int a, int b = 20, int c);
int use1() { return f(1, 2); }
static int f(int a, int b = 7) { return a * 100 + b; }
int g(int a, int b, int c) { return a + b + c; }
namespace N {
int h(int x);
int h(int x = 4);
}
int N::h(int x) { return x * 3; }
struct S {
    int m(int a, int b = 5);
};
int S::m(int a, int b) { return a - b; }
int main() {
    S s;
    std::printf("%d %d %d %d %d %d\n", use1(), f(3), g(1), g(1, 2), N::h(), s.m(9));
    return 0;
}
