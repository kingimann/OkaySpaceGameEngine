// Boolean.cpp: the exact mesh boolean and the repair of self-crossing faces (Boolean.hpp says what and from which
// papers). Our own code: the box tree, the triangle-pair cut, the triangulation of each cut face, the pieces and their
// winding numbers are written here from the papers named in Boolean.hpp and Predicates.hpp.
#include "okay/Modeling/Boolean.hpp"
#include "okay/Modeling/Predicates.hpp"
#include "okay/Core/StringId.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <numeric>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace okay::modeling {
namespace {

using exact::Point2;
using exact::Point3;

inline std::uint64_t PairKey(int a, int b) { return ((std::uint64_t)(std::uint32_t)a << 32) | (std::uint32_t)b; }
inline std::uint64_t EdgeKey(int a, int b) { return a < b ? PairKey(a, b) : PairKey(b, a); }
inline Point3 Sub3(const Point3& a, const Point3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Point3 Cross3(const Point3& a, const Point3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline double Dot3(const Point3& a, const Point3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline double Len3(const Point3& a) { return std::sqrt(Dot3(a, a)); }

struct UnionFind {
    std::vector<int> p;
    explicit UnionFind(int n) : p((std::size_t)n) { std::iota(p.begin(), p.end(), 0); }
    int Find(int x) { while (p[(std::size_t)x] != x) x = p[(std::size_t)x] = p[(std::size_t)p[(std::size_t)x]]; return x; }
    void Join(int a, int b) { a = Find(a); b = Find(b); if (a != b) p[(std::size_t)std::max(a, b)] = std::min(a, b); }
};

// ---- The soup: every input triangle, its corners welded by place, split per connected piece ----------------------
struct Soup {
    std::vector<Point3> P, D;                 // corner places and their push directions
    std::vector<std::array<int, 3>> T;        // triangles (soup corner numbers)
    std::vector<int> src, mesh, comp;         // per triangle: triangle in the combined mesh, which input, which piece
    int comps = 0;
    std::vector<int> compMesh;                // per piece: its input
    std::vector<char> compClosed;             // per piece: no open or one-way edges
    std::vector<std::array<double, 6>> compBox;
    std::vector<std::vector<int>> compTris;
    std::vector<char> meshClosed;
};

// sign[m]: +1 grows input m a hair, -1 shrinks it; scale[m]: how big its push is next to the other input's.
Soup BuildSoup(const Mesh& c, const std::vector<int>& meshOf, int meshCount, const double sign[], const double scale[]) {
    Soup s;
    // Weld corners closer than a millionth of the model's size (a sphere's seam, a pole: places one rounding apart).
    Vec3 lo, hi;
    c.Bounds(lo, hi);
    const double size = std::max({(double)hi.x - lo.x, (double)hi.y - lo.y, (double)hi.z - lo.z, 1e-30});
    const double tol = size * 1e-6;
    std::unordered_map<std::uint64_t, std::vector<int>> cells;
    auto cellOf = [&](double v) { return (std::int64_t)std::floor(v / tol); };
    auto cellKey = [](std::int64_t x, std::int64_t y, std::int64_t z) {
        return ((std::uint64_t)(x & 0x1FFFFF) << 42) | ((std::uint64_t)(y & 0x1FFFFF) << 21) | (std::uint64_t)(z & 0x1FFFFF); };
    std::vector<int> base(c.vertices.size());
    std::vector<Point3> baseP;
    for (std::size_t i = 0; i < c.vertices.size(); ++i) {
        const Point3 p{(double)c.vertices[i].x, (double)c.vertices[i].y, (double)c.vertices[i].z};
        const std::int64_t cx = cellOf(p[0]), cy = cellOf(p[1]), cz = cellOf(p[2]);
        int found = -1;
        for (std::int64_t dx = -1; dx <= 1 && found < 0; ++dx)
            for (std::int64_t dy = -1; dy <= 1 && found < 0; ++dy)
                for (std::int64_t dz = -1; dz <= 1 && found < 0; ++dz) {
                    auto it = cells.find(cellKey(cx + dx, cy + dy, cz + dz));
                    if (it == cells.end()) continue;
                    for (int b : it->second) {
                        const Point3& q = baseP[(std::size_t)b];
                        if (std::fabs(q[0] - p[0]) <= tol && std::fabs(q[1] - p[1]) <= tol && std::fabs(q[2] - p[2]) <= tol) { found = b; break; }
                    }
                }
        if (found < 0) {
            found = (int)baseP.size();
            baseP.push_back(p);
            cells[cellKey(cx, cy, cz)].push_back(found);
        }
        base[i] = found;
    }
    // Usable triangles: three different corners that are not on one line.
    std::vector<std::array<int, 3>> bt;
    std::vector<int> bsrc;
    const int nt = c.TriangleCount();
    for (int t = 0; t < nt; ++t) {
        const int i0 = c.triangles[(std::size_t)t * 3], i1 = c.triangles[(std::size_t)t * 3 + 1], i2 = c.triangles[(std::size_t)t * 3 + 2];
        if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= (int)base.size() || i1 >= (int)base.size() || i2 >= (int)base.size()) continue;
        const int a = base[(std::size_t)i0], b = base[(std::size_t)i1], d = base[(std::size_t)i2];
        if (a == b || b == d || a == d) continue;
        const Point3 &pa = baseP[(std::size_t)a], &pb = baseP[(std::size_t)b], &pd = baseP[(std::size_t)d];
        bool line = true;
        for (int ax = 0; ax < 3 && line; ++ax) {
            const int u = (ax + 1) % 3, v = (ax + 2) % 3;
            line = exact::Orient2d({pa[(std::size_t)u], pa[(std::size_t)v]}, {pb[(std::size_t)u], pb[(std::size_t)v]}, {pd[(std::size_t)u], pd[(std::size_t)v]}) == 0;
        }
        if (line) continue;
        bt.push_back({a, b, d});
        bsrc.push_back(t);
    }
    // Pieces: triangles of one input joined by a shared edge.
    const int nb = (int)bt.size();
    UnionFind uf(nb);
    {
        std::vector<std::unordered_map<std::uint64_t, int>> first((std::size_t)meshCount);
        for (int t = 0; t < nb; ++t) {
            const int m = meshOf[(std::size_t)bsrc[(std::size_t)t]];
            for (int k = 0; k < 3; ++k) {
                auto it = first[(std::size_t)m].emplace(EdgeKey(bt[(std::size_t)t][(std::size_t)k], bt[(std::size_t)t][(std::size_t)((k + 1) % 3)]), t);
                if (!it.second) uf.Join(t, it.first->second);
            }
        }
    }
    std::vector<int> compOf((std::size_t)nb, -1), compId((std::size_t)nb, -1);
    for (int t = 0; t < nb; ++t) {
        const int r = uf.Find(t);
        if (compId[(std::size_t)r] < 0) { compId[(std::size_t)r] = s.comps++; s.compMesh.push_back(meshOf[(std::size_t)bsrc[(std::size_t)t]]); }
        compOf[(std::size_t)t] = compId[(std::size_t)r];
    }
    // A corner used by two pieces gets one soup corner per piece, so each piece is pushed along its own normals.
    std::unordered_map<std::uint64_t, int> corner;
    s.T.resize((std::size_t)nb);
    for (int t = 0; t < nb; ++t)
        for (int k = 0; k < 3; ++k) {
            const int b = bt[(std::size_t)t][(std::size_t)k];
            auto it = corner.emplace(PairKey(b, compOf[(std::size_t)t]), (int)s.P.size());
            if (it.second) s.P.push_back(baseP[(std::size_t)b]);
            s.T[(std::size_t)t][(std::size_t)k] = it.first->second;
        }
    s.src = bsrc;
    s.comp = compOf;
    s.mesh.resize((std::size_t)nb);
    for (int t = 0; t < nb; ++t) s.mesh[(std::size_t)t] = meshOf[(std::size_t)bsrc[(std::size_t)t]];
    // Corner normals weighted by the corner angle (a box corner gets the even diagonal: every face around it moves out).
    std::vector<Point3> nrm(s.P.size(), Point3{0, 0, 0});
    for (int t = 0; t < nb; ++t) {
        const auto& tr = s.T[(std::size_t)t];
        Point3 n = Cross3(Sub3(s.P[(std::size_t)tr[1]], s.P[(std::size_t)tr[0]]), Sub3(s.P[(std::size_t)tr[2]], s.P[(std::size_t)tr[0]]));
        const double l = Len3(n);
        if (!(l > 0)) continue;
        for (int k = 0; k < 3; ++k) {
            const Point3 e1 = Sub3(s.P[(std::size_t)tr[(std::size_t)((k + 1) % 3)]], s.P[(std::size_t)tr[(std::size_t)k]]);
            const Point3 e2 = Sub3(s.P[(std::size_t)tr[(std::size_t)((k + 2) % 3)]], s.P[(std::size_t)tr[(std::size_t)k]]);
            const double l1 = Len3(e1), l2 = Len3(e2);
            if (!(l1 > 0) || !(l2 > 0)) continue;
            const double ang = std::acos(std::clamp(Dot3(e1, e2) / (l1 * l2), -1.0, 1.0));
            for (int j = 0; j < 3; ++j) nrm[(std::size_t)tr[(std::size_t)k]][(std::size_t)j] += n[(std::size_t)j] / l * ang;
        }
    }
    // Each piece gets its own push size, so two pieces never move by the same amount.
    std::vector<int> nth((std::size_t)meshCount, 0);
    std::vector<double> compScale((std::size_t)s.comps);
    for (int k = 0; k < s.comps; ++k) {
        const int m = s.compMesh[(std::size_t)k];
        const double frac = std::fmod(0.6180339887498949 * (double)(nth[(std::size_t)m]++) + 0.5, 1.0);
        compScale[(std::size_t)k] = sign[m] * scale[m] * (1.0 + frac);
    }
    std::vector<int> cornerComp(s.P.size(), 0);
    for (int t = 0; t < nb; ++t) for (int k = 0; k < 3; ++k) cornerComp[(std::size_t)s.T[(std::size_t)t][(std::size_t)k]] = compOf[(std::size_t)t];
    s.D.resize(s.P.size());
    for (std::size_t i = 0; i < s.P.size(); ++i) {
        const double l = Len3(nrm[i]);
        const double f = compScale[(std::size_t)cornerComp[i]];
        s.D[i] = l > 0 ? Point3{nrm[i][0] / l * f, nrm[i][1] / l * f, nrm[i][2] / l * f} : Point3{0, 0, 0};
    }
    // Pieces: their triangles, boxes and whether they are closed (every edge used once each way).
    s.compTris.assign((std::size_t)s.comps, {});
    s.compBox.assign((std::size_t)s.comps, {1e300, 1e300, 1e300, -1e300, -1e300, -1e300});
    for (int t = 0; t < nb; ++t) {
        s.compTris[(std::size_t)compOf[(std::size_t)t]].push_back(t);
        auto& bx = s.compBox[(std::size_t)compOf[(std::size_t)t]];
        for (int k = 0; k < 3; ++k)
            for (int j = 0; j < 3; ++j) {
                bx[(std::size_t)j] = std::min(bx[(std::size_t)j], s.P[(std::size_t)s.T[(std::size_t)t][(std::size_t)k]][(std::size_t)j]);
                bx[(std::size_t)j + 3] = std::max(bx[(std::size_t)j + 3], s.P[(std::size_t)s.T[(std::size_t)t][(std::size_t)k]][(std::size_t)j]);
            }
    }
    s.compClosed.assign((std::size_t)s.comps, 1);
    {
        std::unordered_map<std::uint64_t, int> dir;
        for (int t = 0; t < nb; ++t)
            for (int k = 0; k < 3; ++k) {
                const int a = s.T[(std::size_t)t][(std::size_t)k], b = s.T[(std::size_t)t][(std::size_t)((k + 1) % 3)];
                dir[PairKey(a, b)] += 1;
            }
        for (int t = 0; t < nb; ++t)
            for (int k = 0; k < 3; ++k) {
                const int a = s.T[(std::size_t)t][(std::size_t)k], b = s.T[(std::size_t)t][(std::size_t)((k + 1) % 3)];
                auto f = dir.find(PairKey(a, b));
                auto r = dir.find(PairKey(b, a));
                if (f->second != 1 || r == dir.end() || r->second != 1) s.compClosed[(std::size_t)compOf[(std::size_t)t]] = 0;
            }
    }
    s.meshClosed.assign((std::size_t)meshCount, 1);
    for (int k = 0; k < s.comps; ++k) if (!s.compClosed[(std::size_t)k]) s.meshClosed[(std::size_t)s.compMesh[(std::size_t)k]] = 0;
    return s;
}

// ---- A box tree over the triangles, for the pairs whose boxes touch -------------------------------------------------
struct BoxTree {
    struct Node { double lo[3], hi[3]; int left = -1, right = -1, first = 0, count = 0; };
    std::vector<Node> nodes;
    std::vector<int> order;
    std::vector<std::array<double, 6>> box;
    void Build(const Soup& s) {
        const int n = (int)s.T.size();
        box.resize((std::size_t)n);
        std::vector<Point3> mid((std::size_t)n);
        for (int t = 0; t < n; ++t) {
            auto& b = box[(std::size_t)t];
            for (int j = 0; j < 3; ++j) { b[(std::size_t)j] = 1e300; b[(std::size_t)j + 3] = -1e300; }
            for (int k = 0; k < 3; ++k)
                for (int j = 0; j < 3; ++j) {
                    const double v = s.P[(std::size_t)s.T[(std::size_t)t][(std::size_t)k]][(std::size_t)j];
                    b[(std::size_t)j] = std::min(b[(std::size_t)j], v);
                    b[(std::size_t)j + 3] = std::max(b[(std::size_t)j + 3], v);
                }
            for (int j = 0; j < 3; ++j) mid[(std::size_t)t][(std::size_t)j] = 0.5 * (b[(std::size_t)j] + b[(std::size_t)j + 3]);
        }
        order.resize((std::size_t)n);
        std::iota(order.begin(), order.end(), 0);
        nodes.clear();
        nodes.reserve((std::size_t)std::max(1, 2 * n / 2 + 1));
        if (n == 0) return;
        std::function<int(int, int)> make = [&](int first, int count) -> int {
            const int id = (int)nodes.size();
            nodes.emplace_back();
            Node nd;
            double clo[3] = {1e300, 1e300, 1e300}, chi[3] = {-1e300, -1e300, -1e300};
            for (int j = 0; j < 3; ++j) { nd.lo[j] = 1e300; nd.hi[j] = -1e300; }
            for (int i = first; i < first + count; ++i) {
                const auto& b = box[(std::size_t)order[(std::size_t)i]];
                for (int j = 0; j < 3; ++j) {
                    nd.lo[j] = std::min(nd.lo[j], b[(std::size_t)j]);
                    nd.hi[j] = std::max(nd.hi[j], b[(std::size_t)j + 3]);
                    clo[j] = std::min(clo[j], mid[(std::size_t)order[(std::size_t)i]][(std::size_t)j]);
                    chi[j] = std::max(chi[j], mid[(std::size_t)order[(std::size_t)i]][(std::size_t)j]);
                }
            }
            if (count <= 4) { nd.first = first; nd.count = count; nodes[(std::size_t)id] = nd; return id; }
            int ax = 0;
            for (int j = 1; j < 3; ++j) if (chi[j] - clo[j] > chi[ax] - clo[ax]) ax = j;
            const int half = count / 2;
            std::nth_element(order.begin() + first, order.begin() + first + half, order.begin() + first + count,
                             [&](int x, int y) { return mid[(std::size_t)x][(std::size_t)ax] < mid[(std::size_t)y][(std::size_t)ax]; });
            const int l = make(first, half);
            const int r = make(first + half, count - half);
            nd.left = l; nd.right = r;
            nodes[(std::size_t)id] = nd;
            return id;
        };
        make(0, n);
    }
    static bool Touch(const Node& a, const Node& b) {
        for (int j = 0; j < 3; ++j) if (a.hi[j] < b.lo[j] || b.hi[j] < a.lo[j]) return false;
        return true;
    }
    bool TouchTri(int s, int t) const {
        const auto& a = box[(std::size_t)s];
        const auto& b = box[(std::size_t)t];
        for (int j = 0; j < 3; ++j) if (a[(std::size_t)j + 3] < b[(std::size_t)j] || b[(std::size_t)j + 3] < a[(std::size_t)j]) return false;
        return true;
    }
    // Every pair (s, t), s != t, once, whose boxes touch (touching counts).
    template <class F> void SelfPairs(F&& f) const {
        if (nodes.empty()) return;
        std::vector<std::pair<int, int>> stack{{0, 0}};
        while (!stack.empty()) {
            const auto [x, y] = stack.back();
            stack.pop_back();
            const Node& a = nodes[(std::size_t)x];
            const Node& b = nodes[(std::size_t)y];
            if (x != y && !Touch(a, b)) continue;
            const bool la = a.left < 0, lb = b.left < 0;
            if (la && lb) {
                for (int i = a.first; i < a.first + a.count; ++i)
                    for (int j = (x == y ? i + 1 : b.first); j < b.first + b.count; ++j) {
                        const int s = order[(std::size_t)i], t = order[(std::size_t)j];
                        if (TouchTri(s, t)) f(s, t);
                    }
                continue;
            }
            if (x == y) {
                stack.push_back({a.left, a.left});
                stack.push_back({a.right, a.right});
                stack.push_back({a.left, a.right});
            } else if (lb || (!la && (a.hi[0] - a.lo[0]) + (a.hi[1] - a.lo[1]) + (a.hi[2] - a.lo[2]) >= (b.hi[0] - b.lo[0]) + (b.hi[1] - b.lo[1]) + (b.hi[2] - b.lo[2]))) {
                stack.push_back({a.left, y});
                stack.push_back({a.right, y});
            } else {
                stack.push_back({x, b.left});
                stack.push_back({x, b.right});
            }
        }
    }
};

// ---- The arrangement: crossing points and cut segments -------------------------------------------------------------
struct CrossPoint { Point3 x; int lo, hi, tri; double t; };

struct Arrangement {
    const Soup& s;
    std::vector<CrossPoint> pts;                                    // id = soup corner count + index
    std::unordered_map<std::uint64_t, std::vector<int>> onEdge;     // soup edge -> points on it
    std::vector<std::vector<int>> inside;                           // per triangle: points inside it
    // A cut segment: where faces f0 and f1 cross, from point a to point b, with the points where a third face crosses it
    // on the way (`mids`: three faces meeting at one point, see SplitAtTriplePoints).
    struct Seg { int a, b, f0, f1; std::vector<int> mids; };
    std::vector<Seg> segList;
    std::vector<std::vector<int>> segs;                             // per triangle: its cut segments (into segList)
    std::unordered_map<std::uint64_t, int> triple;                  // three faces (sorted) -> the point where they meet
    int pairs = 0, odd = 0, triples = 0;
    bool withinPieces = false;   // also cut a piece against itself (the self-crossing repair)
    explicit Arrangement(const Soup& soup) : s(soup), inside(soup.T.size()), segs(soup.T.size()) {}

    int Orient(int a, int b, int c, int d, double* coef = nullptr, int* order = nullptr) const {
        int r = exact::Orient3dPushed(s.P[(std::size_t)a], s.P[(std::size_t)b], s.P[(std::size_t)c], s.P[(std::size_t)d],
                                      s.D[(std::size_t)a], s.D[(std::size_t)b], s.D[(std::size_t)c], s.D[(std::size_t)d], coef, order);
        if (r != 0) return r;
        // The pushes could not break the tie: decide by the corner numbers, the same way for every order of the four.
        int v[4] = {a, b, c, d};
        int swaps = 0;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j + 1 < 4 - i; ++j)
                if (v[j] > v[j + 1]) { std::swap(v[j], v[j + 1]); ++swaps; }
        if (coef) { coef[0] = coef[1] = coef[2] = coef[3] = 0.0; }
        if (order) *order = 4;
        return (swaps & 1) ? -1 : 1;
    }
    struct PK { int lo, hi, tri; bool operator==(const PK& o) const { return lo == o.lo && hi == o.hi && tri == o.tri; } };
    struct PKH { std::size_t operator()(const PK& k) const {
        std::uint64_t h = (std::uint64_t)(std::uint32_t)k.lo * 0x9E3779B97F4A7C15ull;
        h ^= (std::uint64_t)(std::uint32_t)k.hi * 0xC2B2AE3D27D4EB4Full + (h << 7) + (h >> 3);
        h ^= (std::uint64_t)(std::uint32_t)k.tri * 0x165667B19E3779F9ull + (h << 11) + (h >> 5);
        return (std::size_t)h; } };
    std::unordered_map<PK, int, PKH> byKey;                         // (edge, triangle) -> point
    // The point where edge (a, b) crosses triangle `tri`; ca, cb are the push polynomials of a and b against its plane.
    int PointOn(int a, int b, int tri, const double* ca, int oa, const double* cb, int ob) {
        const int lo = std::min(a, b), hi = std::max(a, b);
        const int base = (int)s.P.size();
        auto ins = byKey.emplace(PK{lo, hi, tri}, (int)pts.size());
        if (!ins.second) return base + ins.first->second;
        const int k = std::min(std::min(oa, ob), 3);
        double t = 0.5;
        const double den = ca[k] - cb[k];
        if (den != 0.0 && std::isfinite(den)) t = ca[k] / den;
        if (!(t >= 0.0)) t = 0.0;
        if (!(t <= 1.0)) t = 1.0;
        if (a > b) t = 1.0 - t;   // along lo -> hi
        const Point3& pl = s.P[(std::size_t)lo];
        const Point3& ph = s.P[(std::size_t)hi];
        Point3 x;
        for (int j = 0; j < 3; ++j)
            x[(std::size_t)j] = t <= 0.0 ? pl[(std::size_t)j] : t >= 1.0 ? ph[(std::size_t)j]
                              : t < 0.5 ? pl[(std::size_t)j] + t * (ph[(std::size_t)j] - pl[(std::size_t)j])
                                        : ph[(std::size_t)j] - (1.0 - t) * (ph[(std::size_t)j] - pl[(std::size_t)j]);
        const int id = base + (int)pts.size();
        pts.push_back({x, lo, hi, tri, t});
        onEdge[EdgeKey(lo, hi)].push_back(id);
        inside[(std::size_t)tri].push_back(id);
        return id;
    }
    void Pair(int t, int u) {
        const auto& A = s.T[(std::size_t)t];
        const auto& B = s.T[(std::size_t)u];
        if (s.comp[(std::size_t)t] == s.comp[(std::size_t)u]) {
            if (!withinPieces) return;   // a boolean cuts the inputs' pieces against each other, not each against itself
            for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) if (A[(std::size_t)i] == B[(std::size_t)j]) return;   // neighbours
            // Two faces of one piece in one plane (a flat side made of many triangles) never cross.
            bool flat = true;
            for (int k = 0; k < 3 && flat; ++k)
                flat = exact::Orient3d(s.P[(std::size_t)A[0]], s.P[(std::size_t)A[1]], s.P[(std::size_t)A[2]], s.P[(std::size_t)B[(std::size_t)k]]) == 0;
            if (flat) return;
        }
        double cu[3][4], ct[3][4];
        int ou[3], ot[3], su[3], st[3];
        for (int k = 0; k < 3; ++k) su[k] = Orient(A[0], A[1], A[2], B[(std::size_t)k], cu[k], &ou[k]);
        if (su[0] == su[1] && su[1] == su[2]) return;
        for (int k = 0; k < 3; ++k) st[k] = Orient(B[0], B[1], B[2], A[(std::size_t)k], ct[k], &ot[k]);
        if (st[0] == st[1] && st[1] == st[2]) return;
        int got[4], n = 0;
        auto edgesThrough = [&](const std::array<int, 3>& E, const int* se, double (*ce)[4], const int* oe, const std::array<int, 3>& F, int ftri) {
            for (int k = 0; k < 3; ++k) {
                const int k2 = (k + 1) % 3;
                if (se[k] == se[k2]) continue;
                const int a = E[(std::size_t)k], b = E[(std::size_t)k2];
                const int s0 = Orient(a, b, F[0], F[1]), s1 = Orient(a, b, F[1], F[2]), s2 = Orient(a, b, F[2], F[0]);
                if (s0 != s1 || s1 != s2) continue;
                if (n < 4) got[n++] = PointOn(a, b, ftri, ce[k], oe[k], ce[k2], oe[k2]);
            }
        };
        edgesThrough(B, su, cu, ou, A, t);
        edgesThrough(A, st, ct, ot, B, u);
        if (n != 2 || got[0] == got[1]) { if (n != 0) ++odd; return; }
        ++pairs;
        segs[(std::size_t)t].push_back((int)segList.size());
        segs[(std::size_t)u].push_back((int)segList.size());
        segList.push_back({got[0], got[1], t, u, {}});
    }

    const Point3& At(int id) const { const int nv = (int)s.P.size(); return id < nv ? s.P[(std::size_t)id] : pts[(std::size_t)(id - nv)].x; }

    // Three faces that cross each other meet at one point inside all three: there the cut segment of faces t and u
    // crosses the segment of t and w inside t (and likewise inside u and w). Without that point the two segments cannot
    // both be edges of t's triangles (the old code dropped one: "cut lines could not be placed", a hole in the result;
    // boxes fitted into boxes, shelves into a case, branches at a fork). Each such point is made once per three faces
    // (the meeting of three planes, kept by the three face numbers) and every segment through it is split there, so the
    // three faces share it. The crossing is tested on each face's own plane with exact orientation tests (the
    // segments' ends as rounded); the point is where the two segments cross in that plane, lifted onto the segment.
    void SplitAtTriplePoints() {
        const int nv = (int)s.P.size();
        auto segOf = [&](int f, int g) {   // the segment of faces f and g, -1 when they did not cross
            for (int k : segs[(std::size_t)f]) { const Seg& sg = segList[(std::size_t)k]; if ((sg.f0 == g && sg.f1 == f) || (sg.f0 == f && sg.f1 == g)) return k; }
            return -1;
        };
        for (std::size_t t = 0; t < segs.size(); ++t) {
            const std::vector<int>& list = segs[t];
            if (list.size() < 2) continue;
            const auto& T = s.T[t];
            const Point3 n = Cross3(Sub3(s.P[(std::size_t)T[1]], s.P[(std::size_t)T[0]]), Sub3(s.P[(std::size_t)T[2]], s.P[(std::size_t)T[0]]));
            int ax = 0;
            for (int j = 1; j < 3; ++j) if (std::fabs(n[(std::size_t)j]) > std::fabs(n[(std::size_t)ax])) ax = j;
            const int pu = (ax + 1) % 3, pv = (ax + 2) % 3;
            auto to2 = [&](int id) { const Point3& p = At(id); return Point2{p[(std::size_t)pu], p[(std::size_t)pv]}; };
            for (std::size_t i = 0; i < list.size(); ++i)
                for (std::size_t j = i + 1; j < list.size(); ++j) {
                    const Seg& A = segList[(std::size_t)list[i]];
                    const Seg& B = segList[(std::size_t)list[j]];
                    const int u = A.f0 == (int)t ? A.f1 : A.f0, w = B.f0 == (int)t ? B.f1 : B.f0;
                    if (u == w || A.a == B.a || A.a == B.b || A.b == B.a || A.b == B.b) continue;
                    const Point2 a0 = to2(A.a), a1 = to2(A.b), b0 = to2(B.a), b1 = to2(B.b);
                    const int o1 = exact::Orient2d(a0, a1, b0), o2 = exact::Orient2d(a0, a1, b1), o3 = exact::Orient2d(b0, b1, a0), o4 = exact::Orient2d(b0, b1, a1);
                    if (o1 * o2 >= 0 || o3 * o4 >= 0) continue;   // they do not cross inside both
                    // Three planes meet at one point only when no two of them are parallel: two faces in parallel planes
                    // (pieces flush against each other, pushed a hair apart) give two cut lines a hair apart that only
                    // seem to cross after rounding; joining them there would pinch the pieces between them.
                    auto normalOf = [&](int f) { const auto& F = s.T[(std::size_t)f]; return Cross3(Sub3(s.P[(std::size_t)F[1]], s.P[(std::size_t)F[0]]), Sub3(s.P[(std::size_t)F[2]], s.P[(std::size_t)F[0]])); };
                    const Point3 nu = normalOf(u), nw = normalOf(w);
                    const double box = Dot3(n, Cross3(nu, nw));
                    if (!(std::fabs(box) > 1e-7 * Len3(n) * Len3(nu) * Len3(nw))) continue;
                    int f3[3] = {(int)t, u, w};
                    std::sort(f3, f3 + 3);
                    const std::uint64_t key = ((std::uint64_t)(std::uint32_t)f3[0] * 0x9E3779B97F4A7C15ull) ^ ((std::uint64_t)(std::uint32_t)f3[1] * 0xC2B2AE3D27D4EB4Full + 0x165667B1ull) ^
                                              ((std::uint64_t)(std::uint32_t)f3[2] * 0x27D4EB2F165667C5ull + 0x85EBCA77ull);
                    auto ins = triple.emplace(key, -1);
                    if (ins.second) {
                        // Where they cross in this plane: along A by the ratio of the two orientations' sizes.
                        const double da = exact::Orient2dValue(b0, b1, a0), db = exact::Orient2dValue(b0, b1, a1);
                        double r = da / (da - db);
                        if (!(r > 0.0)) r = 0.0;
                        if (!(r < 1.0)) r = 1.0;
                        const Point3& p0 = At(A.a);
                        const Point3& p1 = At(A.b);
                        Point3 x;
                        for (int k = 0; k < 3; ++k) x[(std::size_t)k] = p0[(std::size_t)k] + r * (p1[(std::size_t)k] - p0[(std::size_t)k]);
                        ins.first->second = nv + (int)pts.size();
                        pts.push_back({x, -1, -1, -1, 0.0});
                        ++triples;
                        const int id = ins.first->second;
                        for (int f : f3) inside[(std::size_t)f].push_back(id);
                        const int k3 = segOf(u, w);
                        for (int k : {list[i], list[j], k3})
                            if (k >= 0) segList[(std::size_t)k].mids.push_back(id);
                    }
                }
        }
    }
};

// ---- Triangulating one cut face in its own plane --------------------------------------------------------------------
struct FaceCut {
    std::vector<int> gid;          // local corner -> global point
    std::vector<Point2> xy;
    std::unordered_map<int, int> local;
    std::vector<std::array<int, 3>> tris;
    std::unordered_set<std::uint64_t> fixed;   // fixed edges (local, low first)
    int skipped = 0;

