// A local class in a member function sees the static members of that function's class by their
// bare names ([class.local] p1, [basic.lookup.unqual] p8): struct Holder { JobSystem js; Holder()
// : js(kAuto) {} } in JobSystem::Global (Core/Jobs.cpp). A destructor defined outside its class
// sees the class's member types (std::vector<Drain> in AssetManager::~AssetManager,
// Core/AssetManager.cpp), as a constructor does.
#include <cstdio>
#include <vector>
struct JS {
    static constexpr int kAuto = -1;
    static int Twice(int v) { return 2 * v; }
    explicit JS(int n) : n(n) {}
    static JS& Global();
    int n;
};
JS& JS::Global() {
    struct Holder {
        JS js;
        int k;
        Holder() : js(kAuto), k(Twice(21)) {}
    };
    static Holder h;
    h.js.n += h.k * 0;
    return h.js;
}
struct AM {
    struct Drain {
        int k = 2;
    };
    AM();
    ~AM();
    std::vector<Drain> keep;
};
AM::AM() {
    std::vector<Drain> d(2);
    keep = d;
}
AM::~AM() {
    std::vector<Drain> drains;
    drains.push_back(Drain{});
    std::printf("%d %zu\n", drains[0].k, keep.size());
}
int main() {
    std::printf("%d\n", JS::Global().n);
    {
        AM a;
    }
    return 0;
}
