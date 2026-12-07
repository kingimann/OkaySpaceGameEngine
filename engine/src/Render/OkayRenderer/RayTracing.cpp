// OkayRenderer's ray tracing, the CPU side (okay/Render/OkayRenderer/RayTracing.hpp; docs/rendering/okay_renderer.md,
// "Ray tracing"). Written from the papers named in the header; our own code.
#include "okay/Render/OkayRenderer/RayTracing.hpp"
#include "okay/Physics/TriMesh.hpp"
#include "okay/Render/Mesh.hpp"
#include "okay/Render/MeshHash.hpp"
#include "okay/Math/Bounds.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace okay {
namespace okr {

namespace {

inline float Ax(const Vec3& v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }
inline bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline float HalfArea(const Vec3& mn, const Vec3& mx) {
    const Vec3 e = mx - mn;
    return e.x < 0.0f ? 0.0f : e.x * e.y + e.y * e.z + e.z * e.x;
}
inline void Push4(std::vector<float>& o, float x, float y, float z, float w) {
    o.push_back(x); o.push_back(y); o.push_back(z); o.push_back(w);
}

// The tree of `t` depth first, from node `n`: two records per node (min, escape or first triangle; max, triangle count),
// records counted from the tree's start; a leaf's first triangle is its index in the tree's triangle order (made absolute
// when packed).
void Flatten(const TriMesh& t, int n, std::vector<float>& out) {
    Vec3 mn, mx;
    int first = 0, count = 0;
    t.NodeAt(n, mn, mx, first, count);
    const std::size_t at = out.size();
    Push4(out, mn.x, mn.y, mn.z, (float)first);
    Push4(out, mx.x, mx.y, mx.z, (float)count);
    if (count > 0) return;
    Flatten(t, first, out);
    Flatten(t, first + 1, out);
    out[at + 3] = (float)(out.size() / 4);   // the escape: the record after this node's whole subtree
}

} // namespace

RayScene::RayScene() = default;
RayScene::~RayScene() = default;

void RayScene::Begin() {
    ++m_frame;
    m_prevInst.swap(m_inst);
    m_inst.clear();
    m_built = 0;
}

std::uint64_t RayScene::KeyFor(const Mesh& mesh) {
    Link& l = m_links[&mesh];
    const std::uint64_t sample = meshhash::MeshSample(mesh);
    const bool same = l.key != 0 && l.vp == mesh.vertices.data() && l.vn == mesh.vertices.size() &&
                      l.tp == mesh.triangles.data() && l.tn == mesh.triangles.size() && l.sample == sample;
    if (!same) {
        // Only what the rays see: the positions and the triangles (colours and uvs do not change a tree).
        std::uint64_t h = meshhash::kSeed;
        if (!mesh.vertices.empty()) h = meshhash::Bytes(mesh.vertices.data(), mesh.vertices.size() * sizeof(mesh.vertices[0]), h);
        if (!mesh.triangles.empty()) h = meshhash::Bytes(mesh.triangles.data(), mesh.triangles.size() * sizeof(mesh.triangles[0]), h);
        l.vp = mesh.vertices.data(); l.vn = mesh.vertices.size();
        l.tp = mesh.triangles.data(); l.tn = mesh.triangles.size();
        l.sample = sample;
        l.key = h | 1u;
    }
    l.lastUse = m_frame;
    return l.key;
}

void RayScene::Add(const Mesh& mesh, const Mat4& model, const Vec3& albedo, std::uint32_t flags) {
    if (mesh.vertices.empty() || mesh.triangles.size() < 3) return;
    const std::uint64_t key = KeyFor(mesh);
    auto it = m_blas.find(key);
    if (it == m_blas.end()) {
        Blas b;
        b.tree = std::make_unique<TriMesh>();
        b.tree->Build(mesh);
        if (!b.tree->Empty()) {
            Flatten(*b.tree, 0, b.nodes);
            b.triangles = (std::uint32_t)b.tree->TriangleCount();
            b.mn = b.tree->BoundsMin(); b.mx = b.tree->BoundsMax();
        }
        it = m_blas.emplace(key, std::move(b)).first;
        m_bottomDirty = true;
        ++m_built;
    }
    Blas& b = it->second;
    b.lastUse = m_frame;
    if (b.triangles == 0) return;
    Instance in;
    in.key = key;
    in.model = model;
    in.worldToLocal = model.Inverse();
    for (float v : in.worldToLocal.m) if (!std::isfinite(v)) return;   // a zero scale: nothing to hit
    in.albedo = albedo;
    in.flags = flags;
    const Bounds wb = Bounds::FromMinMax(b.mn, b.mx).Transform(model);
    in.mn = wb.Min(); in.mx = wb.Max();
    if (!Finite(in.mn) || !Finite(in.mx)) return;
    m_inst.push_back(in);
}

void RayScene::PackBottom() {
    std::vector<std::uint64_t> keys;
    keys.reserve(m_blas.size());
    for (const auto& kv : m_blas) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());   // the same layout for the same meshes, whatever the map's order
    m_data.clear();
    for (std::uint64_t k : keys) {
        Blas& b = m_blas[k];
        const std::uint32_t root = (std::uint32_t)(m_data.size() / 4);
        const std::uint32_t nodeRecords = (std::uint32_t)(b.nodes.size() / 4);
        b.root = root;
        b.end = root + nodeRecords;
        const std::uint32_t triBase = b.end;
        for (std::size_t r = 0; r < b.nodes.size(); r += 8) {
            const bool leaf = b.nodes[r + 7] > 0.5f;
            Push4(m_data, b.nodes[r], b.nodes[r + 1], b.nodes[r + 2],
                  leaf ? (float)(triBase + kTriangleRecords * (std::uint32_t)b.nodes[r + 3]) : (float)root + b.nodes[r + 3]);
            Push4(m_data, b.nodes[r + 4], b.nodes[r + 5], b.nodes[r + 6], b.nodes[r + 7]);
        }
        for (std::uint32_t t = 0; t < b.triangles; ++t) {
            Vec3 p[3];
            b.tree->Triangle((int)t, p[0], p[1], p[2]);
            for (const Vec3& q : p) Push4(m_data, q.x, q.y, q.z, 0.0f);
        }
    }
    m_bottomRecords = (std::uint32_t)(m_data.size() / 4);
}