    int Add(int g, const Point2& p) {
        auto it = local.emplace(g, (int)gid.size());
        if (it.second) { gid.push_back(g); xy.push_back(p); }
        return it.first->second;
    }
    int O(int a, int b, int c) const { return exact::Orient2d(xy[(std::size_t)a], xy[(std::size_t)b], xy[(std::size_t)c]); }

    // Ear cutting of a simple polygon given counter-clockwise (exact tests on the rounded places).
    void EarCut(std::vector<int> poly) {
        while (poly.size() > 3) {
            const std::size_t n = poly.size();
            std::size_t pick = n;
            for (std::size_t i = 0; i < n && pick == n; ++i) {
                const int a = poly[(i + n - 1) % n], b = poly[i], c = poly[(i + 1) % n];
                if (O(a, b, c) <= 0) continue;
                bool clear = true;
                for (std::size_t j = 0; j < n && clear; ++j) {
                    const int v = poly[j];
                    if (v == a || v == b || v == c) continue;
                    if (O(a, b, v) >= 0 && O(b, c, v) >= 0 && O(c, a, v) >= 0) clear = false;
                }
                if (clear) pick = i;
            }
            if (pick == n) {   // nothing clean (places rounded into a knot): cut the widest corner
                double best = -1e300;
                for (std::size_t i = 0; i < n; ++i) {
                    const double v = exact::Orient2dValue(xy[(std::size_t)poly[(i + n - 1) % n]], xy[(std::size_t)poly[i]], xy[(std::size_t)poly[(i + 1) % n]]);
                    if (v > best) { best = v; pick = i; }
                }
            }
            tris.push_back({poly[(pick + n - 1) % n], poly[pick], poly[(pick + 1) % n]});
            poly.erase(poly.begin() + (std::ptrdiff_t)pick);
        }
        if (poly.size() == 3) tris.push_back({poly[0], poly[1], poly[2]});
    }

