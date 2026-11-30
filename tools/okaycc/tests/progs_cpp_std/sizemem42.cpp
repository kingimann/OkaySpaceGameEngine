// Round 42: sizeof(C::m) of a non-static data member ([expr.prim.id] p3, an unevaluated operand).
// Round 41 said "undeclared identifier 'd3d::CB::lights'" (tests/test_d3d11_layout.cpp).
#include <cstdio>
namespace d3d { struct CB { float lights[96 * 4]; int count; struct In { double d[3]; } in; }; }
struct Top { char name[12]; };
int main() {
    std::printf("%d %d %d %d\n", (int)sizeof(d3d::CB::lights), (int)sizeof(d3d::CB::count), (int)sizeof(Top::name),
                (int)sizeof(d3d::CB::in));
    return 0;
}
