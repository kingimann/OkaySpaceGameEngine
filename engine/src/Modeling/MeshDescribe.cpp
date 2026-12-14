// Reading a model back and checking it: see MeshDescribe.hpp. The polygons come from PolyMesh::FromMesh, holes
// and shared edges from PolyMesh::Check (and the edges it walked), picking from SelectOps, sizes and volume from MeasureMesh.
// Written from plain polygon geometry; our own code.
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/Boolean.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PositionKey.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <array>
#include <functional>
#include <map>
#include <tuple>
#include <unordered_map>

namespace okay::modeling {

namespace {
bool Finite(const Vec3& v) { return PositionIsNumber(v); }

// Middle, facing and area of one polygon: half the sum of the cross products of a fan from its first corner
// (exact for a flat polygon, convex or not).
struct Flat { Vec3 centre{0, 0, 0}, normal{0, 0, 0}; float area = 0.0f; };
Flat MeasureFace(const PolyMesh& pm, int face, const Vec3& scale) {
    Flat r;
    const std::vector<int>& v = pm.faces[(std::size_t)face].verts;
    if (v.size() < 3) return r;
    const Vec3 origin = pm.verts[(std::size_t)v[0]] * scale;
    Vec3 sum{0, 0, 0}, twice{0, 0, 0};
    for (std::size_t i = 0; i < v.size(); ++i) {
        const Vec3 p = pm.verts[(std::size_t)v[i]] * scale;
        sum += p;
        if (i + 1 < v.size() && i > 0) twice += Vec3::Cross(p - origin, pm.verts[(std::size_t)v[i + 1]] * scale - origin);
    }
    r.centre = sum * (1.0f / (float)v.size());
    const float len = twice.Magnitude();
    r.area = std::isfinite(len) ? len * 0.5f : 0.0f;
    if (std::isfinite(len) && len > 1e-20f) r.normal = twice * (1.0f / len);
    return r;
}

void Say(std::string* error, const char* text) { if (error) *error = text; }
} // namespace

// ---- The polygons, worked out once ---------------------------------------------------------------------
MeshFaces::MeshFaces(const Mesh& mesh, int maxTriangles) : mesh_(&mesh) {
    const int nt = mesh.TriangleCount();
    overBudget_ = nt > std::clamp(maxTriangles, 0, (int)Mesh::kMaxDetailTriangles);
    faceStart_.assign(1, 0);
    if (overBudget_) return;                                     // not walked: a mesh this big would stall the caller
    polygons_ = PolyMesh::FromMesh(mesh, PolyMesh::FromMeshOptions(), &triFace_);
    const int nf = Count();
    // The triangles of each face, face by face (a counting sort, so they stay in rising order inside a face).
    faceStart_.assign((std::size_t)nf + 1, 0);
    for (int f : triFace_) if (f >= 0 && f < nf) ++faceStart_[(std::size_t)f + 1];
    for (int f = 0; f < nf; ++f) faceStart_[(std::size_t)f + 1] += faceStart_[(std::size_t)f];
    faceTris_.resize((std::size_t)faceStart_[(std::size_t)nf]);
    std::vector<int> next(faceStart_.begin(), faceStart_.end() - 1);
    for (std::size_t t = 0; t < triFace_.size(); ++t) {
        const int f = triFace_[t];
        if (f >= 0 && f < nf) faceTris_[(std::size_t)next[(std::size_t)f]++] = (int)t;
    }
}
int MeshFaces::FaceOfTriangle(int tri) const {
    if (tri < 0 || (std::size_t)tri >= triFace_.size()) return -1;
    const int f = triFace_[(std::size_t)tri];
    return f >= 0 && f < Count() ? f : -1;
}
int MeshFaces::TriangleCountOf(int face) const {
    return face >= 0 && face < Count() ? faceStart_[(std::size_t)face + 1] - faceStart_[(std::size_t)face] : 0;
}
std::vector<int> MeshFaces::TrianglesOf(int face) const {
    if (face < 0 || face >= Count()) return {};
    return std::vector<int>(faceTris_.begin() + faceStart_[(std::size_t)face], faceTris_.begin() + faceStart_[(std::size_t)face + 1]);
}
// The faces of which every triangle is in `tris` (a list from SelectOps).
std::vector<char> MeshFaces::WholeFaces(const std::vector<int>& tris) const {
    std::vector<int> hits(polygons_.faces.size(), 0);
    for (int t : tris) { const int f = FaceOfTriangle(t); if (f >= 0) ++hits[(std::size_t)f]; }
    std::vector<char> on(polygons_.faces.size(), 0);
    for (std::size_t f = 0; f < on.size(); ++f) { const int n = TriangleCountOf((int)f); on[f] = n > 0 && hits[f] == n; }
    return on;
}

// ---- Faces as a short list ---------------------------------------------------------------------------
FaceList DescribeFaces(const Mesh& mesh, int first, int max, const Vec3& objectScale) {
    return MeshFaces(mesh).Describe(first, max, objectScale);
}

FaceList MeshFaces::Describe(int first, int max, const Vec3& objectScale) const {
    FaceList out;
    const Mesh& mesh = *mesh_;
    const PolyMesh& pm = polygons_;
    out.overBudget = overBudget_;
    out.totalFaces = Count();
    out.first = std::max(0, first);
    max = std::clamp(max, 1, kMaxFaceRows);
    if (out.first >= out.totalFaces) return out;
    const int end = (int)std::min((long long)out.totalFaces, (long long)out.first + max);
    const Vec3 scale = Finite(objectScale) ? objectScale : Vec3{1, 1, 1};
    const bool slots = mesh.HasSlots();
    out.faces.resize((std::size_t)(end - out.first));
    for (int f = out.first; f < end; ++f) {
        FaceInfo& info = out.faces[(std::size_t)(f - out.first)];
        const PolyFace& pf = pm.faces[(std::size_t)f];
        const Flat flat = MeasureFace(pm, f, scale);
        info.face = f;
        info.triangles = TrianglesOf(f);                         // only this page's faces are touched
        info.corners = pf.Size();
        info.centre = flat.centre; info.normal = flat.normal; info.area = flat.area;
        info.slot = slots ? pf.material : 0;
        if (pf.hasColor) { info.hasColour = true; info.colour = pf.color; }
        else if (slots && pf.material >= 0 && (std::size_t)pf.material < mesh.slotColors.size()) { info.hasColour = true; info.colour = mesh.slotColors[(std::size_t)pf.material]; }
    }
    return out;
}

// ---- Pick faces by rule ------------------------------------------------------------------------------
bool SideDirection(const std::string& side, Vec3& out) {
    std::string s = okay::str::LowerAscii(side);
    float sign = 1.0f;
    if (s.size() == 2 && (s[0] == '+' || s[0] == '-')) { sign = s[0] == '-' ? -1.0f : 1.0f; s.erase(0, 1); }
    if (s.size() != 1 || s[0] < 'x' || s[0] > 'z') return false;
    out = Vec3{0, 0, 0};
    out[s[0] - 'x'] = sign;
    return true;
}

namespace {
// Reads the whole rule before any work is done. False, with the reason, for a rule that cannot be read.
bool RuleReadable(const FaceRule& rule, Vec3& sideDir, std::string* error) {
    if (!rule.side.empty() && !SideDirection(rule.side, sideDir)) { Say(error, "The side must be one of +x, -x, +y, -y, +z, -z."); return false; }
    if (rule.useFacing && (!Finite(rule.facing) || !std::isfinite(rule.withinDegrees) || rule.facing.SqrMagnitude() < 1e-12f)) {
        Say(error, "The facing direction must be three numbers that are not all zero, and the angle a number of degrees."); return false;
    }
    if (rule.useBox && (!Finite(rule.boxMin) || !Finite(rule.boxMax))) { Say(error, "The box corners must be numbers."); return false; }
    if (rule.useArea && (!std::isfinite(rule.minArea) || !std::isfinite(rule.maxArea))) { Say(error, "The smallest and largest area must be numbers."); return false; }
    if (rule.similarTo >= 0 && !std::isfinite(rule.similarTolerance)) { Say(error, "How alike the faces must be has to be a number."); return false; }
    return true;
}
} // namespace

std::vector<int> PickFaces(const Mesh& mesh, const FaceRule& rule, std::vector<int>* faces, std::string* error) {
    Vec3 sideDir{0, 0, 0};
    if (!RuleReadable(rule, sideDir, error)) {                   // a rule that cannot be read costs no walk of the mesh
        if (faces) faces->clear();
        return {};
    }
    return MeshFaces(mesh).Pick(rule, faces, error);
}

std::vector<int> MeshFaces::Pick(const FaceRule& rule, std::vector<int>* faces, std::string* error) const {
    std::vector<int> out;
    if (faces) faces->clear();
    const Mesh& mesh = *mesh_;
    const PolyMesh& pm = polygons_;
    Vec3 sideDir{0, 0, 0};
    if (!RuleReadable(rule, sideDir, error)) return out;

    if (overBudget_) { Say(error, "The model has more triangles than the budget allows, so its faces were not worked out. Reduce the model first."); return out; }
    const int nf = Count();
    std::vector<char> keep((std::size_t)nf, 1);
    auto narrow = [&](const std::vector<char>& on) { for (int f = 0; f < nf; ++f) keep[(std::size_t)f] = keep[(std::size_t)f] && on[(std::size_t)f]; };
    const Vec3 one{1, 1, 1};
    std::vector<float> areas;                                    // polygon areas, worked out only when a part asks
    auto area = [&](int f) {
        if (areas.empty()) { areas.resize((std::size_t)nf); for (int i = 0; i < nf; ++i) areas[(std::size_t)i] = MeasureFace(pm, i, one).area; }
        return areas[(std::size_t)f];
    };

    if (rule.useFacing) narrow(WholeFaces(SelectByNormal(mesh, rule.facing, rule.withinDegrees)));
    if (!rule.side.empty()) {
        const int axis = sideDir.x != 0.0f ? 0 : sideDir.y != 0.0f ? 1 : 2;
        for (int f = 0; f < nf; ++f) {
            if (!keep[(std::size_t)f]) continue;
            const Vec3 n = pm.FaceNormal(f);
            const float along = n[axis] * sideDir[axis];
            keep[(std::size_t)f] = along > 0.0f && along >= std::fabs(n[(axis + 1) % 3]) - 1e-6f && along >= std::fabs(n[(axis + 2) % 3]) - 1e-6f;
        }
    }
    if (rule.useBox) {
        const float eps = 1e-6f;
        Vec3 lo, hi;
        for (int k = 0; k < 3; ++k) { lo[k] = std::min(rule.boxMin[k], rule.boxMax[k]) - eps; hi[k] = std::max(rule.boxMin[k], rule.boxMax[k]) + eps; }
        for (int f = 0; f < nf; ++f) {
            if (!keep[(std::size_t)f]) continue;
            int inside = 0;
            const std::vector<int>& v = pm.faces[(std::size_t)f].verts;
            for (int i : v) {
                const Vec3& c = pm.verts[(std::size_t)i];
                if (c.x >= lo.x && c.x <= hi.x && c.y >= lo.y && c.y <= hi.y && c.z >= lo.z && c.z <= hi.z) ++inside;
            }
            keep[(std::size_t)f] = rule.wholeInBox ? inside == (int)v.size() : inside > 0;
        }
    }
    if (rule.slot >= 0) {
        const bool slots = mesh.HasSlots();
        for (int f = 0; f < nf; ++f) keep[(std::size_t)f] = keep[(std::size_t)f] && (slots ? pm.faces[(std::size_t)f].material : 0) == rule.slot;
    }
    if (rule.similarTo >= 0) {
        const int ref = FaceOfTriangle(rule.similarTo);
        if (ref < 0) { Say(error, "The face to compare with does not exist (the triangle number is not part of a face)."); return out; }
        if (rule.similarKind == SimilarKind::Area) {             // the area of the whole face, as a person sees it
            const float want = area(ref), tol = std::max(0.0f, rule.similarTolerance);
            for (int f = 0; f < nf; ++f) keep[(std::size_t)f] = keep[(std::size_t)f] && std::fabs(area(f) - want) <= want * tol + 1e-9f;
        } else {
            narrow(WholeFaces(SelectSimilar(mesh, TrianglesOf(ref), rule.similarKind, rule.similarTolerance)));
        }
    }
    if (rule.connectedTo >= 0) {
        if (FaceOfTriangle(rule.connectedTo) < 0) { Say(error, "The part to pick does not exist (the triangle number is not part of a face)."); return out; }
        std::vector<int> part;
        for (const std::vector<int>& loose : LooseParts(mesh))
            if (std::binary_search(loose.begin(), loose.end(), rule.connectedTo)) { part = loose; break; }
        narrow(WholeFaces(part));
    }
    if (rule.useArea)
        for (int f = 0; f < nf; ++f)
            keep[(std::size_t)f] = keep[(std::size_t)f] && area(f) >= rule.minArea && (rule.maxArea < 0.0f || area(f) <= rule.maxArea);
    if (!rule.part.empty()) {   // faces of a named part (Mesh::triPart): "leg" picks leg/0 ... leg/3 too
        std::vector<char> in((std::size_t)nf, 0);
        const std::string& want = rule.part;
        for (std::size_t t = 0; t < triFace_.size(); ++t) {
            const int f = triFace_[t];
            if (f < 0 || f >= nf) continue;
            const std::string name = mesh.PartNameOf((int)t);
            if (name == want || (name.size() > want.size() && name.compare(0, want.size(), want) == 0 && name[want.size()] == '/')) in[(std::size_t)f] = 1;
        }
        narrow(in);
    }

    for (std::size_t t = 0; t < triFace_.size(); ++t) {
        const int f = triFace_[t];
        if (f >= 0 && f < nf && keep[(std::size_t)f]) out.push_back((int)t);
    }
    if (faces) for (int f = 0; f < nf; ++f) if (keep[(std::size_t)f]) faces->push_back(f);
    return out;
}

// ---- Summary -----------------------------------------------------------------------------------------
MeshSummary SummariseMesh(const Mesh& mesh, const Vec3& objectScale) {
    MeshSummary s;
    const Vec3 scale = Finite(objectScale) ? objectScale : Vec3{1, 1, 1};
    const MeshFaces p(mesh);
    const PolyMesh& pm = p.Polygons();
    s.overBudget = p.OverBudget();
    s.vertices = (int)mesh.vertices.size();
    s.triangles = mesh.TriangleCount();
    s.faces = p.Count();
    s.threeSided = pm.CountFaces(3);
    s.fourSided = pm.CountFaces(4);
    s.manySided = pm.CountNgons();
    Vec3 lo, hi;
    mesh.Bounds(lo, hi);
    lo = lo * scale; hi = hi * scale;
    for (int k = 0; k < 3; ++k) if (lo[k] > hi[k]) std::swap(lo[k], hi[k]);   // a mirrored (negative) scale
    s.boundsMin = lo; s.boundsMax = hi;
    const Measurement m = MeasureMesh(mesh, scale);
    s.size = m.size; s.area = m.area; s.volume = m.volume;
    const Vec3 middle = (lo + hi) * 0.5f;
    s.pivotFromCentre = -middle;
    s.pivotFromBottom = Vec3{-middle.x, -lo.y, -middle.z};
    s.hasSlots = mesh.HasSlots();
    s.hasFaceColours = mesh.HasFaceColors();
    s.hasVertexColours = mesh.HasVertexColors();
    s.hasPictureWrap = mesh.HasCornerUVs() || (!mesh.uvs.empty() && mesh.uvs.size() == mesh.vertices.size());
    if (s.hasSlots) {
        std::map<int, SlotColourUse> use;
        for (int f = 0; f < p.Count(); ++f) {
            const int slot = pm.faces[(std::size_t)f].material;
            SlotColourUse& u = use[slot];
            u.slot = slot;
            ++u.faces;
            u.triangles += p.TriangleCountOf(f);
            if (slot >= 0 && (std::size_t)slot < mesh.slotColors.size()) u.colour = mesh.slotColors[(std::size_t)slot];
        }
        for (const auto& kv : use) s.slots.push_back(kv.second);
    }
    return s;
}

std::string MeshSummary::Text() const {
    char buf[240];
    if (overBudget) {
        std::snprintf(buf, sizeof buf, "%d triangles, over the budget, so the faces were not counted; size %.3f x %.3f x %.3f", triangles, size.x, size.y, size.z);
        return buf;
    }
    std::snprintf(buf, sizeof buf, "%d faces (%d triangles), size %.3f x %.3f x %.3f, %d slot%s in use", faces, triangles,
                  size.x, size.y, size.z, (int)slots.size(), slots.size() == 1 ? "" : "s");
    return buf;
}

// ---- Health report -----------------------------------------------------------------------------------
namespace {
std::string Words(const char* format, int a, int b = 0) {
    char buf[320];
    std::snprintf(buf, sizeof buf, format, a, b);
    return buf;
}
// "1 part" / "3 parts".
std::string Count(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
// The first `max` different numbers of a list, rising.
std::vector<int> Samples(std::vector<int> all, int max) {
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    if ((int)all.size() > max) all.resize((std::size_t)std::max(0, max));
    return all;
}
} // namespace

namespace {

// ---- The last three checks (plain geometry; see MeshDescribe.hpp) ----
Vec3 Corner(const Mesh& m, int t, int k) { return m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]]; }

// Triangles that are an exact double of an earlier one (the same three places, wound the same way): the later ones.
// A back-to-back pair (the same places wound the other way) is a two-sided sheet on purpose (a leaf, a card), not a double.
std::vector<int> DoubledTriangles(const Mesh& m) {
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    const float size = std::max(1e-6f, std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z)));
    const double steps = 1e5 / (double)size;
    std::map<std::array<std::int64_t, 9>, int> seen;
    std::vector<int> out;
    for (int t = 0; t < m.TriangleCount(); ++t) {
        if (!m.TriangleUsable(t)) continue;
        std::array<PositionKey, 3> k{KeyOfPosition(Corner(m, t, 0), steps), KeyOfPosition(Corner(m, t, 1), steps), KeyOfPosition(Corner(m, t, 2), steps)};
        // Start the loop at its lowest corner and keep its order, so the winding stays part of the key.
        auto less = [](const PositionKey& a, const PositionKey& b) { return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); };
        const int first = less(k[1], k[0]) ? (less(k[2], k[1]) ? 2 : 1) : (less(k[2], k[0]) ? 2 : 0);
        std::rotate(k.begin(), k.begin() + first, k.end());
        const std::array<std::int64_t, 9> key{k[0].x, k[0].y, k[0].z, k[1].x, k[1].y, k[1].z, k[2].x, k[2].y, k[2].z};
        if (!seen.emplace(key, t).second) out.push_back(t);
    }
    return out;
}

