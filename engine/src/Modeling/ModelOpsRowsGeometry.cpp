// ModelOpsRowsGeometry.cpp: retopology and optimizing (fewer triangles, remeshing, holes, facing) and combining two models.
// Rows of the one ModelOps table (ModelOps.hpp); ModelOps.cpp gathers them in order (ModelOpsRows.hpp).
#include "ModelOpsRows.hpp"

namespace okay::modeling::oprows {

void AddRemeshRows(std::vector<ModelOpDef>& t) {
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
}

void AddBooleanRows(std::vector<ModelOpDef>& t) {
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
}

} // namespace okay::modeling::oprows
