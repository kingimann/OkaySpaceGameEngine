// Round 42: rnd::Chance(g, p) for a function template in namespace okay::rnd, with using namespace
// okay; ([namespace.udir] p2, [basic.lookup.qual] p1: the nested namespace is found through the
// directive), and ed25519::Seed for an alias in okayac::ed25519 with using namespace okayac; in an
// unnamed namespace. Round 41 said "undeclared identifier 'rnd::Chance'" and "expected ';'".
#include <array>
#include <cstdint>
#include <cstdio>
namespace okay {
namespace rnd {
template <class G> bool Chance(G &g, float p) { return g.v * 100.0f < p; }
inline int Plain(int x) { return x + 1; }
}  // namespace rnd
}  // namespace okay
using namespace okay;
namespace okayac {
namespace ed25519 {
using Seed = std::array<std::uint8_t, 32>;
struct Key { int v = 4; };
inline int Use(const Seed &s) { return s[0] + 1; }
}  // namespace ed25519
}  // namespace okayac
namespace {
using namespace okayac;
int Part() {
    ed25519::Seed seed;
    seed.fill(2);
    ed25519::Key k;
    return ed25519::Use(seed) + k.v;
}
}  // namespace
struct Gen { float v = 0.05f; };
int main() {
    Gen g;
    int hits = 0;
    for (int i = 0; i < 3; ++i) hits += rnd::Chance(g, 10.0f);
    std::printf("%d %d %d\n", hits, rnd::Plain(4), Part());
    return 0;
}
