// OkayRenderer's ray tracing, the CPU side (okay/Render/OkayRenderer/RayTracing.hpp; docs/rendering/okay_renderer.md,
// "Ray tracing"). Written from the papers named in the header; our own code.
#include "okay/Render/OkayRenderer/RayTracing.hpp"
#include "okay/Physics/TriMesh.hpp"
#include "okay/Render/Mesh.hpp"
#include "okay/Render/MeshHash.hpp"
#include "okay/Render/ExpandedVerts.hpp"
#include "okay/Math/Bounds.hpp"
#include "okay/Math/Vec2.hpp"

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

// The triangles of `t` in its order, kTriangleRecords records each: corners (uv of corner 0 in the w's of the first two),
// then the corners' normals (uv of corner 1 in the w's of normals 0 and 1, of corner 2 in normal 2's w and corner 2's w).
// `pos` / `nrm` / `uv` are per vertex of the source mesh `tri`; missing normals: the face's, missing uvs: box-projected as
// every renderer draws them (expanded::BoxProjectedUv).
void FillTriangles(const TriMesh& t, const std::vector<Vec3>& pos, const std::vector<Vec3>& nrm, const std::vector<Vec2>& uv,
                   const std::vector<int>& tri, std::vector<float>& out) {
    const int n = t.TriangleCount();
    out.resize((std::size_t)n * 24);
    const std::size_t nv = pos.size();
    for (int i = 0; i < n; ++i) {
        const int s = t.SourceTriangle(i);
        int idx[3] = {tri[(std::size_t)s * 3], tri[(std::size_t)s * 3 + 1], tri[(std::size_t)s * 3 + 2]};
        Vec3 p[3];
        for (int k = 0; k < 3; ++k) p[k] = (idx[k] >= 0 && (std::size_t)idx[k] < nv) ? pos[(std::size_t)idx[k]] : Vec3{0, 0, 0};
        Vec3 face = Vec3::Cross(p[1] - p[0], p[2] - p[0]);
        face = face.SqrMagnitude() > 1e-30f ? face.Normalized() : Vec3{0, 1, 0};
        Vec3 nn[3];
        Vec2 tc[3];
        for (int k = 0; k < 3; ++k) {
            const std::size_t v = (std::size_t)idx[k];
            nn[k] = (nrm.size() == nv && v < nv && nrm[v].SqrMagnitude() > 1e-20f) ? nrm[v].Normalized() : face;
            if (uv.size() == nv && v < nv) tc[k] = uv[v];
            else expanded::BoxProjectedUv(p[k], std::fabs(face.x), std::fabs(face.y), std::fabs(face.z), tc[k].x, tc[k].y);   // as drawn
        }
        float* o = &out[(std::size_t)i * 24];
        const float w[6] = {tc[0].x, tc[0].y, tc[1].x, tc[1].y, tc[2].x, tc[2].y};
        for (int k = 0; k < 3; ++k) { o[k * 4] = p[k].x; o[k * 4 + 1] = p[k].y; o[k * 4 + 2] = p[k].z; o[k * 4 + 3] = w[k]; }
        for (int k = 0; k < 3; ++k) { o[12 + k * 4] = nn[k].x; o[12 + k * 4 + 1] = nn[k].y; o[12 + k * 4 + 2] = nn[k].z; o[12 + k * 4 + 3] = w[3 + k]; }
    }
}

// The boxes of a flattened tree made again around its triangles' current corners (a refit: the same tree, the triangles
// moved). Children come after their parent in depth-first order, so walking the nodes backwards finds them done.
void RefitNodes(std::vector<float>& nodes, const std::vector<float>& tris, Vec3& mn, Vec3& mx) {
    const std::size_t count = nodes.size() / 8;
    for (std::size_t k = count; k-- > 0;) {
        float* A = &nodes[k * 8];
        float* B = A + 4;
        Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        if (B[3] > 0.5f) {
            const std::size_t first = (std::size_t)A[3], n = (std::size_t)B[3];
            for (std::size_t t = first; t < first + n; ++t)
                for (int c = 0; c < 3; ++c) {
                    const float* q = &tris[t * 24 + (std::size_t)c * 4];
                    lo = Vec3::Min(lo, Vec3{q[0], q[1], q[2]}); hi = Vec3::Max(hi, Vec3{q[0], q[1], q[2]});
                }
        } else {
            const std::size_t left = k + 1;   // records r + 2: the next node
            const float* L = &nodes[left * 8];
            const std::size_t right = L[7] > 0.5f ? left + 1 : (std::size_t)L[3] / 2;   // after the left subtree
            for (std::size_t c : {left, right}) {
                const float* C = &nodes[c * 8];
                lo = Vec3::Min(lo, Vec3{C[0], C[1], C[2]}); hi = Vec3::Max(hi, Vec3{C[4], C[5], C[6]});
            }
        }
        A[0] = lo.x; A[1] = lo.y; A[2] = lo.z;
        B[0] = hi.x; B[1] = hi.y; B[2] = hi.z;
    }
    if (count) { mn = Vec3{nodes[0], nodes[1], nodes[2]}; mx = Vec3{nodes[4], nodes[5], nodes[6]}; }
}

} // namespace

