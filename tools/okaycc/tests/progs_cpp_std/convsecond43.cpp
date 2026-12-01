// Of two user-defined conversions by one conversion function, the better second standard conversion wins
// ([over.ics.rank] p3.3, [over.ics.user] p1): Val{flag} with flag's operator bool takes Val(bool), not Val(float), and an
// object with operator int is given to f(int) rather than f(long). Round 43 (round 42 found Val{flag} taking Val(float)).
#include <cstdio>
struct Flag { bool on; operator bool() const { return on; } };
struct Val {
  int kind;
  Val(float) : kind(1) {}
  Val(bool) : kind(2) {}
  Val(double) : kind(3) {}
};
struct Num { operator int() const { return 3; } };
static int pick(long) { return 1; }
static int pick(int) { return 2; }
static int pick(double) { return 3; }
int main() {
  Flag f{true};
  Val a{f};
  Val b(f);
  Num n;
  std::printf("%d %d %d\n", a.kind, b.kind, pick(n));
  return 0;
}
