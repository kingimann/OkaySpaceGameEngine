#pragma once
// Non-destructive mesh modifiers. A stack of these turns an object's base mesh
// (MeshRenderer::mesh, which every editing tool works on) into the mesh that is
// drawn and collided with (MeshRenderer::modifiedMesh). Change a setting, toggle
// a modifier or edit the base, and the result is rebuilt; Apply bakes one into
// the base for good. The MeshModifiers component runs the stack.
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Render/Mesh.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay {

class Scene;
class GameObject;

struct MeshModifier {
    // Append-only: the number is what scenes store.
    enum class Type { Mirror, Array, Subdivision, Solidify, Bevel, Boolean, Decimate, Displace, CurveArray,
                      Weld, Smooth, Shrinkwrap, Lattice, WeightedNormals, UVProject, Triangulate, EdgeSplit, Count };
    Type type = Type::Mirror;
    bool enabled = true;
    bool showInEditMode = true;   ///< off = hidden while the object is in mesh edit mode

    // Mirror: reflect across the object's own axis planes; a mesh crossing a
    // plane is cut there first (the + side is kept) so the halves never overlap.
    bool mirrorX = true, mirrorY = false, mirrorZ = false;
    bool mirrorMerge = true;      ///< weld vertices on the mirror plane (no seam)
    // Array: `count` copies, each shifted by `offset` — times the mesh's size
    // when `relative` (1.1 = a 10% gap), else in units.
    int   count = 3;
    bool  relative = true;
    Vec3  offset{1.1f, 0.0f, 0.0f};
    // Subdivision surface (Catmull-Clark).
    int   levels = 1;
    bool  smoothShading = true;
    // Solidify: give a surface thickness.
    float thickness = 0.1f;
    // Bevel: round every edge sharper than `angle` degrees.
    float width = 0.05f;
    int   segments = 2;
    float angle = 30.0f;
    bool  useBevelWeights = false;   ///< bevel only the edges with a bevel weight (width x weight) instead of every sharp edge
    // Boolean against another object's mesh (by name), voxel based.
    std::string target;
    int   boolOp = 1;             ///< 0 union, 1 subtract, 2 intersect
    float voxel = 0.04f;
    // Decimate: merge vertices within cells of this size.
    float cellSize = 0.1f;
    // Displace: roughen along the normals with value noise.
    float strength = 0.08f;
    float frequency = 3.0f;
    int   seed = 1;

    // Curve Array: `count` copies placed evenly (by length) along the polyline `path`, in the
    // object's local space. `align` turns each copy so the mesh's +X axis follows the path.
    std::vector<Vec3> path;
    bool  align = true;

    // Weld: join corners closer than `distance`. Shrinkwrap: stand `distance` off the target's surface.
    float distance = 0.0001f;
    // Smooth: `iterations` passes moving each corner `factor` of the way to its neighbours' middle. Shrinkwrap: how far
    // toward the target (1 = onto it). Lattice: how much of the cage's offsets. Weighted Normals: how much bigger faces
    // count (the area to this power). UV Project: how many times the picture repeats.
    int   iterations = 5;
    float factor = 0.5f;
    // UV Project: 0 box (six sides), 1 flat along the axis in `levels` (0 x, 1 y, 2 z), 2 tube, 3 ball.
    int   mode = 0;
    // Smooth, Shrinkwrap, Lattice: only the corners of faces in these named parts (Mesh::triPart; "seat,leg"); empty = all.
    std::string parts;
    // Lattice: `path` holds the eight corner offsets of a cage round the mesh's box, corner k at x = k & 1, y = k & 2,
    // z = k & 4 (0 = the low side); every corner moves by the blend of the eight (trilinear).

    static const char* TypeName(Type t);
    static MeshModifier Make(Type t);   ///< sensible settings for a new modifier
};

/// True when two stacks have the same modifiers with the same settings.
bool SameModifiers(const std::vector<MeshModifier>& a, const std::vector<MeshModifier>& b);

/// What a modifier may need besides the mesh.
struct ModifierContext {
    const Scene* scene = nullptr;         ///< for Boolean targets
    const GameObject* owner = nullptr;    ///< the object being modified
    bool editMode = false;                ///< skip modifiers with showInEditMode off
};

/// Run one modifier on `in`. False (with the reason in `error`) leaves `out` = `in`.
bool ApplyModifier(const Mesh& in, const MeshModifier& mod, const ModifierContext& ctx,
                   Mesh& out, std::string* error = nullptr);
/// Run every enabled modifier in order. `errors` gets one entry per modifier
/// ("" = fine). The result is `base` when nothing is enabled.
/// `costMs`, if given, gets one entry per modifier: how long it took (0 for a disabled or skipped one).
Mesh EvaluateModifiers(const Mesh& base, const std::vector<MeshModifier>& stack, const ModifierContext& ctx,
                       std::vector<std::string>* errors = nullptr, std::vector<float>* costMs = nullptr);

/// `count` points spaced evenly by length along the polyline (a lone point stays put), each with the
/// unit direction of the path there. Fewer than two path points give the origin and +X.
void SamplePath(const std::vector<Vec3>& path, int count, std::vector<Vec3>& pos, std::vector<Vec3>& dir);
/// A fingerprint of everything that decides a stack's result: the base mesh, the
/// settings, and each Boolean target's mesh and placement relative to the owner.
std::uint64_t ModifierInputHash(const Mesh& base, const std::vector<MeshModifier>& stack, const ModifierContext& ctx);

} // namespace okay