    bool HasEdge(int a, int b) const {
        for (const auto& t : tris)
            for (int k = 0; k < 3; ++k) {
                const int x = t[(std::size_t)k], y = t[(std::size_t)((k + 1) % 3)];
                if ((x == a && y == b) || (x == b && y == a)) return true;
            }
        return false;
    }
    void Fix(int a, int b) { fixed.insert(EdgeKey(a, b)); }

    void InsertPoint(int p) {
        int bestTri = -1;
        double bestScore = -1e300;
        for (std::size_t i = 0; i < tris.size(); ++i) {
            const auto t = tris[i];
            if (O(t[0], t[1], t[2]) <= 0) continue;   // a face with no area (see CutEdgeAt) holds nothing
            const int o0 = O(t[0], t[1], p), o1 = O(t[1], t[2], p), o2 = O(t[2], t[0], p);
            if (o0 >= 0 && o1 >= 0 && o2 >= 0) {
                const int zeros = (o0 == 0) + (o1 == 0) + (o2 == 0);
                if (zeros >= 2) return;   // on a corner (merged places): nothing to add
                if (zeros == 0) {
                    tris[i] = {t[0], t[1], p};
                    tris.push_back({t[1], t[2], p});
                    tris.push_back({t[2], t[0], p});
                    return;
                }
                const int k = o0 == 0 ? 0 : o1 == 0 ? 1 : 2;
                CutEdgeAt(i, k, p);
                return;
            }
            const double s = std::min({exact::Orient2dValue(xy[(std::size_t)t[0]], xy[(std::size_t)t[1]], xy[(std::size_t)p]),
                                       exact::Orient2dValue(xy[(std::size_t)t[1]], xy[(std::size_t)t[2]], xy[(std::size_t)p]),
                                       exact::Orient2dValue(xy[(std::size_t)t[2]], xy[(std::size_t)t[0]], xy[(std::size_t)p])});
            if (s > bestScore) { bestScore = s; bestTri = (int)i; }
        }
        if (bestTri < 0) return;
        // Rounding put the point just outside every triangle: put it in the nearest.
        const auto t = tris[(std::size_t)bestTri];
        tris[(std::size_t)bestTri] = {t[0], t[1], p};
        tris.push_back({t[1], t[2], p});
        tris.push_back({t[2], t[0], p});
    }
    // Split edge k of triangle i (and the triangle across it) at p.
    void CutEdgeAt(std::size_t i, int k, int p) {
        const auto t = tris[i];
        const int x = t[(std::size_t)k], y = t[(std::size_t)((k + 1) % 3)], z = t[(std::size_t)((k + 2) % 3)];
        tris[i] = {x, p, z};
        tris.push_back({p, y, z});
        bool across = false;
        for (std::size_t j = 0; j < tris.size(); ++j) {
            const auto u = tris[j];
            for (int m = 0; m < 3; ++m)
                if (u[(std::size_t)m] == y && u[(std::size_t)((m + 1) % 3)] == x) {
                    const int w = u[(std::size_t)((m + 2) % 3)];
                    tris[j] = {y, p, w};
                    tris.push_back({p, x, w});
                    across = true;
                    m = 3;
                    j = tris.size();
                }
        }
        // On the face's own rim: the neighbouring face does not have this point, so the rim edge stays whole in a face
        // with no area (x, y, p). The point was a hair inside this face before rounding; the result's clean-up splits
        // the neighbour at p and drops that face.
        if (!across) tris.push_back({x, y, p});
        if (fixed.erase(EdgeKey(x, y))) { Fix(x, p); Fix(p, y); }
    }

