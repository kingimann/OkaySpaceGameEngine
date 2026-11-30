// A generic lambda's own parameters and the locals of its outermost block are not captures, even
// where the function around it has names of theirs ([expr.prim.lambda.capture] p7).
#include <cstdio>
struct A { int v = 1; };
struct B { int v = 2; };
struct Ctx { int b = 5; };
struct Host {
    A a;
    B bb;
    int total = 0;
    void Run(Ctx &c) {
        auto &b = c.b;
        auto each = [this](auto fn) {
            if (auto *c = &a) fn(c);
            if (auto *c = &bb) fn(c);
        };
        each([&](auto *c) { total += c->v + b; });
        int k = 100;
        auto g = [&](auto x) {
            int k = 7;
            return x + k + b;
        };
        total += g(1) + k;
    }
};
int main() {
    Ctx c;
    Host h;
    h.Run(c);
    std::printf("%d\n", h.total);
    return 0;
}
