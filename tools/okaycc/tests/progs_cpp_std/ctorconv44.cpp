// Overload resolution with a class parameter taken by value from a string literal or a number (a
// converting constructor, [over.best.ics] p4, [over.ics.user]): of SetProperty's two five-parameter
// constructors (engine/include/okay/Core/UndoCommands.hpp) the std::function one is taken for a
// Setter; okay-cc counted the std::string parameter as not viable and took the first. Round 44.
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <cstdint>
template <class T> class SP {
public:
    using Setter = std::function<bool(const T&)>;
    SP(std::string name, T* target, T before, T after, bool mergeable = true) : k(1), n(name) {}
    SP(std::string name, Setter set, T before, T after, std::uintptr_t mergeKey = 0) : k(2), n(name), s(std::move(set)) {}
    int k; std::string n; Setter s;
};
struct P { P(int) {} };
int f(P, int) { return 1; }
int f(std::string, const char *) { return 2; }
int g(std::string) { return 1; }
int g(int *) { return 2; }
int main() {
    auto a = std::make_unique<SP<int>>("none", SP<int>::Setter(), 0, 1);
    SP<int> b("x", SP<int>::Setter(), 0, 1);
    int v = 0;
    SP<int> c("y", &v, 0, 1);
    SP<int> d("z", [&](const int &x) { v = x; return true; }, 0, 1, 5);
    std::printf("%d %d %d %d %s %d\n", a->k, b.k, c.k, d.k, d.n.c_str(), (bool)d.s);
    std::printf("%d %d %d %d\n", f(3, 4), f("a", "b"), g("s"), g(&v));
    return 0;
}
