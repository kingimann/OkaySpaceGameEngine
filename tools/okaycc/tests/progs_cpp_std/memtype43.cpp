// A member type of a class template instance as a type and as a temporary ([class.qual] p1, [expr.type.conv]):
// SP<int>::Setter s; with Setter a member alias (using), SP<int>::Setter() and SP<int>::State{..} in expressions. Round 43:
// a member alias of an instance first made inside a function body was not registered (test_undo.cpp's
// SetProperty<int>::Setter(), test_random_wave4.cpp's ShuffleBag<int>::State).
#include <cstdio>
#include <functional>
#include <memory>
template <class T> struct SetProperty {
  using Setter = std::function<void(T)>;
  struct State { int n = 7; int m = 0; };
  SetProperty(const char* w, Setter s, int a) : set(std::move(s)), a(a) { (void)w; }
  Setter set;
  int a;
};
int main() {
  auto p = std::make_unique<SetProperty<int>>("none", SetProperty<int>::Setter(), 1);
  SetProperty<int> q("x", SetProperty<int>::Setter{}, 2);
  SetProperty<int>::State st = SetProperty<int>::State{3, 4};
  auto st2 = SetProperty<int>::State();
  SetProperty<long>::Setter none;
  typename SetProperty<char>::State plain;
  std::printf("%d %d %d %d %d %d %d\n", (bool)p->set, p->a, (bool)q.set, q.a, st.n, st.m, st2.n);
  std::printf("%d %d\n", (bool)none, plain.n);
  return 0;
}
