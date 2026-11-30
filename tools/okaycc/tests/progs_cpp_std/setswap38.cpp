// swap of std::set, std::unordered_set and std::unordered_map ([container.reqmts], [set],
// [unord.set], [unord.map]).
#include <cstdio>
#include <set>
#include <unordered_set>
#include <unordered_map>
int main() {
    std::set<int> a{1, 2, 3}, b{9};
    a.swap(b);
    std::printf("%d %d %d %d\n", (int)a.size(), (int)b.size(), *a.begin(), (int)b.count(2));
    std::unordered_set<int> u{4, 5}, w;
    u.swap(w);
    std::printf("%d %d %d\n", (int)u.size(), (int)w.size(), (int)w.count(5));
    std::unordered_map<int, int> m{{1, 10}}, n{{2, 20}, {3, 30}};
    m.swap(n);
    std::printf("%d %d %d %d\n", (int)m.size(), (int)n.size(), m[3], n[1]);
    return 0;
}