RayScene::RayScene() = default;
RayScene::~RayScene() = default;

void RayScene::Begin() {
    ++m_frame;
    m_prevInst.swap(m_inst);
    m_inst.clear();
    m_built = 0;
    m_refit = 0;
    m_skinRefs.clear();
    m_refitFirst = 0xffffffffu;
}

std::uint64_t RayScene::KeyFor(const Mesh& mesh) {
    Link& l = m_links[&mesh];
    const std::uint64_t sample = meshhash::MeshSample(mesh);
    const bool same = l.key != 0 && l.vp == mesh.vertices.data() && l.vn == mesh.vertices.size() &&
                      l.tp == mesh.triangles.data() && l.tn == mesh.triangles.size() && l.sample == sample;
    if (!same) {
        // What the rays see: the positions, the triangles, and the normals and uvs a reflected hit is shaded with.
        std::uint64_t h = meshhash::kSeed;
        if (!mesh.vertices.empty()) h = meshhash::Bytes(mesh.vertices.data(), mesh.vertices.size() * sizeof(mesh.vertices[0]), h);
        if (!mesh.triangles.empty()) h = meshhash::Bytes(mesh.triangles.data(), mesh.triangles.size() * sizeof(mesh.triangles[0]), h);
        if (!mesh.normals.empty()) h = meshhash::Bytes(mesh.normals.data(), mesh.normals.size() * sizeof(mesh.normals[0]), h);
        if (!mesh.uvs.empty()) h = meshhash::Bytes(mesh.uvs.data(), mesh.uvs.size() * sizeof(mesh.uvs[0]), h);
        l.vp = mesh.vertices.data(); l.vn = mesh.vertices.size();
        l.tp = mesh.triangles.data(); l.tn = mesh.triangles.size();
        l.sample = sample;
        l.key = (h & ~(std::uint64_t{1} << 63)) | 1u;   // the high bit stays clear: deforming meshes' keys have it set
    }
    l.lastUse = m_frame;
    return l.key;
}

void RayScene::Add(const Mesh& mesh, const Mat4& model, const RayMaterial& material, std::uint32_t flags) {
    if (mesh.vertices.empty() || mesh.triangles.size() < 3) return;
    const std::uint64_t key = KeyFor(mesh);
    auto it = m_blas.find(key);
    if (it == m_blas.end()) {
        Blas b;
        b.tree = std::make_unique<TriMesh>();
        b.tree->Build(mesh);
        if (!b.tree->Empty()) {
            Flatten(*b.tree, 0, b.nodes);
            FillTriangles(*b.tree, mesh.vertices, mesh.normals, mesh.uvs, mesh.triangles, b.tris);
            b.triangles = (std::uint32_t)b.tree->TriangleCount();
            b.mn = b.tree->BoundsMin(); b.mx = b.tree->BoundsMax();
        }
        it = m_blas.emplace(key, std::move(b)).first;
        m_bottomDirty = true;
        ++m_built;
    }
    AddInstance(key, it->second, model, material, flags);
}

