// Remesh.cpp: triangles paired into quads, the even (isotropic) triangle surface the quads are made from, and the
// measures of a rebuilt surface against its source (see Remesh.hpp for the method and its sources).
#include "okay/Modeling/Remesh.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include "okay/Optimize/MeshSimplify.hpp"
#include "okay/Physics/TriMesh.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace okay::modeling {
namespace {
bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
Vec3 Unit(const Vec3& v) { const float l = v.Magnitude(); return l > 1e-20f ? v * (1.0f / l) : Vec3{0, 0, 0}; }
float AngleAt(const Vec3& prev, const Vec3& at, const Vec3& next) {   // radians, 0..pi
    Vec3 a = prev - at, b = next - at;
    const float la = a.Magnitude(), lb = b.Magnitude();
    if (!(la > 1e-12f) || !(lb > 1e-12f)) return 0.0f;
    float d = Vec3::Dot(a, b) / (la * lb);
    d = std::clamp(d, -1.0f, 1.0f);
    return std::acos(d);
}
std::uint64_t EdgeKey(int a, int b) { return (std::uint64_t)(std::uint32_t)std::min(a, b) << 32 | (std::uint32_t)std::max(a, b); }

// The source surface, for pulling points back onto it and measuring how far they are: a bounding-volume tree
// (okay/Physics/TriMesh.hpp) built once and walked nearest box first.
struct Surface {
    TriMesh tree;
    explicit Surface(const Mesh& m) { tree.Build(m); }
    bool Empty() const { return tree.Empty(); }
    // The nearest point of the surface to p (p itself when the surface is empty); `dist` gets the distance, `facing`
    // the facing of the triangle it is on.
    Vec3 Nearest(const Vec3& p, float* dist = nullptr, Vec3* facing = nullptr) const {
        int tri = -1;
        const float d = tree.Nearest(1e30f,
            [&](const Vec3& mn, const Vec3& mx) {
                const float dx = std::max(std::max(mn.x - p.x, 0.0f), p.x - mx.x), dy = std::max(std::max(mn.y - p.y, 0.0f), p.y - mx.y),
                            dz = std::max(std::max(mn.z - p.z, 0.0f), p.z - mx.z);
                return std::sqrt(dx * dx + dy * dy + dz * dz);
            },
            [&](int i) {
                Vec3 a, b, c;
                tree.Triangle(i, a, b, c);
                return (trimesh::ClosestPointOnTriangle(p, a, b, c) - p).Magnitude();
            }, tri);
        if (dist) *dist = tri >= 0 ? d : 0.0f;
        if (tri < 0) return p;
        Vec3 a, b, c;
        tree.Triangle(tri, a, b, c);
        if (facing) *facing = Unit(Vec3::Cross(b - a, c - a));
        return trimesh::ClosestPointOnTriangle(p, a, b, c);
    }
};

// ---- The even triangle surface ------------------------------------------------------------------------------------
// Written from the general description of isotropic remeshing in the geometry-processing literature (Botsch and
// Kobbelt, "A remeshing approach to multiresolution modeling", 2004): edges longer than 4/3 of the target length are
// split, edges shorter than 4/5 are collapsed (when no edge longer than 4/3 appears and the surface does not fold),
// edges are flipped where that brings the corners closer to six neighbours (four on a border), every point is moved
// toward the middle of its neighbours along the surface (tangential relaxation), then pulled back onto the source.
// Feature edges (open borders and edges whose faces meet more sharply than an angle) are never flipped or collapsed
// across; points on one feature line slide only along it, and points where feature lines meet stay.
struct Even {
    std::vector<Vec3> p;
    std::vector<std::array<int, 3>> t;      // a dead triangle has t[0] == -1
    std::vector<std::vector<int>> vt;       // triangles around each point
    std::vector<char> dead;                 // per point
    std::vector<char> rank;                 // per point: 0 free, 1 on one feature line, 2 a corner of the features (held)
    std::vector<float> size;                // per point: the edge length wanted there (shorter where the surface bends more)
    std::unordered_set<std::uint64_t> feature;
    const Surface* surf = nullptr;

    void Load(const Mesh& m) {
        p = m.vertices;
        t.clear();
        for (int i = 0; i < m.TriangleCount(); ++i) t.push_back({m.triangles[(std::size_t)i * 3], m.triangles[(std::size_t)i * 3 + 1], m.triangles[(std::size_t)i * 3 + 2]});
        rank.assign(p.size(), 0);
        size.assign(p.size(), 0.0f);
        Rebuild();
    }
    void Rebuild() {   // drop dead triangles and unused points, and list the triangles around each point again
        std::vector<int> map(p.size(), -1);
        std::vector<Vec3> np;
        std::vector<char> nr;
        std::vector<float> ns;
        std::vector<std::array<int, 3>> nt;
        for (const auto& f : t) if (f[0] >= 0) for (int v : f) if (map[(std::size_t)v] < 0) { map[(std::size_t)v] = (int)np.size(); np.push_back(p[(std::size_t)v]); nr.push_back(rank[(std::size_t)v]); ns.push_back(size[(std::size_t)v]); }
        for (const auto& f : t) if (f[0] >= 0) nt.push_back({map[(std::size_t)f[0]], map[(std::size_t)f[1]], map[(std::size_t)f[2]]});
        std::unordered_set<std::uint64_t> nf;
        for (std::uint64_t k : feature) {
            const std::size_t a = (std::size_t)(k >> 32), b = (std::size_t)(k & 0xffffffffu);
            if (a < map.size() && b < map.size() && map[a] >= 0 && map[b] >= 0) nf.insert(EdgeKey(map[a], map[b]));
        }
        p = std::move(np); t = std::move(nt); rank = std::move(nr); size = std::move(ns); feature = std::move(nf);
        dead.assign(p.size(), 0);
        vt.assign(p.size(), {});
        for (int i = 0; i < (int)t.size(); ++i) for (int v : t[(std::size_t)i]) vt[(std::size_t)v].push_back(i);
    }
    Vec3 FaceNormal(int i) const {   // area-weighted
        const auto& f = t[(std::size_t)i];
        return Vec3::Cross(p[(std::size_t)f[1]] - p[(std::size_t)f[0]], p[(std::size_t)f[2]] - p[(std::size_t)f[0]]);
    }
    void Shared(int a, int b, std::vector<int>& out) const {
        out.clear();
        for (int i : vt[(std::size_t)a]) { const auto& f = t[(std::size_t)i]; if (f[0] >= 0 && (f[0] == b || f[1] == b || f[2] == b)) out.push_back(i); }
    }
    void Neighbours(int v, std::vector<int>& out) const {
        out.clear();
        for (int i : vt[(std::size_t)v]) for (int w : t[(std::size_t)i]) if (w != v) out.push_back(w);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }
    static void Drop(std::vector<int>& v, int x) { auto f = std::find(v.begin(), v.end(), x); if (f != v.end()) { *f = v.back(); v.pop_back(); } }
    bool IsFeature(int a, int b) const { return !feature.empty() && feature.count(EdgeKey(a, b)) > 0; }

