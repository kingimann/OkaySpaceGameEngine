// ModelOps.cpp: the table of modeling operations (see ModelOps.hpp) and the four low-poly building blocks.
// The rows only call mesh functions that already exist; the checking, the "put it back on failure" rule and the
// step list live here once, for every caller.
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Modeling/ModelOpUndo.hpp"   // SameMesh
#include "okay/Modeling/Multires.hpp"
#include "okay/Modeling/PositionKey.hpp"
#include "okay/Modeling/Sculpt.hpp"
#include "okay/Modeling/Remesh.hpp"
#include "okay/Optimize/MeshSimplify.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Modeling/ShapeOps.hpp"
#include "okay/Modeling/UVUnwrap.hpp"
#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace okay::modeling {

namespace {

bool Finite3(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
void Say(std::string* error, const char* text) { if (error) *error = text; }

// The vertex numbers the picked (usable) faces use, each once, in first-use order.
std::vector<int> CornersOfFaces(const Mesh& m, const std::vector<int>& faces) {
    std::vector<int> out;
    std::vector<char> seen(m.vertices.size(), 0);
    for (int f : faces)
        for (int k = 0; k < 3; ++k) {
            const int v = m.triangles[(std::size_t)f * 3 + k];
            if (!seen[(std::size_t)v]) { seen[(std::size_t)v] = 1; out.push_back(v); }
        }
    return out;
}
Vec3 FaceCross(const Mesh& m, int f) {
    const Vec3& a = m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3]];
    return Vec3::Cross(m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + 1]] - a, m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + 2]] - a);
}
Vec3 Unit(const Vec3& v) { const float l = v.Magnitude(); return l > 1e-12f ? v * (1.0f / l) : Vec3{0, 0, 0}; }

