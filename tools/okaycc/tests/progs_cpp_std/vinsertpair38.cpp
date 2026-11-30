// v.insert(pos, {a, b}) for a vector of pairs: the list makes one pair (const T&), not an
// initializer_list<pair> of numbers ([over.ics.list] p7, [vector.modifiers]).
#include <cstdio>
#include <vector>
#include <utility>
int main() {
    std::vector<std::pair<int, int>> a;
    a.push_back({1, 2});
    a.insert(a.begin(), {-1, -1});
    int na = 5;
    std::size_t nb = 6;
    a.push_back({na, (int)nb});
    for (auto &p : a) std::printf("%d,%d ", p.first, p.second);
    std::printf("\n");
    return 0;
}
