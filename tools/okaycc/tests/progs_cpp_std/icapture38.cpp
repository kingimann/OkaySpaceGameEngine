// An init-capture named like a standard function template (prev, next, swap) is the closure's
// variable in the body ([expr.prim.lambda.capture] p6), not std::prev.
#include <cstdio>
#include <functional>
#include <iterator>
#include <vector>
struct Claim { int damage = 5; };
int main() {
    std::function<bool(Claim &)> old = [](Claim &c) { return c.damage < 10; };
    auto check = [prev = old, next = 3](Claim &h) {
        if (prev && !prev(h)) return false;
        h.damage += next;
        return true;
    };
    Claim a, b;
    b.damage = 20;
    bool ra = check(a), rb = check(b);
    std::vector<int> v{1, 2, 3};
    std::printf("%d %d %d %d %d\n", ra, rb, a.damage, b.damage, *std::prev(v.end()));
    return 0;
}
