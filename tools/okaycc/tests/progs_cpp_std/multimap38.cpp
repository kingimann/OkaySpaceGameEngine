// std::multimap and std::unordered_multimap ([multimap], [unord.multimap])
#include <cstdio>
#include <map>
#include <unordered_map>
#include <string>
int main() {
    std::multimap<int, int> m;
    m.emplace(3, 30);
    m.emplace(1, 10);
    m.emplace(3, 31);
    m.insert(std::make_pair(2, 20));
    m.emplace(3, 32);
    for (auto &kv : m) std::printf("%d:%d ", kv.first, kv.second);
    std::printf("| %d %d %d\n", (int)m.size(), (int)m.count(3), (int)m.count(5));
    auto r = m.equal_range(3);
    int sum = 0;
    for (auto it = r.first; it != r.second; ++it) sum += it->second;
    std::printf("%d %d %d\n", sum, m.find(2)->second, m.find(7) == m.end() ? 1 : 0);
    std::multimap<int, int> copy = m;
    int erased = (int)m.erase(3);
    std::printf("%d %d\n", erased, (int)m.size());
    copy.erase(copy.find(1));
    for (auto &kv : copy) std::printf("%d:%d ", kv.first, kv.second);
    std::printf("\n");
    std::unordered_multimap<std::string, int> u;
    u.emplace("a", 1);
    u.emplace("b", 2);
    u.emplace("a", 3);
    u.emplace("c", 4);
    u.emplace("a", 5);
    auto ur = u.equal_range("a");
    int us = 0, un = 0;
    for (auto it = ur.first; it != ur.second; ++it) { us += it->second; ++un; }
    std::printf("%d %d %d %d\n", us, un, (int)u.count("b"), (int)u.size());
    u.erase(ur.first, ur.second);
    std::printf("%d %d %d\n", (int)u.size(), (int)u.count("a"), u.find("c")->second);
    std::unordered_multimap<int *, int> pend;
    int k1 = 0, k2 = 0;
    pend.emplace(&k1, 1);
    pend.emplace(&k2, 2);
    pend.emplace(&k1, 3);
    auto pr = pend.equal_range(&k1);
    int ps = 0;
    for (auto it = pr.first; it != pr.second; ++it) ps += it->second;
    pend.erase(pr.first, pr.second);
    std::printf("%d %d\n", ps, (int)pend.size());
    return 0;
}
