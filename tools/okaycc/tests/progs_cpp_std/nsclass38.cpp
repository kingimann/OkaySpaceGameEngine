// struct N::C { .. } written inside namespace M defines the class C declared before in M::N
// ([class.pre] p3), also after an unnamed namespace of M that names it by a using-declaration.
#include <cstdio>
#include <memory>
namespace okay {
namespace pt {
struct Base;
int Size(const Base &b);
}
namespace {
using pt::Base;
}
struct pt::Base {
    int v = 3;
    int w = 4;
};
namespace {
std::shared_ptr<const Base> Make() {
    auto b = std::make_shared<Base>();
    b->v = 10;
    return b;
}
}
int pt::Size(const Base &b) { return b.v + b.w; }
}
int main() {
    std::shared_ptr<const okay::pt::Base> p = okay::Make();
    std::printf("%d %d %d\n", p->v, okay::pt::Size(*p), (int)sizeof(okay::pt::Base));
    return 0;
}
