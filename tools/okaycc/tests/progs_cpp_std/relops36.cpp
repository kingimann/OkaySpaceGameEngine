// == and != of unordered_map ([unord.req.general]) and variant ([variant.relops]): Net/NetDelta.cpp
// compares two unordered_maps, Script/Interpreter.cpp two variants.
#include <cstdio>
#include <string>
#include <unordered_map>
#include <variant>
struct Q { int x = 0; bool operator==(const Q& o) const { return x == o.x; } };
int main() {
    std::unordered_map<std::string, Q> a, b;
    a["k"].x = 1; b["k"].x = 1; a["j"].x = 2; b["j"].x = 2;
    std::printf("%d", (int)(a == b)); b["j"].x = 3; std::printf("%d", (int)(a == b)); b.erase("j"); std::printf("%d%d\n", (int)(a == b), (int)(a != b));
    std::unordered_map<std::string, std::string> s1{{"a", "1"}}, s2{{"a", "1"}};
    std::printf("%d\n", (int)(s1 == s2));
    using V = std::variant<std::monostate, int, std::string>;
    V x = 3, y = 3, z = std::string("3"), w;
    std::printf("%d %d %d %d %d\n", (int)(x == y), (int)(x == z), (int)(z == V(std::string("3"))), (int)(w == V()), (int)(x != z));
    return 0;
}
