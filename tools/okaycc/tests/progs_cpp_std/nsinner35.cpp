// A class of an inner namespace keeps its name there after a class of the outer namespace takes
// the bare name (round 35; okay::ui2d::Painter and class okay::Painter : ui2d::Painter, UI/*Draw.cpp).
#include <cstdio>
namespace okay {
namespace ui2d {
class Painter {
public:
  int drawn = 0;
  virtual ~Painter() {}
  virtual void Fill(int n) { drawn += n; }
};
void FillShape(Painter &p, int n);
}
class Painter : public ui2d::Painter {
public:
  void Fill(int n) override { drawn += 10 * n; }
};
}
namespace okay {
namespace ui2d {
void FillShape(Painter &p, int n) { p.Fill(n); }
namespace {
void Box(Painter &p) { FillShape(p, 2); }
}
int Draw(Painter &p) { Box(p); return p.drawn; }
}
}
int main() {
  okay::Painter a;
  okay::ui2d::Painter b;
  printf("%d %d\n", okay::ui2d::Draw(a), okay::ui2d::Draw(b));
  return 0;
}
