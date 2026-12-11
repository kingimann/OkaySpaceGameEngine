// Volume.cpp: signed distance modeling (Volume.hpp says what and from which papers). Our own code.
#include "okay/Modeling/Volume.hpp"
#include "okay/Modeling/Boolean.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Physics/TriMesh.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <numeric>
#include <unordered_map>

namespace okay::modeling {
namespace {

inline float Len(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
inline Vec3 Local(const VolumeShape& s, const Vec3& p) {
    const Vec3 d = p - s.position;
    if (s.rotation.x == 0 && s.rotation.y == 0 && s.rotation.z == 0) return d;
    return Quat::Euler(s.rotation).Inverse() * d;
}
// Distance from p to the segment a-b.
inline float SegmentDistance(const Vec3& p, const Vec3& a, const Vec3& b) {
    const Vec3 ab = b - a, ap = p - a;
    const float l2 = Vec3::Dot(ab, ab);
    const float t = l2 > 0 ? std::clamp(Vec3::Dot(ap, ab) / l2, 0.0f, 1.0f) : 0.0f;
    return Len(ap - ab * t);
}
// Smooth minimum of two distances with blend radius k (k <= 0: the plain minimum). Inside |a - b| < k the two are mixed
// by a quadratic that meets min(a, b) with the same slope at |a - b| = k; it is never above min(a, b) and its slope is
// never steeper than the steeper of the two, so the result is still a distance bound.
inline float SmoothMin(float a, float b, float k) {
    if (!(k > 0)) return std::min(a, b);
    const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}
inline float SmoothMax(float a, float b, float k) { return -SmoothMin(-a, -b, k); }

} // namespace

float VolumeShape::Distance(const Vec3& p) const {
    switch (kind) {
        case VolumeShapeKind::Sphere: return Len(p - position) - radius;
        case VolumeShapeKind::Capsule: return SegmentDistance(p, position, end) - radius;
        case VolumeShapeKind::Box: {
            const Vec3 q = Local(*this, p);
            const float r = std::clamp(rounding, 0.0f, 0.5f * std::min(size.x, std::min(size.y, size.z)));
            const Vec3 d{std::fabs(q.x) - (0.5f * size.x - r), std::fabs(q.y) - (0.5f * size.y - r), std::fabs(q.z) - (0.5f * size.z - r)};
            const Vec3 out{std::max(d.x, 0.0f), std::max(d.y, 0.0f), std::max(d.z, 0.0f)};
            return Len(out) + std::min(std::max(d.x, std::max(d.y, d.z)), 0.0f) - r;
        }
        case VolumeShapeKind::Cylinder: {
            const Vec3 q = Local(*this, p);
            const float r = std::clamp(rounding, 0.0f, std::min(radius, 0.5f * height));
            const float dx = std::sqrt(q.x * q.x + q.z * q.z) - (radius - r), dy = std::fabs(q.y) - (0.5f * height - r);
            const float ox = std::max(dx, 0.0f), oy = std::max(dy, 0.0f);
            return std::sqrt(ox * ox + oy * oy) + std::min(std::max(dx, dy), 0.0f) - r;
        }
        case VolumeShapeKind::Cone: {
            // The hull of a sphere of `radius` at `position` and one of `radius2` at `end`, worked out in the plane of
            // the axis: across (x, from the axis) and along (y, from the first end).
            const Vec3 ab = end - position;
            const float l = Len(ab);
            const float ra = radius, rb = radius2;
            if (l <= std::fabs(ra - rb)) return ra > rb ? Len(p - position) - ra : Len(p - end) - rb;   // one ball holds the other
            const Vec3 axis = ab * (1.0f / l);
            const Vec3 ap = p - position;
            const float y = Vec3::Dot(ap, axis);
            const float x = Len(ap - axis * y);
            const float s = (ra - rb) / l, c = std::sqrt(std::max(0.0f, 1.0f - s * s));   // the side's slope
            const float along = -x * s + y * c;                                            // along the side line
            if (along < 0) return std::sqrt(x * x + y * y) - ra;
            if (along > l * c) return std::sqrt(x * x + (y - l) * (y - l)) - rb;
            return x * c + y * s - ra;
        }
        case VolumeShapeKind::Torus: {
            const Vec3 q = Local(*this, p);
            const float a = std::sqrt(q.x * q.x + q.z * q.z) - radius;
            return std::sqrt(a * a + q.y * q.y) - radius2;
        }
    }
    return 1e30f;
}

void VolumeShape::Bounds(Vec3& lo, Vec3& hi) const {
    float r = 0;
    Vec3 a = position, b = position;
    switch (kind) {
        case VolumeShapeKind::Sphere: r = radius; break;
        case VolumeShapeKind::Capsule: r = radius; b = end; break;
        case VolumeShapeKind::Cone: r = std::max(radius, radius2); b = end; break;
        case VolumeShapeKind::Box: r = 0.5f * Len(size); break;
        case VolumeShapeKind::Cylinder: r = std::sqrt(radius * radius + 0.25f * height * height); break;
        case VolumeShapeKind::Torus: r = radius + radius2; break;
    }
    lo = Vec3{std::min(a.x, b.x) - r, std::min(a.y, b.y) - r, std::min(a.z, b.z) - r};
    hi = Vec3{std::max(a.x, b.x) + r, std::max(a.y, b.y) + r, std::max(a.z, b.z) + r};
}

float VolumeDistance(const std::vector<VolumeStep>& steps, const Vec3& p) {
    float d = 1e30f;   // nothing yet: everywhere outside
    for (const VolumeStep& s : steps) {
        const float e = s.shape.Distance(p);
        switch (s.blend) {
            case VolumeBlend::Add: d = SmoothMin(d, e, s.smooth); break;
            case VolumeBlend::Subtract: d = SmoothMax(d, -e, s.smooth); break;
            case VolumeBlend::Intersect: d = SmoothMax(d, e, s.smooth); break;
        }
    }
    return d;
}

// ---- A model's distance -----------------------------------------------------------------------------------------------
struct MeshDistance::Impl {
    struct Piece {
        TriMesh tree;
        Mesh mesh;                                   // the piece, corners welded by place
        std::vector<Vec3> faceN, cornerN;            // unit facing per face; angle-weighted normal per corner
        std::unordered_map<std::uint64_t, Vec3> edgeN;   // per edge: the sum of its faces' facings
        Vec3 lo, hi;
        bool closed = true;   // every edge used once each way; an open piece takes its side from its winding number
    };
    std::vector<std::unique_ptr<Piece>> pieces;
    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
};

namespace {
inline std::uint64_t EKey(int a, int b) { return a < b ? ((std::uint64_t)(std::uint32_t)a << 32 | (std::uint32_t)b) : ((std::uint64_t)(std::uint32_t)b << 32 | (std::uint32_t)a); }
}

MeshDistance::MeshDistance(const Mesh& mesh) : impl(new Impl) {
    // Corners welded by exact place, then pieces joined by shared edges.
    std::unordered_map<std::uint64_t, int> at;
    std::vector<int> id(mesh.vertices.size());
    std::vector<Vec3> P;
    auto key = [](const Vec3& v) {
        std::uint32_t a, b, c;
        std::memcpy(&a, &v.x, 4); std::memcpy(&b, &v.y, 4); std::memcpy(&c, &v.z, 4);
        return ((std::uint64_t)a * 0x9E3779B97F4A7C15ull) ^ ((std::uint64_t)b * 0xC2B2AE3D27D4EB4Full) ^ ((std::uint64_t)c * 0x165667B19E3779F9ull);
    };
    std::unordered_map<std::uint64_t, std::vector<int>> byKey;
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const Vec3& v = mesh.vertices[i];
        auto& list = byKey[key(v)];
        int found = -1;
        for (int j : list) if (P[(std::size_t)j] == v) { found = j; break; }
        if (found < 0) { found = (int)P.size(); P.push_back(v); list.push_back(found); }
        id[i] = found;
    }
    std::vector<std::array<int, 3>> T;
    for (int t = 0; t < mesh.TriangleCount(); ++t) {
        int a = mesh.triangles[(std::size_t)t * 3], b = mesh.triangles[(std::size_t)t * 3 + 1], c = mesh.triangles[(std::size_t)t * 3 + 2];
        if (a < 0 || b < 0 || c < 0 || a >= (int)id.size() || b >= (int)id.size() || c >= (int)id.size()) continue;
        a = id[(std::size_t)a]; b = id[(std::size_t)b]; c = id[(std::size_t)c];
        if (a == b || b == c || a == c) continue;
        if (!(Len(Vec3::Cross(P[(std::size_t)b] - P[(std::size_t)a], P[(std::size_t)c] - P[(std::size_t)a])) > 0)) continue;
        T.push_back({a, b, c});
    }
    std::vector<int> root(T.size());
    std::iota(root.begin(), root.end(), 0);
    std::function<int(int)> find = [&](int x) { while (root[(std::size_t)x] != x) x = root[(std::size_t)x] = root[(std::size_t)root[(std::size_t)x]]; return x; };
    {
        std::unordered_map<std::uint64_t, int> first;
        for (std::size_t t = 0; t < T.size(); ++t)
            for (int k = 0; k < 3; ++k) {
                auto it = first.emplace(EKey(T[t][(std::size_t)k], T[t][(std::size_t)((k + 1) % 3)]), (int)t);
                if (!it.second) { const int x = find((int)t), y = find(it.first->second); if (x != y) root[(std::size_t)std::max(x, y)] = std::min(x, y); }
            }
    }
    std::unordered_map<int, int> pieceOf;
    std::vector<std::vector<int>> members;
    for (std::size_t t = 0; t < T.size(); ++t) {
        auto it = pieceOf.emplace(find((int)t), (int)members.size());
        if (it.second) members.emplace_back();
        members[(std::size_t)it.first->second].push_back((int)t);
    }
    bool any = false;
    for (const auto& list : members) {
        auto pc = std::make_unique<Impl::Piece>();
        std::unordered_map<int, int> local;
        for (int t : list) {
            for (int k = 0; k < 3; ++k) {
                const int g = T[(std::size_t)t][(std::size_t)k];
                auto it = local.emplace(g, (int)pc->mesh.vertices.size());
                if (it.second) pc->mesh.vertices.push_back(P[(std::size_t)g]);
                pc->mesh.triangles.push_back(it.first->second);
            }
        }
        const Mesh& m = pc->mesh;
        const int nt = m.TriangleCount();
        pc->faceN.resize((std::size_t)nt);
        pc->cornerN.assign(m.vertices.size(), Vec3{0, 0, 0});
        for (int t = 0; t < nt; ++t) {
            const int i0 = m.triangles[(std::size_t)t * 3], i1 = m.triangles[(std::size_t)t * 3 + 1], i2 = m.triangles[(std::size_t)t * 3 + 2];
            const Vec3 &a = m.vertices[(std::size_t)i0], &b = m.vertices[(std::size_t)i1], &c = m.vertices[(std::size_t)i2];
            Vec3 n = Vec3::Cross(b - a, c - a);
            const float l = Len(n);
            n = l > 0 ? n * (1.0f / l) : Vec3{0, 1, 0};
            pc->faceN[(std::size_t)t] = n;
            const int idx[3] = {i0, i1, i2};
            for (int k = 0; k < 3; ++k) {
                const Vec3 e1 = m.vertices[(std::size_t)idx[(k + 1) % 3]] - m.vertices[(std::size_t)idx[k]];
                const Vec3 e2 = m.vertices[(std::size_t)idx[(k + 2) % 3]] - m.vertices[(std::size_t)idx[k]];
                const float l1 = Len(e1), l2 = Len(e2);
                if (l1 > 0 && l2 > 0) pc->cornerN[(std::size_t)idx[k]] += n * std::acos(std::clamp(Vec3::Dot(e1, e2) / (l1 * l2), -1.0f, 1.0f));
                pc->edgeN[EKey(idx[k], idx[(k + 1) % 3])] += n;
            }
        }
        {
            std::unordered_map<std::uint64_t, int> dir;
            for (int t = 0; t < nt; ++t)
                for (int k = 0; k < 3; ++k) {
                    const int a = m.triangles[(std::size_t)t * 3 + (std::size_t)k], b = m.triangles[(std::size_t)t * 3 + (std::size_t)((k + 1) % 3)];
                    dir[(std::uint64_t)(std::uint32_t)a << 32 | (std::uint32_t)b] += 1;
                }
            for (const auto& kv : dir) {
                const auto r = dir.find((kv.first << 32) | (kv.first >> 32));
                if (kv.second != 1 || r == dir.end() || r->second != 1) { pc->closed = false; break; }
            }
        }
        pc->tree.Build(m);
        if (pc->tree.Empty()) continue;
        pc->lo = pc->tree.BoundsMin();
        pc->hi = pc->tree.BoundsMax();
        if (!any) { impl->lo = pc->lo; impl->hi = pc->hi; any = true; }
        impl->lo = Vec3{std::min(impl->lo.x, pc->lo.x), std::min(impl->lo.y, pc->lo.y), std::min(impl->lo.z, pc->lo.z)};
        impl->hi = Vec3{std::max(impl->hi.x, pc->hi.x), std::max(impl->hi.y, pc->hi.y), std::max(impl->hi.z, pc->hi.z)};
        impl->pieces.push_back(std::move(pc));
    }
}
MeshDistance::~MeshDistance() { delete impl; }
bool MeshDistance::Empty() const { return impl->pieces.empty(); }
void MeshDistance::Bounds(Vec3& lo, Vec3& hi) const { lo = impl->lo; hi = impl->hi; }

float MeshDistance::Signed(const Vec3& p, float limit) const {
    float best = limit;
    for (const auto& pc : impl->pieces) {
        const float bx = std::max({pc->lo.x - p.x, 0.0f, p.x - pc->hi.x}), by = std::max({pc->lo.y - p.y, 0.0f, p.y - pc->hi.y}),
                    bz = std::max({pc->lo.z - p.z, 0.0f, p.z - pc->hi.z});
        const float boxDist = std::sqrt(bx * bx + by * by + bz * bz);
        if (boxDist >= best) continue;   // outside its box and no nearer than what we have: it cannot be the least
        const float reach = boxDist > 0 ? best : 1e30f;   // inside the box the point may be deep inside: look everywhere
        int tri = -1;
        const float d = pc->tree.Nearest(reach,
            [&](const Vec3& mn, const Vec3& mx) {
                const float dx = std::max(std::max(mn.x - p.x, 0.0f), p.x - mx.x), dy = std::max(std::max(mn.y - p.y, 0.0f), p.y - mx.y),
                            dz = std::max(std::max(mn.z - p.z, 0.0f), p.z - mx.z);
                return std::sqrt(dx * dx + dy * dy + dz * dz);
            },
            [&](int i) {
                Vec3 a, b, c;
                pc->tree.Triangle(i, a, b, c);
                return Len(trimesh::ClosestPointOnTriangle(p, a, b, c) - p);
            }, tri);
        if (tri < 0) continue;
        // Which side: the normal of the nearest feature (face, edge or corner) of the nearest point.
        const int st = pc->tree.SourceTriangle(tri);
        const Mesh& m = pc->mesh;
        const int idx[3] = {m.triangles[(std::size_t)st * 3], m.triangles[(std::size_t)st * 3 + 1], m.triangles[(std::size_t)st * 3 + 2]};
        const Vec3 &a = m.vertices[(std::size_t)idx[0]], &b = m.vertices[(std::size_t)idx[1]], &c = m.vertices[(std::size_t)idx[2]];
        const Vec3 q = trimesh::ClosestPointOnTriangle(p, a, b, c);
        const Vec3 n = Vec3::Cross(b - a, c - a);
        const float n2 = Vec3::Dot(n, n);
        Vec3 N = pc->faceN[(std::size_t)st];
        if (n2 > 0) {
            const float w0 = Vec3::Dot(n, Vec3::Cross(b - q, c - q)) / n2, w1 = Vec3::Dot(n, Vec3::Cross(c - q, a - q)) / n2, w2 = 1.0f - w0 - w1;
            const float e = 1e-5f;
            const float w[3] = {w0, w1, w2};
            int zero = 0, nz = -1;
            for (int k = 0; k < 3; ++k) { if (w[k] <= e) ++zero; else nz = k; }
            if (zero == 2 && nz >= 0) N = pc->cornerN[(std::size_t)idx[nz]];                  // at a corner
            else if (zero == 1)
                for (int k = 0; k < 3; ++k)
                    if (w[k] <= e) { auto it = pc->edgeN.find(EKey(idx[(k + 1) % 3], idx[(k + 2) % 3])); if (it != pc->edgeN.end()) N = it->second; }   // on an edge
        }
        bool outside = Vec3::Dot(p - q, N) >= 0;
        if (!pc->closed && m.TriangleCount() <= 20000) {
            // An open piece (a box with its lid missing): inside is where its generalised winding number is at least a half
            // (Jacobson et al. 2013), so the hole is closed over as the surface around it suggests.
            double w = 0;
            for (int t = 0; t < m.TriangleCount(); ++t) {
                const Vec3 va = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3]] - p, vb = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 1]] - p,
                           vc = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 2]] - p;
                const double la = Len(va), lb = Len(vb), lc = Len(vc);
                const double det = Vec3::Dot(va, Vec3::Cross(vb, vc));
                const double den = la * lb * lc + Vec3::Dot(va, vb) * lc + Vec3::Dot(vb, vc) * la + Vec3::Dot(vc, va) * lb;
                w += 2.0 * std::atan2(det, den);
            }
            outside = w / (4.0 * 3.14159265358979323846) < 0.5;
        }
        const float sd = outside ? d : -d;
        best = std::min(best, sd);
    }
    return best;
}

