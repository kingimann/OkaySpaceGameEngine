// Round 42: a braced list as an argument of a temporary or a member initializer
// (std::vector<std::string>({"a", "b"}), m_v({1, 2}), and m_w{1, 2} for a member with an
// initializer-list constructor), an initializer-clause ([expr.call] p1,
// [dcl.init] p1). Round 41 stopped with "expected an expression".
#include <cstdio>
#include <string>
#include <vector>
namespace geo {
struct Pt {
    int x, y;
};
struct Path {
    std::vector<Pt> pts;
    explicit Path(std::vector<Pt> p) : pts(p) {}
};
}  // namespace geo
struct Holder {
    std::vector<int> v, w;
    Holder() : v({7, 8, 9}), w{1, 2} {}
};
static std::vector<std::string> Split() { return {"a", "b"}; }
int main() {
    bool same = Split() == std::vector<std::string>({"a", "b"});
    std::vector<int> ids = std::vector<int>({3, 4, 5});
    geo::Path p = geo::Path({{1, 2}, {3, 4}});
    Holder h;
    std::printf("%d %d %d %d %d\n", same ? 1 : 0, (int)ids.size(), (int)p.pts.size(), p.pts[1].y, h.v[2] + 10 * (int)h.w.size());
    return 0;
}
