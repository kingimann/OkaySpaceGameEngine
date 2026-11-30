// Round 42: a function's name given to a template's F && or const F & parameter (a function is an
// lvalue, [expr.prim.id.unqual] p2, [temp.deduct.call] p3). Round 41 stopped with "a reference
// argument must be an lvalue".
#include <cstdio>
#include <string>
static int Read3(const std::string &s) { return (int)s.size(); }
namespace rd { int ReadX(const std::string &s) { return (int)s.size() * 2; } }
template <class F> static void Try(F &&read, const std::string &bytes) { std::printf("%d\n", read(bytes)); }
template <class F> static void Try2(const F &read, const std::string &bytes) { std::printf("%d\n", read(bytes)); }
int main() {
    std::string good = "abcdef";
    for (std::size_t n = 0; n < 3; ++n) Try(Read3, good.substr(0, n));
    Try(rd::ReadX, good);
    Try(&Read3, good);
    Try2(Read3, good);
    return 0;
}
