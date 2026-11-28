// Round 34: deduced reference return types, auto &f(), const auto &, and a lambda's
// -> auto & ([dcl.spec.auto.general] p3, [dcl.type.auto.deduct] p4), and a static reference
// local bound the first time control passes it ([stmt.dcl] p3): the pattern of
// Render/CameraStack.hpp, static std::unordered_map<..> &images = []() -> auto & {..}();
#include <cstdio>
#include <map>
#include <string>

static int calls = 0;
auto &counter() {
    static int n = 4;
    return n;
}
const auto &first(const std::string &a, const std::string &b) { return a < b ? a : b; }
int &pick() {
    ++calls;
    static int v = 3;
    return v;
}
int bump() {
    static int &r = pick();
    return r++;
}
std::map<std::string, int> &table() {
    static std::map<std::string, int> &m = []() -> auto & {
        static std::map<std::string, int> t;
        t["seed"] = 1;
        return t;
    }();
    return m;
}

int main() {
    counter() += 2;
    std::printf("%d\n", counter());
    std::string x = "pear", y = "apple";
    std::printf("%s\n", first(x, y).c_str());
    int b1 = bump();
    int b2 = bump();
    int now = pick();
    std::printf("%d %d %d %d\n", b1, b2, now, calls);
    table()["a"] = 3;
    table()["b"] += 2;
    int ta = table()["a"], ts = table()["seed"];
    std::printf("%d %d %d\n", ta, ts, (int)table().size());
    int v = 9;
    auto get = [](int &q) -> const auto & { return q; };
    auto ref = [&v]() -> auto & { return v; };
    ref() = 11;
    int gv = get(v);
    std::printf("%d %d\n", gv, v);
    return 0;
}
