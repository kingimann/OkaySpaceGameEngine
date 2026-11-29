// The third operand of ?: is an assignment-expression ([expr.cond], [gram.expr]): c ? a : b = 5 is
// c ? a : (b = 5). Silent wrong code before: it was read as in C, (c ? a : b) = 5, which set a
// (Render/X3dReader.cpp: AttrOr(..) == "false" ? geo.ccw = false : geo.ccw = true). And a built-in
// assignment or prefix ++ is an lvalue ([expr.ass] p1, [expr.pre.incr] p1): &(m[k] = g) of a plain
// struct (Graphics/TtfFont.cpp), &(x = 9), &++x, the left operand evaluated once.
#include <cstdio>
#include <string>
#include <unordered_map>
struct Glyph {
    int x0 = 0, x1 = 0;
};
struct G {
    int w = 0;
    std::string n;
};
static int calls = 0;
static int& pick(int& v) {
    ++calls;
    return v;
}
int main(int argc, char**) {
    bool c = argc > 0;
    int a = 0, b = 0;
    c ? a : b = 5;
    std::printf("%d %d\n", a, b);
    bool ccw = true;
    std::string s = argc > 5 ? "true" : "false";
    s == "false" ? ccw = false : ccw = true;
    std::printf("%d\n", (int)ccw);
    int r = !c ? 1 : a = 7;
    std::printf("%d %d\n", r, a);
    std::unordered_map<unsigned, Glyph> extra;
    Glyph g;
    g.x0 = 3;
    g.x1 = 4;
    const Glyph* p = &(extra[65u] = g);
    std::printf("%d %d %zu\n", p->x0, p->x1, extra.size());
    std::unordered_map<unsigned, G> named;
    G h;
    h.w = 2;
    h.n = "n";
    const G* q = &(named[1u] = h);
    std::printf("%d %s\n", q->w, q->n.c_str());
    int x = 0;
    int* px = &(x = 9);
    int* py = &++x;
    int* pz = &(pick(x) += 1);
    std::printf("%d %d %d %d %d\n", *px, *py, *pz, x, calls);
    return 0;
}
