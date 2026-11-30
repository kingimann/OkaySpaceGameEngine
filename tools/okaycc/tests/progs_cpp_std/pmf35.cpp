// Pointers to member functions (round 35; [dcl.mptr], [expr.unary.op] p3, [expr.mptr.oper] p6):
// R (C::*pf)(A) const as a parameter, a variable and a lambda parameter, &C::f, (o.*pf)(a),
// (p->*pf)(a), a virtual member reached through the object's vtable, and a null test.
#include <cstdio>
#include <string>
struct Base {
  int n = 3;
  virtual ~Base() {}
  bool Has(const std::string &k) const { return (int)k.size() == n; }
  bool Not(const std::string &k) const { return (int)k.size() != n; }
  virtual int Kind() { return 1; }
  void Bump(int by) { n += by; }
};
struct Derived : Base {
  int Kind() override { return 2; }
};
bool callIt(Base *s, bool (Base::*fn)(const std::string &) const, const std::string &k) { return (s->*fn)(k); }
void each(Base **all, int count, void (Base::*fn)(int), int by) {
  for (int i = 0; i < count; ++i) (all[i]->*fn)(by);
}
int main() {
  Base b;
  Derived d;
  bool (Base::*p)(const std::string &) const = &Base::Has;
  printf("%d %d %d\n", callIt(&b, &Base::Has, "abc"), callIt(&b, &Base::Not, "abc"), (b.*p)("ab"));
  p = &Base::Not;
  printf("%d\n", (b.*p)("ab"));
  int (Base::*k)() = &Base::Kind;
  Base *bp = &d;
  printf("kind %d %d\n", (b.*k)(), (bp->*k)());
  Base *all[2] = {&b, &d};
  each(all, 2, &Base::Bump, 4);
  printf("n %d %d\n", b.n, d.n);
  auto mk = [](bool (Base::*fn)(const std::string &) const) { return [=](Base *t) { return (t->*fn)("xyzw"); }; };
  auto g = mk(&Base::Has);
  printf("%d\n", g(&b));
  void (Base::*none)(int) = nullptr;
  printf("null %d %d\n", none == nullptr, k != nullptr);
  return 0;
}
