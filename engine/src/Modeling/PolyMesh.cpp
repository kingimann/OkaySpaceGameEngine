#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PositionKey.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace okay::modeling {

namespace {
std::pair<int, int> Key(int a, int b) { return a < b ? std::make_pair(a, b) : std::make_pair(b, a); }
constexpr float kPi = 3.14159265358979323846f;
} // namespace

bool IsOkayMeshPath(const std::string& path) {
    const std::string ext = ".okaymesh";
    if (path.size() < ext.size()) return false;
    for (std::size_t i = 0; i < ext.size(); ++i)
        if (std::tolower((unsigned char)path[path.size() - ext.size() + i]) != ext[i]) return false;
    return true;
}

std::vector<PolyMesh::Edge> PolyMesh::Edges() const {
    std::map<std::pair<int, int>, Edge> m;
    for (int f = 0; f < (int)faces.size(); ++f) {
        const auto& v = faces[f].verts;
        for (int i = 0; i < (int)v.size(); ++i) {
            const int a = v[i], b = v[(i + 1) % v.size()];
            if (a == b) continue;
            Edge& e = m[Key(a, b)];
            e.a = std::min(a, b); e.b = std::max(a, b);
            if (e.faceCount == 0) e.f0 = f; else if (e.faceCount == 1) e.f1 = f;
            ++e.faceCount;
        }
    }
    std::vector<Edge> out;
    out.reserve(m.size());
    for (auto& kv : m) out.push_back(kv.second);
    return out;
}

PolyMesh::Report PolyMesh::Check(std::vector<Edge>* edges) const {
    Report r;
    if (edges) edges->clear();
    std::vector<char> used(verts.size(), 0);
    for (const PolyFace& f : faces) {
        bool bad = false;
        for (int v : f.verts) { if (v < 0 || v >= (int)verts.size()) bad = true; else used[v] = 1; }
        if (bad) { ++r.badIndices; continue; }
        // Fewer than three distinct corners, or a corner repeated: not a real face.
        std::vector<int> s = f.verts;
        std::sort(s.begin(), s.end());
        if (f.verts.size() < 3 || std::unique(s.begin(), s.end()) != s.end()) ++r.degenerateFaces;
        else if (!f.uvs.empty() && f.uvs.size() != f.verts.size()) ++r.badIndices;
    }
    for (char u : used) if (!u) ++r.unusedVerts;
    if (r.badIndices) return r;
    std::vector<Edge> walked = Edges();
    for (const Edge& e : walked) {
        if (e.faceCount == 1) ++r.boundaryEdges;
        else if (e.faceCount > 2) ++r.nonManifoldEdges;
    }
    if (edges) *edges = std::move(walked);
    return r;
}

int PolyMesh::EulerCharacteristic() const {
    std::vector<char> used(verts.size(), 0);
    for (const PolyFace& f : faces) for (int v : f.verts) if (v >= 0 && v < (int)verts.size()) used[v] = 1;
    int v = 0;
    for (char u : used) v += u;
    return v - (int)Edges().size() + (int)faces.size();
}

int PolyMesh::CountFaces(int corners) const {
    int n = 0;
    for (const PolyFace& f : faces) if (f.Size() == corners) ++n;
    return n;
}

int PolyMesh::CountNgons() const {
    int n = 0;
    for (const PolyFace& f : faces) if (f.Size() > 4) ++n;
    return n;
}

// Does every corner of the face name a vertex? (Check counts the faces that do not; FaceNormal and TriangulateFace
// must not read past `verts` for them.)
static bool CornersValid(const PolyFace& f, std::size_t vertCount) {
    for (int v : f.verts) if (v < 0 || (std::size_t)v >= vertCount) return false;
    return true;
}