    // Every edge once (its two ends) with the number of triangles on it.
    void Edges(std::unordered_map<std::uint64_t, int>& use) const {
        use.clear();
        use.reserve(t.size() * 2);
        for (const auto& f : t) if (f[0] >= 0) for (int k = 0; k < 3; ++k) ++use[EdgeKey(f[k], f[(k + 1) % 3])];
    }

    // Mark the feature edges (open borders and sharp edges) and give every point its rank.
    // An edge is kept as a feature only when the source is still sharp there at the scale of the result: the source's
    // facing `reach` away from the edge on each side (about one finished edge) must differ by the angle too. A groove
    // or a ridge narrower than that is detail for the normal map, not a line the low model can hold.
    void FindFeatures(float degrees, float reach) {
        feature.clear();
        std::unordered_map<std::uint64_t, std::vector<int>> edges;
        for (int i = 0; i < (int)t.size(); ++i) for (int k = 0; k < 3; ++k) edges[EdgeKey(t[(std::size_t)i][k], t[(std::size_t)i][(k + 1) % 3])].push_back(i);
        const float cosLimit = std::cos(degrees * 0.0174532925f);
        for (const auto& e : edges) {
            if (e.second.size() != 2) { feature.insert(e.first); continue; }
            if (Vec3::Dot(Unit(FaceNormal(e.second[0])), Unit(FaceNormal(e.second[1]))) >= cosLimit) continue;
            if (surf && !surf->Empty() && reach > 0) {
                const Vec3 a = p[(std::size_t)(e.first >> 32)], b = p[(std::size_t)(e.first & 0xffffffffu)], mid = (a + b) * 0.5f;
                Vec3 side[2];
                for (int k = 0; k < 2; ++k) {   // (the mean of three readings, so a rough surface does not read as sharp)
                    const auto& f = t[(std::size_t)e.second[(std::size_t)k]];
                    const Vec3 centre = (p[(std::size_t)f[0]] + p[(std::size_t)f[1]] + p[(std::size_t)f[2]]) * (1.0f / 3.0f);
                    const Vec3 away = Unit(centre - mid), along = Unit(b - a);
                    Vec3 sum{0, 0, 0};
                    for (int j = -1; j <= 1; ++j) {
                        Vec3 fn = Unit(FaceNormal(e.second[(std::size_t)k]));
                        surf->Nearest(mid + away * reach + along * (0.5f * reach * (float)j), nullptr, &fn);
                        sum = sum + fn;
                    }
                    side[k] = Unit(sum);
                }
                if (Vec3::Dot(side[0], side[1]) >= cosLimit) continue;
            }
            feature.insert(e.first);
        }
        std::vector<int> count(p.size(), 0);
        for (std::uint64_t k : feature) { ++count[(std::size_t)(k >> 32)]; ++count[(std::size_t)(k & 0xffffffffu)]; }
        for (std::size_t v = 0; v < p.size(); ++v) rank[v] = count[v] == 0 ? 0 : (count[v] == 2 ? 1 : 2);
    }

    float Want(int a, int b) const { return 0.5f * (size[(std::size_t)a] + size[(std::size_t)b]); }

