// Reading a model back and checking it: see MeshDescribe.hpp. The polygons come from PolyMesh::FromMesh, holes
// and shared edges from PolyMesh::Check (and the edges it walked), picking from SelectOps, sizes and volume from MeasureMesh.
// Written from plain polygon geometry; our own code.
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PositionKey.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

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
    overBudget_ = nt > std::clamp(maxTriangles, 0, (int)Mesh::kMaxTriangles);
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

MeshCheckReport CheckMesh(const Mesh& mesh, const MeshCheckLimits& limits) {
    MeshCheckReport r;
    const int nt = mesh.TriangleCount();
    const int maxSamples = std::clamp(limits.maxSamples, 0, 64);
    const int budget = std::clamp(limits.maxTriangles, 0, (int)Mesh::kMaxTriangles);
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
    const bool tooBig = nt > (int)Mesh::kMaxTriangles;
    const char* skipped = tooBig ? "Not checked: the model is over the triangle budget."
                        : r.badPositions > 0 ? "Not checked: some corners are not numbers. Fix those first." : nullptr;
    if (skipped) {
        for (const char* code : {"open_edges", "shared_edges", "zero_area_faces", "inside_out", "loose_parts", "duplicate_corners"}) add(code, 0, true, skipped);
    } else {
        const Measurement whole = MeasureMesh(mesh);
        r.size = whole.size; r.volume = whole.volume;
        const MeshFaces p(mesh);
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
    return r;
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
