// std::equal(first, last, first2, pred) ([alg.equal] p1; Modeling/Modifiers.cpp) and
// for (const auto *row : {re, im}) over arrays, each decayed to a pointer to its first element
// ([conv.array], [dcl.type.auto.deduct] p4; Modeling/UVUnwrap.cpp).
#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>
struct V3 { float x, y, z; };
int main() {
    std::vector<V3> a{{1, 2, 3}, {4, 5, 6}}, b = a;
    bool same = std::equal(a.begin(), a.end(), b.begin(), [](const V3& p, const V3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; });
    b[1].z = 0;
    bool diff = std::equal(a.begin(), a.end(), b.begin(), [](const V3& p, const V3& q) { return p.z == q.z; });
    std::vector<int> c{1, 2}, d{1, 2};
    std::printf("%d %d %d %d\n", (int)same, (int)diff, (int)std::equal(c.begin(), c.end(), d.begin()), (int)std::equal(c.begin(), c.end(), d.begin(), d.end()));
    const std::pair<int, double> re[2] = {{1, 0.5}, {2, 1.5}};
    const std::pair<int, double> im[2] = {{3, 2.5}, {4, 3.5}};
    double t = 0; int n = 0;
    for (const auto* row : {re, im}) for (int k = 0; k < 2; ++k) { t += row[k].second; n += row[k].first; }
    std::printf("%.1f %d\n", t, n);
    return 0;
}
