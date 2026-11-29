// Closure names stay the same from one round to the next (round 35). tagged<T> has a static local
// object, so its instance is made in a second round, and the lambdas read before it in that round
// moved: an instance of std::function's holder asked for in the first round then named another
// lambda, with other parameters ("wrong number of arguments", the OkayScript VM files).
#include <functional>
#include <string>
#include <cstdio>
template <typename T>
int tagged(T v) {
  static std::string name = "tag";
  std::function<int(int)> h = [v](int x) { return x - (int)v; };
  return h(1000) + (int)name.size();
}
template <typename T>
int first(T v) {
  std::function<int(int)> f = [v](int x) { return x + (int)v; };
  return f(1);
}
template <typename T>
int second(T v) {
  std::function<int(int, const char *)> g = [v](int x, const char *s) { return x * (int)v * 100 + s[0]; };
  return g(2, "A");
}
template <typename T>
int third(T v) {
  std::function<long()> k = [v]() { return (long)v * 3; };
  return (int)k();
}
int main() {
  printf("%d\n", first(5));
  printf("%d\n", tagged(1));
  printf("%d\n", second(7L));
  printf("%d\n", third(4));
  printf("%d\n", first('a'));
  printf("%d\n", second(3));
  printf("%d\n", tagged(2.5));
  printf("%d\n", third(9L));
  return 0;
}
