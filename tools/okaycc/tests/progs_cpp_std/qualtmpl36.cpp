// N::f(args) for a function template f where a local or parameter of the same bare name is in
// scope: the qualified name is looked up in N, so the local does not hide it ([basic.lookup.qual]
// p1). (Browser/Css.cpp's `bool swap` beside std::swap; Core/SaveFramework.cpp's `sort` beside
// std::sort.)
#include <algorithm>
#include <cstdio>
#include <vector>
static bool go(bool swap, int sort) {
    std::vector<int> v{3, 1, 2};
    if (swap) std::swap(v[0], v[1]);
    std::sort(v.begin(), v.end(), [&](int a, int b) { return sort ? a > b : a < b; });
    std::printf("%d %d %d\n", v[0], v[1], v[2]);
    int min = 9;
    std::printf("%d\n", std::min(min, 4));
    return swap;
}
int main() {
    go(true, 0);
    go(false, 1);
    return 0;
}
