// T x(e); direct-initialization of an aggregate T from an object whose class has an explicit
// conversion function to T ([dcl.init] p17.6.3 with [over.match.copy] p1.2: explicit conversion
// functions are candidates in direct-initialization), and T x = e / T(e) with a non-explicit one.
#include <cstdio>
struct P { int x, y; };
struct Q { double a; int b; };
struct W {
    int v;
    explicit operator P() const { return P{v, v * 2}; }
    operator Q() const { return Q{v * 0.5, v + 1}; }
};
int main() {
    W w{6};
    P p(w);
    P p2 = static_cast<P>(w);
    Q q(w);
    Q q2 = w;
    Q q3 = Q(w);
    std::printf("%d %d %d %d %g %d %g %d %d\n", p.x, p.y, p2.x, p2.y, q.a, q.b, q2.a, q2.b, q3.b);
    return 0;
}