// The top-level tree over instances idx[lo, hi), written depth first into m_top (this range's root first). Returns the
// nodes written.
int RayScene::BuildTopRange(std::vector<int>& idx, int lo, int hi) {
    const std::size_t at = m_top.size();
    Vec3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f}, cmn = mn, cmx = mx;
    for (int k = lo; k < hi; ++k) {
        const Instance& in = m_inst[(std::size_t)idx[(std::size_t)k]];
        mn = Vec3::Min(mn, in.mn); mx = Vec3::Max(mx, in.mx);
        const Vec3 c = (in.mn + in.mx) * 0.5f;
        cmn = Vec3::Min(cmn, c); cmx = Vec3::Max(cmx, c);
    }
    if (hi - lo == 1) {   // a leaf: one instance, its records after the tree (m_instBase is set before the build)
        Push4(m_top, mn.x, mn.y, mn.z, (float)(m_instBase + kInstanceRecords * (std::uint32_t)idx[(std::size_t)lo]));
        Push4(m_top, mx.x, mx.y, mx.z, 1.0f);
        return 1;
    }
    Push4(m_top, mn.x, mn.y, mn.z, 0.0f);
    Push4(m_top, mx.x, mx.y, mx.z, 0.0f);
    // Surface area heuristic over 12 bins of the centroids per axis: the split whose two halves' areas times their
    // counts is smallest (MacDonald and Booth's cost; the traversal and intersection constants are the same for every
    // split here, so they drop out of the comparison).
    constexpr int kBins = 12;
    int bestAxis = -1, bestSplit = 0;
    float bestCost = 1e38f;
    for (int a = 0; a < 3; ++a) {
        const float lo0 = Ax(cmn, a), ext = Ax(cmx, a) - lo0;
        if (!(ext > 1e-12f)) continue;
        int cnt[kBins] = {};
        Vec3 bmn[kBins], bmx[kBins];
        for (int b = 0; b < kBins; ++b) { bmn[b] = Vec3{1e30f, 1e30f, 1e30f}; bmx[b] = Vec3{-1e30f, -1e30f, -1e30f}; }
        for (int k = lo; k < hi; ++k) {
            const Instance& in = m_inst[(std::size_t)idx[(std::size_t)k]];
            const float c = Ax((in.mn + in.mx) * 0.5f, a);
            const int b = std::min(kBins - 1, (int)((c - lo0) / ext * kBins));
            ++cnt[b];
            bmn[b] = Vec3::Min(bmn[b], in.mn); bmx[b] = Vec3::Max(bmx[b], in.mx);
        }
        float rightArea[kBins];
        int rightCount[kBins];
        Vec3 rmn{1e30f, 1e30f, 1e30f}, rmx{-1e30f, -1e30f, -1e30f};
        int rc = 0;
        for (int b = kBins - 1; b > 0; --b) {
            rc += cnt[b];
            if (cnt[b]) { rmn = Vec3::Min(rmn, bmn[b]); rmx = Vec3::Max(rmx, bmx[b]); }
            rightArea[b] = rc ? HalfArea(rmn, rmx) : 0.0f;
            rightCount[b] = rc;
        }
        Vec3 lmn{1e30f, 1e30f, 1e30f}, lmx{-1e30f, -1e30f, -1e30f};
        int lc = 0;
        for (int b = 0; b + 1 < kBins; ++b) {   // split between bin b and b + 1
            lc += cnt[b];
            if (cnt[b]) { lmn = Vec3::Min(lmn, bmn[b]); lmx = Vec3::Max(lmx, bmx[b]); }
            if (lc == 0 || rightCount[b + 1] == 0) continue;
            const float cost = HalfArea(lmn, lmx) * (float)lc + rightArea[b + 1] * (float)rightCount[b + 1];
            if (cost < bestCost) { bestCost = cost; bestAxis = a; bestSplit = b + 1; }
        }
    }
    int mid = lo + (hi - lo) / 2;
    if (bestAxis >= 0) {
        const float lo0 = Ax(cmn, bestAxis), ext = Ax(cmx, bestAxis) - lo0;
        int* p = std::partition(idx.data() + lo, idx.data() + hi, [&](int i) {
            const Instance& in = m_inst[(std::size_t)i];
            const float c = Ax((in.mn + in.mx) * 0.5f, bestAxis);
            return std::min(kBins - 1, (int)((c - lo0) / ext * kBins)) < bestSplit;
        });
        mid = (int)(p - idx.data());
        if (mid <= lo || mid >= hi) mid = lo + (hi - lo) / 2;
    }
    // (every centroid in one place, or a split that left a side empty: halves by their order, which still ends)
    const int nl = BuildTopRange(idx, lo, mid);
    const int nr = BuildTopRange(idx, mid, hi);
    m_top[at + 3] = (float)(m_topRoot + (std::uint32_t)(m_top.size() / 4));   // the escape
    return 1 + nl + nr;
}

