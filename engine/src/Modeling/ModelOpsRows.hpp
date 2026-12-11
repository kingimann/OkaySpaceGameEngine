#pragma once
// ModelOpsRows.hpp: what the files that hold the rows of the ModelOps table share (internal to the engine, not a public
// header). ModelOps() is still ONE table, in one fixed order: ModelOps.cpp gathers it by calling the area functions
// below in order. Each area is one file, so work on one area does not touch the others:
//   ModelOpsRowsMesh.cpp      faces, corners and edges, the whole model, copies, detail and clean-up
//   ModelOpsRowsSculpt.cpp    smooth subdivision, creases, sculpting, detail levels, panel lines, cutting, bumps
//   ModelOpsRowsGeometry.cpp  retopology and optimizing (fewer triangles, remeshing, holes, facing) and booleans
//   ModelOpsRowsLooks.cpp     picture wrap (UVs), packing, slots and face colours
//   ModelOpsRowsCurves.cpp    shape-keeping deform: lattice, cage, handle move
// The helpers here were the top of ModelOps.cpp; they are unchanged.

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

namespace okay::modeling::oprows {

inline bool Finite3(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// The vertex numbers the picked (usable) faces use, each once, in first-use order.
inline std::vector<int> CornersOfFaces(const Mesh& m, const std::vector<int>& faces) {
    std::vector<int> out;
    std::vector<char> seen(m.vertices.size(), 0);
    for (int f : faces)
        for (int k = 0; k < 3; ++k) {
            const int v = m.triangles[(std::size_t)f * 3 + k];
            if (!seen[(std::size_t)v]) { seen[(std::size_t)v] = 1; out.push_back(v); }
        }
    return out;
}
inline Vec3 FaceCross(const Mesh& m, int f) {
    const Vec3& a = m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3]];
    return Vec3::Cross(m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + 1]] - a, m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + 2]] - a);
}
inline Vec3 Unit(const Vec3& v) { const float l = v.Magnitude(); return l > 1e-12f ? v * (1.0f / l) : Vec3{0, 0, 0}; }

// Short number text for messages: "0.1", "2", "-3.5".
inline std::string Num(double v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}
inline bool SameWord(const std::string& a, const char* b) {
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


using P = ModelOpParam;
using U = ModelOpUnit;
using N = ModelOpNeeds;

inline P Len(const char* id, const char* label, const char* tip, double lo, double hi, double def, double share = 0) {
    P p; p.id = id; p.label = label; p.tip = tip; p.unit = U::Units; p.min = lo; p.max = hi; p.def = def; p.sizeShare = share; return p;
}
inline P Val(U unit, const char* id, const char* label, const char* tip, double lo, double hi, double def) {
    P p; p.id = id; p.label = label; p.tip = tip; p.unit = unit; p.min = lo; p.max = hi; p.def = def; return p;
}
inline P Pick(U unit, const char* id, const char* label, const char* tip, std::vector<const char*> words, int def) {
    P p; p.id = id; p.label = label; p.tip = tip; p.unit = unit; p.min = 0; p.max = (double)words.size() - 1; p.def = def; p.choices = std::move(words); return p;
}
inline P Axis(const char* tip, int def) { return Pick(U::Axis, "axis", "Direction", tip, {"x", "y", "z"}, def); }

inline ModelOpDef Row(const char* id, const char* name, const char* tip, N needs, std::vector<P> params,
               bool (*run)(Mesh&, const ModelOpCall&, std::string&), std::vector<const char*> aliases = {}) {
    ModelOpDef d; d.id = id; d.name = name; d.tip = tip; d.needs = needs; d.params = std::move(params); d.run = run; d.aliases = std::move(aliases);
    return d;
}
inline ModelOpDef Uses(ModelOpDef d, N also) { d.alsoUses = also; return d; }
inline ModelOpDef Keeps(ModelOpDef d) { d.keepsFaceNumbers = true; return d; }

// One of the seven Shape operations, through the function the Shape buttons run (ShapeOps.hpp). The row's
// settings, where it has any, replace the buttons' fixed amounts.
inline bool Shape(Mesh& m, ShapeOp op, const ModelOpCall& c, std::string& msg) {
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
inline PolyMesh AsPoly(const Mesh& m, std::vector<int>* triFace = nullptr) { return PolyMesh::FromMesh(m, {false, true, 1.0f}, triFace); }

inline const Vec3 kDirs[] = {{0, 0, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

// ---- Corner and edge edits on the welded surface ----
// A corner a person sees is every vertex at that place (a flat-shaded box keeps three copies of each corner, one per
// side). These rows work on the welded polygon form, so a moved or merged corner keeps the surface closed, and give
// the picked vertex numbers' places to find the welded corners again.
struct Welded {
    PolyMesh pm;
    std::vector<int> corner;   // mesh vertex -> welded corner (-1 = in no face)
};
inline Welded WeldedOf(const Mesh& m) {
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
inline void FinishWelded(Mesh& m, PolyMesh& pm) {
    const bool smooth = m.HasNormals();
    ReplaceWithPoly(m, pm);
    if (smooth && !(m.autoSmoothAngle > 0)) m.ComputeAutoSmoothNormals(30.0f);
    else m.RefreshNormals();
}
inline std::vector<int> WeldedCorners(const Welded& w, const std::vector<int>& verts) {
    std::set<int> out;
    for (int v : verts) if ((std::size_t)v < w.corner.size() && w.corner[(std::size_t)v] >= 0) out.insert(w.corner[(std::size_t)v]);
    return std::vector<int>(out.begin(), out.end());
}

// Crease (weight 0..1, stored as sharpness 10 x weight) every edge whose two faces meet more sharply than `degrees`.
// Faces are the welded polygons; each crease goes on the first mesh corner at each end (creases are read back
// through the same weld). Returns how many edges were marked.
inline int CreaseByAngle(Mesh& m, float degrees, float weight) {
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

// ---- The rows of each area, appended to the table in this order by ModelOps.cpp (BuildTable) ----
void AddFaceRows(std::vector<ModelOpDef>& t);      ///< ModelOpsRowsMesh.cpp: faces, corners and edges, the whole model
void AddSculptRows(std::vector<ModelOpDef>& t);    ///< ModelOpsRowsSculpt.cpp
void AddRemeshRows(std::vector<ModelOpDef>& t);    ///< ModelOpsRowsGeometry.cpp: retopology and optimizing
void AddCopyRows(std::vector<ModelOpDef>& t);      ///< ModelOpsRowsMesh.cpp: rows, circles and grids of copies
void AddBooleanRows(std::vector<ModelOpDef>& t);   ///< ModelOpsRowsGeometry.cpp: combining two models
void AddCleanupRows(std::vector<ModelOpDef>& t);   ///< ModelOpsRowsMesh.cpp: the Shape buttons, repair, pivot
void AddLookRows(std::vector<ModelOpDef>& t);      ///< ModelOpsRowsLooks.cpp
void AddDeformRows(std::vector<ModelOpDef>& t);    ///< ModelOpsRowsCurves.cpp: shape-keeping deform (lattice, cage, handle move)

} // namespace okay::modeling::oprows
