#pragma once
// ModelingEasyOps: what each beginner tool of ModelingEasy.hpp does to a Mesh, using the engine's existing operations
// (Stretch, Smooth, Solidify, ExtrudeFaces, InsetFaces, DeleteFaces, BevelVertices, Repair ...). No second copy of any
// algorithm: this is only the mapping from a plain tool id to a row of the engine's table of modeling operations
// (okay/Modeling/ModelOps.hpp) with the Easy view's own default amounts, so it can be tested without a window.
// Tools that need the editor (add a shape, set the gizmo, collision, save) are not here; the window runs them.
#include "ModelingEasy.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Render/Mesh.hpp"
#include <set>
#include <string>
#include <vector>

namespace oked::easymodel {

struct ToolArgs {
    std::vector<int> faces;    // picked triangle numbers (face mode)
    std::vector<int> corners;  // picked vertex numbers (corner mode)
    float strength = 0.5f;     // the one slider of "Smooth it" and "Round it", 0.1 to 1
    float r = 0.8f, g = 0.3f, b = 0.3f;   // paint colour
};
struct ToolResult { bool handled = false; bool ok = false; std::string message; };

inline float ClampStrength(float s) { return !(s == s) ? 0.5f : (s < 0.1f ? 0.1f : (s > 1.0f ? 1.0f : s)); }

/// The Easy tool `id` as a row of the engine's table of modeling operations (okay/Modeling/ModelOps.hpp), with the
/// amounts the Easy buttons have always used: push out 0.3, hollow 0.1 thick, a hole with a 0.3 frame share, one
/// cut across the height, copy to the other side across X. `row` is empty for an id that is not a table row here.
/// Names: an Easy tool that simply is the row carries the row's name ("Push out", "Make hole", "Add detail" ...). Six are a
/// row with fixed amounts under a beginner's own name (Squash = Stretch made shorter, Smooth it, Cut in half = one Slice,
/// Round picked corners, Paint faces / Paint all = Colour faces); tests/test_modeling_easy_ops.cpp holds that list.
struct EasyRow { std::string row; okay::modeling::ModelOpArgs amounts; bool faces = false, corners = false; };
inline EasyRow EasyRowFor(const std::string& id, const ToolArgs& a) {
    EasyRow e;
    const float s = ClampStrength(a.strength);
    if (id == "squash")             { e.row = "stretch"; e.amounts.Set("axis", "y").Set("factor", (double)(1.0f - 0.5f * s)); }
    else if (id == "smooth")        { e.row = "smooth"; e.amounts.Set("amount", (double)s); }
    else if (id == "mirror")        { e.row = "mirror"; e.amounts.Set("axis", "x"); }
    else if (id == "cut.half")      { e.row = "slice"; e.amounts.Set("axis", "y").Set("count", 1); }
    else if (id == "detail.add")    { e.row = "subdivide"; }
    else if (id == "round.it")      { e.row = "subdivide_smooth"; e.amounts.Set("rounds", 1).Set("amount", (double)(0.25f + 0.5f * s)); }
    else if (id == "hollow")        { e.row = "hollow"; e.amounts.Set("thickness", 0.1); }
    else if (id == "push.out")      { e.row = "push_out"; e.amounts.Set("distance", 0.3); e.faces = true; }
    else if (id == "make.hole")     { e.row = "make_hole"; e.amounts.Set("border", 0.3); e.faces = true; }
    else if (id == "delete.faces")  { e.row = "delete_faces"; e.faces = true; }
    else if (id == "round.corners") { e.row = "bevel_corners"; e.amounts.Set("width", (double)(0.05f + 0.25f * s)); e.corners = true; }
    else if (id == "paint.all" || id == "paint.faces") {
        e.row = "face_colour"; e.faces = id == "paint.faces";
        auto unit = [](float v) { return (double)(!(v == v) ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v))); };
        e.amounts.Set("red", unit(a.r)).Set("green", unit(a.g)).Set("blue", unit(a.b));
    }
    else if (id == "on.ground")     { e.row = "ground"; }
    return e;
}

/// EasyRowFor with the caller's `amounts` (may be null) laid over the Easy defaults: a setting the caller gives replaces
/// the Easy default for that setting, every other setting keeps it. RunMeshTool and the model.apply command both use it.
inline EasyRow EasyRowWith(const std::string& id, const ToolArgs& a, const okay::modeling::ModelOpArgs* amounts) {
    EasyRow e = EasyRowFor(id, a);
    if (e.row.empty() || !amounts) return e;
    auto given = [&](const std::string& setting) {
        for (const auto& kv : amounts->numbers) if (kv.first == setting) return true;
        for (const auto& kv : amounts->words) if (kv.first == setting) return true;
        return false;
    };
    okay::modeling::ModelOpArgs all;
    for (const auto& kv : e.amounts.numbers) if (!given(kv.first)) all.numbers.push_back(kv);
    for (const auto& kv : e.amounts.words) if (!given(kv.first)) all.words.push_back(kv);
    all.numbers.insert(all.numbers.end(), amounts->numbers.begin(), amounts->numbers.end());
    all.words.insert(all.words.end(), amounts->words.begin(), amounts->words.end());
    all.other = amounts->other;
    e.amounts = all;
    return e;
}