    // The edge length wanted at every point, for about `triangles` triangles in all: shorter where the surface bends
    // more (the length that keeps a chord within a fixed gap of a circle goes as one over the square root of its
    // curvature), within 0.4 to 2.5 times the even length, evened out over the neighbours so it changes gently.
    void Sizing(int triangles, float adapt) {
        const std::size_t n = p.size();
        std::vector<Vec3> vn(n, Vec3{0, 0, 0});
        std::vector<float> area(n, 0.0f), bend(n, 0.0f);
        double total = 0;
        for (int i = 0; i < (int)t.size(); ++i) {
            if (t[(std::size_t)i][0] < 0) continue;
            const Vec3 fn = FaceNormal(i);
            const float a = 0.5f * fn.Magnitude();
            total += a;
            for (int v : t[(std::size_t)i]) { vn[(std::size_t)v] = vn[(std::size_t)v] + fn; area[(std::size_t)v] += a / 3.0f; }
        }
        for (Vec3& v : vn) v = Unit(v);
        for (const auto& f : t) {
            if (f[0] < 0) continue;
            for (int k = 0; k < 3; ++k) {
                const int a = f[k], b = f[(k + 1) % 3];
                const float len = (p[(std::size_t)a] - p[(std::size_t)b]).Magnitude();
                if (!(len > 1e-12f)) continue;
                const float c = std::acos(std::clamp(Vec3::Dot(vn[(std::size_t)a], vn[(std::size_t)b]), -1.0f, 1.0f)) / len;
                bend[(std::size_t)a] = std::max(bend[(std::size_t)a], c);
                bend[(std::size_t)b] = std::max(bend[(std::size_t)b], c);
            }
        }
        const float even = std::sqrt(4.0f * (float)total / (1.7320508f * (float)std::max(triangles, 4)));
        std::vector<float> g(n, 1.0f);
        const float floorBend = 1.0f / std::max(even * 8.0f, 1e-9f);    // a bend this small wants the even length
        for (std::size_t v = 0; v < n; ++v) g[v] = std::pow(floorBend / (bend[v] + floorBend), 0.5f * adapt);
        for (int pass = 0; pass < 2; ++pass) {   // even it out over the neighbours
            std::vector<float> sum(n, 0.0f), cnt(n, 0.0f);
            for (const auto& f : t) if (f[0] >= 0) for (int k = 0; k < 3; ++k) { sum[(std::size_t)f[k]] += g[(std::size_t)f[(k + 1) % 3]]; cnt[(std::size_t)f[k]] += 1; }
            for (std::size_t v = 0; v < n; ++v) if (cnt[v] > 0) g[v] = 0.5f * g[v] + 0.5f * sum[v] / cnt[v];
        }
        // Scale so the triangles add up to the count: an equal-sided triangle of side l covers 0.433 l^2.
        double want = 0;
        for (std::size_t v = 0; v < n; ++v) want += area[v] / (0.4330127 * g[v] * g[v]);
        const float c = (float)std::sqrt(want / std::max(triangles, 4));
        for (std::size_t v = 0; v < n; ++v) size[v] = std::clamp(c * g[v], 0.4f * even, 2.5f * even);
    }

    void SplitLong() {
        std::unordered_map<std::uint64_t, int> use;
        Edges(use);
        std::vector<std::pair<float, std::uint64_t>> longEdges;
        for (const auto& e : use) {
            const int a = (int)(e.first >> 32), b = (int)(e.first & 0xffffffffu);
            const float l = (p[(std::size_t)a] - p[(std::size_t)b]).Magnitude();
            if (l > Want(a, b) * 4.0f / 3.0f) longEdges.push_back({l / Want(a, b), e.first});
        }
        std::sort(longEdges.begin(), longEdges.end(), [](const auto& x, const auto& y) { return x.first > y.first || (x.first == y.first && x.second < y.second); });
        std::vector<int> shared;
        for (const auto& le : longEdges) {
            const int a = (int)(le.second >> 32), b = (int)(le.second & 0xffffffffu);
            Shared(a, b, shared);
            if (shared.empty()) continue;
            const int m = (int)p.size();
            p.push_back((p[(std::size_t)a] + p[(std::size_t)b]) * 0.5f);
            dead.push_back(0);
            vt.emplace_back();
            const bool feat = IsFeature(a, b);
            rank.push_back(feat ? 1 : 0);
            size.push_back(Want(a, b));
            if (feat) { feature.erase(EdgeKey(a, b)); feature.insert(EdgeKey(a, m)); feature.insert(EdgeKey(m, b)); }
            const std::vector<int> faces = shared;
            for (int i : faces) {
                auto& f = t[(std::size_t)i];
                int k = 0;
                for (; k < 3; ++k) if ((f[k] == a && f[(k + 1) % 3] == b) || (f[k] == b && f[(k + 1) % 3] == a)) break;
                if (k == 3) continue;
                const int y = f[(k + 1) % 3], o = f[(k + 2) % 3];
                f[(k + 1) % 3] = m;                                       // (x, m, o)
                Drop(vt[(std::size_t)y], i);
                vt[(std::size_t)m].push_back(i);
                const int ni = (int)t.size();
                t.push_back({m, y, o});                                   // (m, y, o)
                vt[(std::size_t)m].push_back(ni); vt[(std::size_t)y].push_back(ni); vt[(std::size_t)o].push_back(ni);
            }
        }
    }