// ---- The surface out of a volume ----------------------------------------------------------------------------------------
namespace {
constexpr int kB = 8;   // cells per block side
inline std::uint64_t CellKey(int x, int y, int z) { return ((std::uint64_t)(std::uint32_t)(x + 1) << 42) | ((std::uint64_t)(std::uint32_t)(y + 1) << 21) | (std::uint64_t)(std::uint32_t)(z + 1); }

// The point where the planes n.x = n.p meet best, pulled toward `mass` along the directions the planes do not fix
// (the 3x3 normal equations solved by their eigenvectors, small eigenvalues dropped: Ju et al. 2002, section 2.3).
Vec3 SolvePlanes(const std::vector<Vec3>& pts, const std::vector<Vec3>& nrm, const Vec3& mass) {
    double A[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}}, b[3] = {0, 0, 0};
    for (std::size_t i = 0; i < pts.size(); ++i) {
        const double n[3] = {nrm[i].x, nrm[i].y, nrm[i].z};
        const double d = n[0] * (pts[i].x - mass.x) + n[1] * (pts[i].y - mass.y) + n[2] * (pts[i].z - mass.z);
        for (int r = 0; r < 3; ++r) { b[r] += n[r] * d; for (int c = 0; c < 3; ++c) A[r][c] += n[r] * n[c]; }
    }
    // Jacobi eigenvalue rotations on the symmetric A.
    double V[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int sweep = 0; sweep < 12; ++sweep) {
        double off = std::fabs(A[0][1]) + std::fabs(A[0][2]) + std::fabs(A[1][2]);
        if (off < 1e-14) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::fabs(A[p][q]) < 1e-18) continue;
                const double theta = 0.5 * (A[q][q] - A[p][p]) / A[p][q];
                const double t = (theta >= 0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
                for (int k = 0; k < 3; ++k) {   // A = J^T A J
                    const double akp = A[k][p], akq = A[k][q];
                    A[k][p] = c * akp - s * akq; A[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = A[p][k], aqk = A[q][k];
                    A[p][k] = c * apk - s * aqk; A[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = V[k][p], vkq = V[k][q];
                    V[k][p] = c * vkp - s * vkq; V[k][q] = s * vkp + c * vkq;
                }
            }
    }
    const double big = std::max({std::fabs(A[0][0]), std::fabs(A[1][1]), std::fabs(A[2][2])});
    double x[3] = {0, 0, 0};
    for (int e = 0; e < 3; ++e) {
        const double lam = A[e][e];
        if (!(std::fabs(lam) > 0.08 * big) || big <= 0) continue;   // a direction the planes do not pin down
        double proj = 0;
        for (int k = 0; k < 3; ++k) proj += V[k][e] * b[k];
        for (int k = 0; k < 3; ++k) x[k] += V[k][e] * proj / lam;
    }
    return Vec3{(float)(mass.x + x[0]), (float)(mass.y + x[1]), (float)(mass.z + x[2])};
}
} // namespace