void RayScene::AddDeforming(const void* owner, const Mesh& bind, const std::vector<Vec3>& positions, const std::vector<Vec3>& normals,
                            const Mat4& model, const RayMaterial& material, std::uint32_t flags) {
    if (positions.size() != bind.vertices.size() || bind.triangles.size() < 3) return;
    // Its own tree, named by the owner (the high bit set: geometry keys have it clear, so the two kinds never meet).
    const std::uint64_t key = meshhash::Bytes(&owner, sizeof owner, 0x5bd1e995ull) | (std::uint64_t{1} << 63);
    const std::uint64_t topo = meshhash::Bytes(bind.triangles.data(), bind.triangles.size() * sizeof(bind.triangles[0]));
    auto it = m_blas.find(key);
    if (it == m_blas.end() || it->second.topology != topo || !it->second.tree || it->second.tree->Empty()) {
        Blas b;
        Mesh shaped;
        shaped.vertices = positions;
        shaped.triangles = bind.triangles;
        b.tree = std::make_unique<TriMesh>();
        b.tree->Build(shaped);
        b.topology = topo;
        if (!b.tree->Empty()) {
            Flatten(*b.tree, 0, b.nodes);
            FillTriangles(*b.tree, positions, normals, bind.uvs, bind.triangles, b.tris);
            b.triangles = (std::uint32_t)b.tree->TriangleCount();
            b.mn = b.tree->BoundsMin(); b.mx = b.tree->BoundsMax();
        }
        if (it != m_blas.end()) m_blas.erase(it);
        it = m_blas.emplace(key, std::move(b)).first;
        m_bottomDirty = true;
        ++m_built;
    } else if (it->second.lastUse != m_frame) {   // the same triangles, moved: refit (once a frame)
        Blas& b = it->second;
        FillTriangles(*b.tree, positions, normals, bind.uvs, bind.triangles, b.tris);
        RefitNodes(b.nodes, b.tris, b.mn, b.mx);
        if (b.packed && !m_bottomDirty) {
            WriteBottom(b);
            m_refitFirst = std::min(m_refitFirst, b.root);
        }
        ++m_refit;
    }
    AddInstance(key, it->second, model, material, flags);
}

bool RayScene::AddSkinnedGpu(const void* owner, const Mesh& bind, const Mat4& model, const Vec3& localMn, const Vec3& localMx,
                             const RayMaterial& material, std::uint32_t flags) {
    if (bind.vertices.empty() || bind.triangles.size() < 3) return true;
    const std::uint64_t key = meshhash::Bytes(&owner, sizeof owner, 0x2545f491ull) | (std::uint64_t{1} << 63);
    const std::uint64_t topo = meshhash::Bytes(bind.triangles.data(), bind.triangles.size() * sizeof(bind.triangles[0]),
                                               meshhash::Bytes(bind.vertices.data(), bind.vertices.size() * sizeof(bind.vertices[0])));
    const auto refused = m_skinRefused.find(key);
    if (refused != m_skinRefused.end() && refused->second == topo) return false;
    auto it = m_blas.find(key);
    if (it == m_blas.end() || it->second.topology != topo || !it->second.tree) {
        Blas b;
        b.tree = std::make_unique<TriMesh>();
        b.tree->Build(bind);
        for (int k = 0, n = b.tree->Empty() ? 0 : b.tree->NodeCount(); k < n; ++k) {
            Vec3 lo, hi;
            int first = 0, count = 0;
            b.tree->NodeAt(k, lo, hi, first, count);
            if (count > kRaySkinLeafMost) {   // too many for the refit's loop: the CPU path for this mesh
                m_skinRefused[key] = topo;
                if (it != m_blas.end()) { m_blas.erase(it); m_bottomDirty = true; }
                return false;
            }
        }
        b.topology = topo;
        if (!b.tree->Empty()) {
            Flatten(*b.tree, 0, b.nodes);
            FillTriangles(*b.tree, bind.vertices, bind.normals, bind.uvs, bind.triangles, b.tris);
            b.triangles = (std::uint32_t)b.tree->TriangleCount();
            b.mn = b.tree->BoundsMin(); b.mx = b.tree->BoundsMax();
            // The corners' bind vertices, and the refit table: per node (left child or first triangle, triangle count,
            // right child, 0), (its record's w: escape or first triangle, relative; count, 0, 0); the nodes by depth.
            for (int t = 0; t < (int)b.triangles; ++t) {
                const int src = b.tree->SourceTriangle(t);
                for (int k = 0; k < 3; ++k) b.corners.push_back(bind.triangles[(std::size_t)src * 3 + (std::size_t)k]);
            }
            const int count = (int)(b.nodes.size() / 8);
            b.nodeTable.assign((std::size_t)count * 8, 0.0f);
            std::vector<int> depth((std::size_t)count, 0);
            for (int k = 0; k < count; ++k) {
                const float* n = &b.nodes[(std::size_t)k * 8];
                float* t = &b.nodeTable[(std::size_t)k * 8];
                if (n[7] > 0.5f) { t[0] = n[3]; t[1] = n[7]; }
                else {
                    const int left = k + 1;
                    const int right = b.nodes[(std::size_t)left * 8 + 7] > 0.5f ? left + 1 : (int)b.nodes[(std::size_t)left * 8 + 3] / 2;
                    t[0] = (float)left; t[2] = (float)right;
                    depth[(std::size_t)left] = depth[(std::size_t)k] + 1;
                    depth[(std::size_t)right] = depth[(std::size_t)k] + 1;
                }
                t[4] = n[3]; t[5] = n[7];
                if ((int)b.levels.size() <= depth[(std::size_t)k]) b.levels.resize((std::size_t)depth[(std::size_t)k] + 1);
                b.levels[(std::size_t)depth[(std::size_t)k]].push_back(k);
            }
        }
        if (it != m_blas.end()) m_blas.erase(it);
        it = m_blas.emplace(key, std::move(b)).first;
        m_bottomDirty = true;
        ++m_built;
    }
    m_skinRefs.push_back(SkinRef{owner, &bind, key});
    AddInstance(key, it->second, model, material, flags, &localMn, &localMx);
    return true;
}

