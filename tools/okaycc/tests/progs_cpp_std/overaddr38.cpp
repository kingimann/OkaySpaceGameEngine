// The address of an overloaded function where a pointer to function is wanted: the overload
// whose type is the target's ([over.over] p1-p2), in an argument and in an initialization.
#include <cstdio>
#include <string>
struct IA {
    static bool Get(const std::string &n) { return n.size() > 2; }
    static bool Get(const std::string &n, int p) { return (int)n.size() == p; }
};
static int Over(int a) { return a + 1; }
static int Over(int a, int b) { return a * b; }
int main() {
    auto action = [&](const char *name, bool (*any)(const std::string &), bool (*one)(const std::string &, int)) {
        std::printf("%s %d %d\n", name, any("abc"), one("abcd", 4));
    };
    action("get", &IA::Get, &IA::Get);
    int (*f2)(int, int) = &Over;
    int (*f1)(int) = Over;
    std::printf("%d %d\n", f2(3, 4), f1(3));
    return 0;
}
