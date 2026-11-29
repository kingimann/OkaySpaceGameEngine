// Round 34: overloads that differ only in the const of a reference or pointer parameter are
// two functions ([over.load] p3, [dcl.fct] p5: only the top-level const is dropped), and a
// call chooses the less const-qualified binding ([over.ics.rank] p3.2.6).
#include <cstdio>
#include <string>

static int f(std::string &s) { s += "!"; return 1; }
static int f(const std::string &s) { return 2 + (int)s.size(); }
int g(const int *p) { return *p + 100; }
int g(int *p) { *p += 1; return *p; }
int h(int &x) { return x; }
int h(const int &x) { return -x; }

struct Box {
    std::string name = "box";
    int get(std::string &out) const { out = name; return 1; }
    int get(const std::string &) const { return 2; }
};

std::string make() { return "tmp"; }

int main() {
    std::string a = "ab";
    const std::string b = "xyz";
    int r = f(a);
    std::printf("%d %s\n", r, a.c_str());
    std::printf("%d\n", f(b));
    std::printf("%d\n", f(make()));
    std::printf("%d\n", f(std::string("four")));
    int n = 5;
    const int c = 7;
    int r1 = g(&n);
    int r2 = g(&c);
    std::printf("%d %d %d\n", r1, r2, n);
    const int *pc = &n;
    std::printf("%d\n", g(pc));
    std::printf("%d %d %d\n", h(n), h(c), h(3));
    Box box;
    std::string o;
    int r3 = box.get(o);
    int r4 = box.get(std::string("q"));
    std::printf("%d %s %d\n", r3, o.c_str(), r4);
    return 0;
}
