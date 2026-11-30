// Round 40: return; in a constructor body of a class with members that have destructors, in a
// file that throws ([stmt.return] p2, [except.ctor]): the members stay held for unwinding until
// the end of the body (Frame in okayscript/detail/Runtime.ipp).
#include <cstdio>
#include <stdexcept>
#include <string>

struct Noisy {
    std::string name;
    explicit Noisy(const char* n) : name(n) { std::printf("make %s\n", name.c_str()); }
    ~Noisy() { std::printf("drop %s\n", name.c_str()); }
};

struct Frame {
    Noisy a{"a"};
    std::string note;
    int n;
    explicit Frame(int k) : n(k) {
        if (k == 0) return;
        Noisy local("local");
        if (k == 1) return;
        if (k > 5) throw std::runtime_error("too big");
        note = "full";
    }
};

int main() {
    for (int k : {0, 1, 2, 9}) {
        try {
            Frame f(k);
            std::printf("frame %d [%s]\n", f.n, f.note.c_str());
        } catch (const std::exception& e) {
            std::printf("caught %s\n", e.what());
        }
    }
    return 0;
}
