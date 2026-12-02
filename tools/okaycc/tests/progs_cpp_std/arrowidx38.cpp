// p[s.i]->m with p a vector of unique_ptr indexed by a member: the element's operator->
// ([over.ref]), as for p[i]->m.
#include <cstdio>
#include <memory>
#include <vector>
struct G { int order = 0; };
struct Slot { std::size_t index; int layer; };
int main() {
    std::vector<std::unique_ptr<G>> v;
    for (int i = 0; i < 3; ++i) {
        v.push_back(std::make_unique<G>());
        v.back()->order = i * 10;
    }
    const auto &objs = v;
    std::vector<Slot> slots{{2, 1}, {0, 5}};
    int sum = 0;
    for (const Slot &sl : slots) {
        const int o = objs[sl.index]->order;
        sum += o != 0 ? o : sl.layer;
        objs[sl.index]->order += 1;
    }
    std::printf("%d %d %d\n", sum, v[2]->order, v[0]->order);
    return 0;
}
