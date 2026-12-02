// std::min_element and std::max_element with a comparison ([alg.min.max]), over map and unordered_map entries.
#include <cstdio>
#include <algorithm>
#include <unordered_map>
#include <map>
#include <string>
struct S { double lastSeen; };
int main() {
    std::unordered_map<std::string, S> m;
    m["a"] = S{3}; m["b"] = S{1}; m["c"] = S{2};
    auto q = std::min_element(m.begin(), m.end(),
                              [](const auto& a, const auto& b) { return a.second.lastSeen < b.second.lastSeen; });
    std::printf("%s\n", q->first.c_str());
    std::map<int, S> mm{{1, S{5}}, {2, S{4}}};
    auto r = std::max_element(mm.begin(), mm.end(), [](const auto& a, const auto& b) { return a.second.lastSeen < b.second.lastSeen; });
    std::printf("%d\n", r->first);
    return 0;
}
