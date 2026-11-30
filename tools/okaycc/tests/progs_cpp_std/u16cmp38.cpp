// basic_string<C>::compare(pos1, n1, str, pos2, n2) and compare(pos1, n1, s[, n2]) ([string.compare])
#include <cstdio>
#include <string>
static int sg(int v) { return v < 0 ? -1 : v > 0 ? 1 : 0; }
int main() {
    std::u16string a = u"hello world";
    std::u16string b = u"say hello";
    std::printf("%d %d %d\n", sg(a.compare(0, 5, b, 4, 5)), sg(a.compare(0, 5, b, 0, 3)), sg(a.compare(6, 5, b, 4, 5)));
    std::printf("%d %d %d\n", sg(a.compare(0, 5, b, 4)), sg(a.compare(0, 5, u"hello")), sg(a.compare(0, 4, u"hellp", 4)));
    std::u32string c = U"abc";
    std::printf("%d %d\n", sg(c.compare(1, 2, U"xbc", 1, 2)), sg(c.compare(0, 1, U"b")));
    std::string s = "abcdef", t = "xxcdyy";
    std::printf("%d %d\n", sg(s.compare(2, 2, t, 2, 2)), sg(s.compare(1, 3, t)));
    return 0;
}