// Triangles in one plane, facing the same way, whose insides overlap: they fight for the same place on screen.
// Back-to-back faces (two parts that touch, a two-sided sheet) face opposite ways and are not counted. Triangles go
// into buckets by their plane (the unit facing and the distance of the plane from the middle, rounded); within a
// bucket every pair is tested with the separating-axis test in the plane (the three edge normals of each triangle).
// Touching along an edge or at a corner is not an overlap: the overlap must be deeper than 1e-4 of the model's size.
std::vector<int> OverlappingTriangles(const Mesh& m) {
    const int nt = m.TriangleCount();
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    const float size = std::max(1e-6f, std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z)));
    const float eps = size * 1e-4f;
    const Vec3 mid = (lo + hi) * 0.5f;
    struct Key { std::int64_t a, b, c, d; bool operator<(const Key& o) const { return std::tie(a, b, c, d) < std::tie(o.a, o.b, o.c, o.d); } };
    std::map<Key, std::vector<int>> buckets;
    std::vector<Vec3> normal((std::size_t)nt);
    for (int t = 0; t < nt; ++t) {
        if (!m.TriangleUsable(t)) continue;
        const Vec3 a = Corner(m, t, 0) - mid;
        Vec3 n = Vec3::Cross(Corner(m, t, 1) - Corner(m, t, 0), Corner(m, t, 2) - Corner(m, t, 0));
        const float len = n.Magnitude();
        if (!(len > 1e-12f)) continue;
        n = n * (1.0f / len);
        const Vec3 u = n;
        normal[(std::size_t)t] = n;
        const double q = 200.0;   // facing to about 0.3 degrees
        buckets[{(std::int64_t)std::llround(u.x * q), (std::int64_t)std::llround(u.y * q), (std::int64_t)std::llround(u.z * q),
                 (std::int64_t)std::llround((double)Vec3::Dot(u, a) / (double)(eps * 4.0f))}].push_back(t);
    }
    std::vector<char> hit((std::size_t)nt, 0);
    long long budget = 4000000;
    auto separated = [&](int s, int t, const Vec3& n) {
        // Axes: in the plane, perpendicular to each edge of both triangles.
        for (int which = 0; which < 2; ++which) {
            const int owner = which == 0 ? s : t;
            for (int k = 0; k < 3; ++k) {
                const Vec3 e = Corner(m, owner, (k + 1) % 3) - Corner(m, owner, k);
                Vec3 axis = Vec3::Cross(n, e);
                const float len = axis.Magnitude();
                if (!(len > 1e-12f)) continue;
                axis = axis * (1.0f / len);
                float a0 = 1e30f, a1 = -1e30f, b0 = 1e30f, b1 = -1e30f;
                for (int c = 0; c < 3; ++c) {
                    // Measured from the model's middle, so a model far from 0,0,0 keeps its small differences.
                    const float pa = Vec3::Dot(Corner(m, s, c) - mid, axis), pb = Vec3::Dot(Corner(m, t, c) - mid, axis);
                    a0 = std::min(a0, pa); a1 = std::max(a1, pa); b0 = std::min(b0, pb); b1 = std::max(b1, pb);
                }
                if (std::min(a1, b1) - std::max(a0, b0) <= eps) return true;   // apart, or only touching
            }
        }
        return false;
    };
    for (const auto& kv : buckets) {
        const std::vector<int>& list = kv.second;
        for (std::size_t i = 0; i < list.size() && budget > 0; ++i)
            for (std::size_t j = i + 1; j < list.size() && budget > 0; ++j, --budget) {
                const int s = list[i], t = list[j];
                if (hit[(std::size_t)s] && hit[(std::size_t)t]) continue;
                if (!separated(s, t, normal[(std::size_t)s])) hit[(std::size_t)s] = hit[(std::size_t)t] = 1;
            }
    }
    std::vector<int> out;
    for (int t = 0; t < nt; ++t) if (hit[(std::size_t)t]) out.push_back(t);
    return out;
}