/// Run a mesh-only tool. `handled` is false for ids that belong to the window (adding shapes, move / turn / bigger, collision, save).
/// Every tool but "fix.problems" is a row of the engine's table and runs through okay::modeling::RunModelOp, so the window,
/// scripts and the Claude tools all run the same function. `amounts` (optional) replaces the Easy defaults setting by
/// setting: with {distance = 2} in `amounts`, "push.out" pushes out by 2 units instead of 0.3. A setting the row does
/// not have, or a value outside its range, is refused with a message that names it (the mesh stays as it was).
inline ToolResult RunMeshTool(okay::Mesh& m, const std::string& id, const ToolArgs& a, const okay::modeling::ModelOpArgs* amounts = nullptr) {
    ToolResult r; r.handled = true; r.ok = true;
    const int tris = m.TriangleCount();
    auto validFaces = [&] { for (int f : a.faces) if (f < 0 || f >= tris) return false; return !a.faces.empty(); };
    if (id == "fix.problems") {
        // Kept here: its message is the window's own wording (FixReport), built from numbers the table does not return.
        const auto before = m.Topology();
        const auto rep = m.Repair();
        r.message = FixReport(before.boundaryEdges, rep.openEdgesAfter, rep.mergedVerts);
        r.ok = rep.ClosedAfter();
        return r;
    }
    EasyRow e = EasyRowWith(id, a, amounts);
    if (e.row.empty()) { r.handled = false; return r; }
    if (e.faces && !validFaces()) { r.ok = false; r.message = "Select at least one face first."; return r; }
    if (e.corners && a.corners.empty()) { r.ok = false; r.message = "Select at least one corner first."; return r; }
    okay::modeling::ModelOpSelection picked;
    if (e.faces || (id == "detail.add" && validFaces())) picked.faces = a.faces;   // "Add detail": the picked faces, or the whole model
    if (e.corners) picked.corners = a.corners;
    const okay::modeling::ModelOpResult done = okay::modeling::RunModelOp(m, e.row, e.amounts, picked);
    r.ok = done.ok;
    if (!done.ok) r.message = done.message;   // a finished tool stays quiet, as before
    return r;
}

/// The pick tools ("Pick whole part", "Pick similar"): they change what is picked, never the mesh.
struct PickResult { bool handled = false, ok = false; std::vector<int> faces, corners; std::string message; };
inline PickResult RunPickTool(const okay::Mesh& m, const std::string& id, const ToolArgs& a) {
    PickResult r;
    if (id != "select.part" && id != "select.similar") return r;
    r.handled = true;
    const int tris = m.TriangleCount();
    const int nv = (int)m.vertices.size();
    if (id == "select.part") {
        int seed = -1;
        if (!a.faces.empty() && a.faces[0] >= 0 && a.faces[0] < tris) seed = m.triangles[(std::size_t)a.faces[0] * 3];
        else if (!a.corners.empty()) seed = a.corners[0];
        if (seed < 0 || seed >= nv) { r.message = "Pick something first."; return r; }
        const std::vector<int> link = m.LinkedVertices(seed);
        const std::set<int> in(link.begin(), link.end());
        if (!a.faces.empty()) {
            for (int t = 0; t < tris; ++t)
                if (in.count(m.triangles[(std::size_t)t * 3]) && in.count(m.triangles[(std::size_t)t * 3 + 1]) && in.count(m.triangles[(std::size_t)t * 3 + 2])) r.faces.push_back(t);
        } else r.corners = link;
        r.ok = true;
    } else {
        if (a.faces.empty()) { r.message = "Select at least one face first."; return r; }
        for (int f : a.faces) if (f < 0 || f >= tris) { r.message = "Select at least one face first."; return r; }
        r.faces = okay::modeling::SelectSimilar(m, a.faces, okay::modeling::SimilarKind::Normal, 5.0f);
        r.ok = true;
    }
    return r;
}

/// Tools whose result depends on the "How much" slider (they can be previewed while it is dragged).
inline bool UsesStrength(const std::string& id) { return id == "squash" || id == "smooth" || id == "round.it" || id == "round.corners"; }

/// Live preview for the "How much" slider. While the slider moves, the tool is run on a copy of the model as it was when the drag
/// started (so the preview never piles up); when the slider is let go, End() puts the model back exactly and the caller runs the tool
/// once for real (one undo step). Cost while dragging: one copy of the mesh plus one run of the tool per moved frame, nothing when idle.
struct StrengthPreview {
    bool active = false;
    okay::Mesh before;
    void Update(okay::Mesh& m, const std::string& id, const ToolArgs& a) {
        if (!active) { before = m; active = true; }
        m = before;
        RunMeshTool(m, id, a);
    }
    /// True when a preview was on screen (the mesh is back to what it was).
    bool End(okay::Mesh& m) { if (!active) return false; m = before; before = okay::Mesh(); active = false; return true; }
};

} // namespace oked::easymodel
