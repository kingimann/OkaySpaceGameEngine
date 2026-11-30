// Round 42: a char array member with a string literal as its default member initializer
// (char company[16] = "OkaySpace";, [dcl.init.string]). Round 41 said "cannot assign to this expression"
// (editor/ProjectState.hpp's ProjectSettings).
#include <cstdio>
#include <cstring>
struct Settings {
    char company[16] = "OkaySpace";
    char name[8] = {'a', 'b'};
    int level = 3;
};
struct Holder {
    char tag[6] = "abc";
    Holder() {}
};
int main() {
    Settings s;
    Holder h;
    std::printf("%s %s %d %s %d\n", s.company, s.name, s.level, h.tag, (int)s.company[12]);
    std::strcpy(s.company, "x");
    Settings t = s;
    std::printf("%s\n", t.company);
    return 0;
}
