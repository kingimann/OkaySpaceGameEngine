// ModelOpsRowsSculpt.cpp: the high-detail rows: smooth subdivision, creases, sculpting, detail levels, panel lines, cutting, bumps.
// Rows of the one ModelOps table (ModelOps.hpp); ModelOps.cpp gathers them in order (ModelOpsRows.hpp).
#include "ModelOpsRows.hpp"

namespace okay::modeling::oprows {

void AddSculptRows(std::vector<ModelOpDef>& t) {
    // ---- Surface: subdivision surface, sculpting, cutting ----
    {
        ModelOpDef d = Row("subdivide_surface", "Smooth subdivision", "Split every face into four-sided faces and round the surface (Catmull-Clark subdivision), toward a high-detail model for sculpting. Creased edges (the crease operation) stay sharp; picture wrap is kept.", N::Nothing,
            {Val(U::Count, "levels", "Levels", "Each level makes about four times the faces. Up to 4,000,000 triangles (the high-detail budget).", 1, 6, 1),
             Val(U::Degrees, "hard_angle", "Keep hard edges", "Above 0: every edge whose faces meet more sharply than this many degrees is creased first, so a hard-surface block keeps its edges. 0 = off.", 0, 180, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                const auto t0 = std::chrono::steady_clock::now();
                if (c.Num("hard_angle") > 0) CreaseByAngle(m, c.F("hard_angle"), 1.0f);
                PolyMesh pm = PolyMesh::FromMesh(m);
                long long faces = 0;
                if (!CatmullClarkFits(pm, c.Int("levels"), &faces, Mesh::kMaxDetailTriangles)) {
                    msg = "That many levels would make " + std::to_string(faces * 2) + " triangles, over the high-detail budget of " + std::to_string(Mesh::kMaxDetailTriangles) + ". Use fewer levels.";
                    return false;
                }
                PolyMesh out = CatmullClark(pm, c.Int("levels"), Mesh::kMaxDetailTriangles);
                FinishWelded(m, out);
                msg = "Subdivided to " + std::to_string(m.TriangleCount()) + " triangles in " + Num(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()) + " seconds" +
                      (m.TriangleCount() > Mesh::kMaxTriangles ? " (above the game budget: bring it back down with retopology or simplify before use)." : ".");
                return true;
            });
        d.highDetail = true;
        t.push_back(std::move(d));
    }
    t.push_back(Uses(Row("crease", "Crease edges", "Mark edges to stay sharp through smooth subdivision (edge crease): every edge whose faces meet more sharply than an angle (30 degrees unless told), or with angle 0 the picked edges. Weight 1 stays sharp at every level; lower softens it; 0 clears.", N::Nothing,
        {Val(U::Fraction, "weight", "Weight", "0 clears, 1 = fully sharp at every level. In between it is sharp for about weight x 10 levels, the last one part way (DeRose's sharpness s = 10 x weight).", 0, 1, 1),
         Val(U::Degrees, "angle", "Sharper than", "Above 0: every edge whose two faces meet more sharply than this many degrees (the hard edges; nothing needs picking). 0: the picked edges only.", 0, 180, 30)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            const float w = c.F("weight");
            int n = 0;
            if (c.Num("angle") > 0) n = CreaseByAngle(m, c.F("angle"), w);
            else {
                if (c.picked.edges.empty()) { msg = "With angle 0, pick the edges to crease (or give an angle above 0)."; return false; }
                for (const auto& e : c.picked.edges) { m.SetCrease(e.first, e.second, w * 10.0f); ++n; }
            }
            msg = std::to_string(n) + (n == 1 ? " edge " : " edges ") + (w > 0 ? "creased (weight " + Num(w) + ")." : "cleared.");
            return true;
        }), N::Edges));
    {
        ModelOpDef d = Row("sculpt", "Sculpt", "A brush stroke: at one point, or along a line from the centre to an end point with dabs every 'spacing' radii. Brushes: grab, inflate, smooth, flatten, pinch, draw, clay, crease, layer, mask. Corners within the radius move, the ones in the middle most (the falloff curve); masked corners are held. 'detail' adds triangles under the brush (dynamic detail).", N::Nothing,
            {Pick(U::Choice, "mode", "Brush", "grab: push along X/Y/Z dir. inflate: swell out along each corner's facing (minus: shrink). smooth: even out bumps. flatten: press onto the plane under the brush. pinch: draw toward the middle. draw: push out along the facing of the area (minus: dig). clay: build up to a plane 'strength' units above. crease: cut a groove. layer: raise to a fixed height. mask: hold corners (minus frees them).",
                  {"grab", "inflate", "smooth", "flatten", "pinch", "draw", "clay", "crease", "layer", "mask"}, 1),
             Len("centre_x", "Centre X", "Where the brush is (the stroke's start), in the model's own units.", -100000, 100000, 0),
             Len("centre_y", "Centre Y", "Where the brush is (the stroke's start), in the model's own units.", -100000, 100000, 0.5),
             Len("centre_z", "Centre Z", "Where the brush is (the stroke's start), in the model's own units.", -100000, 100000, 0),
             Len("radius", "Radius", "How far the brush reaches, in units.", 0.0001, 100000, 0.75, 0.3),
             Val(U::Factor, "strength", "Strength", "Per dab. grab, inflate, draw, crease, clay, layer: units. smooth, flatten, pinch: how much of the way, 0 to 1. mask: how much to hold (minus frees).", -100, 100, 0.1),
             Len("dir_x", "Grab X", "grab only: the push direction.", -1, 1, 0),
             Len("dir_y", "Grab Y", "grab only: the push direction.", -1, 1, 1),
             Len("dir_z", "Grab Z", "grab only: the push direction.", -1, 1, 0),
             Pick(U::Choice, "mirror", "Mirror", "on: the same stroke on the other side of the mirror plane too, so a symmetric model stays symmetric.", {"off", "on"}, 0),
             Pick(U::Choice, "stroke", "Stroke", "point: one dab at the centre. line: dabs from the centre to the end point.", {"point", "line"}, 0),
             Len("end_x", "End X", "line only: where the stroke ends.", -100000, 100000, 0),
             Len("end_y", "End Y", "line only: where the stroke ends.", -100000, 100000, 0.5),
             Len("end_z", "End Z", "line only: where the stroke ends.", -100000, 100000, 0),
             Val(U::Factor, "spacing", "Spacing", "line only: the distance between dabs, as a share of the radius.", 0.01, 4, 0.25),
             Pick(U::Choice, "falloff", "Falloff", "How the brush fades from the middle to the radius: smooth, linear, sharp (a point), root (broad), sphere (a dome), constant (even).", {"smooth", "linear", "sharp", "root", "sphere", "constant"}, 0),
             Axis("The mirror plane goes across this direction (x: the plane x = 0).", 0),
             Len("detail", "Dynamic detail", "Above 0: before each dab the edges under the brush longer than this are split and much shorter ones joined (dynamic topology), so detail goes where you sculpt. The model is welded first, so its picture wrap is not kept. 0 = off.", 0, 1000, 0),
             Pick(U::Choice, "use_mask", "Use the mask", "on: masked corners are held. off: the mask is ignored.", {"on", "off"}, 0),
             Pick(U::Choice, "snap", "Onto the surface", "Put the centre and the end on the surface first, so points given roughly land where they were meant to: nearest (the nearest corner), along_x / along_y / along_z (straight along that direction, the hit nearest the point: along_z puts a point in front of a face on the face behind it), toward_axis (along the line to the up axis: a ring round a trunk lands on the bark).", {"off", "nearest", "along_x", "along_y", "along_z", "toward_axis"}, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                SculptStrokeOptions o;
                o.snap = (SculptSnap)c.Int("snap");
                o.brush = (SculptBrushKind)c.Int("mode");
                o.falloff = (SculptFalloff)c.Int("falloff");
                o.radius = c.F("radius"); o.strength = c.F("strength");
                o.dir = Vec3{c.F("dir_x"), c.F("dir_y"), c.F("dir_z")};
                o.spacing = c.F("spacing");
                o.symmetryAxis = c.Int("mirror") == 1 ? c.Int("axis") : -1;
                o.detail = c.F("detail");
                o.useMask = c.Int("use_mask") == 0;
                std::vector<Vec3> path{Vec3{c.F("centre_x"), c.F("centre_y"), c.F("centre_z")}};
                if (c.Int("stroke") == 1) path.push_back(Vec3{c.F("end_x"), c.F("end_y"), c.F("end_z")});
                const SculptStrokeReport r = SculptStroke(m, path, o);
                msg = r.message + (r.ok ? " (" + Num(r.totalSeconds) + " seconds)" : std::string());
                return r.ok;
            });
        d.highDetail = true;
        t.push_back(std::move(d));
    }
    t.push_back(Row("sculpt_mask", "Sculpt mask", "Set the mask the sculpt brushes respect: clear it, invert it, or hold every corner facing a direction (within an angle).", N::Nothing,
        {Pick(U::Choice, "action", "What", "clear: nothing held. invert: held becomes free and free held. facing: hold the corners that face the direction.", {"clear", "invert", "facing"}, 0),
         Len("dir_x", "Facing X", "facing only: the direction.", -1, 1, 0),
         Len("dir_y", "Facing Y", "facing only: the direction.", -1, 1, 1),
         Len("dir_z", "Facing Z", "facing only: the direction.", -1, 1, 0),
         Val(U::Degrees, "within", "Within", "facing only: how far from the direction a corner may face, in degrees.", 0, 180, 45)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            int held = 0;
            if (c.Int("action") == 0) held = SculptMaskClear(m);
            else if (c.Int("action") == 1) held = SculptMaskInvert(m);
            else {
                const Vec3 d{c.F("dir_x"), c.F("dir_y"), c.F("dir_z")};
                if (!(d.SqrMagnitude() > 1e-12f)) { msg = "The facing direction is (0, 0, 0)."; return false; }
                held = SculptMaskByFacing(m, d, c.F("within"));
            }
            msg = std::to_string(held) + " corners are held by the mask.";
            return true;
        }));
    {
        ModelOpDef d = Row("multires", "Detail levels", "Keep a low base and smooth levels above it with sculpted detail (multiresolution): add levels, show a level (sculpt at the top, change the big shape at the base, and the detail follows), apply the top as the model, delete the levels above the one shown, or turn it off.", N::Nothing,
            {Pick(U::Choice, "action", "What", "add: add levels on top and show the top. show: show one level (0 = the base). apply: keep the top as the model and drop the levels. delete_higher: drop the levels above the one shown. off: drop the levels, keep the model as shown.", {"add", "show", "apply", "delete_higher", "off"}, 0),
             Val(U::Count, "levels", "Levels to add", "add only: how many levels (each about four times the faces).", 1, 8, 1),
             Val(U::Count, "level", "Level", "show only: the level to show (0 = the base).", 0, 12, 0)},
            [](Mesh& m, const ModelOpCall& c, std::string& msg) {
                MultiresReport r;
                switch (c.Int("action")) {
                    case 0: r = MultiresAddLevels(m, c.Int("levels")); break;
                    case 1: r = MultiresShow(m, c.Int("level")); break;
                    case 2: r = MultiresApply(m); break;
                    case 3: r = MultiresDeleteHigher(m); break;
                    default: r = MultiresOff(m); break;
                }
                msg = r.message + (r.ok && r.seconds > 0.05 ? " (" + Num(r.seconds) + " seconds)" : std::string());
                return r.ok;
            });
        d.highDetail = true;
        t.push_back(std::move(d));
    }
    t.push_back(Row("panel_line", "Panel line", "Press a groove into the surface where it crosses a flat plane (a panel line for hard-surface detail, such as a seam around a hull). Subdivide first so there are corners to hold it.", N::Nothing,
        {Axis("The plane goes across this direction.", 1),
         Len("position", "Where", "Where the plane sits along that direction, in the model's own units.", -100000, 100000, 0),
         Len("depth", "Depth", "How deep the groove is, in units (minus raises a ridge).", -1000, 1000, 0.01, 0.01),
         Len("width", "Width", "Half the width of the groove, in units.", 0.0001, 1000, 0.02, 0.02)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            const int n = SculptPanelLine(m, c.Int("axis"), c.F("position"), c.F("depth"), c.F("width"));
            if (n == 0) { msg = "No corner of the model is that close to the plane, so nothing moved. Move the plane onto the model, widen the groove, or subdivide first."; return true; }
            msg = std::to_string(n) + " corners pressed in.";
            return true;
        }));
    t.push_back(Row("bisect", "Cut in two", "Cut the model with a flat plane across one direction and keep one side; the cut can be closed with a cap so the model stays solid.", N::Nothing,
        {Axis("The plane goes across this direction.", 1),
         Len("position", "Where", "Where the plane sits along that direction, in the model's own units.", -100000, 100000, 0),
         Pick(U::Choice, "keep", "Keep", "Which side stays: the + side (above, right, front) or the - side.", {"+", "-"}, 0),
         Pick(U::Choice, "cap", "Close the cut", "on: fill the cut with a flat face.", {"on", "off"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            Vec3 p{0, 0, 0}, n{0, 0, 0};
            (&p.x)[c.Int("axis")] = c.F("position");
            (&n.x)[c.Int("axis")] = 1.0f;
            m.Bisect(p, n, c.Int("cap") == 0, c.Int("keep") == 0);
            if (m.triangles.empty()) { msg = "Nothing of the model is on that side of the plane."; return false; }
            return true;
        }));
    t.push_back(Row("displace", "Bumpy surface", "Move every corner in or out along its facing by a smooth random pattern (noise), for rock, ground or worn shapes. More layers add finer bumps; ridged gives sharp crests. The same seed gives the same bumps.", N::Nothing,
        {Len("amount", "How far", "The largest move in or out, in units.", 0, 1000, 0.05, 0.05),
         Val(U::Factor, "frequency", "How busy", "Bumps per unit: higher is finer.", 0.01, 1000, 2),
         Val(U::Count, "seed", "Seed", "Another number gives other bumps.", 0, 1000000, 1),
         Val(U::Count, "layers", "Layers", "How many layers of bumps (octaves), each twice as fine as the one before.", 1, 8, 1),
         Val(U::Fraction, "roughness", "Roughness", "How strong each finer layer is compared with the one before.", 0, 1, 0.5),
         Pick(U::Choice, "style", "Style", "smooth: soft bumps. ridged: sharp crests and creases (rock, cliffs).", {"smooth", "ridged"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.Displace(c.F("amount"), c.F("frequency"), c.Int("seed"), c.Int("layers"), c.F("roughness"), c.Int("style") == 1); return true; }));
}

} // namespace okay::modeling::oprows