    void InsertSegment(int a, int b, int depth = 0) {
        if (a == b) return;
        if (HasEdge(a, b)) { Fix(a, b); return; }
        if (depth > 64) { ++skipped; return; }
        // A corner exactly on the segment splits it.
        for (std::size_t v = 0; v < gid.size(); ++v) {
            const int iv = (int)v;
            if (iv == a || iv == b || O(a, b, iv) != 0) continue;
            const Point2 &pa = xy[(std::size_t)a], &pb = xy[(std::size_t)b], &pv = xy[v];
            const double d1 = (pv[0] - pa[0]) * (pb[0] - pa[0]) + (pv[1] - pa[1]) * (pb[1] - pa[1]);
            const double d2 = (pv[0] - pb[0]) * (pa[0] - pb[0]) + (pv[1] - pb[1]) * (pa[1] - pb[1]);
            if (d1 > 0 && d2 > 0 && Used(iv)) {
                InsertSegment(a, iv, depth + 1);
                InsertSegment(iv, b, depth + 1);
                return;
            }
        }
        // Flip edges that cross the segment until it is an edge (S. W. Sloan, "A fast algorithm for generating
        // constrained Delaunay triangulations", Computers & Structures 47 (1993)): an edge that crosses it and is the
        // diagonal of a convex four-sided shape is turned to the other diagonal; one always exists while any cross.
        auto crosses = [&](int p, int q) {
            if (p == a || p == b || q == a || q == b) return false;
            return O(a, b, p) * O(a, b, q) < 0 && O(p, q, a) * O(p, q, b) < 0;
        };
        const int limit = 40 * (int)(tris.size() + 8) * (int)(tris.size() + 8);
        // Rounded places can make the flips go round in a circle: each step picks its flip from the triangles alone, so
        // once the triangles repeat an earlier step's they cycle until the limit. Then the triangles the limit would
        // stop on are worked out from the cycle (the same result, without running the circle tens of thousands of times).
        std::vector<std::vector<std::array<int, 3>>> seen;
        std::unordered_map<std::uint64_t, std::vector<int>> seenAt;
        const std::size_t keepStates = std::max<std::size_t>(64, (std::size_t)2000000 / (tris.size() + 1));
        for (int step = 0; step < limit; ++step) {
            if (seen.size() < keepStates) {
                const std::uint64_t h = okay::StringId::HashOf(std::string_view(reinterpret_cast<const char*>(tris.data()), tris.size() * sizeof(tris[0])));
                auto& at = seenAt[h];
                int was = -1;
                for (int i : at) if (seen[(std::size_t)i] == tris) { was = i; break; }
                if (was >= 0) {
                    const int cycle = step - was;
                    tris = seen[(std::size_t)(was + (limit - step) % cycle)];
                    break;
                }
                at.push_back((int)seen.size());
                seen.push_back(tris);
            }
            std::unordered_map<std::uint64_t, int> owner;
            for (std::size_t i = 0; i < tris.size(); ++i)
                for (int k = 0; k < 3; ++k) owner[PairKey(tris[i][(std::size_t)k], tris[i][(std::size_t)((k + 1) % 3)])] = (int)i;
            bool any = false, flipped = false;
            for (std::size_t i = 0; i < tris.size() && !flipped; ++i)
                for (int k = 0; k < 3 && !flipped; ++k) {
                    const int p = tris[i][(std::size_t)k], q = tris[i][(std::size_t)((k + 1) % 3)], r = tris[i][(std::size_t)((k + 2) % 3)];
                    if (!crosses(p, q)) continue;
                    any = true;
                    if (fixed.count(EdgeKey(p, q))) { ++skipped; return; }   // two cut lines cross (rounded places)
                    auto it = owner.find(PairKey(q, p));
                    if (it == owner.end()) continue;
                    const std::size_t j = (std::size_t)it->second;
                    int sv = -1;
                    for (int m = 0; m < 3; ++m) if (tris[j][(std::size_t)m] != p && tris[j][(std::size_t)m] != q) sv = tris[j][(std::size_t)m];
                    if (sv < 0 || O(r, sv, p) * O(r, sv, q) >= 0) continue;   // not convex: try another crossing edge
                    tris[i] = {sv, q, r};
                    tris[j] = {r, p, sv};
                    flipped = true;
                }
            if (!any) break;
            if (!flipped) { ++skipped; return; }
        }
        if (HasEdge(a, b)) Fix(a, b);
        else ++skipped;
    }
    bool Used(int v) const {
        for (const auto& t : tris) if (t[0] == v || t[1] == v || t[2] == v) return true;
        return false;
    }

