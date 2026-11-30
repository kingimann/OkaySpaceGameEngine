// Round 42: new T() in an if condition whose branch is a block (the CHECK macro of the engine's
// tests): the hidden local that holds the new object is declared before the if, not inside the
// block. Round 41 put it in the block and said "undeclared identifier '__new6'" (test_modeling_more).
#include <cstdio>
#include <vector>
struct Mesh { std::vector<int> v; Mesh() : v(3, 1) {} };
struct R { int moved; };
static R Wrap(Mesh &m, const std::vector<int> &sel, const Mesh &t, int k, float off = 0.0f) { return R{(int)m.v.size() + k + (int)sel.size() + (int)off + (int)t.v.size()}; }
static int checks = 0;
#define CHECK(cond) do { ++checks; if (!(cond)) { std::printf("FAIL %s\n", #cond); } } while (0)
int main() {
    Mesh cube;
    CHECK(Wrap(*new Mesh(), {}, cube, 0).moved == 6);
    std::printf("%d\n", checks);
    return 0;
}
