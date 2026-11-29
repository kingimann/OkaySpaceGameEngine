// static auto x = e; and static const auto t = clock::now(); in a function (round 35): the type
// comes from e, the object is built the first time control passes the declaration and destroyed
// at the end of the program.
#include <chrono>
#include <string>
#include <cstdio>
using clk = std::chrono::steady_clock;
double secs() {
  static const auto t = clk::now();
  return std::chrono::duration<double>(clk::now() - t).count();
}
struct Noisy {
  int v;
  Noisy(int x) : v(x) { printf("ctor %d\n", v); }
  Noisy(const Noisy &o) : v(o.v) { printf("copy %d\n", v); }
  ~Noisy() { printf("dtor %d\n", v); }
};
Noisy make(int x) { return Noisy(x); }
int counter() {
  static int n = 0;
  return ++n;
}
int f(int a) {
  static auto k = counter() * 10;
  static const auto s = std::string("abc") + std::to_string(a);
  static auto nz = make(a);
  static auto *p = &k;
  return k + (int)s.size() + nz.v + *p;
}
int main() {
  double a = secs();
  double b = secs();
  printf("%d %d\n", a >= 0.0, b >= a);
  printf("%d\n", f(3));
  printf("%d\n", f(4));
  {
    static auto w = make(9);
    printf("w %d\n", w.v);
  }
  return 0;
}
