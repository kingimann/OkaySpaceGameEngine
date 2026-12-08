#pragma once
// The GPU renderers' vertex expansion, written once. The OpenGL, Direct3D 11 and Direct3D 12 renderers draw a mesh as a
// plain triangle list of 14 floats per corner: position (3), normal (3), uv (2), colour (3), tangent (3). Each of the
// three renderers had its own copy of this loop (GLRenderer::BuildExpandedVerts, D3D11Renderer::Impl::BuildExpandedVerts
// and an inline copy in D3D12Renderer::RenderToPixels), with the same rules; this header is now the only copy. The joint
// and weight stream that GPU skinning reads beside it (8 floats per corner, the same corner order) was copied in the
// OpenGL and Direct3D 11 renderers; it is here too.
//
// Rules (unchanged from the copies): triangles with an index outside the vertex list are skipped; a mesh without normals
// is flat shaded with the face normal; a mesh without one uv per vertex gets box-projected uvs (the face normal's largest
// axis picks the plane, +0.5 centres a unit box); face colours times vertex colours; one tangent per face from the edges
// and uv deltas (the edge when the uvs are degenerate). With groupBySlot and material slots, the triangles are written
// grouped by slot (Mesh::GroupBySlot's stable order) and `slotRanges` gets {slot, first corner, corner count} per group,
// so each slot can be drawn with its own picture.
#include "okay/Render/Mesh.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace okay::expanded {

/// The uv a mesh without uvs gets at point `p` of a face whose unit normal's absolute components are ax, ay, az: the
/// face's two coordinates across its largest normal axis, plus 0.5 (a box projection; every renderer draws it so).
inline void BoxProjectedUv(const Vec3& p, float ax, float ay, float az, float& u, float& v) {
    if (ax >= ay && ax >= az)      { u = p.z + 0.5f; v = p.y + 0.5f; }
    else if (ay >= ax && ay >= az) { u = p.x + 0.5f; v = p.z + 0.5f; }
    else                           { u = p.x + 0.5f; v = p.y + 0.5f; }
}

constexpr int kFloatsPerCorner = 14;      // pos 3, normal 3, uv 2, colour 3, tangent 3
constexpr int kSkinFloatsPerCorner = 8;   // 4 joint indices (as floats), 4 weights

