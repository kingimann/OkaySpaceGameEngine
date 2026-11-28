// Round 34: a temporary bound to a reference local lives to the end of the reference's block
// ([class.temporary] p6), and when an exception leaves that block it is destroyed with the
// block's other objects, in reverse order of construction ([except.ctor] p1-p2). The same for
// an "auto x = e;" local of a class, and a reference bound to an lvalue destroys nothing.
#include <cstdio>
#include <stdexcept>
#include <string>

struct Noisy {
    int id;
    explicit Noisy(int i) : id(i) { std::printf("make %d\n", id); }
    Noisy(const Noisy &o) : id(o.id + 100) { std::printf("copy %d\n", id); }
    ~Noisy() { std::printf("drop %d\n", id); }
};
static Noisy make(int i) { return Noisy(i); }
static std::string text(int i) { return std::string("text-") + std::to_string(i); }

static void inner(int depth) {
    Noisy a(depth * 10);
    const Noisy &r = make(depth * 10 + 1);
    Noisy &&rr = make(depth * 10 + 2);
    const std::string &s = text(depth);
    auto au = make(depth * 10 + 3);
    const Noisy &alias = a;
    std::printf("in %d %d %d %s %d %d\n", a.id, r.id, rr.id, s.c_str(), au.id, alias.id);
    if (depth == 2) throw std::runtime_error("deep " + s);
    inner(depth + 1);
    std::printf("not reached %d\n", depth);
}

int main() {
    try {
        inner(1);
    } catch (const std::exception &e) {
        std::printf("caught %s\n", e.what());
    }
    {
        const Noisy &k = make(7);
        std::printf("block %d\n", k.id);
    }
    try {
        const Noisy &t = make(8);
        std::printf("before %d\n", t.id);
        throw 5;
    } catch (int v) {
        std::printf("int %d\n", v);
    }
    std::printf("end\n");
    return 0;
}