void RayScene::AddInstance(std::uint64_t key, Blas& b, const Mat4& model, const RayMaterial& material, std::uint32_t flags,
                           const Vec3* localMn, const Vec3* localMx) {
    b.lastUse = m_frame;
    if (b.triangles == 0) return;
    Instance in;
    in.key = key;
    in.model = model;
    in.worldToLocal = model.Inverse();
    for (float v : in.worldToLocal.m) if (!std::isfinite(v)) return;   // a zero scale: nothing to hit
    in.material = material;
    in.flags = flags;
    const Bounds wb = Bounds::FromMinMax(localMn ? *localMn : b.mn, localMx ? *localMx : b.mx).Transform(model);
    in.mn = wb.Min(); in.mx = wb.Max();
    if (!Finite(in.mn) || !Finite(in.mx)) return;
    m_inst.push_back(in);
}

void RayScene::WriteBottom(const Blas& b) {
    float* o = &m_data[(std::size_t)b.root * 4];
    const std::uint32_t triBase = b.end;
    for (std::size_t r = 0; r < b.nodes.size(); r += 8, o += 8) {
        const bool leaf = b.nodes[r + 7] > 0.5f;
        std::memcpy(o, &b.nodes[r], 8 * sizeof(float));
        o[3] = leaf ? (float)(triBase + kTriangleRecords * (std::uint32_t)b.nodes[r + 3]) : (float)b.root + b.nodes[r + 3];
    }
    if (!b.tris.empty()) std::memcpy(o, b.tris.data(), b.tris.size() * sizeof(float));
}

void RayScene::PackBottom() {
    std::vector<std::uint64_t> keys;
    keys.reserve(m_blas.size());
    for (const auto& kv : m_blas) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());   // the same layout for the same meshes, whatever the map's order
    std::uint32_t cursor = 0;
    for (std::uint64_t k : keys) {
        Blas& b = m_blas[k];
        b.root = cursor;
        b.end = cursor + (std::uint32_t)(b.nodes.size() / 4);
        cursor = b.end + kTriangleRecords * b.triangles;
    }
    m_data.assign((std::size_t)cursor * 4, 0.0f);
    for (std::uint64_t k : keys) { Blas& b = m_blas[k]; WriteBottom(b); b.packed = true; }
    m_bottomRecords = cursor;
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
    // Round 16: the painted terrains' layer blocks follow the instances; record 4's w points at an instance's block.
    std::uint32_t nextBlock = m_instBase + kInstanceRecords * n;
    for (std::uint32_t i = 0; i < n; ++i) {
        const Instance& in = m_inst[i];
        const Blas& b = m_blas[in.key];
        const float* w = in.worldToLocal.m;   // column-major: row r is (m[r], m[4 + r], m[8 + r], m[12 + r])
        for (int r = 0; r < 3; ++r) Push4(m_data, w[r], w[4 + r], w[8 + r], w[12 + r]);
        Push4(m_data, (float)b.root, (float)b.end, (float)in.flags, (float)i);
        const RayMaterial& m = in.material;
        const bool layered = m.layers[0] > 0.5f;
        Push4(m_data, m.albedo.x, m.albedo.y, m.albedo.z, layered ? (float)nextBlock : 0.0f);
        if (layered) nextBlock += kLayerRecords;
        Push4(m_data, m.tile[0], m.tile[1], m.tile[2], m.tile[3]);
        Push4(m_data, m.tiling[0], m.tiling[1], m.offset[0], m.offset[1]);
        Push4(m_data, m.emission.x, m.emission.y, m.emission.z, 0.0f);
    }
    for (std::uint32_t i = 0; i < n; ++i) {
        const RayMaterial& m = m_inst[i].material;
        if (m.layers[0] <= 0.5f) continue;
        Push4(m_data, m.layers[0], m.layers[1], m.layers[2], m.layers[3]);
        Push4(m_data, m.weightsTile[0], m.weightsTile[1], m.weightsTile[2], m.weightsTile[3]);
        for (int k = 0; k < 4; ++k) {
            Push4(m_data, m.layerTile[k][0], m.layerTile[k][1], m.layerTile[k][2], m.layerTile[k][3]);
            Push4(m_data, m.layerInfo[k][0], m.layerInfo[k][1], m.layerInfo[k][2], m.layerInfo[k][3]);
        }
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
                     std::memcmp(&a.material, &b.material, sizeof a.material) != 0 ||
                     std::memcmp(&a.mn, &b.mn, sizeof a.mn) != 0 || std::memcmp(&a.mx, &b.mx, sizeof a.mx) != 0;
    }
    const bool bottom = m_bottomDirty;
    if (bottom) { PackBottom(); m_bottomDirty = false; }
    if (topChanged) {
        BuildTop();
        m_topRebuilt = true;
    }
    if (bottom) m_dirtyFirst = 0;
    else if (m_refitFirst != 0xffffffffu) m_dirtyFirst = m_refitFirst;   // refitted meshes, and everything after them
    else if (topChanged) m_dirtyFirst = m_bottomRecords;
    else m_dirtyFirst = Records();
    m_dirtyCount = Records() - m_dirtyFirst;
    m_skinned.clear();
    for (const SkinRef& r : m_skinRefs) {
        auto it = m_blas.find(r.key);
        if (it == m_blas.end() || it->second.triangles == 0) continue;
        const Blas& b = it->second;
        GpuSkinned g;
        g.owner = r.owner; g.bind = r.bind;
        g.root = b.root; g.triBase = b.end;
        g.nodes = (std::uint32_t)(b.nodes.size() / 8); g.triangles = b.triangles;
        g.corners = &b.corners; g.tris = &b.tris; g.nodeTable = &b.nodeTable; g.levels = &b.levels;
        m_skinned.push_back(g);
    }
    m_valid = true;
    return true;
}

