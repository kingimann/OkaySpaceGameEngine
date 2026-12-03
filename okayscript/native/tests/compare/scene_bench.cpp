// Comparative test (docs/scripting/okayscript_systems_design.md section 22, design note 38): the same work as
// scene_bench.okay with std::shared_ptr and std::weak_ptr (or, with -DOKAY_INTRUSIVE, a hand-written intrusive count
// with the weak count beside it, the layout OkayScript classes use); it must print the same checksums. Built with
// g++ -O2. Our own code.
#include <cstdint>
#include <cstdio>
#include <vector>

#ifndef OKAY_INTRUSIVE
#include <memory>
struct Node;
using Strong = std::shared_ptr<Node>;
using Weak = std::weak_ptr<Node>;
static Strong Make(std::int64_t v);
static Strong Lock(const Weak& w) { return w.lock(); }
#else
// One heap block per object: strong count, weak count (+1 while strong > 0), then the fields.
struct Node;
static void Destroy(Node* n);
static void FreeBlock(Node* n);
struct Strong {
    Node* p = nullptr;
    Strong() = default;
    explicit Strong(Node* q) : p(q) {}
    Strong(const Strong& o);
    Strong(Strong&& o) noexcept : p(o.p) { o.p = nullptr; }
    Strong& operator=(Strong o) noexcept {
        Node* t = p;
        p = o.p;
        o.p = t;
        return *this;
    }
    ~Strong();
    Node* operator->() const { return p; }
    Node* get() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};
struct Weak {
    Node* p = nullptr;
    Weak() = default;
    Weak(const Strong& s);
    Weak(const Weak& o);
    Weak& operator=(const Weak& o);
    ~Weak();
    void reset();
};
#endif

struct Node {
#ifdef OKAY_INTRUSIVE
    std::uint64_t strong = 1;
    std::uint32_t weak = 1;
#endif
    std::int64_t value;
    Weak parent;
    std::vector<Strong> children;
    explicit Node(std::int64_t v) : value(v) {}
};

#ifndef OKAY_INTRUSIVE
static Strong Make(std::int64_t v) { return std::make_shared<Node>(v); }
#else
static Strong Make(std::int64_t v) { return Strong(new Node(v)); }
Strong::Strong(const Strong& o) : p(o.p) {
    if (p) ++p->strong;
}
Strong::~Strong() {
    if (p && --p->strong == 0) Destroy(p);
}
Weak::Weak(const Strong& s) : p(s.p) {
    if (p) ++p->weak;
}
Weak::Weak(const Weak& o) : p(o.p) {
    if (p) ++p->weak;
}
Weak& Weak::operator=(const Weak& o) {
    if (o.p) ++o.p->weak;
    reset();
    p = o.p;
    return *this;
}
Weak::~Weak() { reset(); }
void Weak::reset() {
    if (p && --p->weak == 0) FreeBlock(p);
    p = nullptr;
}
static Strong Lock(const Weak& w) {
    if (!w.p || w.p->strong == 0) return Strong();
    ++w.p->strong;
    return Strong(w.p);
}
// The fields end, the block stays while weak references remain (the count's own +1 is let go here).
static void Destroy(Node* n) {
    n->children.clear();
    n->children.shrink_to_fit();
    n->parent.reset();
    if (--n->weak == 0) FreeBlock(n);
}
static void FreeBlock(Node* n) {
    // the fields were ended by Destroy; only the block is left
    ::operator delete(static_cast<void*>(n));
}
#endif

static std::uint64_t Step(std::uint64_t x) {
    return x * 6364136223846793005ULL + 1442695040888963407ULL;  // dup-allow: must match the .okay side
}

static std::int64_t Walk(const Strong& n, std::int64_t depth) {
    std::int64_t s = n->value * depth;
    for (const Strong& c : n->children) s += Walk(c, depth + 1);
    return s;
}

static bool Above(Node* a, const Strong& b) {
    Strong at = b;
    while (at) {
        if (at.get() == a) return true;
        at = Lock(at->parent);
    }
    return false;
}

static void Detach(const Strong& n) {
    Strong p = Lock(n->parent);
    if (!p) return;
    for (std::size_t i = 0; i < p->children.size(); ++i) {
        if (p->children[i].get() == n.get()) {
            Strong gone = p->children[i];
            p->children.erase(p->children.begin() + static_cast<std::ptrdiff_t>(i));
            gone->parent = Weak();
            return;
        }
    }
}

int main() {
    const std::uint64_t n = 100000;
    std::uint64_t seed = 7;
    Strong root = Make(0);
    std::vector<Weak> all;
    all.push_back(Weak(root));
    for (std::uint64_t i = 1; i < n; ++i) {
        seed = Step(seed);
        Strong parent = Lock(all[(seed >> 33) % i]);
        if (!parent) continue;
        Strong c = Make(static_cast<std::int64_t>(i));
        c->parent = Weak(parent);
        all.push_back(Weak(c));
        parent->children.push_back(std::move(c));
    }
    std::printf("%lld\n", static_cast<long long>(Walk(root, 1)));
    std::int64_t moved = 0;
    for (std::uint64_t k = 0; k < n / 2; ++k) {
        seed = Step(seed);
        std::uint64_t ai = 1 + (seed >> 33) % (n - 1);
        seed = Step(seed);
        std::uint64_t bi = (seed >> 33) % n;
        Strong a = Lock(all[ai]);
        if (!a) continue;
        Strong b = Lock(all[bi]);
        if (!b) continue;
        if (Above(a.get(), b)) continue;
        Detach(a);
        a->parent = Weak(b);
        b->children.push_back(a);
        ++moved;
    }
    std::printf("%lld\n", static_cast<long long>(moved));
    std::printf("%lld\n", static_cast<long long>(Walk(root, 1)));
    for (std::uint64_t k = 0; k < n / 10; ++k) {
        seed = Step(seed);
        std::uint64_t di = 1 + (seed >> 33) % (n - 1);
        Strong d = Lock(all[di]);
        if (d) Detach(d);
    }
    std::int64_t alive = 0;
    for (std::uint64_t i = 0; i < n; ++i)
        if (Lock(all[i])) ++alive;
    std::printf("%lld\n", static_cast<long long>(alive));
    std::printf("%lld\n", static_cast<long long>(Walk(root, 1)));
    return 0;
}
