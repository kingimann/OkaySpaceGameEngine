// A pointer converts to bool ([conv.bool]): null is false, anything else true, also when its low
// byte is zero, in an initialization, an assignment, an argument and a return.
#include <cstdio>
static int g(bool b) { return b ? 7 : 8; }
static bool r(int *p) { return p; }
struct G { template <typename T> T *Get() { return (T *)p; } void *p = nullptr; };
struct S {};
int main() {
    long big = 0x100;
    int *p = (int *)big;
    bool b = p;
    bool c;
    c = p;
    int *q = nullptr;
    bool d = q;
    std::printf("%d %d %d %d\n", b, c, d, g(p));
    G gg;
    auto h = [](G *g) -> bool { if (!g) return false; return g->Get<S>(); };
    gg.p = &big;
    std::printf("%d %d %d\n", r(p), r(nullptr), h(&gg));
    return 0;
}
