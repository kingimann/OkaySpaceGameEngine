// Round 42: std::multiset ([multiset]): equal keys kept, count, find, equal_range, erase of one
// element and of a key, another comparison. Round 41 had no multiset ("'long' is not in this subset").
#include <cstdio>
#include <set>
#include <string>
#include <tuple>
int main() {
    std::multiset<std::tuple<long long, long long, long long>> k;
    k.insert(std::make_tuple(1LL, 2LL, 3LL));
    k.insert(std::make_tuple(1LL, 2LL, 3LL));
    k.insert(std::make_tuple(0LL, 9LL, 3LL));
    std::multiset<std::string> words = {"b", "a", "b", "c", "b"};
    std::printf("%d %d %d\n", (int)k.size(), (int)words.count("b"), (int)words.count("z"));
    for (const std::string &w : words) std::printf("%s ", w.c_str());
    std::printf("\n");
    words.erase(words.find("b"));
    std::printf("%d\n", (int)words.count("b"));
    std::printf("%d\n", (int)words.erase("b"));
    auto r = words.equal_range("a");
    std::printf("%s %d\n", r.first->c_str(), r.first == words.begin() ? 1 : 0);
    std::multiset<int, std::greater<int>> g{3, 1, 3, 2};
    for (int v : g) std::printf("%d", v);
    std::printf("\n%lld\n", std::get<1>(*k.begin()));
    return 0;
}
