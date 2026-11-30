// A namespace-scope using-directive holds from its place in the file on ([namespace.udir] p2):
// g1 is before it and calls ::f(long).
#include <cstdio>
namespace N { int f(int) { return 1; } }
int f(long) { return 2; }
int g1() { return f(3); }
using namespace N;
int g2() { return f(3); }
namespace M { int k = 5; }
int k2() ;
using namespace M;
int k2() { return k; }
int main() {
    std::printf("%d %d %d\n", g1(), g2(), k2());
    return 0;
}
