// A nested class's constructor and destructor defined outside both classes: Outer::In::In(..)
// and Outer::In::~In() ([class.nest] p3, [class.ctor] p1, [class.dtor] p1).
#include <cstdio>
static int g = 0;
namespace okay {
class Reg {
public:
    struct Scope {
        Scope();
        explicit Scope(int v);
        ~Scope();
        int prev;
    };
    static int Count();
};
Reg::Scope::Scope() : prev(g) { ++g; }
Reg::Scope::Scope(int v) : prev(g) { g += v; }
Reg::Scope::~Scope() { g = prev; }
int Reg::Count() { return g; }
}
int main() {
    {
        okay::Reg::Scope a;
        okay::Reg::Scope b(5);
        std::printf("%d\n", okay::Reg::Count());
    }
    std::printf("%d\n", okay::Reg::Count());
    return 0;
}
