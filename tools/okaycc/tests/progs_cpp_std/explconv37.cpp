// explicit conversion functions ([class.conv.fct] p2): one is used only for direct-initialization
// and explicit conversions (static_cast, a cast, T(e)) and for a contextual conversion to bool
// (if, while, !, &&, ||, ?:: [conv] p4); in copy-initialization, arithmetic and arguments only the
// non-explicit ones count ([over.match.copy] p1.2, [over.match.conv] p1.1).
#include <cstdio>
#include <string>

struct V {
    int v;
    // first, so "the first conversion function" is the explicit one
    explicit operator bool() const { return v > 100; }
    operator int() const { return v * 10; }
};

struct W {
    int v;
    operator int() const { return v + 1; }
    explicit operator bool() const { return v == 7; }
    explicit operator std::string() const { return "w" + std::to_string(v); }
};

static const char* Take(int) { return "int"; }
static const char* Take(const std::string&) { return "string"; }

int main() {
    V a{3};
    int x = a;
    int y = a + 1;
    long z = a;
    std::printf("%d %d %ld\n", x, y, z);
    std::printf("%d %d %d %d\n", a ? 1 : 2, !a ? 1 : 0, (a && true) ? 1 : 0, (a || false) ? 1 : 0);
    if (a) std::printf("if yes\n");
    else std::printf("if no\n");
    std::printf("%d %d %d\n", (int)static_cast<bool>(a), (int)(bool)a, (int)bool(a));
    std::printf("%d %d\n", static_cast<int>(a), (int)a);
    int n = 0;
    V b{150};
    while (b && n < 3) ++n;
    std::printf("%d\n", n);
    W w{7};
    std::printf("%d %d %d %s\n", (int)w, w ? 1 : 0, w * 2, static_cast<std::string>(w).c_str());
    std::printf("%s\n", Take(w));
    W w2{2};
    std::printf("%d %d\n", w2 ? 1 : 0, w2 + 0);
    return 0;
}
