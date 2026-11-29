// T{a, b, ..} of an aggregate that needs brace elision (std::array<float, 4>{x, 0, 0, 0}) as an
// argument of a function template: a prvalue of type T ([expr.type.conv] p2), from which T&& is
// deduced ([temp.deduct.call] p1). (Core/Tween.cpp's make_shared<ValueTween>(.., Values{end, 0, 0, 0}).)
#include <array>
#include <cstdio>
#include <functional>
#include <memory>
using Values = std::array<float, 4>;
struct VT {
    VT(int c, std::function<Values()> g, Values e) : n(c), get(std::move(g)), end(e) {}
    int n;
    std::function<Values()> get;
    Values end;
};
template <typename T> static int size(T&& t) { return static_cast<int>(sizeof(t)); }
template <typename T> static float first(const T& t) { return t[0]; }
int main() {
    float x = 2;
    auto t = std::make_shared<VT>(1, [x]() { return Values{x, 0, 0, 0}; }, Values{5, 6, 7, 8});
    std::printf("%d %.1f %.1f %.1f\n", t->n, t->end[0], t->end[3], t->get()[0]);
    std::printf("%d %.1f\n", size(std::array<int, 3>{1, 2, 3}), first(Values{9, 1, 1, 1}));
    return 0;
}
