#pragma once
#include "okay/Math/Vec3.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Render/Color.hpp"
#include "okay/Render/TexturePath.hpp"
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <functional>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <unordered_map>
#include <cstdint>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace okay::modeling { struct Multires; }

namespace okay {

/// A simple indexed triangle mesh (positions + triangle indices). Enough to
/// describe 3D geometry; the editor renders these as wireframes and a future
/// GPU backend can upload them directly. `name` tags built-in primitives so they
/// can be serialized compactly.
/// A subdivision crease: the edge between vertices a and b stays sharp for `w` levels of subdivision (1 = one level).
struct EdgeCrease { int a = 0, b = 0; float w = 0.0f; };

struct Mesh {
    std::string       name;       // "Cube"/"Pyramid"/"Quad" for primitives
    std::vector<Vec3> vertices;
    std::vector<int>  triangles;  // 3 indices per triangle
    std::vector<Vec2> uvs;        // optional per-vertex UVs (parallel to vertices)
    std::vector<Color> triColors; // optional per-triangle colors (parallel to faces);
                                  // used by the renderer only when fully populated.
    std::vector<int>  polyFace;   // optional per-triangle polygon id (parallel to faces):
                                  // triangles with the same id make one quad / n-gon, so
                                  // modeling::PolyMesh gets the exact polygons back. Ignored
                                  // when its size doesn't match the triangle count.
    std::vector<Vec2> cornerUVs;  // optional UV per triangle corner (parallel to triangles).
                                  // Mesh edit mode keeps a mesh welded (one vertex per
                                  // position) with its exact UVs here, so seams survive;
                                  // SplitCornerUVs() turns them back into per-vertex uvs
                                  // for drawing. Ignored when its size doesn't match.
    std::vector<std::pair<int, int>> seams;  // UV seam edges (vertex index pairs): unwrapping
                                  // cuts the surface open along them. A pair that isn't an
                                  // edge of the mesh is ignored.
    std::vector<EdgeCrease> bevelWeights; // per-edge bevel weights (0..1, scaling the Bevel modifier's width when it is set to use weights)
    std::vector<EdgeCrease> creases; // subdivision creases (vertex pairs + sharpness); the Subdivision modifier keeps those edges sharp.
                                  // A pair that isn't an edge of the mesh is ignored.
    std::vector<Color> vertexColors; // optional per-vertex colours (parallel to vertices); the renderers blend them smoothly
                                  // across each face and multiply them with the face colour and material colour.
                                  // Ignored when its size doesn't match the vertex count.
    std::vector<float> sculptMask; // optional sculpt mask per vertex (parallel to vertices; 0 = free, 1 = held): the sculpt
                                  // brushes move a held corner less (modeling::SculptStroke). Ignored when its size doesn't
                                  // match the vertex count, so a tool that changes the corners simply leaves it unused.
    std::shared_ptr<const modeling::Multires> multires; // optional multiresolution stack (Modeling/Multires.hpp): a low
                                  // base, subdivision levels and sculpted detail; this mesh shows one of the levels.
                                  // Never changed in place (a change makes a new one), so copies of the mesh may share it.
    std::vector<int>  triSlot;    // optional per-triangle material slot (parallel to faces).
                                  // Ignored when its size doesn't match the triangle count.
    std::vector<Color> slotColors;// the colour of each material slot (slot i -> slotColors[i]).
                                  // ApplySlotColors() paints triColors from the two lists.
    std::vector<int>  triPart;    // optional per-triangle part id (parallel to faces): which named part of the model
                                  // (partNames) a face belongs to, such as "seat" or "leg/2"; -1 = in no part. Copies,
                                  // joins, deletes, welds and hides keep it exactly; every other change carries it through
                                  // InheritAttributes (a new face takes the part of the old face it grew from). Ignored
                                  // when its size doesn't match the triangle count, like polyFace.
    std::vector<std::string> partNames; // the name of each part id (triPart value i -> partNames[i])
    // Hidden geometry (Hide / Isolate in mesh edit mode): triangles taken out of the mesh and kept here by
    // value (corner positions, not vertex numbers, so later edits that renumber the vertices cannot break
    // them). Renderers, colliders and tools never see them; RevealHidden() puts them back.
    std::vector<Vec3>  hiddenPos;    // 3 per hidden triangle
    std::vector<Vec2>  hiddenUV;     // 3 per hidden triangle, or empty when the mesh had no UVs
    std::vector<int>   hiddenSlot;   // 1 per hidden triangle (-1 = none)
    std::vector<int>   hiddenPoly;   // 1 per hidden triangle: its polygon id (-1 = none)
    std::vector<Color> hiddenColor;  // 1 per hidden triangle, or empty when the mesh had no face colours
    std::vector<int>   hiddenPart;   // 1 per hidden triangle: its part (triPart, -1 = none), or empty when it had none
    std::vector<Vec3> normals;    // optional per-vertex normals (parallel to vertices);
                                  // when present the renderer smooth (Gouraud) shades.
    float autoSmoothAngle = 0.0f; // >0: normals came from ComputeAutoSmoothNormals(angle)
                                  // (serialized so the shading survives save/load)

