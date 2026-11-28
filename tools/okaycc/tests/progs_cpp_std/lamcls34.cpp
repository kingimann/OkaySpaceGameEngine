// Round 34: a lambda that owns a class object (a copy capture of a std::string), called at once,
// whose class result initializes an auto local or an element of a braced list (the bug round 33
// found as "an immediately called lambda returning a class inside another lambda is not
// lowered"). The closure is built first, then the call's result is made in place
// ([expr.prim.lambda.closure], [dcl.init] p17.6.1).
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

struct P {
    std::string s;
    int n;
};
struct W {
    int k = 2;
    std::string Run() {
        auto outer = [this](int v) -> std::string {
            const P p = [&] { return P{std::to_string(v * k), v}; }();
            auto q = [=]() { return std::string("q") + p.s; }();
            std::vector<P> list{[&]() -> P { return {q, 1}; }(), [p]() { return p; }()};
            return p.s + q + list[0].s + list[1].s;
        };
        std::function<std::string(int)> f = [&](int v) { return [&]() { return outer(v); }(); };
        return outer(3) + "|" + f(4);
    }
};

int main() {
    std::string s = "a";
    auto q = [s]() { return s + "q"; }();
    auto r = [s, q]() { return P{s + q, (int)q.size()}; }();
    W w;
    std::printf("%s %s %d %s\n", q.c_str(), r.s.c_str(), r.n, w.Run().c_str());
    return 0;
}