void RayScene::BuildTop() {
    m_data.resize((std::size_t)m_bottomRecords * 4);
    m_topRoot = m_bottomRecords;
    const std::uint32_t n = (std::uint32_t)m_inst.size();
    m_topEnd = m_topRoot + kNodeRecords * (2 * n - 1);
    m_instBase = m_topEnd;
    m_top.clear();
    m_top.reserve((std::size_t)(2 * n) * 8);
    std::vector<int> idx(n);
    for (std::uint32_t i = 0; i < n; ++i) idx[i] = (int)i;
    BuildTopRange(idx, 0, (int)n);
    m_data.insert(m_data.end(), m_top.begin(), m_top.end());
    for (std::uint32_t i = 0; i < n; ++i) {
        const Instance& in = m_inst[i];
        const Blas& b = m_blas[in.key];
        const float* w = in.worldToLocal.m;   // column-major: row r is (m[r], m[4 + r], m[8 + r], m[12 + r])
        for (int r = 0; r < 3; ++r) Push4(m_data, w[r], w[4 + r], w[8 + r], w[12 + r]);
        Push4(m_data, (float)b.root, (float)b.end, (float)in.flags, (float)i);
        Push4(m_data, in.albedo.x, in.albedo.y, in.albedo.z, 0.0f);
    }
}