// Edges (corners joined by place) that two triangles both run in the same direction. `edges` gets their number;
// the answer is one triangle of each.
std::vector<int> FlippedNeighbourTriangles(const Mesh& m, int* edges) {
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    const float size = std::max(1e-6f, std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z)));
    const double steps = 1e5 / (double)size;
    std::unordered_map<PositionKey, int, PositionKeyHash> idOf;
    auto id = [&](const Vec3& p) { return idOf.emplace(KeyOfPosition(p, steps), (int)idOf.size()).first->second; };
    std::map<std::pair<int, int>, std::vector<int>> runs;   // directed edge -> triangles running it
    for (int t = 0; t < m.TriangleCount(); ++t) {
        if (!m.TriangleUsable(t)) continue;
        const int v[3] = {id(Corner(m, t, 0)), id(Corner(m, t, 1)), id(Corner(m, t, 2))};
        if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;
        for (int k = 0; k < 3; ++k) runs[{v[k], v[(k + 1) % 3]}].push_back(t);
    }
    int count = 0;
    std::vector<int> out;
    for (const auto& kv : runs) {
        // A doubled triangle runs every edge twice the same way: that is an overlap (the row above), not a flip.
        if (kv.second.size() < 2 || runs.count({kv.first.second, kv.first.first})) continue;
        ++count;
        out.push_back(kv.second[1]);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    if (edges) *edges = count;
    return out;
}

