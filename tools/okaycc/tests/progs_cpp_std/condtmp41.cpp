// c ? x : f() with x an lvalue and f() a temporary of one class: the result is a prvalue, a new
// object copied from x or moved from f()'s ([expr.cond] p7.1). Round 40 made it *(c ? &x : &tmp),
// x itself, and a function taking it by const reference got a byte copy that was then destroyed, so
// x's buffer was freed while x still owned it (Browser/Css.cpp's ParseGridPair). Also with both
// branches temporaries, as a function argument, after an assignment and as an initializer.
#include <cstdio>
#include <string>

struct G {
    std::string name;
    int line = 0;
};
static G Parse(const std::string& s) {
    G g;
    g.name = s + " parsed, long enough for the heap";
    g.line = (int)s.size();
    return g;
}
static std::string Make(const char* s) { return std::string(s) + " made, long enough for the heap"; }
static void Pair(const std::string& v, G& a) {
    const std::size_t slash = v.find('/');
    a = Parse(slash == std::string::npos ? v : v.substr(0, slash));
}

int main() {
    std::string v = "whole line with no slash, long enough for the heap";
    G a;
    for (int k = 0; k < 3; ++k) {
        Pair(v, a);
        std::string other = "another string of the same length to reuse a freed block!";
        std::printf("%s | %d | %s\n", v.c_str(), a.line, other.c_str());
    }
    Pair("span two / auto, long enough for the heap", a);
    std::printf("%s %d\n", a.name.c_str(), a.line);
    for (int k = 0; k < 2; ++k) {
        std::string s = k ? v : Make("x");
        G g = Parse(k ? Make("y") : Make("z"));
        std::printf("%s | %s | %s\n", s.c_str(), g.name.c_str(), v.c_str());
    }
    return 0;
}