    void CollapseShort() {
        std::unordered_map<std::uint64_t, int> use;
        Edges(use);
        std::vector<std::pair<float, std::uint64_t>> shortEdges;
        for (const auto& e : use) {
            if (e.second != 2) continue;                                   // borders and odd edges stay
            const int a = (int)(e.first >> 32), b = (int)(e.first & 0xffffffffu);
            const float l = (p[(std::size_t)a] - p[(std::size_t)b]).Magnitude();
            if (l < Want(a, b) * 0.8f) shortEdges.push_back({l / Want(a, b), e.first});
        }
        std::sort(shortEdges.begin(), shortEdges.end());
        std::vector<int> shared, na, nb;
        for (const auto& se : shortEdges) {
            int a = (int)(se.second >> 32), b = (int)(se.second & 0xffffffffu);
            if (dead[(std::size_t)a] || dead[(std::size_t)b]) continue;
            if ((p[(std::size_t)a] - p[(std::size_t)b]).Magnitude() >= Want(a, b) * 0.8f) continue;
            Shared(a, b, shared);
            if (shared.size() != 2) continue;
            const bool featEdge = IsFeature(a, b);
            const int ra = rank[(std::size_t)a], rb = rank[(std::size_t)b];
            if (ra == 2 && rb == 2) continue;
            if (!featEdge && ra > 0 && rb > 0) continue;                   // would join two feature lines across a face
            if (featEdge && (ra == 0 || rb == 0)) continue;
            // b goes into a; a keeps its place when it ranks higher, else they meet in the middle.
            if (rb > ra) std::swap(a, b);
            const Vec3 at = rank[(std::size_t)a] > rank[(std::size_t)b] ? p[(std::size_t)a] : (p[(std::size_t)a] + p[(std::size_t)b]) * 0.5f;
            // Link condition: the points joined to both are exactly the two across the edge.
            Neighbours(a, na);
            Neighbours(b, nb);
            int common = 0;
            for (int w : nb) if (std::binary_search(na.begin(), na.end(), w)) ++common;
            if (common != 2 || na.size() < 4 || nb.size() < 4) continue;
            bool ok = true;
            for (int w : nb) if (w != a && (p[(std::size_t)w] - at).Magnitude() > Want(a, w) * 4.0f / 3.0f) { ok = false; break; }
            if (ok) for (int w : na) if (w != b && (p[(std::size_t)w] - at).Magnitude() > Want(a, w) * 4.0f / 3.0f) { ok = false; break; }
            // No triangle turns over or folds sharply.
            for (int v : {a, b}) {
                if (!ok) break;
                for (int i : vt[(std::size_t)v]) {
                    if (i == shared[0] || i == shared[1]) continue;
                    const auto& f = t[(std::size_t)i];
                    Vec3 q[3];
                    for (int k = 0; k < 3; ++k) q[k] = (f[k] == a || f[k] == b) ? at : p[(std::size_t)f[k]];
                    const Vec3 n0 = FaceNormal(i), n1 = Vec3::Cross(q[1] - q[0], q[2] - q[0]);
                    if (Vec3::Dot(n0, n1) <= 0.5f * n0.Magnitude() * n1.Magnitude()) { ok = false; break; }
                }
            }
            if (!ok) continue;
            for (int i : shared) { auto& f = t[(std::size_t)i]; for (int v : f) if (v != a && v != b) Drop(vt[(std::size_t)v], i); Drop(vt[(std::size_t)a], i); Drop(vt[(std::size_t)b], i); f = {-1, -1, -1}; }
            for (int i : vt[(std::size_t)b]) { auto& f = t[(std::size_t)i]; for (int& v : f) if (v == b) v = a; vt[(std::size_t)a].push_back(i); }
            vt[(std::size_t)b].clear();
            for (int w : nb) if (IsFeature(b, w)) { feature.erase(EdgeKey(b, w)); if (w != a) feature.insert(EdgeKey(a, w)); }
            p[(std::size_t)a] = at;
            size[(std::size_t)a] = std::min(size[(std::size_t)a], size[(std::size_t)b]);
            dead[(std::size_t)b] = 1;
        }
    }

    void FlipToValence() {
        std::unordered_map<std::uint64_t, int> use;
        Edges(use);
        std::vector<int> val(p.size(), 0);
        std::vector<char> border(p.size(), 0);
        for (std::size_t v = 0; v < p.size(); ++v) val[v] = (int)vt[v].size();   // a closed fan: one neighbour per triangle
        for (const auto& e : use) if (e.second == 1) { border[(std::size_t)(e.first >> 32)] = 1; border[(std::size_t)(e.first & 0xffffffffu)] = 1; }
        for (std::size_t v = 0; v < p.size(); ++v) if (border[v]) ++val[v];          // a border fan has one more neighbour than triangles
        std::vector<int> shared, cs;
        auto has = [&](int i, int x, int y) { const auto& f = t[(std::size_t)i]; for (int k = 0; k < 3; ++k) if (f[k] == x && f[(k + 1) % 3] == y) return true; return false; };
        auto target = [&](int v) { return border[(std::size_t)v] ? 4 : 6; };
        for (const auto& e : use) {
            if (e.second != 2) continue;
            const int a = (int)(e.first >> 32), b = (int)(e.first & 0xffffffffu);
            if (IsFeature(a, b)) continue;
            Shared(a, b, shared);
            if (shared.size() != 2) continue;                              // (flipped away earlier in this pass)
            int i0 = shared[0], i1 = shared[1];
            if (!has(i0, a, b)) std::swap(i0, i1);                         // i0 holds a -> b, i1 holds b -> a
            if (!has(i0, a, b) || !has(i1, b, a)) continue;
            int c = -1, d = -1;
            for (int v : t[(std::size_t)i0]) if (v != a && v != b) c = v;
            for (int v : t[(std::size_t)i1]) if (v != a && v != b) d = v;
            if (c < 0 || d < 0 || c == d) continue;
            Shared(c, d, cs);
            if (!cs.empty()) continue;                                     // c-d is already an edge
            const int before = std::abs(val[(std::size_t)a] - target(a)) + std::abs(val[(std::size_t)b] - target(b)) + std::abs(val[(std::size_t)c] - target(c)) + std::abs(val[(std::size_t)d] - target(d));
            const int after = std::abs(val[(std::size_t)a] - 1 - target(a)) + std::abs(val[(std::size_t)b] - 1 - target(b)) + std::abs(val[(std::size_t)c] + 1 - target(c)) + std::abs(val[(std::size_t)d] + 1 - target(d));
            if (after >= before || val[(std::size_t)a] <= 3 || val[(std::size_t)b] <= 3) continue;
            // The two new triangles (a, d, c) and (d, b, c) must face the way the old ones did.
            const Vec3 n0 = Vec3::Cross(p[(std::size_t)d] - p[(std::size_t)a], p[(std::size_t)c] - p[(std::size_t)a]);
            const Vec3 n1 = Vec3::Cross(p[(std::size_t)b] - p[(std::size_t)d], p[(std::size_t)c] - p[(std::size_t)d]);
            const Vec3 old = Unit(FaceNormal(i0) + FaceNormal(i1));
            if (Vec3::Dot(Unit(n0), old) < 0.5f || Vec3::Dot(Unit(n1), old) < 0.5f || Vec3::Dot(Unit(n0), Unit(n1)) < 0.5f) continue;
            t[(std::size_t)i0] = {a, d, c};
            t[(std::size_t)i1] = {d, b, c};
            Drop(vt[(std::size_t)a], i1); Drop(vt[(std::size_t)b], i0);
            vt[(std::size_t)c].push_back(i1); vt[(std::size_t)d].push_back(i0);
            --val[(std::size_t)a]; --val[(std::size_t)b]; ++val[(std::size_t)c]; ++val[(std::size_t)d];
        }
    }

