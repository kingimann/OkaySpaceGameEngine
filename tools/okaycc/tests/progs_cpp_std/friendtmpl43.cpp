// Friend functions defined in a class template ([class.friend] p6-p7, [temp.inst] p3: one function for each instance,
// found through its arguments), with `constexpr friend` and `friend constexpr` ([dcl.spec] p1), the class's own name
// without arguments inside them ([temp.local] p1), a non-type parameter and a pack; and std::launder ([ptr.launder]).
// Round 43: engine/include/okay/Core/SlotMap.hpp's Handle<Tag> did not compile ("expected a field").
#include <cstdint>
#include <cstdio>
#include <new>

namespace okay {
template <class Tag>
struct Handle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    constexpr Handle() = default;
    constexpr Handle(std::uint32_t i, std::uint32_t g) : index(i), generation(g) {}
    constexpr std::uint64_t Raw() const { return (static_cast<std::uint64_t>(generation) << 32) | index; }
    friend constexpr bool operator==(const Handle& a, const Handle& b) { return a.index == b.index && a.generation == b.generation; }
    friend constexpr bool operator!=(const Handle& a, const Handle& b) { return !(a == b); }
    constexpr friend bool operator<(const Handle& a, const Handle& b) { return a.Raw() < b.Raw(); }
    friend Handle Next(Handle h) { return Handle(h.index + 1, h.generation); }
};
template <int N, class T = int>
class Box {
public:
    T v[N];
    friend T Sum(const Box& b) {
        T s = 0;
        for (int i = 0; i < N; ++i) s += b.v[i];
        return s;
    }
};
template <class... Ts>
struct Count {
    friend int Size(const Count&) { return (int)sizeof...(Ts); }
};
}  // namespace okay

struct A {};
struct B {};

int main() {
    okay::Handle<A> a(1, 2), b(1, 2), c(2, 2);
    okay::Handle<B> d(5, 1);
    std::printf("%d %d %d %d\n", a == b, a != c, a < c, c < a);
    okay::Handle<B> e = Next(d);
    std::printf("%u %u %d\n", e.index, e.generation, e == d);
    okay::Box<3> box;
    box.v[0] = 1;
    box.v[1] = 2;
    box.v[2] = 3;
    okay::Box<2, double> half;
    half.v[0] = 0.25;
    half.v[1] = 0.5;
    std::printf("%d %.2f\n", Sum(box), Sum(half));
    okay::Count<int, char, A> three;
    okay::Count<> none;
    std::printf("%d %d\n", Size(three), Size(none));
    alignas(int) unsigned char buf[sizeof(int)];
    int *p = new (buf) int(41);
    *std::launder(reinterpret_cast<int *>(buf)) += 1;
    std::printf("%d\n", *p);
    return 0;
}
