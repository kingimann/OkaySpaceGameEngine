// Round 42: new (std::nothrow) T[n] and T() ([new.delete], [expr.new] p17), and a function template
// with a std::initializer_list<unsigned> parameter (nothing to deduce there) called with a braced list.
// Round 41 refused both ("expected ')'", "no function template fits").
#include <cstdio>
#include <memory>
#include <new>
#include <string>
#include <initializer_list>
struct Slot { int v = 7; };
template <class F> static int Every(F &&read, const std::string &good, std::initializer_list<unsigned> values, std::size_t step = 1) {
    int n = 0;
    for (unsigned v : values) n += read(good) + (int)v + (int)step;
    return n;
}
static int ReadB(const std::string &s) { return (int)s.size(); }
int main() {
    std::unique_ptr<Slot[]> s;
    s.reset(new (std::nothrow) Slot[3]);
    Slot *one = new (std::nothrow) Slot();
    std::printf("%d %d %d\n", s[2].v, one->v, Every(ReadB, "abc", {0u, 1u, 3u}));
    delete one;
    return 0;
}
