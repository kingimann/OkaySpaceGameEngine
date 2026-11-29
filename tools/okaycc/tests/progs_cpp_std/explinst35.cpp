// template class X<A>; ([temp.explicit] p1, p10; round 35: Scripting/OkayScriptVM.cpp): the
// instance's member functions are all made, also Unused, which nothing in this file calls (another
// file may).
#include <cstdio>
namespace lang {
template <typename V>
struct Runtime {
  V total{};
  void Add(V v) { total += v; }
  V Twice() const { return total * 2; }
  int Unused() const { return 42; }
};
}
template class lang::Runtime<int>;
template struct lang::Runtime<double>;
int main() {
  lang::Runtime<int> r;
  r.Add(5);
  lang::Runtime<double> d;
  d.Add(1.25);
  printf("%d %g\n", r.Twice(), d.Twice());
  return 0;
}
