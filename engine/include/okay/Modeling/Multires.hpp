#pragma once
// Multiresolution: a model keeps a low base cage and a number of smooth subdivision levels above it, with the sculpted
// detail stored as an offset for every corner of the top level. The mesh (okay::Mesh) shows ONE level at a time:
//
//   - sculpt at the top level, step down to the base (level 0) and change the big shape, step back up: the detail
//     follows the new shape, because each offset is kept in the corner's own frame on the smooth surface (its facing,
//     and a direction along the surface toward a fixed neighbour), so it turns and moves with the surface under it;
//   - an edit at a middle level is spread up to the top through the same subdivision (Catmull-Clark is linear in the
//     positions, so the change at a level, subdivided, is the change it makes at the top);
//   - "apply" keeps the top level as the plain mesh and drops the stack; "delete higher" drops the levels above the
//     one shown and keeps that one as the new top.
//
// The stack is stored with the mesh (Mesh::multires, saved in scenes by MultiresToText / MultiresFromText) and is never
// changed in place: every step makes a new one. A tool that changes the corners or triangles of a mesh that has a stack
// (anything but moving corners) makes the stack stale; the next multires step says so and changes nothing, and
// "off" drops the stack keeping the mesh as it is.
//
// Written for this project from the general idea of displaced subdivision surfaces (a coarse control mesh, its
// subdivision, and per-vertex displacements in a local surface frame) and of multiresolution editing as described in
// general terms in the graphics literature (edit at any level, changes at coarse levels carry the fine detail along).
// The subdivision is our own Catmull-Clark (PolyOps). No other program's code or names were used.
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Render/Mesh.hpp"
#include <iosfwd>
#include <string>
#include <vector>

namespace okay::modeling {

struct Multires {
    PolyMesh base;               ///< the low cage, welded (one corner per point), with its picture wrap and creases
    int levels = 0;              ///< subdivision levels above the base
    int shown = 0;               ///< the level the mesh shows now (0 = the base)
    std::vector<Vec3> detail;    ///< per corner of the top level: (along, across, out) in its frame; empty = none yet
    int shownVertices = 0;       ///< the mesh's counts when it was last shown, to notice a change of shape
    int shownTriangles = 0;
};

struct MultiresReport {
    bool ok = false;
    std::string message;          ///< a plain sentence
    int levels = 0, shown = 0;
    int triangles = 0;            ///< of the mesh as it is shown now
    long long topTriangles = 0;   ///< of the top level
    double seconds = 0;
};

/// Add `count` levels on top (making the stack from the mesh when it has none; the mesh is welded into a polygon base
/// first). The new top is the old top subdivided, so sculpted detail is kept (smoothed into the finer level). The mesh
/// then shows the new top. Refused (nothing changed) above `maxTriangles` (at most Mesh::kMaxDetailTriangles).
MultiresReport MultiresAddLevels(Mesh& m, int count, long long maxTriangles = Mesh::kMaxDetailTriangles);
/// Take in any edit made to the level shown, then show `level` (0 = the base, the stack's `levels` = the top).
MultiresReport MultiresShow(Mesh& m, int level);
/// Take in edits, show the top and drop the stack: the mesh is the full-detail model, with no stack.
MultiresReport MultiresApply(Mesh& m);
/// Take in edits, then drop the levels above the one shown; the shown level becomes the top (its detail is kept).
MultiresReport MultiresDeleteHigher(Mesh& m);
/// Drop the stack and keep the mesh exactly as it is.
MultiresReport MultiresOff(Mesh& m);
/// Take in the edit made to the level shown (the steps above do this first). False with the reason when the mesh
/// no longer matches the stack (changed by a tool other than moving corners).
bool MultiresSync(Mesh& m, std::string* why = nullptr);

/// The stack as one line of text (space-separated numbers and words; no line breaks), and back.
std::string MultiresToText(const Multires& mr);
bool MultiresFromText(const std::string& text, Multires& out, std::string* error = nullptr);

} // namespace okay::modeling