    void Relax() {
        std::vector<Vec3> np = p;
        std::vector<int> nbr;
        for (std::size_t v = 0; v < p.size(); ++v) {
            if (dead[v] || vt[v].empty() || rank[v] == 2) continue;
            if (rank[v] == 1) {   // slide along the feature line: toward the middle of its two feature neighbours
                Neighbours((int)v, nbr);
                Vec3 sum{0, 0, 0};
                int n = 0;
                for (int w : nbr) if (IsFeature((int)v, w)) { sum = sum + p[(std::size_t)w]; ++n; }
                if (n == 2) np[v] = p[v] + (sum * 0.5f - p[v]) * 0.5f;
                continue;
            }
            // Toward the area-weighted middle of the triangles around it, along the surface (the facing part removed).
            Vec3 centre{0, 0, 0}, normal{0, 0, 0};
            float area = 0;
            for (int i : vt[v]) {
                const auto& f = t[(std::size_t)i];
                const Vec3 fnv = FaceNormal(i);
                const float a = fnv.Magnitude();
                centre = centre + (p[(std::size_t)f[0]] + p[(std::size_t)f[1]] + p[(std::size_t)f[2]]) * (a / 3.0f);
                normal = normal + fnv;
                area += a;
            }
            if (!(area > 1e-20f)) continue;
            centre = centre * (1.0f / area);
            const Vec3 n = Unit(normal);
            const Vec3 move = centre - p[v];
            np[v] = p[v] + (move - n * Vec3::Dot(n, move));
        }
        p = std::move(np);
    }

    void Project() {
        if (!surf || surf->Empty()) return;
        for (std::size_t v = 0; v < p.size(); ++v) if (!dead[v] && !vt[v].empty() && rank[v] != 2) p[v] = surf->Nearest(p[v]);
    }

    void Iterate(int triangles, float adapt) {
        Sizing(triangles, adapt);
        SplitLong();
        CollapseShort();
        Rebuild();
        FlipToValence();
        Relax();
        Project();
    }

    void ToMesh(Mesh& m) {
        Rebuild();
        m = Mesh();
        m.vertices = p;
        for (const auto& f : t) m.triangles.insert(m.triangles.end(), {f[0], f[1], f[2]});
    }
};

RemeshQuality Measure(const PolyMesh& low, const Mesh& high, const Surface& highSurf, int samples);

float SurfaceArea(const Mesh& m) {
    double a = 0;
    for (int i = 0; i < m.TriangleCount(); ++i) {
        const int* f = &m.triangles[(std::size_t)i * 3];
        a += 0.5 * Vec3::Cross(m.vertices[(std::size_t)f[1]] - m.vertices[(std::size_t)f[0]], m.vertices[(std::size_t)f[2]] - m.vertices[(std::size_t)f[0]]).Magnitude();
    }
    return (float)a;
}

} // namespace

