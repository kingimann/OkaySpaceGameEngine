// using namespace N; inside the body of a function template whose instance is made while the
// file is checked (round 35; include/okay/Physics/ConvexContact2D.hpp): the checker sees the
// directive as it sees one read with the file ([namespace.udir] p2).
#include <cstdio>
namespace geo {
struct V2 { float x, y; };
namespace detail {
inline float Dot(const V2 &a, const V2 &b) { return a.x * b.x + a.y * b.y; }
inline V2 Perp(const V2 &v) { return {-v.y, v.x}; }
}
template <class T>
float Twice(T k) {
  using namespace detail;
  V2 d = Perp(V2{0, 2});
  return Dot(d, d) * k;
}
}
int main() {
  printf("%g\n", geo::Twice(3));
  return 0;
}
