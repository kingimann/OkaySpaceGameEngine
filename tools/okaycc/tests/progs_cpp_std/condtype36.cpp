// The type of c ? a : b ([expr.cond]). Two branches of one type keep it, unpromoted (p6): a bool,
// a char, a short; it was an int, so V{c ? t : true} called V(int) and not V(bool), name(c ? x : y)
// took the int overload and sizeof(c ? x : y) was 4 (silent wrong code). A class branch with an
// explicit constructor and operator bool beside a bool branch converts to bool (p4; ActiveFlag in
// Scripting/OkayScriptVM_Physics.cpp).
#include <cstdio>
#include <string>
struct AF {
    explicit AF(bool on = true) : m(on) {}
    operator bool() const { return m; }
    bool m;
};
struct G {
    AF active{false};
};
struct V {
    V(bool b) : k(b ? 1 : 2) {}
    V(int i) : k(i * 10) {}
    int k;
};
static const char* name(bool) { return "bool"; }
static const char* name(int) { return "int"; }
static const char* name(char) { return "char"; }
static const char* name(short) { return "short"; }
static const char* name(unsigned char) { return "uchar"; }
int main(int argc, char**) {
    G go;
    G* g = argc > 0 ? &go : nullptr;
    bool c = argc > 0, t = false;
    V v1{t};
    V v2{g ? t : true};
    V v3{g ? g->active : true};
    V v4(g ? g->active : true);
    bool b = g ? g->active : false;
    std::printf("%d %d %d %d %d\n", v1.k, v2.k, v3.k, v4.k, (int)b);
    char x = 'x', y = 'y';
    short s1 = -3, s2 = 4;
    unsigned char u1 = 200, u2 = 100;
    std::printf("%s %s %s %s %s %s\n", name(c ? true : false), name(c ? x : y), name(c ? s1 : s2), name(c ? x : 'z'),
                name(c ? u1 : u2), name(c ? x : 1));
    std::printf("%zu %zu %zu\n", sizeof(c ? x : y), sizeof(c ? true : false), sizeof(c ? x : 1));
    std::string s;
    s += c ? x : y;
    s += !c ? 'a' : 'b';
    std::printf("%s\n", s.c_str());
    int sum = (c ? u1 : u2) + (c ? u1 : u2);
    std::printf("%d %d\n", sum, (c ? s1 : s2) * 2);
    bool flags[2] = {c ? true : false, !c ? true : false};
    std::printf("%d %d\n", flags[0], flags[1]);
    return 0;
}