struct UvStretch {
    bool hasUvs = false;
    float angleError = 0.0f;
    std::vector<int> stretched;
};
// Per triangle: picture area / surface area against its piece's ratio (see below); a triangle more than `limit` times
// off, flat in the picture, or turned over against most of its neighbours in the picture (the triangles that share
// one of its edges with the same picture places: a fold) counts. A whole piece laid mirrored is fine (box wraps do it). The angle error is the mean absolute
// difference between each corner's angle on the surface and in the picture.
UvStretch MeasureUvStretch(const Mesh& m, float limit) {
    UvStretch r;
    const bool corner = m.HasCornerUVs();
    r.hasUvs = corner || m.HasUVs();
    if (!r.hasUvs) return r;
    if (!(limit > 1.0f) || !std::isfinite(limit)) limit = 4.0f;
    const int nt = m.TriangleCount();
    auto uvOf = [&](int t, int k) { return corner ? m.cornerUVs[(std::size_t)t * 3 + k] : m.uvs[(std::size_t)m.triangles[(std::size_t)t * 3 + k]]; };
    std::vector<double> area3((std::size_t)nt, 0.0), areaUv((std::size_t)nt, 0.0), aniso((std::size_t)nt, 1.0);
    double sum3 = 0, sumUv = 0, angleSum = 0;
    int angleCount = 0, positive = 0, negative = 0;
    auto angleAt = [](double ax, double ay, double bx, double by) {
        const double la = std::sqrt(ax * ax + ay * ay), lb = std::sqrt(bx * bx + by * by);
        if (!(la > 0) || !(lb > 0)) return -1.0;
        return std::acos(std::clamp((ax * bx + ay * by) / (la * lb), -1.0, 1.0));
    };
    for (int t = 0; t < nt; ++t) {
        if (!m.TriangleUsable(t)) continue;
        const Vec3 a = Corner(m, t, 0), b = Corner(m, t, 1), c = Corner(m, t, 2);
        area3[(std::size_t)t] = 0.5 * (double)Vec3::Cross(b - a, c - a).Magnitude();
        const Vec2 ua = uvOf(t, 0), ub = uvOf(t, 1), uc = uvOf(t, 2);
        const double signedUv = 0.5 * ((double)(ub.x - ua.x) * (uc.y - ua.y) - (double)(uc.x - ua.x) * (ub.y - ua.y));
        areaUv[(std::size_t)t] = signedUv;
        if (signedUv > 0) ++positive; else if (signedUv < 0) ++negative;
        sum3 += area3[(std::size_t)t];
        sumUv += std::fabs(signedUv);
        if (area3[(std::size_t)t] <= 0) continue;
        {   // How unevenly the wrap stretches this triangle: the ratio of the two singular values of the map from the
            // triangle's own flat frame to the picture (1 = the same stretch every way; texture stretch as in Sander,
            // Snyder, Gortler and Hoppe, "Texture Mapping Progressive Meshes", 2001).
            const Vec3 e1 = b - a, e2 = c - a;
            const double l1 = e1.Magnitude();
            const Vec3 x = e1 * (float)(1.0 / l1);
            const double px2 = Vec3::Dot(e2, x), py2 = (e2 - x * (float)px2).Magnitude();
            if (l1 > 0 && py2 > 0) {
                // J * [[l1, px2], [0, py2]] = [[q1x, q2x], [q1y, q2y]]
                const double q1x = ub.x - ua.x, q1y = ub.y - ua.y, q2x = uc.x - ua.x, q2y = uc.y - ua.y;
                const double j00 = q1x / l1, j10 = q1y / l1;
                const double j01 = (q2x - j00 * px2) / py2, j11 = (q2y - j10 * px2) / py2;
                const double E = j00 * j00 + j10 * j10, F = j00 * j01 + j10 * j11, G = j01 * j01 + j11 * j11;
                const double root = std::sqrt((E - G) * (E - G) + 4.0 * F * F);
                const double big = std::sqrt(std::max(0.0, (E + G + root) * 0.5)), small = std::sqrt(std::max(0.0, (E + G - root) * 0.5));
                aniso[(std::size_t)t] = small > 0 ? big / small : 1e30;
            }
        }
        // Corner angles: on the surface (3D) and in the picture (2D).
        const Vec3 p[3] = {a, b, c};
        const Vec2 q[3] = {ua, ub, uc};
        for (int k = 0; k < 3; ++k) {
            const Vec3 e1 = p[(k + 1) % 3] - p[k], e2 = p[(k + 2) % 3] - p[k];
            const double l1 = e1.Magnitude(), l2 = e2.Magnitude();
            if (!(l1 > 0) || !(l2 > 0)) continue;
            const double surf = std::acos(std::clamp((double)Vec3::Dot(e1, e2) / (l1 * l2), -1.0, 1.0));
            const double pic = angleAt(q[(k + 1) % 3].x - q[k].x, q[(k + 1) % 3].y - q[k].y, q[(k + 2) % 3].x - q[k].x, q[(k + 2) % 3].y - q[k].y);
            if (pic < 0) continue;
            angleSum += std::fabs(surf - pic) * 180.0 / 3.14159265358979;
            ++angleCount;
        }
    }
    r.angleError = angleCount ? (float)(angleSum / angleCount) : 0.0f;
    if (!(sum3 > 0)) return r;
    const double density = sumUv / sum3;
    (void)positive; (void)negative;
    // Neighbours in the picture: triangles that share an edge on the model (its two places, rounded to the model's
    // size) with the same two picture places (rounded to 1e-6), either way round. Faces of a tiling wrap that only
    // happen to use the same picture places elsewhere on the model are not neighbours.
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    const double steps = 1e5 / (double)std::max(1e-6f, std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z)));
    using EdgeKey = std::array<std::int64_t, 10>;
    auto uvKey = [&](int t, int k) {
        const int k2 = (k + 1) % 3;
        const Vec2 a = uvOf(t, k), b = uvOf(t, k2);
        const PositionKey pa = KeyOfPosition(Corner(m, t, k), steps), pb = KeyOfPosition(Corner(m, t, k2), steps);
        EdgeKey e{std::llround((double)a.x * 1e6), std::llround((double)a.y * 1e6), pa.x, pa.y, pa.z,
                  std::llround((double)b.x * 1e6), std::llround((double)b.y * 1e6), pb.x, pb.y, pb.z};
        if (std::lexicographical_compare(e.begin() + 5, e.end(), e.begin(), e.begin() + 5)) std::rotate(e.begin(), e.begin() + 5, e.end());
        return e;
    };
    std::map<EdgeKey, std::vector<int>> uvEdges;
    for (int t = 0; t < nt; ++t) {
        if (!m.TriangleUsable(t) || areaUv[(std::size_t)t] == 0.0) continue;
        for (int k = 0; k < 3; ++k) uvEdges[uvKey(t, k)].push_back(t);
    }
    auto turnedAgainstNeighbours = [&](int t) {
        int same = 0, other = 0;
        for (int k = 0; k < 3; ++k) {
            const auto it = uvEdges.find(uvKey(t, k));
            if (it == uvEdges.end()) continue;
            for (int u : it->second) {
                if (u == t) continue;
                ((areaUv[(std::size_t)u] > 0) == (areaUv[(std::size_t)t] > 0) ? same : other) += 1;
            }
        }
        return other > same;
    };
    // Pieces of the picture wrap (triangles joined by an edge with the same picture places): each piece is judged
    // against its own density, so pieces laid at different scales on purpose (a tiling wrap per part) are fine.
    std::vector<int> piece((std::size_t)nt);
    for (int t = 0; t < nt; ++t) piece[(std::size_t)t] = t;
    std::function<int(int)> root = [&](int t) { while (piece[(std::size_t)t] != t) t = piece[(std::size_t)t] = piece[(std::size_t)piece[(std::size_t)t]]; return t; };
    for (const auto& kv : uvEdges)
        for (std::size_t i = 1; i < kv.second.size(); ++i) piece[(std::size_t)root(kv.second[i])] = root(kv.second[0]);
    std::vector<double> piece3((std::size_t)nt, 0.0), pieceUv((std::size_t)nt, 0.0);
    for (int t = 0; t < nt; ++t) { piece3[(std::size_t)root(t)] += area3[(std::size_t)t]; pieceUv[(std::size_t)root(t)] += std::fabs(areaUv[(std::size_t)t]); }
    for (int t = 0; t < nt; ++t) {
        if (!(area3[(std::size_t)t] > sum3 * 1e-9)) continue;   // a face with no area is the zero_area row's
        const double uv = areaUv[(std::size_t)t];
        const int p = root(t);
        const double pieceDensity = piece3[(std::size_t)p] > 0 ? pieceUv[(std::size_t)p] / piece3[(std::size_t)p] : density;
        const double ratio = pieceDensity > 0 ? std::fabs(uv) / area3[(std::size_t)t] / pieceDensity : 0.0;
        const bool flatInPicture = std::fabs(uv) <= sumUv * 1e-9;
        const bool turned = uv != 0.0 && turnedAgainstNeighbours(t);
        if (flatInPicture || turned || ratio > limit || ratio < 1.0 / limit || aniso[(std::size_t)t] > limit) r.stretched.push_back(t);
    }
    return r;
}
} // namespace

