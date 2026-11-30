// A member function template's default argument is its instance's ([temp.inst] p12): = {} for a
// std::function<void(H<T>, ..)> parameter is a std::function<void(H<int>, ..)>.
#include <cstdio>
#include <functional>
#include <string>
template <typename T> struct H { T v; };
struct M {
    template <typename T>
    int Load(const std::string &p, std::function<void(H<T>, const std::string &)> done = {}) {
        if (done) done(H<T>{T(3)}, p);
        return (int)p.size();
    }
};
int main() {
    M m;
    int a = m.Load<int>("abc");
    int b = m.Load<double>("xy", [](H<double> h, const std::string &s) { std::printf("%g %s\n", h.v, s.c_str()); });
    std::printf("%d %d\n", a, b);
    return 0;
}