Mesh VolumeSurface(const std::function<float(const Vec3&)>& distance, const Vec3& loIn, const Vec3& hiIn, const VolumeOptions& opt, VolumeReport* report) {
    VolumeReport rep;
    const auto t0 = std::chrono::steady_clock::now();
    Mesh out;
    float cell = opt.cell > 0 ? opt.cell : 0.02f;
    const Vec3 ext = hiIn - loIn;
    const float longest = std::max(ext.x, std::max(ext.y, ext.z)) + 4 * cell;
    const int maxCells = std::clamp(opt.maxCells, 8, 2048);
    if (longest / cell > (float)maxCells) cell = longest / (float)maxCells;
    rep.cell = cell;
    // The grid starts an odd share of a cell off, so faces at round numbers (a box of size 0.6) do not lie exactly on
    // grid planes, where every sample would be exactly on the surface.
    const float shift = 2.3712f * cell;
    const Vec3 lo = loIn - Vec3{shift, shift, shift};
    const int nx = (int)std::ceil((ext.x + 5 * cell) / cell) + 1, ny = (int)std::ceil((ext.y + 5 * cell) / cell) + 1, nz = (int)std::ceil((ext.z + 5 * cell) / cell) + 1;
    const int bx = (nx + kB - 1) / kB, by = (ny + kB - 1) / kB, bz = (nz + kB - 1) / kB;
    const float level = opt.level;
    auto f = [&](const Vec3& p) { return distance(p) - level; };
    auto at = [&](int i, int j, int k) { return Vec3{lo.x + (float)i * cell, lo.y + (float)j * cell, lo.z + (float)k * cell}; };
    // Blocks near the surface.
    struct Block { int x, y, z; std::vector<float> v; };
    std::vector<Block> blocks;
    std::unordered_map<std::uint64_t, int> blockAt;
    const float halfDiag = 0.5f * std::sqrt(3.0f) * (float)kB * cell;
    for (int k = 0; k < bz; ++k)
        for (int j = 0; j < by; ++j)
            for (int i = 0; i < bx; ++i) {
                const Vec3 mid = at(i * kB, j * kB, k * kB) + Vec3{0.5f * kB * cell, 0.5f * kB * cell, 0.5f * kB * cell};
                if (std::fabs(f(mid)) > halfDiag + cell) continue;
                Block b{i, j, k, std::vector<float>((std::size_t)(kB + 1) * (kB + 1) * (kB + 1))};
                for (int z = 0; z <= kB; ++z)
                    for (int y = 0; y <= kB; ++y)
                        for (int x = 0; x <= kB; ++x) b.v[(std::size_t)((z * (kB + 1) + y) * (kB + 1) + x)] = f(at(i * kB + x, j * kB + y, k * kB + z));
                blockAt.emplace(CellKey(i, j, k), (int)blocks.size());
                blocks.push_back(std::move(b));
            }
    rep.blocks = (int)blocks.size();
    // Corners of the result: one per separate piece of surface in each cell the surface passes through. The crossed
    // edges of a cell are joined into pieces across the cell's six sides: on a side with two crossed edges they are one
    // piece; on a side with four (a saddle) the side's middle value says which corners are joined (the same answer for
    // both cells that share the side), as in G. M. Nielson, "Dual Marching Cubes" (IEEE Visualization 2004). So a cell
    // that two sheets pass through gets two corners, and the result has no edge shared by more than two faces.
    static const int corner[8][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}};
    static const int edge[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    int edgeOf[8][8];
    for (auto& row : edgeOf) for (int& e : row) e = -1;
    for (int e = 0; e < 12; ++e) { edgeOf[edge[e][0]][edge[e][1]] = e; edgeOf[edge[e][1]][edge[e][0]] = e; }
    int sideCorners[6][4];
    for (int a = 0, n = 0; a < 3; ++a)
        for (int sd = 0; sd < 2; ++sd, ++n) {
            const int u = (a + 1) % 3, w = (a + 2) % 3;
            const int uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
            for (int q = 0; q < 4; ++q) sideCorners[n][q] = (sd << a) | (uv[q][0] << u) | (uv[q][1] << w);
        }
    struct CellCorners { std::array<int, 12> v; };
    std::unordered_map<std::uint64_t, CellCorners> cellVertex;
    const float h = 1e-3f * cell;
    auto gradient = [&](const Vec3& p) {   // four samples on a tetrahedron around p
        const float a = f(p + Vec3{h, -h, -h}), b = f(p + Vec3{-h, -h, h}), c = f(p + Vec3{-h, h, -h}), d = f(p + Vec3{h, h, h});
        Vec3 g{a - b - c + d, -a - b + c + d, -a + b - c + d};
        const float l = Len(g);
        return l > 0 ? g * (1.0f / l) : Vec3{0, 0, 0};
    };
    std::vector<Vec3> pts, nrm;
    for (const Block& b : blocks) {
        auto val = [&](int x, int y, int z) { return b.v[(std::size_t)((z * (kB + 1) + y) * (kB + 1) + x)]; };
        for (int z = 0; z < kB; ++z)
            for (int y = 0; y < kB; ++y)
                for (int x = 0; x < kB; ++x) {
                    float cv[8];
                    int inside = 0;
                    for (int c = 0; c < 8; ++c) { cv[c] = val(x + corner[c][0], y + corner[c][1], z + corner[c][2]); inside += cv[c] < 0; }
                    if (inside == 0 || inside == 8) continue;
                    const int gx = b.x * kB + x, gy = b.y * kB + y, gz = b.z * kB + z;
                    // Pieces of surface in this cell: crossed edges joined across the sides.
                    int piece[12];
                    for (int e = 0; e < 12; ++e) piece[e] = e;
                    auto findP = [&](int e) { while (piece[e] != e) e = piece[e] = piece[piece[e]]; return e; };
                    auto join = [&](int e1, int e2) { const int r1 = findP(e1), r2 = findP(e2); if (r1 != r2) piece[std::max(r1, r2)] = std::min(r1, r2); };
                    for (const auto& sc : sideCorners) {
                        int crossed[4], n = 0;
                        for (int q = 0; q < 4; ++q) if ((cv[sc[q]] < 0) != (cv[sc[(q + 1) % 4]] < 0)) crossed[n++] = q;
                        if (n == 2) join(edgeOf[sc[crossed[0]]][sc[(crossed[0] + 1) % 4]], edgeOf[sc[crossed[1]]][sc[(crossed[1] + 1) % 4]]);
                        else if (n == 4) {
                            const bool middleInside = (cv[sc[0]] + cv[sc[1]] + cv[sc[2]] + cv[sc[3]]) < 0;
                            for (int q = 0; q < 4; ++q) {
                                // The corners on the side's minority (outside when the middle is inside) stand alone: the
                                // two crossed edges at each of them are one piece.
                                if ((cv[sc[q]] < 0) == middleInside) continue;
                                join(edgeOf[sc[(q + 3) % 4]][sc[q]], edgeOf[sc[q]][sc[(q + 1) % 4]]);
                            }
                        }
                    }
                    CellCorners cc;
                    cc.v.fill(-1);
                    int pieces = 0;
                    for (int e = 0; e < 12; ++e) if ((cv[edge[e][0]] < 0) != (cv[edge[e][1]] < 0) && findP(e) == e) ++pieces;
                    for (int root = 0; root < 12; ++root) {
                        pts.clear(); nrm.clear();
                        Vec3 mass{0, 0, 0};
                        for (int e = 0; e < 12; ++e) {
                            const float va = cv[edge[e][0]], vb = cv[edge[e][1]];
                            if ((va < 0) == (vb < 0) || findP(e) != root) continue;
                            const Vec3 pa = at(gx + corner[edge[e][0]][0], gy + corner[edge[e][0]][1], gz + corner[edge[e][0]][2]);
                            const Vec3 pb = at(gx + corner[edge[e][1]][0], gy + corner[edge[e][1]][1], gz + corner[edge[e][1]][2]);
                            float t = va / (va - vb);
                            if (opt.sharp) {
                                // The distance bends where two faces meet, so the straight line between the two samples
                                // can miss the crossing: find it on the edge (false position, Illinois rule).
                                float t0 = 0, t1 = 1, f0 = va, f1 = vb;
                                int keep = 0;
                                for (int it = 0; it < 10; ++it) {
                                    const float tm = t0 - f0 * (t1 - t0) / (f1 - f0);
                                    const float fm = f(pa + (pb - pa) * tm);
                                    if (std::fabs(fm) <= 1e-7f * cell) { t0 = t1 = tm; break; }
                                    if ((fm < 0) == (f0 < 0)) { t0 = tm; f0 = fm; if (keep == -1) f1 *= 0.5f; keep = -1; }
                                    else { t1 = tm; f1 = fm; if (keep == 1) f0 *= 0.5f; keep = 1; }
                                }
                                t = std::clamp(t0 - f0 * (t1 - t0) / ((f1 - f0) != 0 ? (f1 - f0) : 1.0f), 0.0f, 1.0f);
                                if (t0 == t1) t = t0;
                            }
                            const Vec3 p = pa + (pb - pa) * t;
                            pts.push_back(p);
                            mass += p;
                        }
                        if (pts.empty()) continue;
                        mass = mass * (1.0f / (float)pts.size());
                        Vec3 v = mass;
                        if (opt.sharp && pieces == 1) {   // (a cell with two pieces keeps each at its crossings' middle)
                            for (const Vec3& p : pts) nrm.push_back(gradient(p));
                            v = SolvePlanes(pts, nrm, mass);
                            const float in = 1e-3f * cell;   // kept inside its own cell, never on a corner it shares
                            const Vec3 c0 = at(gx, gy, gz) + Vec3{in, in, in}, c1 = at(gx + 1, gy + 1, gz + 1) - Vec3{in, in, in};
                            v = Vec3{std::clamp(v.x, c0.x, c1.x), std::clamp(v.y, c0.y, c1.y), std::clamp(v.z, c0.z, c1.z)};
                        }
                        const int id = (int)out.vertices.size();
                        out.vertices.push_back(v);
                        for (int e = 0; e < 12; ++e)
                            if ((cv[edge[e][0]] < 0) != (cv[edge[e][1]] < 0) && findP(e) == root) cc.v[(std::size_t)e] = id;
                    }
                    cellVertex.emplace(CellKey(gx, gy, gz), cc);
                }
    }
    rep.surfaceCells = (int)cellVertex.size();
    // One four-sided face across each grid edge the surface crosses (each edge once: from its low corner's block).
    for (const Block& b : blocks) {
        auto val = [&](int x, int y, int z) { return b.v[(std::size_t)((z * (kB + 1) + y) * (kB + 1) + x)]; };
        for (int z = 0; z < kB; ++z)
            for (int y = 0; y < kB; ++y)
                for (int x = 0; x < kB; ++x) {
                    const int g[3] = {b.x * kB + x, b.y * kB + y, b.z * kB + z};
                    const float v0 = val(x, y, z);
                    for (int a = 0; a < 3; ++a) {
                        const float v1 = a == 0 ? val(x + 1, y, z) : a == 1 ? val(x, y + 1, z) : val(x, y, z + 1);
                        if ((v0 < 0) == (v1 < 0)) continue;
                        const int u = (a + 1) % 3, w = (a + 2) % 3;
                        int ids[4];
                        bool ok = true;
                        const int off[4][2] = {{-1, -1}, {0, -1}, {0, 0}, {-1, 0}};
                        for (int q = 0; q < 4 && ok; ++q) {
                            int c[3] = {g[0], g[1], g[2]};
                            c[u] += off[q][0];
                            c[w] += off[q][1];
                            auto it = cellVertex.find(CellKey(c[0], c[1], c[2]));
                            if (it == cellVertex.end()) { ok = false; break; }
                            // This grid edge, as one of that cell's twelve.
                            int lc[3] = {g[0] - c[0], g[1] - c[1], g[2] - c[2]};
                            const int from = lc[0] | (lc[1] << 1) | (lc[2] << 2);
                            const int e = edgeOf[from][from | (1 << a)];
                            ids[q] = e >= 0 ? it->second.v[(std::size_t)e] : -1;
                            if (ids[q] < 0) ok = false;
                        }
                        if (!ok) continue;
                        if (!(v0 < 0)) { std::swap(ids[1], ids[3]); }   // inside at the far end: face the other way
                        // Split along the shorter diagonal.
                        const Vec3 &p0 = out.vertices[(std::size_t)ids[0]], &p1 = out.vertices[(std::size_t)ids[1]], &p2 = out.vertices[(std::size_t)ids[2]], &p3 = out.vertices[(std::size_t)ids[3]];
                        const int poly = out.TriangleCount() / 2;
                        if ((p2 - p0).SqrMagnitude() <= (p3 - p1).SqrMagnitude()) {
                            for (int t : {ids[0], ids[1], ids[2], ids[0], ids[2], ids[3]}) out.triangles.push_back(t);
                        } else {
                            for (int t : {ids[0], ids[1], ids[3], ids[1], ids[2], ids[3]}) out.triangles.push_back(t);
                        }
                        out.polyFace.push_back(poly);
                        out.polyFace.push_back(poly);
                    }
                }
    }
    if (out.triangles.empty()) { out = Mesh{}; rep.note = "The volume has no surface inside its box."; }
    else {
        if (opt.sharp) out.ComputeAutoSmoothNormals(40.0f);
        else out.ComputeSmoothNormals();
        rep.ok = true;
    }
    rep.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (report) *report = rep;
    return out;
}