    // Flip edges toward Delaunay (better shapes); fixed edges and the face's own rim never move.
    void Improve() {
        for (int pass = 0; pass < 32; ++pass) {
            std::unordered_map<std::uint64_t, int> owner;
            for (std::size_t i = 0; i < tris.size(); ++i)
                for (int k = 0; k < 3; ++k) owner[PairKey(tris[i][(std::size_t)k], tris[i][(std::size_t)((k + 1) % 3)])] = (int)i;
            std::vector<char> touched(tris.size(), 0);
            int flips = 0;
            for (std::size_t i = 0; i < tris.size(); ++i) {
                if (touched[i]) continue;
                for (int k = 0; k < 3; ++k) {
                    const int x = tris[i][(std::size_t)k], y = tris[i][(std::size_t)((k + 1) % 3)], z = tris[i][(std::size_t)((k + 2) % 3)];
                    if (fixed.count(EdgeKey(x, y))) continue;
                    auto it = owner.find(PairKey(y, x));
                    if (it == owner.end() || touched[(std::size_t)it->second] || it->second == (int)i) continue;
                    const std::size_t j = (std::size_t)it->second;
                    int w = -1;
                    for (int m = 0; m < 3; ++m) if (tris[j][(std::size_t)m] != x && tris[j][(std::size_t)m] != y) w = tris[j][(std::size_t)m];
                    if (w < 0) continue;
                    if (O(x, w, z) <= 0 || O(w, y, z) <= 0) continue;   // the four corners must make a convex shape
                    if (InCircle(x, y, z, w) <= 0) continue;
                    tris[i] = {x, w, z};
                    tris[j] = {w, y, z};
                    touched[i] = touched[j] = 1;
                    ++flips;
                    break;
                }
            }
            if (!flips) break;
        }
    }
    double InCircle(int a, int b, int c, int d) const {
        const Point2 &pa = xy[(std::size_t)a], &pb = xy[(std::size_t)b], &pc = xy[(std::size_t)c], &pd = xy[(std::size_t)d];
        const double adx = pa[0] - pd[0], ady = pa[1] - pd[1], bdx = pb[0] - pd[0], bdy = pb[1] - pd[1], cdx = pc[0] - pd[0], cdy = pc[1] - pd[1];
        const double al = adx * adx + ady * ady, bl = bdx * bdx + bdy * bdy, cl = cdx * cdx + cdy * cdy;
        const double det = adx * (bdy * cl - bl * cdy) - ady * (bdx * cl - bl * cdx) + al * (bdx * cdy - bdy * cdx);
        const double scale = (std::fabs(adx) + std::fabs(ady) + std::fabs(bdx) + std::fabs(bdy) + std::fabs(cdx) + std::fabs(cdy));
        return det > 1e-12 * scale * scale * scale * scale ? det : 0.0;
    }
};

// ---- The whole job: arrangement, cut faces, pieces, which pieces stay ----------------------------------------------
struct OutTri { int v[3]; int tri; bool whole; };

// keep(insideOutside[2 * inputs]) -> +1 keep facing as it is, -1 keep turned round, 0 drop.
Mesh Run(const Mesh& combined, const std::vector<int>& meshOf, int meshCount, const double sign[], const double scale[],
         const std::function<bool(const bool* inside)>& solid, const BooleanOptions& opt, float smoothAngle, bool withinPieces, bool keepUncrossed, BooleanReport* rep) {
    BooleanReport r;
    const auto t0 = std::chrono::steady_clock::now();
    const Soup s = BuildSoup(combined, meshOf, meshCount, sign, scale);
    r.inputsClosed = std::all_of(s.meshClosed.begin(), s.meshClosed.end(), [](char c) { return c != 0; });
    const int nv = (int)s.P.size();
    const int nt = (int)s.T.size();

    BoxTree tree;
    tree.Build(s);
    Arrangement ar(s);
    ar.withinPieces = withinPieces;
    tree.SelfPairs([&](int t, int u) { ar.Pair(t, u); });
    ar.SplitAtTriplePoints();
    r.crossingPairs = ar.pairs;

    // Every point's place; points closer than a hundred-millionth of the model's size become one (two different
    // crossings that are one place in fact, such as an edge passing exactly through another edge, round a few last
    // digits apart).
    auto placeOf = [&](int id) -> const Point3& { return id < nv ? s.P[(std::size_t)id] : ar.pts[(std::size_t)(id - nv)].x; };
    const int total = nv + (int)ar.pts.size();
    std::vector<int> rep_((std::size_t)total);
    {
        double lo3[3] = {1e300, 1e300, 1e300}, hi3[3] = {-1e300, -1e300, -1e300};
        for (const Point3& p : s.P)
            for (int j = 0; j < 3; ++j) { lo3[j] = std::min(lo3[j], p[(std::size_t)j]); hi3[j] = std::max(hi3[j], p[(std::size_t)j]); }
        const double size = std::max({hi3[0] - lo3[0], hi3[1] - lo3[1], hi3[2] - lo3[2], 1e-30});
        const double tol = size * 1e-8;
        std::unordered_map<std::uint64_t, std::vector<int>> cells;
        auto cellOf = [&](double v) { return (std::int64_t)std::floor(v / tol); };
        auto cellKey = [](std::int64_t x, std::int64_t y, std::int64_t z) {
            return ((std::uint64_t)(x & 0x1FFFFF) << 42) | ((std::uint64_t)(y & 0x1FFFFF) << 21) | (std::uint64_t)(z & 0x1FFFFF); };
        for (int i = 0; i < total; ++i) {
            const Point3& p = placeOf(i);
            const std::int64_t cx = cellOf(p[0]), cy = cellOf(p[1]), cz = cellOf(p[2]);
            int found = -1;
            for (std::int64_t dx = -1; dx <= 1 && found < 0; ++dx)
                for (std::int64_t dy = -1; dy <= 1 && found < 0; ++dy)
                    for (std::int64_t dz = -1; dz <= 1 && found < 0; ++dz) {
                        auto it = cells.find(cellKey(cx + dx, cy + dy, cz + dz));
                        if (it == cells.end()) continue;
                        for (int b : it->second) {
                            const Point3& q = placeOf(b);
                            if (std::fabs(q[0] - p[0]) <= tol && std::fabs(q[1] - p[1]) <= tol && std::fabs(q[2] - p[2]) <= tol) { found = b; break; }
                        }
                    }
            if (found < 0) { found = i; cells[cellKey(cx, cy, cz)].push_back(i); }
            rep_[(std::size_t)i] = found;
        }
    }

    std::vector<OutTri> out;
    out.reserve((std::size_t)nt + ar.pts.size() * 4);
    std::unordered_set<std::uint64_t> cutEdges;
    for (int t = 0; t < nt; ++t) {
        const auto& T = s.T[(std::size_t)t];
        bool touched = !ar.segs[(std::size_t)t].empty() || !ar.inside[(std::size_t)t].empty();
        for (int k = 0; k < 3 && !touched; ++k) touched = ar.onEdge.count(EdgeKey(T[(std::size_t)k], T[(std::size_t)((k + 1) % 3)])) != 0;
        if (!touched) {
            out.push_back({{rep_[(std::size_t)T[0]], rep_[(std::size_t)T[1]], rep_[(std::size_t)T[2]]}, t, true});
            continue;
        }
        ++r.cutFaces;
        // Project to the plane where the face is widest, keeping its turn counter-clockwise.
        const Point3 n = Cross3(Sub3(s.P[(std::size_t)T[1]], s.P[(std::size_t)T[0]]), Sub3(s.P[(std::size_t)T[2]], s.P[(std::size_t)T[0]]));
        int ax = 0;
        for (int j = 1; j < 3; ++j) if (std::fabs(n[(std::size_t)j]) > std::fabs(n[(std::size_t)ax])) ax = j;
        int u = (ax + 1) % 3, v = (ax + 2) % 3;
        if (n[(std::size_t)ax] < 0) std::swap(u, v);
        auto to2 = [&](int id) { const Point3& p = placeOf(id); return Point2{p[(std::size_t)u], p[(std::size_t)v]}; };
        FaceCut fc;
        std::vector<int> ring;
        std::unordered_set<int> inRing;
        auto addRing = [&](int g) {
            const int rr = rep_[(std::size_t)g];
            if (!inRing.insert(rr).second) return;
            ring.push_back(fc.Add(rr, to2(rr)));
        };
        for (int k = 0; k < 3; ++k) {
            const int c0 = T[(std::size_t)k], c1 = T[(std::size_t)((k + 1) % 3)];
            addRing(c0);
            auto it = ar.onEdge.find(EdgeKey(c0, c1));
            if (it == ar.onEdge.end()) continue;
            std::vector<std::pair<double, int>> along;
            for (int id : it->second) {
                const double tt = ar.pts[(std::size_t)(id - nv)].t;   // along low -> high
                along.push_back({c0 < c1 ? tt : 1.0 - tt, id});
            }
            std::sort(along.begin(), along.end());
            for (const auto& a : along) addRing(a.second);
        }
        if (ring.size() < 3) continue;   // the face shrank to nothing after merging
        fc.EarCut(ring);
        for (int id : ar.inside[(std::size_t)t]) {
            const int rr = rep_[(std::size_t)id];
            if (fc.local.count(rr)) continue;
            fc.InsertPoint(fc.Add(rr, to2(rr)));
        }
        for (int si : ar.segs[(std::size_t)t]) {
            const Arrangement::Seg& sg = ar.segList[(std::size_t)si];
            // The segment's points in order from a to b (a, the triple points on it, b).
            std::vector<std::pair<double, int>> chain{{-1.0, sg.a}, {1e300, sg.b}};
            const Point3& pa = placeOf(sg.a);
            for (int id : sg.mids) chain.push_back({Len3(Sub3(placeOf(id), pa)), id});
            std::sort(chain.begin(), chain.end());
            for (std::size_t k = 0; k + 1 < chain.size(); ++k) {
                const int ga = rep_[(std::size_t)chain[k].second], gb = rep_[(std::size_t)chain[k + 1].second];
                if (ga == gb) continue;
                auto ia = fc.local.find(ga), ib = fc.local.find(gb);
                if (ia == fc.local.end() || ib == fc.local.end()) { ++fc.skipped; continue; }
                fc.InsertSegment(ia->second, ib->second);
            }
        }
        fc.Improve();
        r.skipped += fc.skipped;
        for (const auto& tr : fc.tris) {
            const int a = fc.gid[(std::size_t)tr[0]], b = fc.gid[(std::size_t)tr[1]], c = fc.gid[(std::size_t)tr[2]];
            if (a == b || b == c || a == c) continue;
            out.push_back({{a, b, c}, t, false});
        }
        for (std::uint64_t e : fc.fixed) cutEdges.insert(EdgeKey(fc.gid[(std::size_t)(e >> 32)], fc.gid[(std::size_t)(e & 0xFFFFFFFFu)]));
    }

    // Pieces: faces joined across edges that are not cut lines, within one piece of one input, used by exactly two.
    const int no = (int)out.size();
    UnionFind uf(no);
    {
        std::unordered_map<std::uint64_t, std::vector<int>> users;
        users.reserve((std::size_t)no * 2);
        for (int i = 0; i < no; ++i)
            for (int k = 0; k < 3; ++k) users[EdgeKey(out[(std::size_t)i].v[k], out[(std::size_t)i].v[(k + 1) % 3])].push_back(i);
        for (const auto& kv : users) {
            if (kv.second.size() != 2 || cutEdges.count(kv.first)) continue;
            const int x = kv.second[0], y = kv.second[1];
            if (s.comp[(std::size_t)out[(std::size_t)x].tri] != s.comp[(std::size_t)out[(std::size_t)y].tri]) continue;
            uf.Join(x, y);
        }
    }
    std::unordered_map<int, int> pieceOf;
    std::vector<int> best;   // per piece: its widest face
    std::vector<double> bestArea;
    for (int i = 0; i < no; ++i) {
        const int root = uf.Find(i);
        auto it = pieceOf.emplace(root, (int)best.size());
        if (it.second) { best.push_back(i); bestArea.push_back(-1); }
        const int pc = it.first->second;
        const Point3 &a = placeOf(out[(std::size_t)i].v[0]), &b = placeOf(out[(std::size_t)i].v[1]), &c = placeOf(out[(std::size_t)i].v[2]);
        const double area = Len3(Cross3(Sub3(b, a), Sub3(c, a)));
        if (area > bestArea[(std::size_t)pc]) { bestArea[(std::size_t)pc] = area; best[(std::size_t)pc] = i; }
    }
    r.pieces = (int)best.size();

    // Winding number of each input at the middle of each piece's widest face.
    std::vector<signed char> verdict(best.size(), 0);
    std::vector<double> wind((std::size_t)meshCount);
    std::vector<char> crossed((std::size_t)s.comps, 0);   // pieces of the input that some cut line touches
    for (int t = 0; t < nt; ++t) if (!ar.segs[(std::size_t)t].empty()) crossed[(std::size_t)s.comp[(std::size_t)t]] = 1;
    for (std::size_t pc = 0; pc < best.size(); ++pc) {
        const OutTri& o = out[(std::size_t)best[pc]];
        if (keepUncrossed && !crossed[(std::size_t)s.comp[(std::size_t)o.tri]]) { verdict[pc] = 1; continue; }   // untouched: kept as it is
        const Point3 &a = placeOf(o.v[0]), &b = placeOf(o.v[1]), &c = placeOf(o.v[2]);
        const Point3 p{(a[0] + b[0] + c[0]) / 3.0, (a[1] + b[1] + c[1]) / 3.0, (a[2] + b[2] + c[2]) / 3.0};
        const int own = o.tri;
        const auto& OT = s.T[(std::size_t)own];
        std::fill(wind.begin(), wind.end(), 0.0);
        for (int k = 0; k < s.comps; ++k) {
            const auto& bx = s.compBox[(std::size_t)k];
            const bool outsideBox = p[0] < bx[0] || p[1] < bx[1] || p[2] < bx[2] || p[0] > bx[3] || p[1] > bx[4] || p[2] > bx[5];
            if (outsideBox && s.compClosed[(std::size_t)k]) continue;   // a closed piece winds 0 around a point outside its box
            double sum = 0.0, half = 0.0;
            for (int tau : s.compTris[(std::size_t)k]) {
                if (tau == own) continue;
                const auto& TT = s.T[(std::size_t)tau];
                const Point3 va = Sub3(s.P[(std::size_t)TT[0]], p), vb = Sub3(s.P[(std::size_t)TT[1]], p), vc = Sub3(s.P[(std::size_t)TT[2]], p);
                const double la = Len3(va), lb = Len3(vb), lc = Len3(vc);
                const double det = Dot3(va, Cross3(vb, vc));
                if (std::fabs(det) <= 1e-10 * la * lb * lc) {
                    // The point is (almost) in this face's plane. Seen from just in front or just behind, the face covers
                    // the angle its rim turns around the point: all of it inside the face (half the sphere), half of it on
                    // an edge, none outside. The pushes say which side the point is on.
                    const Point3 nn = Cross3(Sub3(vb, va), Sub3(vc, va));
                    const double nl = Len3(nn);
                    double turn = 0.0;
                    const Point3* v3[3] = {&va, &vb, &vc};
                    for (int m = 0; m < 3; ++m) {
                        const Point3& x = *v3[m];
                        const Point3& y = *v3[(m + 1) % 3];
                        turn += std::atan2(Dot3(nn, Cross3(x, y)), nl * Dot3(x, y));
                    }
                    if (std::fabs(turn) > 1e-6) {
                        int votes = 0;
                        for (int m = 0; m < 3; ++m) votes += ar.Orient(TT[0], TT[1], TT[2], OT[(std::size_t)m]);
                        half += (votes > 0 ? 1.0 : -1.0) * std::fabs(turn) / (4.0 * 3.14159265358979323846);   // behind the face: inside its side
                    }
                    continue;
                }
                const double den = la * lb * lc + Dot3(va, vb) * lc + Dot3(vb, vc) * la + Dot3(vc, va) * lb;
                sum += 2.0 * std::atan2(det, den);
            }
            wind[(std::size_t)s.compMesh[(std::size_t)k]] += sum / (4.0 * 3.14159265358979323846) + half;
        }
        const int m0 = s.mesh[(std::size_t)own];
        bool in[4] = {false, false, false, false}, outv[4] = {false, false, false, false};
        for (int m = 0; m < meshCount && m < 4; ++m) {
            const double w = wind[(std::size_t)m];
            if (m == m0) { outv[m] = w - 0.5 >= 0.5; in[m] = w + 0.5 >= 0.5; }
            else { outv[m] = in[m] = w >= 0.5; }
        }
        const bool sIn = solid(in), sOut = solid(outv);
        verdict[pc] = (signed char)(sIn == sOut ? 0 : sIn ? 1 : -1);
    }

    // The result: kept faces, places welded as floats, faces that shrank to nothing dropped, two-sided skins removed.
    struct FK { float x, y, z; bool operator==(const FK& o) const { return std::memcmp(this, &o, sizeof(FK)) == 0; } };
    struct FKH { std::size_t operator()(const FK& k) const { std::uint32_t a, b, c; std::memcpy(&a, &k.x, 4); std::memcpy(&b, &k.y, 4); std::memcpy(&c, &k.z, 4);
        return (std::size_t)(a * 0x9E3779B1u) ^ ((std::size_t)b * 0x85EBCA77u) ^ ((std::size_t)c * 0xC2B2AE3Du); } };
    std::unordered_map<FK, int, FKH> vat;
    std::unordered_map<int, int> vid;
    Mesh res;
    auto vertexOf = [&](int g) {
        auto it = vid.find(g);
        if (it != vid.end()) return it->second;
        const Point3& p = placeOf(g);
        FK k{(float)p[0], (float)p[1], (float)p[2]};
        if (k.x == 0.0f) k.x = 0.0f;
        if (k.y == 0.0f) k.y = 0.0f;
        if (k.z == 0.0f) k.z = 0.0f;
        auto ins = vat.emplace(k, (int)res.vertices.size());
        if (ins.second) res.vertices.push_back(Vec3{k.x, k.y, k.z});
        vid.emplace(g, ins.first->second);
        return ins.first->second;
    };
    struct Kept { int v[3]; int tri; bool whole; Point3 at[3]; };
    std::vector<Kept> kept;
    for (int i = 0; i < no; ++i) {
        const signed char vd = verdict[(std::size_t)pieceOf[uf.Find(i)]];
        if (vd == 0) continue;
        const OutTri& o = out[(std::size_t)i];
        int g[3] = {o.v[0], o.v[1], o.v[2]};
        if (vd < 0) std::swap(g[1], g[2]);
        Kept k;
        for (int j = 0; j < 3; ++j) { k.v[j] = vertexOf(g[j]); k.at[j] = placeOf(g[j]); }
        if (k.v[0] == k.v[1] || k.v[1] == k.v[2] || k.v[0] == k.v[2]) continue;
        k.tri = o.tri;
        k.whole = o.whole && vd > 0;
        kept.push_back(k);
    }
    // Faces with no area whose middle corner lies on their long edge (a point that rounded onto a rim): split the
    // face across that edge at the middle corner and drop the empty face, so no edge has a corner in its middle.
    {
        auto P3of = [&](int v) { const Vec3& q = res.vertices[(std::size_t)v]; return Point3{q.x, q.y, q.z}; };
        auto onLine = [&](const Point3& a, const Point3& b, const Point3& c) {
            for (int ax = 0; ax < 3; ++ax) {
                const int u = (ax + 1) % 3, w = (ax + 2) % 3;
                if (exact::Orient2d({a[(std::size_t)u], a[(std::size_t)w]}, {b[(std::size_t)u], b[(std::size_t)w]}, {c[(std::size_t)u], c[(std::size_t)w]}) != 0) return false;
            }
            return true;
        };
        auto between = [](const Point3& a, const Point3& m, const Point3& b) {   // m strictly inside segment a-b (on its line)
            return Dot3(Sub3(m, a), Sub3(b, a)) > 0 && Dot3(Sub3(m, b), Sub3(a, b)) > 0;
        };
        std::vector<char> dead(kept.size(), 0);
        for (int round = 0; round < 8; ++round) {
            std::unordered_map<std::uint64_t, int> owner;
            for (std::size_t i = 0; i < kept.size(); ++i)
                if (!dead[i])
                    for (int k = 0; k < 3; ++k) owner[PairKey(kept[i].v[k], kept[i].v[(k + 1) % 3])] = (int)i;
            int fixedHere = 0;
            const std::size_t n0 = kept.size();
            for (std::size_t i = 0; i < n0; ++i) {
                if (dead[i]) continue;
                const Point3 q[3] = {P3of(kept[i].v[0]), P3of(kept[i].v[1]), P3of(kept[i].v[2])};
                if (!onLine(q[0], q[1], q[2])) continue;
                int mid = -1;
                for (int k = 0; k < 3; ++k) if (between(q[(k + 1) % 3], q[k], q[(k + 2) % 3])) mid = k;
                if (mid < 0) continue;
                const int m = kept[i].v[mid], u = kept[i].v[(mid + 1) % 3], v = kept[i].v[(mid + 2) % 3];   // long edge u -> v
                auto it = owner.find(PairKey(v, u));
                if (it == owner.end() || dead[(std::size_t)it->second] || it->second == (int)i) continue;
                const std::size_t j = (std::size_t)it->second;
                int w = -1;
                for (int k = 0; k < 3; ++k) if (kept[j].v[k] != u && kept[j].v[k] != v) w = kept[j].v[k];
                if (w < 0 || w == m) continue;
                Kept a = kept[j], b = kept[j];
                a.v[0] = v; a.v[1] = m; a.v[2] = w;
                b.v[0] = m; b.v[1] = u; b.v[2] = w;
                const Point3 pm = kept[i].at[mid];
                Point3 pv{}, pu{}, pw{};
                for (int k = 0; k < 3; ++k) {
                    if (kept[j].v[k] == v) pv = kept[j].at[k];
                    if (kept[j].v[k] == u) pu = kept[j].at[k];
                    if (kept[j].v[k] == w) pw = kept[j].at[k];
                }
                a.at[0] = pv; a.at[1] = pm; a.at[2] = pw;
                b.at[0] = pm; b.at[1] = pu; b.at[2] = pw;
                a.whole = b.whole = false;
                dead[i] = dead[j] = 1;
                kept.push_back(a);
                kept.push_back(b);
                dead.push_back(0);
                dead.push_back(0);
                ++fixedHere;
                owner.erase(PairKey(v, u));
            }
            if (!fixedHere) break;
        }
        std::vector<Kept> k2;
        for (std::size_t i = 0; i < kept.size(); ++i) if (!dead[i]) k2.push_back(kept[i]);
        kept.swap(k2);
    }
    {
        std::unordered_map<std::uint64_t, std::vector<int>> same;   // faces with the same three corners
        auto key3 = [](int a, int b, int c) {
            int v[3] = {a, b, c};
            std::sort(v, v + 3);
            return ((std::uint64_t)(std::uint32_t)v[0] * 0x9E3779B97F4A7C15ull) ^ ((std::uint64_t)(std::uint32_t)v[1] * 0xC2B2AE3D27D4EB4Full) ^ (std::uint64_t)(std::uint32_t)v[2];
        };
        for (std::size_t i = 0; i < kept.size(); ++i) same[key3(kept[i].v[0], kept[i].v[1], kept[i].v[2])].push_back((int)i);
        std::vector<char> gone(kept.size(), 0);
        auto turn = [&](int i) {   // +1 / -1: which way round the three sorted corners go
            const int* v = kept[(std::size_t)i].v;
            const int lo = (int)(std::min_element(v, v + 3) - v);
            return v[(lo + 1) % 3] < v[(lo + 2) % 3] ? 1 : -1;
        };
        for (const auto& kv : same) {
            const auto& l = kv.second;
            for (std::size_t x = 0; x < l.size(); ++x)
                for (std::size_t y = x + 1; y < l.size(); ++y) {
                    if (gone[(std::size_t)l[x]] || gone[(std::size_t)l[y]]) continue;
                    int vx[3], vy[3];
                    std::copy(kept[(std::size_t)l[x]].v, kept[(std::size_t)l[x]].v + 3, vx);
                    std::copy(kept[(std::size_t)l[y]].v, kept[(std::size_t)l[y]].v + 3, vy);
                    std::sort(vx, vx + 3); std::sort(vy, vy + 3);
                    if (!std::equal(vx, vx + 3, vy)) continue;
                    if (turn(l[x]) != turn(l[y])) gone[(std::size_t)l[x]] = gone[(std::size_t)l[y]] = 1;   // a skin with two faces: nothing
                    else gone[(std::size_t)l[y]] = 1;                                                     // the same face twice
                }
        }
        std::vector<Kept> k2;
        for (std::size_t i = 0; i < kept.size(); ++i) if (!gone[i]) k2.push_back(kept[i]);
        kept.swap(k2);
    }

    // Surface data, carried from the face each new face lies in.
    const Mesh& C = combined;
    const bool uv = opt.keepSurface && C.HasUVs();
    const bool fc = opt.keepSurface && C.HasFaceColors();
    const bool sl = opt.keepSurface && C.HasSlots();
    const bool pt = opt.keepSurface && C.HasParts();
    const bool vc = opt.keepSurface && C.HasVertexColors();
    const bool pf = opt.keepSurface && !C.polyFace.empty() && (int)C.polyFace.size() == C.TriangleCount();
    int nextPoly = 0;
    if (pf) for (int id : C.polyFace) nextPoly = std::max(nextPoly, id + 1);
    if (vc) res.vertexColors.assign(res.vertices.size(), Color{1, 1, 1, 1});
    std::vector<char> vcSet(vc ? res.vertices.size() : 0, 0);
    for (const Kept& k : kept) {
        res.triangles.push_back(k.v[0]);
        res.triangles.push_back(k.v[1]);
        res.triangles.push_back(k.v[2]);
        const int ct = s.src[(std::size_t)k.tri];
        if (fc) res.triColors.push_back(C.triColors[(std::size_t)ct]);
        if (sl) res.triSlot.push_back(C.triSlot[(std::size_t)ct]);
        if (pt) res.triPart.push_back(C.triPart[(std::size_t)ct]);
        if (pf) res.polyFace.push_back(k.whole ? C.polyFace[(std::size_t)ct] : nextPoly++);
        if (uv || vc) {
            const int ci[3] = {C.triangles[(std::size_t)ct * 3], C.triangles[(std::size_t)ct * 3 + 1], C.triangles[(std::size_t)ct * 3 + 2]};
            const Point3 q0{C.vertices[(std::size_t)ci[0]].x, C.vertices[(std::size_t)ci[0]].y, C.vertices[(std::size_t)ci[0]].z};
            const Point3 q1{C.vertices[(std::size_t)ci[1]].x, C.vertices[(std::size_t)ci[1]].y, C.vertices[(std::size_t)ci[1]].z};
            const Point3 q2{C.vertices[(std::size_t)ci[2]].x, C.vertices[(std::size_t)ci[2]].y, C.vertices[(std::size_t)ci[2]].z};
            const Point3 nn = Cross3(Sub3(q1, q0), Sub3(q2, q0));
            const double n2 = Dot3(nn, nn);
            for (int j = 0; j < 3; ++j) {
                double w0 = 1.0 / 3, w1 = 1.0 / 3;
                if (n2 > 0) {
                    w0 = Dot3(nn, Cross3(Sub3(q1, k.at[j]), Sub3(q2, k.at[j]))) / n2;
                    w1 = Dot3(nn, Cross3(Sub3(q2, k.at[j]), Sub3(q0, k.at[j]))) / n2;
                }
                const double w2 = 1.0 - w0 - w1;
                if (uv) {
                    const Vec2 &a = C.uvs[(std::size_t)ci[0]], &b = C.uvs[(std::size_t)ci[1]], &c = C.uvs[(std::size_t)ci[2]];
                    res.cornerUVs.push_back(Vec2{(float)(w0 * a.x + w1 * b.x + w2 * c.x), (float)(w0 * a.y + w1 * b.y + w2 * c.y)});
                }
                if (vc && !vcSet[(std::size_t)k.v[j]]) {
                    const Color &a = C.vertexColors[(std::size_t)ci[0]], &b = C.vertexColors[(std::size_t)ci[1]], &c = C.vertexColors[(std::size_t)ci[2]];
                    const float f0 = (float)w0, f1 = (float)w1, f2 = (float)w2;
                    res.vertexColors[(std::size_t)k.v[j]] = Color{f0 * a.r + f1 * b.r + f2 * c.r, f0 * a.g + f1 * b.g + f2 * c.g,
                                                                    f0 * a.b + f1 * b.b + f2 * c.b, f0 * a.a + f1 * b.a + f2 * c.a};
                    vcSet[(std::size_t)k.v[j]] = 1;
                }
            }
        }
    }
    if (sl) res.slotColors = C.slotColors;
    if (pt) res.partNames = C.partNames;
    // Closed: every edge used once each way.
    {
        std::unordered_map<std::uint64_t, int> dir;
        for (std::size_t i = 0; i + 2 < res.triangles.size(); i += 3)
            for (int k = 0; k < 3; ++k) dir[PairKey(res.triangles[i + (std::size_t)k], res.triangles[i + (std::size_t)((k + 1) % 3)])] += 1;
        bool closed = !res.triangles.empty();
        for (const auto& kv : dir) {
            const auto rv = dir.find(PairKey((int)(kv.first & 0xFFFFFFFFu), (int)(kv.first >> 32)));
            if (kv.second != 1 || rv == dir.end() || rv->second != 1) { closed = false; break; }
        }
        r.closed = closed;
    }
    if (res.HasCornerUVs()) res = res.SplitCornerUVs();
    if (!res.triangles.empty()) res.ComputeAutoSmoothNormals(smoothAngle);
    r.ok = true;
    if (ar.odd) r.note = std::to_string(ar.odd) + " crossing face pairs met in a way the symbolic push could not separate; they were left uncut.";
    if (r.skipped) r.note += (r.note.empty() ? "" : " ") + std::to_string(r.skipped) + " cut lines could not be placed after rounding.";
    r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (rep) *rep = r;
    return res;
}

Mesh Prepared(const Mesh& m) {
    Mesh c = m.HasCornerUVs() ? m.SplitCornerUVs() : m;
    c.hiddenPos.clear(); c.hiddenUV.clear(); c.hiddenSlot.clear(); c.hiddenPoly.clear(); c.hiddenColor.clear(); c.hiddenPart.clear();
    return c;
}

} // namespace