    int TriangleCount() const { return static_cast<int>(triangles.size() / 3); }
    bool HasFaceColors() const { return (int)triColors.size() == TriangleCount() && !triColors.empty(); }
    /// Set (w > 0, at most 1) or clear (w <= 0) the bevel weight of the edge between vertices a and b.
    void SetBevelWeight(int a, int b, float w) {
        if (a == b || a < 0 || b < 0 || !std::isfinite(w)) return;
        if (a > b) std::swap(a, b);
        for (std::size_t i = 0; i < bevelWeights.size(); ++i)
            if (bevelWeights[i].a == a && bevelWeights[i].b == b) { if (w > 0.0f) bevelWeights[i].w = std::min(w, 1.0f); else bevelWeights.erase(bevelWeights.begin() + i); return; }
        if (w > 0.0f) bevelWeights.push_back({a, b, std::min(w, 1.0f)});
    }
    /// Set (w > 0) or clear (w <= 0) the subdivision crease on the edge between vertices a and b.
    void SetCrease(int a, int b, float w) {
        if (a == b || a < 0 || b < 0 || !std::isfinite(w)) return;
        if (a > b) std::swap(a, b);
        for (std::size_t i = 0; i < creases.size(); ++i)
            if (creases[i].a == a && creases[i].b == b) { if (w > 0.0f) creases[i].w = std::min(w, 10.0f); else creases.erase(creases.begin() + i); return; }
        if (w > 0.0f) creases.push_back({a, b, std::min(w, 10.0f)});
    }
    bool HasVertexColors() const { return !vertexColors.empty() && vertexColors.size() == vertices.size(); }
    /// Colour of corner vertex `v` (white without vertex colours).
    Color VertexColorOf(int v) const {
        return (HasVertexColors() && v >= 0 && v < (int)vertexColors.size()) ? vertexColors[v] : Color{1, 1, 1, 1};
    }
    /// Paint vertex colours: every vertex within `radius` of `centre` blends toward `c` by `strength` (0..1)
    /// times a smooth falloff (1 at the centre, 0 at the edge; `hardness` 0..1 keeps the centre solid longer).
    /// Creates the colour list (white) on first use. Returns how many vertices changed.
    int PaintVertices(const Vec3& centre, float radius, const Color& c, float strength, float hardness = 0.0f) {
        if (!(radius > 0.0f) || !std::isfinite(radius + centre.x + centre.y + centre.z) || !(strength > 0.0f) || vertices.empty()) return 0;
        strength = std::min(strength, 1.0f); hardness = std::clamp(hardness, 0.0f, 0.99f);
        if (!HasVertexColors()) vertexColors.assign(vertices.size(), Color{1, 1, 1, 1});
        int n = 0;
        const float r2 = radius * radius;
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const float d2 = (vertices[i] - centre).SqrMagnitude();
            if (d2 > r2) continue;
            float t = 1.0f - std::sqrt(d2) / radius;                       // 1 at the centre
            t = hardness > 0.0f ? std::min(1.0f, t / (1.0f - hardness)) : t;
            const float w = strength * t * t * (3.0f - 2.0f * t);          // smoothstep
            Color& o = vertexColors[i];
            o.r += (c.r - o.r) * w; o.g += (c.g - o.g) * w; o.b += (c.b - o.b) * w; o.a += (c.a - o.a) * w;
            ++n;
        }
        return n;
    }
    /// After a tool added vertices (extrude, inset ...) the colour list is shorter than the vertex list: pad it with white so the
    /// paint is not thrown away. A list that is LONGER (vertices were removed or renumbered) cannot be matched up and is dropped.
    /// Returns true if the list was changed.
    bool SyncVertexColors() {
        if (vertexColors.empty() || vertexColors.size() == vertices.size()) return false;
        if (vertexColors.size() < vertices.size()) vertexColors.resize(vertices.size(), Color{1, 1, 1, 1});
        else vertexColors.clear();
        return true;
    }
    /// Set the given vertices to exactly `c`. Returns how many were set.
    int FillVertexColors(const std::vector<int>& verts, const Color& c) {
        if (vertices.empty()) return 0;
        if (!HasVertexColors()) vertexColors.assign(vertices.size(), Color{1, 1, 1, 1});
        int n = 0;
        for (int v : verts) if (v >= 0 && v < (int)vertices.size()) { vertexColors[v] = c; ++n; }
        return n;
    }
    /// Blend every vertex colour toward the average of the vertices it shares a triangle with, `passes` times.
    void SmoothVertexColors(int passes = 1) {
        if (!HasVertexColors()) return;
        for (int p = 0; p < std::clamp(passes, 0, 20); ++p) {
            std::vector<Vec3> sum(vertices.size(), Vec3{0, 0, 0}); std::vector<float> asum(vertices.size(), 0.0f); std::vector<int> cnt(vertices.size(), 0);
            for (int t = 0; t < TriangleCount(); ++t) {
                const int a = triangles[t * 3], b = triangles[t * 3 + 1], c = triangles[t * 3 + 2];
                if (a < 0 || b < 0 || c < 0 || a >= (int)vertices.size() || b >= (int)vertices.size() || c >= (int)vertices.size()) continue;
                const int idx[3] = {a, b, c};
                for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) if (j != k) {
                    const Color& o = vertexColors[idx[j]];
                    sum[idx[k]] += Vec3{o.r, o.g, o.b}; asum[idx[k]] += o.a; ++cnt[idx[k]];
                }
            }
            for (std::size_t i = 0; i < vertices.size(); ++i) if (cnt[i]) {
                Color& o = vertexColors[i];
                o.r = (o.r + sum[i].x / (float)cnt[i]) * 0.5f; o.g = (o.g + sum[i].y / (float)cnt[i]) * 0.5f;
                o.b = (o.b + sum[i].z / (float)cnt[i]) * 0.5f; o.a = (o.a + asum[i] / (float)cnt[i]) * 0.5f;
            }
        }
    }
    int HiddenTriangleCount() const { return (int)(hiddenPos.size() / 3); }
    bool HasHidden() const { return !hiddenPos.empty(); }
    /// True when the hidden lists are consistent with each other (a damaged file could break that).
    bool HiddenConsistent() const {
        const std::size_t n = hiddenPos.size() / 3;
        return hiddenPos.size() % 3 == 0 && hiddenSlot.size() == n && hiddenPoly.size() == n &&
               (hiddenUV.empty() || hiddenUV.size() == n * 3) && (hiddenColor.empty() || hiddenColor.size() == n);
    }
    /// Take the given triangles out of the mesh and keep them hidden. Returns how many were hidden.
    /// Vertices only they used stay in the vertex list (nothing is renumbered), unused.
    int HideTriangles(const std::vector<int>& tris) {
        AttrGuard attrGuard_(*this);
        if (!HiddenConsistent()) { hiddenPos.clear(); hiddenUV.clear(); hiddenSlot.clear(); hiddenPoly.clear(); hiddenColor.clear(); hiddenPart.clear(); }
        const int nt = TriangleCount();
        std::vector<char> hide((std::size_t)nt, 0);
        int count = 0;
        for (int t : tris) {
            if (t < 0 || t >= nt || hide[t]) continue;
            bool ok = true;
            for (int k = 0; k < 3; ++k) { const int v = triangles[t * 3 + k]; if (v < 0 || v >= (int)vertices.size()) ok = false; }
            if (!ok) continue;
            hide[t] = 1; ++count;
        }
        if (!count) return 0;
        const bool uvv = HasUVs(), cuv = HasCornerUVs(), fc = HasFaceColors(), sl = HasSlots();
        const bool pf = (int)polyFace.size() == nt && !polyFace.empty();
        // Keep the UV list in step: it is either complete (every hidden triangle has it) or empty.
        const bool keepUV = uvv || cuv;
        if (keepUV && hiddenUV.empty() && !hiddenPos.empty()) hiddenUV.assign(hiddenPos.size(), Vec2{0, 0});
        if (!keepUV && !hiddenUV.empty()) hiddenUV.insert(hiddenUV.end(), (std::size_t)count * 3, Vec2{0, 0});
        if (fc && hiddenColor.empty() && !hiddenPos.empty()) hiddenColor.assign(hiddenPos.size() / 3, Color{1, 1, 1, 1});
        const bool pt = HasParts();
        if (pt && hiddenPart.size() != hiddenPos.size() / 3) hiddenPart.assign(hiddenPos.size() / 3, -1);
        std::vector<int> tri2, slot2, poly2, part2; std::vector<Color> col2; std::vector<Vec2> cuv2;
        for (int t = 0; t < nt; ++t) {
            if (hide[t]) {
                for (int k = 0; k < 3; ++k) {
                    const int v = triangles[t * 3 + k];
                    hiddenPos.push_back(vertices[v]);
                    if (keepUV) hiddenUV.push_back(cuv ? cornerUVs[t * 3 + k] : uvs[v]);
                }
                hiddenSlot.push_back(sl ? triSlot[t] : -1);
                hiddenPoly.push_back(pf ? polyFace[t] : -1);
                if (pt || !hiddenPart.empty()) hiddenPart.push_back(pt ? triPart[t] : -1);
                if (fc || !hiddenColor.empty()) hiddenColor.push_back(fc ? triColors[t] : Color{1, 1, 1, 1});
                continue;
            }
            tri2.insert(tri2.end(), {triangles[t * 3], triangles[t * 3 + 1], triangles[t * 3 + 2]});
            if (sl) slot2.push_back(triSlot[t]);
            if (pf) poly2.push_back(polyFace[t]);
            if (pt) part2.push_back(triPart[t]);
            if (fc) col2.push_back(triColors[t]);
            if (cuv) cuv2.insert(cuv2.end(), {cornerUVs[t * 3], cornerUVs[t * 3 + 1], cornerUVs[t * 3 + 2]});
        }
        triangles = std::move(tri2);
        if (sl) triSlot = std::move(slot2);
        if (pf) polyFace = std::move(poly2);
        if (pt) triPart = std::move(part2);
        if (fc) triColors = std::move(col2);
        if (cuv) cornerUVs = std::move(cuv2);
        name = "";
        return count;
    }
    /// Hide every triangle except the given ones (local view). Returns how many were hidden.
    int IsolateTriangles(const std::vector<int>& keep) {
        AttrGuard attrGuard_(*this);
        const int nt = TriangleCount();
        std::vector<char> k((std::size_t)nt, 0);
        for (int t : keep) if (t >= 0 && t < nt) k[t] = 1;
        std::vector<int> rest;
        for (int t = 0; t < nt; ++t) if (!k[t]) rest.push_back(t);
        return HideTriangles(rest);
    }
    /// Put every hidden triangle back (appended after the visible ones). Corners that match an existing
    /// vertex position reuse it, so the revealed faces join up with what is there. Returns the numbers of the
    /// triangles it added (so the editor can select them).
    std::vector<int> RevealHidden() {
        AttrGuard attrGuard_(*this);
        std::vector<int> added;
        if (!HiddenConsistent() || hiddenPos.empty()) { hiddenPos.clear(); hiddenUV.clear(); hiddenSlot.clear(); hiddenPoly.clear(); hiddenColor.clear(); hiddenPart.clear(); return added; }
        const int n = HiddenTriangleCount();
        std::map<std::tuple<long, long, long>, int> at;
        auto key = [](const Vec3& p) { return std::make_tuple((long)std::lround(p.x * 1e5f), (long)std::lround(p.y * 1e5f), (long)std::lround(p.z * 1e5f)); };
        for (int v = 0; v < (int)vertices.size(); ++v) at.emplace(key(vertices[v]), v);
        const bool uvv = HasUVs(), cuvWanted = HasCornerUVs(), sl = HasSlots(), fc = HasFaceColors();
        const bool hidPart = (int)hiddenPart.size() == n && (HasParts() || std::any_of(hiddenPart.begin(), hiddenPart.end(), [](int p) { return p >= 0; }));
        if (hidPart && !HasParts()) triPart.assign((std::size_t)TriangleCount(), -1);
        const bool hadPoly = (int)polyFace.size() == TriangleCount() && !polyFace.empty();
        int polyBase = 0;
        if (hadPoly) for (int id : polyFace) polyBase = std::max(polyBase, id + 1);
        const bool hasHidUV = !hiddenUV.empty();
        if (!uvv && !uvs.empty()) uvs.clear();
        const bool padUV = uvv;                               // new vertices need a UV entry too
        const bool padNrm = HasNormals();
        const bool padVC = HasVertexColors();
        const int firstNew = TriangleCount();
        std::map<int, int> polyMap;                            // hidden polygon id -> id in this mesh
        const bool anyHiddenPoly = std::any_of(hiddenPoly.begin(), hiddenPoly.end(), [](int p) { return p >= 0; });
        for (int t = 0; t < n; ++t) {
            for (int k = 0; k < 3; ++k) {
                const Vec3& p = hiddenPos[t * 3 + k];
                auto it = at.find(key(p));
                int v;
                if (it == at.end()) {
                    v = (int)vertices.size();
                    vertices.push_back(p);
                    if (padUV) uvs.push_back(hasHidUV ? hiddenUV[t * 3 + k] : Vec2{0, 0});
                    if (padNrm) normals.push_back(Vec3{0, 1, 0});
                    if (padVC) vertexColors.push_back(Color{1, 1, 1, 1});
                    at.emplace(key(p), v);
                } else v = it->second;
                triangles.push_back(v);
                if (cuvWanted) cornerUVs.push_back(hasHidUV ? hiddenUV[t * 3 + k] : Vec2{0, 0});
            }
            if (sl) triSlot.push_back(hiddenSlot[t] >= 0 ? hiddenSlot[t] : 0);
            if (hidPart) triPart.push_back(hiddenPart[t]);
            if (fc) triColors.push_back(hiddenColor.empty() ? Color{1, 1, 1, 1} : hiddenColor[t]);
            if (hadPoly || anyHiddenPoly) {
                int id = hiddenPoly[t];
                if (id >= 0) { auto it = polyMap.find(id); if (it == polyMap.end()) it = polyMap.emplace(id, polyBase + (int)polyMap.size()).first; id = it->second; }
                else id = polyBase + 100000 + t;
                if ((int)polyFace.size() == TriangleCount() - 1) polyFace.push_back(id);
            }
            added.push_back(firstNew + t);
        }
        // A mesh whose polygon list could not be kept in step falls back to recovering quads from the triangles.
        if (!polyFace.empty() && (int)polyFace.size() != TriangleCount()) polyFace.clear();
        hiddenPos.clear(); hiddenUV.clear(); hiddenSlot.clear(); hiddenPoly.clear(); hiddenColor.clear(); hiddenPart.clear();
        name = "";
        RefreshNormals();
        return added;
    }
    bool HasSlots() const { return !triSlot.empty() && (int)triSlot.size() == TriangleCount(); }
    bool HasParts() const { return !triPart.empty() && (int)triPart.size() == TriangleCount(); }
    /// The id of the part called `partName` (-1 when there is none, or for an empty name).
    int FindPart(const std::string& partName) const {
        for (std::size_t i = 0; i < partNames.size(); ++i) if (partNames[i] == partName) return (int)i;
        return -1;
    }
    /// The id of the part called `partName`, added to partNames when it is new. -1 for an empty name.
    int PartIdOf(const std::string& partName) {
        if (partName.empty()) return -1;
        const int id = FindPart(partName);
        if (id >= 0) return id;
        partNames.push_back(partName);
        return (int)partNames.size() - 1;
    }
    /// The part name of triangle `t` ("" when it is in no part or the list is not in step).
    std::string PartNameOf(int t) const {
        if (!HasParts() || t < 0 || t >= TriangleCount()) return std::string();
        const int p = triPart[(std::size_t)t];
        return p >= 0 && p < (int)partNames.size() ? partNames[(std::size_t)p] : std::string();
    }
    /// Put the chosen triangles in the part called `partName` (making the list, every face in no part, when there is
    /// none). Numbers out of range are skipped. Returns how many triangles changed part.
    int AssignPart(const std::vector<int>& tris, const std::string& partName) {
        const int id = PartIdOf(partName);
        if (!HasParts()) triPart.assign((std::size_t)TriangleCount(), -1);
        int n = 0;
        for (int t : tris)
            if (t >= 0 && t < TriangleCount() && triPart[(std::size_t)t] != id) { triPart[(std::size_t)t] = id; ++n; }
        return n;
    }
    /// Every triangle in the one part `partName` (a part made on its own, before it is joined to others).
    void SetWholePart(const std::string& partName) {
        triPart.clear(); partNames.clear();
        const int id = PartIdOf(partName);
        triPart.assign((std::size_t)TriangleCount(), id);
    }
    /// The triangles of part `id` (empty when there are no parts).
    std::vector<int> PartTriangles(int id) const {
        std::vector<int> r;
        if (HasParts()) for (int t = 0; t < TriangleCount(); ++t) if (triPart[(std::size_t)t] == id) r.push_back(t);
        return r;
    }
    void ClearParts() { triPart.clear(); partNames.clear(); }
    /// After a tool that does not know parts rebuilt this mesh from `old` (and, for a tool that takes a second model,
    /// from `also` too): faces with no part, or every face when the list is out of step, take the part of the old face
    /// they grew from, found by place (InheritAttributes on the parts alone, so no other list is touched).
    void InheritParts(const Mesh& old, const Mesh* also = nullptr) {
        if (HasParts() && partNames.empty() && !old.partNames.empty()) partNames = old.partNames;   // a tool that kept the ids but not the names
        if (HasParts() && std::find(triPart.begin(), triPart.end(), -1) == triPart.end()) return;
        auto partsOnly = [](const Mesh& from) {
            Mesh r;
            r.vertices = from.vertices;
            r.triangles = from.triangles;
            r.triPart = from.HasParts() ? from.triPart : std::vector<int>((std::size_t)from.TriangleCount(), -1);
            r.partNames = from.partNames;
            return r;
        };
        if (!old.HasParts() && !(also && also->HasParts())) return;
        Mesh ref = partsOnly(old);
        if (also) ref.Combine(partsOnly(*also));
        if (!HasParts()) { triPart.clear(); partNames.clear(); }
        InheritAttributes(ref);
    }
    /// Number of material slots in use: the table size, or one past the highest slot assigned.
    int SlotCount() const {
        int n = (int)slotColors.size();
        if (HasSlots()) for (int s : triSlot) n = std::max(n, s + 1);
        return n;
    }
    /// Give the chosen triangles to `slot` (creating the triangle list, all in slot 0,
    /// on first use) and grow the colour table (white) to hold it. Returns how many
    /// triangles changed slot. Out-of-range triangle numbers and negative slots are ignored.
    int AssignSlot(const std::vector<int>& tris, int slot) {
        if (slot < 0 || slot > 255) return 0;
        if (!HasSlots()) triSlot.assign((std::size_t)TriangleCount(), 0);
        while ((int)slotColors.size() <= slot) slotColors.push_back(Color{1, 1, 1, 1});
        int n = 0;
        for (int t : tris)
            if (t >= 0 && t < TriangleCount() && triSlot[t] != slot) { triSlot[t] = slot; ++n; }
        return n;
    }
    /// The triangles grouped by material slot (stable: within a slot they keep their order): `order` lists the triangle
    /// numbers slot by slot, `groups` has {slot, first position in `order`, count} for each slot present, smallest slot
    /// first. Without slots there is one group (slot 0) holding every triangle. The OpenGL renderer draws one range per
    /// group so each slot can have its own picture.
    struct SlotGroups { std::vector<int> order; std::vector<std::array<int, 3>> groups; };
    SlotGroups GroupBySlot() const {
        SlotGroups g;
        const int nt = TriangleCount();
        g.order.resize((std::size_t)nt);
        for (int t = 0; t < nt; ++t) g.order[t] = t;
        if (HasSlots()) std::stable_sort(g.order.begin(), g.order.end(), [&](int x, int y) { return triSlot[x] < triSlot[y]; });
        for (int i = 0; i < nt; ++i) {
            const int slot = HasSlots() ? triSlot[g.order[i]] : 0;
            if (g.groups.empty() || g.groups.back()[0] != slot) g.groups.push_back({slot, i, 0});
            ++g.groups.back()[2];
        }
        return g;
    }
    /// Triangles in `slot`.
    std::vector<int> TrianglesInSlot(int slot) const {
        std::vector<int> r;
        if (HasSlots()) for (int t = 0; t < TriangleCount(); ++t) if (triSlot[t] == slot) r.push_back(t);
        return r;
    }
    /// Paint every triangle with its slot's colour (triColors). Slot colours beyond the table are white.
    /// Does nothing without slots. This is how the renderers (which all draw triColors) show slots.
    void ApplySlotColors() {
        if (!HasSlots()) return;
        triColors.resize(triSlot.size());
        for (std::size_t t = 0; t < triSlot.size(); ++t) {
            const int s = triSlot[t];
            triColors[t] = (s >= 0 && s < (int)slotColors.size()) ? slotColors[s] : Color{1, 1, 1, 1};
        }
    }
    /// Remove all slot data (the triangle list and the colour table).
    void ClearSlots() { triSlot.clear(); slotColors.clear(); }
    /// Remove one material slot: its faces fall back to slot 0 (or slot 1, which becomes 0, when slot 0 is the one removed),
    /// later slots move down by one and the colour list loses that entry. The last slot left cannot be removed (use
    /// ClearSlots). Returns false when `slot` is not a slot or is the only one.
    bool RemoveSlot(int slot) {
        const int n = std::max(SlotCount(), (int)slotColors.size());
        if (slot < 0 || slot >= n || n <= 1) return false;
        for (int& t : triSlot) { if (t == slot) t = 0; else if (t > slot) --t; }
        if (slot < (int)slotColors.size()) slotColors.erase(slotColors.begin() + slot);
        return true;
    }
    /// Move slot `from` to position `to` (the slots in between shift by one); faces keep their slot, so what they look like
    /// does not change. False when either number is not a slot.
    bool MoveSlot(int from, int to) {
        const int n = std::max(SlotCount(), (int)slotColors.size());
        if (from < 0 || to < 0 || from >= n || to >= n) return false;
        if (from == to) return true;
        std::vector<int> map((size_t)n);                      // old slot -> new slot
        std::vector<int> order; for (int i = 0; i < n; ++i) if (i != from) order.push_back(i);
        order.insert(order.begin() + to, from);               // order[newSlot] = oldSlot
        for (int ns = 0; ns < n; ++ns) map[(size_t)order[(size_t)ns]] = ns;
        for (int& t : triSlot) if (t >= 0 && t < n) t = map[(size_t)t];
        if ((int)slotColors.size() == n) { std::vector<Color> c((size_t)n); for (int ns = 0; ns < n; ++ns) c[(size_t)ns] = slotColors[(size_t)order[(size_t)ns]]; slotColors = std::move(c); }
        return true;
    }
    bool HasNormals() const { return normals.size() == vertices.size() && !vertices.empty(); }
    bool HasCornerUVs() const { return !cornerUVs.empty() && cornerUVs.size() == triangles.size(); }
    bool HasUVs() const { return uvs.size() == vertices.size() && !uvs.empty(); }

    /// UV seams are vertex pairs, so an operator that renumbers or splits vertices breaks them. Rebuild them from the old
    /// mesh by position: a seam whose two ends are still vertices at the same places stays a seam, and when an end moved
    /// to the middle of the old seam (the edge was split) both halves are seams.
    void RemapSeams(const Mesh& old) {
        if (old.seams.empty()) return;
        std::map<std::tuple<float, float, float>, int> at;
        for (int i = 0; i < (int)vertices.size(); ++i) at.emplace(std::make_tuple(vertices[(size_t)i].x, vertices[(size_t)i].y, vertices[(size_t)i].z), i);
        auto find = [&](int hint, const Vec3& p) {   // the same index when that vertex did not move, else a vertex at the same place
            if (hint >= 0 && hint < (int)vertices.size() && vertices[(size_t)hint] == p) return hint;
            auto it = at.find(std::make_tuple(p.x, p.y, p.z)); return it == at.end() ? -1 : it->second; };
        std::set<std::pair<int, int>> out;
        auto add = [&](int a, int b) { if (a >= 0 && b >= 0 && a != b) out.insert({std::min(a, b), std::max(a, b)}); };
        for (const auto& sm : old.seams) {
            if (sm.first < 0 || sm.second < 0 || sm.first >= (int)old.vertices.size() || sm.second >= (int)old.vertices.size()) continue;
            const Vec3 pa = old.vertices[(size_t)sm.first], pb = old.vertices[(size_t)sm.second];
            const int a = find(sm.first, pa), b = find(sm.second, pb), m = find(-1, (pa + pb) * 0.5f);
            if (a >= 0 && b >= 0) add(a, b);
            else if (a >= 0 && b < 0 && m >= 0) add(a, m);
            else if (b >= 0 && a < 0 && m >= 0) add(m, b);
            if (a >= 0 && b >= 0 && m >= 0 && m != a && m != b) { out.erase({std::min(a, b), std::max(a, b)}); add(a, m); add(m, b); }
        }
        seams.assign(out.begin(), out.end());
    }
    /// After an operator that added, removed or reordered vertices or faces: give back what it left at the wrong
    /// size. `old` is the mesh before the operator. A new vertex takes the UV and vertex colour of the nearest old
    /// vertex, a new face the material slot and face colour of the old face whose middle is nearest (so extruded,
    /// inset and subdivided faces keep the look of the face they came from). Vertices and faces that did not move
    /// keep their own values exactly. Polygon ids and per-corner UVs cannot be carried over this way and are
    /// dropped (the editor rebuilds polygons from the triangles). Lists that are already the right size are not touched.
    void InheritAttributes(const Mesh& old) {
        const int nv = (int)vertices.size(), nt = TriangleCount();
        if (!polyFace.empty() && (int)polyFace.size() != nt) polyFace.clear();
        const bool needCU = old.HasCornerUVs() && !HasCornerUVs();
        if (!needCU && !cornerUVs.empty() && cornerUVs.size() != triangles.size()) cornerUVs.clear();
        RemapSeams(old);
        const bool needUV = old.HasUVs() && !HasUVs(), needVC = old.HasVertexColors() && !HasVertexColors();
        const bool needSlot = old.HasSlots() && !HasSlots(), needFC = old.HasFaceColors() && !HasFaceColors();
        // Parts: a list of the wrong size is rebuilt, and in a list of the right size a face in no part (-1, made by a
        // tool that does not know parts) takes the part of the face it grew from, when the old mesh had every face in one.
        const bool partsSized = HasParts();
        bool needPart = false;
        if (old.HasParts()) {
            if (!partsSized) needPart = true;
            else if (std::find(old.triPart.begin(), old.triPart.end(), -1) == old.triPart.end())
                needPart = std::find(triPart.begin(), triPart.end(), -1) != triPart.end();
        }
        if (nt > 0 && !partsSized && !triPart.empty() && !needPart) triPart.clear();
        if (needPart && partNames.empty()) partNames = old.partNames;
        if (nv == 0 || (!needUV && !needVC && !needSlot && !needFC && !needCU && !needPart)) return;
        struct Grid {
            float cell = 1.0f; std::unordered_map<long long, std::vector<int>> cells; const std::vector<Vec3>* pts = nullptr;
            long long Key(int x, int y, int z) const { return ((long long)(x & 0x1FFFFF) << 42) ^ ((long long)(y & 0x1FFFFF) << 21) ^ (long long)(z & 0x1FFFFF); }
            void Build(const std::vector<Vec3>& p) {
                pts = &p; Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
                for (const Vec3& v : p) { lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)}; hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)}; }
                const float ext = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-3f});
                cell = std::max(ext / std::max(1.0f, std::cbrt((float)p.size())), 1e-4f);
                for (int i = 0; i < (int)p.size(); ++i) cells[Key((int)std::floor(p[i].x / cell), (int)std::floor(p[i].y / cell), (int)std::floor(p[i].z / cell))].push_back(i);
            }
            std::vector<int> NearestK(const Vec3& q, int K) const {   // the K points nearest to q (fewer when there are fewer)
                std::vector<std::pair<float, int>> got;
                if (!pts || pts->empty()) return {};
                const int cx = (int)std::floor(q.x / cell), cy = (int)std::floor(q.y / cell), cz = (int)std::floor(q.z / cell);
                for (int r = 0; r <= 8; ++r) {
                    for (int x = cx - r; x <= cx + r; ++x) for (int y = cy - r; y <= cy + r; ++y) for (int z = cz - r; z <= cz + r; ++z) {
                        if (std::max({std::abs(x - cx), std::abs(y - cy), std::abs(z - cz)}) != r) continue;
                        auto it = cells.find(Key(x, y, z)); if (it == cells.end()) continue;
                        for (int i : it->second) got.push_back({((*pts)[i] - q).SqrMagnitude(), i});
                    }
                    if ((int)got.size() >= K) { std::nth_element(got.begin(), got.begin() + (K - 1), got.end()); if (std::sqrt(got[(size_t)K - 1].first) <= (float)r * cell) break; }
                }
                std::sort(got.begin(), got.end());
                std::vector<int> out; for (size_t i = 0; i < got.size() && (int)i < K; ++i) out.push_back(got[i].second);
                return out;
            }
            int Nearest(const Vec3& q) const {
                if (!pts || pts->empty()) return -1;
                const int cx = (int)std::floor(q.x / cell), cy = (int)std::floor(q.y / cell), cz = (int)std::floor(q.z / cell);
                int best = -1; float bd = 1e30f;
                for (int r = 0; r <= 6; ++r) {
                    for (int x = cx - r; x <= cx + r; ++x) for (int y = cy - r; y <= cy + r; ++y) for (int z = cz - r; z <= cz + r; ++z) {
                        if (std::max({std::abs(x - cx), std::abs(y - cy), std::abs(z - cz)}) != r) continue;   // only the new shell
                        auto it = cells.find(Key(x, y, z)); if (it == cells.end()) continue;
                        for (int i : it->second) { const float d = ((*pts)[i] - q).SqrMagnitude(); if (d < bd) { bd = d; best = i; } }
                    }
                    if (best >= 0 && std::sqrt(bd) <= (float)r * cell) break;
                }
                return best;
            }
        };
        auto centroids = [](const Mesh& m) {
            std::vector<Vec3> c((size_t)m.TriangleCount());
            for (int t = 0; t < m.TriangleCount(); ++t) {
                Vec3 sum{0, 0, 0};
                for (int k = 0; k < 3; ++k) { const int i = m.triangles[t * 3 + k]; if (i >= 0 && i < (int)m.vertices.size()) sum = sum + m.vertices[i]; }
                c[(size_t)t] = sum * (1.0f / 3.0f);
            }
            return c;
        };
        if (needUV || needVC) {
            Grid g; g.Build(old.vertices);
            std::vector<Vec2> nu; std::vector<Color> nc;
            for (int i = 0; i < nv; ++i) {
                int src = (i < (int)old.vertices.size() && old.vertices[(size_t)i] == vertices[(size_t)i]) ? i : g.Nearest(vertices[(size_t)i]);
                if (src < 0) src = 0;
                if (needUV) nu.push_back(old.uvs[(size_t)src]);
                if (needVC) nc.push_back(old.vertexColors[(size_t)src]);
            }
            if (needUV) uvs = std::move(nu);
            if (needVC) vertexColors = std::move(nc);
        }
        if (needSlot || needFC || needCU || needPart) {
            const std::vector<Vec3> oc = centroids(old), nc = centroids(*this);
            Grid g; g.Build(oc);
            // The old face a new face grew from: of the few old faces whose middles are nearest, the one whose surface
            // is closest to the new face's middle (a face on a big flat triangle is not nearest by its middle alone).
            auto distToOld = [&](int ot, const Vec3& p) {
                const int i0 = old.triangles[(size_t)ot * 3], i1 = old.triangles[(size_t)ot * 3 + 1], i2 = old.triangles[(size_t)ot * 3 + 2];
                if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= (int)old.vertices.size() || i1 >= (int)old.vertices.size() || i2 >= (int)old.vertices.size()) return 1e30f;
                const Vec3 a = old.vertices[(size_t)i0], b = old.vertices[(size_t)i1], c = old.vertices[(size_t)i2];
                const Vec3 e0 = b - a, e1 = c - a, d = p - a;
                const float d00 = Vec3::Dot(e0, e0), d01 = Vec3::Dot(e0, e1), d11 = Vec3::Dot(e1, e1), d20 = Vec3::Dot(d, e0), d21 = Vec3::Dot(d, e1);
                const float den = d00 * d11 - d01 * d01;
                float v = 0, w = 0;
                if (std::fabs(den) > 1e-20f) { v = (d11 * d20 - d01 * d21) / den; w = (d00 * d21 - d01 * d20) / den; }
                float u = std::max(1.0f - v - w, 0.0f); v = std::max(v, 0.0f); w = std::max(w, 0.0f);
                const float sum = u + v + w; if (sum > 1e-12f) { u /= sum; v /= sum; w /= sum; } else { u = 1; v = w = 0; }
                return (a * u + b * v + c * w - p).SqrMagnitude();
            };
            auto parent = [&](const Vec3& p) {
                int best = -1; float bd = 1e30f;
                for (int ot : g.NearestK(p, 12)) { const float d = distToOld(ot, p); if (d < bd) { bd = d; best = ot; } }
                return best;
            };
            std::vector<int> ns, np; std::vector<Color> nf; std::vector<Vec2> ncu;
            for (int t = 0; t < nt; ++t) {
                if (needPart && partsSized && triPart[(size_t)t] >= 0 && !needSlot && !needFC && !needCU) { np.push_back(triPart[(size_t)t]); continue; }
                int src = (t < (int)oc.size() && oc[(size_t)t] == nc[(size_t)t]) ? t : parent(nc[(size_t)t]);
                if (src < 0) src = 0;
                if (needCU) {
                    // Per-corner UVs: a corner that sits where an old corner was keeps its UV; any other point takes the UV
                    // found by walking the old triangle it grew from (barycentric, clamped to the triangle), so UV islands survive.
                    const int oi[3] = {old.triangles[(size_t)src * 3], old.triangles[(size_t)src * 3 + 1], old.triangles[(size_t)src * 3 + 2]};
                    const bool okOld = oi[0] >= 0 && oi[1] >= 0 && oi[2] >= 0 && oi[0] < (int)old.vertices.size() && oi[1] < (int)old.vertices.size() && oi[2] < (int)old.vertices.size();
                    for (int k = 0; k < 3; ++k) {
                        const int ni = triangles[(size_t)t * 3 + k];
                        const Vec3 p = (ni >= 0 && ni < nv) ? vertices[(size_t)ni] : Vec3{0, 0, 0};
                        Vec2 uv = old.cornerUVs[(size_t)src * 3];
                        if (okOld) {
                            const Vec3 a = old.vertices[(size_t)oi[0]], b = old.vertices[(size_t)oi[1]], c = old.vertices[(size_t)oi[2]];
                            const Vec3 e0 = b - a, e1 = c - a, d = p - a;
                            const float d00 = Vec3::Dot(e0, e0), d01 = Vec3::Dot(e0, e1), d11 = Vec3::Dot(e1, e1), d20 = Vec3::Dot(d, e0), d21 = Vec3::Dot(d, e1);
                            const float den = d00 * d11 - d01 * d01;
                            float v = 0, w = 0;
                            if (std::fabs(den) > 1e-20f) { v = (d11 * d20 - d01 * d21) / den; w = (d00 * d21 - d01 * d20) / den; }
                            float u = 1.0f - v - w;
                            u = std::max(u, 0.0f); v = std::max(v, 0.0f); w = std::max(w, 0.0f);
                            const float sum = u + v + w; if (sum > 1e-12f) { u /= sum; v /= sum; w /= sum; } else { u = 1; v = w = 0; }
                            const Vec2 &ua = old.cornerUVs[(size_t)src * 3], &ub = old.cornerUVs[(size_t)src * 3 + 1], &uc = old.cornerUVs[(size_t)src * 3 + 2];
                            uv = Vec2{ua.x * u + ub.x * v + uc.x * w, ua.y * u + ub.y * v + uc.y * w};
                        }
                        ncu.push_back(uv);
                    }
                }
                if (needSlot) ns.push_back(old.triSlot[(size_t)src]);
                if (needFC) nf.push_back(old.triColors[(size_t)src]);
                if (needPart) np.push_back(partsSized && triPart[(size_t)t] >= 0 ? triPart[(size_t)t] : old.triPart[(size_t)src]);
            }
            if (needSlot) { triSlot = std::move(ns); if (slotColors.empty()) slotColors = old.slotColors; }
            if (needPart) triPart = std::move(np);
            if (needFC) triColors = std::move(nf);
            if (needCU) cornerUVs = std::move(ncu);
        }
    }
    /// Put at the top of an operator: when the operator returns, whatever it left at the wrong size is rebuilt from
    /// the mesh as it was (see InheritAttributes). Costs one copy of the mesh, and only when it carries such lists.
    struct AttrGuard {
        Mesh& m; std::unique_ptr<Mesh> before;
        explicit AttrGuard(Mesh& mesh) : m(mesh) { if (m.HasUVs() || m.HasVertexColors() || m.HasSlots() || m.HasFaceColors() || m.HasCornerUVs() || m.HasParts() || !m.seams.empty()) before.reset(new Mesh(m)); }
        ~AttrGuard() { if (before) m.InheritAttributes(*before); }
    };

    /// Copy the per-vertex UVs onto the triangle corners (before a weld would
    /// merge vertices that sit on a UV seam). Keeps existing corner UVs.
    void CaptureCornerUVs() {
        if (HasCornerUVs() || !HasUVs()) return;
        cornerUVs.resize(triangles.size());
        for (std::size_t i = 0; i < triangles.size(); ++i) {
            const int v = triangles[i];
            cornerUVs[i] = (v >= 0 && v < (int)uvs.size()) ? uvs[v] : Vec2{0, 0};
        }
    }

    /// The same surface with one vertex per (vertex, corner UV), so per-vertex
    /// uvs are exact again: what renderers and exporters need. Vertex i stays
    /// vertex i (with the UV of its first corner) and copies split off at seams
    /// come after, so seams and selections keep their numbers and a later
    /// weld folds the copies back. Without corner UVs it's a plain copy.
    Mesh SplitCornerUVs() const {
        Mesh m = *this;
        if (!HasCornerUVs()) return m;
        m.cornerUVs.clear();
        const int nv = (int)vertices.size();
        const bool nrm = HasNormals();
        std::vector<char> seen(nv, 0);
        m.uvs.assign(nv, Vec2{0, 0});
        for (std::size_t i = 0; i < triangles.size(); ++i) {
            const int v = triangles[i];
            if (v >= 0 && v < nv && !seen[v]) { seen[v] = 1; m.uvs[v] = cornerUVs[i]; }
        }
        std::map<std::tuple<int, long, long>, int> copy;
        for (std::size_t i = 0; i < triangles.size(); ++i) {
            const int v = triangles[i];
            if (v < 0 || v >= nv) continue;
            const Vec2 t = cornerUVs[i];
            if (std::fabs(t.x - m.uvs[v].x) <= 1e-6f && std::fabs(t.y - m.uvs[v].y) <= 1e-6f) continue;
            const auto key = std::make_tuple(v, std::lround(t.x * 1e6f), std::lround(t.y * 1e6f));
            auto it = copy.find(key);
            if (it == copy.end()) {
                it = copy.emplace(key, (int)m.vertices.size()).first;
                m.vertices.push_back(vertices[v]);
                m.uvs.push_back(t);
                if (nrm) m.normals.push_back(normals[v]);
                if (HasVertexColors()) m.vertexColors.push_back(vertexColors[v]);
            }
            m.triangles[i] = it->second;
        }
        return m;
    }

    /// Compute per-vertex smooth normals for Gouraud shading. Vertices sharing a
    /// position (even across separately-built parts) are grouped so the normal is
    /// averaged across the seam — this both rounds curved surfaces and hides the
    /// joins between assembled body parts. Area-weighted (uses un-normalized face
    /// normals) for a natural result.
    void ComputeSmoothNormals() {
        autoSmoothAngle = 0.0f;               // fully smooth supersedes auto-smooth
        normals.assign(vertices.size(), Vec3{0, 0, 0});
        struct KeyHash { std::size_t operator()(const std::tuple<int, int, int>& k) const {
            std::uint64_t h = (std::uint64_t)(std::uint32_t)std::get<0>(k) * 0x9E3779B97F4A7C15ull;
            h ^= (std::uint64_t)(std::uint32_t)std::get<1>(k) * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
            h ^= (std::uint64_t)(std::uint32_t)std::get<2>(k) * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
            return (std::size_t)h; } };
        std::unordered_map<std::tuple<int, int, int>, int, KeyHash> rep;   // (a hash table: a dense sculpt has millions of corners)
        rep.reserve(vertices.size());
        std::vector<int> grp(vertices.size());
        auto key = [](const Vec3& p) {
            return std::make_tuple((int)std::lround(p.x * 2048.0f),
                                   (int)std::lround(p.y * 2048.0f),
                                   (int)std::lround(p.z * 2048.0f));
        };
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            auto k = key(vertices[i]);
            auto it = rep.find(k);
            grp[i] = (it == rep.end()) ? (rep[k] = (int)i) : it->second;
        }
        for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
            int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            if (!VertexNumbersInRange(a, b, c)) continue;   // a damaged triangle adds nothing and is never read
            Vec3 fn = Vec3::Cross(vertices[b] - vertices[a], vertices[c] - vertices[a]);
            normals[grp[a]] += fn; normals[grp[b]] += fn; normals[grp[c]] += fn;
        }
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            Vec3 n = normals[grp[i]];
            float m = n.Magnitude();
            normals[i] = m > 1e-8f ? n * (1.0f / m) : Vec3{0, 1, 0};
        }
    }

    /// Angle-based shading (Blender's Auto Smooth): smooth normals across edges
    /// where adjacent faces meet at less than `angleDeg`, hard splits where they
    /// meet sharper — a cylinder gets a smooth barrel with crisp cap rims in one
    /// click, no manual smooth/flat juggling. Rebuilds the vertex list (corners in
    /// different smoothing groups get their own vertex copies); keeps UVs (split
    /// per seam) and per-face colors. Remembered in `autoSmoothAngle` so the scene
    /// serializer can restore the same shading on load.
    void ComputeAutoSmoothNormals(float angleDeg = 30.0f) {
        const int nt = (int)triangles.size() / 3;
        if (nt == 0 || vertices.empty()) return;
        // This rebuilds the vertex list from the triangles, so one vertex number out of range would be read:
        // a damaged mesh keeps the normals it has (Repair or Cleanup it first).
        for (int t = 0; t < nt; ++t) if (!TriangleUsable(t)) return;
        const float cosT = std::cos(angleDeg * 0.01745329252f);
        const bool hasUV = uvs.size() == vertices.size();
        // Area-weighted face normals (+ unit copies for the angle tests). Zero-area
        // triangles carry no orientation: they join whatever group is available
        // without contributing to (or being tested against) its normal.
        std::vector<Vec3> fn(nt), fu(nt);
        std::vector<char> fdeg(nt, 0);
        for (int t = 0; t < nt; ++t) {
            const Vec3& a = vertices[triangles[t * 3]];
            fn[t] = Vec3::Cross(vertices[triangles[t * 3 + 1]] - a,
                                vertices[triangles[t * 3 + 2]] - a);
            float m = fn[t].Magnitude();
            if (m > 1e-12f) fu[t] = fn[t] * (1.0f / m);
            else { fu[t] = Vec3{0, 1, 0}; fdeg[t] = 1; }
        }
        // Corners around each coincident-position vertex.
        std::vector<int> rep = CoincidentReps();
        // Indexed by representative vertex (visited in ascending order, as an ordered map would): no allocation per corner group.
        std::vector<std::vector<std::pair<int, int>>> corners(vertices.size());   // rep -> (tri, slot)
        for (int t = 0; t < nt; ++t)
            for (int k = 0; k < 3; ++k)
                corners[rep[triangles[t * 3 + k]]].push_back({t, k});
        Mesh out;
        out.triangles.assign(triangles.size(), 0);
        out.vertices.reserve(vertices.size() + vertices.size() / 4);
        out.normals.reserve(vertices.size() + vertices.size() / 4);
        for (auto& cvv : corners) {
            if (cvv.empty()) continue;
            struct { std::vector<std::pair<int, int>>& second; } cv{cvv};
            // Greedy smoothing groups at this vertex: a corner joins the first group
            // whose average normal is within the angle of its face's normal.
            std::vector<Vec3> gSum;
            std::vector<std::vector<std::pair<int, int>>> gMembers;
            for (auto& tk : cv.second) {
                int t = tk.first, gi = -1;
                float sign = 1.0f;
                if (fdeg[t]) {
                    // No orientation of its own: ride along with the first group.
                    if (gSum.empty()) { gSum.push_back({0, 0, 0}); gMembers.emplace_back(); }
                    gMembers[0].push_back(tk);
                    continue;
                }
                for (int g = 0; g < (int)gSum.size(); ++g) {
                    Vec3 gn = gSum[g]; float m = gn.Magnitude();
                    if (m < 1e-12f) continue;
                    // Sign-tolerant: several built-in generators (and hand edits)
                    // carry mixed winding, so a flipped-but-parallel neighbor still
                    // belongs to the group — accumulate it sign-aligned instead of
                    // letting it cancel the average to zero.
                    float d = Vec3::Dot(gn * (1.0f / m), fu[t]);
                    if (d >= cosT)       { gi = g; sign =  1.0f; break; }
                    else if (-d >= cosT) { gi = g; sign = -1.0f; break; }
                }
                if (gi < 0) { gSum.push_back({0, 0, 0}); gMembers.emplace_back(); gi = (int)gSum.size() - 1; }
                gSum[gi] += fn[t] * sign;
                gMembers[gi].push_back(tk);
            }
            for (int g = 0; g < (int)gSum.size(); ++g) {
                Vec3 n = gSum[g]; float m = n.Magnitude();
                n = m > 1e-12f ? n * (1.0f / m) : Vec3{0, 1, 0};
                // One output vertex per (group, uv) so texture seams keep their UVs.
                // (Corners are matched by exact position and exact UV: vertices a few thousandths apart share a smoothing group,
                // but each keeps its own position, so thin features such as wiper blades are not squeezed flat.)
                struct Made { float ux, uy; Vec3 p; int vi; };
                std::vector<Made> made;
                for (auto& tk : gMembers[g]) {
                    int src = triangles[tk.first * 3 + tk.second];
                    float ux = 0, uy = 0;
                    if (hasUV) { ux = uvs[src].x; uy = uvs[src].y; }   // exact: a corner keeps the UV it had
                    const Vec3& sp = vertices[src];
                    int vi = -1;
                    for (const Made& m : made)
                        if (m.ux == ux && m.uy == uy && m.p.x == sp.x && m.p.y == sp.y && m.p.z == sp.z) { vi = m.vi; break; }
                    if (vi < 0) {
                        vi = (int)out.vertices.size();
                        out.vertices.push_back(sp);
                        out.normals.push_back(n);
                        if (hasUV) out.uvs.push_back(uvs[src]);
                        made.push_back({ux, uy, sp, vi});
                    }
                    out.triangles[tk.first * 3 + tk.second] = vi;
                }
            }
        }
        vertices = std::move(out.vertices);
        normals  = std::move(out.normals);
        triangles = std::move(out.triangles);
        if (hasUV) uvs = std::move(out.uvs); else uvs.clear();
        autoSmoothAngle = angleDeg;   // triColors are per-face and index-stable: keep
        name = "";
    }

    /// Keep normals valid after an edit WITHOUT changing the mesh's shading mode:
    /// if it was smooth-shaded (had per-vertex normals) recompute them at the new
    /// resolution; if it had none, leave it flat (the renderer face-shades). This
    /// fixes lighting after edits that add/move vertices (Subdivide, deformers) —
    /// otherwise a stale, wrong-sized normals array corrupts the shading.
    void RefreshNormals() {
        if (normals.empty()) return;                 // flat-shaded: stay flat (face normals)
        ComputeSmoothNormals();                       // was smooth: rebuild at the new resolution
    }

    // ---- Size limit shared by every tool that multiplies triangles --------
    /// The most triangles a growing tool (Subdivide, SubdivideSmooth, Array, Icosphere, and Catmull-Clark and
    /// loop cut in Modeling/PolyOps) may leave behind. Above it the tool refuses and the mesh stays as it was,
    /// so a few clicks or a script loop cannot freeze the editor or run it out of memory. The same number the
    /// Subdivision modifier has always used.
    static constexpr int kMaxTriangles = 1500000;
    /// The larger budget of the high-detail tools only (smooth subdivision, multiresolution levels, sculpting with
    /// dynamic detail): a sculpt may be this dense, and is brought back under kMaxTriangles for a game by
    /// retopology or simplify (modeling::ToGameReady). Every other tool keeps kMaxTriangles.
    static constexpr int kMaxDetailTriangles = 4000000;
    /// True when a result of `resultTriangles` triangles is over the budget (a negative count, from an
    /// overflowed sum, counts as over).
    static constexpr bool WouldExceedBudget(long long resultTriangles) {
        return resultTriangles < 0 || resultTriangles > (long long)kMaxTriangles;
    }
    /// The most vertices a copying tool may leave behind: three for every triangle of the budget (a mesh
    /// where no two triangles share a vertex). It closes the gap the triangle count leaves open: loose
    /// vertices, or a mesh whose faces were all deleted, would otherwise copy without limit.
    static constexpr long long kMaxVertices = 3LL * kMaxTriangles;
    /// True when `count` copies of this mesh in one mesh (Array, the Array and Curve Array modifiers) stay
    /// inside the triangle budget and the vertex limit.
    bool CopiesFit(long long count) const {
        if (count <= 1) return true;
        const long long tris = TriangleCount(), verts = (long long)vertices.size();
        // Divide instead of multiply so a huge count cannot overflow the sum.
        return (tris == 0 || count <= (long long)kMaxTriangles / tris) && (verts == 0 || count <= kMaxVertices / verts);
    }
    /// What the growing tools say when they refuse (one wording for the editor, scripts and tools).
    static const char* BudgetText() { return "Too many triangles: the result would pass 1,500,000, so nothing was changed."; }
    /// True when the three vertex numbers of a triangle are inside `vertices`.
    bool VertexNumbersInRange(int a, int b, int c) const {
        const std::size_t nv = vertices.size();   // a negative number becomes a huge one, so one compare each
        return (std::size_t)a < nv && (std::size_t)b < nv && (std::size_t)c < nv;
    }
    /// True when triangle `f` exists and its three vertex numbers are inside `vertices`.
    bool TriangleUsable(int f) const {
        if (f < 0 || f >= TriangleCount()) return false;
        return VertexNumbersInRange(triangles[(std::size_t)f * 3], triangles[(std::size_t)f * 3 + 1], triangles[(std::size_t)f * 3 + 2]);
    }
    /// A face list made safe for the face tools: each triangle number once (in the order first given), and
    /// only triangles that exist and whose vertex numbers are in range (TriangleUsable).
    std::vector<int> UsableFaces(const std::vector<int>& faces) const {
        std::vector<int> out;
        std::vector<char> seen((std::size_t)TriangleCount(), 0);
        for (int f : faces) {
            if (!TriangleUsable(f) || seen[(std::size_t)f]) continue;
            seen[(std::size_t)f] = 1;
            out.push_back(f);
        }
        return out;
    }
    /// The start of every face tool: the usable faces of `picked`, or an empty list with `error` saying why
    /// (nothing usable, or `addedPerFace` more triangles for each face would pass the budget).
    std::vector<int> FacesForTool(const std::vector<int>& picked, long long addedPerFace, std::string* error) const {
        std::vector<int> faces = UsableFaces(picked);
        if (faces.empty()) { if (error) *error = "None of the picked faces can be used."; return faces; }
        if (WouldExceedBudget((long long)TriangleCount() + addedPerFace * (long long)faces.size())) {
            if (error) *error = BudgetText();
            faces.clear();
        }
        return faces;
    }

    // ---- Primitive generators -----------------------------------------
    static Mesh Quad(float size = 1.0f);

    static Mesh Cube(float size = 1.0f);

    /// A box with its own width (X), height (Y) and depth (Z), centred on the origin, faces pointing out.
    /// Same 8 vertices and 12 triangles, in the same order, as Cube (Cube(size) is Box(size, size, size)).
    /// It has no primitive name, so it is saved as it is. A size that is not a number counts as 0.
    static Mesh Box(float width = 1.0f, float height = 1.0f, float depth = 1.0f);

    /// A wedge / ramp: a right-triangular prism (a cube sliced corner-to-corner)
    /// rising along +Z toward +Y. Great for ramps, rooftops, and level blockouts.
    static Mesh Wedge(float size = 1.0f);

    static Mesh Pyramid(float size = 1.0f);

    /// A subdivided horizontal grid in the XZ plane: `cols`×`rows` cells over
    /// `width`×`depth`, centered at the origin. The dense vertex grid is the
    /// base for terrain/water (displace the Y of each vertex afterwards).
    static Mesh Grid(float width = 10.0f, float depth = 10.0f, int cols = 10, int rows = 10);

    /// A flat horizontal ground plane in the XZ plane (good for 3D floors).
    static Mesh Plane(float size = 10.0f);

    /// A UV sphere of the given radius.
    static Mesh Sphere(float radius = 0.5f, int rings = 8, int sectors = 12);

    /// A rounded box (superellipsoid): flat faces with softly rounded edges and
    /// corners — the go-to shape for UI-ish props, buttons, dice, soft crates.
    /// `roundness` 0.05 = nearly a sharp cube .. 1.0 = a full sphere.
    static Mesh RoundedBox(float size = 1.0f, float roundness = 0.3f, int rings = 14, int sectors = 20);

    /// A capped cylinder along Y.
    static Mesh Cylinder(float radius = 0.5f, float height = 1.0f, int sectors = 12);

    /// A cone with a circular base on the XZ plane and apex on +Y.
    static Mesh Cone(float radius = 0.5f, float height = 1.0f, int sectors = 16);

    /// A torus (donut) around the Y axis. `radius` is the ring radius, `tube`
    /// the tube thickness.
    static Mesh Torus(float radius = 0.5f, float tube = 0.2f, int rings = 16, int sides = 10);

    /// A (p,q) torus knot: a circular tube swept along the knot curve
    ///   r = cos(q·t) + 2,  (x,z) = r·(cos,sin)(p·t),  y = -sin(q·t)
    /// The cross-section frame is built by parallel transport of an initial normal
    /// (no per-sample curvature needed), which keeps the tube from flipping. A
    /// Blender staple; nice for stress-testing shading and wireframes.
    static Mesh TorusKnot(int p = 2, int q = 3, float scale = 0.32f, float tube = 0.10f,
                          int rings = 160, int sides = 12);

    /// A hollow tube / pipe / ring along Y: an outer and inner wall joined by top
    /// and bottom annulus caps. `inner` < `outer`. Good for rings, portals, pipes.
    static Mesh Tube(float outer = 0.5f, float inner = 0.3f, float height = 1.0f, int sectors = 24);

    /// Append an axis-aligned box spanning [mn, mx] (8 verts, 12 tris, outward
    /// winding) to an existing mesh — a building block for compound primitives.
    static void AppendBox(Mesh& m, const Vec3& mn, const Vec3& mx);

    /// A dome: the top half of a sphere with a flat base cap on the XZ plane.
    static Mesh Hemisphere(float radius = 0.5f, int rings = 6, int sectors = 16);

    /// A staircase of `steps` boxes climbing +Y and marching +Z (great for level
    /// blockout). Sits with its base at y=0, front at z=0.
    static Mesh Stairs(int steps = 5, float width = 1.0f, float totalHeight = 1.0f, float totalDepth = 1.0f);

    /// A cog/gear: a short cylinder with `teeth` square teeth around the rim,
    /// extruded `thickness` along Y. Spin it with a script for machinery.
    static Mesh Gear(int teeth = 10, float radius = 0.5f, float toothDepth = 0.12f, float thickness = 0.25f);

    /// An n-sided prism (flat-capped): a regular polygon extruded along Y. `sides`
    /// picks the shape — 3 = triangular prism, 6 = hexagonal column, etc. Distinct
    /// from Cylinder (which is high-poly/round) — this stays crisply faceted.
    static Mesh Prism(int sides = 6, float radius = 0.5f, float height = 1.0f);

    /// A flat filled circle on the XZ plane (Blender's Circle, filled) — a round
    /// disc facing +Y. Handy for tabletops, coins, platforms, decals.
    static Mesh Disc(float radius = 0.5f, int sectors = 24);

    /// An octahedron — a faceted gem/diamond (6 vertices, 8 triangular faces).
    static Mesh Octahedron(float radius = 0.5f);

    /// A regular tetrahedron — the simplest solid (4 vertices, 4 triangular faces).
    static Mesh Tetrahedron(float radius = 0.5f);

    /// A bipyramid — a faceted crystal/gem: an n-gon equator with an apex above and
    /// below. `sides` picks the cut (6 = a classic hex crystal).
    static Mesh Bipyramid(int sides = 6, float radius = 0.5f, float height = 1.0f);

    /// A geodesic sphere: an icosahedron subdivided `subdivisions` times and
    /// projected to the radius. Triangles are near-uniform (no pinching at the
    /// poles like the UV Sphere), so it shades and tessellates evenly.
    /// `subdivisions` is kept to 0..kMaxIcosphereSubdivisions (6 rounds = 81,920 triangles).
    static constexpr int kMaxIcosphereSubdivisions = 6;
    static Mesh Icosphere(float radius = 0.5f, int subdivisions = 2);

    /// A broadleaf tree: a tapered trunk under a rounded leafy canopy. Sits on
    /// the ground (base at y=0), ~2 units tall. Per-face colored + smooth-shaded
    /// so it drops onto terrain and looks right immediately.
    // Deterministic per-(variant,key) value in [lo,hi] for procedural prop
    // variation. variant 0 always returns the midpoint, so the "base" model is
    // unchanged and backward-compatible; any other variant perturbs it.
    static float PropRand(int variant, int key, float lo, float hi);

    static Mesh Tree(int variant = 0);
    /// A conifer / pine: tapered trunk under overlapping shaded skirts. ~2.4 tall.
    static Mesh Pine(int variant = 0);
    /// A boulder: faceted low-poly lump, mottled stone, flat-shaded. ~0.8 tall.
    static Mesh Rock(int variant = 0);
    /// A small shrub: a two-tone cluster of jittered leafy blobs, ~0.7 tall.
    static Mesh Bush(int variant = 0);

    // ---- Prop library (compound models built from the primitives + modeling ops).
    // Every prop bakes per-face colors, rests on y=0, and keeps its name so it
    // serializes compactly and regenerates on load.

    /// A leaning palm: curved trunk, drooping fronds, coconuts. ~2.6 tall.
    static Mesh PalmTree(int variant = 0);
    /// A bare, weathered dead tree: gnarled trunk + reaching branches. ~2 tall.
    static Mesh DeadTree(int variant = 0);
    /// A toadstool: pale stem, red spotted cap. ~0.55 tall.
    static Mesh Mushroom(int variant = 0);
    /// A saguaro cactus: ribbed body + two elbow arms. ~1.6 tall.
    static Mesh Cactus(int variant = 0);
    /// A wooden barrel with iron bands. ~0.9 tall.
    static Mesh Barrel();
    /// A slatted shipping crate with corner braces. 0.8 cube.
    static Mesh Crate();
    /// A two-rail wooden fence segment, ~2 wide, ~1 tall. Array X to extend.
    static Mesh Fence();
    /// A stone well: mottled ring, posts, and a little pitched roof. ~1.5 tall.
    static Mesh Well();
    /// A street lamp: curved post with a warm glowing head. ~2.6 tall.
    static Mesh StreetLamp();
    /// A crystal cluster: tilted shards in two tones, flat-shaded. ~0.9 tall.
    static Mesh Crystal(int variant = 0);
    /// A cottage: walls, hipped roof, door, windows, chimney. ~2.2 tall, 3 wide.
    static Mesh House();
    /// A stone watchtower with a conical roof. ~3.4 tall.
    static Mesh Tower();
    /// A windmill: tapered stone body, conical cap, four angled sail blades. ~3.4 tall.
    static Mesh Windmill();
    /// An arched plank footbridge with side rails. ~3 long, ~1 tall.
    static Mesh Bridge();
    /// A natural stone arch: two tapered legs joined by a swept span. ~2.4 tall.
    static Mesh RockArch();
    /// A campfire: ring of stones, crossed logs, an emissive flame. ~0.6 tall.
    static Mesh Campfire();
    /// A hanging lantern: metal cage, warm glass core, top ring. ~0.6 tall.
    static Mesh Lantern();
    /// A treasure chest: wooden box, curved lid, iron bands + lock. ~0.7 tall.
    static Mesh Chest();
    /// A signpost: post with an angled board. ~1.5 tall.
    static Mesh Signpost();
    /// A wooden hand-cart: bed, side rails, two wheels. ~1 long.
    static Mesh Cart();
    /// A camping tent: ridged canvas with a dark door flap. ~1 tall.
    static Mesh Tent();
    /// A park bench: slatted seat + back on two legs. ~0.8 tall, ~1.6 wide.
    static Mesh Bench();

    /// True if this named prop supports procedural variants (FromNameSeeded).
    static bool NameHasVariants(const std::string& n);

    /// Like FromName, but for the nature props that support it, `variant` picks a
    /// procedurally-varied version (0 = the canonical base model). Used so a
    /// scattered forest isn't hundreds of identical clones; the variant is stored
    /// per object and regenerates the exact same shape on load.
    static Mesh FromNameSeeded(const std::string& n, int variant);

    /// Recreate a primitive mesh from its name.
    static Mesh FromName(const std::string& n);

    /// Axis-aligned bounding box of the vertices. `outMin`/`outMax` receive the
    /// corners; safe on an empty mesh (both set to origin). Useful for placing,
    /// centering, framing the camera, or simple culling.
    void Bounds(Vec3& outMin, Vec3& outMax) const {
        if (vertices.empty()) { outMin = outMax = Vec3{0, 0, 0}; return; }
        outMin = outMax = vertices[0];
        for (const Vec3& v : vertices) {   // plain compares: std::fmin/fmax are library calls
            if (v.x < outMin.x) outMin.x = v.x; if (v.x > outMax.x) outMax.x = v.x;
            if (v.y < outMin.y) outMin.y = v.y; if (v.y > outMax.y) outMax.y = v.y;
            if (v.z < outMin.z) outMin.z = v.z; if (v.z > outMax.z) outMax.z = v.z;
        }
    }
    /// Edges worth drawing in a wireframe: every real edge EXCEPT the internal
    /// triangulation diagonals of flat quads. Two coplanar triangles that form a
    /// convex quad are treated as one face and their shared (diagonal) edge is
    /// hidden — so a cube reads as 6 quads and a subdivided face as a clean grid,
    /// instead of a mess of triangles. Boundary edges and creases (angled faces,
    /// e.g. a sphere) are always kept. Returned as pairs of vertex indices.
    /// `angleDeg` is the crease threshold; larger keeps fewer diagonals.
    std::vector<std::pair<int, int>> VisibleEdges(float angleDeg = 12.0f) const {
        std::vector<std::pair<int, int>> out;
        const int nTris = TriangleCount();
        if (nTris == 0) return out;
        // Weld positions to canonical ids so shared edges match across duplicates.
        std::map<std::tuple<int, int, int>, int> rep;
        std::vector<int> cid(vertices.size());
        std::vector<int> repVert;                            // canonical id -> a vertex index
        auto key = [](const Vec3& v) {
            return std::make_tuple((int)std::lround(v.x * 1024.0f),
                                   (int)std::lround(v.y * 1024.0f),
                                   (int)std::lround(v.z * 1024.0f));
        };
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            auto it = rep.find(key(vertices[i]));
            if (it == rep.end()) { int id = (int)repVert.size(); rep[key(vertices[i])] = id; repVert.push_back((int)i); cid[i] = id; }
            else cid[i] = it->second;
        }
        // Per-triangle normal + the canonical ids of its corners.
        struct Tri { int c[3]; Vec3 n; };
        std::vector<Tri> tri(nTris);
        for (int f = 0; f < nTris; ++f) {
            int a = triangles[f * 3], b = triangles[f * 3 + 1], c = triangles[f * 3 + 2];
            tri[f].c[0] = cid[a]; tri[f].c[1] = cid[b]; tri[f].c[2] = cid[c];
            Vec3 fn = Vec3::Cross(vertices[b] - vertices[a], vertices[c] - vertices[a]);
            float m = fn.Magnitude(); tri[f].n = m > 1e-8f ? fn * (1.0f / m) : Vec3{0, 0, 0};
        }
        // Edge -> the (up to two) triangles sharing it.
        std::map<std::pair<int, int>, std::vector<int>> edgeTris;
        auto ek = [](int a, int b) { return std::make_pair(std::min(a, b), std::max(a, b)); };
        for (int f = 0; f < nTris; ++f)
            for (int e = 0; e < 3; ++e)
                edgeTris[ek(tri[f].c[e], tri[f].c[(e + 1) % 3])].push_back(f);
        // Candidate diagonals: internal, coplanar, convex-quad edges — sorted by
        // descending length so a quad's true diagonal (longer) is hidden before its
        // grid-edge legs (shorter), and each triangle is consumed at most once.
        const float cosT = std::cos(angleDeg * 3.14159265358979323846f / 180.0f);
        auto pos = [&](int c) { return vertices[repVert[c]]; };
        struct Cand { std::pair<int, int> e; int t0, t1; float len; };
        std::vector<Cand> cands;
        for (auto& kv : edgeTris) {
            if (kv.second.size() != 2) continue;
            int t0 = kv.second[0], t1 = kv.second[1];
            float d = tri[t0].n.x * tri[t1].n.x + tri[t0].n.y * tri[t1].n.y + tri[t0].n.z * tri[t1].n.z;
            if (d < cosT) continue;                          // a crease — keep this edge
            float len = (pos(kv.first.first) - pos(kv.first.second)).Magnitude();
            cands.push_back({kv.first, t0, t1, len});
        }
        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.len > b.len; });
        std::vector<char> used(nTris, 0);
        std::set<std::pair<int, int>> hidden;
        for (const Cand& c : cands)
            if (!used[c.t0] && !used[c.t1]) { used[c.t0] = used[c.t1] = 1; hidden.insert(c.e); }
        for (auto& kv : edgeTris)
            if (hidden.find(kv.first) == hidden.end())
                out.push_back({repVert[kv.first.first], repVert[kv.first.second]});
        return out;
    }

    /// Center of the bounding box.
    Vec3 Center() const {
        Vec3 lo, hi; Bounds(lo, hi);
        return {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    }
    /// Size (extent) of the bounding box.
    Vec3 Size() const {
        Vec3 lo, hi; Bounds(lo, hi);
        return {hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
    }

    /// Translate so the bounding-box center sits at the origin — fixes imported
    /// OBJs modeled off to one side so they rotate/scale about their middle.
    /// Like every other edit, a change marks the mesh custom (clears `name`) so the
    /// moved geometry is what a scene saves, not a primitive rebuilt from its name.
    void RecenterToOrigin() {
        if (vertices.empty()) return;
        Vec3 c = Center();
        if (!std::isfinite(c.x + c.y + c.z) || (c.x == 0.0f && c.y == 0.0f && c.z == 0.0f)) return;
        for (Vec3& v : vertices) v -= c;
        name = "";
    }

    /// Move the pivot to the base: centered in X/Z with the lowest point at
    /// Y = 0, so the model rests on the ground when placed at y = 0.
    void GroundPivot() {
        if (vertices.empty()) return;
        Vec3 lo, hi; Bounds(lo, hi);
        Vec3 c{(lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f};
        if (!std::isfinite(c.x + c.y + c.z) || (c.x == 0.0f && c.y == 0.0f && c.z == 0.0f)) return;
        for (Vec3& v : vertices) v -= c;
        name = "";   // saved as real geometry (a primitive's name would rebuild the old pivot on load)
    }

    /// Uniformly scale (about the origin) so the largest bounding-box dimension
    /// equals `maxExtent` — normalize wildly-sized imported models to a usable
    /// scale. No-op on a flat/empty mesh.
    void ScaleToFit(float maxExtent = 1.0f) {
        if (!std::isfinite(maxExtent) || vertices.empty()) return;   // a typed NaN/inf would turn every vertex into NaN
        Vec3 s = Size();
        float biggest = std::fmax(s.x, std::fmax(s.y, s.z));
        if (!(biggest > 1e-6f) || !std::isfinite(biggest)) return;
        float k = maxExtent / biggest;
        if (!std::isfinite(k) || k == 1.0f) return;
        for (Vec3& v : vertices) v = v * k;
        name = "";   // saved as real geometry (a primitive's name would rebuild the old size on load)
    }

    /// Normalize an imported mesh's size in place. Exporters disagree on units —
    /// Meshy AI / FBX / CAD tools often emit centimeters or millimeters, making a
    /// character 180 "meters" tall. If the largest dimension is implausibly big
    /// (> 20 units) or microscopic (< 0.02), scale the VERTICES so it lands at
    /// ~2 units. Deterministic per file, so re-loading a scene can't compound it.
    static void NormalizeImportScale(Mesh& m) {
        if (m.vertices.empty()) return;
        Vec3 lo, hi; m.Bounds(lo, hi);
        Vec3 sz = hi - lo;
        float d = sz.x > sz.y ? (sz.x > sz.z ? sz.x : sz.z) : (sz.y > sz.z ? sz.y : sz.z);
        if (d <= 0.0f || (d <= 20.0f && d >= 0.02f)) return;
        float s = 2.0f / d;
        for (Vec3& v : m.vertices) v = v * s;
    }

    // ---- Modeling: import/export and mesh operations -------------------

    /// Load a Wavefront .OBJ (v positions + f faces; polygons are fan-triangulated,
    /// v/vt/vn and negative indices handled). Returns an empty mesh on failure;
    /// `ok` (if given) reports success.
    /// Load a Wavefront .OBJ. Parses positions + texture coords (UVs), splitting
    /// vertices per unique position/UV pair so textures map correctly. If
    /// `outTexture` is given, the referenced .mtl is read and its diffuse map
    /// (map_Kd) is returned (resolved next to the .obj) so an imported, textured
    /// model (e.g. a MakeHuman/Mixamo export) renders with its skin/clothing.
    static Mesh LoadOBJ(const std::string& path, bool* ok = nullptr, std::string* outTexture = nullptr);

    /// Write this mesh to a Wavefront .OBJ (and, when it has face or slot colours, a .mtl next to it with the same
    /// stem). Written from the OBJ/MTL format description; LoadOBJ reads everything back:
    ///  - `v x y z` with 9 significant digits (a float survives the round trip), plus `r g b` (0..1) when the mesh has
    ///    vertex colours (the common vertex-colour extension);
    ///  - `vt` per vertex, or per triangle corner when the mesh keeps corner UVs (edit mode);
    ///  - `vn` and `s 1` for smooth shading, `s off` for flat;
    ///  - polygons (quads, n-gons) as one `f` line each when `polyFace` groups triangles into a simple outline;
    ///  - face colours as one material per distinct colour (`usemtl`, with `Kd` and `d` in the .mtl).
    /// Returns false on an I/O error.
    bool SaveOBJ(const std::string& path) const;

private:
    /// The outline of a polygon made of triangles `group`: the edges no other triangle of the group runs the other
    /// way, chained into one loop. False (write the triangles instead) when the triangles differ in material or
    /// corner UV at a shared vertex, or the outline is not one simple loop through every corner vertex.
    bool PolygonOutline(const std::vector<int>& group, const std::vector<int>& matOf,
                        std::vector<std::pair<int, int>>& loop) const {
        const bool cuv = HasCornerUVs();
        std::map<int, int> cornerOf;                                     // vertex -> a triangle corner that uses it
        std::map<std::pair<int, int>, int> edges;                        // directed edge -> uses
        for (int t : group) {
            if (!matOf.empty() && matOf[t] != matOf[group[0]]) return false;
            for (int k = 0; k < 3; ++k) {
                const int v = triangles[t * 3 + k];
                auto it = cornerOf.find(v);
                if (it == cornerOf.end()) cornerOf[v] = t * 3 + k;
                else if (cuv && !(cornerUVs[it->second].x == cornerUVs[t * 3 + k].x && cornerUVs[it->second].y == cornerUVs[t * 3 + k].y)) return false;
                ++edges[{v, triangles[t * 3 + (k + 1) % 3]}];
            }
        }
        std::map<int, int> next;
        for (const auto& e : edges) {
            if (e.second != 1) return false;
            if (edges.count({e.first.second, e.first.first})) continue;   // inside the polygon
            if (next.count(e.first.first)) return false;                   // two ways out: not a simple loop
            next[e.first.first] = e.first.second;
        }
        if (next.size() < 3 || next.size() != cornerOf.size()) return false;
        const int start = triangles[group[0] * 3];
        if (!next.count(start)) return false;
        int v = start;
        do {
            loop.push_back({v, cornerOf[v]});
            auto it = next.find(v);
            if (it == next.end() || loop.size() > next.size()) { loop.clear(); return false; }
            v = it->second;
        } while (v != start);
        if (loop.size() != next.size()) { loop.clear(); return false; }
        return true;
    }

public:

    // ---- UV projection (quick unwraps for texturing edited meshes) -----------
    // All of these fill the per-vertex `uvs` array and mark the mesh custom
    // (clear `name`) so the projected UVs are what gets saved, not a primitive's
    // regenerated defaults. `tile` = how many texture repeats across the bounds.

    /// Planar projection along an axis (0 = X, 1 = Y, 2 = Z): floors, terrain, tabletops.
    /// Like every projection here it fills one UV per triangle corner
    /// (cornerUVs) and per-vertex uvs from each vertex's first corner;
    /// SplitCornerUVs() makes the per-vertex ones exact where corners differ.
    /// UVs follow the engine's convention: v = 0 is the top of the image, and a
    /// face reads the right way round seen from outside (from + along the axis).
    void ProjectUVPlanar(int axis, float tile = 1.0f);

    /// Box (tri-planar) projection: each face projects along its dominant
    /// normal axis, turned so the texture reads the right way round from
    /// outside on all six sides. The go-to for buildings and hand-edited geometry.
    void ProjectUVBox(float tile = 1.0f);

    /// Cylindrical projection around Y: u wraps around the side, v runs bottom
    /// to top. For columns, cans, tree trunks, lathe/screw results. Faces that
    /// straddle the wrap-around keep their corners on one side (no smeared band).
    void ProjectUVCylinder(float tile = 1.0f);

    /// Spherical projection from the bounds centre — planets, rocks, heads.
    void ProjectUVSphere(float tile = 1.0f);

    /// Set one UV per triangle corner; per-vertex uvs take each vertex's first corner.
    void SetCornerUVs(const std::vector<Vec2>& corner);

private:
    // A triangle whose u spans more than half a turn crosses the wrap: lift its low corners by 1.
    void UnwrapAroundU(std::vector<Vec2>& corner) const;

public:
    /// A copy with each vertex scaled (per-axis) then offset — the basic modeling
    /// transform for placing/sizing a part before combining.
    Mesh Transformed(const Vec3& scale, const Vec3& offset) const {
        Mesh m = *this; m.name = "";
        for (Vec3& v : m.vertices)
            v = {v.x * scale.x + offset.x, v.y * scale.y + offset.y, v.z * scale.z + offset.z};
        return m;
    }

    /// Bake an Euler rotation (degrees) into the vertices — orient a part (a cone
    /// roof, an arm) before Combine. Returns a rotated copy; RotateVerts does it
    /// in place.
    void RotateVerts(const Vec3& eulerDegrees) {
        Quat q = Quat::Euler(eulerDegrees);
        for (Vec3& v : vertices) v = q * v;
        name = "";
        RefreshNormals();
    }
    Mesh Rotated(const Vec3& eulerDegrees) const { Mesh m = *this; m.RotateVerts(eulerDegrees); return m; }

    /// Reverse triangle winding so faces point the other way — fix an
    /// inside-out imported mesh, or make an inward-facing skybox shell.
    void FlipWinding() {
        const bool cuv = HasCornerUVs();
        for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
            std::swap(triangles[i + 1], triangles[i + 2]);
            if (cuv) std::swap(cornerUVs[i + 1], cornerUVs[i + 2]);
        }
    }

    /// Append another mesh into this one (re-indexing its triangles) — build a
    /// compound model (e.g. a snowman) from primitive parts.
    void Combine(const Mesh& other) {
        const int base = (int)vertices.size();
        const int tBase = TriangleCount();
        const bool uvBoth = HasUVs() || other.HasUVs();
        const bool fcBoth = HasFaceColors() || other.HasFaceColors();
        const bool slBoth = HasSlots() || other.HasSlots();
        const bool pfThis = (int)polyFace.size() == tBase && !polyFace.empty();
        const bool pfOther = (int)other.polyFace.size() == other.TriangleCount() && !other.polyFace.empty();
        // What each side carries per triangle is filled in for the other so the lists stay in step.
        std::vector<Color> col;
        if (fcBoth) {
            col.reserve((std::size_t)tBase + other.TriangleCount());
            for (int t = 0; t < tBase; ++t) col.push_back(HasFaceColors() ? triColors[t] : Color{1, 1, 1, 1});
            for (int t = 0; t < other.TriangleCount(); ++t) col.push_back(other.HasFaceColors() ? other.triColors[t] : Color{1, 1, 1, 1});
        }
        std::vector<int> slot;
        int slotOffset = 0;
        if (slBoth) {
            slotOffset = (int)slotColors.size();
            if (!HasSlots()) slotOffset = std::max(1, (int)slotColors.size());   // this mesh's faces are all slot 0
            for (int t = 0; t < tBase; ++t) slot.push_back(HasSlots() ? triSlot[t] : 0);
            for (int t = 0; t < other.TriangleCount(); ++t) slot.push_back(slotOffset + (other.HasSlots() ? other.triSlot[t] : 0));
        }
        // Parts join by name: a part of `other` with a name this mesh has goes into that part, a new name is added.
        std::vector<int> part;
        std::vector<std::string> pnames = partNames;
        if (HasParts() || other.HasParts()) {
            part.reserve((std::size_t)tBase + other.TriangleCount());
            for (int t = 0; t < tBase; ++t) part.push_back(HasParts() ? triPart[t] : -1);
            std::vector<int> map(other.partNames.size(), -1);
            for (std::size_t i = 0; i < other.partNames.size(); ++i) {
                auto it = std::find(pnames.begin(), pnames.end(), other.partNames[i]);
                if (it == pnames.end()) { pnames.push_back(other.partNames[i]); map[i] = (int)pnames.size() - 1; }
                else map[i] = (int)(it - pnames.begin());
            }
            for (int t = 0; t < other.TriangleCount(); ++t) {
                const int p = other.HasParts() ? other.triPart[t] : -1;
                part.push_back(p >= 0 && p < (int)map.size() ? map[(std::size_t)p] : -1);
            }
        }
        // Polygon groups: a side without them (an empty mesh, or plain triangles) gets one group per triangle, so the
        // side that has them keeps its four-sided faces (combining into an empty mesh used to drop them).
        std::vector<int> poly;
        if (pfThis || pfOther) {
            int next = 0;
            if (pfThis) { poly = polyFace; for (int id : polyFace) next = std::max(next, id + 1); }
            else for (int t = 0; t < tBase; ++t) poly.push_back(next++);
            if (pfOther) { int hi = next; for (int id : other.polyFace) { poly.push_back(id + hi); next = std::max(next, id + hi + 1); } }
            else for (int t = 0; t < other.TriangleCount(); ++t) poly.push_back(next++);
        }
        std::vector<Vec2> uv2;
        if (uvBoth) {
            uv2 = HasUVs() ? uvs : std::vector<Vec2>(vertices.size(), Vec2{0, 0});
            if (other.HasUVs()) uv2.insert(uv2.end(), other.uvs.begin(), other.uvs.end());
            else uv2.insert(uv2.end(), other.vertices.size(), Vec2{0, 0});
        }
        std::vector<Color> tbl = slotColors;
        if (slBoth) {
            if (tbl.empty()) tbl.push_back(Color{1, 1, 1, 1});
            while ((int)tbl.size() < slotOffset) tbl.push_back(Color{1, 1, 1, 1});
            tbl.insert(tbl.end(), other.slotColors.begin(), other.slotColors.end());
            const int need = slotOffset + std::max(1, other.SlotCount());
            while ((int)tbl.size() < need) tbl.push_back(Color{1, 1, 1, 1});
        }
        std::vector<Color> vc;
        if (HasVertexColors() || other.HasVertexColors()) {
            vc = HasVertexColors() ? vertexColors : std::vector<Color>(vertices.size(), Color{1, 1, 1, 1});
            if (other.HasVertexColors()) vc.insert(vc.end(), other.vertexColors.begin(), other.vertexColors.end());
            else vc.insert(vc.end(), other.vertices.size(), Color{1, 1, 1, 1});
        }
        name = "";
        vertices.insert(vertices.end(), other.vertices.begin(), other.vertices.end());
        for (int t : other.triangles) triangles.push_back(t + base);
        vertexColors = std::move(vc);
        triColors = std::move(col);
        triSlot = std::move(slot);
        slotColors = std::move(tbl);
        triPart = std::move(part);
        partNames = std::move(pnames);
        polyFace = std::move(poly);
        uvs = std::move(uv2);
        cornerUVs.clear();
        normals.clear();
        RefreshNormals();
    }
    static Mesh Combined(const Mesh& a, const Mesh& b) { Mesh m = a; m.Combine(b); return m; }

    /// How sound the surface is, by edge: an edge used by one triangle is a
    /// boundary (a hole), by more than two is non-manifold (overlapping or
    /// fanned geometry). Edges are matched by vertex position, so split vertices
    /// (UV/normal seams) still count as one edge.
    struct TopologyReport {
        int edges = 0, boundaryEdges = 0, nonManifoldEdges = 0, degenerateTris = 0;
        bool Closed() const { return boundaryEdges == 0 && nonManifoldEdges == 0; }
    };
    TopologyReport Topology() const {
        TopologyReport r;
        // Weld by position (quantised) so seams don't read as holes.
        std::map<std::tuple<long, long, long>, int> ids;
        std::vector<int> id(vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const Vec3& v = vertices[i];
            auto key = std::make_tuple(std::lround(v.x * 1e5f), std::lround(v.y * 1e5f), std::lround(v.z * 1e5f));
            auto it = ids.emplace(key, (int)ids.size()).first;
            id[i] = it->second;
        }
        std::map<std::pair<int, int>, int> uses;
        for (std::size_t t = 0; t + 2 < triangles.size(); t += 3) {
            int a = triangles[t], b = triangles[t + 1], c = triangles[t + 2];
            if (a < 0 || b < 0 || c < 0 || a >= (int)id.size() || b >= (int)id.size() || c >= (int)id.size()) { ++r.degenerateTris; continue; }
            int k[3] = {id[a], id[b], id[c]};
            if (k[0] == k[1] || k[1] == k[2] || k[0] == k[2]) { ++r.degenerateTris; continue; }
            for (int e = 0; e < 3; ++e) {
                int p = k[e], q = k[(e + 1) % 3];
                ++uses[{std::min(p, q), std::max(p, q)}];
            }
        }
        r.edges = (int)uses.size();
        for (const auto& u : uses) {
            if (u.second == 1) ++r.boundaryEdges;
            else if (u.second > 2) ++r.nonManifoldEdges;
        }
        return r;
    }

    /// Mirror the mesh across an axis plane through the origin (0 = X / yz-plane,
    /// 1 = Y, 2 = Z), appending a flipped copy so the model becomes symmetric —
    /// model one half, mirror the rest. When `weld` is on, vertices on the mirror
    /// plane are merged so there's no seam down the middle.
    /// A mesh that crosses the plane is cut there first, keeping the + side, so
    /// the two halves never overlap (a centred cube stays one closed cube).
    void Mirror(int axis = 0, bool weld = true) {
        if (axis < 0 || axis > 2 || vertices.empty()) return;
        {
            const float eps = 1e-5f;
            bool pos = false, neg = false;
            for (const Vec3& v : vertices) {
                const float c = (&v.x)[axis];
                if (c > eps) pos = true;
                else if (c < -eps) neg = true;
            }
            if (pos && neg) {
                Vec3 n{axis == 0 ? 1.0f : 0.0f, axis == 1 ? 1.0f : 0.0f, axis == 2 ? 1.0f : 0.0f};
                Bisect({0, 0, 0}, n, /*cap=*/false, /*keepPositive=*/true);
                if (vertices.empty()) return;
            } else if (pos || neg) {
                // A closed half model with a face lying on the plane: after the
                // mirror that face and its copy would sit back to back inside the
                // model, so drop them (a mesh that is entirely flat on the plane
                // has no "inside" and keeps its faces).
                std::vector<int> onPlane;
                for (int f = 0; f * 3 + 2 < (int)triangles.size(); ++f) {
                    bool all = true;
                    for (int k = 0; k < 3 && all; ++k) {
                        const int vi = triangles[f * 3 + k];
                        all = vi >= 0 && vi < (int)vertices.size() && std::fabs((&vertices[vi].x)[axis]) <= eps;
                    }
                    if (all) onPlane.push_back(f);
                }
                if (!onPlane.empty()) DeleteFaces(onPlane);
            }
        }
        const bool faceCols = HasFaceColors();
        const bool hadNormals = HasNormals();
        Mesh copy = *this;
        for (Vec3& v : copy.vertices) (&v.x)[axis] = -(&v.x)[axis];   // reflect
        copy.FlipWinding();                                          // keep faces outward
        int base = (int)vertices.size();
        vertices.insert(vertices.end(), copy.vertices.begin(), copy.vertices.end());
        for (int t : copy.triangles) triangles.push_back(t + base);
        if (faceCols && copy.HasFaceColors())
            triColors.insert(triColors.end(), copy.triColors.begin(), copy.triColors.end());
        // Everything else that runs parallel to the vertices or faces is copied along, so the
        // mirrored half keeps its UVs, vertex colours, material slots, polygons and edge weights.
        if (copy.HasUVs() && uvs.size() == (std::size_t)base) uvs.insert(uvs.end(), copy.uvs.begin(), copy.uvs.end());
        else if (!uvs.empty()) uvs.assign(vertices.size(), Vec2{0, 0});
        if (copy.HasVertexColors() && vertexColors.size() == (std::size_t)base) vertexColors.insert(vertexColors.end(), copy.vertexColors.begin(), copy.vertexColors.end());
        else if (!vertexColors.empty()) vertexColors.assign(vertices.size(), Color{1, 1, 1, 1});
        if (copy.HasSlots()) triSlot.insert(triSlot.end(), copy.triSlot.begin(), copy.triSlot.end());
        if (copy.HasParts()) triPart.insert(triPart.end(), copy.triPart.begin(), copy.triPart.end());   // a mirrored face stays in its part
        if (!copy.polyFace.empty() && copy.polyFace.size() == copy.triangles.size() / 3) {
            int hi = 0; for (int id : polyFace) hi = std::max(hi, id + 1);
            for (int id : copy.polyFace) polyFace.push_back(id + hi);
        } else polyFace.clear();
        if (copy.HasCornerUVs()) cornerUVs.insert(cornerUVs.end(), copy.cornerUVs.begin(), copy.cornerUVs.end());
        else cornerUVs.clear();
        for (const auto& sm : copy.seams) seams.push_back({sm.first + base, sm.second + base});
        for (const EdgeCrease& c : copy.creases) creases.push_back({c.a + base, c.b + base, c.w});
        for (const EdgeCrease& c : copy.bevelWeights) bevelWeights.push_back({c.a + base, c.b + base, c.w});
        normals.clear();
        name = "";
        if (weld) WeldVertices();
        if (hadNormals) ComputeSmoothNormals();      // preserve smooth shading through the mirror
    }
    Mesh Mirrored(int axis = 0, bool weld = true) const { Mesh m = *this; m.Mirror(axis, weld); return m; }

    /// Symmetrize: keep the positive half across the `axis` plane through the pivot (0=X 1=Y 2=Z), then mirror it
    /// over the other side and weld the seam, so the mesh is exactly symmetric. The one implementation behind the
    /// Modeling window's Symmetrize buttons (Mirror X/Y/Z, by contrast, adds a mirrored copy of the whole mesh).
    void Symmetrize(int axis) {
        if (axis < 0 || axis > 2 || vertices.empty()) return;
        const Vec3 n{axis == 0 ? 1.0f : 0.0f, axis == 1 ? 1.0f : 0.0f, axis == 2 ? 1.0f : 0.0f};
        Bisect({0, 0, 0}, n, false, true);   // keep + half, seam open
        Mirror(axis);                        // reflect + weld the seam
        name = "";
    }

    /// Push every vertex toward a sphere centred on the mesh, by `amount` in [0,1]
    /// (0 = unchanged, 1 = fully spherical) — round off a cube into a ball, or just
    /// soften a blocky shape. The sphere radius is the average vertex distance.
    void Spherify(float amount = 1.0f) {
        if (!std::isfinite(amount)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (vertices.empty()) return;
        Vec3 lo, hi; Bounds(lo, hi);
        Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
        float rsum = 0.0f;
        for (const Vec3& v : vertices) {
            Vec3 d{v.x - c.x, v.y - c.y, v.z - c.z};
            rsum += std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        }
        float r = rsum / (float)vertices.size();
        for (Vec3& v : vertices) {
            Vec3 d{v.x - c.x, v.y - c.y, v.z - c.z};
            float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (len < 1e-6f) continue;
            Vec3 onSphere{c.x + d.x / len * r, c.y + d.y / len * r, c.z + d.z / len * r};
            v.x += (onSphere.x - v.x) * amount;
            v.y += (onSphere.y - v.y) * amount;
            v.z += (onSphere.z - v.z) * amount;
        }
        name = "";
        RefreshNormals();                            // rounding a shape re-smooths its lighting
    }

    /// Twist the mesh around an axis: each vertex rotates about that axis by
    /// `degreesPerUnit` × (its distance along the axis from the mesh centre) — the
    /// classic "wring the model" deformer. axis: 0 = X, 1 = Y, 2 = Z.
    void Twist(float degreesPerUnit, int axis = 1) {
        if (!std::isfinite(degreesPerUnit)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (vertices.empty() || axis < 0 || axis > 2) return;
        Vec3 lo, hi; Bounds(lo, hi);
        float mid = ((&lo.x)[axis] + (&hi.x)[axis]) * 0.5f;
        const float deg2rad = 3.14159265358979323846f / 180.0f;
        int a = (axis + 1) % 3, b = (axis + 2) % 3;   // the two perpendicular axes
        for (Vec3& v : vertices) {
            float along = (&v.x)[axis] - mid;
            float ang = degreesPerUnit * along * deg2rad;
            float ca = std::cos(ang), sa = std::sin(ang);
            float pa = (&v.x)[a], pb = (&v.x)[b];
            (&v.x)[a] = pa * ca - pb * sa;
            (&v.x)[b] = pa * sa + pb * ca;
        }
        name = "";
        RefreshNormals();
    }

    /// Taper along an axis: scale the two perpendicular axes from full size at the
    /// bottom (min of `axis`) to `endScale` at the top — turn a cylinder into a cone
    /// or a box into a frustum/wedge. axis: 0 = X, 1 = Y, 2 = Z.
    void Taper(int axis = 1, float endScale = 0.5f) {
        if (!std::isfinite(endScale)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (vertices.empty() || axis < 0 || axis > 2) return;
        Vec3 lo, hi; Bounds(lo, hi);
        float a0 = (&lo.x)[axis], a1 = (&hi.x)[axis], range = a1 - a0;
        if (range < 1e-6f) return;
        Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
        int b = (axis + 1) % 3, d = (axis + 2) % 3;
        for (Vec3& v : vertices) {
            float t = ((&v.x)[axis] - a0) / range;       // 0 at bottom .. 1 at top
            float s = 1.0f + (endScale - 1.0f) * t;
            (&v.x)[b] = (&c.x)[b] + ((&v.x)[b] - (&c.x)[b]) * s;
            (&v.x)[d] = (&c.x)[d] + ((&v.x)[d] - (&c.x)[d]) * s;
        }
        name = "";
        RefreshNormals();
    }

    /// Bend the mesh into an arc: sweep it around a circle so a straight bar curves by
    /// `degrees` total over its length along `axis` (0 = X, 1 = Y, 2 = Z). The bend
    /// happens in the plane of `axis` and the next axis. 0 leaves it straight.
    void Bend(float degrees, int axis = 0) {
        if (!std::isfinite(degrees)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (vertices.empty() || axis < 0 || axis > 2 || std::fabs(degrees) < 1e-4f) return;
        Vec3 lo, hi; Bounds(lo, hi);
        float a0 = (&lo.x)[axis], a1 = (&hi.x)[axis], len = a1 - a0;
        if (len < 1e-6f) return;
        const float kPi = 3.14159265358979323846f;
        float total = degrees * kPi / 180.0f;            // total bend angle
        float radius = len / total;                       // arc radius so the ends meet the angle
        float mid = (a0 + a1) * 0.5f;
        int up = (axis + 1) % 3;                          // the axis we curl toward
        for (Vec3& v : vertices) {
            float s = (&v.x)[axis] - mid;                 // distance along the bar from centre
            float h = (&v.x)[up];                         // offset from the neutral fibre
            float ang = s / radius;
            float r = radius + h;                         // outer fibres travel a larger arc
            (&v.x)[axis] = std::sin(ang) * r;
            (&v.x)[up]   = radius - std::cos(ang) * r;
        }
        normals.clear();
        name = "";
    }

    /// Give a thin surface real thickness: duplicate it, push the copy inward along
    /// the (smooth) vertex normals by `thickness`, and flip it so the shell reads
    /// solid from both sides — turn a plane/curved sheet into a slab/bowl wall.
    void Solidify(float thickness = 0.1f) {
        if (!std::isfinite(thickness)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (vertices.empty() || triangles.empty()) return;
        Mesh src = *this;
        if (!src.HasNormals()) src.ComputeSmoothNormals();
        Mesh inner = src;
        for (std::size_t i = 0; i < inner.vertices.size(); ++i) {
            const Vec3& n = src.normals[i];
            inner.vertices[i].x -= n.x * thickness;
            inner.vertices[i].y -= n.y * thickness;
            inner.vertices[i].z -= n.z * thickness;
        }
        inner.FlipWinding();
        std::vector<Color> innerCols = HasFaceColors() ? triColors : std::vector<Color>{};   // copy before growing
        int base = (int)vertices.size();
        vertices.insert(vertices.end(), inner.vertices.begin(), inner.vertices.end());
        for (int t : inner.triangles) triangles.push_back(t + base);
        if (!innerCols.empty()) triColors.insert(triColors.end(), innerCols.begin(), innerCols.end());
        // The inner shell is a copy of the surface, so it keeps the same UVs, vertex colours, material slots and polygons.
        if (src.HasUVs()) uvs.insert(uvs.end(), src.uvs.begin(), src.uvs.end()); else uvs.clear();
        if (src.HasVertexColors()) vertexColors.insert(vertexColors.end(), src.vertexColors.begin(), src.vertexColors.end()); else vertexColors.clear();
        if (src.HasSlots()) triSlot.insert(triSlot.end(), src.triSlot.begin(), src.triSlot.end()); else triSlot.clear();
        if (src.HasParts()) triPart.insert(triPart.end(), src.triPart.begin(), src.triPart.end()); else triPart.clear();
        if (!src.polyFace.empty() && src.polyFace.size() == src.triangles.size() / 3) {
            int hi = 0; for (int id : src.polyFace) hi = std::max(hi, id + 1);
            for (int id : src.polyFace) polyFace.push_back(id + hi);
        } else polyFace.clear();
        if (src.HasCornerUVs()) cornerUVs.insert(cornerUVs.end(), inner.cornerUVs.begin(), inner.cornerUVs.end()); else cornerUVs.clear();
        AddSolidifyRim(src, base);
        // A negative thickness puts the new shell outside: turn every face round so the solid still faces outward.
        if (thickness < 0.0f) FlipWinding();
        normals.clear();
        name = "";
    }

private:
    /// Solidify's rim: close the gap between a surface and its offset copy (vertex i <-> i + base) with a wall of
    /// quads along every open border, so a sheet becomes a closed slab. An edge is open when no other triangle uses it
    /// in the opposite direction; vertices are matched by position so a UV seam (two vertices at one point) is not a
    /// border. The wall keeps the border face's colour and slot, and is wound to face away from the sheet.
    void AddSolidifyRim(const Mesh& src, int base) {
        const int nTri = src.TriangleCount();
        if (nTri <= 0) return;
        std::map<std::tuple<float, float, float>, int> idOf;            // one id per distinct position
        std::vector<int> canon(src.vertices.size());
        for (std::size_t i = 0; i < src.vertices.size(); ++i) {
            const Vec3& v = src.vertices[i];
            canon[i] = idOf.emplace(std::make_tuple(v.x, v.y, v.z), (int)idOf.size()).first->second;
        }
        std::map<std::pair<int, int>, int> directed;                   // (from, to) position ids -> uses
        for (int t = 0; t < nTri; ++t)
            for (int k = 0; k < 3; ++k) {
                const int a = src.triangles[t * 3 + k], b = src.triangles[t * 3 + (k + 1) % 3];
                if (a < 0 || b < 0 || a >= (int)canon.size() || b >= (int)canon.size()) continue;
                ++directed[{canon[a], canon[b]}];
            }
        const bool fc = HasFaceColors(), sl = HasSlots(), cuv = HasCornerUVs(), pt = HasParts();
        const bool pf = !polyFace.empty() && polyFace.size() * 3 == triangles.size();
        int nextPoly = 0; if (pf) for (int id : polyFace) nextPoly = std::max(nextPoly, id + 1);
        for (int t = 0; t < nTri; ++t)
            for (int k = 0; k < 3; ++k) {
                const int a = src.triangles[t * 3 + k], b = src.triangles[t * 3 + (k + 1) % 3];
                if (a < 0 || b < 0 || a >= (int)canon.size() || b >= (int)canon.size() || canon[a] == canon[b]) continue;
                if (directed.count({canon[b], canon[a]}) || directed[{canon[a], canon[b]}] != 1) continue;   // shared (or non-manifold) edge
                // The face runs a -> b, so its neighbour across a border would run b -> a: the wall does too, then
                // drops to the copy (a' = a + base, b' = b + base).
                triangles.insert(triangles.end(), {b, a, a + base});
                triangles.insert(triangles.end(), {b, a + base, b + base});
                if (fc) { triColors.push_back(triColors[t]); triColors.push_back(triColors[t]); }
                if (sl) { triSlot.push_back(triSlot[t]); triSlot.push_back(triSlot[t]); }
                if (pt) { triPart.push_back(triPart[t]); triPart.push_back(triPart[t]); }
                if (pf) { polyFace.push_back(nextPoly); polyFace.push_back(nextPoly); ++nextPoly; }
                if (cuv) {
                    const Vec2 ua = cornerUVs[t * 3 + k], ub = cornerUVs[t * 3 + (k + 1) % 3];
                    cornerUVs.insert(cornerUVs.end(), {ub, ua, ua, ub, ua, ub});
                }
            }
    }

public:

    /// Extrude a 2D outline (XY, convex, counter-clockwise) into a 3D prism of
    /// the given depth along Z — custom signs, logos, blocky props. Builds a
    /// front and back cap (fan-triangulated) plus side walls.
    static Mesh Extrude(const std::vector<Vec2>& outline, float depth = 1.0f);

    /// Revolve a 2D profile around the Y axis to make a surface of revolution —
    /// vases, bottles, goblets, columns. Each profile point is (radius, height);
    /// `segments` sets the angular resolution. Faces wind outward whichever way
    /// the profile runs (bottom-to-top or top-to-bottom).
    static Mesh Lathe(const std::vector<Vec2>& profile, int segments = 16);

    /// Merge vertices closer than `epsilon` into one and re-index triangles,
    /// then drop any triangle that collapsed to a line/point. Cleans up imported
    /// OBJs and Combine()d meshes so they're watertight. Returns vertices removed.
    int WeldVertices(float epsilon = 1e-5f) {
        std::vector<Vec3> unique;
        std::vector<int>  remap(vertices.size());
        // Preserve the parallel per-vertex UVs so welding a textured mesh keeps its
        // texture coordinates (previously the stale uvs array was silently dropped,
        // un-texturing the mesh). The kept vertex's UV wins at a merged seam.
        const bool hadUV = uvs.size() == vertices.size();
        const bool hadVC = HasVertexColors();
        std::vector<Vec2> uniqueUV; std::vector<Color> uniqueVC;
        if (!(epsilon > 0.0f)) epsilon = 0.0f;   // negative or NaN distance: merge exact repeats only
        float e2 = epsilon * epsilon;
        // A grid of cells as wide as the distance finds the near vertices without comparing
        // every pair (the all-pairs search took about 6 s on a 240k-triangle mesh). The first
        // unique vertex within the distance still wins, as before.
        const float cellW = std::max(epsilon, 1e-6f);
        auto cellOf = [&](const Vec3& p) {
            return std::make_tuple((long long)std::floor(p.x / cellW), (long long)std::floor(p.y / cellW), (long long)std::floor(p.z / cellW));
        };
        std::map<std::tuple<long long, long long, long long>, std::vector<int>> grid;
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            int found = -1;
            const auto c = cellOf(vertices[i]);
            for (long long dx = -1; dx <= 1; ++dx)
                for (long long dy = -1; dy <= 1; ++dy)
                    for (long long dz = -1; dz <= 1; ++dz) {
                        auto it = grid.find(std::make_tuple(std::get<0>(c) + dx, std::get<1>(c) + dy, std::get<2>(c) + dz));
                        if (it == grid.end()) continue;
                        for (int j : it->second)
                            if ((unique[j] - vertices[i]).SqrMagnitude() <= e2 && (found < 0 || j < found)) found = j;
                    }
            if (found < 0) {
                found = (int)unique.size(); unique.push_back(vertices[i]);
                grid[c].push_back(found);
                if (hadUV) uniqueUV.push_back(uvs[i]);
                if (hadVC) uniqueVC.push_back(vertexColors[i]);
            }
            remap[i] = found;
        }
        int removed = (int)vertices.size() - (int)unique.size();
        // Rebuild triangles, dropping any face that collapsed, and keep the parallel
        // per-triangle face colors aligned to the surviving faces.
        const bool hadFC = HasFaceColors();
        const bool hadPF = (int)polyFace.size() == TriangleCount() && !polyFace.empty();
        const bool hadCUV = HasCornerUVs();
        const bool hadSlots = HasSlots(), hadParts = HasParts();
        std::vector<int>   tris, pf, sl, pt;
        std::vector<Color> fc;
        std::vector<Vec2>  cuv;
        // A triangle that names a vertex that does not exist is dropped too: reading remap[] with it read past the list
        // (QuadRemesh's hostile-input check crashed with an access violation on Windows, 2026-12-04).
        auto mapped = [&](int v) { return v >= 0 && v < (int)remap.size() ? remap[(std::size_t)v] : -1; };
        for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
            int a = mapped(triangles[i]), b = mapped(triangles[i + 1]), c = mapped(triangles[i + 2]);
            if (a >= 0 && b >= 0 && c >= 0 && a != b && b != c && a != c) {
                tris.insert(tris.end(), {a, b, c}); // skip degenerate
                if (hadFC) fc.push_back(triColors[i / 3]);
                if (hadPF) pf.push_back(polyFace[i / 3]);
                if (hadSlots) sl.push_back(triSlot[i / 3]);
                if (hadParts) pt.push_back(triPart[i / 3]);
                if (hadCUV) cuv.insert(cuv.end(), {cornerUVs[i], cornerUVs[i + 1], cornerUVs[i + 2]});
            }
        }
        std::vector<std::pair<int, int>> sm;
        for (const auto& e : seams) {
            if (e.first < 0 || e.second < 0 || e.first >= (int)remap.size() || e.second >= (int)remap.size()) continue;
            int a = remap[e.first], b = remap[e.second];
            if (a == b) continue;
            if (a > b) std::swap(a, b);
            if (std::find(sm.begin(), sm.end(), std::make_pair(a, b)) == sm.end()) sm.push_back({a, b});
        }
        seams = std::move(sm);
        for (std::vector<EdgeCrease>* list : {&creases, &bevelWeights}) {   // creases and bevel weights follow their vertices the same way
            std::vector<EdgeCrease> cr;
            for (const EdgeCrease& c : *list) {
                if (c.a < 0 || c.b < 0 || c.a >= (int)remap.size() || c.b >= (int)remap.size()) continue;
                int a = remap[c.a], b = remap[c.b];
                if (a == b) continue;
                if (a > b) std::swap(a, b);
                bool merged = false;
                for (EdgeCrease& e : cr) if (e.a == a && e.b == b) { e.w = std::max(e.w, c.w); merged = true; break; }
                if (!merged) cr.push_back({a, b, c.w});
            }
            *list = std::move(cr);
        }
        vertices = std::move(unique);
        triangles = std::move(tris);
        if (hadUV) uvs = std::move(uniqueUV); else uvs.clear();
        if (hadVC) vertexColors = std::move(uniqueVC); else vertexColors.clear();
        if (hadFC) triColors = std::move(fc); else triColors.clear();
        if (hadPF) polyFace = std::move(pf); else polyFace.clear();
        if (hadSlots) triSlot = std::move(sl); else triSlot.clear();
        if (hadParts) triPart = std::move(pt); else triPart.clear();
        if (hadCUV) cornerUVs = std::move(cuv); else cornerUVs.clear();
        if (removed > 0) name = "";
        RefreshNormals();   // rebuild smooth normals at the welded resolution (or stay flat)
        return removed;
    }

    /// Subdivide every triangle into 4 by splitting each edge at its midpoint —
    /// adds detail (and, after re-projecting, smooths primitives). Midpoints are
    /// shared between adjacent triangles so the mesh stays welded.
    /// Returns false, and leaves the mesh as it was, when the result would pass kMaxTriangles.
    /// A triangle with a vertex number out of range is kept as it is (never read).
    bool Subdivide(std::string* error = nullptr) {
        if (WouldExceedBudget((long long)TriangleCount() * 4)) { if (error) *error = BudgetText(); return false; }
        AttrGuard attrGuard_(*this);
        std::vector<int> out;
        std::map<std::pair<int, int>, int> mids;     // edge -> new midpoint index
        auto midpoint = [&](int a, int b) {
            auto key = std::minmax(a, b);
            auto it = mids.find({key.first, key.second});
            if (it != mids.end()) return it->second;
            Vec3 m = (vertices[a] + vertices[b]) * 0.5f;
            int idx = (int)vertices.size();
            vertices.push_back(m);
            mids[{key.first, key.second}] = idx;
            return idx;
        };
        const bool faceCols = HasFaceColors();
        std::vector<Color> outCols;
        for (std::size_t i = 0, face = 0; i + 2 < triangles.size(); i += 3, ++face) {
            int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            if (!TriangleUsable((int)face)) {        // a bad vertex number: pass the triangle through untouched
                out.insert(out.end(), {a, b, c});
                if (faceCols) outCols.push_back(triColors[face]);
                continue;
            }
            int ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
            out.insert(out.end(), {a, ab, ca,  ab, b, bc,  ca, bc, c,  ab, bc, ca});
            if (faceCols) { Color fc = triColors[face]; outCols.insert(outCols.end(), {fc, fc, fc, fc}); }
        }
        triangles = std::move(out);
        if (faceCols) triColors = std::move(outCols);
        name = "";
        RefreshNormals();                            // keep lighting valid at the new resolution
        return true;
    }

    /// Push every vertex onto a sphere of the given radius about the origin —
    /// pair with Subdivide() to turn a cube/icosphere into a smooth ball.
    void ProjectToSphere(float radius = 0.5f) {
        if (!std::isfinite(radius)) return;   // a typed NaN or infinite value would turn every vertex into NaN
        for (Vec3& v : vertices) {
            float m = v.Magnitude();
            if (m > 1e-6f) v = v * (radius / m);
        }
        name = "";
        RefreshNormals();
    }

    /// Per-vertex normals, area-weighted from the adjacent faces (for lighting /
    /// export). Size matches `vertices`; degenerate meshes give zero vectors.
    std::vector<Vec3> Normals() const {
        std::vector<Vec3> n(vertices.size(), Vec3{0, 0, 0});
        for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
            int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            if (!VertexNumbersInRange(a, b, c)) continue;   // a damaged triangle adds nothing and is never read
            Vec3 face = Vec3::Cross(vertices[b] - vertices[a], vertices[c] - vertices[a]);
            n[a] += face; n[b] += face; n[c] += face;   // area-weighted accumulation
        }
        for (Vec3& v : n) if (v.SqrMagnitude() > 1e-12f) v = v.Normalized();
        return n;
    }

    /// A capsule (cylinder body with hemispherical caps) along Y.
    static Mesh Capsule(float radius = 0.5f, float height = 1.0f, int sectors = 12, int rings = 6);

    /// Append another mesh's geometry, scaled (per-axis) then translated.
    /// Triangle indices are rebased; this is how compound meshes are built. If
    /// `col` is given, every appended face takes that color (per-part coloring).
    void Add(const Mesh& src, Vec3 offset, Vec3 scale = {1, 1, 1}, const Color* col = nullptr) {
        int base = (int)vertices.size();
        for (const Vec3& v : src.vertices)
            vertices.push_back({v.x * scale.x + offset.x,
                                v.y * scale.y + offset.y,
                                v.z * scale.z + offset.z});
        for (int t : src.triangles) triangles.push_back(t + base);
        if (col) for (int i = 0, n = (int)src.triangles.size() / 3; i < n; ++i) triColors.push_back(*col);
    }

    /// As Add(), but rotate (Euler degrees) about `pivot` after scaling — used to
    /// pose limbs (e.g. spread arms into an A-pose).
    void AddPosed(const Mesh& src, Vec3 offset, Vec3 scale, Vec3 eulerDeg, Vec3 pivot,
                  const Color* col = nullptr) {
        int base = (int)vertices.size();
        Quat q = Quat::Euler(eulerDeg);
        for (const Vec3& v : src.vertices) {
            Vec3 s{v.x * scale.x + offset.x - pivot.x,
                   v.y * scale.y + offset.y - pivot.y,
                   v.z * scale.z + offset.z - pivot.z};
            Vec3 r = q * s;
            vertices.push_back({r.x + pivot.x, r.y + pivot.y, r.z + pivot.z});
        }
        for (int t : src.triangles) triangles.push_back(t + base);
        if (col) for (int i = 0, n = (int)src.triangles.size() / 3; i < n; ++i) triColors.push_back(*col);
    }

    /// Concatenate another mesh wholesale (vertices, rebased triangles, face
    /// colors) — used to merge pre-built parts into one mesh.
    void Append(const Mesh& src) {
        int base = (int)vertices.size();
        vertices.insert(vertices.end(), src.vertices.begin(), src.vertices.end());
        for (int t : src.triangles) triangles.push_back(t + base);
        triColors.insert(triColors.end(), src.triColors.begin(), src.triColors.end());
    }

    /// Laplacian relaxation: move each vertex toward (positive `amount`) or away
    /// from (negative) the average of its edge-connected neighbours. Coincident
    /// vertices are treated as one so seams between welded parts/faces round too.
    void Smooth(float amount = 0.5f) {
        if (!std::isfinite(amount)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (amount == 0.0f || vertices.empty()) return;
        const std::size_t n = vertices.size();
        // Group coincident vertices (cube faces, joined parts) so smoothing
        // propagates across seams instead of leaving hard creases.
        std::map<std::tuple<int, int, int>, int> grid;
        std::vector<int> rep(n);
        auto key = [](const Vec3& v) {
            return std::make_tuple((int)std::lround(v.x * 2048.0f),
                                   (int)std::lround(v.y * 2048.0f),
                                   (int)std::lround(v.z * 2048.0f));
        };
        for (std::size_t i = 0; i < n; ++i) {
            auto k = key(vertices[i]);
            auto it = grid.find(k);
            if (it == grid.end()) { grid[k] = (int)i; rep[i] = (int)i; }
            else rep[i] = it->second;
        }
        std::vector<Vec3> sum(n, Vec3{0, 0, 0});
        std::vector<int>  cnt(n, 0);
        auto link = [&](int a, int b) { int ra = rep[a], rb = rep[b];
            sum[ra] = sum[ra] + vertices[rb]; ++cnt[ra]; };
        for (std::size_t t = 0; t + 2 < triangles.size(); t += 3) {
            int i0 = triangles[t], i1 = triangles[t + 1], i2 = triangles[t + 2];
            if (!VertexNumbersInRange(i0, i1, i2)) continue;   // a damaged triangle links nothing and is never read
            link(i0, i1); link(i1, i0); link(i1, i2); link(i2, i1); link(i2, i0); link(i0, i2);
        }
        std::vector<Vec3> moved(n);
        for (std::size_t i = 0; i < n; ++i) {
            int r = rep[i];
            moved[i] = (cnt[r] > 0)
                ? vertices[i] * (1.0f - amount) + sum[r] * (amount / cnt[r])
                : vertices[i];
        }
        vertices = std::move(moved);
        RefreshNormals();
    }

    /// Take low-poly geometry up to smooth high-poly: `iterations` rounds of
    /// Subdivide() + Taubin smoothing (a shrink pass then an inflate pass) so the
    /// result rounds out WITHOUT collapsing/shrinking like plain Laplacian.
    /// Returns false, and leaves the mesh as it was, when the rounds asked for would pass kMaxTriangles.
    bool SubdivideSmooth(int iterations = 1, float amount = 0.5f, std::string* error = nullptr) {
        long long result = TriangleCount();
        for (int i = 0; i < iterations && result > 0; ++i) {
            result *= 4;
            if (WouldExceedBudget(result)) { if (error) *error = BudgetText(); return false; }
        }
        for (int i = 0; i < iterations && !triangles.empty(); ++i) {
            if (!Subdivide()) return false;
            Smooth(amount);                       // shrink toward neighbours
            Smooth(-(amount * 1.05f + 0.02f));    // inflate back (Taubin) — keeps volume
        }
        return true;
    }

    // ---- Interactive editing (Blender-like mesh ops) -------------------
    // These operate on the triangle-indexed mesh, mark it custom (clear `name`)
    // so edited geometry is serialized verbatim rather than regenerated from a
    // primitive name, and recompute normals where it matters.

    /// Normalized geometric normal of triangle `f` (cross of its two edges).
    /// Returns the zero vector for a degenerate (collinear) triangle.
    Vec3 FaceNormal(int f) const {
        int i = f * 3;
        if (i < 0 || i + 2 >= (int)triangles.size()) return Vec3{0, 0, 0};
        int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
        Vec3 n = Vec3::Cross(vertices[b] - vertices[a], vertices[c] - vertices[a]);
        float m = n.Magnitude();
        return m > 1e-8f ? n * (1.0f / m) : Vec3{0, 0, 0};
    }

    /// Centroid (average of the three corners) of triangle `f`.
    Vec3 FaceCenter(int f) const {
        int i = f * 3;
        if (i < 0 || i + 2 >= (int)triangles.size()) return Vec3{0, 0, 0};
        return (vertices[triangles[i]] + vertices[triangles[i + 1]] + vertices[triangles[i + 2]])
               * (1.0f / 3.0f);
    }

    /// Add `delta` to each listed vertex position (the move/translate gizmo).
    /// The caller resolves welded selections into the index list it passes.
    void MoveVertices(const std::vector<int>& verts, const Vec3& delta) {
        for (int v : verts)
            if (v >= 0 && v < (int)vertices.size()) vertices[v] += delta;
        name = "";
        RefreshNormals();
    }

    /// Move a vertex set with a proportional (soft-selection) falloff: every
    /// vertex within `radius` of the selection also moves, scaled by a smoothstep
    /// of its distance to the nearest selected vertex — Blender's proportional
    /// editing. radius <= 0 behaves exactly like MoveVertices.
    void MoveVerticesSoft(const std::vector<int>& verts, const Vec3& delta, float radius) {
        if (!std::isfinite(radius + delta.x + delta.y + delta.z)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (radius <= 1e-6f) { MoveVertices(verts, delta); return; }
        std::vector<Vec3> anchors;
        anchors.reserve(verts.size());
        for (int v : verts)
            if (v >= 0 && v < (int)vertices.size()) anchors.push_back(vertices[v]);
        if (anchors.empty()) return;
        for (Vec3& p : vertices) {
            float d2min = 1e30f;
            for (const Vec3& a : anchors) {
                Vec3 d = p - a;
                float d2 = d.x*d.x + d.y*d.y + d.z*d.z;
                if (d2 < d2min) d2min = d2;
            }
            float dist = std::sqrt(d2min);
            if (dist >= radius) continue;
            float t = 1.0f - dist / radius;
            p += delta * (t * t * (3.0f - 2.0f * t));   // smoothstep falloff
        }
        name = "";
        RefreshNormals();
    }

    /// Laplacian-relax ONLY the listed vertices (the rest stay put) — evens out
    /// a lumpy patch without melting the whole mesh like Smooth() would.
    void SmoothVertices(const std::vector<int>& verts, float amount = 0.5f) {
        if (!std::isfinite(amount)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (verts.empty() || amount == 0.0f || vertices.empty()) return;
        std::vector<Vec3> sum(vertices.size(), Vec3{0, 0, 0});
        std::vector<int>  cnt(vertices.size(), 0);
        auto link = [&](int a, int b) { sum[a] += vertices[b]; ++cnt[a]; };
        for (std::size_t t = 0; t + 2 < triangles.size(); t += 3) {
            int i0 = triangles[t], i1 = triangles[t + 1], i2 = triangles[t + 2];
            if (!VertexNumbersInRange(i0, i1, i2)) continue;   // a damaged triangle links nothing and is never read
            link(i0, i1); link(i1, i0); link(i1, i2); link(i2, i1); link(i2, i0); link(i0, i2);
        }
        std::vector<Vec3> moved = vertices;
        for (int v : verts)
            if (v >= 0 && v < (int)vertices.size() && cnt[v] > 0)
                moved[v] = vertices[v] * (1.0f - amount) + sum[v] * (amount / cnt[v]);
        vertices = std::move(moved);
        name = "";
        RefreshNormals();
    }

    /// Move the listed vertices along their own normals by `dist` — Blender's
    /// Shrink/Fatten (Alt+S): inflate or carve a selected patch without dragging
    /// an axis. Uses smooth per-vertex normals so the offset follows curvature.
    void ShrinkFattenVertices(const std::vector<int>& verts, float dist) {
        if (verts.empty() || !std::isfinite(dist) || std::fabs(dist) < 1e-8f || vertices.empty()) return;
        std::vector<Vec3> n = Normals();
        for (int v : verts)
            if (v >= 0 && v < (int)vertices.size()) vertices[v] += n[v] * dist;
        name = "";
        RefreshNormals();
    }

    /// Reshape the listed vertices toward a sphere around their centroid by
    /// `amount` in [0,1] (0 = unchanged, 1 = perfectly spherical) — Blender's
    /// To Sphere (Shift+Alt+S). The sphere radius is the selection's mean distance
    /// from its centre, so the patch rounds without ballooning.
    void SphereizeVertices(const std::vector<int>& verts, float amount) {
        if (verts.empty() || !(amount > 0.0f) || vertices.empty()) return;   // (NaN fails the test)
        float t = amount > 1.0f ? 1.0f : amount;
        Vec3 c{0, 0, 0}; int n = 0;
        for (int v : verts) if (v >= 0 && v < (int)vertices.size()) { c += vertices[v]; ++n; }
        if (n == 0) return;
        c = c * (1.0f / n);
        float r = 0.0f;
        for (int v : verts) if (v >= 0 && v < (int)vertices.size()) r += (vertices[v] - c).Magnitude();
        r /= (float)n;
        for (int v : verts) {
            if (v < 0 || v >= (int)vertices.size()) continue;
            Vec3 d = vertices[v] - c;
            float m = d.Magnitude();
            if (m < 1e-6f) continue;
            Vec3 onSphere = c + d * (r / m);
            vertices[v] = vertices[v] + (onSphere - vertices[v]) * t;
        }
        name = "";
        RefreshNormals();
    }

    /// Snap the listed vertices to their shared average coordinate on one axis
    /// (0=X 1=Y 2=Z) — Blender's "flatten" (S+axis+0): level a rim, square a wall.
    void FlattenVertices(const std::vector<int>& verts, int axis) {
        if (verts.empty() || axis < 0 || axis > 2) return;
        float avg = 0.0f; int n = 0;
        for (int v : verts)
            if (v >= 0 && v < (int)vertices.size()) { avg += (&vertices[v].x)[axis]; ++n; }
        if (n == 0) return;
        avg /= (float)n;
        for (int v : verts)
            if (v >= 0 && v < (int)vertices.size()) (&vertices[v].x)[axis] = avg;
        name = "";
        RefreshNormals();
    }

    /// Split the listed triangles off into a NEW mesh (returned) and delete them
    /// from this one — Blender's "separate selection". The new mesh gets compacted
    /// vertices with their UVs and face colors carried over.
    Mesh SeparateFaces(const std::vector<int>& faces) {
        Mesh out;
        if (faces.empty()) return out;
        const bool hadUV = uvs.size() == vertices.size() && !uvs.empty();
        const bool hadColors = HasFaceColors();
        std::map<int, int> remap;
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            for (int k = 0; k < 3; ++k) {
                int v = triangles[i + k];
                auto it = remap.find(v);
                int nv;
                if (it == remap.end()) {
                    nv = (int)out.vertices.size(); remap[v] = nv;
                    out.vertices.push_back(vertices[v]);
                    if (hadUV) out.uvs.push_back(uvs[v]);
                    if (HasVertexColors()) out.vertexColors.push_back(vertexColors[v]);
                } else nv = it->second;
                out.triangles.push_back(nv);
            }
            if (hadColors && f < (int)triColors.size()) out.triColors.push_back(triColors[f]);
            if (HasSlots()) out.triSlot.push_back(triSlot[f]);
            if (HasParts()) out.triPart.push_back(triPart[f]);
        }
        if (HasSlots() && (int)out.triSlot.size() == out.TriangleCount()) out.slotColors = slotColors; else out.triSlot.clear();
        if (HasParts() && (int)out.triPart.size() == out.TriangleCount()) out.partNames = partNames; else out.triPart.clear();
        out.RefreshNormals();
        DeleteFaces(faces);
        return out;
    }

    /// The side walls of a region extrude or inset: two triangles for each edge used by exactly one picked
    /// face. False (with `error`) when they would take the mesh over the budget.
    bool WallsFit(const std::map<std::pair<int, int>, int>& edgeCount, std::string* error) const {
        long long walls = 0;
        for (const auto& kv : edgeCount) if (kv.second == 1) walls += 2;
        if (!WouldExceedBudget((long long)TriangleCount() + walls)) return true;
        if (error) *error = BudgetText();
        return false;
    }

    /// Region-extrude the selected set of triangles along their averaged normal:
    /// the selected faces are detached and pushed out by `dist`, and the boundary
    /// of the region is bridged with side walls so the cap stays connected. The
    /// passed `faces` indices stay valid (those slots are re-pointed, not removed),
    /// so the caller's selection still refers to the extruded cap.
    /// A repeated triangle number counts once, and a triangle that does not exist or has a vertex number out
    /// of range is skipped (UsableFaces).
    /// Returns true when the mesh changed. A result over kMaxTriangles is refused (mesh unchanged); `error`
    /// then says why.
    bool ExtrudeFaces(const std::vector<int>& facesIn, float dist, std::string* error = nullptr) {
        if (facesIn.empty() || !std::isfinite(dist)) return false;
        const std::vector<int> faces = FacesForTool(facesIn, 0, error);
        if (faces.empty()) return false;
        AttrGuard attrGuard_(*this);
        // Averaged (area-weighted) normal of the selected faces.
        Vec3 N{0, 0, 0};
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            N += Vec3::Cross(vertices[b] - vertices[a], vertices[c] - vertices[a]); // area-weighted
        }
        float nm = N.Magnitude();
        N = nm > 1e-8f ? N * (1.0f / nm) : Vec3{0, 0, 0};
        // Boundary edges: undirected edges used by exactly ONE selected triangle.
        std::map<std::pair<int, int>, int> edgeCount;
        auto ekey = [](int a, int b) { return std::make_pair(std::min(a, b), std::max(a, b)); };
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            auto k1 = ekey(a, b); ++edgeCount[{k1.first, k1.second}];
            auto k2 = ekey(b, c); ++edgeCount[{k2.first, k2.second}];
            auto k3 = ekey(c, a); ++edgeCount[{k3.first, k3.second}];
        }
        if (!WallsFit(edgeCount, error)) return false;   // two wall triangles for each edge on the rim
        // Duplicate every vertex used by the selected region, pushed out by N*dist.
        std::map<int, int> newIndex;
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            for (int k = 0; k < 3; ++k) {
                int v = triangles[i + k];
                if (newIndex.find(v) == newIndex.end()) {
                    newIndex[v] = (int)vertices.size();
                    vertices.push_back(vertices[v] + N * dist);
                }
            }
        }
        // Re-point the selected triangles to the duplicated (moved-out) vertices,
        // and bridge each boundary edge — oriented as it appears in its triangle so
        // the side-wall winding stays outward-consistent.
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            int v0 = triangles[i], v1 = triangles[i + 1], v2 = triangles[i + 2];
            int e[3][2] = {{v0, v1}, {v1, v2}, {v2, v0}};
            for (auto& pr : e) {
                auto k = ekey(pr[0], pr[1]);
                if (edgeCount[{k.first, k.second}] == 1) {       // boundary edge a->b
                    int a = pr[0], b = pr[1];
                    int na = newIndex[a], nb = newIndex[b];
                    triangles.insert(triangles.end(), {a, b, nb}); // side wall (two tris)
                    triangles.insert(triangles.end(), {a, nb, na});
                }
            }
            triangles[i] = newIndex[v0]; triangles[i + 1] = newIndex[v1]; triangles[i + 2] = newIndex[v2];
        }
        name = "";
        RefreshNormals();     // keep the mesh's shading mode (flat stays flat → hard extrude edges)
        return true;
    }

    /// Inset the selected region: duplicate its vertices, pulled toward the region
    /// centroid by `amount` (a [0,1] fraction of each vertex's distance to centre),
    /// re-point the selected faces to the inner ring, and bridge the boundary so a
    /// smaller inner cap sits inside the original outline.
    /// A repeated triangle number counts once, and a triangle that does not exist or has a vertex number out
    /// of range is skipped (UsableFaces).
    /// Returns true when the mesh changed. A result over kMaxTriangles is refused (mesh unchanged); `error`
    /// then says why.
    bool InsetFaces(const std::vector<int>& facesIn, float amount, std::string* error = nullptr) {
        if (facesIn.empty() || !std::isfinite(amount)) return false;
        const std::vector<int> faces = FacesForTool(facesIn, 0, error);
        if (faces.empty()) return false;
        AttrGuard attrGuard_(*this);
        float t = amount < 0.0f ? 0.0f : (amount > 1.0f ? 1.0f : amount);
        // Boundary edges (used by exactly one selected triangle).
        std::map<std::pair<int, int>, int> edgeCount;
        auto ekey = [](int a, int b) { return std::make_pair(std::min(a, b), std::max(a, b)); };
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            auto k1 = ekey(a, b); ++edgeCount[{k1.first, k1.second}];
            auto k2 = ekey(b, c); ++edgeCount[{k2.first, k2.second}];
            auto k3 = ekey(c, a); ++edgeCount[{k3.first, k3.second}];
        }
        if (!WallsFit(edgeCount, error)) return false;   // two wall triangles for each edge on the rim
        // Centroid of all vertices used by the selected faces.
        std::map<int, int> newIndex;
        Vec3 C{0, 0, 0}; int count = 0;
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            for (int k = 0; k < 3; ++k) {
                int v = triangles[i + k];
                if (newIndex.find(v) == newIndex.end()) { newIndex[v] = -1; C += vertices[v]; ++count; }
            }
        }
        if (count > 0) C = C * (1.0f / count);
        // Duplicate each region vertex, lerped toward the centroid by `t`.
        for (auto& kv : newIndex) {
            int v = kv.first;
            kv.second = (int)vertices.size();
            vertices.push_back(vertices[v] + (C - vertices[v]) * t);
        }
        // Re-point selected faces to the inner ring and bridge boundary edges.
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            int v0 = triangles[i], v1 = triangles[i + 1], v2 = triangles[i + 2];
            int e[3][2] = {{v0, v1}, {v1, v2}, {v2, v0}};
            for (auto& pr : e) {
                auto k = ekey(pr[0], pr[1]);
                if (edgeCount[{k.first, k.second}] == 1) {
                    int a = pr[0], b = pr[1];
                    int na = newIndex[a], nb = newIndex[b];
                    triangles.insert(triangles.end(), {a, b, nb});
                    triangles.insert(triangles.end(), {a, nb, na});
                }
            }
            triangles[i] = newIndex[v0]; triangles[i + 1] = newIndex[v1]; triangles[i + 2] = newIndex[v2];
        }
        name = "";
        RefreshNormals();     // keep the mesh's shading mode (flat stays flat → hard extrude edges)
        return true;
    }

    /// 1->4 midpoint subdivision of ONLY the listed triangles. Midpoints are
    /// shared between the selected faces (via an edge->midpoint map) so the region
    /// stays welded; unselected triangles are left untouched.
    /// Triangles that do not exist or have a vertex number out of range are skipped (UsableFaces), and a
    /// result over kMaxTriangles is refused (the mesh stays as it was). Returns true when the mesh changed;
    /// `error` says why when it did not.
    bool SubdivideFaces(const std::vector<int>& facesIn, std::string* error = nullptr) {
        if (facesIn.empty()) return false;
        const std::vector<int> faces = FacesForTool(facesIn, 3, error);
        if (faces.empty()) return false;
        AttrGuard attrGuard_(*this);
        std::map<int, bool> sel;
        for (int f : faces) sel[f] = true;
        std::map<std::pair<int, int>, int> mids;       // edge -> new midpoint index
        auto midpoint = [&](int a, int b) {
            auto key = std::minmax(a, b);
            auto it = mids.find({key.first, key.second});
            if (it != mids.end()) return it->second;
            int idx = (int)vertices.size();
            vertices.push_back((vertices[a] + vertices[b]) * 0.5f);
            mids[{key.first, key.second}] = idx;
            return idx;
        };
        std::vector<int> out;
        for (int face = 0, n = TriangleCount(); face < n; ++face) {
            int i = face * 3;
            int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            if (sel.find(face) == sel.end()) {          // untouched
                out.insert(out.end(), {a, b, c});
            } else {                                    // split into 4
                int ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
                out.insert(out.end(), {a, ab, ca,  ab, b, bc,  ca, bc, c,  ab, bc, ca});
            }
        }
        triangles = std::move(out);
        name = "";
        RefreshNormals();
        return true;
    }

    /// Poke: fan each selected triangle from a new centre vertex (1 -> 3 tris).
    /// `height` raises the centre along the face normal — 0 keeps it flat (adds an
    /// editable centre point); positive spikes it, negative dimples it. Blender's
    /// Poke Faces. Face colors of the poked triangle carry to its three children.
    /// Returns true when the mesh changed; a result over kMaxTriangles is refused and `error` says why.
    bool PokeFaces(const std::vector<int>& faces, float height = 0.0f, std::string* error = nullptr) {
        if (!std::isfinite(height)) return false;   // a NaN or infinite amount would turn every vertex into NaN
        if (faces.empty()) return false;
        const std::vector<int> usable = FacesForTool(faces, 2, error);   // each face once; bad triangle and vertex numbers skipped
        if (usable.empty()) return false;
        AttrGuard attrGuard_(*this);
        std::set<int> sel(usable.begin(), usable.end());
        const bool hadColors = HasFaceColors();
        const bool hadSlots = HasSlots(), hadParts = HasParts();
        std::vector<int> out; out.reserve(triangles.size() * 2);
        std::vector<int> outS, outP;
        std::vector<Color> outC; if (hadColors) outC.reserve(triColors.size() * 2);
        for (int f = 0, n = TriangleCount(); f < n; ++f) {
            int i = f * 3, a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            Color fc = (hadColors && f < (int)triColors.size()) ? triColors[f] : Color{1,1,1,1};
            if (!sel.count(f)) { out.insert(out.end(), {a, b, c}); if (hadColors) outC.push_back(fc); if (hadSlots) outS.push_back(triSlot[f]); if (hadParts) outP.push_back(triPart[f]); continue; }
            Vec3 ctr = (vertices[a] + vertices[b] + vertices[c]) * (1.0f / 3.0f);
            if (height != 0.0f) ctr += FaceNormal(f) * height;
            int m = (int)vertices.size(); vertices.push_back(ctr);
            out.insert(out.end(), {a, b, m,  b, c, m,  c, a, m});
            if (hadColors) { outC.push_back(fc); outC.push_back(fc); outC.push_back(fc); }
            if (hadSlots) outS.insert(outS.end(), 3, triSlot[f]);
            if (hadParts) outP.insert(outP.end(), 3, triPart[f]);
        }
        triangles = std::move(out);
        if (hadSlots) triSlot = std::move(outS);
        if (hadParts) triPart = std::move(outP);
        if (hadColors) triColors = std::move(outC);
        name = "";
        RefreshNormals();
        return true;
    }

    /// Extrude each selected face on its OWN normal as a separate protrusion
    /// (studs, greebles, spikes) — Blender's "Extrude Individual Faces". Unlike
    /// ExtrudeFaces (one connected cap along the averaged normal), each face gets
    /// its own detached cap + side walls. Vertices are duplicated per face.
    /// Each face becomes 7 triangles. Returns true when the mesh changed; a result over kMaxTriangles is
    /// refused and `error` says why.
    bool ExtrudeFacesIndividual(const std::vector<int>& faces, float dist, std::string* error = nullptr) {
        if (faces.empty() || !std::isfinite(dist) || std::fabs(dist) < 1e-8f) return false;
        const std::vector<int> usable = FacesForTool(faces, 6, error);   // each face once; bad triangle and vertex numbers skipped
        if (usable.empty()) return false;
        AttrGuard attrGuard_(*this);
        std::set<int> sel(usable.begin(), usable.end());
        const bool hadColors = HasFaceColors();
        std::vector<int> out; out.reserve(triangles.size() * 3);
        std::vector<Color> outC; if (hadColors) outC.reserve(triColors.size() * 3);
        for (int f = 0, n = TriangleCount(); f < n; ++f) {
            int i = f * 3, a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            Color fc = (hadColors && f < (int)triColors.size()) ? triColors[f] : Color{1,1,1,1};
            if (!sel.count(f)) { out.insert(out.end(), {a, b, c}); if (hadColors) outC.push_back(fc); continue; }
            Vec3 nrm = FaceNormal(f) * dist;
            int a2 = (int)vertices.size(); vertices.push_back(vertices[a] + nrm);
            int b2 = (int)vertices.size(); vertices.push_back(vertices[b] + nrm);
            int c2 = (int)vertices.size(); vertices.push_back(vertices[c] + nrm);
            out.insert(out.end(), {a2, b2, c2});                     // cap
            out.insert(out.end(), {a, b, b2,  a, b2, a2});           // side walls (outward)
            out.insert(out.end(), {b, c, c2,  b, c2, b2});
            out.insert(out.end(), {c, a, a2,  c, a2, c2});
            if (hadColors) for (int k = 0; k < 7; ++k) outC.push_back(fc);
        }
        triangles = std::move(out);
        if (hadColors) triColors = std::move(outC);
        name = "";
        RefreshNormals();
        return true;
    }

    /// Inset each selected face independently (a smaller face inside + a border
    /// ring), per face rather than as one shared region — Blender's "Inset
    /// Individual". Pairs with ExtrudeFacesIndividual for panel/greeble looks.
    /// Each face becomes 7 triangles. Returns true when the mesh changed; a result over kMaxTriangles is
    /// refused and `error` says why.
    bool InsetFacesIndividual(const std::vector<int>& faces, float amount, std::string* error = nullptr) {
        if (faces.empty() || !std::isfinite(amount)) return false;
        float t = amount < 0.0f ? 0.0f : (amount > 1.0f ? 1.0f : amount);
        const std::vector<int> usable = FacesForTool(faces, 6, error);   // each face once; bad triangle and vertex numbers skipped
        if (usable.empty()) return false;
        AttrGuard attrGuard_(*this);
        std::set<int> sel(usable.begin(), usable.end());
        const bool hadColors = HasFaceColors();
        std::vector<int> out; out.reserve(triangles.size() * 3);
        std::vector<Color> outC; if (hadColors) outC.reserve(triColors.size() * 3);
        for (int f = 0, n = TriangleCount(); f < n; ++f) {
            int i = f * 3, a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            Color fc = (hadColors && f < (int)triColors.size()) ? triColors[f] : Color{1,1,1,1};
            if (!sel.count(f)) { out.insert(out.end(), {a, b, c}); if (hadColors) outC.push_back(fc); continue; }
            Vec3 ctr = (vertices[a] + vertices[b] + vertices[c]) * (1.0f / 3.0f);
            int a2 = (int)vertices.size(); vertices.push_back(vertices[a] + (ctr - vertices[a]) * t);
            int b2 = (int)vertices.size(); vertices.push_back(vertices[b] + (ctr - vertices[b]) * t);
            int c2 = (int)vertices.size(); vertices.push_back(vertices[c] + (ctr - vertices[c]) * t);
            out.insert(out.end(), {a2, b2, c2});                     // inner face
            out.insert(out.end(), {a, b, b2,  a, b2, a2});           // border ring
            out.insert(out.end(), {b, c, c2,  b, c2, b2});
            out.insert(out.end(), {c, a, a2,  c, a2, c2});
            if (hadColors) for (int k = 0; k < 7; ++k) outC.push_back(fc);
        }
        triangles = std::move(out);
        if (hadColors) triColors = std::move(outC);
        name = "";
        RefreshNormals();
        return true;
    }

    /// Delete the listed triangles (erasing their 3 indices each). Sorted
    /// descending so earlier erases don't shift later indices. Orphan vertices are
    /// left in place (harmless).
    void DeleteFaces(std::vector<int> faces) {
        AttrGuard attrGuard_(*this);
        const bool hadColors = HasFaceColors();
        const bool hadSlots = HasSlots(), hadParts = HasParts();
        std::sort(faces.begin(), faces.end(), std::greater<int>());
        faces.erase(std::unique(faces.begin(), faces.end()), faces.end());   // a repeated number is one face
        for (int f : faces) {
            int i = f * 3;
            if (i < 0 || i + 2 >= (int)triangles.size()) continue;
            triangles.erase(triangles.begin() + i, triangles.begin() + i + 3);
            if (hadSlots) triSlot.erase(triSlot.begin() + f);
            if (hadParts) triPart.erase(triPart.begin() + f);
            if (hadColors && f < (int)triColors.size())   // keep per-face colors aligned
                triColors.erase(triColors.begin() + f);
        }
        name = "";
    }

    /// Reverse the winding of every triangle (swap the 2nd and 3rd index) so all
    /// faces point the other way. The shading is kept: a flat mesh (no normals, as
    /// in Edit Mesh) stays flat, and stored normals (smooth or auto smooth) turn
    /// round with the faces. (It used to always compute smooth normals, so Flip
    /// Normals in Edit Mesh rounded off a box.)
    void FlipNormals() {
        AttrGuard attrGuard_(*this);
        const bool cuv = HasCornerUVs();
        for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
            std::swap(triangles[i + 1], triangles[i + 2]);
            if (cuv) std::swap(cornerUVs[i + 1], cornerUVs[i + 2]);
        }
        name = "";
        for (Vec3& n : normals) n = n * -1.0f;
    }

    /// Reverse the winding of just the listed triangles (repeats and bad numbers are
    /// ignored). Corner UVs follow their corners; stored normals are recomputed
    /// (a flat mesh stays flat). Returns how many triangles were flipped.
    int FlipFaces(const std::vector<int>& tris) {
        AttrGuard attrGuard_(*this);
        const int nt = (int)triangles.size() / 3;
        const bool cuv = HasCornerUVs();
        std::vector<char> done((std::size_t)std::max(nt, 0), 0);
        int n = 0;
        for (int t : tris) {
            if (t < 0 || t >= nt || done[(std::size_t)t]) continue;
            done[(std::size_t)t] = 1;
            std::swap(triangles[(std::size_t)t * 3 + 1], triangles[(std::size_t)t * 3 + 2]);
            if (cuv) std::swap(cornerUVs[(std::size_t)t * 3 + 1], cornerUVs[(std::size_t)t * 3 + 2]);
            ++n;
        }
        if (n == 0) return 0;
        name = "";
        if (n == nt) for (Vec3& v : normals) v = v * -1.0f;
        else RefreshNormals();
        return n;
    }

    /// Make every face's winding coherent with its neighbors and point each closed
    /// shell OUTWARD (Blender's "Recalculate Normals Outside"). Welds, bridges,
    /// booleans, mirrored halves and imports routinely leave a few faces inside-out
    /// — they shade dark and leak shadows. This walks each connected shell flipping
    /// inconsistent triangles (two coherent neighbors traverse their shared edge in
    /// OPPOSITE directions), then flips whole shells whose signed volume is negative.
    /// Returns how many triangles were flipped. Coincident-vertex aware, so seams
    /// from Separate/Weld/hard-shading still count as connected.
    int OrientFacesOutward() {
        AttrGuard attrGuard_(*this);
        const int nt = (int)triangles.size() / 3;
        if (nt == 0) return 0;
        std::vector<int> rep = CoincidentReps();
        // Zero-area triangles (collapsed pole fans etc.) have no orientation of
        // their own and corrupt the winding walk — leave them out entirely.
        std::vector<char> degen(nt, 0);
        for (int t = 0; t < nt; ++t) {
            const Vec3& a = vertices[triangles[t * 3]];
            Vec3 n = Vec3::Cross(vertices[triangles[t * 3 + 1]] - a,
                                 vertices[triangles[t * 3 + 2]] - a);
            if (n.SqrMagnitude() < 1e-16f) degen[t] = 1;
        }
        // Directed edge -> owning tri list (a tri owns edges a->b, b->c, c->a).
        std::map<std::pair<int, int>, std::vector<int>> edgeTris;   // undirected key
        for (int t = 0; t < nt; ++t) {
            if (degen[t]) continue;
            for (int k = 0; k < 3; ++k) {
                int a = rep[triangles[t * 3 + k]], b = rep[triangles[t * 3 + (k + 1) % 3]];
                if (a == b) continue;
                edgeTris[{a < b ? a : b, a < b ? b : a}].push_back(t);
            }
        }
        // Directed edge of tri t at slot k AFTER any flip recorded in `flip`.
        auto dirEdge = [&](int t, int k, bool flipped, int& a, int& b) {
            int i0 = rep[triangles[t * 3 + k]], i1 = rep[triangles[t * 3 + (k + 1) % 3]];
            if (flipped) { a = i1; b = i0; } else { a = i0; b = i1; }
        };
        std::vector<char> flip(nt, 0), seen(nt, 0);
        std::vector<int> shell; shell.reserve(64);
        int flipped = 0;
        for (int seed = 0; seed < nt; ++seed) {
            if (seen[seed] || degen[seed]) continue;
            shell.clear();
            std::vector<int> stack{seed};
            seen[seed] = 1;
            while (!stack.empty()) {                    // BFS: propagate coherent winding
                int t = stack.back(); stack.pop_back();
                shell.push_back(t);
                for (int k = 0; k < 3; ++k) {
                    int a, b; dirEdge(t, k, flip[t] != 0, a, b);
                    if (a == b) continue;
                    auto it = edgeTris.find({a < b ? a : b, a < b ? b : a});
                    if (it == edgeTris.end()) continue;
                    for (int n : it->second) {
                        if (n == t || seen[n]) continue;
                        // Find the shared edge's direction in the neighbor: coherent
                        // neighbors traverse it OPPOSITE to (a -> b).
                        for (int j = 0; j < 3; ++j) {
                            int na, nb; dirEdge(n, j, false, na, nb);
                            if (na == a && nb == b) { flip[n] = 1; break; }   // same dir = wrong
                            if (na == b && nb == a) { flip[n] = 0; break; }
                        }
                        seen[n] = 1;
                        stack.push_back(n);
                    }
                }
            }
            // Outward test: the shell's signed volume (divergence theorem). Negative
            // = the coherent winding faces inward, so flip the whole shell.
            double vol = 0.0;
            for (int t : shell) {
                Vec3 va = vertices[triangles[t * 3]], vb = vertices[triangles[t * 3 + 1]],
                     vc = vertices[triangles[t * 3 + 2]];
                if (flip[t]) std::swap(vb, vc);
                vol += (double)Vec3::Dot(va, Vec3::Cross(vb, vc));
            }
            if (vol < 0.0) for (int t : shell) flip[t] = !flip[t];
        }
        const bool cuv = HasCornerUVs();
        for (int t = 0; t < nt; ++t)
            if (flip[t]) {
                std::swap(triangles[t * 3 + 1], triangles[t * 3 + 2]);
                if (cuv) std::swap(cornerUVs[t * 3 + 1], cornerUVs[t * 3 + 2]);
                ++flipped;
            }
        if (flipped) { name = ""; if (HasNormals()) ComputeSmoothNormals(); }
        return flipped;
    }


    /// The sculpt and paint brush falloff: 1 at the centre, 0 at `radius` and beyond,
    /// smoothstep of 1 - dist / radius in between (s(x) = x * x * (3 - 2x)).
    static float BrushFalloff(float dist, float radius) {
        if (!(radius > 0.0f) || !(dist < radius)) return 0.0f;
        const float w = 1.0f - dist / radius;
        return w * w * (3.0f - 2.0f * w);
    }

    /// A sculpting brush in LOCAL mesh space. Vertices within `radius` of `center`
    /// are displaced with the BrushFalloff weight `w`. mode: 0 = GRAB (push along
    /// `dir` by strength * w), 1 = INFLATE (push along each vertex's own normal),
    /// 2 = SMOOTH (pull each vertex toward the average of the vertices it shares an
    /// edge with, a Laplacian step), 3 = FLATTEN (press the region onto its own
    /// average plane), 4 = PINCH (draw vertices toward the brush centre, sharpening
    /// creases). SMOOTH, FLATTEN and PINCH move at most all the way (no overshoot).
    /// Every mode reads one snapshot, so the stroke doesn't feed back on itself.
    /// Vertices at the same position (UV seam and pole copies) move as one.
    /// `symmetryX` adds the mirrored stroke across x = 0 (centre and dir mirrored):
    /// each vertex takes the stroke on its own side of the plane and vertices on the
    /// plane take the average of the two, so a mirror-symmetric mesh stays
    /// mirror-symmetric and nothing is moved twice.
    void SculptBrush(const Vec3& center, const Vec3& dir, float radius, float strength, int mode, bool symmetryX = false);

    // ---- Modifiers (Blender-style) ------------------------------------------

    /// Array modifier: keep the original and append `count-1` more copies, each
    /// shifted a further `offset` along. Great for fences, columns, stairs, gears.
    /// Returns false, and leaves the mesh as it was, when the copies together would pass kMaxTriangles or
    /// kMaxVertices (CopiesFit; `error` then says so), or there is nothing to do: a count of 1 or less, an
    /// empty mesh, an offset that is not a number.
    bool Array(int count, const Vec3& offset, std::string* error = nullptr) {
        if (count <= 1 || vertices.empty() || !std::isfinite(offset.x + offset.y + offset.z)) return false;   // a NaN or infinite offset would turn the copies into NaN
        if (!CopiesFit(count)) { if (error) *error = BudgetText(); return false; }
        AttrGuard attrGuard_(*this);
        Mesh base = *this;
        for (int i = 1; i < count; ++i)
            Add(base, {offset.x * (float)i, offset.y * (float)i, offset.z * (float)i});
        if (base.HasParts()) {   // every copy keeps its parts exactly
            triPart.clear();
            for (int i = 0; i < count; ++i) triPart.insert(triPart.end(), base.triPart.begin(), base.triPart.end());
        }
        name = "";
        ComputeSmoothNormals();
        return true;
    }

    /// Decimate modifier (vertex clustering): snap vertices to a grid of `cellSize`
    /// and collapse each cell to one averaged vertex, dropping faces that degenerate.
    /// A fast, robust way to cut triangle count on dense/imported meshes. Returns the
    /// new triangle count.
    int Decimate(float cellSize);

    /// True if `p` is inside this CLOSED mesh — parity of how many faces a ray from
    /// `p` crosses (odd = inside). The basis for the boolean/remesh ops. The ray is
    /// slightly skewed off the axes so it never threads an exact shared edge/vertex
    /// (which would double-count and flip the answer).
    bool PointInside(const Vec3& p) const;

    enum class BoolOp { Union, Difference, Intersect };

    /// Remesh modifier ("Blocks" mode): sample the solid on a voxel grid and emit a
    /// watertight blocky surface between solid and empty cells. Follow with Smooth()
    /// or SubdivideSmooth() to round it. `voxel` is the cell size; the grid is capped
    /// at `maxDim` cells per axis so a tiny voxel on a big mesh can't explode.
    static Mesh VoxelRemesh(const Mesh& src, float voxel, int maxDim = 64) {
        if (src.vertices.empty() || voxel <= 1e-5f) return Mesh{};
        Vec3 lo, hi; src.Bounds(lo, hi);
        lo = lo - Vec3{voxel, voxel, voxel};
        hi = hi + Vec3{voxel, voxel, voxel};
        int nx, ny, nz; float v;
        GridDims(lo, hi, voxel, maxDim, nx, ny, nz, v);
        std::vector<unsigned char> occ((std::size_t)nx * ny * nz, 0);
        SampleInto(src, occ, nx, ny, nz, lo, v);
        return EmitOccupancy(occ, nx, ny, nz, lo, v);
    }
    /// Replace this mesh with its voxel remesh in place.
    void Remesh(float voxel, int maxDim = 64) { *this = VoxelRemesh(*this, voxel, maxDim); }

    /// Boolean: combine two meshes with union (A∪B), difference (A−B) or intersect (A∩B) by cutting the real faces
    /// along the real crossing lines (modeling::BooleanMeshes, Modeling/Boolean.hpp): flat faces stay flat, UVs, slots,
    /// colours and parts are carried, and the result is closed when both inputs are.
    static Mesh Boolean(const Mesh& a, const Mesh& b, BoolOp op);

    /// Convex Hull: the tight convex shell around a set of points (incremental
    /// algorithm). Great for turning a scan/blockout into a clean collider or a
    /// crystal/rock silhouette. Returns an empty mesh if the points are degenerate
    /// (fewer than 4, or all coplanar).
    static Mesh ConvexHull(const std::vector<Vec3>& ptsIn);
    /// Replace this mesh with the convex hull of its own vertices.
    void MakeConvexHull() { *this = ConvexHull(vertices); }

    /// Bisect: cut the mesh with a plane (point `planeP`, normal `planeN`) and keep
    /// the half on the normal's side (flip `keepPositive` for the other). With `cap`,
    /// the exposed cross-section is filled so the result stays a closed solid. This is
    /// Blender's Bisect tool — slice a model cleanly in half, lop off a top, etc.
    void Bisect(const Vec3& planeP, const Vec3& planeN, bool cap = true, bool keepPositive = true);

    /// Shrink/Fatten (Blender's Alt-S): push every vertex along its surface normal by
    /// `dist` — positive inflates, negative deflates. Normals are oriented outward
    /// (away from the mesh centre) so it inflates regardless of triangle winding.
    void ShrinkFatten(float dist);

    /// Wireframe modifier: replace every edge with a solid beam of square cross-
    /// section (`thickness` across), turning the mesh into its wire lattice — handy
    /// for cages, scaffolds, and stylised low-poly props.
    void Wireframe(float thickness);

    /// Displace modifier: perturb every vertex along its outward normal by value
    /// noise sampled at its position — instant organic bumpiness (rocks, terrain,
    /// bark). `frequency` sets the noise scale, `seed` picks the pattern; both are
    /// deterministic. Subdivide first for finer detail.
    /// Layers (fractal noise): `octaves` > 1 adds finer copies, each at twice the frequency and `roughness` times the
    /// amount of the one before (written from the general sum-of-octaves idea); `ridged` folds each layer to
    /// 1 - 2|n| (sharp crests, for rock and cliffs) instead of the smooth bumps. One octave, not ridged, is the
    /// original single layer exactly.
    void Displace(float amount, float frequency = 1.0f, int seed = 0, int octaves = 1, float roughness = 0.5f, bool ridged = false);

    /// Cast modifier (to a cylinder): pull each vertex's radius (perpendicular to
    /// `axis`: 0=X,1=Y,2=Z) toward `radius`, by `amount` (0 = none, 1 = full). Rounds
    /// a boxy shape into a barrel/tube. Cast-to-sphere already exists as Spherify().
    void CastToCylinder(float radius, int axis = 1, float amount = 1.0f);

    /// Stretch/squash along one axis (0=X,1=Y,2=Z) about the mesh centre. factor > 1
    /// stretches, < 1 squashes, < 0 mirrors. A cheap Simple-Deform stretch.
    void Stretch(int axis, float factor) {
        if (!std::isfinite(factor)) return;   // a NaN or infinite amount would turn every vertex into NaN
        if (vertices.empty() || axis < 0 || axis > 2) return;
        float c = 0.0f;
        for (const Vec3& v : vertices) c += (&v.x)[axis];
        c /= (float)vertices.size();
        for (Vec3& v : vertices) (&v.x)[axis] = c + ((&v.x)[axis] - c) * factor;
        name = "";
        ComputeSmoothNormals();
    }

    /// Screw modifier: revolve a profile (x = radius, y = height) around Y, sweeping
    /// `turns` full turns over `segments` steps and rising `pitch` per turn — a helix
    /// (springs, screw threads, spiral ramps). With turns = 1 and pitch = 0 it's a
    /// closed lathe.
    static Mesh Screw(const std::vector<Vec2>& profile, float turns = 1.0f, float pitch = 0.0f,
                      int segments = 32);

    /// Sweep a circular cross-section along a 3D polyline — pipes, rails, cables,
    /// tree branches. Frames are parallel-transported so the tube doesn't twist at
    /// bends. `caps` closes the ends with fans. `radiusEnd` >= 0 tapers the tube
    /// linearly from `radius` at the start to `radiusEnd` at the end (trunks, tails).
    static Mesh SweepPath(const std::vector<Vec3>& path, float radius = 0.25f,
                          int segments = 12, bool caps = true, float radiusEnd = -1.0f);

    /// Cap every hole: boundary edges (edges used by only one triangle) are chained
    /// into loops and each loop is filled with rings of faces in to its centroid, bent
    /// to follow the surface where the surface around the hole is smooth (FillOneHole),
    /// flat where it meets the hole at a sharp edge. Coincident vertices are treated as
    /// one so unwelded seams don't read as boundaries. Returns the number of holes closed.
    int FillHoles();
    /// FillHoles' work for one rim loop (vertex numbers in rim order): rings of faces in to a middle corner, bent with the
    /// surface where it is smooth around the hole. `edgeFace` holds each existing directed edge's face facing.
    void FillOneHole(const std::vector<int>& loop, const std::map<std::pair<int, int>, Vec3>& edgeFace, bool hadUV);

    /// What Repair() found and fixed.
    struct RepairReport {
        int mergedVerts = 0, holesFilled = 0, flippedFaces = 0;
        int openEdgesBefore = 0, openEdgesAfter = 0;
        int nonManifoldBefore = 0, nonManifoldAfter = 0;
        bool ClosedAfter() const { return openEdgesAfter == 0 && nonManifoldAfter == 0; }
    };
    /// One-click clean-up for a broken or imported mesh: merge vertices closer than `weldDist`
    /// (which also drops collapsed triangles), cap open holes (optional), then make every face
    /// point the same way, outward on closed shells. Painted colours and material slots stay.
    RepairReport Repair(float weldDist = 1e-5f, bool fillHoles = true);

    /// Bridge: if the mesh has EXACTLY two open boundary loops (e.g. two facing
    /// faces deleted), connect them with a wall of triangles — tunnels, necks,
    /// tube joins. Loops of different sizes are paired proportionally. Returns
    /// true when a bridge was built.
    bool BridgeLoops();

    /// Collapse each listed edge to its midpoint (both endpoints merge into one
    /// vertex) — remove edge loops, simplify dense areas. Degenerate triangles
    /// are dropped by the weld pass.
    void CollapseEdges(const std::vector<std::pair<int, int>>& es);

    /// Split each listed edge at its midpoint: a new vertex is inserted and every
    /// triangle sharing that edge is cut in two — add local detail exactly where
    /// you need it without subdividing whole faces.
    void SplitEdges(const std::vector<std::pair<int, int>>& es);

    /// Append a detached copy of the listed triangles (new vertices, UVs carried)
    /// and return the indices of the NEW faces — duplicate-and-drag workflows.
    std::vector<int> DuplicateFaces(const std::vector<int>& faces);

    // ---- Selection helpers (index sets in/out; the editor owns the selection) ----

    /// Representative index per coincident-vertex group, so selection ops flow
    /// across unwelded seams the same way Smooth() does.
    std::vector<int> CoincidentReps() const;

    /// One step of selection GROW: every vertex sharing an edge with the selection
    /// joins it (coincident-vertex aware).
    std::vector<int> GrownVertexSelection(const std::vector<int>& sel) const;

    /// One step of selection SHRINK: only vertices whose every edge-neighbour is
    /// also selected stay — peels the selection's rim off.
    std::vector<int> ShrunkVertexSelection(const std::vector<int>& sel) const;

    /// Everything connected to `seed` through shared edges (coincident-vertex
    /// aware) — Select Linked: grab one island of a combined mesh.
    std::vector<int> LinkedVertices(int seed) const;

    /// Extend one edge into its LOOP: at each endpoint keep stepping onto the
    /// straightest continuation (quad-aware via VisibleEdges) until the loop
    /// closes or turns sharper than `minDot`. Returns vertex-index pairs
    /// including the seed edge — Blender's Alt+Click edge loop.
    std::vector<std::pair<int, int>> EdgeLoop(int va, int vb, float minDot = 0.5f) const;

    // ---- Face painting (per-face vertex colors, saved via the meshcolors record) ----

    /// Make sure the per-face color array exists (one entry per triangle),
    /// seeding it with `base` — call before painting.
    void EnsureFaceColors(const Color& base = {1, 1, 1, 1}) {
        if (!HasFaceColors()) triColors.assign(TriangleCount(), base);
    }

    /// Paint brush: blend the faces whose centre lies within `radius` of `center`
    /// toward color `c`, by BrushFalloff times `blend` (at most all the way).
    /// When the mesh knows its polygons (polyFace), a quad or n-gon is one face:
    /// its centre is the average of its corners and all its triangles get the same
    /// colour. Painting keeps the primitive name — a painted cube is still a Cube.
    void PaintFaces(const Vec3& center, float radius, const Color& c, float blend = 1.0f);

    /// Vary each face color's brightness by up to ±`amt` (deterministic per seed)
    /// — breaks up flat prop colors so wood/stone/foliage reads as a material
    /// instead of plastic. Keeps the primitive name (used by the prop builders).
    void MottleFaceColors(float amt, int seed = 0);

    /// Set the listed faces to exactly `c` (bucket fill on a selection).
    void FillFacesColor(const std::vector<int>& faces, const Color& c) {
        if (faces.empty()) return;
        EnsureFaceColors();
        for (int f : faces)
            if (f >= 0 && f < (int)triColors.size()) triColors[f] = c;
    }

    /// Extrude the listed edges: each gets a wall quad pushed `dist` along its
    /// adjacent face's normal — pull walls up from a floor plate's rim, extend a
    /// ribbon strip. Returns the NEW outer edges so the caller can keep extruding
    /// or move them. Winding is chosen from how the edge appears in its face, so
    /// boundary-edge walls face outward.
    std::vector<std::pair<int, int>> ExtrudeEdges(const std::vector<std::pair<int, int>>& es,
                                                  float dist);

    /// Quantize vertices to a grid of `step` (empty `verts` = whole mesh) — clean
    /// up hand-moved points, make modular kit pieces line up exactly.
    void SnapToGrid(float step, const std::vector<int>& verts = {});

    /// Split every triangle that straddles the plane `axis == coord` (0=X 1=Y
    /// 2=Z), inserting vertices on the crossing edges and keeping BOTH sides — an
    /// edge loop across the mesh. The surface stays watertight and its volume is
    /// unchanged (this only adds cuts). Face colors carry to the split pieces.
    void SplitByPlane(int axis, float coord, float eps = 1e-5f);

    /// Slice: cut the whole mesh with `count` evenly spaced planes across `axis`
    /// (0=X 1=Y 2=Z) and weld the cut vertices into rings — adds editable divisions
    /// to a wall/box/extruded shape on any topology. (This was called "Loop Cut";
    /// the real edge-ring Loop Cut is modeling::LoopCut, Ctrl+R in Edit Mesh.)
    /// Returns true when it cut. Each cut makes 3 triangles of every triangle it crosses, so before each cut the
    /// crossed triangles are counted: a result over kMaxTriangles is refused, the mesh is put back as it was and
    /// `error` says why (a guess from the triangle count alone refused big models that one cut hardly grows).
    bool SliceAxis(int axis, int count, std::string* error = nullptr) {
        if (axis < 0 || axis > 2 || count < 1 || vertices.empty()) return false;
        Vec3 lo, hi; Bounds(lo, hi);
        float a0 = (&lo.x)[axis], a1 = (&hi.x)[axis];
        if (a1 - a0 < 1e-5f) return false;
        // The most a triangle can become under `count` parallel cuts is (count + 1) squared pieces. Only a mesh
        // that could pass the budget at that rate pays for the copy and the counting.
        const bool check = WouldExceedBudget((long long)TriangleCount() * ((long long)count + 1) * ((long long)count + 1));
        Mesh before;
        if (check) before = *this;
        for (int k = 1; k <= count; ++k) {
            const float coord = a0 + (a1 - a0) * (float)k / (float)(count + 1);
            if (check) {
                long long crossed = 0;   // the same "really crosses" test as SplitByPlane
                for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
                    const float s0 = (&vertices[(std::size_t)triangles[i]].x)[axis] - coord, s1 = (&vertices[(std::size_t)triangles[i + 1]].x)[axis] - coord,
                                s2 = (&vertices[(std::size_t)triangles[i + 2]].x)[axis] - coord;
                    if (std::fmin(s0, std::fmin(s1, s2)) < -1e-5f && std::fmax(s0, std::fmax(s1, s2)) > 1e-5f) ++crossed;
                }
                if (WouldExceedBudget((long long)TriangleCount() + 2 * crossed)) {
                    *this = std::move(before);
                    if (error) *error = BudgetText();
                    return false;
                }
            }
            SplitByPlane(axis, coord);
        }
        WeldVertices();                                         // merge coincident cut verts into loops
        name = "";
        RefreshNormals();
        return true;
    }

    /// Chamfer the listed vertices: each selected corner is cut back by `amount`
    /// along every edge that meets it and the opening is capped with a flat facet —
    /// Blender's vertex bevel. Great for knocking the sharp corners off boxes.
    void BevelVertices(const std::vector<int>& sel, float amount);

    /// Displace vertices by a deterministic random offset up to `amount` — quick
    /// organic roughness (rocks, rubble, hand-made look). Empty `verts` = whole mesh.
    void JitterVertices(const std::vector<int>& verts, float amount, int seed = 0);

    /// Shear: slide the mesh along `axis` proportionally to the coordinate on
    /// `along` (about the centre) — slanted walls, italic text blocks, leaning towers.
    void Shear(int axis, int along, float amount) {
        if (axis < 0 || axis > 2 || along < 0 || along > 2 || axis == along
            || amount == 0.0f || !std::isfinite(amount) || vertices.empty()) return;   // a typed NaN or infinite value would turn every vertex into NaN
        Vec3 lo, hi; Bounds(lo, hi);
        float c = ((&lo.x)[along] + (&hi.x)[along]) * 0.5f;
        for (Vec3& v : vertices)
            (&v.x)[axis] += ((&v.x)[along] - c) * amount;
        name = "";
        RefreshNormals();
    }

