// Round 42: rnd::Chance(g, p) for a function template in namespace okay::rnd, with using namespace
// okay; ([namespace.udir] p2, [basic.lookup.qual] p1: the nested namespace is found through the
// directive). Round 41 said "undeclared identifier 'rnd::Chance'".
#include <cstdio>
namespace okay {
namespace rnd {
template <class G> bool Chance(G &g, float p) { return g.v * 100.0f < p; }
inline int Plain(int x) { return x + 1; }
}  // namespace rnd
}  // namespace okay
using namespace okay;
struct Gen { float v = 0.05f; };
int main() {
    Gen g;
    int hits = 0;
    for (int i = 0; i < 3; ++i) hits += rnd::Chance(g, 10.0f);
    std::printf("%d %d\n", hits, rnd::Plain(4));
    return 0;
}
