// Round 40: a static data member and an enumerator reached through an alias of a decltype
// (using Vec = VecOf<V>; Vec::Zero), [class.static.data], [class.qual], [dcl.type.decltype].
#include <cstdio>
#include <type_traits>
#include <utility>
namespace m {
struct Vec3 {
    float x, y, z;
    static const Vec3 Zero;
    static int count;
    enum { Dim = 3 };
};
inline const Vec3 Vec3::Zero{0, 0, 0};
int Vec3::count = 5;
}  // namespace m
struct Val {
    m::Vec3 v{1, 2, 3};
    m::Vec3 AsVec3() const { return v; }
};
template <class V> using VecOf = decltype(std::declval<const V&>().AsVec3());
template <class V> float sum(const V& a, bool zero) {
    using Vec = VecOf<V>;
    const Vec p = zero ? Vec::Zero : a.AsVec3();
    return p.x + p.y + p.z + Vec::count + Vec::Dim;
}
int main() {
    Val a;
    std::printf("%.1f %.1f\n", sum(a, false), sum(a, true));
    return 0;
}
