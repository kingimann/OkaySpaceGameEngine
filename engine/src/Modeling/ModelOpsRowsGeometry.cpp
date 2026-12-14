// ModelOpsRowsGeometry.cpp: retopology and optimizing (fewer triangles, remeshing, holes, facing) and combining two models.
// Rows of the one ModelOps table (ModelOps.hpp); ModelOps.cpp gathers them in order (ModelOpsRows.hpp).
#include "ModelOpsRows.hpp"
#include "okay/Modeling/Boolean.hpp"
#include "okay/Modeling/Volume.hpp"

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
        ModelOpDef d = Row("voxel_remesh", "Rebuild from a volume", "Rebuild the whole surface from the model's volume on a grid of one cell size: closes holes and joins overlapping parts into one closed shell. sharp keeps flat sides, edges and corners sharp (dual contouring); smooth rounds them; blocks gives the old blocky look. Picture wrap, slots and colours are not kept.", N::Nothing,
            {Len("size", "Cell size", "The size of the grid's cells, in units (at most 256 a side, or 64 for blocks; a big model gets bigger cells and the result says the size used).", 0.001, 100, 0.05, 0.02),
             Pick(U::Choice, "mode", "Surface", "sharp: flat sides and sharp edges stay sharp. smooth: a rounded surface. blocks: cubes, as the old rebuild.", {"sharp", "smooth", "blocks"}, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                Mesh out;
                if (c.Int("mode") == 2) out = Mesh::VoxelRemesh(m, c.F("size"), 64);
                else {
                    VolumeOptions o;
                    o.cell = c.F("size");
                    o.maxCells = 256;
                    o.sharp = c.Int("mode") == 0;
                    VolumeReport rep;
                    out = RemeshByVolume(m, o, &rep);
                    if (!out.triangles.empty()) msg = "Rebuilt from cells " + Num(rep.cell) + " wide: " + std::to_string(out.TriangleCount()) + " triangles.";
                }
                if (out.triangles.empty()) { msg = "The model has no inside to rebuild (it may be open or flat)."; return false; }
                CarryHiddenFaces(out, m);
                m = std::move(out);
                return true;
            });
        d.dropsSurfaceData = true;
        t.push_back(std::move(d));
    }
    {
        ModelOpDef d = Row("offset", "Grow or shrink", "Move the whole surface out (a positive distance) or in (negative) by the same distance everywhere, rebuilt as one closed surface from the model's volume: corners round off when growing and stay sharp when shrinking; parts that pass into each other join. Picture wrap, slots and colours are not kept.", N::Nothing,
            {Len("distance", "Distance", "How far the surface moves, in units: + grows, - shrinks.", -100, 100, 0.02, 0.02),
             Len("detail", "Cell size", "The grid's cell size, in units (0 = a third of the distance, at least 1/200 of the model).", 0, 100, 0),
             Pick(U::Choice, "mode", "Surface", "sharp: flat sides and edges stay sharp where they can. smooth: rounded.", {"sharp", "smooth"}, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                const float dist = c.F("distance");
                if (dist == 0) { msg = "A distance of 0 changes nothing."; return false; }
                Vec3 lo, hi;
                m.Bounds(lo, hi);
                const Vec3 ext = hi - lo;
                const float longest = std::max(ext.x, std::max(ext.y, ext.z)) + 2 * std::max(0.0f, dist);
                VolumeOptions o;
                o.cell = c.F("detail") > 0 ? c.F("detail") : std::max(std::fabs(dist) / 3.0f, longest / 200.0f);
                o.maxCells = 256;
                o.sharp = c.Int("mode") == 0;
                VolumeReport rep;
                Mesh out = OffsetMesh(m, dist, o, &rep);
                if (out.triangles.empty()) { msg = dist < 0 ? "Nothing is left: the model is thinner than twice that distance everywhere." : "The model has no inside to grow (it may be open or flat)."; return false; }
                CarryHiddenFaces(out, m);
                m = std::move(out);
                msg = std::string(dist > 0 ? "Grown" : "Shrunk") + " by " + Num(std::fabs(dist)) + " units (cells " + Num(rep.cell) + " wide): " + std::to_string(m.TriangleCount()) + " triangles.";
                return true;
            });
        d.dropsSurfaceData = true;
        t.push_back(std::move(d));
    }
    t.push_back(Row("hollow_solid", "Hollow out a solid", "Make a closed solid hollow: the outside stays exactly as it is and an inner wall is made at the given thickness inside it (where the solid is thinner than two walls it stays solid), with optional drain holes through the bottom (for printing). Not the same as Make hollow (hollow), which gives a thin surface a thickness.", N::Nothing,
        {Len("thickness", "Wall", "The wall's thickness, in units.", 0.0001, 100, 0.02, 0.05),
         Val(U::Count, "holes", "Drain holes", "0, 1 or 2 holes through the bottom into the hollow.", 0, 2, 0),
         Len("hole_radius", "Hole radius", "The drain holes' radius (0 = the wall's thickness).", 0, 100, 0),
         Len("detail", "Cell size", "The inner wall's grid cell size (0 = a third of the wall, at least 1/256 of the model).", 0, 100, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            HollowOptions o;
            o.thickness = c.F("thickness");
            o.drainHoles = c.Int("holes");
            o.drainRadius = c.F("hole_radius");
            o.cell = c.F("detail");
            HollowReport rep;
            Mesh out = HollowSolid(m, o, &rep);
            if (!rep.ok) { msg = rep.note; return false; }
            CarryHiddenFaces(out, m);
            m = std::move(out);
            msg = "Hollowed: the wall is " + Num(rep.meanWall) + " units on average (thinnest " + Num(rep.minWall) + "); " + Num(rep.innerVolume) + " of " + Num(rep.outerVolume) +
                  " cubic units are now empty" + (o.drainHoles ? ", " + std::to_string(rep.drainHoles) + " drain holes." : ".");
            return true;
        }));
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
        ModelOpDef d = Row("boolean", "Combine two models", "Join a second model on, cut it away, or keep only where the two overlap. The faces are cut along the exact lines where the two models cross (exact tests, so touching and flush faces are handled): flat faces stay flat, and picture wrap, slots, face colours and parts are kept. The result is closed when both models were closed.", N::Nothing,
            {Pick(U::Choice, "operation", "What to do", "Join adds the second model, Cut removes it from this one, Overlap keeps only the shared part.", {"join", "cut", "overlap"}, 0),
             Pick(U::Choice, "keep", "Keep", "all: keep picture wrap (UVs), slots, colours and parts on the cut faces. shape: only the shape.", {"all", "shape"}, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                const Mesh::BoolOp ops[] = {Mesh::BoolOp::Union, Mesh::BoolOp::Difference, Mesh::BoolOp::Intersect};
                BooleanOptions opt;
                opt.keepSurface = c.Int("keep") == 0;
                BooleanReport rep;
                Mesh out = BooleanMeshes(m, *c.other, ops[c.Int("operation")], opt, &rep);
                if (out.triangles.empty()) { msg = "Nothing would be left of the model."; return false; }
                CarryHiddenFaces(out, m);
                m = std::move(out);
                msg = rep.crossingPairs == 0 ? std::string("The two models do not cross; ") : std::to_string(rep.cutFaces) + " faces were cut along " + std::to_string(rep.crossingPairs) + " crossing face pairs; ";
                msg += rep.closed ? "the result is closed." : rep.inputsClosed ? "the result has open edges." : "the result is open (an input was open).";
                if (!rep.note.empty()) msg += " " + rep.note;
                return true;
            });
        d.needsOther = true;
        t.push_back(std::move(d));
    }
}

} // namespace okay::modeling::oprows