// Short number text for messages: "0.1", "2", "-3.5".
std::string Num(double v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}
bool SameWord(const std::string& a, const char* b) {
    const std::size_t n = std::strlen(b);
    if (a.size() != n) return false;
    for (std::size_t i = 0; i < n; ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

} // namespace

// ---- Building blocks ----------------------------------------------------------------------------------------

bool ExtrudeFacesAlong(Mesh& m, const std::vector<int>& tris, const Vec3& direction, float distance, float endScale,
                       std::string* error) {
    if (!std::isfinite(distance) || !std::isfinite(endScale) || !Finite3(direction)) { Say(error, "The distance, direction and end size must be numbers."); return false; }
    const Vec3 dir = Unit(direction);
    const bool straightOut = dir.x == 0.0f && dir.y == 0.0f && dir.z == 0.0f;
    // Mesh::ExtrudeFaces does the cutting loose and the side walls. For a given direction it is run with a
    // distance of 0 (the moved face starts on top of the old one) and the moved face is then slid along `dir`.
    std::string why;
    if (!m.ExtrudeFaces(tris, straightOut ? distance : 0.0f, &why)) {
        Say(error, why.empty() ? "None of the picked faces can be used." : why.c_str());
        return false;
    }
    if (straightOut && endScale == 1.0f) return true;
    const std::vector<int> cap = CornersOfFaces(m, m.UsableFaces(tris));
    if (!straightOut) for (int v : cap) m.vertices[(std::size_t)v] += dir * distance;
    if (endScale != 1.0f && !cap.empty()) {
        Vec3 mid{0, 0, 0};
        for (int v : cap) mid += m.vertices[(std::size_t)v];
        mid = mid * (1.0f / (float)cap.size());
        for (int v : cap) m.vertices[(std::size_t)v] = mid + (m.vertices[(std::size_t)v] - mid) * endScale;
    }
    m.RefreshNormals();
    return true;
}

bool InsetFacesByWidth(Mesh& m, const std::vector<int>& tris, float width, float depth, std::string* error, float* usedWidth) {
    if (usedWidth) *usedWidth = 0.0f;
    if (!std::isfinite(width) || !std::isfinite(depth) || width < 0.0f) { Say(error, "The width must be 0 or more and the depth a number."); return false; }
    // Mesh::InsetFaces with an amount of 0 makes the inner copy of the rim and the border faces, with the copy
    // still sitting on the old outline. Only the placing of that copy is new here.
    std::string why;
    if (!m.InsetFaces(tris, 0.0f, &why)) {
        Say(error, why.empty() ? "None of the picked faces can be used." : why.c_str());
        return false;
    }
    const std::vector<int> faces = m.UsableFaces(tris);
    // The rim: edges used by exactly one picked face, each in the direction its face runs it. With the face
    // seen from outside (corners anticlockwise) the inside of the face is on the left of the edge, which is
    // (face direction) x (edge direction).
    std::map<std::pair<int, int>, int> uses;
    for (int f : faces)
        for (int k = 0; k < 3; ++k) {
            const int a = m.triangles[(std::size_t)f * 3 + k], b = m.triangles[(std::size_t)f * 3 + (k + 1) % 3];
            ++uses[{std::min(a, b), std::max(a, b)}];
        }
    struct RimEdge { int a, b; Vec3 inward; };
    std::vector<RimEdge> rim;
    Vec3 out{0, 0, 0};
    for (int f : faces) {
        const Vec3 cr = FaceCross(m, f);
        out += cr;
        const Vec3 n = Unit(cr);
        for (int k = 0; k < 3; ++k) {
            const int a = m.triangles[(std::size_t)f * 3 + k], b = m.triangles[(std::size_t)f * 3 + (k + 1) % 3];
            if (uses[{std::min(a, b), std::max(a, b)}] != 1) continue;
            const Vec3 in = Unit(Vec3::Cross(n, Unit(m.vertices[(std::size_t)b] - m.vertices[(std::size_t)a])));
            if (in.x != 0.0f || in.y != 0.0f || in.z != 0.0f) rim.push_back({a, b, in});
        }
    }
    out = Unit(out);
    const std::vector<int> cap = CornersOfFaces(m, faces);
    // Each rim corner sits between an edge that arrives and an edge that leaves. Moving it by
    // w * (in1 + in2) / (1 + in1 . in2) puts it exactly w from both edge lines (a mitre). `slide` is that move
    // for a width of 1.
    std::map<int, std::pair<Vec3, Vec3>> at;   // corner -> (inward of one edge, inward of the other)
    std::map<int, int> have;
    for (const RimEdge& e : rim)
        for (int v : {e.a, e.b}) {
            int& n = have[v];
            if (n == 0) at[v].first = e.inward; else if (n == 1) at[v].second = e.inward;
            ++n;
        }
    std::map<int, Vec3> slide;
    for (const auto& kv : at) {
        const Vec3 i1 = kv.second.first;
        Vec3 move = i1;
        if (have[kv.first] >= 2) {
            const Vec3 i2 = kv.second.second;
            const float d = std::max(0.1f, 1.0f + Vec3::Dot(i1, i2));   // a hairpin corner is not pushed to infinity
            move = (i1 + i2) * (1.0f / d);
        }
        slide[kv.first] = move;
    }
    // Two things stop the border. (1) Opposite sides meet: how far in each rim edge can see is the width of the
    // region there, and half the narrowest of those is where two opposite sides would touch. (2) A side runs
    // out: the two ends of a rim edge slide toward each other as the border widens, and at some width the edge
    // has no length left. Past that the inner face is turned inside out. On a triangle all three sides run out
    // together at the radius of the circle that fits inside it, well before half its height; a short side of a
    // longer outline runs out even sooner. The width used stays just under both.
    float narrow = -1.0f, runsOut = -1.0f;
    for (const RimEdge& e : rim) {
        float deep = 0.0f;
        for (int v : cap) deep = std::max(deep, Vec3::Dot(m.vertices[(std::size_t)v] - m.vertices[(std::size_t)e.a], e.inward));
        if (narrow < 0.0f || deep < narrow) narrow = deep;
        const Vec3 along = m.vertices[(std::size_t)e.b] - m.vertices[(std::size_t)e.a];
        const float length = along.Magnitude();
        if (!(length > 1e-12f)) continue;
        const float closing = -Vec3::Dot(slide[e.b] - slide[e.a], along) / length;   // length lost for each unit of width
        if (closing > 1e-6f && (runsOut < 0.0f || length / closing < runsOut)) runsOut = length / closing;
    }
    float w = width;
    if (narrow >= 0.0f) w = std::min(w, narrow * 0.49f);
    if (runsOut >= 0.0f) w = std::min(w, runsOut * 0.98f);
    if (usedWidth) *usedWidth = w;
    for (const auto& kv : slide) m.vertices[(std::size_t)kv.first] += kv.second * w;
    if (depth != 0.0f) for (int v : cap) m.vertices[(std::size_t)v] -= out * depth;
    m.RefreshNormals();
    return true;
}

bool RadialArray(Mesh& m, int count, int axis, float totalDegrees, const Vec3& centre, std::string* error) {
    if (count < 2 || axis < 0 || axis > 2 || m.vertices.empty()) { Say(error, "A circle of copies needs at least 2 copies, an axis of X, Y or Z and a model."); return false; }
    if (!std::isfinite(totalDegrees) || !Finite3(centre)) { Say(error, "The angle and the centre must be numbers."); return false; }
    if (!m.CopiesFit(count)) { Say(error, Mesh::BudgetText()); return false; }
    const Mesh base = m;
    const std::size_t nv = base.vertices.size(), nt = (std::size_t)base.TriangleCount();
    const bool full = std::fabs(totalDegrees) >= 360.0f;
    const float step = totalDegrees / (float)(full ? count : count - 1);
    Vec3 ax{0, 0, 0};
    (&ax.x)[axis] = 1.0f;
    for (int i = 1; i < count; ++i) {
        const Quat q = Quat::AngleAxis(step * (float)i, ax);
        m.Add(base, Vec3{0, 0, 0});
        for (std::size_t v = nv * (std::size_t)i; v < m.vertices.size(); ++v) m.vertices[v] = centre + q * (m.vertices[v] - centre);
    }
    // The copies are exact, so the lists that go with vertices, triangles and triangle corners repeat exactly.
    auto repeat = [&](auto& list, const auto& from, std::size_t per) {
        if (from.size() != per || per == 0) return;
        list.reserve(per * (std::size_t)count);
        for (int i = 1; i < count; ++i) list.insert(list.end(), from.begin(), from.end());
    };
    repeat(m.uvs, base.uvs, nv);
    repeat(m.vertexColors, base.vertexColors, nv);
    repeat(m.triColors, base.triColors, nt);
    repeat(m.triSlot, base.triSlot, nt);
    repeat(m.cornerUVs, base.cornerUVs, nt * 3);
    m.polyFace.clear();   // polygon ids are rebuilt from the triangles by whoever needs them
    m.name = "";
    m.RefreshNormals();
    return true;
}

bool GridArray(Mesh& m, int countX, int countY, int countZ, const Vec3& spacing, std::string* error) {
    if (countX < 1 || countY < 1 || countZ < 1 || m.vertices.empty()) { Say(error, "Every count must be 1 or more, and there must be a model."); return false; }
    if (!Finite3(spacing)) { Say(error, "The spacing must be numbers."); return false; }
    const long long total = (long long)countX * (long long)countY * (long long)countZ;   // three ints: cannot overflow 64 bits
    if (total <= 1) { Say(error, "Nothing to copy: every count is 1."); return false; }
    if ((countX > Mesh::kMaxTriangles) || (countY > Mesh::kMaxTriangles) || (countZ > Mesh::kMaxTriangles) || !m.CopiesFit(total)) { Say(error, Mesh::BudgetText()); return false; }
    const bool flat = m.normals.empty();
    m.Array(countX, Vec3{spacing.x, 0, 0});
    m.Array(countY, Vec3{0, spacing.y, 0});
    m.Array(countZ, Vec3{0, 0, spacing.z});
    if (flat) m.normals.clear();   // a flat-shaded model stays flat-shaded
    return true;
}

// ---- The table ------------------------------------------------------------------------------------------------

const char* ModelOpNeedsWord(ModelOpNeeds n) {
    switch (n) {
        case ModelOpNeeds::Faces:   return "faces";
        case ModelOpNeeds::Edges:   return "edges";
        case ModelOpNeeds::Corners: return "corners";
        default:                    return "nothing";
    }
}
const char* ModelOpUnitWord(ModelOpUnit u) {
    switch (u) {
        case ModelOpUnit::Units:    return "units";
        case ModelOpUnit::Degrees:  return "degrees";
        case ModelOpUnit::Count:    return "count";
        case ModelOpUnit::Axis:     return "axis";
        case ModelOpUnit::Fraction: return "fraction";
        case ModelOpUnit::Factor:   return "factor";
        default:                    return "choice";
    }
}

double ModelOpCall::Num(const char* id) const {
    if (!def) return 0;
    for (std::size_t i = 0; i < def->params.size() && i < values.size(); ++i)
        if (std::strcmp(def->params[i].id, id) == 0) return values[i];
    return 0;
}
const ModelOpParam* ModelOpDef::Param(const std::string& paramId) const {
    for (const ModelOpParam& p : params) if (paramId == p.id) return &p;
    return nullptr;
}

namespace {

using P = ModelOpParam;
using U = ModelOpUnit;
using N = ModelOpNeeds;

P Len(const char* id, const char* label, const char* tip, double lo, double hi, double def, double share = 0) {
    P p; p.id = id; p.label = label; p.tip = tip; p.unit = U::Units; p.min = lo; p.max = hi; p.def = def; p.sizeShare = share; return p;
}
P Val(U unit, const char* id, const char* label, const char* tip, double lo, double hi, double def) {
    P p; p.id = id; p.label = label; p.tip = tip; p.unit = unit; p.min = lo; p.max = hi; p.def = def; return p;
}
P Pick(U unit, const char* id, const char* label, const char* tip, std::vector<const char*> words, int def) {
    P p; p.id = id; p.label = label; p.tip = tip; p.unit = unit; p.min = 0; p.max = (double)words.size() - 1; p.def = def; p.choices = std::move(words); return p;
}
P Axis(const char* tip, int def) { return Pick(U::Axis, "axis", "Direction", tip, {"x", "y", "z"}, def); }

ModelOpDef Row(const char* id, const char* name, const char* tip, N needs, std::vector<P> params,
               bool (*run)(Mesh&, const ModelOpCall&, std::string&), std::vector<const char*> aliases = {}) {
    ModelOpDef d; d.id = id; d.name = name; d.tip = tip; d.needs = needs; d.params = std::move(params); d.run = run; d.aliases = std::move(aliases);
    return d;
}
ModelOpDef Uses(ModelOpDef d, N also) { d.alsoUses = also; return d; }
ModelOpDef Keeps(ModelOpDef d) { d.keepsFaceNumbers = true; return d; }

// One of the seven Shape operations, through the function the Shape buttons run (ShapeOps.hpp). The row's
// settings, where it has any, replace the buttons' fixed amounts.
bool Shape(Mesh& m, ShapeOp op, const ModelOpCall& c, std::string& msg) {
    ShapeAmounts amounts;
    if (c.def && c.def->Param("rounds")) amounts.rounds = c.Int("rounds");
    if (c.def && c.def->Param("amount")) amounts.relax = c.F("amount");
    if (c.def && c.def->Param("distance")) amounts.weldDistance = c.F("distance");
    if (c.def && c.def->Param("size")) amounts.fitSize = c.F("size");
    bool done = true;
    msg = ApplyShapeOp(m, op, c.picked.faces, amounts, &done);
    return done;
}
// The polygon tools work on a PolyMesh; this is the round trip the editor's edge tools use.
PolyMesh AsPoly(const Mesh& m, std::vector<int>* triFace = nullptr) { return PolyMesh::FromMesh(m, {false, true, 1.0f}, triFace); }

const Vec3 kDirs[] = {{0, 0, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

// ---- Corner and edge edits on the welded surface ----
// A corner a person sees is every vertex at that place (a flat-shaded box keeps three copies of each corner, one per
// side). These rows work on the welded polygon form, so a moved or merged corner keeps the surface closed, and give
// the picked vertex numbers' places to find the welded corners again.
struct Welded {
    PolyMesh pm;
    std::vector<int> corner;   // mesh vertex -> welded corner (-1 = in no face)
};
Welded WeldedOf(const Mesh& m) {
    Welded w;
    std::vector<int> triFace;
    w.pm = PolyMesh::FromMesh(m, PolyFromMeshOptions(), &triFace);
    w.corner.assign(m.vertices.size(), -1);
    // A mesh vertex is the welded corner at its place; the faces made from its triangles name that corner.
    for (int t = 0; t < m.TriangleCount(); ++t) {
        const int f = (std::size_t)t < triFace.size() ? triFace[(std::size_t)t] : -1;
        if (f < 0 || f >= (int)w.pm.faces.size()) continue;
        for (int k = 0; k < 3; ++k) {
            const int v = m.triangles[(std::size_t)t * 3 + k];
            if (w.corner[(std::size_t)v] >= 0) continue;
            int best = -1;
            float bestD = 1e30f;
            for (int pv : w.pm.faces[(std::size_t)f].verts) {
                const Vec3 d = w.pm.verts[(std::size_t)pv] - m.vertices[(std::size_t)v];
                const float d2 = Vec3::Dot(d, d);
                if (d2 < bestD) { bestD = d2; best = pv; }
            }
            w.corner[(std::size_t)v] = best;
        }
    }
    return w;
}
// Back to triangles. A model that had no shading angle gets the 30 degree one, so welding does not round the hard
// edges of a box.
void FinishWelded(Mesh& m, PolyMesh& pm) {
    const bool smooth = m.HasNormals();
    ReplaceWithPoly(m, pm);
    if (smooth && !(m.autoSmoothAngle > 0)) m.ComputeAutoSmoothNormals(30.0f);
    else m.RefreshNormals();
}
std::vector<int> WeldedCorners(const Welded& w, const std::vector<int>& verts) {
    std::set<int> out;
    for (int v : verts) if ((std::size_t)v < w.corner.size() && w.corner[(std::size_t)v] >= 0) out.insert(w.corner[(std::size_t)v]);
    return std::vector<int>(out.begin(), out.end());
}

// Crease (weight 0..1, stored as sharpness 10 x weight) every edge whose two faces meet more sharply than `degrees`.
// Faces are the welded polygons; each crease goes on the first mesh corner at each end (creases are read back
// through the same weld). Returns how many edges were marked.
int CreaseByAngle(Mesh& m, float degrees, float weight) {
    PolyMesh pm = PolyMesh::FromMesh(m);
    std::unordered_map<PositionKey, int, PositionKeyHash> first;
    for (int i = 0; i < (int)m.vertices.size(); ++i) first.emplace(KeyOfPosition(m.vertices[(std::size_t)i], 1e5), i);
    auto meshVert = [&](int pv) { auto it = first.find(KeyOfPosition(pm.verts[(std::size_t)pv], 1e5)); return it == first.end() ? -1 : it->second; };
    const float cosLimit = std::cos(std::clamp(degrees, 0.0f, 180.0f) * 3.14159265f / 180.0f);
    int n = 0;
    for (const PolyMesh::Edge& e : pm.Edges()) {
        if (e.faceCount != 2) continue;
        if (Vec3::Dot(pm.FaceNormal(e.f0), pm.FaceNormal(e.f1)) >= cosLimit) continue;   // flatter than the angle
        const int a = meshVert(e.a), b = meshVert(e.b);
        if (a < 0 || b < 0) continue;
        m.SetCrease(a, b, weight * 10.0f);
        ++n;
    }
    return n;
}

std::vector<ModelOpDef> BuildTable() {
    std::vector<ModelOpDef> t;

    // ---- Faces ----
    t.push_back(Keeps(Row("push_out", "Push out", "Pull the picked faces out of the model and build walls behind them (extrude). A minus distance pushes them in.", N::Faces,
        {Len("distance", "How far", "How far the faces move, in units.", -1000, 1000, 0.3, 0.1),
         Pick(U::Choice, "direction", "Which way", "Straight out from the faces, or along one of the model's own directions (X is right, Y is up, Z is forward).", {"out", "+x", "-x", "+y", "-y", "+z", "-z"}, 0),
         Val(U::Factor, "end_scale", "End size", "The size of the moved face compared with where it started: 1 keeps it, 0.5 makes a taper to half.", 0, 10, 1)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            return ExtrudeFacesAlong(m, c.picked.faces, kDirs[c.Int("direction")], c.F("distance"), c.F("end_scale"), &msg);
        }, {"push.out"})));
    t.push_back(Keeps(Row("inset", "Inset", "Make a smaller copy of the picked faces inside them, with a border of the same width on every side.", N::Faces,
        {Len("width", "Border width", "How wide the border is, in units. It is cut down by itself to what fits (on one triangle, less than half its shortest height); the result says so.", 0, 1000, 0.1, 0.1),
         Len("depth", "Sink in", "How far the inner face sinks into the model, in units. 0 keeps it level; a minus number raises it.", -1000, 1000, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            float used = 0;
            if (!InsetFacesByWidth(m, c.picked.faces, c.F("width"), c.F("depth"), &msg, &used)) return false;
            if (used < c.F("width")) msg = "The border was made " + Num(used) + " wide, not " + Num(c.Num("width")) + ", so its sides do not cross.";
            return true;
        })));
    t.push_back(Row("make_hole", "Make hole", "Cut an opening in the picked faces and leave a frame around it. The model is open there afterwards.", N::Faces,
        {Len("width", "Frame width", "How wide the frame is, in units; cut down by itself to what fits. 0 uses the Frame share instead.", 0, 1000, 0),
         Val(U::Fraction, "border", "Frame share", "Used when Frame width is 0: how far the opening's edge moves toward the middle of the picked faces, 0 to 1.", 0.05, 0.95, 0.3)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            if (c.Num("width") > 0) {
                float used = 0;
                if (!InsetFacesByWidth(m, c.picked.faces, c.F("width"), 0.0f, &msg, &used)) return false;
                m.DeleteFaces(c.picked.faces);
                if (used < c.F("width")) msg = "The frame was made " + Num(used) + " wide, not " + Num(c.Num("width")) + ", so its sides do not cross.";
                return true;
            }
            return MakeWindowHole(m, c.picked.faces, c.F("border"), &msg);
        }, {"make.hole"}));
    t.push_back(Row("delete_faces", "Delete faces", "Remove the picked faces. The model is open there afterwards.", N::Faces, {},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.DeleteFaces(c.picked.faces); return true; }, {"delete.faces"}));
    t.push_back(Uses(Row("flip", "Flip faces", "Turn faces to point the other way (reverse their winding). Picked faces only, or the whole model.", N::Nothing, {},
        [](Mesh& m, const ModelOpCall& c, std::string&) { if (c.picked.faces.empty()) m.FlipNormals(); else m.FlipFaces(c.picked.faces); return true; }), N::Faces));

    // ---- Corners and edges ----
    t.push_back(Row("bevel_corners", "Round corners", "Cut the picked corners off with a small flat face (corner bevel).", N::Corners,
        {Len("width", "How much", "How far along each edge the corner is cut back, in units.", 0.001, 1000, 0.175, 0.1)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.BevelVertices(c.picked.corners, c.F("width")); return true; }, {"round.corners"}));
    t.push_back(Row("bevel_edges", "Round edges", "Replace the picked edges with a strip of faces (edge bevel). More steps make it rounder.", N::Edges,
        {Len("width", "How wide", "The width of the strip, in units.", 0.001, 1000, 0.05, 0.05),
         Val(U::Count, "segments", "Steps", "How many faces across the strip: 1 is a flat cut, more is rounder.", 1, 16, 2),
         Val(U::Fraction, "profile", "Shape", "With 2 or more steps: 0.5 is round, lower is flatter (toward a straight cut), 1 is pulled out toward the old sharp corner.", 0, 1, 0.5)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            if (RoundEdges(m, c.picked.edges, c.F("width"), c.Int("segments"), &msg, c.F("profile")) > 0) return true;
            if (msg.empty()) msg = "Those edges cannot be rounded.";
            return false;
        }));
    t.push_back(Row("loop_cut", "Cut a ring", "Add new edges all the way around the model, across the ring of faces that the first picked edge belongs to (loop cut).", N::Edges,
        {Val(U::Count, "cuts", "How many", "How many new rings, spread evenly.", 1, kMaxLoopCuts, 1),
         Val(U::Fraction, "position", "Where", "With one ring: where it sits along the crossed edges, 0 to 1 (0.5 is the middle).", 0, 1, 0.5)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            PolyMesh pm = AsPoly(m);
            const EdgeList made = LoopCut(pm, c.picked.edges[0].first, c.picked.edges[0].second, c.Int("cuts"), c.F("position"), &msg);
            if (made.empty()) { if (msg.empty()) msg = "No ring of four-sided faces runs across that edge."; return false; }
            ReplaceWithPoly(m, pm);
            return true;
        }));


    // ---- Corners and edges, one at a time (the welded surface stays closed) ----
    t.push_back(Row("move_corners", "Move corners", "Move the picked corners by an offset in units. Every copy of a corner moves with it, so the surface stays joined. A soft radius also moves the corners around them, less the further away they are.", N::Corners,
        {Len("x", "Right", "How far along X (right), in units.", -1000, 1000, 0),
         Len("y", "Up", "How far along Y (up), in units.", -1000, 1000, 0.1, 0.1),
         Len("z", "Forward", "How far along Z (forward), in units.", -1000, 1000, 0),
         Len("radius", "Soft radius", "0 moves only the picked corners; above 0, corners within this distance follow with a smooth falloff.", 0, 1000, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string&) {
            const Vec3 by{c.F("x"), c.F("y"), c.F("z")};
            // The picked corners and every copy at the same place.
            const std::vector<int> rep = m.CoincidentReps();
            std::set<int> reps;
            for (int v : c.picked.corners) reps.insert(rep[(std::size_t)v]);
            std::vector<int> all;
            for (std::size_t v = 0; v < m.vertices.size(); ++v) if (reps.count(rep[v])) all.push_back((int)v);
            m.MoveVerticesSoft(all, by, c.F("radius"));
            return true;
        }));
    t.push_back(Row("merge_corners", "Merge corners", "Join the picked corners into one, at their middle or at the first picked one. Faces that become flat are removed.", N::Corners,
        {Pick(U::Choice, "at", "Where", "middle: the average place of the picked corners. first: where the first picked corner is.", {"middle", "first"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            Welded w = WeldedOf(m);
            std::vector<int> corners;
            for (int v : c.picked.corners) {   // in picked order, each welded corner once
                const int pv = w.corner[(std::size_t)v];
                if (pv >= 0 && std::find(corners.begin(), corners.end(), pv) == corners.end()) corners.push_back(pv);
            }
            if (corners.size() < 2) { msg = "Only one corner was picked (copies at one place count once), so there was nothing to merge."; return true; }
            Vec3 at = w.pm.verts[(std::size_t)corners[0]];
            if (c.Int("at") == 0) {
                at = Vec3{0, 0, 0};
                for (int pv : corners) at += w.pm.verts[(std::size_t)pv];
                at = at * (1.0f / (float)corners.size());
            }
            const int merged = MergeVerts(w.pm, corners, at);
            FinishWelded(m, w.pm);
            msg = std::to_string(merged + 1) + " corners became one.";
            return true;
        }));
    t.push_back(Row("split_edges", "Split edges", "Put a new corner on each picked edge (on every face that uses it), so the edge can be bent.", N::Edges,
        {Val(U::Fraction, "position", "Where", "Where along each edge the new corner goes, 0 to 1 (0.5 is the middle).", 0, 1, 0.5)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            Welded w = WeldedOf(m);
            int made = 0;
            for (const auto& e : c.picked.edges) {
                const int a = w.corner[(std::size_t)e.first], b = w.corner[(std::size_t)e.second];
                if (a < 0 || b < 0 || a == b) continue;
                if (SplitEdge(w.pm, a, b, c.F("position")) >= 0) ++made;
            }
            if (made == 0) { msg = "None of the picked pairs of corners is an edge of the model."; return false; }
            FinishWelded(m, w.pm);
            msg = std::to_string(made) + (made == 1 ? " edge was split." : " edges were split.");
            return true;
        }));
    t.push_back(Row("collapse_edges", "Collapse edges", "Shrink each picked edge to a single corner at its middle. Faces that become flat are removed.", N::Edges, {},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            Welded w = WeldedOf(m);
            int done = 0;
            for (const auto& e : c.picked.edges) {
                const int a = w.corner[(std::size_t)e.first], b = w.corner[(std::size_t)e.second];
                if (a < 0 || b < 0 || a == b || (std::size_t)a >= w.pm.verts.size() || (std::size_t)b >= w.pm.verts.size()) continue;
                const Vec3 mid = (w.pm.verts[(std::size_t)a] + w.pm.verts[(std::size_t)b]) * 0.5f;
                MergeVerts(w.pm, {a, b}, mid);
                ++done;
                // Later pairs may name a corner merged away: they are found again through the positions.
                std::vector<int> again = w.corner;
                for (int& pv : again) if (pv == b) pv = a;
                w.corner = std::move(again);
            }
            if (done == 0) { msg = "None of the picked pairs of corners is an edge of the model."; return false; }
            FinishWelded(m, w.pm);
            msg = std::to_string(done) + (done == 1 ? " edge was collapsed." : " edges were collapsed.");
            return true;
        }));
    t.push_back(Keeps(Row("poke", "Poke faces", "Put a corner in the middle of each picked triangle and join it to the triangle's corners, raised by a height (a low spike or a dent).", N::Faces,
        {Len("height", "Height", "How far the middle corner rises out of the face, in units; a minus number makes a dent.", -1000, 1000, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) { return m.PokeFaces(c.picked.faces, c.F("height"), &msg); })));

    // ---- The whole model ----
    t.push_back(Row("hollow", "Make hollow", "Give a thin surface real thickness: an inner copy is added and joined at the rim.", N::Nothing,
        {Len("thickness", "Wall thickness", "How thick the wall is, in units.", 0.001, 1000, 0.1, 0.05)},
        // No guess at the size beforehand here or in "mirror": both at most double the model plus a rim, and
        // RunModelOp refuses a result that really passes the triangle budget.
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Solidify(c.F("thickness")); return true; }));
    t.push_back(Row("mirror", "Copy to other side", "Cut the model at its pivot and copy the + side onto the other side, joined in the middle (mirror).", N::Nothing,
        {Axis("Which side is copied: X is left and right, Y is up and down, Z is front and back.", 0)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Mirror(c.Int("axis"), true); return true; }));
    t.push_back(Row("stretch", "Stretch", "Make the model longer or shorter along one direction, about its middle.", N::Nothing,
        {Axis("Which way to stretch: X is width, Y is height, Z is depth.", 1),
         Val(U::Factor, "factor", "How much", "1 keeps the size, 2 is twice as long, 0.5 is half.", 0.01, 100, 0.75)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Stretch(c.Int("axis"), c.F("factor")); return true; }, {"squash"}));
    t.push_back(Row("slice", "Slice", "Cut the whole model with evenly spaced flat cuts, so there are more faces to shape.", N::Nothing,
        {Axis("The cuts go across this direction.", 1),
         Val(U::Count, "count", "How many cuts", "The number of cuts.", 1, 64, 1)},
        // Mesh::SliceAxis counts the triangles each cut really crosses and refuses (mesh as it was) over the budget.
        [](Mesh& m, const ModelOpCall& c, std::string& msg) { m.SliceAxis(c.Int("axis"), c.Int("count"), &msg); return msg.empty(); }, {"cut.half"}));
    t.push_back(Row("twist", "Twist", "Wring the model around one direction.", N::Nothing,
        {Axis("The direction it turns around.", 1),
         Val(U::Degrees, "degrees", "Turn per unit", "How many degrees it turns for each unit of length along that direction.", -3600, 3600, 45)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Twist(c.F("degrees"), c.Int("axis")); return true; }));
    t.push_back(Row("taper", "Taper", "Make one end of the model narrower or wider than the other.", N::Nothing,
        {Axis("The direction along which it narrows.", 1),
         Val(U::Factor, "end_scale", "End size", "The size of the far end compared with the near end: 0.5 is half, 0 is a point.", 0, 10, 0.5)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Taper(c.Int("axis"), c.F("end_scale")); return true; }));
    t.push_back(Row("bend", "Bend", "Curve a straight model into an arc.", N::Nothing,
        {Axis("The direction of the model's length.", 0),
         Val(U::Degrees, "degrees", "How far", "The angle of the whole arc, in degrees. 360 is a full ring.", -360, 360, 45)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Bend(c.F("degrees"), c.Int("axis")); return true; }));
    t.push_back(Row("smooth", "Smooth", "Relax the surface: every corner moves toward its neighbours.", N::Nothing,
        {Val(U::Fraction, "amount", "How much", "0 changes nothing, 1 is strongest.", 0, 1, 0.5)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Smooth(c.F("amount")); return true; }));


    // ---- Surface: subdivision surface, sculpting, cutting ----
    {
        ModelOpDef d = Row("subdivide_surface", "Smooth subdivision", "Split every face into four-sided faces and round the surface (Catmull-Clark subdivision), toward a high-detail model for sculpting. Creased edges (the crease operation) stay sharp; picture wrap is kept.", N::Nothing,
            {Val(U::Count, "levels", "Levels", "Each level makes about four times the faces. Up to 4,000,000 triangles (the high-detail budget).", 1, 6, 1),
             Val(U::Degrees, "hard_angle", "Keep hard edges", "Above 0: every edge whose faces meet more sharply than this many degrees is creased first, so a hard-surface block keeps its edges. 0 = off.", 0, 180, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                const auto t0 = std::chrono::steady_clock::now();
                if (c.Num("hard_angle") > 0) CreaseByAngle(m, c.F("hard_angle"), 1.0f);
                PolyMesh pm = PolyMesh::FromMesh(m);
                long long faces = 0;
                if (!CatmullClarkFits(pm, c.Int("levels"), &faces, Mesh::kMaxDetailTriangles)) {
                    msg = "That many levels would make " + std::to_string(faces * 2) + " triangles, over the high-detail budget of " + std::to_string(Mesh::kMaxDetailTriangles) + ". Use fewer levels.";
                    return false;
                }
                PolyMesh out = CatmullClark(pm, c.Int("levels"), Mesh::kMaxDetailTriangles);
                FinishWelded(m, out);
                msg = "Subdivided to " + std::to_string(m.TriangleCount()) + " triangles in " + Num(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()) + " seconds" +
                      (m.TriangleCount() > Mesh::kMaxTriangles ? " (above the game budget: bring it back down with retopology or simplify before use)." : ".");
                return true;
            });
        d.highDetail = true;
        t.push_back(std::move(d));
    }
    t.push_back(Uses(Row("crease", "Crease edges", "Mark edges to stay sharp through smooth subdivision (edge crease): every edge whose faces meet more sharply than an angle (30 degrees unless told), or with angle 0 the picked edges. Weight 1 stays sharp at every level; lower softens it; 0 clears.", N::Nothing,
        {Val(U::Fraction, "weight", "Weight", "0 clears, 1 = fully sharp at every level. In between it is sharp for about weight x 10 levels, the last one part way (DeRose's sharpness s = 10 x weight).", 0, 1, 1),
         Val(U::Degrees, "angle", "Sharper than", "Above 0: every edge whose two faces meet more sharply than this many degrees (the hard edges; nothing needs picking). 0: the picked edges only.", 0, 180, 30)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            const float w = c.F("weight");
            int n = 0;
            if (c.Num("angle") > 0) n = CreaseByAngle(m, c.F("angle"), w);
            else {
                if (c.picked.edges.empty()) { msg = "With angle 0, pick the edges to crease (or give an angle above 0)."; return false; }
                for (const auto& e : c.picked.edges) { m.SetCrease(e.first, e.second, w * 10.0f); ++n; }
            }
            msg = std::to_string(n) + (n == 1 ? " edge " : " edges ") + (w > 0 ? "creased (weight " + Num(w) + ")." : "cleared.");
            return true;
        }), N::Edges));
    {
        ModelOpDef d = Row("sculpt", "Sculpt", "A brush stroke: at one point, or along a line from the centre to an end point with dabs every 'spacing' radii. Brushes: grab, inflate, smooth, flatten, pinch, draw, clay, crease, layer, mask. Corners within the radius move, the ones in the middle most (the falloff curve); masked corners are held. 'detail' adds triangles under the brush (dynamic detail).", N::Nothing,
            {Pick(U::Choice, "mode", "Brush", "grab: push along X/Y/Z dir. inflate: swell out along each corner's facing (minus: shrink). smooth: even out bumps. flatten: press onto the plane under the brush. pinch: draw toward the middle. draw: push out along the facing of the area (minus: dig). clay: build up to a plane 'strength' units above. crease: cut a groove. layer: raise to a fixed height. mask: hold corners (minus frees them).",
                  {"grab", "inflate", "smooth", "flatten", "pinch", "draw", "clay", "crease", "layer", "mask"}, 1),
             Len("centre_x", "Centre X", "Where the brush is (the stroke's start), in the model's own units.", -100000, 100000, 0),
             Len("centre_y", "Centre Y", "Where the brush is (the stroke's start), in the model's own units.", -100000, 100000, 0.5),
             Len("centre_z", "Centre Z", "Where the brush is (the stroke's start), in the model's own units.", -100000, 100000, 0),
             Len("radius", "Radius", "How far the brush reaches, in units.", 0.0001, 100000, 0.75, 0.3),
             Val(U::Factor, "strength", "Strength", "Per dab. grab, inflate, draw, crease, clay, layer: units. smooth, flatten, pinch: how much of the way, 0 to 1. mask: how much to hold (minus frees).", -100, 100, 0.1),
             Len("dir_x", "Grab X", "grab only: the push direction.", -1, 1, 0),
             Len("dir_y", "Grab Y", "grab only: the push direction.", -1, 1, 1),
             Len("dir_z", "Grab Z", "grab only: the push direction.", -1, 1, 0),
             Pick(U::Choice, "mirror", "Mirror", "on: the same stroke on the other side of the mirror plane too, so a symmetric model stays symmetric.", {"off", "on"}, 0),
             Pick(U::Choice, "stroke", "Stroke", "point: one dab at the centre. line: dabs from the centre to the end point.", {"point", "line"}, 0),
             Len("end_x", "End X", "line only: where the stroke ends.", -100000, 100000, 0),
             Len("end_y", "End Y", "line only: where the stroke ends.", -100000, 100000, 0.5),
             Len("end_z", "End Z", "line only: where the stroke ends.", -100000, 100000, 0),
             Val(U::Factor, "spacing", "Spacing", "line only: the distance between dabs, as a share of the radius.", 0.01, 4, 0.25),
             Pick(U::Choice, "falloff", "Falloff", "How the brush fades from the middle to the radius: smooth, linear, sharp (a point), root (broad), sphere (a dome), constant (even).", {"smooth", "linear", "sharp", "root", "sphere", "constant"}, 0),
             Axis("The mirror plane goes across this direction (x: the plane x = 0).", 0),
             Len("detail", "Dynamic detail", "Above 0: before each dab the edges under the brush longer than this are split and much shorter ones joined (dynamic topology), so detail goes where you sculpt. The model is welded first, so its picture wrap is not kept. 0 = off.", 0, 1000, 0),
             Pick(U::Choice, "use_mask", "Use the mask", "on: masked corners are held. off: the mask is ignored.", {"on", "off"}, 0),
             Pick(U::Choice, "snap", "Onto the surface", "Put the centre and the end on the surface first, so points given roughly land where they were meant to: nearest (the nearest corner), along_x / along_y / along_z (straight along that direction, the hit nearest the point: along_z puts a point in front of a face on the face behind it), toward_axis (along the line to the up axis: a ring round a trunk lands on the bark).", {"off", "nearest", "along_x", "along_y", "along_z", "toward_axis"}, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                SculptStrokeOptions o;
                o.snap = (SculptSnap)c.Int("snap");
                o.brush = (SculptBrushKind)c.Int("mode");
                o.falloff = (SculptFalloff)c.Int("falloff");
                o.radius = c.F("radius"); o.strength = c.F("strength");
                o.dir = Vec3{c.F("dir_x"), c.F("dir_y"), c.F("dir_z")};
                o.spacing = c.F("spacing");
                o.symmetryAxis = c.Int("mirror") == 1 ? c.Int("axis") : -1;
                o.detail = c.F("detail");
                o.useMask = c.Int("use_mask") == 0;
                std::vector<Vec3> path{Vec3{c.F("centre_x"), c.F("centre_y"), c.F("centre_z")}};
                if (c.Int("stroke") == 1) path.push_back(Vec3{c.F("end_x"), c.F("end_y"), c.F("end_z")});
                const SculptStrokeReport r = SculptStroke(m, path, o);
                msg = r.message + (r.ok ? " (" + Num(r.totalSeconds) + " seconds)" : std::string());
                return r.ok;
            });
        d.highDetail = true;
        t.push_back(std::move(d));
    }
    t.push_back(Row("sculpt_mask", "Sculpt mask", "Set the mask the sculpt brushes respect: clear it, invert it, or hold every corner facing a direction (within an angle).", N::Nothing,
        {Pick(U::Choice, "action", "What", "clear: nothing held. invert: held becomes free and free held. facing: hold the corners that face the direction.", {"clear", "invert", "facing"}, 0),
         Len("dir_x", "Facing X", "facing only: the direction.", -1, 1, 0),
         Len("dir_y", "Facing Y", "facing only: the direction.", -1, 1, 1),
         Len("dir_z", "Facing Z", "facing only: the direction.", -1, 1, 0),
         Val(U::Degrees, "within", "Within", "facing only: how far from the direction a corner may face, in degrees.", 0, 180, 45)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            int held = 0;
            if (c.Int("action") == 0) held = SculptMaskClear(m);
            else if (c.Int("action") == 1) held = SculptMaskInvert(m);
            else {
                const Vec3 d{c.F("dir_x"), c.F("dir_y"), c.F("dir_z")};
                if (!(d.SqrMagnitude() > 1e-12f)) { msg = "The facing direction is (0, 0, 0)."; return false; }
                held = SculptMaskByFacing(m, d, c.F("within"));
            }
            msg = std::to_string(held) + " corners are held by the mask.";
            return true;
        }));
    {
        ModelOpDef d = Row("multires", "Detail levels", "Keep a low base and smooth levels above it with sculpted detail (multiresolution): add levels, show a level (sculpt at the top, change the big shape at the base, and the detail follows), apply the top as the model, delete the levels above the one shown, or turn it off.", N::Nothing,
            {Pick(U::Choice, "action", "What", "add: add levels on top and show the top. show: show one level (0 = the base). apply: keep the top as the model and drop the levels. delete_higher: drop the levels above the one shown. off: drop the levels, keep the model as shown.", {"add", "show", "apply", "delete_higher", "off"}, 0),
             Val(U::Count, "levels", "Levels to add", "add only: how many levels (each about four times the faces).", 1, 8, 1),
             Val(U::Count, "level", "Level", "show only: the level to show (0 = the base).", 0, 12, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                MultiresReport r;
                switch (c.Int("action")) {
                    case 0: r = MultiresAddLevels(m, c.Int("levels")); break;
                    case 1: r = MultiresShow(m, c.Int("level")); break;
                    case 2: r = MultiresApply(m); break;
                    case 3: r = MultiresDeleteHigher(m); break;
                    default: r = MultiresOff(m); break;
                }
                msg = r.message + (r.ok && r.seconds > 0.05 ? " (" + Num(r.seconds) + " seconds)" : std::string());
                return r.ok;
            });
        d.highDetail = true;
        t.push_back(std::move(d));
    }
    t.push_back(Row("panel_line", "Panel line", "Press a groove into the surface where it crosses a flat plane (a panel line for hard-surface detail, such as a seam around a hull). Subdivide first so there are corners to hold it.", N::Nothing,
        {Axis("The plane goes across this direction.", 1),
         Len("position", "Where", "Where the plane sits along that direction, in the model's own units.", -100000, 100000, 0),
         Len("depth", "Depth", "How deep the groove is, in units (minus raises a ridge).", -1000, 1000, 0.01, 0.01),
         Len("width", "Width", "Half the width of the groove, in units.", 0.0001, 1000, 0.02, 0.02)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            const int n = SculptPanelLine(m, c.Int("axis"), c.F("position"), c.F("depth"), c.F("width"));
            if (n == 0) { msg = "No corner of the model is that close to the plane, so nothing moved. Move the plane onto the model, widen the groove, or subdivide first."; return true; }
            msg = std::to_string(n) + " corners pressed in.";
            return true;
        }));
    t.push_back(Row("bisect", "Cut in two", "Cut the model with a flat plane across one direction and keep one side; the cut can be closed with a cap so the model stays solid.", N::Nothing,
        {Axis("The plane goes across this direction.", 1),
         Len("position", "Where", "Where the plane sits along that direction, in the model's own units.", -100000, 100000, 0),
         Pick(U::Choice, "keep", "Keep", "Which side stays: the + side (above, right, front) or the - side.", {"+", "-"}, 0),
         Pick(U::Choice, "cap", "Close the cut", "on: fill the cut with a flat face.", {"on", "off"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            Vec3 p{0, 0, 0}, n{0, 0, 0};
            (&p.x)[c.Int("axis")] = c.F("position");
            (&n.x)[c.Int("axis")] = 1.0f;
            m.Bisect(p, n, c.Int("cap") == 0, c.Int("keep") == 0);
            if (m.triangles.empty()) { msg = "Nothing of the model is on that side of the plane."; return false; }
            return true;
        }));
    t.push_back(Row("displace", "Bumpy surface", "Move every corner in or out along its facing by a smooth random pattern (noise), for rock, ground or worn shapes. More layers add finer bumps; ridged gives sharp crests. The same seed gives the same bumps.", N::Nothing,
        {Len("amount", "How far", "The largest move in or out, in units.", 0, 1000, 0.05, 0.05),
         Val(U::Factor, "frequency", "How busy", "Bumps per unit: higher is finer.", 0.01, 1000, 2),
         Val(U::Count, "seed", "Seed", "Another number gives other bumps.", 0, 1000000, 1),
         Val(U::Count, "layers", "Layers", "How many layers of bumps (octaves), each twice as fine as the one before.", 1, 8, 1),
         Val(U::Fraction, "roughness", "Roughness", "How strong each finer layer is compared with the one before.", 0, 1, 0.5),
         Pick(U::Choice, "style", "Style", "smooth: soft bumps. ridged: sharp crests and creases (rock, cliffs).", {"smooth", "ridged"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Displace(c.F("amount"), c.F("frequency"), c.Int("seed"), c.Int("layers"), c.F("roughness"), c.Int("style") == 1); return true; }));

    // ---- Retopology and optimizing ----
    t.push_back(Row("simplify", "Fewer triangles", "Reduce the triangle count while keeping the shape as close as possible (edge collapse by the smallest surface error). Borders, picture wrap seams and hard edges are weighed so they move last.", N::Nothing,
        {Val(U::Fraction, "keep", "Keep", "The share of triangles to keep, 0.01 to 1, when Triangles is 0.", 0.01, 1, 0.5),
         Val(U::Count, "triangles", "Triangles", "Aim for this many triangles instead (0 = use Keep).", 0, 1000000, 0),
         Len("max_error", "Largest error", "Stop before the surface moves more than this, in units (0 = no limit).", 0, 1000, 0),
         Pick(U::Choice, "border", "Open borders", "keep: corners on an open border never move. free: they may.", {"free", "keep"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            okay::optimize::SimplifyOptions opt;
            opt.targetRatio = c.F("keep");
            if (c.Int("triangles") > 0) opt.targetTriangles = c.Int("triangles");
            if (c.Num("max_error") > 0) opt.maxError = c.F("max_error");
            opt.lockBoundary = c.Int("border") == 1;
            okay::optimize::SimplifyResult r = okay::optimize::SimplifyMesh(m, opt);
            if (r.mesh.triangles.empty()) { msg = r.note.empty() ? "Nothing would be left of the model." : r.note; return false; }
            CarryHiddenFaces(r.mesh, m);
            m = std::move(r.mesh);
            msg = std::to_string(r.trianglesBefore) + " triangles became " + std::to_string(r.trianglesAfter) + " (largest surface error about " + Num(r.error) + " units)" +
                  (r.reachedTarget ? "." : "; it stopped early to keep borders, seams or the error limit.");
            return true;
        }, {"decimate"}));
    {
        ModelOpDef d = Row("quad_remesh", "Rebuild as four-sided faces", "Make a new, even surface of four-sided faces over the model (retopology), about as many faces as asked. Good before smooth subdivision. Picture wrap, slots and colours are not kept.", N::Nothing,
            {Val(U::Count, "faces", "Faces", "About how many faces to end with.", 8, 100000, 400),
             Val(U::Count, "relax", "Evening rounds", "How many rounds of evening out the faces (each pulled back onto the old surface).", 0, 50, 8)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                QuadRemeshOptions opt;
                opt.targetQuads = c.Int("faces");
                opt.relaxIterations = c.Int("relax");
                opt.measure = true;
                QuadRemeshReport rep;
                PolyMesh pm = QuadRemesh(m, opt, &rep);
                if (!rep.ok || pm.faces.empty()) { msg = rep.error.empty() ? "The surface could not be rebuilt." : rep.error; return false; }
                ReplaceWithPoly(m, pm);
                m.ComputeAutoSmoothNormals(60.0f);   // a rebuilt surface shades round; edges sharper than 60 degrees stay hard
                const RemeshQuality& q = rep.quality;
                msg = "Rebuilt as " + std::to_string(rep.outputQuads) + " four-sided and " + std::to_string(rep.outputTriangles) + " three-sided faces." +
                      (q.ok ? " Off the old surface by at most " + Num(q.maxDistance) + " units (" + Num(100.0 * q.maxDistance / std::max(q.size, 1e-9f)) + "% of its size), " + Num(q.meanDistance) +
                                  " on average; the smallest corner of a face is " + Num(q.meanMinAngle) + " degrees on average, " + std::to_string(q.slivers) + " faces have a corner under 30 degrees."
                            : std::string());
                return true;
            });
        d.dropsSurfaceData = true;
        t.push_back(std::move(d));
    }
    {
        ModelOpDef d = Row("voxel_remesh", "Rebuild from blocks", "Rebuild the whole surface from small blocks of one size: closes holes and joins overlapping parts into one closed shell. Picture wrap, slots and colours are not kept.", N::Nothing,
            {Len("size", "Block size", "The size of the blocks, in units (at most 64 a side; a big model gets bigger blocks).", 0.001, 100, 0.05, 0.04)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                Mesh out = Mesh::VoxelRemesh(m, c.F("size"), 64);
                if (out.triangles.empty()) { msg = "The model has no inside to rebuild (it may be open or flat)."; return false; }
                CarryHiddenFaces(out, m);
                m = std::move(out);
                return true;
            });
        d.dropsSurfaceData = true;
        t.push_back(std::move(d));
    }
    t.push_back(Row("fill_holes", "Fill holes", "Close every hole (a loop of open edges) with new faces that point the same way as their neighbours.", N::Nothing, {},
        [](Mesh& m, const ModelOpCall&, std::string& msg) {
            const int n = m.FillHoles();
            msg = n == 0 ? "There were no holes to fill." : std::to_string(n) + (n == 1 ? " hole was filled." : " holes were filled.");
            return true;
        }));
    t.push_back(Row("face_out", "Faces point out", "Make every face point the same way as its neighbours and, for a closed part, outward. Fixes dark or see-through patches.", N::Nothing, {},
        [](Mesh& m, const ModelOpCall&, std::string& msg) {
            const int n = m.OrientFacesOutward();
            msg = n == 0 ? "Every face already pointed outward." : std::to_string(n) + " triangles were turned around.";
            return true;
        }, {"recalc_normals"}));

    // ---- Copies ----
    t.push_back(Row("array", "Row of copies", "Copies of the model in a line.", N::Nothing,
        {Val(U::Count, "count", "How many", "The number of models in the row, counting the first.", 2, 1000, 3),
         Axis("The direction of the row.", 0),
         Len("spacing", "Distance apart", "From one copy to the next, in units.", -10000, 10000, 1.5, 1.2)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            Vec3 step{0, 0, 0};
            (&step.x)[c.Int("axis")] = c.F("spacing");
            return GridArray(m, c.Int("axis") == 0 ? c.Int("count") : 1, c.Int("axis") == 1 ? c.Int("count") : 1, c.Int("axis") == 2 ? c.Int("count") : 1, step, &msg);
        }));
    t.push_back(Row("radial_array", "Circle of copies", "Copies of the model turned around a centre, like spokes or pillars in a ring.", N::Nothing,
        {Val(U::Count, "count", "How many", "The number of models in the circle, counting the first.", 2, 360, 6),
         Axis("The direction the copies turn around (Y gives a ring on the ground).", 1),
         Val(U::Degrees, "degrees", "How far round", "360 is a full circle with the copies evenly spaced; less gives an arc with a copy at each end.", -360, 360, 360),
         Len("centre_x", "Centre X", "The point the copies turn around, in the model's own units.", -100000, 100000, 0),
         Len("centre_y", "Centre Y", "The point the copies turn around, in the model's own units.", -100000, 100000, 0),
         Len("centre_z", "Centre Z", "The point the copies turn around, in the model's own units.", -100000, 100000, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            return RadialArray(m, c.Int("count"), c.Int("axis"), c.F("degrees"), Vec3{c.F("centre_x"), c.F("centre_y"), c.F("centre_z")}, &msg);
        }));
    t.push_back(Row("grid_array", "Grid of copies", "Copies of the model in rows, columns and layers.", N::Nothing,
        {Val(U::Count, "count_x", "Across (X)", "How many side by side.", 1, 1000, 2),
         Val(U::Count, "count_y", "Up (Y)", "How many on top of each other.", 1, 1000, 1),
         Val(U::Count, "count_z", "Deep (Z)", "How many front to back.", 1, 1000, 2),
         Len("spacing_x", "Distance apart X", "From one copy to the next across, in units.", -10000, 10000, 1.5, 1.2),
         Len("spacing_y", "Distance apart Y", "From one copy to the next upward, in units.", -10000, 10000, 1.5, 1.2),
         Len("spacing_z", "Distance apart Z", "From one copy to the next front to back, in units.", -10000, 10000, 1.5, 1.2)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            return GridArray(m, c.Int("count_x"), c.Int("count_y"), c.Int("count_z"), Vec3{c.F("spacing_x"), c.F("spacing_y"), c.F("spacing_z")}, &msg);
        }));
    {
        ModelOpDef d = Row("boolean", "Combine two models", "Join a second model on, cut it away, or keep only where the two overlap. This rebuilds the whole surface out of small blocks, so picture wrap, slots, face colours and sharp low-poly faces are not kept.", N::Nothing,
            {Pick(U::Choice, "operation", "What to do", "Join adds the second model, Cut removes it from this one, Overlap keeps only the shared part.", {"join", "cut", "overlap"}, 0),
             Len("detail", "Block size", "The size of the blocks the result is built from, in units. Smaller is sharper and slower, but there are never more than 96 blocks along the longest side, so on a big model the blocks are bigger than asked; the result says the size that was used.", 0.005, 100, 0.04, 0.03)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                const Mesh::BoolOp ops[] = {Mesh::BoolOp::Union, Mesh::BoolOp::Difference, Mesh::BoolOp::Intersect};
                float used = 0;
                Mesh out = Mesh::Boolean(m, *c.other, ops[c.Int("operation")], c.F("detail"), 96, &used);
                if (out.triangles.empty()) { msg = "Nothing would be left of the model."; return false; }
                CarryHiddenFaces(out, m);
                m = std::move(out);
                // The size that was really used: the grid is capped, so a big model gets bigger blocks than asked.
                const bool asAsked = used <= c.F("detail") * 1.001f;
                msg = "The surface was rebuilt from blocks " + (asAsked ? Num(c.Num("detail")) : Num(used) + " wide, not " + Num(c.Num("detail")) + " (a model this big is cut into at most 96 blocks a side)");
                msg += asAsked ? " wide: picture wrap, slots and face colours were not kept." : ": picture wrap, slots and face colours were not kept.";
                return true;
            });
        d.needsOther = true;
        d.dropsSurfaceData = true;
        t.push_back(std::move(d));
    }

    // ---- Detail and clean-up ----
    // The seven Shape buttons (ShapeOps.hpp) are rows here. Their id, name and tip are read from ShapeOps.hpp and
    // every one runs ApplyShapeOp, the function the buttons run, so a button and its row cannot drift apart.
    auto shapeRow = [](ShapeOp op, std::vector<P> params, bool (*run)(Mesh&, const ModelOpCall&, std::string&), std::vector<const char*> aliases) {
        return Row(ShapeOpId(op), ShapeOpName(op), ShapeOpTip(op), N::Nothing, std::move(params), run, std::move(aliases));
    };
    t.push_back(Uses(shapeRow(ShapeOp::Subdivide, {},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            // Not a "keeps face numbers" row: the 4 pieces of a picked triangle take its place in the list, so
            // every later triangle moves up by 3. The pieces are reported under their new numbers.
            std::vector<int> order = c.picked.faces;
            std::sort(order.begin(), order.end());
            if (!Shape(m, ShapeOp::Subdivide, c, msg)) return false;
            if (!c.made) return true;
            if (order.empty()) for (int f = 0; f < m.TriangleCount(); ++f) c.made->push_back(f);   // every triangle was replaced
            for (std::size_t i = 0; i < order.size(); ++i)
                for (int k = 0; k < 4; ++k) c.made->push_back(order[i] + 3 * (int)i + k);
            return true;
        }, {"shape.subdivide", "detail.add"}), N::Faces));
    t.push_back(shapeRow(ShapeOp::SubdivSmooth,
        {Val(U::Count, "rounds", "Rounds", "Each round makes 4 times the triangles.", 1, 4, 1),
         Val(U::Fraction, "amount", "How round", "How strongly each round relaxes the surface, 0 to 1.", 0, 1, 0.5)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) { return Shape(m, ShapeOp::SubdivSmooth, c, msg); }, {"shape.subdiv_+_smooth", "round.it"}));
    t.push_back(shapeRow(ShapeOp::SmoothRound, {},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) { return Shape(m, ShapeOp::SmoothRound, c, msg); }, {"shape.smooth"}));
    t.push_back(shapeRow(ShapeOp::Weld,
        {Len("distance", "How close", "Corners nearer than this, in units, become one. Keep it far smaller than the model: a distance that would fold every face flat is refused.", 0, 10, 0.00001)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) { return Shape(m, ShapeOp::Weld, c, msg); }, {"shape.weld"}));
    t.push_back(Row("repair", "Fix problems", "Join doubled corners, close holes and make every face point outward.", N::Nothing, {},
        [](Mesh& m, const ModelOpCall&, std::string& msg) {
            const Mesh::RepairReport r = m.Repair();
            msg = r.ClosedAfter() ? "The model is closed." : "The model still has " + std::to_string(r.openEdgesAfter) + " open edges.";
            return true;
        }, {"fix.problems"}));
    t.push_back(shapeRow(ShapeOp::Recenter, {},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) { return Shape(m, ShapeOp::Recenter, c, msg); }, {"shape.recenter"}));
    t.push_back(shapeRow(ShapeOp::Ground, {},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) { return Shape(m, ShapeOp::Ground, c, msg); }, {"shape.ground", "on.ground"}));
    t.push_back(shapeRow(ShapeOp::Fit1u,
        {Len("size", "Longest side", "The new length of the longest side, in units.", 0.001, 10000, 1)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) { return Shape(m, ShapeOp::Fit1u, c, msg); }, {"shape.fit_1u"}));

    // ---- Looks ----
    t.push_back(Row("project_wrap", "Wrap a picture simply", "Lay a picture over the model from outside (replaces the model's picture wrap, its UVs).", N::Nothing,
        {Pick(U::Choice, "shape", "From", "Box: from six sides. Flat: straight along one direction. Tube and Ball: wrapped around.", {"box", "flat", "tube", "ball"}, 0),
         Axis("Flat only: the direction the picture is laid along.", 1),
         Val(U::Factor, "tile", "Repeats", "How many times the picture repeats across the model.", 0.01, 1000, 1)},
        [](Mesh& m, const ModelOpCall& c, std::string&) {
            switch (c.Int("shape")) {
                case 1:  m.ProjectUVPlanar(c.Int("axis"), c.F("tile")); break;
                case 2:  m.ProjectUVCylinder(c.F("tile")); break;
                case 3:  m.ProjectUVSphere(c.F("tile")); break;
                default: m.ProjectUVBox(c.F("tile")); break;
            }
            return true;
        }));
    t.push_back(Uses(Row("unwrap", "Unwrap for a picture", "Flatten the surface into pieces a picture can be painted on (replaces the picture wrap, its UVs). Picked faces only, or the whole model.", N::Nothing,
        {Val(U::Fraction, "margin", "Gap", "The gap between the flattened pieces, as a share of the picture.", 0, 0.2, 0.02)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            std::vector<int> triFace;
            PolyMesh pm = AsPoly(m, &triFace);
            std::set<int> polys;
            for (int f : c.picked.faces) if ((std::size_t)f < triFace.size() && triFace[(std::size_t)f] < (int)pm.faces.size()) polys.insert(triFace[(std::size_t)f]);
            UnwrapOptions opt;
            opt.margin = c.F("margin");
            UnwrapReport rep;
            if (!Unwrap(pm, std::vector<int>(polys.begin(), polys.end()), opt, &rep)) { msg = "There was nothing to flatten."; return false; }
            ReplaceWithPoly(m, pm);
            msg = "Flattened into " + std::to_string(rep.islands) + " pieces.";
            return true;
        }), N::Faces));
    t.push_back(Row("pack_uvs", "Pack picture pieces", "Lay the model's flattened pieces (UV islands) side by side in the picture square without overlapping. With even detail, every piece is first sized to its real surface area, so the picture is equally sharp everywhere.", N::Nothing,
        {Val(U::Fraction, "margin", "Gap", "The gap between pieces, as a share of the picture.", 0, 0.2, 0.02),
         Pick(U::Choice, "even", "Even detail", "on: size the pieces by their surface area first.", {"on", "off"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            PolyMesh pm = AsPoly(m);
            const bool hadWrap = m.HasUVs() || m.HasCornerUVs();
            if (!hadWrap) {   // nothing to pack yet: flatten first, then pack as asked
                UnwrapOptions opt;
                opt.pack = false;
                MarkSeamsByAngle(pm, 60.0f);   // cut at the hard edges first, so a box opens into flat sides, not one bent piece
                if (!Unwrap(pm, {}, opt)) { msg = "There was nothing to flatten."; return false; }
            }
            PackUVIslands(pm, {}, c.F("margin"), c.Int("even") == 0);
            const std::size_t pieces = UVIslands(pm).size();
            ReplaceWithPoly(m, pm);
            msg = (hadWrap ? "Packed " : "The model had no picture wrap, so it was unwrapped first (cut at edges sharper than 60 degrees). Packed ") + std::to_string(pieces) + " pieces.";
            return true;
        }));
    t.push_back(Row("assign_slot", "Put faces in a slot", "Give the picked faces to a material slot, so they take that slot's colour.", N::Faces,
        {Val(U::Count, "slot", "Slot", "The slot number, starting at 0.", 0, 255, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.AssignSlot(c.picked.faces, c.Int("slot")); return true; }));
    t.push_back(Uses(Row("face_colour", "Colour faces", "Paint the picked faces, or the whole model when nothing is picked, in one colour.", N::Nothing,
        {Val(U::Fraction, "red", "Red", "0 to 1.", 0, 1, 0.8), Val(U::Fraction, "green", "Green", "0 to 1.", 0, 1, 0.3), Val(U::Fraction, "blue", "Blue", "0 to 1.", 0, 1, 0.3)},
        [](Mesh& m, const ModelOpCall& c, std::string&) {
            const Color col{c.F("red"), c.F("green"), c.F("blue"), 1.0f};
            if (!c.picked.faces.empty()) { m.FillFacesColor(c.picked.faces, col); return true; }
            m.triColors.assign((std::size_t)m.TriangleCount(), col);
            return true;
        }, {"paint.all", "paint.faces"}), N::Faces));
    return t;
}

ModelOpResult Refuse(const Mesh& m, std::string why) {
    ModelOpResult r;
    r.message = std::move(why);
    r.vertices = (int)m.vertices.size();
    r.triangles = m.TriangleCount();
    return r;
}
bool Whole(double v) { return v == std::floor(v); }
// `limit`: the most triangles allowed (the game budget, or the high-detail one).
bool UsableResult(const Mesh& m, long long limit = Mesh::kMaxDetailTriangles) {
    if (m.triangles.size() % 3 != 0 || (long long)m.TriangleCount() > limit) return false;
    for (const Vec3& v : m.vertices) if (!Finite3(v)) return false;
    const std::size_t nv = m.vertices.size();
    for (int i : m.triangles) if ((std::size_t)i >= nv) return false;
    return true;
}
std::string Range(const ModelOpParam& p) { return Num(p.min) + " to " + Num(p.max); }

// Turn the caller's numbers and words into one checked value per setting. False with `why` naming the setting.
bool CheckArgs(const ModelOpDef& d, const ModelOpArgs& a, std::vector<double>& values, std::string& why) {
    values.clear();
    for (const ModelOpParam& p : d.params) values.push_back(p.def);
    auto slot = [&](const std::string& id) -> int {
        for (std::size_t i = 0; i < d.params.size(); ++i) if (id == d.params[i].id) return (int)i;
        return -1;
    };
    for (const auto& kv : a.numbers) {
        const int i = slot(kv.first);
        if (i < 0) { why = std::string(d.name) + " has no setting called '" + kv.first + "'."; return false; }
        const ModelOpParam& p = d.params[(std::size_t)i];
        const double v = kv.second;
        const std::string what = std::string("'") + p.id + "' (" + p.label + ")";
        if (!std::isfinite(v)) { why = what + " must be a number."; return false; }
        if (v < p.min || v > p.max) { why = what + " must be from " + Range(p) + ", not " + Num(v) + "."; return false; }
        const bool whole = p.unit == U::Count || p.unit == U::Axis || p.unit == U::Choice;
        if (whole && !Whole(v)) { why = what + " must be a whole number, not " + Num(v) + "."; return false; }
        values[(std::size_t)i] = v;
    }
    for (const auto& kv : a.words) {
        const int i = slot(kv.first);
        if (i < 0) { why = std::string(d.name) + " has no setting called '" + kv.first + "'."; return false; }
        const ModelOpParam& p = d.params[(std::size_t)i];
        int found = -1;
        for (std::size_t k = 0; k < p.choices.size(); ++k) if (SameWord(kv.second, p.choices[k])) found = (int)k;
        if (found < 0) {
            std::string list;
            for (const char* w : p.choices) { if (!list.empty()) list += ", "; list += w; }
            why = std::string("'") + p.id + "' (" + p.label + ")" + (p.choices.empty() ? " takes a number, not a word." : " must be one of: " + list + ".");
            return false;
        }
        values[(std::size_t)i] = found;
    }
    return true;
}

// Each picked number once and in range, or false with `why`.
bool CheckPicked(const Mesh& m, const ModelOpDef& d, const ModelOpSelection& in, ModelOpSelection& out, std::string& why) {
    const N reads[2] = {d.needs, d.alsoUses};
    auto wants = [&](N kind) { return reads[0] == kind || reads[1] == kind; };
    if (d.needs != N::Nothing) {
        const bool have = d.needs == N::Faces ? !in.faces.empty() : d.needs == N::Edges ? !in.edges.empty() : !in.corners.empty();
        if (!have) {
            why = std::string(d.name) + " works on " + ModelOpNeedsWord(d.needs) + ": pick at least one " +
                  (d.needs == N::Faces ? "face" : d.needs == N::Edges ? "edge" : "corner") + " first.";
            return false;
        }
    }
    const int nt = m.TriangleCount(), nv = (int)m.vertices.size();
    if (wants(N::Faces)) {
        for (int f : in.faces) if (!m.TriangleUsable(f)) { why = "Face " + std::to_string(f) + " does not exist: this model's faces are numbered 0 to " + std::to_string(nt - 1) + "."; return false; }
        out.faces = m.UsableFaces(in.faces);
    }
    if (wants(N::Corners)) {
        std::set<int> seen;
        for (int v : in.corners) {
            if (v < 0 || v >= nv) { why = "Corner " + std::to_string(v) + " does not exist: this model's corners are numbered 0 to " + std::to_string(nv - 1) + "."; return false; }
            if (seen.insert(v).second) out.corners.push_back(v);
        }
    }
    if (wants(N::Edges)) {
        std::set<std::pair<int, int>> seen;
        for (const auto& e : in.edges) {
            if (e.first < 0 || e.first >= nv || e.second < 0 || e.second >= nv || e.first == e.second) {
                why = "Edge " + std::to_string(e.first) + "-" + std::to_string(e.second) + " does not exist: an edge is two different corner numbers from 0 to " + std::to_string(nv - 1) + ".";
                return false;
            }
            if (seen.insert({std::min(e.first, e.second), std::max(e.first, e.second)}).second) out.edges.push_back(e);
        }
    }
    return true;
}

} // namespace

const std::vector<ModelOpDef>& ModelOps() {
    static const std::vector<ModelOpDef> table = BuildTable();
    return table;
}

const ModelOpDef* FindModelOp(const std::string& idOrAlias) {
    for (const ModelOpDef& d : ModelOps()) if (idOrAlias == d.id) return &d;
    for (const ModelOpDef& d : ModelOps()) for (const char* a : d.aliases) if (idOrAlias == a) return &d;
    return nullptr;
}

ModelOpResult RunModelOp(Mesh& m, const std::string& id, const ModelOpArgs& args, const ModelOpSelection& picked) {
    const ModelOpDef* d = FindModelOp(id);
    if (!d || !d->run) return Refuse(m, "There is no modeling operation called '" + id + "'.");
    ModelOpCall call;
    call.def = d;
    call.other = args.other;
    std::string why;
    if (!CheckArgs(*d, args, call.values, why)) return Refuse(m, why);
    if (!CheckPicked(m, *d, picked, call.picked, why)) return Refuse(m, why);
    if (d->needsOther && (!args.other || args.other->triangles.empty() || !UsableResult(*args.other)))
        return Refuse(m, std::string(d->name) + " needs a second model to work with.");
    if (m.triangles.empty() || !UsableResult(m)) return Refuse(m, "The model is empty or damaged, so nothing was changed.");

    ModelOpResult r;
    Mesh before;
    bool copied = false;
    std::vector<int> made;   // filled by a row that numbers the faces again (subdivide)
    call.made = &made;
    try {
        before = m;
        copied = true;
        std::string said;
        const bool ok = d->run(m, call, said);
        // A row may not grow a model past the game budget (the high-detail rows past their own); one that was already
        // above it (a sculpt being simplified, smoothed or cut) may stay at its size.
        const long long limit = d->highDetail ? (long long)Mesh::kMaxDetailTriangles
                                              : std::max<long long>(Mesh::kMaxTriangles, before.TriangleCount());
        if (!ok || !UsableResult(m, limit)) {
            m = std::move(before);
            if (ok) return Refuse(m, "The result was not a usable model (too many triangles, or numbers that broke), so nothing was changed.");
            return Refuse(m, !said.empty() ? said : std::string(d->name) + " could not be done on this model.");
        }
        r.ok = true;
        r.changed = !SameMesh(before, m);
        r.message = !said.empty() ? said : std::string(d->name) + (r.changed ? ": done." : ": nothing needed changing.");
        if (d->keepsFaceNumbers) for (int f = before.TriangleCount(); f < m.TriangleCount(); ++f) r.newFaces.push_back(f);
        else for (int f : made) if (f >= 0 && f < m.TriangleCount()) r.newFaces.push_back(f);
    } catch (...) {
        // Out of memory or anything else a mesh function threw: the copy taken first goes back.
        if (copied) m = std::move(before);
        return Refuse(m, std::string(d->name) + " ran out of room, so nothing was changed.");
    }
    r.vertices = (int)m.vertices.size();
    r.triangles = m.TriangleCount();
    return r;
}

std::vector<ModelOpResult> RunModelSteps(Mesh& m, const std::vector<ModelStep>& steps) {
    std::vector<ModelOpResult> out;
    if (steps.empty()) return out;
    Mesh start;
    try { start = m; } catch (...) { out.push_back(Refuse(m, "The model is too big to change in steps.")); return out; }
    for (std::size_t i = 0; i < steps.size(); ++i) {
        out.push_back(RunModelOp(m, steps[i].op, steps[i].args, steps[i].picked));
        if (out.back().ok) continue;
        m = std::move(start);
        out.back().message = "Step " + std::to_string(i + 1) + " of " + std::to_string(steps.size()) + " (" + steps[i].op + ") failed, so none of the steps were kept. " + out.back().message;
        out.back().vertices = (int)m.vertices.size();
        out.back().triangles = m.TriangleCount();
        break;
    }
    return out;
}

double DefaultAmountFor(const std::string& op, const std::string& param, const Vec3& meshSize) {
    const ModelOpDef* d = FindModelOp(op);
    const ModelOpParam* p = d ? d->Param(param) : nullptr;
    if (!p) return 0;
    const float longest = std::fmax(meshSize.x, std::fmax(meshSize.y, meshSize.z));
    if (!(p->sizeShare > 0) || !std::isfinite(longest) || !(longest > 1e-6f)) return p->def;
    return std::min(p->max, std::max(p->min, p->sizeShare * (double)longest));
}

} // namespace okay::modeling