PolyMesh TrisToQuads(const Mesh& m, float maxAngleDegrees, float minQuality, int* leftover) {
    PolyMesh pm; pm.verts = m.vertices;
    const int nv = (int)m.vertices.size(), nt = m.TriangleCount();
    std::vector<char> good((std::size_t)std::max(nt, 0), 0);
    std::vector<Vec3> nrm((std::size_t)std::max(nt, 0));
    std::map<std::pair<int, int>, std::vector<int>> edgeTris;   // directed edge a->b -> triangle
    for (int t = 0; t < nt; ++t) {
        const int a = m.triangles[t * 3], b = m.triangles[t * 3 + 1], c = m.triangles[t * 3 + 2];
        if (a < 0 || b < 0 || c < 0 || a >= nv || b >= nv || c >= nv || a == b || b == c || a == c) continue;
        if (!Finite(m.vertices[a]) || !Finite(m.vertices[b]) || !Finite(m.vertices[c])) continue;
        Vec3 n = Vec3::Cross(m.vertices[b] - m.vertices[a], m.vertices[c] - m.vertices[a]);
        const float len = n.Magnitude();
        if (!(len > 1e-14f)) continue;
        nrm[t] = n * (1.0f / len); good[t] = 1;
        edgeTris[{a, b}].push_back(t); edgeTris[{b, c}].push_back(t); edgeTris[{c, a}].push_back(t);
    }
    const float cosMax = std::cos(std::clamp(maxAngleDegrees, 0.0f, 180.0f) * 3.14159265f / 180.0f);
    struct Cand { float score; int t1, t2; int quad[4]; };
    std::vector<Cand> cands;
    for (const auto& kv : edgeTris) {
        const int a = kv.first.first, b = kv.first.second;
        if (a > b || kv.second.size() != 1) continue;                      // each edge once, only clean two-triangle edges
        const auto other = edgeTris.find({b, a});
        if (other == edgeTris.end() || other->second.size() != 1) continue;
        const int t1 = kv.second[0], t2 = other->second[0];
        if (t1 == t2 || Vec3::Dot(nrm[t1], nrm[t2]) < cosMax) continue;
        int c = -1, d = -1;
        for (int k = 0; k < 3; ++k) { const int v = m.triangles[t1 * 3 + k]; if (v != a && v != b) c = v; }
        for (int k = 0; k < 3; ++k) { const int v = m.triangles[t2 * 3 + k]; if (v != a && v != b) d = v; }
        if (c < 0 || d < 0 || c == d) continue;
        const int q[4] = {a, d, b, c};                                      // counter-clockwise: a, d, b, c
        const Vec3 qn = nrm[t1] + nrm[t2];
        bool convex = true; float worst = 0.0f;
        for (int k = 0; k < 4; ++k) {
            const Vec3& p0 = m.vertices[q[(k + 3) % 4]]; const Vec3& p1 = m.vertices[q[k]]; const Vec3& p2 = m.vertices[q[(k + 1) % 4]];
            if (Vec3::Dot(Vec3::Cross(p1 - p0, p2 - p1), qn) <= 0.0f) { convex = false; break; }
            worst = std::max(worst, std::fabs(AngleAt(p0, p1, p2) - 1.57079633f));
        }
        if (!convex) continue;
        const float quality = 1.0f - worst / 1.57079633f;                  // 1 = all right angles, 0 = a corner flat or pinched
        if (!(quality >= minQuality)) continue;
        cands.push_back({quality + 0.1f * Vec3::Dot(nrm[t1], nrm[t2]), t1, t2, {q[0], q[1], q[2], q[3]}});
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.score > y.score; });
    std::vector<char> used((std::size_t)std::max(nt, 0), 0);
    for (const Cand& c : cands) {
        if (used[c.t1] || used[c.t2]) continue;
        used[c.t1] = used[c.t2] = 1;
        PolyFace f; f.verts = {c.quad[0], c.quad[1], c.quad[2], c.quad[3]};
        pm.faces.push_back(f);
    }
    int left = 0;
    for (int t = 0; t < nt; ++t) {
        if (!good[t] || used[t]) continue;
        PolyFace f; f.verts = {m.triangles[t * 3], m.triangles[t * 3 + 1], m.triangles[t * 3 + 2]};
        pm.faces.push_back(f); ++left;
    }
    if (leftover) *leftover = left;
    return pm;
}

