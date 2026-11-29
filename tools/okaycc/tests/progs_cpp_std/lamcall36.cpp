// A call on a call's result that is a closure: mk(1)(2) with mk a lambda that returns a lambda
// ([expr.call] p1), with a captured std::string (the hidden closure object is destroyed at the end
// of the full expression).
#include <cstdio>
#include <string>
#include <vector>
#include <functional>
struct F { int k; int operator()(int b) const { return k * 10 + b; } };
static F get(int k) { return F{k}; }
int main() {
    std::printf("%d\n", get(3)(4));
    auto mk = [](int a) { return [a](int b) { return a * 10 + b; }; };
    std::printf("%d\n", mk(1)(2));
    std::printf("%d\n", mk(mk(3)(4))(5));
    auto named = [](std::string s) { return [s](const std::string& t) { return s + "-" + t; }; };
    std::printf("%s\n", named("left")("right").c_str());
    auto add = [](int x) { return [x](int y) { return [x, y](int z) { return x + y + z; }; }; };
    std::printf("%d\n", add(1)(20)(300));
    std::vector<std::function<int(int)>> v{mk(4), mk(6)};
    std::printf("%d\n", v[1](7));
    std::function<int(int)> fn = mk(9);
    std::printf("%d\n", fn(1));
    return 0;
}
