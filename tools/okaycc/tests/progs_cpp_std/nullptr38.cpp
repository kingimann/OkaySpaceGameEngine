// nullptr given to a function template parameter T or const T& deduces std::nullptr_t, which
// converts to any pointer ([temp.deduct.call] p1, [conv.ptr] p1); forwarded by make_shared it
// still initializes a std::function as nullptr ([func.wrap.func.con]).
#include <cstdio>
#include <vector>
#include <algorithm>
#include <memory>
#include <functional>
struct C { int v; };
struct CT {
    std::function<void()> a;
    std::function<void(float)> b;
    CT(std::function<void()> x, std::function<void(float)> y) : a(x), b(y) {}
};
template <typename T> static int isNull(const T &p) { return p == nullptr ? 1 : 0; }
int main() {
    C a{1}, b{2};
    std::vector<C *> v{&a, nullptr, &b, nullptr};
    std::printf("%d\n", (int)std::count(v.begin(), v.end(), nullptr));
    auto it = std::find(v.begin(), v.end(), nullptr);
    std::printf("%d\n", (int)(it - v.begin()));
    v.erase(std::remove(v.begin(), v.end(), nullptr), v.end());
    std::printf("%d %d %d\n", (int)v.size(), v[0]->v, v[1]->v);
    v.emplace_back(nullptr);
    v.push_back(nullptr);
    std::fill(v.begin(), v.begin() + 1, nullptr);
    std::printf("%d %d\n", (int)v.size(), (int)std::count(v.begin(), v.end(), nullptr));
    std::vector<int> n{0, 1, 0, 2};
    n.erase(std::remove(n.begin(), n.end(), 0), n.end());
    std::printf("%d %d\n", (int)n.size(), isNull(v[0]) + isNull(&a));
    std::shared_ptr<C> sp;
    std::printf("%d\n", sp == nullptr ? 1 : 0);
    auto ct = std::make_shared<CT>(nullptr, nullptr);  // (forwarded: nullptr_t, not a pointer)
    std::printf("%d %d\n", (bool)ct->a, (bool)ct->b);
    return 0;
}