Vec3 PolyMesh::FaceNormal(int face) const {
    Vec3 n{0, 0, 0};
    if (face < 0 || face >= (int)faces.size()) return n;
    if (!CornersValid(faces[face], verts.size())) return n;   // a corner that is not a vertex: no normal
    const auto& v = faces[face].verts;
    for (std::size_t i = 0; i < v.size(); ++i) {
        const Vec3& a = verts[v[i]];
        const Vec3& b = verts[v[(i + 1) % v.size()]];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    const float m = n.Magnitude();
    return m > 1e-12f ? n * (1.0f / m) : Vec3{0, 0, 0};
}

std::vector<int> PolyMesh::TriangulateFace(int face) const {
    std::vector<int> tris;
    if (face < 0 || face >= (int)faces.size()) return tris;
    const int n = faces[face].Size();
    if (n < 3) return tris;
    if (!CornersValid(faces[face], verts.size())) return tris;   // a corner that is not a vertex: no triangles (ToMesh skips it too)
    if (n == 3) return {0, 1, 2};
    // Project onto the face plane and clip ears (works for concave faces too).
    const Vec3 N = FaceNormal(face);
    Vec3 u = std::fabs(N.x) < 0.9f ? Vec3::Cross(N, Vec3{1, 0, 0}) : Vec3::Cross(N, Vec3{0, 1, 0});
    u = u.Normalized();
    const Vec3 w = Vec3::Cross(N, u);
    std::vector<Vec2> p(n);
    for (int i = 0; i < n; ++i) {
        const Vec3& q = verts[faces[face].verts[i]];
        p[i] = Vec2{Vec3::Dot(q, u), Vec3::Dot(q, w)};
    }
    auto cross = [&](int a, int b, int c) {
        return (p[b].x - p[a].x) * (p[c].y - p[a].y) - (p[b].y - p[a].y) * (p[c].x - p[a].x);
    };
    auto inside = [&](int a, int b, int c, int x) {
        const float d1 = cross(a, b, x), d2 = cross(b, c, x), d3 = cross(c, a, x);
        return d1 >= -1e-9f && d2 >= -1e-9f && d3 >= -1e-9f;
    };
    std::vector<int> idx(n);
    for (int i = 0; i < n; ++i) idx[i] = i;
    int guard = 0;
    while (idx.size() > 3 && guard++ < n * n) {
        bool clipped = false;
        for (std::size_t i = 0; i < idx.size(); ++i) {
            const int a = idx[(i + idx.size() - 1) % idx.size()], b = idx[i], c = idx[(i + 1) % idx.size()];
            if (cross(a, b, c) <= 1e-12f) continue;   // reflex (or flat) corner: not an ear
            bool blocked = false;
            for (int x : idx) if (x != a && x != b && x != c && inside(a, b, c, x)) { blocked = true; break; }
            if (blocked) continue;
            tris.insert(tris.end(), {a, b, c});
            idx.erase(idx.begin() + (long)i);
            clipped = true;
            break;
        }
        if (!clipped) break;   // self-intersecting or degenerate: fan the rest
    }
    if (idx.size() == 3) tris.insert(tris.end(), {idx[0], idx[1], idx[2]});
    else for (std::size_t i = 1; i + 1 < idx.size(); ++i) tris.insert(tris.end(), {idx[0], idx[i], idx[i + 1]});
    return tris;
}

// Rebuild one polygon from the triangles that share a polyFace id: their outer
// edges must chain into a single loop. Returns false (the triangles are then
// treated like any others) when they don't.
static bool PolygonFromTriangles(const std::vector<PolyFace>& tris, const std::vector<int>& members, PolyFace& out,
                                 const std::vector<int>* canon = nullptr) {
    // `canon` maps a vertex to the first vertex at the same position. A mesh whose corners were split for smooth shading
    // (one vertex per smoothing group) still has one outline per polygon; the loop is followed through the canonical ids
    // and the polygon keeps the vertices its own triangles use.
    auto cv = [&](int v) { return canon && v >= 0 && v < (int)canon->size() ? (*canon)[v] : v; };
    std::map<std::pair<int, int>, int> directed;   // (from, to) -> corner's triangle, for the UV
    for (int t : members) {
        const PolyFace& f = tris[t];
        for (int i = 0; i < 3; ++i) directed[{cv(f.verts[i]), cv(f.verts[(i + 1) % 3])}] = t;
    }
    std::map<int, std::pair<int, int>> next;      // from -> (to, triangle)
    for (const auto& kv : directed) {
        if (directed.count({kv.first.second, kv.first.first})) continue;   // inside the polygon
        if (next.count(kv.first.first)) return false;                       // not a simple loop
        next[kv.first.first] = {kv.first.second, kv.second};
    }
    if (next.size() < 3) return false;
    const PolyFace& first = tris[members[0]];
    const bool uv = !first.uvs.empty();
    out = PolyFace{};
    out.material = first.material; out.hasColor = first.hasColor; out.color = first.color; out.part = first.part;
    int v = next.begin()->first;
    for (std::size_t steps = 0; steps < next.size(); ++steps) {
        auto it = next.find(v);
        if (it == next.end()) return false;
        const PolyFace& f = tris[it->second.second];
        int corner = -1;
        for (int i = 0; i < 3; ++i) if (cv(f.verts[i]) == v) corner = i;
        if (corner < 0) return false;
        out.verts.push_back(f.verts[corner]);
        if (uv) {
            if (f.uvs.size() != 3) return false;
            out.uvs.push_back(f.uvs[corner]);
        }
        v = it->second.first;
    }
    return v == next.begin()->first && out.verts.size() == next.size();
}

static void MergeTrianglePairs(PolyMesh& pm, float planarDegrees, std::vector<int>* faceOf);

bool PolyMesh::IsSeam(int a, int b) const {
    const auto k = Key(a, b);
    return std::find(seams.begin(), seams.end(), k) != seams.end();
}

void PolyMesh::SetSeam(int a, int b, bool on) {
    if (a == b || a < 0 || b < 0) return;
    const auto k = Key(a, b);
    auto it = std::find(seams.begin(), seams.end(), k);
    if (on && it == seams.end()) seams.push_back(k);
    else if (!on && it != seams.end()) seams.erase(it);
}

float PolyMesh::CreaseOf(int a, int b) const {
    if (a > b) std::swap(a, b);
    for (const EdgeCrease& c : creases) if (c.a == a && c.b == b) return c.w;
    return 0.0f;
}
void PolyMesh::SetCrease(int a, int b, float w) {
    if (a == b || a < 0 || b < 0) return;
    if (a > b) std::swap(a, b);
    for (std::size_t i = 0; i < creases.size(); ++i)
        if (creases[i].a == a && creases[i].b == b) {
            if (w > 0.0f) creases[i].w = w; else creases.erase(creases.begin() + i);
            return;
        }
    if (w > 0.0f) creases.push_back({a, b, w});
}

float PolyMesh::BevelWeightOf(int a, int b) const {
    if (a > b) std::swap(a, b);
    for (const EdgeCrease& c : bevelWeights) if (c.a == a && c.b == b) return c.w;
    return 0.0f;
}
void PolyMesh::SetBevelWeight(int a, int b, float w) {
    if (a == b || a < 0 || b < 0) return;
    if (a > b) std::swap(a, b);
    for (std::size_t i = 0; i < bevelWeights.size(); ++i)
        if (bevelWeights[i].a == a && bevelWeights[i].b == b) { if (w > 0.0f) bevelWeights[i].w = std::min(w, 1.0f); else bevelWeights.erase(bevelWeights.begin() + i); return; }
    if (w > 0.0f) bevelWeights.push_back({a, b, std::min(w, 1.0f)});
}

// Corners closer than 1/100000 of a unit are one corner.
static constexpr double kWeldStepsPerUnit = 1e5;

PolyMesh PolyMesh::FromMesh(const Mesh& mesh, const FromMeshOptions& opt, std::vector<int>* triFace) {
    PolyMesh pm;
    if (triFace) triFace->assign(mesh.TriangleCount(), -1);
    std::vector<int> srcTri;   // mesh triangle of each kept triangle face
    const int nv = (int)mesh.vertices.size();
    // Exact corner UVs (a welded mesh in edit mode) win over the per-vertex ones.
    const bool cornerUV = mesh.HasCornerUVs();
    const bool hasUV = cornerUV || (mesh.uvs.size() == mesh.vertices.size() && !mesh.uvs.empty());
    const bool hasCol = mesh.HasFaceColors();
    // Weld by position: corners keep their own UVs, so seams survive.
    std::vector<int> remap(nv);
    if (opt.weld) {
        std::unordered_map<PositionKey, int, PositionKeyHash> ids;   // 64-bit keys: the same weld on Windows and Linux
        ids.reserve((std::size_t)nv * 2 + 1);
        for (int i = 0; i < nv; ++i) {
            const Vec3& v = mesh.vertices[i];
            const PositionKey key = KeyOfPosition(v, kWeldStepsPerUnit);
            auto it = ids.find(key);
            if (it == ids.end()) { it = ids.emplace(key, (int)pm.verts.size()).first; pm.verts.push_back(v); }
            remap[i] = it->second;
        }
    } else {
        pm.verts = mesh.vertices;
        for (int i = 0; i < nv; ++i) remap[i] = i;
    }
    if (mesh.HasVertexColors()) {                       // the first vertex at a position gives the polygon vertex its colour
        pm.vertColors.assign(pm.verts.size(), Color{1, 1, 1, 1});
        std::vector<char> set(pm.verts.size(), 0);
        for (int i = 0; i < nv; ++i) if (!set[remap[i]]) { set[remap[i]] = 1; pm.vertColors[remap[i]] = mesh.vertexColors[i]; }
    }
    for (const auto& e : mesh.seams)
        if (e.first >= 0 && e.second >= 0 && e.first < nv && e.second < nv) pm.SetSeam(remap[e.first], remap[e.second], true);
    for (const EdgeCrease& c : mesh.bevelWeights)
        if (c.a >= 0 && c.b >= 0 && c.a < nv && c.b < nv && remap[c.a] != remap[c.b]) pm.SetBevelWeight(remap[c.a], remap[c.b], std::max(c.w, pm.BevelWeightOf(remap[c.a], remap[c.b])));
    for (const EdgeCrease& c : mesh.creases)
        if (c.a >= 0 && c.b >= 0 && c.a < nv && c.b < nv && remap[c.a] != remap[c.b]) pm.SetCrease(remap[c.a], remap[c.b], std::max(c.w, pm.CreaseOf(remap[c.a], remap[c.b])));
    const bool hasGroups = (int)mesh.polyFace.size() == mesh.TriangleCount() && !mesh.polyFace.empty();
    const bool hasSlots = mesh.HasSlots();
    if (hasSlots) pm.slotColors = mesh.slotColors;
    const bool hasParts = mesh.HasParts();
    if (hasParts) pm.partNames = mesh.partNames;
    std::vector<int> group;   // polyFace id of each kept triangle
    for (int t = 0; t < mesh.TriangleCount(); ++t) {
        PolyFace f;
        bool ok = true;
        for (int k = 0; k < 3; ++k) {
            const int src = mesh.triangles[t * 3 + k];
            if (src < 0 || src >= nv) { ok = false; break; }
            f.verts.push_back(remap[src]);
            if (hasUV) f.uvs.push_back(cornerUV ? mesh.cornerUVs[t * 3 + k] : mesh.uvs[src]);
        }
        if (!ok || f.verts[0] == f.verts[1] || f.verts[1] == f.verts[2] || f.verts[0] == f.verts[2]) continue;
        if (hasCol) { f.hasColor = true; f.color = mesh.triColors[t]; }
        if (hasSlots) f.material = std::max(0, mesh.triSlot[t]);
        if (hasParts) f.part = mesh.triPart[t];
        pm.faces.push_back(f);
        srcTri.push_back(t);
        if (hasGroups) group.push_back(mesh.polyFace[t]);
    }
    // Skipped (degenerate) triangles get a face number of their own past the end.
    auto finish = [&](const std::vector<int>& faceOfKept) {
        if (!triFace) return;
        for (std::size_t k = 0; k < srcTri.size(); ++k) (*triFace)[srcTri[k]] = faceOfKept[k];
        int extra = (int)pm.faces.size();
        for (int& f : *triFace) if (f < 0) f = extra++;
    };
    if (hasGroups) {
        // The mesh says which triangles form each polygon: rebuild those exactly
        // (in the order they first appear); only triangles whose group doesn't
        // make a clean polygon are left to the pair merging below.
        std::map<int, std::vector<int>> members;
        for (int t = 0; t < (int)pm.faces.size(); ++t) members[group[t]].push_back(t);
        std::vector<PolyFace> exact;
        PolyMesh rest;
        rest.verts = pm.verts;
        std::vector<int> restKept;                      // kept-triangle index of each face in rest
        std::vector<int> faceOfKept(pm.faces.size(), -1);
        // Corners split for smooth shading have different vertex numbers at one position: find the first vertex at each position.
        std::vector<int> canon;
        if (!opt.weld) {
            canon.resize(pm.verts.size());
            std::unordered_map<PositionKey, int, PositionKeyHash> first;
            first.reserve(pm.verts.size() * 2);
            for (int i = 0; i < (int)pm.verts.size(); ++i) {
                const Vec3& p = pm.verts[i];
                const PositionKey k = KeyOfPosition(p, kWeldStepsPerUnit);
                canon[i] = i;
                auto it = first.find(k);
                if (it == first.end()) first.emplace(k, i); else canon[i] = it->second;
            }
        }
        std::map<int, char> done;
        for (int t = 0; t < (int)pm.faces.size(); ++t) {
            const int g = group[t];
            if (done.count(g)) continue;
            done[g] = 1;
            const std::vector<int>& mem = members[g];
            PolyFace poly;
            if (mem.size() == 1) { faceOfKept[t] = (int)exact.size(); exact.push_back(pm.faces[t]); }
            else if (PolygonFromTriangles(pm.faces, mem, poly, opt.weld ? nullptr : &canon)) { for (int m : mem) faceOfKept[m] = (int)exact.size(); exact.push_back(poly); }
            else for (int m : mem) { restKept.push_back(m); rest.faces.push_back(pm.faces[m]); }
        }
        std::vector<int> restFace;
        if (opt.mergeQuads && !rest.faces.empty()) MergeTrianglePairs(rest, opt.planarDegrees, &restFace);
        else { restFace.resize(rest.faces.size()); for (std::size_t i = 0; i < restFace.size(); ++i) restFace[i] = (int)i; }
        for (std::size_t i = 0; i < restKept.size(); ++i) faceOfKept[restKept[i]] = (int)exact.size() + restFace[i];
        pm.faces = std::move(exact);
        pm.faces.insert(pm.faces.end(), rest.faces.begin(), rest.faces.end());
        finish(faceOfKept);
        return pm;
    }
    std::vector<int> faceOfKept(pm.faces.size());
    for (std::size_t i = 0; i < faceOfKept.size(); ++i) faceOfKept[i] = (int)i;
    if (opt.mergeQuads) MergeTrianglePairs(pm, opt.planarDegrees, &faceOfKept);
    finish(faceOfKept);
    return pm;
}

// Merge pairs of triangles into quads. faceOf, if given, receives the output
// face each input triangle ended up in.
static void MergeTrianglePairs(PolyMesh& pm, float planarDegrees, std::vector<int>* faceOf) {
    // Quads from coplanar triangle pairs: two triangles merge across an edge
    // that is the longest edge of both (the diagonal a triangulated quad was
    // split along), when they're flat together, look the same and make a
    // convex quad. Greedy and mutual, so a quad grid comes back exactly.
    const float cosTol = std::cos(planarDegrees * kPi / 180.0f);
    const int nf = (int)pm.faces.size();
    std::map<std::pair<int, int>, std::vector<int>> edgeFaces;
    for (int f = 0; f < nf; ++f)
        for (int i = 0; i < 3; ++i) edgeFaces[Key(pm.faces[f].verts[i], pm.faces[f].verts[(i + 1) % 3])].push_back(f);
    // Corner index i of the edge (i, i+1) that is clearly the longest, or -1 on a
    // tie (a fan's two equal spokes aren't a quad's diagonal).
    auto longest = [&](int f) {
        float l[3];
        for (int i = 0; i < 3; ++i) l[i] = (pm.verts[pm.faces[f].verts[i]] - pm.verts[pm.faces[f].verts[(i + 1) % 3]]).SqrMagnitude();
        const int best = l[0] >= l[1] ? (l[0] >= l[2] ? 0 : 2) : (l[1] >= l[2] ? 1 : 2);
        for (int i = 0; i < 3; ++i) if (i != best && l[i] >= l[best] * 0.999f) return -1;
        return best;
    };
    auto sameLook = [&](const PolyFace& a, const PolyFace& b) {
        if (a.material != b.material || a.hasColor != b.hasColor) return false;
        if (!a.hasColor) return true;
        return std::fabs(a.color.r - b.color.r) < 1e-4f && std::fabs(a.color.g - b.color.g) < 1e-4f &&
               std::fabs(a.color.b - b.color.b) < 1e-4f && std::fabs(a.color.a - b.color.a) < 1e-4f;
    };
    std::vector<char> merged(nf, 0);
    if (faceOf) faceOf->assign(nf, -1);
    std::vector<PolyFace> out;
    out.reserve(nf);
    for (int f = 0; f < nf; ++f) {
        if (merged[f]) continue;
        const int i = longest(f);
        const PolyFace& A = pm.faces[f];
        if (i < 0) { if (faceOf) (*faceOf)[f] = (int)out.size(); out.push_back(A); merged[f] = 1; continue; }
        const int x = A.verts[i], y = A.verts[(i + 1) % 3], z = A.verts[(i + 2) % 3];
        int partner = -1;
        auto it = edgeFaces.find(Key(x, y));
        if (it != edgeFaces.end() && it->second.size() == 2) {
            const int g = it->second[0] == f ? it->second[1] : it->second[0];
            if (!merged[g] && g != f) {
                const PolyFace& B = pm.faces[g];
                const int j = longest(g);
                // B must share the same edge as its own longest, running the other way (consistent winding).
                if (j >= 0 && B.verts[j] == y && B.verts[(j + 1) % 3] == x && sameLook(A, B) &&
                    Vec3::Dot(pm.FaceNormal(f), pm.FaceNormal(g)) >= cosTol)
                    partner = g;
            }
        }
        if (partner < 0) { if (faceOf) (*faceOf)[f] = (int)out.size(); out.push_back(A); merged[f] = 1; continue; }
        const PolyFace& B = pm.faces[partner];
        const int j = longest(partner);
        const int o = B.verts[(j + 2) % 3];   // B's corner opposite the shared edge
        PolyFace q;
        q.verts = {x, o, y, z};
        if (!A.uvs.empty() && !B.uvs.empty()) {
            // The shared corners must agree on UV, or the pair straddles a seam: keep them apart.
            const Vec2 ax = A.uvs[i], ay = A.uvs[(i + 1) % 3], bx = B.uvs[(j + 1) % 3], by = B.uvs[j];
            if (std::fabs(ax.x - bx.x) > 1e-5f || std::fabs(ax.y - bx.y) > 1e-5f ||
                std::fabs(ay.x - by.x) > 1e-5f || std::fabs(ay.y - by.y) > 1e-5f) {
                if (faceOf) (*faceOf)[f] = (int)out.size(); out.push_back(A); merged[f] = 1; continue;
            }
            q.uvs = {A.uvs[i], B.uvs[(j + 2) % 3], A.uvs[(i + 1) % 3], A.uvs[(i + 2) % 3]};
        }
        q.material = A.material; q.hasColor = A.hasColor; q.color = A.color; q.part = A.part;
        // Convex? Every corner turns the same way as the face normal.
        const Vec3 N = pm.FaceNormal(f);
        bool convex = true;
        for (int k = 0; k < 4 && convex; ++k) {
            const Vec3& p0 = pm.verts[q.verts[k]];
            const Vec3& p1 = pm.verts[q.verts[(k + 1) % 4]];
            const Vec3& p2 = pm.verts[q.verts[(k + 2) % 4]];
            if (Vec3::Dot(Vec3::Cross(p1 - p0, p2 - p1), N) <= 1e-9f) convex = false;
        }
        if (!convex) { if (faceOf) (*faceOf)[f] = (int)out.size(); out.push_back(A); merged[f] = 1; continue; }
        if (faceOf) (*faceOf)[f] = (*faceOf)[partner] = (int)out.size();
        out.push_back(q);
        merged[f] = merged[partner] = 1;
    }
    pm.faces = std::move(out);
}

Mesh PolyMesh::ToMesh(std::vector<int>* triFace, bool splitSeams) const {
    Mesh m;
    bool anyUV = false, anyColor = false, anySlot = false, anyPart = !partNames.empty();
    for (const PolyFace& f : faces) {
        if (!f.uvs.empty() && f.uvs.size() == f.verts.size()) anyUV = true;
        if (f.hasColor) anyColor = true;
        if (f.material != 0) anySlot = true;
        if (f.part >= 0) anyPart = true;
    }
    if (!slotColors.empty()) anySlot = true;
    if (anySlot && !slotColors.empty()) anyColor = true;   // slot colours are drawn as face colours
    // One mesh vertex per (polygon vertex, UV): shared unless a seam splits it. Mesh vertex i is polygon vertex i
    // (with the UV of its first corner), so a welded mesh keeps its vertex numbering through FromMesh / ToMesh;
    // extra copies split off by UV seams come after, looked up in a hash table (a few per seam vertex).
    const bool split = anyUV && splitSeams;
    using UvKey = std::pair<long, long>;
    auto keyOf = [](const Vec2& uv) { return UvKey(std::lround(uv.x * 1e6f), std::lround(uv.y * 1e6f)); };
    std::vector<UvKey> primaryKey;
    struct CopyHash { std::size_t operator()(const std::tuple<int, long, long>& k) const {
        std::uint64_t h = (std::uint64_t)(std::uint32_t)std::get<0>(k) * 0x9E3779B97F4A7C15ull;
        h ^= (std::uint64_t)std::get<1>(k) * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
        h ^= (std::uint64_t)std::get<2>(k) * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
        return (std::size_t)h; } };
    std::unordered_map<std::tuple<int, long, long>, int, CopyHash> copies;
    auto addVertex = [&](int pv, const Vec2& uv) {
        const int id = (int)m.vertices.size();
        m.vertices.push_back(verts[pv]);
        if (anyUV) m.uvs.push_back(uv);
        if (!vertColors.empty()) m.vertexColors.push_back(pv < (int)vertColors.size() ? vertColors[pv] : Color{1, 1, 1, 1});
        return id;
    };
    auto vertexFor = [&](int pv, const Vec2& uv) {
        if (!split) return pv;
        const UvKey k = keyOf(uv);
        if (k == primaryKey[(std::size_t)pv]) return pv;
        const auto key = std::make_tuple(pv, k.first, k.second);
        auto it = copies.find(key);
        if (it != copies.end()) return it->second;
        const int id = addVertex(pv, uv);
        copies.emplace(key, id);
        return id;
    };
    {
        std::vector<char> seen(verts.size(), 0);
        std::vector<Vec2> firstUV(verts.size(), Vec2{0, 0});
        for (const PolyFace& f : faces)
            for (std::size_t c = 0; c < f.verts.size(); ++c) {
                const int v = f.verts[c];
                if (v < 0 || v >= (int)verts.size() || seen[v]) continue;
                seen[v] = 1;
                if (f.uvs.size() == f.verts.size()) firstUV[v] = f.uvs[c];
            }
        m.vertices.reserve(verts.size());
        if (split) primaryKey.resize(verts.size());
        for (int v = 0; v < (int)verts.size(); ++v) {
            addVertex(v, split || anyUV ? firstUV[v] : Vec2{0, 0});
            if (split) primaryKey[(std::size_t)v] = keyOf(firstUV[v]);
        }
    }
    for (int fi = 0; fi < (int)faces.size(); ++fi) {
        const PolyFace& f = faces[fi];
        bool ok = f.verts.size() >= 3;
        for (int v : f.verts) if (v < 0 || v >= (int)verts.size()) ok = false;
        if (!ok) continue;
        const bool fUV = f.uvs.size() == f.verts.size();
        const std::vector<int> tri = TriangulateFace(fi);
        for (std::size_t k = 0; k + 2 < tri.size(); k += 3) {
            for (int c = 0; c < 3; ++c) {
                const int corner = tri[k + c];
                const Vec2 uv = fUV ? f.uvs[corner] : Vec2{0, 0};
                m.triangles.push_back(vertexFor(f.verts[corner], uv));
                if (anyUV && !splitSeams) m.cornerUVs.push_back(uv);
            }
            if (anyColor) {
                Color c = f.hasColor ? f.color : Color{1, 1, 1, 1};
                if (!f.hasColor && !slotColors.empty() && f.material >= 0 && f.material < (int)slotColors.size()) c = slotColors[f.material];   // a face's own colour (paint) wins
                m.triColors.push_back(c);
            }
            m.polyFace.push_back(fi);
            if (anySlot) m.triSlot.push_back(std::max(0, f.material));
            if (anyPart) m.triPart.push_back(f.part);
        }
    }
    if (anySlot) m.slotColors = slotColors;
    if (anyPart) m.partNames = partNames;
    // Seams, creases and bevel weights that are still edges of some face (vertex i of the mesh is polygon vertex i).
    // Only the marked edges go in a table; every face edge is looked up in it once.
    if (!seams.empty() || !creases.empty() || !bevelWeights.empty()) {
        auto code = [](int a, int b) { const auto k = Key(a, b); return ((std::uint64_t)(std::uint32_t)k.first << 32) | (std::uint32_t)k.second; };
        std::unordered_map<std::uint64_t, char> marked;   // edge -> still an edge?
        for (const auto& e : seams) marked.emplace(code(e.first, e.second), 0);
        for (const EdgeCrease& c : creases) marked.emplace(code(c.a, c.b), 0);
        for (const EdgeCrease& c : bevelWeights) marked.emplace(code(c.a, c.b), 0);
        for (const PolyFace& f : faces)
            for (std::size_t c = 0; c < f.verts.size(); ++c) {
                auto it = marked.find(code(f.verts[c], f.verts[(c + 1) % f.verts.size()]));
                if (it != marked.end()) it->second = 1;
            }
        auto still = [&](int a, int b) { auto it = marked.find(code(a, b)); return it != marked.end() && it->second; };
        for (const auto& e : seams) if (still(e.first, e.second)) m.seams.push_back(Key(e.first, e.second));
        for (const EdgeCrease& c : creases) if (still(c.a, c.b)) m.creases.push_back(c);
        for (const EdgeCrease& c : bevelWeights) if (still(c.a, c.b)) m.bevelWeights.push_back(c);
    }
    if (triFace) *triFace = m.polyFace;
    return m;
}

std::string PolyMesh::Serialize() const {
    // Same text as an ostream with precision 9 (%.9g), written with snprintf into one buffer: this is saved on every
    // guided change, and a finely detailed model has hundreds of thousands of numbers.
    std::string o;
    o.reserve(verts.size() * 40 + faces.size() * 70 + 64);
    char buf[64];
    auto fl = [&](float x) { const int n = std::snprintf(buf, sizeof buf, "%.9g", (double)x); o.append(buf, n > 0 ? (std::size_t)n : 0); };
    auto in = [&](long long x) { const int n = std::snprintf(buf, sizeof buf, "%lld", x); o.append(buf, n > 0 ? (std::size_t)n : 0); };
    o += "okaymesh 1\n";
    o += "verts "; in((long long)verts.size()); o += "\n";
    for (const Vec3& v : verts) { o += "v "; fl(v.x); o += ' '; fl(v.y); o += ' '; fl(v.z); o += '\n'; }
    o += "faces "; in((long long)faces.size()); o += "\n";
    for (const PolyFace& f : faces) {
        o += "f "; in((long long)f.verts.size());
        for (int v : f.verts) { o += ' '; in(v); }
        if (f.uvs.size() == f.verts.size() && !f.uvs.empty()) {
            o += " uv";
            for (const Vec2& t : f.uvs) { o += ' '; fl(t.x); o += ' '; fl(t.y); }
        }
        if (f.hasColor) { o += " color "; fl(f.color.r); o += ' '; fl(f.color.g); o += ' '; fl(f.color.b); o += ' '; fl(f.color.a); }
        if (f.material != 0) { o += " mat "; in(f.material); }
        if (f.part >= 0) { o += " part "; in(f.part); }
        o += '\n';
    }
    for (std::size_t i = 0; i < partNames.size(); ++i) { o += "part "; in((long long)i); o += ' '; o += partNames[i]; o += '\n'; }
    for (std::size_t i = 0; i < slotColors.size(); ++i) {
        o += "slot "; in((long long)i); o += ' '; fl(slotColors[i].r); o += ' '; fl(slotColors[i].g); o += ' '; fl(slotColors[i].b); o += ' '; fl(slotColors[i].a); o += '\n';
    }
    for (std::size_t i = 0; i < vertColors.size() && i < verts.size(); ++i) {
        const Color& c = vertColors[i];
        if (c.r == 1 && c.g == 1 && c.b == 1 && c.a == 1) continue;     // white is the default: only the painted vertices are written
        o += "vcolor "; in((long long)i); o += ' '; fl(c.r); o += ' '; fl(c.g); o += ' '; fl(c.b); o += ' '; fl(c.a); o += '\n';
    }
    for (const EdgeCrease& c : bevelWeights) { o += "bevelw "; in(c.a); o += ' '; in(c.b); o += ' '; fl(c.w); o += '\n'; }
    for (const EdgeCrease& c : creases) { o += "crease "; in(c.a); o += ' '; in(c.b); o += ' '; fl(c.w); o += '\n'; }
    for (const auto& e : seams) { o += "seam "; in(e.first); o += ' '; in(e.second); o += '\n'; }
    return o;
}

bool PolyMesh::Parse(const std::string& text, PolyMesh& out, std::string* error) {
    auto fail = [&](int line, const std::string& why) {
        if (error) *error = "line " + std::to_string(line) + ": " + why;
        return false;
    };
    PolyMesh pm;
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;
    std::size_t wantVerts = 0, wantFaces = 0;
    bool header = false;
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string tag;
        if (!(ls >> tag) || tag[0] == '#') continue;
        if (!header) {
            int version = 0;
            if (tag != "okaymesh" || !(ls >> version)) return fail(lineNo, "not a .okaymesh file (it should start with \"okaymesh 1\")");
            if (version != 1) return fail(lineNo, "version " + std::to_string(version) + " is newer than this editor reads (1)");
            header = true;
            continue;
        }
        // The declared counts come from the file, so only a bounded amount is reserved
        // (reserve() of an absurd count throws length_error / bad_alloc). The real count
        // is still checked against what was actually read, below.
        constexpr std::size_t kMaxReserve = 1u << 20;
        if (tag == "verts") { ls >> wantVerts; pm.verts.reserve(std::min(wantVerts, kMaxReserve)); }
        else if (tag == "faces") { ls >> wantFaces; pm.faces.reserve(std::min(wantFaces, kMaxReserve)); }
        else if (tag == "v") {
            Vec3 v;
            if (!(ls >> v.x >> v.y >> v.z)) return fail(lineNo, "a vertex needs x y z");
            pm.verts.push_back(v);
        } else if (tag == "f") {
            PolyFace f;
            int n = 0;
            if (!(ls >> n) || n < 3) return fail(lineNo, "a face needs a corner count of at least 3");
            for (int i = 0; i < n; ++i) {
                int v = -1;
                if (!(ls >> v)) return fail(lineNo, "the face lists fewer corners than it says");
                f.verts.push_back(v);
            }
            std::string key;
            while (ls >> key) {
                if (key == "uv") {
                    for (int i = 0; i < n; ++i) {
                        Vec2 t;
                        if (!(ls >> t.x >> t.y)) return fail(lineNo, "uv needs two numbers per corner");
                        f.uvs.push_back(t);
                    }
                } else if (key == "color") {
                    if (!(ls >> f.color.r >> f.color.g >> f.color.b >> f.color.a)) return fail(lineNo, "color needs r g b a");
                    f.hasColor = true;
                } else if (key == "mat") {
                    if (!(ls >> f.material)) return fail(lineNo, "mat needs a number");
                } else if (key == "part") {
                    if (!(ls >> f.part) || f.part < -1 || f.part > (1 << 20)) return fail(lineNo, "part needs a part number");
                } else return fail(lineNo, "unknown face field '" + key + "'");
            }
            pm.faces.push_back(f);
        } else if (tag == "bevelw") {
            int a = -1, b = -1; float w = 0;
            if (!(ls >> a >> b >> w) || a < 0 || b < 0) return fail(lineNo, "a bevelw needs two vertex numbers and a weight");
            if (std::isfinite(w) && w > 0.0f) pm.SetBevelWeight(a, b, std::min(w, 1.0f));
        } else if (tag == "crease") {
            int a = -1, b = -1; float w = 0;
            if (!(ls >> a >> b >> w) || a < 0 || b < 0) return fail(lineNo, "a crease needs two vertex numbers and a sharpness");
            if (std::isfinite(w) && w > 0.0f) pm.SetCrease(a, b, std::min(w, 10.0f));
        } else if (tag == "vcolor") {
            int idx = -1; Color c;
            if (!(ls >> idx >> c.r >> c.g >> c.b >> c.a) || idx < 0) return fail(lineNo, "vcolor needs a vertex number and r g b a");
            if (idx > (1 << 24)) return fail(lineNo, "vcolor vertex number is too large");
            if ((int)pm.vertColors.size() <= idx) pm.vertColors.resize(idx + 1, Color{1, 1, 1, 1});
            pm.vertColors[idx] = c;
        } else if (tag == "slot") {
            int idx = -1; Color c;
            if (!(ls >> idx >> c.r >> c.g >> c.b >> c.a) || idx < 0 || idx > 255) return fail(lineNo, "a slot needs a number (0-255) and r g b a");
            if ((int)pm.slotColors.size() <= idx) pm.slotColors.resize(idx + 1, Color{1, 1, 1, 1});
            pm.slotColors[idx] = c;
        } else if (tag == "part") {
            // "part N name": the name is the rest of the line (it may hold spaces and '/').
            int idx = -1;
            if (!(ls >> idx) || idx < 0 || idx > (1 << 20)) return fail(lineNo, "a part line needs a number and a name");
            std::string rest;
            std::getline(ls, rest);
            const std::size_t at = rest.find_first_not_of(' ');
            if ((int)pm.partNames.size() <= idx) pm.partNames.resize((std::size_t)idx + 1);
            pm.partNames[(std::size_t)idx] = at == std::string::npos ? std::string() : rest.substr(at);
        } else if (tag == "seam") {
            int a = -1, b = -1;
            if (!(ls >> a >> b)) return fail(lineNo, "a seam needs two vertex numbers");
            pm.SetSeam(a, b, true);
        } else return fail(lineNo, "unknown record '" + tag + "'");
    }
    if (!header) return fail(lineNo, "empty file");
    if (pm.verts.size() != wantVerts) return fail(lineNo, "expected " + std::to_string(wantVerts) + " vertices, found " + std::to_string(pm.verts.size()));
    if (pm.faces.size() != wantFaces) return fail(lineNo, "expected " + std::to_string(wantFaces) + " faces, found " + std::to_string(pm.faces.size()));
    for (std::size_t i = 0; i < pm.faces.size(); ++i)
        for (int v : pm.faces[i].verts)
            if (v < 0 || v >= (int)pm.verts.size())
                return fail(lineNo, "face " + std::to_string(i) + " uses vertex " + std::to_string(v) + ", which doesn't exist");
    if (pm.vertColors.size() > pm.verts.size()) return fail(lineNo, "a vcolor uses vertex " + std::to_string(pm.vertColors.size() - 1) + ", which doesn't exist");
    for (const EdgeCrease& c : pm.bevelWeights)
        if (c.b >= (int)pm.verts.size()) return fail(lineNo, "a bevelw uses vertex " + std::to_string(c.b) + ", which doesn't exist");
    for (const EdgeCrease& c : pm.creases)
        if (c.b >= (int)pm.verts.size()) return fail(lineNo, "a crease uses vertex " + std::to_string(c.b) + ", which doesn't exist");
    for (const auto& e : pm.seams)
        if (e.second >= (int)pm.verts.size())
            return fail(lineNo, "a seam uses vertex " + std::to_string(e.second) + ", which doesn't exist");
    out = std::move(pm);
    return true;
}

bool PolyMesh::Save(const std::string& path, std::string* error) const {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) { if (error) *error = "can't write " + path; return false; }
    f << Serialize();
    if (!f.good()) { if (error) *error = "writing " + path + " failed"; return false; }
    return true;
}

bool PolyMesh::Load(const std::string& path, PolyMesh& out, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (error) *error = "can't open " + path; return false; }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string err;
    if (!Parse(ss.str(), out, &err)) { if (error) *error = path + ": " + err; return false; }
    return true;
}

} // namespace okay::modeling
