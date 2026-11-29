// A static local array of class objects with a braced initializer ([stmt.dcl] p3, [dcl.init.aggr]
// p4-p5): each element is copy-initialized from its initializer the first time control passes the
// declaration, the rest are value-initialized, and the elements are destroyed at the end of the
// program in reverse order ([basic.start.term] p3). Seen in Render/ModelImportCharacter.cpp:
//   static const std::vector<std::string> kWords[6] = {{"idle", "stand"}, {"walk"}, ..};
#include <cstdio>
#include <string>
#include <vector>

struct Noisy {
    int v;
    Noisy() : v(-1) { std::printf("make default\n"); }
    Noisy(int x) : v(x) { std::printf("make %d\n", x); }
    Noisy(const Noisy& o) : v(o.v) { std::printf("copy %d\n", o.v); }
    ~Noisy() { std::printf("drop %d\n", v); }
};

static bool IsWord(int role, const std::string& w) {
    static const std::vector<std::string> kWords[4] = {
        {"idle", "stand", "standing"}, {"walk", "walking"}, {"run", "sprint", "jog"}};
    for (const std::string& k : kWords[role])
        if (k == w) return true;
    return false;
}

static int Sum() {
    static Noisy ns[3] = {Noisy(4), 5};
    int s = 0;
    for (const Noisy& n : ns) s += n.v;
    ns[0].v += 10;
    return s;
}

struct Holder {
    static const std::string& Name(int i) {
        static const std::string kNames[] = {"zero", "one", std::string("two")};
        return kNames[i];
    }
};

int main() {
    std::printf("%d %d %d %d\n", IsWord(0, "stand"), IsWord(1, "run"), IsWord(2, "jog"), IsWord(3, "x"));
    std::printf("in main\n");
    int a = Sum();
    int b = Sum();
    std::printf("%d %d\n", a, b);
    std::printf("%s %s\n", Holder::Name(2).c_str(), Holder::Name(0).c_str());
    return 0;
}
