// Round 42: extern template class X<A>; (an explicit instantiation declaration, [temp.explicit] p2,
// p11), here with the definition later in the same file. Round 41 stopped with "expected a type".
#include <cstdio>
template <class T>
struct Box {
    T v;
    T get() const { return v; }
};
extern template struct Box<int>;
namespace n {
template <class T>
class B2 {
public:
    T x = 3;
    T twice() const { return x * 2; }
};
extern template class B2<long>;
}  // namespace n
int main() {
    Box<int> b{4};
    n::B2<long> c;
    std::printf("%d %ld\n", b.get(), c.twice());
    return 0;
}
template struct Box<int>;
template class n::B2<long>;