// ---- High-detail checks (our own geometry) -----------------------------------------------------------------
// Corners joined by place (1e-5 of a unit), so triangles that meet at a UV seam count as neighbours.
std::vector<int> WeldIds(const Mesh& m) {
    std::unordered_map<PositionKey, int, PositionKeyHash> ids;
    ids.reserve(m.vertices.size() * 2 + 1);
    std::vector<int> out(m.vertices.size());
    for (std::size_t i = 0; i < m.vertices.size(); ++i) out[i] = ids.emplace(KeyOfPosition(m.vertices[i], 1e5), (int)ids.size()).first->second;
    return out;
}
// Does the segment p-q cross the inside of triangle a, b, c? (The plane crossing of the segment, then the three
// edge sides of the crossing point; touching at a corner or along an edge does not count.)
bool SegmentCrossesTriangle(const Vec3& p, const Vec3& q, const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 n = Vec3::Cross(b - a, c - a);
    const float dp = Vec3::Dot(p - a, n), dq = Vec3::Dot(q - a, n);
    const float scale = n.Magnitude() * ((q - p).Magnitude() + 1e-30f);
    if (!(scale > 0.0f)) return false;
    if ((dp > 1e-6f * scale && dq > 1e-6f * scale) || (dp < -1e-6f * scale && dq < -1e-6f * scale)) return false;   // both on one side
    if (std::fabs(dp - dq) <= 1e-12f * scale) return false;                                                  // in the plane: not judged
    const float t = dp / (dp - dq);
    if (t <= 1e-5f || t >= 1.0f - 1e-5f) return false;
    const Vec3 x = p + (q - p) * t;
    const float e = 1e-6f * n.SqrMagnitude();
    return Vec3::Dot(Vec3::Cross(b - a, x - a), n) > e && Vec3::Dot(Vec3::Cross(c - b, x - b), n) > e && Vec3::Dot(Vec3::Cross(a - c, x - c), n) > e;
}
// Triangles that pass through another triangle that is not their neighbour (sharing no corner place). A grid of cells
// about two edges wide; each pair is tested once, in the cell that holds the low corner of the overlap of their boxes.
std::vector<int> SelfIntersectingTriangles(const Mesh& m, const std::vector<int>& weld, long long maxPairs, std::vector<std::pair<int, int>>* crossingPairs) {
    const int nt = m.TriangleCount();
    std::vector<int> out;
    if (nt < 2) return out;
    double edgeSum = 0; long long edges = 0;
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    std::vector<Vec3> bl((std::size_t)nt), bh((std::size_t)nt);
    for (int t = 0; t < nt; ++t) {
        const Vec3& a = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3]];
        const Vec3& b = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 1]];
        const Vec3& c = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 2]];
        bl[(std::size_t)t] = Vec3{std::fmin(a.x, std::fmin(b.x, c.x)), std::fmin(a.y, std::fmin(b.y, c.y)), std::fmin(a.z, std::fmin(b.z, c.z))};
        bh[(std::size_t)t] = Vec3{std::fmax(a.x, std::fmax(b.x, c.x)), std::fmax(a.y, std::fmax(b.y, c.y)), std::fmax(a.z, std::fmax(b.z, c.z))};
        edgeSum += (double)((b - a).Magnitude() + (c - b).Magnitude() + (a - c).Magnitude()); edges += 3;
    }
    const Vec3 ext = hi - lo;
    float cell = (float)(2.0 * edgeSum / (double)std::max<long long>(1, edges));
    const float longest = std::fmax(ext.x, std::fmax(ext.y, ext.z));
    cell = std::fmax(cell, longest / 512.0f);
    if (!(cell > 0.0f)) return out;
    auto idx = [&](float v, float o) { return (long long)std::floor((v - o) / cell); };
    auto key = [](long long x, long long y, long long z) { return ((std::uint64_t)(x & 0x1FFFFF) << 42) | ((std::uint64_t)(y & 0x1FFFFF) << 21) | (std::uint64_t)(z & 0x1FFFFF); };
    std::unordered_map<std::uint64_t, std::vector<int>> cells;
    for (int t = 0; t < nt; ++t)
        for (long long x = idx(bl[(std::size_t)t].x, lo.x); x <= idx(bh[(std::size_t)t].x, lo.x); ++x)
            for (long long y = idx(bl[(std::size_t)t].y, lo.y); y <= idx(bh[(std::size_t)t].y, lo.y); ++y)
                for (long long z = idx(bl[(std::size_t)t].z, lo.z); z <= idx(bh[(std::size_t)t].z, lo.z); ++z) cells[key(x, y, z)].push_back(t);
    std::vector<char> hit((std::size_t)nt, 0);
    long long pairs = 0;
    for (const auto& kv : cells) {
        const std::vector<int>& list = kv.second;
        for (std::size_t i = 0; i < list.size(); ++i)
            for (std::size_t j = i + 1; j < list.size(); ++j) {
                const int s = list[i], u = list[j];
                const Vec3 ol{std::fmax(bl[(std::size_t)s].x, bl[(std::size_t)u].x), std::fmax(bl[(std::size_t)s].y, bl[(std::size_t)u].y), std::fmax(bl[(std::size_t)s].z, bl[(std::size_t)u].z)};
                const Vec3 oh{std::fmin(bh[(std::size_t)s].x, bh[(std::size_t)u].x), std::fmin(bh[(std::size_t)s].y, bh[(std::size_t)u].y), std::fmin(bh[(std::size_t)s].z, bh[(std::size_t)u].z)};
                if (ol.x > oh.x || ol.y > oh.y || ol.z > oh.z) continue;                     // boxes apart
                if (key(idx(ol.x, lo.x), idx(ol.y, lo.y), idx(ol.z, lo.z)) != kv.first) continue;   // tested in another cell
                bool shares = false;
                for (int k = 0; k < 3 && !shares; ++k) for (int l = 0; l < 3; ++l)
                    if (weld[(std::size_t)m.triangles[(std::size_t)s * 3 + k]] == weld[(std::size_t)m.triangles[(std::size_t)u * 3 + l]]) { shares = true; break; }
                if (shares) continue;
                if (++pairs > maxPairs) goto done;
                const Vec3* A[3]; const Vec3* B[3];
                for (int k = 0; k < 3; ++k) { A[k] = &m.vertices[(std::size_t)m.triangles[(std::size_t)s * 3 + k]]; B[k] = &m.vertices[(std::size_t)m.triangles[(std::size_t)u * 3 + k]]; }
                bool cross = false;
                for (int k = 0; k < 3 && !cross; ++k) cross = SegmentCrossesTriangle(*A[k], *A[(k + 1) % 3], *B[0], *B[1], *B[2]) || SegmentCrossesTriangle(*B[k], *B[(k + 1) % 3], *A[0], *A[1], *A[2]);
                if (cross) { hit[(std::size_t)s] = 1; hit[(std::size_t)u] = 1; if (crossingPairs) crossingPairs->push_back({std::min(s, u), std::max(s, u)}); }
            }
    }
done:
    for (int t = 0; t < nt; ++t) if (hit[(std::size_t)t]) out.push_back(t);
    return out;
}
namespace {
// Triangles with a corner angle below `degrees` (but with an area: those are zero_area_faces).
std::vector<int> ThinTriangles(const Mesh& m, float degrees, float minArea) {
    std::vector<int> out;
    const float cosLimit = std::cos(degrees * 3.14159265f / 180.0f);
    for (int t = 0; t < m.TriangleCount(); ++t) {
        const Vec3 p[3] = {m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3]], m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 1]], m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 2]]};
        if (Vec3::Cross(p[1] - p[0], p[2] - p[0]).Magnitude() * 0.5f <= minArea) continue;
        for (int k = 0; k < 3; ++k) {
            const Vec3 u = p[(k + 1) % 3] - p[k], v = p[(k + 2) % 3] - p[k];
            const float lu = u.Magnitude(), lv = v.Magnitude();
            if (lu > 0 && lv > 0 && Vec3::Dot(u, v) / (lu * lv) > cosLimit) { out.push_back(t); break; }
        }
    }
    return out;
}
// Corners (joined by place) that stick out of their ring of neighbours: the distance from the middle (mean) of the
// neighbours is more than `ratio` times the ring's own size (the neighbours' mean distance from that middle). Returns one triangle at each such corner; `count` gets the corners.
std::vector<int> SpikeTriangles(const Mesh& m, const std::vector<int>& weld, float ratio, int* count) {
    int nw = 0;
    for (int w : weld) nw = std::max(nw, w + 1);
    std::vector<Vec3> at((std::size_t)nw);
    for (std::size_t i = 0; i < weld.size(); ++i) at[(std::size_t)weld[i]] = m.vertices[i];
    std::vector<std::vector<int>> nb((std::size_t)nw);
    std::vector<int> triAt((std::size_t)nw, -1);
    for (int t = 0; t < m.TriangleCount(); ++t)
        for (int k = 0; k < 3; ++k) {
            const int a = weld[(std::size_t)m.triangles[(std::size_t)t * 3 + k]], b = weld[(std::size_t)m.triangles[(std::size_t)t * 3 + (k + 1) % 3]];
            if (a == b) continue;
            nb[(std::size_t)a].push_back(b); nb[(std::size_t)b].push_back(a);
            if (triAt[(std::size_t)a] < 0) triAt[(std::size_t)a] = t;
        }
    std::vector<int> out;
    int n = 0;
    for (int v = 0; v < nw; ++v) {
        std::vector<int>& l = nb[(std::size_t)v];
        std::sort(l.begin(), l.end()); l.erase(std::unique(l.begin(), l.end()), l.end());
        if (l.size() < 3) continue;
        Vec3 mean{0, 0, 0}; float ring = 0;
        for (int o : l) mean += at[(std::size_t)o];
        mean = mean * (1.0f / (float)l.size());
        for (int o : l) ring += (at[(std::size_t)o] - mean).Magnitude();
        ring /= (float)l.size();
        if (ring > 0 && (at[(std::size_t)v] - mean).Magnitude() > ratio * ring) { ++n; if (triAt[(std::size_t)v] >= 0) out.push_back(triAt[(std::size_t)v]); }
    }
    std::sort(out.begin(), out.end()); out.erase(std::unique(out.begin(), out.end()), out.end());
    if (count) *count = n;
    return out;
}
} // namespace

