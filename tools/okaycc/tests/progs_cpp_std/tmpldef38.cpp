// A function template called with fewer arguments than parameters, the rest taking their default
// arguments ([dcl.fct.default] p1, [temp.deduct.call]); a static_assert in the branch an
// if constexpr discards is not evaluated ([stmt.if] p2).
#include <cstdio>
#include <type_traits>
struct Comp { int v = 4; };
struct Obj { int w = 9; };
template <class C> struct Builder {
    int n = 0;
    Builder() {
        if constexpr (std::is_same<C, Obj>::value) {
            n = 100;
        } else {
            static_assert(std::is_base_of<Comp, C>::value || std::is_same<C, Comp>::value, "C must be a Comp");
            n = 1;
        }
    }
};
template <class C> int Common(Builder<C> &b, bool withFit = true, int extra = 3) { return b.n + (withFit ? 10 : 0) + extra; }
int main() {
    Builder<Comp> a;
    Builder<Obj> o;
    std::printf("%d %d %d %d\n", Common(a), Common(o, false), Common(a, true, 7), o.n);
    return 0;
}
