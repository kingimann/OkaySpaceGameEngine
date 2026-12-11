// Constraints kept true and shape-keeping deform (docs/design/automation_capabilities.md, rows M-38 and M-39;
// docs/design/modeling_expansion.md 2.7). The part-placement solver (Modeling/Constraints.hpp): every kind met to
// tolerance, kept true after an edit, conflicts reported per constraint, free directions counted, and a recipe's
// "constraints" solved when it is worked out. The deform (Modeling/Deform.hpp): mean value coordinates reproduce
// straight-line maps, a rigid cage or handle move is rigid, a handle move keeps detail (edges barely stretch, the local
// Laplacian keeps its size), and the lattice, cage_deform and handle_move rows leave a sound model.
// With OKAY_SHOT_DIR set it saves pictures of the deformed models.
#include "test_framework.hpp"
#include "okay/Modeling/Constraints.hpp"
#include "okay/Modeling/Curve.hpp"
#include "okay/Modeling/Deform.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Modeling/Recipe.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

using namespace okay;
using namespace okay::modeling;
namespace cn = okay::modeling::constraints;

namespace {

void Shot(const Mesh& m, const std::string& name) {
    const char* dir = std::getenv("OKAY_SHOT_DIR");
    if (!dir || !*dir) return;
    ViewModel(m, ViewSide::Corner, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_corner.png");
    ViewModel(m, ViewSide::Front, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_front.png");
}
cn::Item ItemBox(const char* id, Vec3 lo, Vec3 hi, bool fixed = false, bool resizable = false) {
    cn::Item it; it.id = id; it.lo = lo; it.hi = hi; it.fixed = fixed; it.resizable = resizable; return it;
}
const cn::Placement* Find(const cn::Report& r, const char* id) { for (const auto& p : r.placed) if (p.id == id) return &p; return nullptr; }
std::vector<cn::Constraint> Parse(const char* text) {
    json::Value v;
    std::string why;
    CHECK(json::Parse(text, v, &why));
    std::vector<cn::Constraint> out;
    const bool ok = cn::Read(v, out, why);
    if (!ok) std::printf("  read: %s\n", why.c_str());
    CHECK(ok);
    return out;
}

void Constraints() {
    RUN_SUITE("constraints: a table, a lamp on it, two vases mirrored, a shelf at a height");
    std::vector<cn::Item> items = {ItemBox("table", {-0.6f, 0.1f, -0.4f}, {0.6f, 0.85f, 0.4f}),
                                   ItemBox("lamp", {0.3f, 1.2f, 0.1f}, {0.5f, 1.7f, 0.3f}),
                                   ItemBox("vase_l", {-0.5f, 0.9f, -0.1f}, {-0.4f, 1.2f, 0.0f}),
                                   ItemBox("vase_r", {0.2f, 0.95f, 0.0f}, {0.3f, 1.25f, 0.1f}),
                                   ItemBox("shelf", {-1, 1.4f, -0.1f}, {1, 1.45f, 0.1f})};
    const auto list = Parse(R"([
        {"kind": "height", "a": "table", "value": 0},
        {"kind": "on_top", "a": "lamp", "b": "table"},
        {"kind": "centred", "a": "lamp", "b": "table", "axis": "z"},
        {"kind": "on_top", "a": "vase_l", "b": "table"}, {"kind": "on_top", "a": "vase_r", "b": "table"},
        {"kind": "symmetric", "a": "vase_l", "b": "vase_r", "axis": "x", "value": 0},
        {"kind": "distance", "a": "vase_l", "b": "vase_r", "axis": "x", "value": 0.8},
        {"kind": "range", "a": "shelf", "measure": "bottom", "min": 1.5, "max": 1.6},
        {"kind": "aligned", "a": "shelf", "b": "table", "axis": "z", "side": "centre"}])");
    cn::Report r = cn::Solve(items, list);
    std::printf("  solved in %d rounds, worst %.2e, %d free directions, %zu unmet\n", r.rounds, r.worst, r.freeDirections, r.unmet.size());
    for (const auto& u : r.unmet) std::printf("    %s\n", u.text.c_str());
    CHECK(r.ok);
    CHECK(r.worst < 1e-4);
    const cn::Placement* t = Find(r, "table"); const cn::Placement* l = Find(r, "lamp");
    const cn::Placement* vl = Find(r, "vase_l"); const cn::Placement* vr = Find(r, "vase_r"); const cn::Placement* sh = Find(r, "shelf");
    CHECK(t && l && vl && vr && sh);
    if (t && l && vl && vr && sh) {
        CHECK_NEAR(t->lo.y, 0.0, 1e-4);
        CHECK_NEAR(l->lo.y, t->hi.y, 1e-4);
        CHECK_NEAR(0.5 * (l->lo.z + l->hi.z), 0.5 * (t->lo.z + t->hi.z), 1e-4);
        CHECK_NEAR(0.5 * (vl->lo.x + vl->hi.x) + 0.5 * (vr->lo.x + vr->hi.x), 0.0, 1e-4);
        CHECK_NEAR(0.5 * (vr->lo.x + vr->hi.x) - 0.5 * (vl->lo.x + vl->hi.x), 0.8, 1e-4);
        CHECK(sh->lo.y >= 1.5f - 1e-4f && sh->lo.y <= 1.6f + 1e-4f);
        // Least change: the lamp was already over the table across x, so it is not slid along x.
        CHECK(std::fabs(l->move.x) < 1e-3f);
    }
    // Kept true after an edit: the table is raised by hand (fixed now, 0.3 higher); solving again moves the rest with it.
    std::vector<cn::Item> edited = items;
    for (std::size_t i = 0; i < edited.size(); ++i) {
        const cn::Placement& p = r.placed[i];
        edited[i].lo = p.lo; edited[i].hi = p.hi;
    }
    edited[0].lo.y += 0.3f; edited[0].hi.y += 0.3f; edited[0].fixed = true;
    auto list2 = list;
    list2.erase(list2.begin());   // the table's height rule gives way to the hand edit
    const cn::Report r2 = cn::Solve(edited, list2);
    CHECK(r2.ok);
    const cn::Placement* l2 = Find(r2, "lamp");
    CHECK(l2 && std::fabs(l2->lo.y - edited[0].hi.y) < 1e-4f);

    RUN_SUITE("constraints: conflicts are reported per constraint, malformed ones by index");
    {
        std::vector<cn::Item> two = {ItemBox("table", {-0.5f, 0, -0.5f}, {0.5f, 0.75f, 0.5f}, true), ItemBox("lamp", {0, 1, 0}, {0.2f, 1.4f, 0.2f})};
        const cn::Report bad = cn::Solve(two, Parse(R"([{"kind": "on_top", "a": "lamp", "b": "table"}, {"kind": "height", "a": "lamp", "value": 2, "label": "eye level"}])"));
        CHECK(!bad.ok);
        CHECK(bad.error.empty());
        CHECK(!bad.unmet.empty());
        bool named = false;
        for (const auto& u : bad.unmet) { std::printf("    unmet %d (%s): %s\n", u.index, u.kind.c_str(), u.text.c_str()); named = named || u.label == "eye level"; }
        CHECK(named);
        const json::Value j = bad.Json();
        CHECK(j.Get("ok") && !j.Get("ok")->boolean && j.Get("unmet") && !j.Get("unmet")->array.empty());
        const cn::Report unknown = cn::Solve(two, Parse(R"([{"kind": "on_top", "a": "lamp", "b": "table"}, {"kind": "centred", "a": "lamp", "b": "chair"}])"));
        CHECK(!unknown.error.empty() && unknown.errorIndex == 1);
        std::vector<cn::Constraint> none;
        std::string why;
        json::Value v;
        json::Parse(R"([{"kind": "glued", "a": "x"}])", v, &why);
        CHECK(!cn::Read(v, none, why) && !why.empty());
        // Free directions: one part held only in height can still slide along x and z.
        const cn::Report free = cn::Solve({ItemBox("box", {0, 1, 0}, {1, 2, 1})}, Parse(R"([{"kind": "height", "a": "box", "value": 0}])"));
        CHECK(free.ok && free.freeDirections == 2);
    }

    RUN_SUITE("constraints: ratio and equal size on resizable parts");
    {
        std::vector<cn::Item> parts = {ItemBox("seat", {-0.25f, 0.4f, -0.25f}, {0.25f, 0.45f, 0.25f}, true),
                                       ItemBox("back", {-0.2f, 0.45f, -0.25f}, {0.2f, 0.9f, -0.22f}, false, true)};
        const cn::Report rr = cn::Solve(parts, Parse(R"([{"kind": "ratio", "a": "back", "b": "seat", "axis": "y", "axis_b": "x", "value": 1.2},
                                                       {"kind": "equal", "a": "back", "b": "seat", "axis": "x"},
                                                       {"kind": "on_top", "a": "back", "b": "seat"}])"));
        CHECK(rr.ok);
        const cn::Placement* b = Find(rr, "back");
        if (b) {
            CHECK_NEAR(b->hi.y - b->lo.y, 1.2 * 0.5, 1e-4);
            CHECK_NEAR(b->hi.x - b->lo.x, 0.5, 1e-4);
        }
    }

    RUN_SUITE("constraints: a recipe's constraints are solved when it is worked out, and refuse when they conflict");
    {
        json::Value rec;
        std::string why;
        CHECK(json::Parse(R"({"name": "Desk set", "params": {"top": {"default": 0.75, "min": 0.6, "max": 0.9}},
            "parts": [{"name": "desk", "shape": "box", "size": [1.2, "top", 0.6], "at": [0, "top/2", 0]},
                      {"name": "lamp", "shape": "cylinder", "radius": 0.08, "height": 0.4, "at": [0.3, 2, 0.5]},
                      {"name": "book", "repeat": 2, "shape": "box", "size": [0.2, 0.04, 0.3], "at": ["i*0.5", 3, 0]}],
            "constraints": [{"kind": "on_top", "a": "lamp", "b": "desk"}, {"kind": "on_top", "a": "book/0", "b": "desk"},
                            {"kind": "on_top", "a": "book/1", "b": "desk"}, {"kind": "symmetric", "a": "book/0", "b": "book/1", "value": 0},
                            {"kind": "range", "a": "lamp", "measure": "x", "min": "0.1", "max": "top - 0.3"}]})", rec, &why));
        // Each part's box from its size (no meshes: the builder reports the box of the size it was given).
        recipe::Options opt;
        opt.build = [](const recipe::Node& n, Vec3& lo, Vec3& hi, std::string&) {
            auto num = [&](const char* k, double d) { const json::Value* v = n.spec.Get(k); return v && v->IsNumber() ? v->number : d; };
            const bool round = n.spec.Get("shape") && n.spec.Get("shape")->string == "cylinder";
            const float w = (float)(round ? 2 * num("radius", 0.5) : num("width", 1)), h = (float)num("height", 1), d = (float)(round ? w : num("depth", 1));
            lo = Vec3{-w / 2, -h / 2, -d / 2}; hi = Vec3{w / 2, h / 2, d / 2};
            return true;
        };
        for (double top : {0.75, 0.6}) {
            opt.values = json::Value::Obj().Set("top", json::Value::Num(top));
            const recipe::Expansion ex = recipe::Expand(rec, opt);
            if (!ex.ok) std::printf("  problem: %s\n", ex.problem.Text().c_str());
            CHECK(ex.ok);
            const recipe::Node* lamp = ex.Find("lamp");
            const recipe::Node* b0 = ex.Find("book/0");
            const recipe::Node* b1 = ex.Find("book/1");
            CHECK(lamp && b0 && b1);
            if (lamp && b0 && b1) {
                CHECK_NEAR(lamp->at.y - 0.2, top, 1e-4);              // the lamp's bottom on the desk's top, for each desk height
                CHECK_NEAR(b0->at.y - 0.02, top, 1e-4);
                CHECK_NEAR(b0->at.x + b1->at.x, 0.0, 1e-4);
                CHECK(lamp->at.x <= top - 0.3 + 1e-4);
            }
            CHECK(ex.constraints.Get("ok") && ex.constraints.Get("ok")->boolean);
        }
        json::Value clash = rec;
        json::Value* cs = const_cast<json::Value*>(clash.Get("constraints"));
        cs->Push(json::Value::Obj().Set("kind", json::Value::Str("height")).Set("a", json::Value::Str("lamp")).Set("value", json::Value::Num(3)));
        opt.values = json::Value::Obj();
        const recipe::Expansion bad = recipe::Expand(clash, opt);
        CHECK(!bad.ok);
        std::printf("  conflict: %s\n", bad.problem.Text().c_str());
        CHECK(bad.problem.path.rfind("constraints[", 0) == 0);
    }
}

// A grid in x and z with small bumps, (n + 1) x (n + 1) points, `size` across.
Mesh BumpyPlane(int n, float size) {
    Mesh m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const float x = size * (float)i / n, z = size * (float)j / n;
            m.vertices.push_back(Vec3{x, 0.02f * size * std::sin(x * 12.0f / size * 3.14159f) * std::sin(z * 12.0f / size * 3.14159f), z});
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
            m.triangles.insert(m.triangles.end(), {a, c, b, b, c, d});
        }
    m.RefreshNormals();
    return m;
}
// The uniform Laplacian (each point minus its neighbours' mean) at every point with a full ring.
std::vector<Vec3> Laplacian(const Mesh& m, int n) {
    std::vector<Vec3> out;
    for (int j = 1; j < n; ++j)
        for (int i = 1; i < n; ++i) {
            const int a = j * (n + 1) + i;
            const Vec3 nb = (m.vertices[(std::size_t)a - 1] + m.vertices[(std::size_t)a + 1] + m.vertices[(std::size_t)(a - n - 1)] + m.vertices[(std::size_t)(a + n + 1)]) * 0.25f;
            out.push_back(m.vertices[(std::size_t)a] - nb);
        }
    return out;
}
float MeanStretch(const Mesh& a, const Mesh& b) {
    std::set<std::pair<int, int>> edges;
    for (int t = 0; t < a.TriangleCount(); ++t)
        for (int k = 0; k < 3; ++k) { int x = a.triangles[(std::size_t)t * 3 + k], y = a.triangles[(std::size_t)t * 3 + (k + 1) % 3]; edges.insert({std::min(x, y), std::max(x, y)}); }
    double s = 0;
    for (const auto& e : edges) {
        const float l0 = (a.vertices[(std::size_t)e.first] - a.vertices[(std::size_t)e.second]).Magnitude();
        const float l1 = (b.vertices[(std::size_t)e.first] - b.vertices[(std::size_t)e.second]).Magnitude();
        s += std::fabs(l1 - l0) / l0;
    }
    return (float)(s / (double)edges.size());
}

void Deforms() {
    RUN_SUITE("deform: mean value coordinates reproduce straight-line maps");
    {
        const Mesh ball = Mesh::Sphere(0.5f, 12, 16);
        const DeformCage cage = BoxCage(ball, 0.1f, 2);
        CHECK(cage.verts.size() == 26);
        CHECK(cage.tris.size() == 6 * 8 * 3);
        float worst = 0, sumErr = 0;
        std::vector<double> w;
        for (const Vec3& p : ball.vertices) {
            CHECK(MeanValueWeights(cage, p, w));
            double s = 0;
            Vec3 back{0, 0, 0};
            for (std::size_t j = 0; j < w.size(); ++j) { s += w[j]; back += cage.verts[j] * (float)w[j]; }
            sumErr = std::max(sumErr, (float)std::fabs(s - 1.0));
            worst = std::max(worst, (back - p).Magnitude());
        }
        std::printf("  weights sum to 1 within %.1e; points rebuilt within %.1e\n", sumErr, worst);
        CHECK(sumErr < 1e-6f);
        CHECK(worst < 1e-5f);
        // The whole cage turned and moved: the ball turns and moves exactly with it.
        const Quat q = Quat::AngleAxis(37.0f, Vec3{0.3f, 1, 0.2f}.Normalized());
        const Vec3 shift{0.4f, -0.2f, 1.1f};
        std::vector<Vec3> moved;
        for (const Vec3& v : cage.verts) moved.push_back(q * v + shift);
        Mesh m = ball;
        std::string why;
        CHECK(CageDeform(m, cage, moved, &why));
        float off = 0;
        for (std::size_t i = 0; i < m.vertices.size(); ++i) off = std::max(off, (m.vertices[i] - (q * ball.vertices[i] + shift)).Magnitude());
        std::printf("  rigid cage move: largest error %.2e\n", off);
        CHECK(off < 1e-4f);
    }

    RUN_SUITE("deform: the lattice, cage_deform and handle_move rows");
    {
        Mesh box = Mesh::Box(1, 2, 1);
        ModelOpResult r = RunModelOp(box, "lattice", ModelOpArgs().Set("top_width", 0.5).Set("twist", 0.0));
        CHECK(r.ok && r.changed);
        Vec3 lo, hi;
        box.Bounds(lo, hi);
        float topWidth = 0;
        for (const Vec3& v : box.vertices) if (v.y > hi.y - 1e-4f) topWidth = std::max(topWidth, std::fabs(v.x));
        CHECK_NEAR(topWidth, 0.25f, 1e-4);
        Mesh vase = Revolve({{0, -0.5f}, {0.3f, -0.5f}, {0.5f, -0.1f}, {0.45f, 0.2f}, {0.2f, 0.45f}, {0.25f, 0.5f}, {0, 0.5f}}, false, 24);   // a closed vase (Mesh::Sphere has flat triangles at its poles)
        r = RunModelOp(vase, "cage_deform", ModelOpArgs().Set("side", "+y").Set("move_y", 0.4).Set("grow", 0.6));
        CHECK(r.ok && r.changed);
        std::printf("  cage_deform: %s\n", r.message.c_str());
        vase.Bounds(lo, hi);
        CHECK(hi.y > 0.75f);
        // Sound in shape (the picture wrap is carried, not laid again, so squeezing the top stretches it there: that row is
        // left to unwrap).
        const MeshCheckReport vr = CheckMesh(vase);
        for (const MeshCheckRow& row : vr.Problems()) if (row.code != "uv_stretch") { std::printf("    check: %s\n", row.message.c_str()); CHECK(false); }
        Shot(vase, "lanec_cage_deform");
        Mesh tw = Mesh::Box(0.4f, 2, 0.4f);
        for (int k = 0; k < 3; ++k) RunModelOp(tw, "subdivide");
        r = RunModelOp(tw, "lattice", ModelOpArgs().Set("twist", 90.0).Set("top_width", 0.7).Set("top_depth", 0.7).Set("lean_x", 0.4));
        CHECK(r.ok);
        Shot(tw, "lanec_lattice_twist");
        // handle_move picks the top faces by rule and lifts them.
        Mesh bar = Mesh::Box(0.4f, 0.4f, 3);
        for (int k = 0; k < 3; ++k) RunModelOp(bar, "subdivide");
        bar.Bounds(lo, hi);
        ModelOpSelection end;
        for (int t = 0; t < bar.TriangleCount(); ++t) {
            bool all = true;
            for (int k = 0; k < 3; ++k) all = all && bar.vertices[(std::size_t)bar.triangles[(std::size_t)t * 3 + k]].z > hi.z - 0.4f;
            if (all) end.faces.push_back(t);
        }
        const Mesh before = bar;
        r = RunModelOp(bar, "handle_move", ModelOpArgs().Set("move_y", 1.0).Set("reach", 2.2).Set("rounds", 10), end);
        std::printf("  handle_move: %s\n", r.message.c_str());
        CHECK(r.ok && r.changed);
        CHECK(CheckMesh(bar).ok);
        Shot(bar, "lanec_handle_move_bar");
        // Picking nothing is refused.
        Mesh again = before;
        CHECK(!RunModelOp(again, "handle_move", ModelOpArgs().Set("move_y", 1.0)).ok);
    }

    RUN_SUITE("deform: a handle move is rigid when nothing holds, and keeps detail when it bends");
    {
        // Nothing held: the whole model moves and turns as one piece.
        const Mesh ball = Mesh::Sphere(0.5f, 10, 14);
        Mesh m = ball;
        std::vector<int> top;
        for (int v = 0; v < (int)m.vertices.size(); ++v) if (m.vertices[(std::size_t)v].y > 0.4f) top.push_back(v);
        HandleMoveReport rep;
        std::string why;
        const Quat q = Quat::AngleAxis(30.0f, Vec3{0, 0, 1});
        CHECK(HandleMove(m, top, Vec3{0.3f, 0.1f, 0}, q, {}, 0.0f, 20, &rep, &why));
        std::printf("  rigid: %d moved, %d free, edges stretched %.2e on average\n", rep.moved, rep.free, rep.stretch);
        CHECK(rep.stretch < 2e-3f);
        // Bend a bumpy sheet: hold one edge, lift the other. Against a plain stretch (each point lifted by its share of
        // the way across) the handle move stretches the edges far less and keeps the bumps' size.
        const int n = 30;
        const float size = 2.0f;
        const Mesh sheet = BumpyPlane(n, size);
        std::vector<int> held, lifted;
        // Two columns at each end, so the held end keeps its slope and the turned end takes the turn.
        for (int j = 0; j <= n; ++j) {
            held.push_back(j * (n + 1)); held.push_back(j * (n + 1) + 1);
            lifted.push_back(j * (n + 1) + n); lifted.push_back(j * (n + 1) + n - 1);
        }
        const Vec3 lift{-0.6f, 1.2f, 0};
        Mesh arap = sheet;
        CHECK(HandleMove(arap, lifted, lift, Quat::AngleAxis(60.0f, Vec3{0, 0, 1}), held, 0.0f, 20, &rep, &why));
        Mesh plain = sheet;
        for (std::size_t v = 0; v < plain.vertices.size(); ++v) {
            const float f = plain.vertices[v].x / size;
            plain.vertices[v] = plain.vertices[v] + lift * f;
        }
        const float sArap = MeanStretch(sheet, arap), sPlain = MeanStretch(sheet, plain);
        const std::vector<Vec3> d0 = Laplacian(sheet, n), d1 = Laplacian(arap, n);
        double change = 0, base = 0;
        for (std::size_t i = 0; i < d0.size(); ++i) { change += std::fabs(d1[i].Magnitude() - d0[i].Magnitude()); base += d0[i].Magnitude(); }
        const double rel = change / base;
        std::printf("  bend: edge stretch %.4f (plain stretch %.4f); local Laplacian size change %.3f of its size\n", sArap, sPlain, rel);
        CHECK(sArap < 0.5f * sPlain);
        CHECK(rel < 0.15);
        Shot(arap, "lanec_handle_move_sheet");
    }
}

} // namespace

int main() {
    Constraints();
    Deforms();
    TEST_MAIN_RESULT();
}
