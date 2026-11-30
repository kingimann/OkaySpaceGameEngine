// A temporary in a switch condition (switch (Load(dir).kind)) dies at the end of the condition,
// a full-expression, before any case runs ([stmt.select] p2, [class.temporary] p4), also when a
// case returns or throws. Round 40 left it to the statement around the switch: a return from a
// case skipped its destructor and left its exception record on the stack, so a later throw or the
// next exception record went through a dead stack frame (okay::account::AccountService's
// constructor through FromBackendConfig), and a break destroyed it twice.
#include <cstdio>
#include <string>

struct Cfg {
    int kind;
    std::string name;
    explicit Cfg(int k) : kind(k), name("a configuration name long enough for the heap") {}
    ~Cfg() { std::printf("~Cfg %d\n", kind); }
};

static Cfg Load(int k) { return Cfg(k); }

static int From(int k) {
    switch (Load(k).kind) {
        case 1: return 10;
        case 2: std::printf("two\n"); break;
        case 4: throw k;
        default: break;
    }
    std::printf("after the switch\n");
    return 0;
}

struct Holder {
    std::string a, b;
    int v;
    explicit Holder(int k) : a("first string, long enough for the heap"), b("second"), v(From(k)) {
        std::printf("holder %d\n", v);
    }
    ~Holder() { std::printf("~Holder %d\n", v); }
};

int main() {
    try {
        Holder h(1);
        Holder g(2);
        Holder f(3);
        Holder e(4);
        std::printf("not reached\n");
    } catch (int x) {
        std::printf("caught %d\n", x);
    }
    try {
        Holder h(1);
        throw 9;
    } catch (int x) {
        std::printf("caught %d\n", x);
    }
    int sum = 0;
    for (int k = 0; k < 5; ++k) {
        switch (Cfg(k).kind % 3) {
            case 0: sum += 1; continue;
            case 1: sum += 10; break;
            default: sum += 100; break;
        }
        sum += 1000;
    }
    std::printf("sum %d\n", sum);
    return 0;
}