PolyMesh QuadRemesh(const Mesh& src, const QuadRemeshOptions& opt, QuadRemeshReport* report) {
    QuadRemeshReport rep; rep.inputTriangles = src.TriangleCount();
    auto done = [&](PolyMesh pm) { if (report) *report = rep; return pm; };
    Mesh base;
    base.vertices = src.vertices; base.triangles = src.triangles;
    for (Vec3& v : base.vertices) if (!Finite(v)) v = Vec3{0, 0, 0};
    base.WeldVertices(1e-5f);
    // Keep only triangles that point at real vertices and have an area.
    {
        std::vector<int> tri; const int nv = (int)base.vertices.size();
        for (int t = 0; t < base.TriangleCount(); ++t) {
            const int a = base.triangles[t * 3], b = base.triangles[t * 3 + 1], c = base.triangles[t * 3 + 2];
            if (a < 0 || b < 0 || c < 0 || a >= nv || b >= nv || c >= nv || a == b || b == c || a == c) continue;
            tri.insert(tri.end(), {a, b, c});
        }
        base.triangles = tri;
    }
    if (base.TriangleCount() == 0) { rep.error = "The mesh has no usable triangles."; return done(PolyMesh{}); }
    const int target = std::clamp(opt.targetQuads, 8, 100000);
    const Surface surf(base);
    // 1. A working surface a few times finer than the result, by the edge-collapse simplifier (it keeps the shape where
    //    the triangles are cut); the even surface is built from it and pulled onto the full source.
    auto facesFrom = [&](int quads, int left) { return opt.allQuads ? 4 * quads + 3 * left : quads + left; };
    const int wantTris = opt.allQuads ? std::max(4, (int)std::lround(target / 2.1)) : std::max(4, (int)std::lround(target * 1.15));
    Mesh work = base;
    const int workTris = std::max(4000, wantTris * 6);
    if (work.TriangleCount() > workTris) {
        optimize::SimplifyOptions so; so.targetTriangles = workTris; so.lockBoundary = true;
        optimize::SimplifyResult r = optimize::SimplifyMesh(work, so);
        if (r.mesh.TriangleCount() > 0) { work.vertices = r.mesh.vertices; work.triangles = r.mesh.triangles; work.WeldVertices(1e-6f); }
    }
    rep.simplifiedTriangles = work.TriangleCount();
    // 2. The even surface: about wantTris triangles of nearly equal-sided shape, smaller where the surface bends more,
    //    features kept. The count asked of it is corrected from the face count it gives.
    Even even;
    even.surf = &surf;
    even.Load(work);
    even.FindFeatures(std::clamp(opt.featureDegrees, 1.0f, 180.0f), 0.75f * std::sqrt(4.0f * SurfaceArea(base) / (1.7320508f * (float)wantTris)));
    const float adapt = std::clamp(opt.adapt, 0.0f, 1.0f);
    const int rounds = std::clamp(opt.evenRounds, 1, 30);
    double tris = wantTris;
    for (int i = 0; i < rounds; ++i) even.Iterate((int)tris, adapt);
    Mesh tri;
    PolyMesh pm;
    int left = 0;
    for (int fix = 0; ; ++fix) {
        even.ToMesh(tri);
        pm = TrisToQuads(tri, 40.0f, 0.3f, &left);
        const int faces = facesFrom((int)pm.faces.size() - left, left);
        if (fix == 4 || faces <= 0 || std::fabs((double)faces - target) <= 0.015 * target) break;
        tris *= std::clamp((double)target / (double)faces, 0.5, 2.0);
        for (int i = 0; i < 3; ++i) even.Iterate((int)tris, adapt);
    }
    rep.leftoverTriangles = left; rep.pairedQuads = (int)pm.faces.size() - left;
    // The feature lines carried to the faces: each point's rank, and the feature edges.
    std::vector<char> rank = even.rank;
    std::unordered_set<std::uint64_t> feature = even.feature;
    rank.resize(pm.verts.size(), 0);
    if (opt.allQuads) {
        // Every face split into quads at its middle and the middles of its edges (a triangle gives 3, a quad 4). The
        // new points lie on the old faces, so features stay exactly where they were; the evening below shapes them.
        PolyMesh out;
        out.verts = pm.verts;
        std::unordered_map<std::uint64_t, int> mids;
        std::unordered_set<std::uint64_t> split;
        auto mid = [&](int a, int b) {
            const std::uint64_t k = EdgeKey(a, b);
            auto it = mids.find(k);
            if (it != mids.end()) return it->second;
            const int m = (int)out.verts.size();
            out.verts.push_back((pm.verts[(std::size_t)a] + pm.verts[(std::size_t)b]) * 0.5f);
            const bool f = feature.count(k) > 0;
            rank.push_back(f ? 1 : 0);
            if (f) { split.insert(EdgeKey(a, m)); split.insert(EdgeKey(m, b)); }
            mids.emplace(k, m);
            return m;
        };
        for (const PolyFace& f : pm.faces) {
            const int n = f.Size();
            if (n < 3) continue;
            Vec3 c{0, 0, 0};
            for (int v : f.verts) c = c + pm.verts[(std::size_t)v];
            const int centre = (int)out.verts.size();
            out.verts.push_back(c * (1.0f / (float)n));
            rank.push_back(0);
            for (int k = 0; k < n; ++k) {
                const int v = f.verts[(std::size_t)k], next = f.verts[(std::size_t)((k + 1) % n)], prev = f.verts[(std::size_t)((k + n - 1) % n)];
                PolyFace q;
                q.verts = {v, mid(v, next), centre, mid(prev, v)};
                out.faces.push_back(q);
            }
        }
        for (std::uint64_t k : split) feature.insert(k);
        pm = std::move(out);
    }
    // 3. Even out the faces along the surface and pull every point back onto the source. Points on a feature line slide
    //    along it (toward the middle of their two feature neighbours); points where feature lines meet stay.
    const int iters = std::clamp(opt.relaxIterations, 0, 50);
    {
        const int nv = (int)pm.verts.size();
        std::unordered_map<std::uint64_t, int> edgeUse;
        std::vector<std::vector<int>> nb((std::size_t)nv), along((std::size_t)nv);
        for (const PolyFace& f : pm.faces)
            for (int k = 0; k < f.Size(); ++k) {
                const int a = f.verts[(std::size_t)k], b = f.verts[(std::size_t)((k + 1) % f.Size())];
                if (a < 0 || b < 0 || a >= nv || b >= nv) continue;
                if (++edgeUse[EdgeKey(a, b)] == 1) {
                    nb[(std::size_t)a].push_back(b); nb[(std::size_t)b].push_back(a);
                    if (feature.count(EdgeKey(a, b))) { along[(std::size_t)a].push_back(b); along[(std::size_t)b].push_back(a); }
                }
            }
        std::vector<Vec3> np, vn((std::size_t)nv);
        for (int it = 0; it < iters; ++it) {
            std::fill(vn.begin(), vn.end(), Vec3{0, 0, 0});
            for (int fi = 0; fi < (int)pm.faces.size(); ++fi) {
                const Vec3 n = pm.FaceNormal(fi);
                for (int v : pm.faces[(std::size_t)fi].verts) if (v >= 0 && v < nv) vn[(std::size_t)v] = vn[(std::size_t)v] + n;
            }
            np = pm.verts;
            for (int v = 0; v < nv; ++v) {
                const char rk = rank[(std::size_t)v];
                if (rk == 2 || nb[(std::size_t)v].empty()) continue;
                if (rk == 1) {
                    if (along[(std::size_t)v].size() == 2)
                        np[(std::size_t)v] = pm.verts[(std::size_t)v] + ((pm.verts[(std::size_t)along[(std::size_t)v][0]] + pm.verts[(std::size_t)along[(std::size_t)v][1]]) * 0.5f - pm.verts[(std::size_t)v]) * 0.5f;
                    continue;
                }
                Vec3 avg{0, 0, 0};
                for (int w : nb[(std::size_t)v]) avg = avg + pm.verts[(std::size_t)w];
                avg = avg * (1.0f / (float)nb[(std::size_t)v].size());
                const Vec3 n = Unit(vn[(std::size_t)v]);
                const Vec3 move = avg - pm.verts[(std::size_t)v];
                np[(std::size_t)v] = pm.verts[(std::size_t)v] + (move - n * Vec3::Dot(n, move)) * 0.6f;   // along the surface only
            }
            pm.verts = np;
            if (opt.snapToSource) for (int v = 0; v < nv; ++v) if (rank[(std::size_t)v] != 2) pm.verts[(std::size_t)v] = surf.Nearest(pm.verts[(std::size_t)v]);
        }
        if (opt.snapToSource && iters == 0) for (int v = 0; v < nv; ++v) if (rank[(std::size_t)v] != 2) pm.verts[(std::size_t)v] = surf.Nearest(pm.verts[(std::size_t)v]);
        // 4. Fit rather than touch: a flat face between points on a curved surface lies under it (or over it, in a
        //    hollow), so the gap is all on one side. Each free point moves along its facing by half the mean gap
        //    measured at the middles of its faces and edges, which splits the gap between the points and the middles
        //    (a least-squares fit of the faces to the source, in plain words). Feature points stay on their lines.
        if (opt.snapToSource && opt.fit)
            for (int round = 0; round < 3; ++round) {
                std::fill(vn.begin(), vn.end(), Vec3{0, 0, 0});
                for (int fi = 0; fi < (int)pm.faces.size(); ++fi) {
                    const Vec3 n = pm.FaceNormal(fi);
                    for (int v : pm.faces[(std::size_t)fi].verts) if (v >= 0 && v < nv) vn[(std::size_t)v] = vn[(std::size_t)v] + n;
                }
                for (Vec3& n : vn) n = Unit(n);
                std::vector<float> gap((std::size_t)nv, 0.0f), count((std::size_t)nv, 0.0f);
                auto sample = [&](const Vec3& q, const Vec3& n, const std::vector<int>& to) {
                    const float d = Vec3::Dot(surf.Nearest(q) - q, n);   // + : the source is outside the face here
                    for (int v : to) { gap[(std::size_t)v] += d; count[(std::size_t)v] += 1; }
                };
                for (int fi = 0; fi < (int)pm.faces.size(); ++fi) {
                    const PolyFace& f = pm.faces[(std::size_t)fi];
                    const int k = f.Size();
                    if (k < 3) continue;
                    const Vec3 n = Unit(pm.FaceNormal(fi));
                    Vec3 c{0, 0, 0};
                    for (int v : f.verts) c = c + pm.verts[(std::size_t)v];
                    sample(c * (1.0f / (float)k), n, f.verts);
                    for (int j = 0; j < k; ++j) {
                        const int a = f.verts[(std::size_t)j], b = f.verts[(std::size_t)((j + 1) % k)];
                        if (a < b) sample((pm.verts[(std::size_t)a] + pm.verts[(std::size_t)b]) * 0.5f, Unit(vn[(std::size_t)a] + vn[(std::size_t)b]), {a, b});
                    }
                }
                for (int v = 0; v < nv; ++v)
                    if (rank[(std::size_t)v] == 0 && count[(std::size_t)v] > 0) pm.verts[(std::size_t)v] = pm.verts[(std::size_t)v] + vn[(std::size_t)v] * (0.5f * gap[(std::size_t)v] / count[(std::size_t)v]);
            }
    }
    for (const PolyFace& f : pm.faces) { if (f.Size() == 4) ++rep.outputQuads; else if (f.Size() == 3) ++rep.outputTriangles; }
    if (opt.measure) rep.quality = Measure(pm, base, surf, 20000);
    rep.ok = true;
    return done(pm);
}

