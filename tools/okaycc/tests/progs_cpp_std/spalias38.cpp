// shared_ptr's aliasing constructor ([util.smartptr.shared.const] p14-p15)
#include <cstdio>
#include <memory>
struct Pair { int a = 1; int b = 2; ~Pair() { std::printf("~Pair %d\n", a + b); } };
int main() {
    std::shared_ptr<int> pb;
    {
        auto p = std::make_shared<Pair>();
        pb = std::shared_ptr<int>(p, &p->b);
        std::shared_ptr<void> pv = p;
        std::shared_ptr<Pair> back(pv, static_cast<Pair *>(pv.get()));
        std::printf("%ld %d %d\n", p.use_count(), *pb, back->a);
    }
    std::printf("%d %ld\n", *pb, pb.use_count());
    *pb = 40;
    pb.reset();
    std::printf("end\n");
    return 0;
}
