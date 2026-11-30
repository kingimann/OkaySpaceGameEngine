// Round 42: two declaration-or-expression cases ([dcl.ambig.res] p1): Bytes b(std::size_t(w) * h)
// declares an object (an operator after T(w) ends any parameter declaration), and (T<int>(&x) == ..)
// is a temporary in parentheses, not a cast to a type with a declarator "(&x)". Round 41 refused both
// ("expected ')'").
#include <cstdio>
#include <cstddef>
#include <vector>
using Bytes = std::vector<unsigned char>;
template <class T>
struct Alloc {
    int *arena;
    explicit Alloc(int *a) : arena(a) {}
    template <class U>
    bool operator==(const Alloc<U> &o) const { return arena == o.arena; }
};
#define CHECK(x) std::printf("%s %d\n", #x, (x) ? 1 : 0)
int main() {
    int w = 3, h = 2;
    Bytes b(std::size_t(w) * h * 4);
    int arena = 0;
    CHECK((Alloc<int>(&arena) == Alloc<double>(&arena)));
    std::printf("%d\n", (int)b.size());
    return 0;
}
