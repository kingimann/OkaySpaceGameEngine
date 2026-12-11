// ModelOpsRowsMesh.cpp: the rows that edit faces, corners and edges, the whole model, copies, and detail and clean-up.
// Rows of the one ModelOps table (ModelOps.hpp); ModelOps.cpp gathers them in order (ModelOpsRows.hpp).
#include "ModelOpsRows.hpp"

namespace okay::modeling::oprows {

void AddFaceRows(std::vector<ModelOpDef>& t) {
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
}

void AddCopyRows(std::vector<ModelOpDef>& t) {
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
}

void AddCleanupRows(std::vector<ModelOpDef>& t) {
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
}

} // namespace okay::modeling::oprows