namespace {

/// The shape rows (limits.shapeChecks): thin_walls, tiny_features, shading_breaks, pivot, texel_density.
template <class Add>
void ShapeRows(const Mesh& mesh, const MeshCheckLimits& limits, MeshCheckReport& r, Add& add) {
    const int nt = mesh.TriangleCount();
    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
    mesh.Bounds(lo, hi);
    const Vec3 size = hi - lo;
    const float longest = std::max(size.x, std::max(size.y, size.z)), diagonal = size.Magnitude();
    const float sliver = 1e-6f * longest * longest;   // a triangle with less area than this (twice) has no reliable facing
    char num[64];

    // thin_walls: one ray straight in from the middle of each triangle (spread over at most 2,000), meeting the back of
    // the same wall (a face pointing the other way) nearer than the limit.
    std::vector<int> thin;
    const float wall = std::isfinite(limits.minWall) && limits.minWall > 0 ? limits.minWall : 0.005f * longest;
    int looked = 0;
    if (limits.allowOpenEdges) {
        add("thin_walls", 0, true, "Not judged: the model is meant to be open (sheets have no inside).");
    } else {
        const int step = std::max(1, nt / 2000);
        for (int t = 0; t < nt; t += step) {
            if (!mesh.TriangleUsable(t)) continue;
            const Vec3 a = Corner(mesh, t, 0), b = Corner(mesh, t, 1), c = Corner(mesh, t, 2);
            const Vec3 n = Vec3::Cross(b - a, c - a);
            const float len = n.Magnitude();
            if (len <= sliver) continue;
            const Vec3 dir = n * (-1.0f / len), mid = (a + b + c) * (1.0f / 3.0f);
            ++looked;
            const RayHit hit = RayMeshHit(mesh, mid + dir * (1e-4f * longest), dir);
            if (!hit.found || hit.tri == t || hit.t + 1e-4f * longest >= wall) continue;
            // RayMeshHit turns its normal to face the ray: the hit face's own facing says whether it is the wall's back.
            const Vec3 hn = Vec3::Cross(Corner(mesh, hit.tri, 1) - Corner(mesh, hit.tri, 0), Corner(mesh, hit.tri, 2) - Corner(mesh, hit.tri, 0));
            const float hl = hn.Magnitude();
            if (hl > 1e-12f && Vec3::Dot(hn, dir) / hl > 0.5f) thin.push_back(t);
        }
        r.thinWallFaces = (int)thin.size() * step;
        std::snprintf(num, sizeof num, "%.3g", (double)wall);
        add("thin_walls", r.thinWallFaces, thin.empty(),
            thin.empty() ? std::string("No wall is thinner than ") + num + Words(" units (%d places looked at).", looked)
                         : Words("%d triangles sit on a wall thinner than ", r.thinWallFaces) + num + " units (the back of the wall is right behind them): too thin to show or print well. Thicken it (op offset or hollow_solid) or make it one sheet.",
            thin);
    }

    // tiny_features: separate pieces much smaller than the model.
    std::vector<int> tiny;
    const float share = std::isfinite(limits.tinyShare) && limits.tinyShare > 0 ? limits.tinyShare : 0.01f;
    for (const std::vector<int>& part : LooseParts(mesh)) {
        if (part.empty()) continue;
        Vec3 plo = Corner(mesh, part[0], 0), phi = plo;
        for (int t : part)
            for (int k = 0; k < 3; ++k) { const Vec3 p = Corner(mesh, t, k); plo = Vec3::Min(plo, p); phi = Vec3::Max(phi, p); }
        if ((phi - plo).Magnitude() < share * diagonal) tiny.push_back(part[0]);
    }
    r.tinyFeatures = (int)tiny.size();
    add("tiny_features", r.tinyFeatures, tiny.empty(),
        tiny.empty() ? std::string("No separate piece is a speck against the model.")
                     : Words("%d separate pieces are smaller than ", r.tinyFeatures) + std::to_string((int)std::lround(share * 100)) + "% of the model across (specks or stray bits). Delete them, or join them to the part they belong to.",
        tiny);

    // shading_breaks: a corner facing far from its face: smooth shading carried across a hard edge.
    std::vector<int> breaks;
    if (mesh.HasNormals()) {
        for (int t = 0; t < nt; ++t) {
            if (!mesh.TriangleUsable(t)) continue;
            const Vec3 a = Corner(mesh, t, 0), b = Corner(mesh, t, 1), c = Corner(mesh, t, 2);
            const Vec3 n = Vec3::Cross(b - a, c - a);
            const float len = n.Magnitude();
            if (len <= sliver) continue;
            for (int k = 0; k < 3; ++k) {
                const Vec3 vn = mesh.normals[(std::size_t)mesh.triangles[(std::size_t)t * 3 + k]];
                const float vl = vn.Magnitude();
                if (vl > 1e-12f && Vec3::Dot(vn, n) / (vl * len) < 0.5f) { breaks.push_back(t); break; }
            }
        }
    }
    r.shadingBreaks = (int)breaks.size();
    add("shading_breaks", r.shadingBreaks, breaks.empty(),
        !mesh.HasNormals() ? std::string("Not judged: the model has no facings of its own (it is shaded by its faces).")
        : breaks.empty() ? std::string("Smooth shading stays on smooth surfaces: no corner faces more than 60 degrees away from its face.")
                         : Words("%d triangles are shaded smooth across a hard edge (a corner facing more than 60 degrees from its face), which shows as dark smears. Shade it by angle (model.fix does), or mark the hard edges (op crease).", r.shadingBreaks),
        breaks);

    // pivot: at the middle of the bottom (things that stand) or the centre (things that spin or float).
    const Vec3 bottom{(lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f}, centre = (lo + hi) * 0.5f;
    const float tol = 0.05f * std::max(diagonal, 1e-6f);
    r.pivotOff = nt > 0 && bottom.Magnitude() > tol && centre.Magnitude() > tol;
    std::snprintf(num, sizeof num, "%.3g, %.3g, %.3g", (double)-bottom.x, (double)-bottom.y, (double)-bottom.z);
    add("pivot", r.pivotOff ? 1 : 0, !r.pivotOff,
        r.pivotOff ? std::string("The pivot (0,0,0) is neither at the middle of the bottom nor at the centre; it sits ") + num +
                         " units from the middle of the bottom. Fine for a door on its hinge; otherwise move it (model.fix puts it at the middle of the bottom)."
                   : std::string(bottom.Magnitude() <= tol ? "The pivot is at the middle of the bottom." : "The pivot is at the centre."));

    // texel_density: how evenly the picture wrap spends its detail over the surface.
    std::vector<double> dens, wts;
    const bool cu = mesh.HasCornerUVs(), vu = mesh.HasUVs();
    std::vector<int> denseAt;
    if (cu || vu) {
        for (int t = 0; t < nt; ++t) {
            double d = 0, area = 0;
            if (!TexelDensityOf(mesh, t, d, area)) { dens.push_back(-1); wts.push_back(0); continue; }
            dens.push_back(d);
            wts.push_back(area);
        }
        double w = 0, mean = 0, var = 0;
        for (std::size_t i = 0; i < dens.size(); ++i) if (dens[i] >= 0) { w += wts[i]; mean += wts[i] * dens[i]; }
        if (w > 0) {
            mean /= w;
            for (std::size_t i = 0; i < dens.size(); ++i) if (dens[i] >= 0) var += wts[i] * (dens[i] - mean) * (dens[i] - mean);
            r.densitySpread = mean > 1e-12 ? (float)(std::sqrt(var / w) / mean) : 0.0f;
            for (std::size_t i = 0; i < dens.size(); ++i) if (dens[i] >= 0 && (dens[i] > 2 * mean || dens[i] < 0.5 * mean)) denseAt.push_back((int)i);
        }
    }
    const float spread = std::isfinite(limits.maxDensitySpread) && limits.maxDensitySpread > 0 ? limits.maxDensitySpread : 0.25f;
    const bool even = r.densitySpread <= spread;
    std::snprintf(num, sizeof num, "%.2f (at most %.2f)", (double)r.densitySpread, (double)spread);
    add("texel_density", even ? 0 : (int)denseAt.size(), even,
        !(cu || vu) ? std::string("Not judged: the model has no picture wrap.")
        : even ? std::string("The picture wrap gives every part about the same detail: spread ") + num + "."
               : std::string("Some parts get much sharper pictures than others: spread ") + num + "; " + std::to_string(denseAt.size()) +
                     " triangles have twice or half the average detail. Unwrap again with one scale for all parts (op unwrap on the whole model, then pack_uvs).",
        denseAt);
}

} // namespace

bool TexelDensityOf(const Mesh& m, int t, double& density, double& area) {
    const bool cu = m.HasCornerUVs(), vu = m.HasUVs();
    if ((!cu && !vu) || t < 0 || t >= m.TriangleCount() || !m.TriangleUsable(t)) return false;
    Vec2 uv[3];
    for (int k = 0; k < 3; ++k) uv[k] = cu ? m.cornerUVs[(std::size_t)t * 3 + k] : m.uvs[(std::size_t)m.triangles[(std::size_t)t * 3 + k]];
    area = 0.5 * Vec3::Cross(Corner(m, t, 1) - Corner(m, t, 0), Corner(m, t, 2) - Corner(m, t, 0)).Magnitude();
    const double uvArea = 0.5 * std::fabs((double)(uv[1].x - uv[0].x) * (uv[2].y - uv[0].y) - (double)(uv[2].x - uv[0].x) * (uv[1].y - uv[0].y));
    if (area < 1e-12) return false;
    density = std::sqrt(uvArea / area);
    return true;
}

MeshCheckReport CheckMesh(const Mesh& mesh, const MeshCheckLimits& limits) {
    MeshCheckReport r;
    const int nt = mesh.TriangleCount();
    const int maxSamples = std::clamp(limits.maxSamples, 0, 64);
    const int walkLimit = limits.highDetail ? (int)Mesh::kMaxDetailTriangles : (int)Mesh::kMaxTriangles;
    const int budget = std::clamp(limits.maxTriangles, 0, walkLimit);
    r.vertices = (int)mesh.vertices.size();
    r.triangles = nt;
    auto add = [&](const char* code, int count, bool passed, std::string message, std::vector<int> where = {}) {
        MeshCheckRow row;
        row.code = code; row.count = count; row.passed = passed; row.message = std::move(message);
        row.sampleFaces = Samples(std::move(where), maxSamples);
        if (!passed) r.ok = false;
        r.checks.push_back(std::move(row));
    };

    // 1. Vertex numbers. Everything after this skips the triangles that fail here.
    std::vector<int> bad;
    for (int t = 0; t < nt; ++t) if (!mesh.TriangleUsable(t)) bad.push_back(t);
    const bool stray = mesh.triangles.size() % 3 != 0;
    r.badTriangles = (int)bad.size();
    const int badCount = r.badTriangles + (stray ? 1 : 0);
    add("bad_vertex_numbers", badCount, badCount == 0,
        badCount == 0 ? "Every triangle names corners that exist."
                      : Count(badCount, "damaged triangle", "damaged triangles") +
                            ": a corner number that does not exist, or a triangle list that is cut short. Bring the model in again or delete those faces.",
        bad);

    // 2. Positions. A corner that is not a number (or is infinite) has no place, so no size, area, facing or
    // inside can be worked out from it: it fails here and the rows that depend on positions are not judged.
    std::vector<char> badAt(mesh.vertices.size(), 0);
    for (std::size_t v = 0; v < mesh.vertices.size(); ++v)
        if (!PositionIsNumber(mesh.vertices[v])) { badAt[v] = 1; ++r.badPositions; }
    std::vector<int> badPlace;                                   // the triangles that use such a corner
    if (r.badPositions > 0)
        for (int t = 0; t < nt; ++t) {
            if (!mesh.TriangleUsable(t)) continue;
            for (int k = 0; k < 3; ++k) if (badAt[(std::size_t)mesh.triangles[(std::size_t)t * 3 + k]]) { badPlace.push_back(t); break; }
        }
    add("bad_positions", r.badPositions, r.badPositions == 0,
        r.badPositions == 0 ? "Every corner has a real position."
                            : Count(r.badPositions, "corner has", "corners have") +
                                  " a position that is not a number (or is infinite), so the model cannot be drawn or measured. Delete those faces or bring the model in again.",
        badPlace);

    // A mesh over the engine's own budget is not walked: the report says so on every row it skipped.
    const bool tooBig = nt > walkLimit;
    const char* skipped = tooBig ? "Not checked: the model is over the triangle budget."
                        : r.badPositions > 0 ? "Not checked: some corners are not numbers. Fix those first." : nullptr;
    if (skipped) {
        for (const char* code : {"open_edges", "shared_edges", "zero_area_faces", "inside_out", "loose_parts", "duplicate_corners"}) add(code, 0, true, skipped);
    } else {
        const Measurement whole = MeasureMesh(mesh);
        r.size = whole.size; r.volume = whole.volume;
        const MeshFaces p(mesh, walkLimit);
        const PolyMesh& pm = p.Polygons();
        r.faces = p.Count();
        std::vector<PolyMesh::Edge> edges;                       // the edges Check walked: not walked a second time here
        const PolyMesh::Report rep = pm.Check(&edges);
        r.openEdges = rep.boundaryEdges;
        r.sharedEdges = rep.nonManifoldEdges;
        r.unusedCorners = rep.unusedVerts;
        r.duplicateCorners = std::max(0, (int)mesh.vertices.size() - (int)pm.verts.size());

        std::vector<int> firstTri((std::size_t)p.Count(), -1);   // one triangle of each face, to point at
        for (int t = nt - 1; t >= 0; --t) { const int f = p.FaceOfTriangle(t); if (f >= 0) firstTri[(std::size_t)f] = t; }
        const std::vector<std::vector<int>> parts = LooseParts(mesh);
        r.looseParts = (int)parts.size();
        std::vector<int> partOf((std::size_t)nt, -1);
        for (std::size_t i = 0; i < parts.size(); ++i) for (int t : parts[i]) partOf[(std::size_t)t] = (int)i;
        std::vector<char> partClosed(parts.size(), 1);           // a part with a hole or a shared edge has no inside to judge
        std::vector<int> openAt, sharedAt;
        if (r.openEdges + r.sharedEdges > 0) {
            for (const PolyMesh::Edge& e : edges) {
                if (e.faceCount == 2 || e.f0 < 0 || e.f0 >= p.Count()) continue;
                const int t = firstTri[(std::size_t)e.f0];
                if (t < 0) continue;
                (e.faceCount == 1 ? openAt : sharedAt).push_back(t);
                if (partOf[(std::size_t)t] >= 0) partClosed[(std::size_t)partOf[(std::size_t)t]] = 0;
            }
        }
        const bool openOk = r.openEdges == 0 || limits.allowOpenEdges;
        add("open_edges", r.openEdges, openOk,
            r.openEdges == 0 ? "No holes: every edge has a face on both sides."
            : openOk ? Words("%d open edges (allowed: this model is meant to be open).", r.openEdges)
                     : Words("%d open edges: the surface has a hole or an unfinished rim. Fill the holes (repair), or allow open edges if the model is meant to be open.", r.openEdges),
            openAt);
        add("shared_edges", r.sharedEdges, r.sharedEdges == 0,
            r.sharedEdges == 0 ? "No edge is shared by more than two faces."
                               : Words("%d edges are shared by more than two faces (a fin or an inner wall). Delete the extra faces.", r.sharedEdges),
            sharedAt);

        // A triangle with no area: SelectByArea with the limit as its largest area.
        const float flat = std::isfinite(limits.minFaceArea) ? std::max(0.0f, limits.minFaceArea) : 0.0f;
        const std::vector<int> zero = SelectByArea(mesh, 0.0f, flat);
        r.zeroAreaFaces = (int)zero.size();
        add("zero_area_faces", r.zeroAreaFaces, zero.empty(),
            zero.empty() ? "Every triangle has an area."
                         : Words("%d triangles have no area (corners at one place or on one line). Weld or repair the model.", r.zeroAreaFaces),
            zero);

        // Inside out: the signed volume of each closed part (a sum of tetrahedra from one of its own corners,
        // so where the part sits does not matter). Below zero = its faces point inward.
        std::vector<int> insideOut;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (!partClosed[i] || parts[i].empty()) continue;
            const Vec3 o = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)parts[i][0] * 3]];
            double six = 0.0, sizeOfTerms = 0.0;
            for (int t : parts[i]) {
                const Vec3 a = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)t * 3]] - o;
                const Vec3 b = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)t * 3 + 1]] - o;
                const Vec3 c = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)t * 3 + 2]] - o;
                const double term = (double)Vec3::Dot(a, Vec3::Cross(b, c));
                six += term; sizeOfTerms += std::fabs(term);
            }
            if (six < 0.0 && -six > sizeOfTerms * 1e-5) { ++r.insideOutParts; insideOut.push_back(parts[i][0]); }
        }
        add("inside_out", r.insideOutParts, r.insideOutParts == 0,
            r.insideOutParts == 0 ? "No closed part is inside out."
                                  : Count(r.insideOutParts, "part is", "parts are") +
                                        " inside out: the faces point inward, so it looks hollow or dark. Flip its faces.",
            insideOut);

        const bool partsOk = limits.maxLooseParts <= 0 || r.looseParts <= limits.maxLooseParts;
        std::vector<int> partAt;
        if (!partsOk) for (const std::vector<int>& part : parts) if (!part.empty()) partAt.push_back(part[0]);
        add("loose_parts", r.looseParts, partsOk,
            partsOk ? Words("%d separate part(s).", r.looseParts)
                    : Words("%d separate parts, more than the %d allowed. Join them or delete the stray ones.", r.looseParts, limits.maxLooseParts),
            partAt);

        const bool dupOk = limits.maxDuplicateCorners < 0 || r.duplicateCorners <= limits.maxDuplicateCorners;
        add("duplicate_corners", r.duplicateCorners, dupOk,
            dupOk ? Words("%d corners sit on another corner (normal for flat-shaded sides and picture wrap seams).", r.duplicateCorners)
                  : Words("%d corners sit on another corner, more than the %d allowed. Weld the model.", r.duplicateCorners, limits.maxDuplicateCorners));
    }

    add("triangle_budget", nt, nt <= budget,
        nt <= budget ? Words("%d triangles, inside the budget of %d.", nt, budget)
                     : Words("%d triangles, over the budget of %d. Use fewer segments or reduce the model.", nt, budget));

    if (skipped) {
        for (const char* code : {"overlapping_faces", "flipped_neighbours", "uv_stretch"}) add(code, 0, true, skipped);
        if (limits.highDetail) for (const char* code : {"self_intersections", "thin_triangles", "spikes"}) add(code, 0, true, skipped);
        if (limits.shapeChecks) for (const char* code : {"thin_walls", "tiny_features", "shading_breaks", "pivot", "texel_density"}) add(code, 0, true, skipped);
        return r;
    }
    const std::vector<int> overlap = OverlappingTriangles(mesh);
    r.overlappingFaces = (int)overlap.size();
    add("overlapping_faces", r.overlappingFaces, overlap.empty(),
        overlap.empty() ? "No faces lie on top of each other."
                        : Words("%d triangles lie on top of another one in the same plane (a doubled face, or two faces fighting for one place: they flicker). Delete one of each pair, or repair.", r.overlappingFaces),
        overlap);
    const std::vector<int> flipped = FlippedNeighbourTriangles(mesh, &r.flippedNeighbours);
    add("flipped_neighbours", r.flippedNeighbours, r.flippedNeighbours == 0,
        r.flippedNeighbours == 0 ? "Every face points the same way as its neighbours."
                                 : Words("%d edges join a face to a neighbour that points the other way (one of them is turned over). Use face_out or repair.", r.flippedNeighbours),
        flipped);
    const UvStretch uv = MeasureUvStretch(mesh, limits.maxUvStretch);
    r.hasUvs = uv.hasUvs;
    r.stretchedUvFaces = (int)uv.stretched.size();
    r.uvAngleError = uv.angleError;
    char angle[64];
    std::snprintf(angle, sizeof angle, "%.1f", (double)uv.angleError);
    add("uv_stretch", r.stretchedUvFaces, uv.stretched.empty(),
        !uv.hasUvs ? std::string("No picture wrap to judge (the model has no UVs).")
        : uv.stretched.empty() ? "The picture wrap is even: no triangle is stretched more than the limit (angles differ by " + std::string(angle) + " degrees on average)."
                               : Words("%d triangles have a stretched, flat or turned-over picture wrap", r.stretchedUvFaces) + " (angles differ by " + angle +
                                     " degrees on average). Unwrap again (op unwrap, then pack_uvs).",
        uv.stretched);
    if (limits.highDetail) {
        const std::vector<int> weld = WeldIds(mesh);
        const std::vector<int> crossing = SelfIntersectingTriangles(mesh, weld, 50000000LL);
        r.selfIntersecting = (int)crossing.size();
        add("self_intersections", r.selfIntersecting, crossing.empty(),
            crossing.empty() ? "No part of the surface passes through another part."
                             : Words("%d triangles pass through another part of the surface (a fold or a pinch from sculpting). Smooth there, or rebuild the surface (voxel_remesh).", r.selfIntersecting),
            crossing);
        const float thinDeg = std::isfinite(limits.thinDegrees) ? std::clamp(limits.thinDegrees, 0.0f, 59.0f) : 1.0f;
        const float flatLimit = std::isfinite(limits.minFaceArea) ? std::max(0.0f, limits.minFaceArea) : 0.0f;
        const std::vector<int> thin = ThinTriangles(mesh, thinDeg, flatLimit);
        r.thinTriangles = (int)thin.size();
        char deg[32]; std::snprintf(deg, sizeof deg, "%g", (double)thinDeg);
        add("thin_triangles", r.thinTriangles, thin.empty(),
            thin.empty() ? std::string("No triangle has a corner sharper than ") + deg + " degrees."
                         : Words("%d triangles are very thin", r.thinTriangles) + " (a corner under " + deg + " degrees): they shade badly and bake poorly. Smooth, or rebuild with quad_remesh.",
            thin);
        int spikes = 0;
        const float ratio = std::isfinite(limits.spikeRatio) && limits.spikeRatio > 0 ? limits.spikeRatio : 2.0f;
        const std::vector<int> spikeAt = SpikeTriangles(mesh, weld, ratio, &spikes);
        r.spikes = spikes;
        add("spikes", spikes, spikes == 0,
            spikes == 0 ? std::string("No corner sticks out of the surface around it.")
                        : Words("%d corners stick out of the surface around them like spikes. Smooth there.", spikes),
            spikeAt);
    }
    if (limits.shapeChecks) ShapeRows(mesh, limits, r, add);
    return r;
}

