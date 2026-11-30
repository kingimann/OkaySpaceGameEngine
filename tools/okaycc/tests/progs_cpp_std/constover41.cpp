// A const and a non-const member function with one parameter list: the object expression's
// constness chooses ([over.match.funcs] p4-p5, [over.ics.rank] p3.2.6). Round 40 took the one
// declared first, so const_cast<E *>(this)->Who() inside the const Who() called itself until the
// stack ran out (okay/Stream/StreamEvents: StreamEvent::Who).
#include <cstdio>
#include <string>
#include <vector>

struct E {
    int v = 4;
    const int* Who() const;
    int* Who();
    const char* Kind() const { return "const"; }
    const char* Kind() { return "plain"; }
    std::string Both() const { return std::string(Kind()) + "/" + this->Kind(); }
    std::string Both2() { return std::string(Kind()) + "/" + this->Kind(); }
};
int* E::Who() { return &v; }
const int* E::Who() const { return const_cast<E*>(this)->Who(); }

int main() {
    E e;
    const E& c = e;
    E* p = &e;
    const E* cp = &e;
    std::printf("%d %d %d %d\n", *c.Who(), *e.Who(), *p->Who(), *cp->Who());
    std::printf("%s %s %s %s\n", e.Kind(), c.Kind(), p->Kind(), cp->Kind());
    std::printf("%s %s\n", e.Both().c_str(), e.Both2().c_str());
    *e.Who() = 9;
    std::vector<E> es(2);
    const E& last = es[1];
    std::printf("%d %s %s\n", *c.Who(), es[0].Kind(), last.Kind());
    return 0;
}
