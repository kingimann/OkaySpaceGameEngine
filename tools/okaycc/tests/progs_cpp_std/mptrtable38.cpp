// A namespace-scope table of pointers to data members, {"name", &C::m}: each is a constant (the
// member's offset, [expr.unary.op] p3, [expr.const]) in the table's static data.
#include <cstdio>
struct DS { float maxSpeed = 1; float tol = 2; int n = 3; };
struct FK { const char *name; float DS::*p; };
struct IK { const char *name; int DS::*p; };
const FK kF[] = {{"maxSpeed", &DS::maxSpeed}, {"tol", &DS::tol}};
const IK kI[] = {{"n", &DS::n}};
int main() {
    DS d;
    d.tol = 7;
    float s = 0;
    for (const FK &k : kF) s += d.*k.p;
    std::printf("%s %g %d\n", kF[1].name, s, d.*kI[0].p);
    return 0;
}
