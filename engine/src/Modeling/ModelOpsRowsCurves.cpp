// ModelOpsRowsCurves.cpp: shape-keeping deform (lattice, cage, handle move). Rows of the one ModelOps table
// (ModelOps.hpp); ModelOps.cpp gathers them in order (ModelOpsRows.hpp). The surfaces made from curves (loft, sweep,
// revolve, patch, skin) are shapes, not rows: a row works on a model that exists and takes numbers, a surface needs
// curves (model.shape and a recipe part's "shape" make them, Curve.hpp).
// The deform itself is Deform.hpp; these rows only turn their settings into its inputs.
#include "ModelOpsRows.hpp"
#include "okay/Modeling/Deform.hpp"

namespace okay::modeling::oprows {

namespace {

// The model's box.
void BoxOf(const Mesh& m, Vec3& lo, Vec3& hi) { m.Bounds(lo, hi); }

const std::vector<const char*> kSides = {"+y", "-y", "+x", "-x", "+z", "-z"};

} // namespace

void AddDeformRows(std::vector<ModelOpDef>& t) {
    // ---- Shape-keeping deform ----
    t.push_back(Row("lattice", "Reshape in a box", "Put a box round the model and change its top and bottom: wider or narrower, slid sideways, turned. Every point follows smoothly (a lattice: trilinear blending of the box's eight corners), so the model tapers, leans or twists as one piece.", N::Nothing,
        {Val(U::Factor, "top_width", "Top width", "The top of the box this many times as wide (along x).", 0.01, 100, 1),
         Val(U::Factor, "top_depth", "Top depth", "The top of the box this many times as deep (along z).", 0.01, 100, 1),
         Val(U::Factor, "bottom_width", "Bottom width", "The bottom of the box this many times as wide (along x).", 0.01, 100, 1),
         Val(U::Factor, "bottom_depth", "Bottom depth", "The bottom of the box this many times as deep (along z).", 0.01, 100, 1),
         Len("lean_x", "Lean along x", "Slide the top along x by this much, in units (the bottom stays).", -1000, 1000, 0),
         Len("lean_z", "Lean along z", "Slide the top along z by this much, in units.", -1000, 1000, 0),
         Val(U::Degrees, "twist", "Twist", "Turn the top about the up axis by this many degrees (the bottom stays).", -180, 180, 0),
         Val(U::Fraction, "amount", "Amount", "How much of the change to use (1 = all).", 0, 1, 1)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            Vec3 lo, hi;
            BoxOf(m, lo, hi);
            const Vec3 mid = (lo + hi) * 0.5f;
            Vec3 off[8];
            const float tw = c.F("twist") * 3.14159265f / 180.0f, ct = std::cos(tw), st = std::sin(tw);
            for (int k = 0; k < 8; ++k) {
                const bool top = (k & 2) != 0;
                const Vec3 p{(k & 1) ? hi.x : lo.x, top ? hi.y : lo.y, (k & 4) ? hi.z : lo.z};
                float dx = p.x - mid.x, dz = p.z - mid.z;
                dx *= top ? c.F("top_width") : c.F("bottom_width");
                dz *= top ? c.F("top_depth") : c.F("bottom_depth");
                if (top) { const float rx = dx * ct - dz * st, rz = dx * st + dz * ct; dx = rx + c.F("lean_x"); dz = rz + c.F("lean_z"); }
                off[k] = Vec3{mid.x + dx - p.x, 0, mid.z + dz - p.z};
            }
            std::string err;
            if (!LatticeDeform(m, off, c.F("amount"), {}, &err)) { msg = err.empty() ? "The lattice could not run." : err; return false; }
            msg = "Reshaped through the box round the model.";
            return true;
        }, {"lattice_deform"}));
    t.push_back(Row("cage_deform", "Reshape with a cage", "Put a cage of faces round the model and move one side of it: the model follows smoothly (mean value coordinates), its details keep their form, and a move of the whole cage moves the model exactly. Pull a side out, push it in, or grow or shrink it.", N::Nothing,
        {Pick(U::Choice, "side", "Side", "The side of the cage that moves.", kSides, 0),
         Len("move_x", "Move x", "Move that side along x by this much, in units.", -1000, 1000, 0),
         Len("move_y", "Move y", "Move that side along y (up) by this much, in units.", -1000, 1000, 0, 0.1),
         Len("move_z", "Move z", "Move that side along z by this much, in units.", -1000, 1000, 0),
         Val(U::Factor, "grow", "Grow", "Make that side this many times as big about its middle (1 = the same).", 0.01, 100, 1),
         Val(U::Fraction, "reach", "Reach", "How far into the cage the move goes, as a share of its size along that side (0 = that side's corners alone).", 0, 1, 0.5),
         Val(U::Count, "cuts", "Cage cuts", "Each cage side is cut into this many by this many squares (more gives a more local bend).", 1, 6, 2)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            const DeformCage cage = BoxCage(m, 0.05f, c.Int("cuts"));
            if (cage.verts.empty()) { msg = "The model has no points."; return false; }
            const int side = c.Int("side"), axis = side / 2 == 0 ? 1 : (side / 2 == 1 ? 0 : 2);
            const bool high = side % 2 == 0;
            Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            for (const Vec3& v : cage.verts) { lo = Vec3::Min(lo, v); hi = Vec3::Max(hi, v); }
            const float span = (&hi.x)[axis] - (&lo.x)[axis];
            const float face = high ? (&hi.x)[axis] : (&lo.x)[axis];
            Vec3 faceMid = (lo + hi) * 0.5f;
            (&faceMid.x)[axis] = face;
            const Vec3 move{c.F("move_x"), c.F("move_y"), c.F("move_z")};
            std::vector<Vec3> moved = cage.verts;
            for (std::size_t i = 0; i < moved.size(); ++i) {
                const float d = std::fabs((&cage.verts[i].x)[axis] - face);
                const float reach = c.F("reach") * span;
                const float w = d <= span * 1e-4f ? 1.0f : (reach > 0 ? std::max(0.0f, 1.0f - d / reach) : 0.0f);
                if (w <= 0) continue;
                Vec3 across = cage.verts[i] - faceMid;
                (&across.x)[axis] = 0;
                moved[i] = cage.verts[i] + (move + across * (c.F("grow") - 1.0f)) * w;
            }
            std::string err;
            if (!CageDeform(m, cage, moved, &err)) { msg = err; return false; }
            msg = "Reshaped through a cage of " + std::to_string(cage.verts.size()) + " corners.";
            return true;
        }, {"mean_value_deform"}));
    t.push_back(Row("handle_move", "Move part, keep detail", "Move or turn the picked faces and let the rest of the model bend as rigidly as it can (as-rigid-as-possible), so bumps, edges and panels keep their shape instead of stretching. Places farther than the reach from the picked faces stay where they are.", N::Faces,
        {Len("move_x", "Move x", "Move the picked part along x by this much, in units.", -1000, 1000, 0),
         Len("move_y", "Move y", "Move the picked part along y (up) by this much, in units.", -1000, 1000, 0, 0.1),
         Len("move_z", "Move z", "Move the picked part along z by this much, in units.", -1000, 1000, 0),
         Axis("The axis the picked part turns about.", 1),
         Val(U::Degrees, "turn", "Turn", "Turn the picked part about its own middle by this many degrees.", -360, 360, 0),
         Len("reach", "Reach", "Places farther than this from the picked part stay still, in units (0 = the whole model bends, nothing is held).", 0, 100000, 0, 0.6),
         Val(U::Count, "rounds", "Rounds", "Rounds of fitting (more is more rigid and slower).", 1, 50, 8)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            const std::vector<int> handle = CornersOfFaces(m, c.picked.faces);
            Vec3 ax{0, 0, 0};
            (&ax.x)[c.Int("axis")] = 1.0f;
            HandleMoveReport rep;
            std::string err;
            if (!HandleMove(m, handle, Vec3{c.F("move_x"), c.F("move_y"), c.F("move_z")}, Quat::AngleAxis(c.F("turn"), ax), {}, c.F("reach"), c.Int("rounds"), &rep, &err)) {
                msg = err;
                return false;
            }
            msg = std::to_string(rep.moved) + " places moved, " + std::to_string(rep.held) + " held, " + std::to_string(rep.free) + " bent to follow; edges changed length by " +
                  Num(100.0 * rep.stretch) + "% on average.";
            return true;
        }, {"arap_move"}));
}

} // namespace okay::modeling::oprows
