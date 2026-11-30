// An alias of a type trait of decltype of a generic lambda's auto parameter ([dcl.type.decltype],
// [meta.trans.ptr], [meta.trans.ref]): worked out for each instance; a local of that class type
// is constructed and destroyed ([dcl.init] p7).
#include <cstdio>
#include <type_traits>
#include <string>
struct A { float walk = 1.5f, run = 3.0f; };
struct B { float walk = 2.0f, run = 5.0f; std::string name = "bee"; B() { std::printf("B()\n"); } ~B() { std::printf("~B\n"); } };
struct Holder {
    A a; B b;
    template <typename T> T *Get() {
        if constexpr (std::is_same<T, A>::value) return &a;
        else return &b;
    }
};
int main() {
    Holder h;
    float sum = 0;
    auto fit = [&](auto *c) {
        using T = std::remove_pointer_t<decltype(c)>;
        if (c) { const T d; sum += d.walk + d.run + c->walk; }
    };
    fit(&h.a);
    fit(&h.b);
    std::printf("%.2f\n", sum);
    int n = 0;
    auto one = [&](auto *tag) {
        using T = std::remove_pointer_t<decltype(tag)>;
        T *p = h.Get<T>();
        if (p) n += (int)p->run;
    };
    one((A *)nullptr);
    one((B *)nullptr);
    std::printf("%d\n", n);
    auto r = [](auto &x) { std::remove_reference_t<decltype(x)> y = x; y += 1; return y; };
    int q = 4;
    std::printf("%d %d\n", r(q), q);
    A a2;
    B b2;
    auto show = [](auto *c) {
        using U = std::remove_pointer_t<decltype(c)>;
        U copy = *c;
        return sizeof(U) + (int)sizeof(copy);
    };
    std::printf("%d %d\n", (int)show(&a2), (int)(show(&b2) > 8));
    auto f2 = [](auto x) { using V = decltype(x); V y = x + 1; return y; };
    std::printf("%d %.1f\n", f2(3), f2(1.5));
    return 0;
}
