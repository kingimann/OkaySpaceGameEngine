// Round 40: try_emplace(k) with no value arguments: the mapped value is value-initialized when the
// key is new, and nothing changes when it is there ([map.modifiers], [unord.map.modifiers]).
#include <cstdio>
#include <map>
#include <string>
#include <unordered_map>

int main() {
    std::unordered_map<std::string, int> u;
    auto a = u.try_emplace("k");
    a.first->second += 4;
    auto b = u.try_emplace("k");
    std::printf("%d %d %d %zu\n", (int)a.second, (int)b.second, b.first->second, u.size());
    std::map<int, std::string> m;
    auto c = m.try_emplace(3);
    c.first->second = "three";
    auto d = m.try_emplace(3);
    std::printf("%d %d [%s] %zu\n", (int)c.second, (int)d.second, d.first->second.c_str(), m.size());
    return 0;
}