Mesh BuildVolume(const std::vector<VolumeStep>& steps, const VolumeOptions& options, VolumeReport* report) {
    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
    bool any = false;
    float blend = 0;
    for (const VolumeStep& s : steps) {
        blend = std::max(blend, s.smooth);
        if (s.blend != VolumeBlend::Add) continue;
        Vec3 a, b;
        s.shape.Bounds(a, b);
        if (!any) { lo = a; hi = b; any = true; }
        lo = Vec3{std::min(lo.x, a.x), std::min(lo.y, a.y), std::min(lo.z, a.z)};
        hi = Vec3{std::max(hi.x, b.x), std::max(hi.y, b.y), std::max(hi.z, b.z)};
    }
    if (!any) { if (report) { *report = VolumeReport{}; report->note = "Nothing is added: the first shape must add."; } return Mesh{}; }
    const float pad = blend + std::max(0.0f, options.level);
    lo = lo - Vec3{pad, pad, pad};
    hi = hi + Vec3{pad, pad, pad};
    return VolumeSurface([&](const Vec3& p) { return VolumeDistance(steps, p); }, lo, hi, options, report);
}

Mesh OffsetMesh(const Mesh& mesh, float distance, const VolumeOptions& options, VolumeReport* report) {
    MeshDistance md(mesh);
    if (md.Empty()) { if (report) { *report = VolumeReport{}; report->note = "The model has no faces."; } return Mesh{}; }
    Vec3 lo, hi;
    md.Bounds(lo, hi);
    const float grow = std::max(0.0f, distance);
    lo = lo - Vec3{grow, grow, grow};
    hi = hi + Vec3{grow, grow, grow};
    VolumeOptions o = options;
    o.level = distance;
    const Vec3 ext = hi - lo;
    const float reachCap = 2.0f * std::max(ext.x, std::max(ext.y, ext.z)) + std::fabs(distance) + 1.0f;
    return VolumeSurface([&](const Vec3& p) { return md.Signed(p, reachCap); }, lo, hi, o, report);
}