MeshRepairReport RepairMesh(Mesh& mesh, bool fillHoles, const MeshCheckLimits& limits, bool crossings) {
    MeshRepairReport rep;
    rep.before = CheckMesh(mesh, limits);
    if (rep.before.badTriangles > 0 || rep.before.badPositions > 0 || mesh.TriangleCount() > (int)Mesh::kMaxTriangles) {
        rep.after = rep.before;
        rep.left.push_back("The model has damaged numbers or is over the budget; it was not changed. Bring it in again.");
        return rep;
    }
    // Triangles to drop: no area, or an exact double (same three places, either way round) of an earlier one.
    auto dropWhere = [&](const std::vector<int>& tris) {
        if (tris.empty()) return;
        std::vector<char> gone((std::size_t)mesh.TriangleCount(), 0);
        for (int t : tris) gone[(std::size_t)t] = 1;
        std::vector<int> drop;
        for (int t = 0; t < mesh.TriangleCount(); ++t) if (gone[(std::size_t)t]) drop.push_back(t);
        mesh.DeleteFaces(drop);
    };
    const std::vector<int> flat = SelectByArea(mesh, 0.0f, std::max(0.0f, limits.minFaceArea));
    rep.removedFlatFaces = (int)flat.size();
    dropWhere(flat);
    const std::vector<int> doubles = DoubledTriangles(mesh);
    rep.removedOverlaps = (int)doubles.size();
    dropWhere(doubles);
    // The weld joins corners at one place, which joins the two sides of a picture-wrap seam into one corner and
    // stretches the wrap: the wrap is held per triangle corner through the repair and split back into corners after.
    const bool vertexWrap = mesh.HasUVs() && !mesh.HasCornerUVs();
    if (vertexWrap) mesh.CaptureCornerUVs();
    const Mesh::RepairReport fix = mesh.Repair(1e-5f, fillHoles);
    rep.weldedCorners = fix.mergedVerts;
    rep.turnedFaces = fix.flippedFaces;
    rep.filledHoles = fix.holesFilled;
    if (rep.weldedCorners) rep.done.push_back(Count(rep.weldedCorners, "corner was joined to another at the same place.", "corners were joined to others at the same place."));
    if (rep.removedFlatFaces) rep.done.push_back(Count(rep.removedFlatFaces, "triangle with no area was removed.", "triangles with no area were removed."));
    if (rep.removedOverlaps) rep.done.push_back(Count(rep.removedOverlaps, "doubled triangle was removed.", "doubled triangles were removed."));
    if (rep.turnedFaces) rep.done.push_back(Count(rep.turnedFaces, "triangle was turned to point out.", "triangles were turned to point out."));
    if (rep.filledHoles) rep.done.push_back(Count(rep.filledHoles, "hole was filled.", "holes were filled."));
    if (crossings) {
        BooleanReport br;
        Mesh merged = ResolveSelfCrossings(mesh, BooleanOptions(), &br);
        // Kept only when it is better: fewer crossing faces and no check row failing that passed before (a model whose
        // pieces are not closed can come out with open or shared edges; then it is left as it was and said so).
        bool better = br.crossingPairs > 0 && !merged.triangles.empty();
        std::string why;
        if (better) {
            MeshCheckLimits deep = limits;
            deep.highDetail = true;
            const MeshCheckReport now = CheckMesh(mesh, deep), then = CheckMesh(merged, deep);
            for (const char* code : {"open_edges", "shared_edges", "inside_out"}) {   // (cut lines can leave a few needle faces: not counted)
                const MeshCheckRow* a = now.Find(code);
                const MeshCheckRow* b = then.Find(code);
                if (b && !b->passed && (!a || a->passed || b->count > a->count)) { better = false; why += std::string(why.empty() ? "" : ", ") + code; }
            }
            const MeshCheckRow* ca = now.Find("self_intersections");
            const MeshCheckRow* cb = then.Find("self_intersections");
            if (ca && cb && cb->count >= ca->count) { better = false; why += std::string(why.empty() ? "" : ", ") + "self_intersections"; }
            if (!better) rep.left.push_back(std::to_string(br.crossingPairs) + " pairs of faces pass through each other; cutting them would have made " + why + " worse (the parts are not closed), so they were left as they are." + (br.note.empty() ? std::string() : " (" + br.note + ")"));
        }
        if (better) {
            mesh = std::move(merged);
            rep.resolvedCrossings = br.crossingPairs;
            rep.done.push_back(Count(rep.resolvedCrossings, "pair of faces passed through each other: cut where they cross, the faces inside removed.",
                                     "pairs of faces passed through each other: cut where they cross, the faces inside removed."));
        }
    }
    if (vertexWrap && mesh.HasCornerUVs()) mesh = mesh.SplitCornerUVs();
    rep.after = CheckMesh(mesh, limits);
    for (const MeshCheckRow& row : rep.after.checks) if (!row.passed) rep.left.push_back(row.message);
    return rep;
}

const MeshCheckRow* MeshCheckReport::Find(const std::string& code) const {
    for (const MeshCheckRow& row : checks) if (row.code == code) return &row;
    return nullptr;
}
std::vector<MeshCheckRow> MeshCheckReport::Problems() const {
    std::vector<MeshCheckRow> out;
    for (const MeshCheckRow& row : checks) if (!row.passed) out.push_back(row);
    return out;
}
std::string MeshCheckReport::Text() const {
    if (ok) return "Sound.";
    std::string out;
    for (const MeshCheckRow& row : checks) if (!row.passed) { if (!out.empty()) out += '\n'; out += row.message; }
    return out;
}

} // namespace okay::modeling