bool RayScene::Commit(std::uint64_t triangleBudget) {
    m_topRebuilt = false;
    m_dirtyFirst = m_dirtyCount = 0;
    // Trees not used for a while go (and the links of meshes not seen).
    for (auto it = m_blas.begin(); it != m_blas.end();) {
        if (m_frame - it->second.lastUse > kKeepFrames) { it = m_blas.erase(it); m_bottomDirty = true; }
        else ++it;
    }
    for (auto it = m_links.begin(); it != m_links.end();) {
        if (m_frame - it->second.lastUse > kKeepFrames) it = m_links.erase(it);
        else ++it;
    }
    m_triangles = 0;
    for (const auto& kv : m_blas) m_triangles += kv.second.triangles;
    if (m_inst.empty() || m_triangles > triangleBudget) { m_valid = false; return false; }
    bool topChanged = !m_valid || m_bottomDirty || m_inst.size() != m_prevInst.size();
    for (std::size_t i = 0; !topChanged && i < m_inst.size(); ++i) {
        const Instance& a = m_inst[i];
        const Instance& b = m_prevInst[i];
        topChanged = a.key != b.key || a.flags != b.flags || std::memcmp(a.model.m, b.model.m, sizeof a.model.m) != 0 ||
                     a.albedo.x != b.albedo.x || a.albedo.y != b.albedo.y || a.albedo.z != b.albedo.z;
    }
    const bool bottom = m_bottomDirty;
    if (bottom) { PackBottom(); m_bottomDirty = false; }
    if (topChanged) {
        BuildTop();
        m_topRebuilt = true;
        m_dirtyFirst = bottom ? 0u : m_bottomRecords;
        m_dirtyCount = Records() - m_dirtyFirst;
    }
    m_valid = true;
    return true;
}

bool RayScene::Trace(const Vec3& ow, const Vec3& dw, float tMax, bool anyHit, RayHit& hit, std::uint32_t needFlags,
                     int maxSteps, int* stepsOut) const {
    if (!m_valid) return false;
    const float* D = m_data.data();
    auto rec = [&](std::uint32_t r) { return &D[(std::size_t)r * 4]; };
    std::uint32_t node = m_topRoot, end = m_topEnd, resume = 0, inst = 0;
    bool inBottom = false, found = false;
    Vec3 o = ow, d = dw;
    float best = tMax;
    int steps = 0;
    for (;;) {
        if (maxSteps > 0 && steps >= maxSteps) break;
        ++steps;
        if (node >= end) {
            if (!inBottom) break;
            inBottom = false; node = resume; end = m_topEnd; o = ow; d = dw;   // back to the top level
            continue;
        }
        const float* A = rec(node);
        const float* B = rec(node + 1);
        const bool leaf = B[3] > 0.5f;
        float te = 0.0f;
        if (!trimesh::RayBox(o, d, Vec3{A[0], A[1], A[2]}, Vec3{B[0], B[1], B[2]}, best, te)) {
            node = leaf ? node + kNodeRecords : (std::uint32_t)A[3];
            continue;
        }
        if (!leaf) { node += kNodeRecords; continue; }
        if (!inBottom) {   // an instance: into its own space and its mesh's tree
            const std::uint32_t ir = (std::uint32_t)A[3];
            const float* R0 = rec(ir); const float* R1 = rec(ir + 1); const float* R2 = rec(ir + 2); const float* I = rec(ir + 3);
            node += kNodeRecords;
            if (needFlags && ((std::uint32_t)I[2] & needFlags) != needFlags) continue;
            o = Vec3{R0[0] * ow.x + R0[1] * ow.y + R0[2] * ow.z + R0[3], R1[0] * ow.x + R1[1] * ow.y + R1[2] * ow.z + R1[3],
                     R2[0] * ow.x + R2[1] * ow.y + R2[2] * ow.z + R2[3]};
            d = Vec3{R0[0] * dw.x + R0[1] * dw.y + R0[2] * dw.z, R1[0] * dw.x + R1[1] * dw.y + R1[2] * dw.z,
                     R2[0] * dw.x + R2[1] * dw.y + R2[2] * dw.z};
            resume = node; inst = ir;
            node = (std::uint32_t)I[0]; end = (std::uint32_t)I[1];
            inBottom = true;
            continue;
        }
        const std::uint32_t first = (std::uint32_t)A[3], count = (std::uint32_t)B[3];
        for (std::uint32_t k = 0; k < count; ++k) {
            const float* a = rec(first + kTriangleRecords * k);
            const float* b = rec(first + kTriangleRecords * k + 1);
            const float* c = rec(first + kTriangleRecords * k + 2);
            float t = 0.0f;
            const Vec3 va{a[0], a[1], a[2]}, vb{b[0], b[1], b[2]}, vc{c[0], c[1], c[2]};
            if (trimesh::RayTri(o, d, va, vb, vc, t) && t < best) {
                best = t;
                found = true;
                hit.t = t;
                hit.instance = (int)rec(inst + 3)[3];
                const std::uint32_t triBase = (std::uint32_t)rec(inst + 3)[1];
                hit.triangle = (int)((first + kTriangleRecords * k - triBase) / kTriangleRecords);
                const Vec3 nl = Vec3::Cross(vb - va, vc - va);
                const float* R0 = rec(inst); const float* R1 = rec(inst + 1); const float* R2 = rec(inst + 2);
                Vec3 nw{R0[0] * nl.x + R1[0] * nl.y + R2[0] * nl.z, R0[1] * nl.x + R1[1] * nl.y + R2[1] * nl.z,
                        R0[2] * nl.x + R1[2] * nl.y + R2[2] * nl.z};   // the inverse transpose: normals stay normal
                nw = nw.Normalized();
                if (Vec3::Dot(nw, dw) > 0.0f) nw = nw * -1.0f;
                hit.normal = nw;
                if (anyHit) break;
            }
        }
        if (anyHit && found) break;
        node += kNodeRecords;
    }
    if (stepsOut) *stepsOut = steps;
    return found;
}