Mesh RemeshByVolume(const Mesh& mesh, const VolumeOptions& options, VolumeReport* report) {
    VolumeOptions o = options;
    return OffsetMesh(mesh, options.level, o, report);
}

Mesh HollowSolid(const Mesh& mesh, const HollowOptions& options, HollowReport* report) {
    HollowReport rep;
    const auto t0 = std::chrono::steady_clock::now();
    auto finish = [&](Mesh m) { rep.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); if (report) *report = rep; return m; };
    if (!mesh.Topology().Closed()) { rep.note = "Only a closed solid can be made hollow (the model has open or shared edges; repair it first)."; return finish(mesh); }
    const float t = options.thickness;
    if (!(t > 0)) { rep.note = "The wall must be thicker than 0."; return finish(mesh); }
    Vec3 lo, hi;
    mesh.Bounds(lo, hi);
    const Vec3 ext = hi - lo;
    const float longest = std::max(ext.x, std::max(ext.y, ext.z));
    VolumeOptions vo;
    vo.cell = options.cell > 0 ? options.cell : std::max(t / 3.0f, longest / 256.0f);
    vo.maxCells = 384;
    vo.sharp = true;
    VolumeReport vr;
    Mesh inner = OffsetMesh(mesh, -t, vo, &vr);
    if (inner.triangles.empty()) { rep.note = "The solid is thinner than two walls everywhere: there is no room for a hollow."; return finish(mesh); }
    inner.FlipWinding();
    inner.SetWholePart("hollow");
    auto volume = [](const Mesh& m) {
        double v = 0;
        for (std::size_t i = 0; i + 2 < m.triangles.size(); i += 3)
            v += (double)Vec3::Dot(m.vertices[(std::size_t)m.triangles[i]], Vec3::Cross(m.vertices[(std::size_t)m.triangles[i + 1]], m.vertices[(std::size_t)m.triangles[i + 2]])) / 6.0;
        return v;
    };
    rep.outerVolume = volume(mesh);
    rep.innerVolume = -volume(inner);
    // The wall, measured: each inner corner's distance to the outer surface.
    {
        MeshDistance outer(mesh);
        double sum = 0;
        float least = 1e30f;
        for (const Vec3& v : inner.vertices) {
            const float d = std::fabs(outer.Signed(v, 10.0f * t + longest));
            sum += d;
            least = std::min(least, d);
        }
        rep.minWall = inner.vertices.empty() ? 0.0f : least;
        rep.meanWall = inner.vertices.empty() ? 0.0f : (float)(sum / (double)inner.vertices.size());
    }
    Mesh out = mesh;
    if (out.HasCornerUVs()) out = out.SplitCornerUVs();
    out.Combine(inner);
    // Drain holes: straight up through the bottom wall into the hollow, near the hollow's lowest point.
    const int holes = std::clamp(options.drainHoles, 0, 2);
    if (holes > 0) {
        Vec3 ilo, ihi;
        inner.Bounds(ilo, ihi);
        const float r = options.drainRadius > 0 ? options.drainRadius : t;
        float lowestY = ihi.y;
        Vec3 lowest = (ilo + ihi) * 0.5f;
        for (const Vec3& v : inner.vertices) if (v.y < lowestY) { lowestY = v.y; lowest = v; }
        for (int k = 0; k < holes; ++k) {
            Vec3 at = lowest;
            if (holes == 2) at.x = ilo.x + (ihi.x - ilo.x) * (k == 0 ? 0.3f : 0.7f), at.z = 0.5f * (ilo.z + ihi.z);
            const float bottom = lo.y - t, top = lowestY + std::max(t, 0.25f * (ihi.y - ilo.y));
            Mesh cyl = Mesh::Cylinder(r, top - bottom, 16);
            for (Vec3& v : cyl.vertices) v += Vec3{at.x, 0.5f * (top + bottom), at.z};
            cyl.SetWholePart("drain_hole");
            BooleanReport br;
            Mesh cut = BooleanMeshes(out, cyl, Mesh::BoolOp::Difference, BooleanOptions(), &br);
            if (!cut.triangles.empty() && br.crossingPairs > 0) { out = std::move(cut); ++rep.drainHoles; }
        }
    }
    rep.ok = true;
    if (vr.note.size()) rep.note = vr.note;
    return finish(out);
}

} // namespace okay::modeling
