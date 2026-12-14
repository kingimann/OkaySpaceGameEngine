#include "okay/Physics/TriMesh.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Core/StringId.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>
#include <vector>

namespace okay {

namespace {
constexpr int kLeafSize = 4;
// The deepest level Build makes (the root is 0). The walks keep their to-do list in a fixed array (64 entries in
// QueryAABB and RayLocal, 128 in Nearest) and need one entry more than the tree is deep, so no walk can ever run out
// and skip a branch. A median split halves the triangles at every level, so a real mesh is nowhere near this.
constexpr int kDeepestLevel = 60;

inline bool Finite3(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// The box around the eight corners of [lo, hi] after the matrix m moves them (one place for all three users).
void BoxThrough(const Mat4& m, const Vec3& lo, const Vec3& hi, Vec3& outMin, Vec3& outMax) {
    const Vec3 first = m.MultiplyPoint(lo);
    outMin = outMax = first;
    for (int corner = 1; corner < 8; ++corner) {
        const Vec3 q = m.MultiplyPoint({(corner & 1) ? hi.x : lo.x, (corner & 2) ? hi.y : lo.y, (corner & 4) ? hi.z : lo.z});
        outMin = Vec3::Min(outMin, q);
        outMax = Vec3::Max(outMax, q);
    }
}

inline float Axis(const Vec3& v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }

} // namespace

namespace trimesh {
// Slab test of a ray (o, d) against [mn, mx]; the entry t (>= 0) when it hits within maxT.
bool RayBox(const Vec3& o, const Vec3& d, const Vec3& mn, const Vec3& mx, float maxT, float& tEnter) {
    float t0 = 0.0f, t1 = maxT;
    for (int a = 0; a < 3; ++a) {
        float oa = Axis(o, a), da = Axis(d, a), lo = Axis(mn, a), hi = Axis(mx, a);
        if (std::fabs(da) < 1e-20f) {
            if (oa < lo || oa > hi) return false;
            continue;
        }
        float inv = 1.0f / da;
        float ta = (lo - oa) * inv, tb = (hi - oa) * inv;
        if (ta > tb) std::swap(ta, tb);
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return false;
    }
    tEnter = t0;
    return true;
}

// Moller-Trumbore, two-sided. d need not be unit; t is in units of d.
bool RayTri(const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c, float& t) {
    Vec3 e1 = b - a, e2 = c - a;
    Vec3 p = Vec3::Cross(d, e2);
    float det = Vec3::Dot(e1, p);
    if (std::fabs(det) < 1e-30f) return false;
    float inv = 1.0f / det;
    Vec3 s = o - a;
    float u = Vec3::Dot(s, p) * inv;
    if (u < -1e-6f || u > 1.0f + 1e-6f) return false;
    Vec3 q = Vec3::Cross(s, e1);
    float v = Vec3::Dot(d, q) * inv;
    if (v < -1e-6f || u + v > 1.0f + 1e-6f) return false;
    t = Vec3::Dot(e2, q) * inv;
    return t >= 0.0f;
}
} // namespace trimesh
using trimesh::RayBox;
using trimesh::RayTri;

int TriMesh::ClosedWinding() const {
    if (m_winding != -2) return m_winding;
    m_winding = 0;
    const std::size_t n = m_tri.size() / 3;
    if (n < 4) return 0;
    auto vertexKey = [](const Vec3& v) {   // the corner's coordinates as bits, -0 and +0 alike, hashed with the engine's string hash
        std::uint32_t w[3];
        const float f[3] = {v.x, v.y, v.z};
        for (int i = 0; i < 3; ++i) {
            std::memcpy(&w[i], &f[i], sizeof(std::uint32_t));
            if ((w[i] & 0x7fffffffu) == 0) w[i] = 0;
        }
        return (std::uint64_t)StringId::HashOf(std::string_view(reinterpret_cast<const char*>(w), sizeof w));
    };
    struct Edge { std::uint64_t key; std::uint8_t forward; };
    std::vector<Edge> edges;
    edges.reserve(n * 3);
    double volume = 0.0;
    for (std::size_t t = 0; t < n; ++t) {
        const Vec3 c[3] = {m_tri[3 * t], m_tri[3 * t + 1], m_tri[3 * t + 2]};
        const std::uint64_t k[3] = {vertexKey(c[0]), vertexKey(c[1]), vertexKey(c[2])};
        for (int e = 0; e < 3; ++e) {
            const std::uint64_t a = k[e], b = k[(e + 1) % 3];
            if (a == b) return 0;
            const std::uint64_t lo = std::min(a, b), hi = std::max(a, b);
            const std::uint64_t ends[2] = {lo, hi};
            edges.push_back({(std::uint64_t)StringId::HashOf(std::string_view(reinterpret_cast<const char*>(ends), sizeof ends)),
                             (std::uint8_t)(a < b ? 1 : 0)});
        }
        const Vec3 cr = Vec3::Cross(c[1], c[2]);
        volume += (double)c[0].x * cr.x + (double)c[0].y * cr.y + (double)c[0].z * cr.z;
    }
    std::sort(edges.begin(), edges.end(), [](const Edge& x, const Edge& y) { return x.key < y.key; });
    for (std::size_t i = 0; i < edges.size(); i += 2)   // every edge exactly twice, once in each direction
        if (i + 1 >= edges.size() || edges[i].key != edges[i + 1].key || edges[i].forward == edges[i + 1].forward ||
            (i + 2 < edges.size() && edges[i + 2].key == edges[i].key))
            return 0;
    if (!(std::fabs(volume) > 1e-12)) return 0;
    m_winding = volume > 0.0 ? 1 : -1;
    return m_winding;
}

void TriMesh::Clear() {
    m_winding = -2;
    m_tri.clear(); m_nodes.clear(); m_src.clear();
    m_bmin = m_bmax = Vec3{0, 0, 0};
    m_dropped = 0;
}

void TriMesh::Build(const Mesh& mesh) {
    Clear();
    const int nv = static_cast<int>(mesh.vertices.size());
    const std::size_t nt = mesh.triangles.size() / 3;
    std::vector<Vec3> tris; tris.reserve(nt * 3);
    std::vector<int> src; src.reserve(nt);
    for (std::size_t t = 0; t < nt; ++t) {
        int i0 = mesh.triangles[3 * t], i1 = mesh.triangles[3 * t + 1], i2 = mesh.triangles[3 * t + 2];
        if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= nv || i1 >= nv || i2 >= nv) { ++m_dropped; continue; }
        const Vec3 &a = mesh.vertices[i0], &b = mesh.vertices[i1], &c = mesh.vertices[i2];
        if (!Finite3(a) || !Finite3(b) || !Finite3(c) ||
            Vec3::Cross(b - a, c - a).SqrMagnitude() <= 1e-24f) { ++m_dropped; continue; }
        tris.push_back(a); tris.push_back(b); tris.push_back(c);
        src.push_back((int)t);
    }
    const int n = static_cast<int>(tris.size() / 3);
    if (n == 0) return;
    std::vector<int> idx(n);
    std::vector<Vec3> cen(n);
    for (int i = 0; i < n; ++i) {
        idx[i] = i;
        cen[i] = (tris[3 * i] + tris[3 * i + 1] + tris[3 * i + 2]) * (1.0f / 3.0f);
    }
    m_nodes.reserve(static_cast<std::size_t>(n) / 2 + 2);
    m_nodes.emplace_back();
    // Iterative build: (node, lo, hi) ranges over idx.
    struct Job { int node, lo, hi, depth; };
    std::vector<Job> jobs; jobs.push_back({0, 0, n, 0});
    while (!jobs.empty()) {
        Job j = jobs.back(); jobs.pop_back();
        Vec3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
        Vec3 cmn = mn, cmx = mx;
        for (int k = j.lo; k < j.hi; ++k) {
            int ti = idx[k];
            for (int v = 0; v < 3; ++v) {
                const Vec3& p = tris[3 * ti + v];
                mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
                mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
            }
            const Vec3& c = cen[ti];
            cmn = {std::min(cmn.x, c.x), std::min(cmn.y, c.y), std::min(cmn.z, c.z)};
            cmx = {std::max(cmx.x, c.x), std::max(cmx.y, c.y), std::max(cmx.z, c.z)};
        }
        m_nodes[j.node].mn = mn; m_nodes[j.node].mx = mx;
        int count = j.hi - j.lo;
        Vec3 ext = cmx - cmn;
        int axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : ext.y >= ext.z ? 1 : 2;
        if (count <= kLeafSize || Axis(ext, axis) <= 0.0f || j.depth >= kDeepestLevel) {
            // (identical centroids can't be split further: keep them as one leaf; so is a branch at the deepest level)
            m_nodes[j.node].first = j.lo; m_nodes[j.node].count = count;
            continue;
        }
        int mid = j.lo + count / 2;
        std::nth_element(idx.begin() + j.lo, idx.begin() + mid, idx.begin() + j.hi,
                         [&](int x, int y) { return Axis(cen[x], axis) < Axis(cen[y], axis); });
        int left = static_cast<int>(m_nodes.size());
        m_nodes.emplace_back(); m_nodes.emplace_back();
        m_nodes[j.node].first = left; m_nodes[j.node].count = 0;
        jobs.push_back({left, j.lo, mid, j.depth + 1});
        jobs.push_back({left + 1, mid, j.hi, j.depth + 1});
    }
    m_tri.resize(static_cast<std::size_t>(n) * 3);
    m_src.resize(static_cast<std::size_t>(n));
    for (int k = 0; k < n; ++k) {
        for (int v = 0; v < 3; ++v) m_tri[3 * k + v] = tris[3 * idx[k] + v];
        m_src[(std::size_t)k] = src[(std::size_t)idx[k]];
    }
    m_bmin = m_nodes[0].mn; m_bmax = m_nodes[0].mx;
}

bool TriMesh::RayLocal(const Vec3& o, const Vec3& d, float maxT, float& t, int& tri) const {
    if (m_nodes.empty() || !(maxT >= 0.0f)) return false;
    float best = maxT; int bestTri = -1;
    float te;
    if (!RayBox(o, d, m_nodes[0].mn, m_nodes[0].mx, best, te)) return false;
    struct Item { int node; float t; };
    Item stack[64]; int sp = 0; stack[sp++] = {0, te};
    while (sp > 0) {
        Item it = stack[--sp];
        if (it.t > best) continue;
        const Node& n = m_nodes[it.node];
        if (n.count > 0) {
            for (int i = 0; i < n.count; ++i) {
                float tt;
                if (RayTri(o, d, m_tri[3 * (n.first + i)], m_tri[3 * (n.first + i) + 1],
                           m_tri[3 * (n.first + i) + 2], tt) && tt <= best) {
                    if (tt < best || bestTri < 0) { best = tt; bestTri = n.first + i; }
                }
            }
            continue;
        }
        float tl, tr;
        bool hl = RayBox(o, d, m_nodes[n.first].mn, m_nodes[n.first].mx, best, tl);
        bool hr = RayBox(o, d, m_nodes[n.first + 1].mn, m_nodes[n.first + 1].mx, best, tr);
        if (sp + 2 > 64) continue;   // (never: see kDeepestLevel)
        if (hl && hr) {
            if (tl <= tr) { stack[sp++] = {n.first + 1, tr}; stack[sp++] = {n.first, tl}; }
            else          { stack[sp++] = {n.first, tl};     stack[sp++] = {n.first + 1, tr}; }
        } else if (hl) stack[sp++] = {n.first, tl};
        else if (hr)   stack[sp++] = {n.first + 1, tr};
    }
    if (bestTri < 0) return false;
    t = best; tri = bestTri;
    return true;
}

namespace {
// How many times the surface of `mesh` wraps around the local point `p`: a ray from `p` along +X is followed and
// every triangle it leaves through counts +1, every one it enters through -1. For a closed mesh (ClosedWinding) the
// answer is 0 exactly when `p` is outside, whatever the shape: sharp edges, corners and hollows included. Only the
// boxes on the ray are walked. (Written from the definition of the winding number and of an edge function.)
int WindingAround(const TriMesh& mesh, const Vec3& p) {
    if (mesh.Empty() || !Finite3(p)) return 0;
    // Seen along +X from p, which way the corners u then v turn around p in the y/z plane (+1, -1), and the cross
    // product behind it. A pair of corners is always worked out in the same order, whichever triangle asks, so the two
    // triangles of an edge get exactly opposite answers. A turn of exactly zero (the ray goes through the edge or a
    // corner) is settled as if p sat a hair off in y and a much smaller hair off in z: the ray then passes through
    // exactly one of the triangles around that edge or corner. 0 = the edge runs along the ray.
    auto turn = [&p](const Vec3& u, const Vec3& v, double& cross) {
        const bool swap = v.y < u.y || (v.y == u.y && (v.z < u.z || (v.z == u.z && v.x < u.x)));
        const Vec3& lo = swap ? v : u;
        const Vec3& hi = swap ? u : v;
        const double ly = (double)lo.y - p.y, lz = (double)lo.z - p.z, hy = (double)hi.y - p.y, hz = (double)hi.z - p.z;
        double c = 0.0;
        int s = 0;
        if (ly != hy || lz != hz) {
            c = ly * hz - lz * hy;
            s = c > 0.0 ? 1 : c < 0.0 ? -1 : lz != hz ? (lz > hz ? 1 : -1) : (hy > ly ? 1 : -1);
        }
        cross = swap ? -c : c;
        return swap ? -s : s;
    };
    int total = 0;
    mesh.QueryAABB(p, Vec3{mesh.BoundsMax().x, p.y, p.z}, [&](int i) {
        Vec3 a, b, c;
        mesh.Triangle(i, a, b, c);
        double ab, bc, ca;
        const int s = turn(a, b, ab);
        if (s == 0 || turn(b, c, bc) != s || turn(c, a, ca) != s) return;   // p's line misses the triangle
        const double sum = ab + bc + ca;                                    // (twice the triangle's area seen along X)
        if (sum == 0.0) return;
        const double x = (bc * ((double)a.x - p.x) + ca * ((double)b.x - p.x) + ab * ((double)c.x - p.x)) / sum;
        if (x > 0.0) total += s;                                            // in front of p: the ray goes through it
    });
    return total;
}
} // namespace

namespace trimesh {

Vec3 ClosestPointOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    Vec3 ab = b - a, ac = c - a, ap = p - a;
    float d1 = Vec3::Dot(ab, ap), d2 = Vec3::Dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return a;
    Vec3 bp = p - b;
    float d3 = Vec3::Dot(ab, bp), d4 = Vec3::Dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return b;
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return a + ab * (d1 / (d1 - d3));
    Vec3 cp = p - c;
    float d5 = Vec3::Dot(ab, cp), d6 = Vec3::Dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return c;
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return a + ac * (d2 / (d2 - d6));
    float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
        return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    float denom = 1.0f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

namespace {
Vec3 ClosestOnSeg(const Vec3& p, const Vec3& a, const Vec3& b) {
    Vec3 ab = b - a; float l2 = ab.SqrMagnitude();
    if (l2 < 1e-20f) return a;
    return a + ab * Mathf::Clamp(Vec3::Dot(p - a, ab) / l2, 0.0f, 1.0f);
}
// Closest points between segments p1-q1 and p2-q2 (Ericson).
void SegSeg(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2, Vec3& c1, Vec3& c2) {
    Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    float a = d1.SqrMagnitude(), e = d2.SqrMagnitude(), f = Vec3::Dot(d2, r);
    float s, t;
    if (a <= 1e-20f && e <= 1e-20f) { c1 = p1; c2 = p2; return; }
    if (a <= 1e-20f) { s = 0.0f; t = Mathf::Clamp(f / e, 0.0f, 1.0f); }
    else {
        float c = Vec3::Dot(d1, r);
        if (e <= 1e-20f) { t = 0.0f; s = Mathf::Clamp(-c / a, 0.0f, 1.0f); }
        else {
            float b = Vec3::Dot(d1, d2);
            float denom = a * e - b * b;
            s = denom > 1e-20f ? Mathf::Clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) { t = 0.0f; s = Mathf::Clamp(-c / a, 0.0f, 1.0f); }
            else if (t > 1.0f) { t = 1.0f; s = Mathf::Clamp((b - c) / a, 0.0f, 1.0f); }
        }
    }
    c1 = p1 + d1 * s; c2 = p2 + d2 * t;
}
bool PointInTri(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& n) {
    return Vec3::Dot(Vec3::Cross(b - a, p - a), n) >= 0.0f &&
           Vec3::Dot(Vec3::Cross(c - b, p - b), n) >= 0.0f &&
           Vec3::Dot(Vec3::Cross(a - c, p - c), n) >= 0.0f;
}
} // namespace

WorldView::WorldView(const TriMesh& mesh, const Mat4& l2w) : m_mesh(&mesh), m_l2w(l2w) {
    const Vec3 ex = l2w.MultiplyVector({1, 0, 0}), ey = l2w.MultiplyVector({0, 1, 0}),
               ez = l2w.MultiplyVector({0, 0, 1});
    auto bad = [](const Vec3& v) { return !Finite3(v) || v.SqrMagnitude() < 1e-14f; };
    m_valid = !(bad(ex) || bad(ey) || bad(ez));
    if (m_valid) m_w2l = l2w.Inverse();
}

void WorldView::WorldBounds(Vec3& mn, Vec3& mx) const {
    if (!Valid()) { mn = mx = Vec3{0, 0, 0}; return; }
    BoxThrough(m_l2w, m_mesh->BoundsMin(), m_mesh->BoundsMax(), mn, mx);
}

void WorldView::LocalBounds(const Vec3& wmn, const Vec3& wmx, Vec3& lmn, Vec3& lmx) const {
    BoxThrough(m_w2l, wmn, wmx, lmn, lmx);
    // Float slack so a triangle touching the box edge isn't culled by rounding.
    Vec3 pad = (lmx - lmn) * 1e-4f + Vec3(1e-5f, 1e-5f, 1e-5f);
    lmn = lmn - pad; lmx = lmx + pad;
}

void WorldView::WorldTri(int i, Vec3& a, Vec3& b, Vec3& c) const {
    Vec3 la, lb, lc; m_mesh->Triangle(i, la, lb, lc);
    a = m_l2w.MultiplyPoint(la); b = m_l2w.MultiplyPoint(lb); c = m_l2w.MultiplyPoint(lc);
}

bool WorldView::Nearest(const Vec3& p, float maxDist, Vec3& point, float& dist, bool& inside) const {
    inside = false;
    if (!Valid() || !(maxDist >= 0.0f)) return false;
    // Inside a closed mesh? Asked in the mesh's own space (being inside does not change with the placing), from the
    // whole surface, not from the nearest triangle: at a sharp edge that triangle can face the wrong way.
    if (m_mesh->ClosedWinding() != 0 && WindingAround(*m_mesh, m_w2l.MultiplyPoint(p)) != 0) {
        inside = true;
        point = p;
        dist = 0.0f;
        return true;
    }
    auto boxLowerBound = [&](const Vec3& lo, const Vec3& hi) {   // a local box, as the world box around its eight corners
        Vec3 mn, mx;
        BoxThrough(m_l2w, lo, hi, mn, mx);
        const float dx = std::max(std::max(mn.x - p.x, p.x - mx.x), 0.0f);
        const float dy = std::max(std::max(mn.y - p.y, p.y - mx.y), 0.0f);
        const float dz = std::max(std::max(mn.z - p.z, p.z - mx.z), 0.0f);
        return std::sqrt(dx * dx + dy * dy + dz * dz) - 1e-4f;   // (slack: a triangle on the box edge is never skipped)
    };
    auto triDistance = [&](int i) {
        Vec3 a, b, c; WorldTri(i, a, b, c);
        return (p - ClosestPointOnTriangle(p, a, b, c)).Magnitude();
    };
    int tri = -1;
    const float best = m_mesh->Nearest(maxDist, boxLowerBound, triDistance, tri);
    if (tri < 0) return false;
    Vec3 a, b, c; WorldTri(tri, a, b, c);
    point = ClosestPointOnTriangle(p, a, b, c);
    dist = best;
    return true;
}

bool WorldView::Raycast(const Vec3& origin, const Vec3& dir, float maxT, float& t, Vec3& normal) const {
    if (!Valid()) return false;
    Vec3 lo = m_w2l.MultiplyPoint(origin), ld = m_w2l.MultiplyVector(dir);
    int tri;
    if (!m_mesh->RayLocal(lo, ld, maxT, t, tri)) return false;
    Vec3 a, b, c; WorldTri(tri, a, b, c);
    Vec3 n = Vec3::Cross(b - a, c - a);
    float l = n.Magnitude();
    n = l > 1e-30f ? n * (1.0f / l) : Vec3{0, 1, 0};
    if (Vec3::Dot(n, dir) > 0.0f) n = n * -1.0f;      // face the ray's origin
    normal = n;
    return true;
}

Contact WorldView::Sphere(const Vec3& c, float r) const {
    Contact best;
    if (!Valid() || !(r >= 0.0f)) return best;
    Vec3 lmn, lmx; LocalBounds(c - Vec3(r, r, r), c + Vec3(r, r, r), lmn, lmx);
    float bestDist = r;   // must be strictly inside to count as deeper
    m_mesh->QueryAABB(lmn, lmx, [&](int i) {
        Vec3 a, b, cc; WorldTri(i, a, b, cc);
        Vec3 cp = ClosestPointOnTriangle(c, a, b, cc);
        Vec3 d = c - cp; float dist = d.Magnitude();
        if (dist > r || (best.hit && dist >= bestDist)) return;
        bestDist = dist; best.hit = true; best.point = cp; best.penetration = r - dist;
        if (dist > 1e-6f) best.normal = d * (1.0f / dist);
        else {
            Vec3 n = Vec3::Cross(b - a, cc - a).Normalized();
            if (Vec3::Dot(n, c - (a + b + cc) * (1.0f / 3.0f)) < 0.0f) n = n * -1.0f;
            best.normal = n;
        }
    });
    return best;
}

Contact WorldView::Capsule(const Vec3& a, const Vec3& b, float r) const {
    Contact best;
    if (!Valid() || !(r >= 0.0f)) return best;
    Vec3 mn{std::min(a.x, b.x) - r, std::min(a.y, b.y) - r, std::min(a.z, b.z) - r};
    Vec3 mx{std::max(a.x, b.x) + r, std::max(a.y, b.y) + r, std::max(a.z, b.z) + r};
    Vec3 lmn, lmx; LocalBounds(mn, mx, lmn, lmx);
    float bestPen = 0.0f;
    m_mesh->QueryAABB(lmn, lmx, [&](int i) {
        Vec3 t0, t1, t2; WorldTri(i, t0, t1, t2);
        Vec3 n = Vec3::Cross(t1 - t0, t2 - t0);
        float nl = n.Magnitude(); if (nl < 1e-15f) return;
        n = n * (1.0f / nl);
        float da = Vec3::Dot(a - t0, n), db = Vec3::Dot(b - t0, n);
        Vec3 onSeg, onTri; float dist; bool crossing = false;
        if (da * db < 0.0f) {
            Vec3 p = a + (b - a) * (da / (da - db));
            if (PointInTri(p, t0, t1, t2, n)) { crossing = true; onSeg = onTri = p; dist = 0.0f; }
        }
        if (!crossing) {
            float bd = 1e30f;
            auto consider = [&](const Vec3& s, const Vec3& q) {
                float d2 = (s - q).SqrMagnitude();
                if (d2 < bd) { bd = d2; onSeg = s; onTri = q; }
            };
            consider(a, ClosestPointOnTriangle(a, t0, t1, t2));
            consider(b, ClosestPointOnTriangle(b, t0, t1, t2));
            const Vec3* e[3] = {&t0, &t1, &t2};
            for (int k = 0; k < 3; ++k) {
                Vec3 s, q; SegSeg(a, b, *e[k], *e[(k + 1) % 3], s, q); consider(s, q);
            }
            dist = std::sqrt(bd);
            if (dist > r) return;
        }
        float pen; Vec3 nrm;
        if (dist > 1e-6f) { nrm = (onSeg - onTri) * (1.0f / dist); pen = r - dist; }
        else {
            // The axis pierces the triangle: leave by whichever face is closer.
            float up = r + std::max(-da, -db), down = r + std::max(da, db);
            if (up <= down) { nrm = n; pen = up; } else { nrm = n * -1.0f; pen = down; }
        }
        if (pen > bestPen) { bestPen = pen; best.hit = true; best.normal = nrm; best.point = onTri; best.penetration = pen; }
    });
    return best;
}

Contact WorldView::Box(const Vec3& c, const Vec3& h, const Vec3& ax, const Vec3& ay, const Vec3& az) const {
    Contact best;
    if (!Valid()) return best;
    Vec3 e{std::fabs(ax.x) * h.x + std::fabs(ay.x) * h.y + std::fabs(az.x) * h.z,
           std::fabs(ax.y) * h.x + std::fabs(ay.y) * h.y + std::fabs(az.y) * h.z,
           std::fabs(ax.z) * h.x + std::fabs(ay.z) * h.y + std::fabs(az.z) * h.z};
    Vec3 lmn, lmx; LocalBounds(c - e, c + e, lmn, lmx);
    const Vec3 bax[3] = {ax, ay, az};
    float bestPen = 0.0f;
    m_mesh->QueryAABB(lmn, lmx, [&](int i) {
        Vec3 w0, w1, w2; WorldTri(i, w0, w1, w2);
        Vec3 v[3] = {w0 - c, w1 - c, w2 - c};
        Vec3 ed[3] = {v[1] - v[0], v[2] - v[1], v[0] - v[2]};
        Vec3 axes[13]; int na = 0;
        axes[na++] = Vec3::Cross(ed[0], ed[1]);
        for (int k = 0; k < 3; ++k) axes[na++] = bax[k];
        for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) axes[na++] = Vec3::Cross(ed[k], bax[j]);
        float minPen = 1e30f; Vec3 minN{0, 1, 0};
        for (int k = 0; k < na; ++k) {
            float l2 = axes[k].SqrMagnitude();
            if (l2 < 1e-16f) continue;
            Vec3 L = axes[k] * (1.0f / std::sqrt(l2));
            float p0 = Vec3::Dot(v[0], L), p1 = Vec3::Dot(v[1], L), p2 = Vec3::Dot(v[2], L);
            float lo = std::min(p0, std::min(p1, p2)), hi = std::max(p0, std::max(p1, p2));
            float rad = h.x * std::fabs(Vec3::Dot(ax, L)) + h.y * std::fabs(Vec3::Dot(ay, L)) + h.z * std::fabs(Vec3::Dot(az, L));
            if (hi < -rad || lo > rad) { minPen = -1.0f; break; }           // separating axis
            float bias = k >= 4 ? 1e-4f : 0.0f;                              // prefer face axes on ties
            float up = hi + rad + bias, down = rad - lo + bias;               // push the box +L or -L
            if (up < minPen) { minPen = up; minN = L; }
            if (down < minPen) { minPen = down; minN = L * -1.0f; }
        }
        if (minPen <= 0.0f || minPen > 1e29f) return;
        if (!best.hit || minPen > bestPen) {
            bestPen = minPen; best.hit = true; best.normal = minN; best.penetration = minPen;
            best.point = ClosestPointOnTriangle(c, w0, w1, w2);
        }
    });
    return best;
}

} // namespace trimesh
} // namespace okay