bool RayScene::WorldBounds(Vec3& mn, Vec3& mx) const {
    if (!m_valid || m_inst.empty()) return false;
    mn = m_inst[0].mn; mx = m_inst[0].mx;
    for (const Instance& in : m_inst) { mn = Vec3::Min(mn, in.mn); mx = Vec3::Max(mx, in.mx); }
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
                // The barycentric weights at the hit (Moller and Trumbore's u and v, worked out again from the point).
                const Vec3 e1 = vb - va, e2 = vc - va, pq = o + d * t - va;
                const float d00 = Vec3::Dot(e1, e1), d01 = Vec3::Dot(e1, e2), d11 = Vec3::Dot(e2, e2);
                const float d20 = Vec3::Dot(pq, e1), d21 = Vec3::Dot(pq, e2), den = d00 * d11 - d01 * d01;
                hit.u = std::fabs(den) > 1e-30f ? (d11 * d20 - d01 * d21) / den : 0.0f;
                hit.v = std::fabs(den) > 1e-30f ? (d00 * d21 - d01 * d20) / den : 0.0f;
                const float* R0 = rec(inst); const float* R1 = rec(inst + 1); const float* R2 = rec(inst + 2);
                auto toWorld = [&](const Vec3& nl) {   // the inverse transpose: normals stay normal
                    Vec3 nw{R0[0] * nl.x + R1[0] * nl.y + R2[0] * nl.z, R0[1] * nl.x + R1[1] * nl.y + R2[1] * nl.z,
                            R0[2] * nl.x + R1[2] * nl.y + R2[2] * nl.z};
                    nw = nw.Normalized();
                    return Vec3::Dot(nw, dw) > 0.0f ? nw * -1.0f : nw;
                };
                hit.normal = toWorld(Vec3::Cross(e1, e2));
                const float* n0 = rec(first + kTriangleRecords * k + 3);
                const float* n1 = rec(first + kTriangleRecords * k + 4);
                const float* n2 = rec(first + kTriangleRecords * k + 5);
                const float w0 = 1.0f - hit.u - hit.v;
                hit.shadingNormal = toWorld(Vec3{n0[0] * w0 + n1[0] * hit.u + n2[0] * hit.v, n0[1] * w0 + n1[1] * hit.u + n2[1] * hit.v,
                                                 n0[2] * w0 + n1[2] * hit.u + n2[2] * hit.v});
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
            const float* q = &b.tris[(std::size_t)t * 24];
            const Vec3 va{q[0], q[1], q[2]}, vb{q[4], q[5], q[6]}, vc{q[8], q[9], q[10]};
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