bool RayScene::TraceBruteForce(const Vec3& ow, const Vec3& dw, float tMax, RayHit& hit, std::uint32_t needFlags) const {
    if (!m_valid) return false;
    float best = tMax;
    bool found = false;
    for (std::size_t i = 0; i < m_inst.size(); ++i) {
        const Instance& in = m_inst[i];
        if (needFlags && (in.flags & needFlags) != needFlags) continue;
        const Blas& b = m_blas.at(in.key);
        const Vec3 o = in.worldToLocal.MultiplyPoint(ow), d = in.worldToLocal.MultiplyVector(dw);
        for (std::uint32_t t = 0; t < b.triangles; ++t) {
            Vec3 va, vb, vc;
            b.tree->Triangle((int)t, va, vb, vc);
            float tt = 0.0f;
            if (trimesh::RayTri(o, d, va, vb, vc, tt) && tt < best) {
                best = tt; found = true;
                hit.t = tt; hit.instance = (int)i; hit.triangle = (int)t;
                Vec3 nw = in.model.MultiplyVector(Vec3::Cross(vb - va, vc - va));
                // (a model with non-uniform scale turns normals differently; the tests compare t and the triangle)
                nw = nw.Normalized();
                if (Vec3::Dot(nw, dw) > 0.0f) nw = nw * -1.0f;
                hit.normal = nw;
            }
        }
    }
    return found;
}

Vec3 ConeSample(const Vec3& axis, float halfAngle, int i, int count, float turn) {
    // A point of a golden-angle spiral on the unit disk (H. Vogel, "A better way to construct the sunflower head", 1979):
    // radius sqrt((i + 0.5) / n), angle i x 2.39996 (the golden angle) plus the turn; then the cone's tangent plane.
    const float r = std::sqrt(((float)i + 0.5f) / (float)std::max(count, 1));
    const float phi = (float)i * 2.39996323f + turn * 6.28318531f;
    const float s = std::tan(halfAngle);
    const Vec3 up = std::fabs(axis.y) < 0.99f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    const Vec3 tx = Vec3::Cross(up, axis).Normalized();
    const Vec3 ty = Vec3::Cross(axis, tx);
    return (axis + tx * (r * std::cos(phi) * s) + ty * (r * std::sin(phi) * s)).Normalized();
}

} // namespace okr
} // namespace okay