private:
    /// Deterministic hash of an integer lattice point → [-1,1] (for value noise).
    static float Hash3(int x, int y, int z, int seed) {
        unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)z * 2147483647u + (unsigned)seed * 971u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return ((float)((h ^ (h >> 16)) & 0xffffu) / 65535.0f) * 2.0f - 1.0f;
    }
    /// Trilinear-interpolated value noise at `p` (smoothstep fade), range ~[-1,1].
    static float ValueNoise(const Vec3& p, int seed);
    /// Append a square-section beam between two points (used by Wireframe()).
    void AddBeam(const Vec3& p0, const Vec3& p1, float r);

    /// Choose a grid that covers [lo,hi] at ~`voxel`, capped to `maxDim` per axis
    /// (enlarging the effective cell size `outV` if needed so it always fits).
    static void GridDims(const Vec3& lo, const Vec3& hi, float voxel, int maxDim,
                         int& nx, int& ny, int& nz, float& outV);
    /// Mark every grid cell whose centre is inside `src` as solid.
    static void SampleInto(const Mesh& src, std::vector<unsigned char>& occ,
                           int nx, int ny, int nz, const Vec3& origin, float v) {
        for (int z = 0; z < nz; ++z)
            for (int y = 0; y < ny; ++y)
                for (int x = 0; x < nx; ++x) {
                    Vec3 c{origin.x + (x + 0.5f) * v, origin.y + (y + 0.5f) * v, origin.z + (z + 0.5f) * v};
                    if (src.PointInside(c)) occ[(std::size_t)(z * ny + y) * nx + x] = 1;
                }
    }
    /// Build a surface from a solid/empty grid: a quad on every face between a solid
    /// cell and an empty neighbour (or the grid edge), wound to face outward.
    static Mesh EmitOccupancy(const std::vector<unsigned char>& occ,
                              int nx, int ny, int nz, const Vec3& origin, float v);

public:
};

} // namespace okay
