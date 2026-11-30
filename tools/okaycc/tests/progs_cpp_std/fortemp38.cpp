// for (t = f(); ..; ..) with f returning a class with a destructor: the init-statement's
// temporaries live to the end of that full-expression ([stmt.for], [class.temporary] p4).
#include <cstdio>
#include <string>
struct Tok { int kind; std::string text; };
struct Sc {
    int i = 0;
    Tok Next() { ++i; return Tok{i < 4 ? 1 : 0, "t" + std::to_string(i)}; }
};
int main() {
    Sc sc;
    Tok t = sc.Next();
    int n = 0;
    std::string all;
    for (t = sc.Next(); t.kind != 0; t = sc.Next()) { ++n; all += t.text; }
    std::printf("%d %s %s\n", n, all.c_str(), t.text.c_str());
    return 0;
}
