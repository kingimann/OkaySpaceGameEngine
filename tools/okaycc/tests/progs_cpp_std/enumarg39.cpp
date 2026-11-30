// T x(e); where e is a namespace's enumerator whose bare name is also a class of another namespace
// that is not visible here: unqualified lookup finds the enumerator ([basic.lookup.unqual]), so this
// declares an object with constructor argument e, not a function ([dcl.ambig.res] p1).
#include <cstdio>
namespace okay { namespace backend { class Query { public: int x = 0; }; } }
namespace okay { struct Messages { using Query = okay::backend::Query; }; }
namespace css { struct Query { bool negate = false; }; }
namespace okay {
namespace net { struct Packet { int t; explicit Packet(unsigned char m) : t(m) {} int Size() const { return t; } }; }
namespace { enum Msg : unsigned char { Join = 1, Query = 17 }; }
struct Plain { int v; };
int f() {
    net::Packet q(Query);
    int n(Query);
    return q.Size() + n;
}
}
int main() {
    std::printf("%d\n", okay::f());
    return 0;
}