namespace {
RemeshQuality Measure(const PolyMesh& low, const Mesh& high, const Surface& highSurf, int samples) {
    RemeshQuality q;
    if (low.faces.empty() || high.triangles.empty()) return q;
    const Mesh lowTris = low.ToMesh(nullptr, false);
    const Surface lowSurf(lowTris);
    if (highSurf.Empty() || lowSurf.Empty()) return q;
    Vec3 lo, hi;
    high.Bounds(lo, hi);
    q.size = std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
    double sum = 0;
    long long n = 0;
    auto add = [&](float d) { q.maxDistance = std::max(q.maxDistance, d); sum += d; ++n; };
    double angles = 0;
    for (int fi = 0; fi < (int)low.faces.size(); ++fi) {
        const PolyFace& f = low.faces[(std::size_t)fi];
        const int k = f.Size();
        if (k < 3) continue;
        Vec3 mid{0, 0, 0};
        float smallest = 180.0f;
        for (int c = 0; c < k; ++c) {
            const Vec3 prev = low.verts[(std::size_t)f.verts[(std::size_t)((c + k - 1) % k)]], at = low.verts[(std::size_t)f.verts[(std::size_t)c]],
                       next = low.verts[(std::size_t)f.verts[(std::size_t)((c + 1) % k)]];
            mid = mid + at;
            smallest = std::min(smallest, AngleAt(prev, at, next) * 57.2957795f);
            float d = 0;
            highSurf.Nearest((at + next) * 0.5f, &d);   // the middle of each edge
            add(d);
        }
        float d = 0;
        highSurf.Nearest(mid * (1.0f / (float)k), &d);   // the middle of the face
        add(d);
        angles += smallest;
        if (smallest < 30.0f) ++q.slivers;
        if (k == 4) ++q.quads; else ++q.others;
    }
    for (const Vec3& v : low.verts) { float d = 0; highSurf.Nearest(v, &d); add(d); }
    // And the other way: points of the source onto the low model (every step-th, about `samples` of them).
    const std::size_t step = std::max<std::size_t>(1, high.vertices.size() / (std::size_t)std::max(1000, samples));
    for (std::size_t v = 0; v < high.vertices.size(); v += step) { float d = 0; lowSurf.Nearest(high.vertices[v], &d); add(d); }
    const int faces = q.quads + q.others;
    q.meanDistance = n > 0 ? (float)(sum / (double)n) : 0.0f;
    q.meanMinAngle = faces > 0 ? (float)(angles / faces) : 0.0f;
    q.quadShare = faces > 0 ? (float)q.quads / (float)faces : 0.0f;
    q.faces = faces;
    q.ok = true;
    return q;
}
} // namespace

RemeshQuality MeasureRemesh(const PolyMesh& low, const Mesh& high, int samples) {
    const Surface surf(high);
    return Measure(low, high, surf, samples);
}

} // namespace okay::modeling