Mesh BooleanMeshes(const Mesh& a, const Mesh& b, Mesh::BoolOp op, const BooleanOptions& options, BooleanReport* report) {
    if (report) *report = BooleanReport{};
    if (a.TriangleCount() == 0 || b.TriangleCount() == 0) {
        if (report) { report->ok = true; report->note = "One of the two models has no faces."; }
        if (op == Mesh::BoolOp::Intersect) return Mesh{};
        if (op == Mesh::BoolOp::Difference) return a;
        return a.TriangleCount() ? a : b;
    }
    Mesh c = Prepared(a);
    c.Combine(Prepared(b));
    std::vector<int> meshOf((std::size_t)c.TriangleCount(), 1);
    std::fill(meshOf.begin(), meshOf.begin() + a.TriangleCount(), 0);
    // A join grows both a hair, a cut grows the cutter and shrinks the model, an overlap shrinks both; the cutter's
    // push is the bigger one, so where two faces lie in one plane the cutter's face is the outer one.
    double sign[2] = {1, 1};
    if (op == Mesh::BoolOp::Difference) sign[0] = -1;
    if (op == Mesh::BoolOp::Intersect) sign[0] = sign[1] = -1;
    const double scale[2] = {1.0, 4.0};
    std::function<bool(const bool*)> solid;
    if (op == Mesh::BoolOp::Union) solid = [](const bool* in) { return in[0] || in[1]; };
    else if (op == Mesh::BoolOp::Difference) solid = [](const bool* in) { return in[0] && !in[1]; };
    else solid = [](const bool* in) { return in[0] && in[1]; };
    const float angle = options.smoothAngle > 0 ? options.smoothAngle : std::max(40.0f, std::max(a.autoSmoothAngle, b.autoSmoothAngle));
    Mesh r = Run(c, meshOf, 2, sign, scale, solid, options, angle, false, false, report);
    r.RemapSeams(a);
    return r;
}

Mesh ResolveSelfCrossings(const Mesh& m, const BooleanOptions& options, BooleanReport* report) {
    if (report) *report = BooleanReport{};
    if (m.TriangleCount() == 0) { if (report) report->ok = true; return m; }
    const Mesh c = Prepared(m);
    std::vector<int> meshOf((std::size_t)c.TriangleCount(), 0);
    const double sign[1] = {1}, scale[1] = {1};
    const float angle = options.smoothAngle > 0 ? options.smoothAngle : std::max(40.0f, m.autoSmoothAngle);
    Mesh r = Run(c, meshOf, 1, sign, scale, [](const bool* in) { return in[0]; }, options, angle, true, true, report);
    r.RemapSeams(m);
    return r;
}

} // namespace okay::modeling
