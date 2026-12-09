#pragma once
// The detail / pivot operations that appear both in the Modeling window (Edit page) and in the Mesh Renderer inspector:
// Subdivide, Subdiv + Smooth, Smooth (round), Weld, Recenter, Ground and Fit 1u. This file is their ONE home: the
// button's short label, the plain name, the tip, the stable id and the code. Both panels' buttons and the seven rows
// of the table of modeling operations (Modeling/ModelOps.hpp) read the names and tips from here and run
// ApplyShapeOp, so a button, a script and a Claude tool do the same thing and say the same words. Our own code.
#include "okay/Render/Mesh.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace okay::modeling {

enum class ShapeOp { Subdivide, SubdivSmooth, SmoothRound, Weld, Recenter, Ground, Fit1u, Count };

/// The short label on the button, which is also its ImGui id, the key the Modeling window's tool search finds it
/// by (editor/ModelingToolIndex.hpp) and the undo-history name. These are the technical words that window keeps
/// on its expert pages; the plain name is ShapeOpName and the tooltip (ShapeOpTip) starts with it.
inline const char* ShapeOpLabel(ShapeOp op) {
    switch (op) {
        case ShapeOp::Subdivide:    return "Subdivide";
        case ShapeOp::SubdivSmooth: return "Subdiv + Smooth";
        case ShapeOp::SmoothRound:  return "Smooth";
        case ShapeOp::Weld:         return "Weld";
        case ShapeOp::Recenter:     return "Recenter";
        case ShapeOp::Ground:       return "Ground";
        case ShapeOp::Fit1u:        return "Fit 1u";
        default:                    return "";
    }
}

/// The plain name of each operation: what its row in the table of modeling operations is called.
inline const char* ShapeOpName(ShapeOp op) {
    switch (op) {
        case ShapeOp::Subdivide:    return "Add detail";
        case ShapeOp::SubdivSmooth: return "Round all edges";
        case ShapeOp::SmoothRound:  return "Make round";
        case ShapeOp::Weld:         return "Join close corners";
        case ShapeOp::Recenter:     return "Centre the pivot";
        case ShapeOp::Ground:       return "Put on ground";
        case ShapeOp::Fit1u:        return "Fit to size";
        default:                    return "";
    }
}

/// The stable id of each operation: lower case, letters and '_' only. It is the id of the operation's row in the
/// table of modeling operations (Modeling/ModelOps.hpp), and never changes when a button is renamed. The ids
/// that were once made from the labels ("shape.subdiv_+_smooth", "shape.fit_1u" ...) still resolve there.
inline const char* ShapeOpId(ShapeOp op) {
    switch (op) {
        case ShapeOp::Subdivide:    return "subdivide";
        case ShapeOp::SubdivSmooth: return "subdivide_smooth";
        case ShapeOp::SmoothRound:  return "make_round";
        case ShapeOp::Weld:         return "weld";
        case ShapeOp::Recenter:     return "recenter";
        case ShapeOp::Ground:       return "ground";
        case ShapeOp::Fit1u:        return "fit_to_size";
        default:                    return "";
    }
}

/// The tip of each operation: the button's tooltip and the row's description are this one text. It starts with
/// the plain name and gives the exact term in brackets.
inline const char* ShapeOpTip(ShapeOp op) {
    switch (op) {
        case ShapeOp::Subdivide:    return "Add detail: split every face into 4 (subdivide). With faces picked, only those. The faces are numbered again afterwards.";
        case ShapeOp::SubdivSmooth: return "Round all edges: split every face into 4 and relax the result (subdivide and smooth), which rounds a blocky model. Each round makes 4 times the triangles.";
        case ShapeOp::SmoothRound:  return "Make round: split every face into 4 and push every corner onto a ball, which rounds a cube into a sphere. This is not the Smooth operation, which only relaxes the surface.";
        case ShapeOp::Weld:         return "Join close corners: merge corners that sit at the same point (weld). Cleans up imported and combined models.";
        case ShapeOp::Recenter:     return "Centre the pivot: move the model so its middle is at the pivot (the point it turns around).";
        case ShapeOp::Ground:       return "Put on ground: move the model so its lowest point is at height 0 and it is centred over the pivot.";
        case ShapeOp::Fit1u:        return "Fit to size: resize the whole model evenly so its longest side is a set length (1 unit from the button).";
        default:                    return "";
    }
}

/// The amounts of the operations that have any. The defaults are what the buttons have always used; a row of the
/// table passes its settings here.
struct ShapeAmounts {
    int rounds = 1;                 ///< Subdiv + Smooth: how many times
    float relax = 0.5f;             ///< Subdiv + Smooth: how strongly each round relaxes, 0 to 1
    float weldDistance = 1e-5f;     ///< Weld: corners nearer than this become one
    float fitSize = 1.0f;           ///< Fit: the new length of the longest side
};

/// Run one operation on `m`. `selFaces` limits Subdivide to those faces (empty = whole mesh). Returns a line for
/// the console (empty when there is nothing to say). `done` (optional) is set to false when the operation was
/// refused: the mesh is then exactly as it was and the line is the reason.
inline std::string ApplyShapeOp(Mesh& m, ShapeOp op, const std::vector<int>& selFaces = {},
                                const ShapeAmounts& amounts = ShapeAmounts(), bool* done = nullptr) {
    bool ok = true;
    std::string said;
    switch (op) {
        // A refused operation (too many triangles) leaves the mesh as it was and returns the reason.
        case ShapeOp::Subdivide:
            ok = !selFaces.empty() ? m.SubdivideFaces(selFaces, &said) : m.Subdivide(&said);
            break;
        case ShapeOp::SubdivSmooth:
            ok = m.SubdivideSmooth(amounts.rounds, amounts.relax, &said);
            if (ok) said = "Added detail and smoothed: " + std::to_string(m.TriangleCount()) + " triangles.";
            break;
        case ShapeOp::SmoothRound: {
            const Vec3 sz = m.Size();
            if (!m.Subdivide(&said) && !said.empty()) { ok = false; break; }   // not rounded without the extra detail
            m.ProjectToSphere(0.5f * std::fmax(sz.x, std::fmax(sz.y, sz.z)));
            break;
        }
        case ShapeOp::Weld: {
            // Joining over a distance as big as the model folds every face flat and leaves nothing: refused.
            Mesh before = m;
            const int faces = m.TriangleCount();
            const int joined = m.WeldVertices(amounts.weldDistance);
            if (faces > 0 && m.TriangleCount() == 0) {
                m = std::move(before);
                ok = false;
                said = "Joining corners that far apart would leave nothing of the model, so nothing was changed. Give a smaller 'distance' (How close).";
                break;
            }
            said = "Joined " + std::to_string(joined) + " corners.";
            if (m.TriangleCount() < faces) said += " " + std::to_string(faces - m.TriangleCount()) + " faces became flat and were removed.";
            break;
        }
        case ShapeOp::Recenter: m.RecenterToOrigin(); break;
        case ShapeOp::Ground:   m.GroundPivot();      break;
        case ShapeOp::Fit1u:    m.ScaleToFit(amounts.fitSize); break;
        default: break;
    }
    if (done) *done = ok;
    return said;
}

} // namespace okay::modeling