/// Fill `verts` with `mesh` as a triangle list (kFloatsPerCorner floats per corner). `slotRanges` is cleared, and filled
/// only when `groupBySlot` and the mesh has slots. `cornerSrc`, when given, gets the source vertex index of each corner
/// (the OpenGL renderer de-duplicates static meshes with it).
inline void ExpandCorners(const Mesh& mesh, bool groupBySlot, std::vector<float>& verts,
                       std::vector<std::array<int, 3>>& slotRanges, std::vector<int>* cornerSrc = nullptr) {
    const auto& V = mesh.vertices; const auto& T = mesh.triangles;
    const bool hasN = mesh.HasNormals();
    const bool hasUV = !mesh.uvs.empty() && mesh.uvs.size() == V.size();
    const bool faceCols = mesh.HasFaceColors();
    const bool vcols = mesh.HasVertexColors();   // per-vertex colours blend smoothly across each face
    const int nv = (int)V.size();
    verts.resize(T.size() / 3 * 3 * kFloatsPerCorner);   // written through a raw pointer, trimmed at the end
    float* out = verts.data();
    slotRanges.clear();
    if (cornerSrc) { cornerSrc->clear(); cornerSrc->reserve(T.size()); }
    std::vector<int> order;
    const bool bySlot = groupBySlot && mesh.HasSlots();
    if (bySlot) order = mesh.GroupBySlot().order;
    const std::size_t triCount = T.size() / 3;
    for (std::size_t oi = 0; oi < triCount; ++oi) {
        const std::size_t i = (bySlot ? (std::size_t)order[oi] : oi) * 3;
        if (bySlot) {
            const int slot = mesh.triSlot[i / 3];
            const int firstVert = (int)((out - verts.data()) / kFloatsPerCorner);
            if (slotRanges.empty() || slotRanges.back()[0] != slot) slotRanges.push_back({slot, firstVert, 0});
        }
        const int a = T[i], b = T[i + 1], c = T[i + 2];
        if (a < 0 || b < 0 || c < 0 || a >= nv || b >= nv || c >= nv) continue;   // skip bad triangles
        // Face normal: flat shading when the mesh has no normals, and the plane of the box-projected uvs.
        Vec3 fn = Vec3::Cross(V[b] - V[a], V[c] - V[a]);
        { const float m = fn.Magnitude(); fn = m > 1e-8f ? fn * (1.0f / m) : Vec3{0, 1, 0}; }
        const float ax = std::fabs(fn.x), ay = std::fabs(fn.y), az = std::fabs(fn.z);
        float cr = 1.0f, cg = 1.0f, cb = 1.0f;   // white = no change when there are no face colours
        if (faceCols) { const Color& fc = mesh.triColors[i / 3]; cr = fc.r; cg = fc.g; cb = fc.b; }
        const int idx[3] = {a, b, c};
        float uu[3], vv[3];
        for (int k = 0; k < 3; ++k) {
            const Vec3& p = V[idx[k]];
            if (hasUV) { uu[k] = mesh.uvs[idx[k]].x; vv[k] = mesh.uvs[idx[k]].y; }
            else BoxProjectedUv(p, ax, ay, az, uu[k], vv[k]);
        }
        // Local-space face tangent from the edges and the uv deltas (the shaders move it to world space).
        const Vec3 e1 = V[b] - V[a], e2 = V[c] - V[a];
        const float du1 = uu[1] - uu[0], dv1 = vv[1] - vv[0];
        const float du2 = uu[2] - uu[0], dv2 = vv[2] - vv[0];
        const float det = du1 * dv2 - du2 * dv1;
        Vec3 tan = std::fabs(det) > 1e-8f ? (e1 * dv2 - e2 * dv1) * (1.0f / det) : e1;
        { const float m = tan.Magnitude(); tan = m > 1e-6f ? tan * (1.0f / m) : Vec3{1, 0, 0}; }
        for (int k = 0; k < 3; ++k) {
            const Vec3& p = V[idx[k]];
            const Vec3 n = hasN ? mesh.normals[idx[k]] : fn;
            out[0] = p.x;   out[1] = p.y;   out[2] = p.z;
            out[3] = n.x;   out[4] = n.y;   out[5] = n.z;
            out[6] = uu[k]; out[7] = vv[k];
            out[8] = cr;    out[9] = cg;    out[10] = cb;
            if (vcols) { const Color& vc = mesh.vertexColors[idx[k]]; out[8] *= vc.r; out[9] *= vc.g; out[10] *= vc.b; }
            out[11] = tan.x; out[12] = tan.y; out[13] = tan.z;
            out += kFloatsPerCorner;
            if (cornerSrc) cornerSrc->push_back(idx[k]);
        }
    }
    verts.resize((std::size_t)(out - verts.data()));
    const int total = (int)(verts.size() / kFloatsPerCorner);   // close the ranges: each runs up to the next one's start
    for (std::size_t r = 0; r < slotRanges.size(); ++r)
        slotRanges[r][2] = (r + 1 < slotRanges.size() ? slotRanges[r + 1][1] : total) - slotRanges[r][1];
}

/// Append the GPU-skinning stream of `mesh` (kSkinFloatsPerCorner floats per corner) in ExpandCorners's corner order with
/// no slot grouping (skinned meshes keep their order). A joint index outside 0..paletteSize-1 would read past the bone
/// array in the shader, so it is clamped and its weight dropped.
inline void ExpandSkinCorners(const Mesh& mesh, const std::vector<std::array<int, 4>>& jointIdx,
                       const std::vector<std::array<float, 4>>& jointWt, std::size_t paletteSize, std::vector<float>& out) {
    const auto& T = mesh.triangles;
    const int nv = (int)mesh.vertices.size();
    const int maxJ = (int)paletteSize - 1;
    for (std::size_t i = 0; i + 2 < T.size(); i += 3) {
        const int idx[3] = {T[i], T[i + 1], T[i + 2]};
        if (idx[0] < 0 || idx[1] < 0 || idx[2] < 0 || idx[0] >= nv || idx[1] >= nv || idx[2] >= nv) continue;
        for (int k = 0; k < 3; ++k) {
            const auto& ji = jointIdx[idx[k]]; const auto& jw = jointWt[idx[k]];
            for (int q = 0; q < 4; ++q) out.push_back((float)(ji[q] < 0 ? 0 : ji[q] > maxJ ? maxJ : ji[q]));
            for (int q = 0; q < 4; ++q) out.push_back(ji[q] < 0 || ji[q] > maxJ ? 0.0f : jw[q]);
        }
    }
}

} // namespace okay::expanded
