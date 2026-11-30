// A member enumeration reached through a type the checker works out later: std::remove_pointer_t<decltype(p)>::E::e,
// C::E::e and typename L::E with using C = std::remove_pointer_t<decltype(c)> in a generic lambda ([class.qual],
// [temp.res] p3, [dcl.enum] p11, [dcl.type.decltype], [meta.trans.ptr]).
#include <cstdio>
#include <type_traits>
struct FP { enum class Stance { Stand, Crouch, Prone }; Stance s = Stance::Crouch; Stance stance() const { return s; } void Set(Stance x) { s = x; } };
struct TP { enum class Stance { Stand = 5, Crouch = 7, Prone = 9 }; Stance s = Stance::Stand; Stance stance() const { return s; } void Set(Stance x) { s = x; } };
struct Old { enum Kind { A = 3, B = 4 }; };
template <typename F> void with(F f) { FP a; TP b; f(&a); f(&b); }
int main() {
    int S = 3;  // a local of the enclosing function with the alias's name (hidden by it in the lambda)
    FP fpo; FP *fp = &fpo;
    if (fp->stance() != std::remove_pointer_t<decltype(fp)>::Stance::Stand) std::printf("not standing %d\n", (int)fp->stance());
    with([&](auto *c) {
        using C = std::remove_pointer_t<decltype(c)>;
        c->Set(true ? C::Stance::Prone : C::Stance::Stand);
        std::printf("%d\n", (int)c->stance());
    });
    with([&](auto *c) {
        using S = typename std::remove_pointer_t<decltype(c)>::Stance;
        int st = 0;
        st = 1;
        if (st == (int)S::Crouch || st == (int)S::Prone || st == 7) c->Set(static_cast<S>(st));
        std::printf("%d %d\n", (int)c->stance(), (int)S::Prone);
    });
    Old *o = nullptr;
    std::printf("%d\n", S);
    std::printf("%d\n", (int)std::remove_pointer_t<decltype(o)>::B);
    return 0;
}
