// user tuple-like classes in structured bindings ([dcl.struct.bind] p4)
#include <cstdio>
#include <cstddef>
#include <tuple>
static int gets = 0;
class T3 {
    int x = 1, y = 2, z = 3;
public:
    template <std::size_t I> int &get() { ++gets; return I == 0 ? x : I == 1 ? y : z; }
    template <std::size_t I> int get() const { ++gets; return (I == 0 ? x : I == 1 ? y : z) * 10; }
    int sum() const { return x + y + z; }
};
struct Fr { long m; char c; int hidden; };
template <std::size_t I> long get(const Fr &f) { ++gets; if constexpr (I == 0) return f.m + 1000; else return f.c + 1; }
namespace std {
template <> struct tuple_size<T3> { static constexpr size_t value = 3; };
template <> struct tuple_element<0, T3> { using type = int; };
template <> struct tuple_element<1, T3> { using type = int; };
template <> struct tuple_element<2, T3> { using type = int; };
template <> struct tuple_size<Fr> { static constexpr size_t value = 2; };
template <> struct tuple_element<0, Fr> { using type = long; };
template <> struct tuple_element<1, Fr> { using type = long; };
}
int main() {
    T3 t;
    auto &[a, b, c] = t;
    std::printf("%d %d %d gets %d\n", a, b, c, gets);
    a = 7;
    c += 5;
    std::printf("%d %d gets %d\n", t.sum(), a + b + c, gets);
    const T3 &ct = t;
    auto [p, q, r] = ct;
    std::printf("%d %d %d gets %d\n", p, q, r, gets);
    Fr f{40, 'A', 9};
    auto [m, ch] = f;
    std::printf("%ld %ld gets %d\n", m, ch, gets);
    ch = 3;
    std::printf("%ld %d\n", ch, (int)f.c);
    return 0;
}
