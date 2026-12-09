// The table of modeling operations (okay/Modeling/ModelOps.hpp): every row is well formed and runs on a cube,
// the new low-poly building blocks give exact sizes (push out along a direction, even-width inset, radial and
// grid array), hostile input is refused with the setting named and the mesh untouched, and a step list either
// happens whole or not at all. Needs only the mesh and modeling sources, so it also builds on its own.
#include "test_framework.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Modeling/ModelOpUndo.hpp"   // SameMesh
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Modeling/ShapeOps.hpp"
#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::modeling;

static bool Valid(const Mesh& m) {
    if (m.triangles.size() % 3 != 0) return false;
    for (const Vec3& v : m.vertices) if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    for (int i : m.triangles) if (i < 0 || i >= (int)m.vertices.size()) return false;
    return true;
}
static std::vector<int> FacesFacing(const Mesh& m, const Vec3& dir) { return SelectByNormal(m, dir, 5.0f); }
static bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
// The box around the corners of the given faces.
static void BoxOf(const Mesh& m, const std::vector<int>& faces, Vec3& lo, Vec3& hi) {
    lo = Vec3{1e9f, 1e9f, 1e9f}; hi = Vec3{-1e9f, -1e9f, -1e9f};
    for (int f : faces)
        for (int k = 0; k < 3; ++k) {
            const Vec3& p = m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + k]];
            lo = Vec3{std::fmin(lo.x, p.x), std::fmin(lo.y, p.y), std::fmin(lo.z, p.z)};
            hi = Vec3{std::fmax(hi.x, p.x), std::fmax(hi.y, p.y), std::fmax(hi.z, p.z)};
        }
}
static Vec3 MiddleOfCopy(const Mesh& m, std::size_t copy, std::size_t per) {
    Vec3 c{0, 0, 0};
    for (std::size_t i = 0; i < per; ++i) c += m.vertices[copy * per + i];
    return c * (1.0f / (float)per);
}
static ModelOpSelection PickedFor(const Mesh& m, const ModelOpDef& d) {
    ModelOpSelection s;
    if (d.needs == ModelOpNeeds::Faces) s.faces = FacesFacing(m, Vec3{0, 1, 0});
    if (d.needs == ModelOpNeeds::Corners) s.corners = {0};
    if (d.needs == ModelOpNeeds::Edges) {
        // An edge of the top face that is not its diagonal: two top corners that differ in one coordinate only.
        const std::vector<int> top = FacesFacing(m, Vec3{0, 1, 0});
        for (int f : top)
            for (int k = 0; k < 3 && s.edges.empty(); ++k) {
                const int a = m.triangles[(std::size_t)f * 3 + k], b = m.triangles[(std::size_t)f * 3 + (k + 1) % 3];
                const Vec3 d3 = m.vertices[(std::size_t)a] - m.vertices[(std::size_t)b];
                if ((d3.x == 0.0f) != (d3.z == 0.0f)) s.edges.push_back({a, b});
            }
    }
    return s;
}

static void TableIsWellFormed() {
    RUN_SUITE("table");
    const std::vector<ModelOpDef>& ops = ModelOps();
    CHECK(ops.size() >= 30);
    std::set<std::string> ids;
    auto plainId = [](const std::string& id) {
        if (id.empty()) return false;
        for (char ch : id) if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_')) return false;
        return true;
    };
    for (const ModelOpDef& d : ops) {
        CHECK(plainId(d.id));
        CHECK(ids.insert(d.id).second);                         // unique
        CHECK(std::string(d.name).size() >= 3 && std::string(d.tip).size() >= 10);
        CHECK(d.run != nullptr);
        CHECK(FindModelOp(d.id) == &d);
        std::set<std::string> pids;
        for (const ModelOpParam& p : d.params) {
            CHECK(plainId(p.id) && pids.insert(p.id).second);
            CHECK(std::string(p.label).size() >= 2 && std::string(p.tip).size() >= 5);
            CHECK(std::string(ModelOpUnitWord(p.unit)).size() >= 4);
            CHECK(std::isfinite(p.min) && std::isfinite(p.max) && p.min < p.max);
            if (!(p.def >= p.min && p.def <= p.max)) std::printf("  default outside range: %s.%s\n", d.id, p.id);
            CHECK(p.def >= p.min && p.def <= p.max);
            const bool words = p.unit == ModelOpUnit::Axis || p.unit == ModelOpUnit::Choice;
            CHECK(words == !p.choices.empty());
            if (words) CHECK(p.min == 0 && p.max == (double)p.choices.size() - 1);
            CHECK(d.Param(p.id) == &p);
        }
    }
    // An alias never hides a real id, and every alias resolves.
    for (const ModelOpDef& d : ops)
        for (const char* a : d.aliases) { CHECK(!ids.count(a) || std::string(a) == d.id); CHECK(FindModelOp(a) == &d); }
    // The old ids (made from button labels, and the Easy tools) still resolve.
    CHECK(FindModelOp("shape.subdiv_+_smooth") == FindModelOp("subdivide_smooth"));
    CHECK(FindModelOp("shape.fit_1u") == FindModelOp("fit_to_size"));
    CHECK(FindModelOp("shape.smooth") == FindModelOp("make_round"));
    CHECK(FindModelOp("push.out") == FindModelOp("push_out") && FindModelOp("push_out") != nullptr);
    CHECK(FindModelOp("on.ground") == FindModelOp("ground") && FindModelOp("cut.half") == FindModelOp("slice"));
    CHECK(FindModelOp("nope") == nullptr && FindModelOp("") == nullptr);
    // Every Shape button has a row under its stable id.
    for (int i = 0; i < (int)ShapeOp::Count; ++i) {
        const char* id = ShapeOpId((ShapeOp)i);
        CHECK(plainId(id) && FindModelOp(id) != nullptr);
        std::string old = std::string("shape.") + ShapeOpLabel((ShapeOp)i);
        for (char& ch : old) ch = ch == ' ' ? '_' : (char)std::tolower((unsigned char)ch);
        CHECK(FindModelOp(old) == FindModelOp(id));              // what model.apply built from the label
    }
    CHECK(FindModelOp("boolean")->dropsSurfaceData && FindModelOp("boolean")->needsOther);
    CHECK(Has(FindModelOp("boolean")->tip, "rebuilds the whole surface"));
    CHECK(std::string(ModelOpNeedsWord(ModelOpNeeds::Faces)) == "faces" && std::string(ModelOpUnitWord(ModelOpUnit::Degrees)) == "degrees");
}

static void EveryRowRunsOnACube() {
    RUN_SUITE("every row on a cube");
    const Mesh other = Mesh::Cube(1.0f).Transformed(Vec3{1, 1, 1}, Vec3{0.4f, 0.3f, 0.2f});
    for (const ModelOpDef& d : ModelOps()) {
        Mesh m = Mesh::Cube(1.0f);
        ModelOpArgs args;
        if (d.needsOther) args.With(other);
        const ModelOpSelection sel = PickedFor(m, d);
        if (d.needs == ModelOpNeeds::Edges) CHECK(sel.edges.size() == 1);
        const ModelOpResult r = RunModelOp(m, d.id, args, sel);
        if (!r.ok) std::printf("  %s: %s\n", d.id, r.message.c_str());
        CHECK(r.ok);
        CHECK(!r.message.empty());
        CHECK(Valid(m));
        CHECK(r.triangles == m.TriangleCount() && r.vertices == (int)m.vertices.size());
        CHECK(m.TriangleCount() > 0);
        // A row that must have something picked refuses, and changes nothing, with nothing picked.
        if (d.needs != ModelOpNeeds::Nothing) {
            Mesh c = Mesh::Cube(1.0f);
            const Mesh was = c;
            const ModelOpResult no = RunModelOp(c, d.id, args);
            CHECK(!no.ok && !no.changed && Has(no.message, "pick at least one") && SameMesh(c, was));
        }
        if (d.needsOther) {
            Mesh c = Mesh::Cube(1.0f);
            const ModelOpResult no = RunModelOp(c, d.id);
            CHECK(!no.ok && Has(no.message, "second model") && SameMesh(c, Mesh::Cube(1.0f)));
        }
    }
}

static void PushOutIsExact() {
    RUN_SUITE("push out");
    {   // straight out: the top face of a 1-unit cube pushed out by 2 raises the height by exactly 2
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection s; s.faces = FacesFacing(m, Vec3{0, 1, 0});
        CHECK(s.faces.size() == 2);
        const Vec3 was = m.Size();
        const ModelOpResult r = RunModelOp(m, "push_out", ModelOpArgs().Set("distance", 2.0), s);
        CHECK(r.ok && r.changed);
        CHECK(m.Size().y == was.y + 2.0f && m.Size().x == was.x && m.Size().z == was.z);
        CHECK(m.Topology().Closed());
        CHECK(r.newFaces.size() == 8);                             // four walls of two triangles
        Vec3 lo, hi; BoxOf(m, s.faces, lo, hi);                    // the picked numbers are the moved face
        CHECK(lo.y == 2.5f && hi.y == 2.5f);
    }
    {   // along +X: the top face slides sideways, so the model grows in X only
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection s; s.faces = FacesFacing(m, Vec3{0, 1, 0});
        const ModelOpResult r = RunModelOp(m, "push_out", ModelOpArgs().Set("distance", 2.0).Set("direction", "+x"), s);
        CHECK(r.ok);
        CHECK(m.Size().x == 3.0f && m.Size().y == 1.0f && m.Size().z == 1.0f);
        Vec3 lo, hi; m.Bounds(lo, hi);
        CHECK(lo.x == -0.5f && hi.x == 2.5f);
    }
    {   // the direction as a number is the same as the word; -y pushes the top face down through the cube
        Mesh a = Mesh::Cube(1.0f), b = Mesh::Cube(1.0f);
        ModelOpSelection s; s.faces = FacesFacing(a, Vec3{0, 1, 0});
        RunModelOp(a, "push_out", ModelOpArgs().Set("direction", "-Y"), s);
        RunModelOp(b, "push_out", ModelOpArgs().Set("direction", 4), s);
        CHECK(SameMesh(a, b));
    }
    {   // end size: a push with the end at half size is a taper
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection s; s.faces = FacesFacing(m, Vec3{0, 1, 0});
        CHECK(RunModelOp(m, "push_out", ModelOpArgs().Set("distance", 1.0).Set("end_scale", 0.5), s).ok);
        Vec3 lo, hi; BoxOf(m, s.faces, lo, hi);
        CHECK_NEAR(hi.x - lo.x, 0.5f, 1e-6f); CHECK_NEAR(hi.z - lo.z, 0.5f, 1e-6f); CHECK(lo.y == 1.5f && hi.y == 1.5f);
        CHECK(m.Size().x == 1.0f);
    }
    {   // the plain function, any direction, no table
        Mesh m = Mesh::Cube(1.0f);
        const std::vector<int> top = FacesFacing(m, Vec3{0, 1, 0});
        std::string why;
        CHECK(ExtrudeFacesAlong(m, top, Vec3{0, 3, 4}, 5.0f, 1.0f, &why));    // a 3-4-5 direction: 3 up and 4 forward
        Vec3 lo, hi; BoxOf(m, top, lo, hi);
        CHECK_NEAR(lo.y, 3.5f, 1e-5f); CHECK_NEAR(hi.z, 4.5f, 1e-5f);
        Mesh n = Mesh::Cube(1.0f);
        const Mesh was = n;
        CHECK(!ExtrudeFacesAlong(n, top, Vec3{0, 1, 0}, NAN, 1.0f, &why) && !why.empty() && SameMesh(n, was));
        CHECK(!ExtrudeFacesAlong(n, {}, Vec3{0, 1, 0}, 1.0f, 1.0f, &why) && SameMesh(n, was));
        CHECK(!ExtrudeFacesAlong(n, {99, -1}, Vec3{0, 1, 0}, 1.0f, 1.0f, &why) && SameMesh(n, was));
    }
    {   // with no numbers the default is the old fixed 0.3
        Mesh m = Mesh::Cube(1.0f);
        ModelOpSelection s; s.faces = FacesFacing(m, Vec3{0, 1, 0});
        RunModelOp(m, "push_out", {}, s);
        CHECK_NEAR(m.Size().y, 1.3f, 1e-6f);
    }
}

static void InsetIsEvenWidth() {
    RUN_SUITE("inset by width");
    Mesh wall = Mesh::Box(4.0f, 1.0f, 0.2f);
    const std::vector<int> front = FacesFacing(wall, Vec3{0, 0, 1});
    CHECK(front.size() == 2);
    Vec3 lo0, hi0; BoxOf(wall, front, lo0, hi0);
    CHECK_NEAR(hi0.x - lo0.x, 4.0f, 1e-6f); CHECK_NEAR(hi0.y - lo0.y, 1.0f, 1e-6f);
    {
        Mesh m = wall;
        ModelOpSelection s; s.faces = front;
        const ModelOpResult r = RunModelOp(m, "inset", ModelOpArgs().Set("width", 0.1), s);
        CHECK(r.ok && r.changed && r.newFaces.size() == 8);
        Vec3 lo, hi; BoxOf(m, front, lo, hi);
        CHECK_NEAR(lo.x - lo0.x, 0.1f, 1e-5f); CHECK_NEAR(hi0.x - hi.x, 0.1f, 1e-5f);      // left and right
        CHECK_NEAR(lo.y - lo0.y, 0.1f, 1e-5f); CHECK_NEAR(hi0.y - hi.y, 0.1f, 1e-5f);      // bottom and top
        CHECK_NEAR(lo.z, lo0.z, 1e-6f);                                                    // level: no depth asked
        CHECK(m.Topology().Closed());
    }
    {   // the old share inset is NOT even on a long face (which is why the width one exists)
        Mesh m = wall;
        m.InsetFaces(front, 0.2f);
        Vec3 lo, hi; BoxOf(m, front, lo, hi);
        CHECK(std::fabs((lo.x - lo0.x) - (lo.y - lo0.y)) > 0.2f);
    }
    {   // depth sinks the inner face into the wall
        Mesh m = wall;
        ModelOpSelection s; s.faces = front;
        CHECK(RunModelOp(m, "inset", ModelOpArgs().Set("width", 0.1).Set("depth", 0.05), s).ok);
        Vec3 lo, hi; BoxOf(m, front, lo, hi);
        CHECK_NEAR(lo.z, lo0.z - 0.05f, 1e-6f); CHECK_NEAR(hi.z, hi0.z - 0.05f, 1e-6f);
        CHECK_NEAR(hi.x - lo.x, 3.8f, 1e-5f);
    }
    {   // too wide: cut down so the sides do not cross, and the message says so
        Mesh m = wall;
        ModelOpSelection s; s.faces = front;
        const ModelOpResult r = RunModelOp(m, "inset", ModelOpArgs().Set("width", 3.0), s);
        CHECK(r.ok && Has(r.message, "0.49"));
        Vec3 lo, hi; BoxOf(m, front, lo, hi);
        CHECK(hi.y - lo.y > 0.0f && hi.y - lo.y < 0.05f && hi.x - lo.x > 3.0f);
        float used = 0;
        Mesh n = wall;
        CHECK(InsetFacesByWidth(n, front, 3.0f, 0.0f, nullptr, &used));
        CHECK_NEAR(used, 0.49f, 1e-5f);
    }
    {   // make a hole with a frame of a given width: the opening is 3.6 x 0.6
        Mesh m = wall;
        ModelOpSelection s; s.faces = front;
        const int before = m.TriangleCount();
        CHECK(RunModelOp(m, "make_hole", ModelOpArgs().Set("width", 0.2), s).ok);
        CHECK(m.TriangleCount() == before + 8 - 2 && m.Topology().boundaryEdges == 4);
    }
    {
        Mesh n = wall;
        const Mesh was = n;
        std::string why;
        CHECK(!InsetFacesByWidth(n, front, -1.0f, 0.0f, &why) && !why.empty() && SameMesh(n, was));
        CHECK(!InsetFacesByWidth(n, front, NAN, 0.0f, &why) && SameMesh(n, was));
        CHECK(!InsetFacesByWidth(n, {}, 0.1f, 0.0f, &why) && SameMesh(n, was));
    }
}

static void ArraysAreExact() {
    RUN_SUITE("radial and grid array");
    Mesh part = Mesh::Cube(1.0f).Transformed(Vec3{1, 1, 1}, Vec3{5, 0, 0});     // a cube 5 units out on X
    const std::size_t nv = part.vertices.size();
    const int nt = part.TriangleCount();
    {
        Mesh m = part;
        const ModelOpResult r = RunModelOp(m, "radial_array", ModelOpArgs().Set("count", 6).Set("degrees", 360.0).Set("axis", "y"));
        CHECK(r.ok && m.TriangleCount() == 6 * nt && m.vertices.size() == 6 * nv);
        for (std::size_t i = 0; i < 6; ++i) {
            const Vec3 c = MiddleOfCopy(m, i, nv);
            CHECK_NEAR(c.Magnitude(), 5.0f, 1e-4f); CHECK_NEAR(c.y, 0.0f, 1e-5f);
            const Vec3 next = MiddleOfCopy(m, (i + 1) % 6, nv);
            CHECK_NEAR(Vec3::Dot(c, next) / 25.0f, 0.5f, 1e-4f);                 // 60 degrees apart: cos 60 = 0.5
        }
    }
    {   // a part turn puts a copy at each end: 3 copies over 90 degrees are 45 apart
        Mesh m = part;
        CHECK(RadialArray(m, 3, 1, 90.0f));
        const Vec3 a = MiddleOfCopy(m, 0, nv), c = MiddleOfCopy(m, 2, nv);
        CHECK_NEAR(Vec3::Dot(a, c), 0.0f, 1e-3f);
        CHECK_NEAR(Vec3::Dot(a, MiddleOfCopy(m, 1, nv)) / 25.0f, std::cos(3.14159265f / 4.0f), 1e-4f);
    }
    {   // about a centre that is not the pivot, and colours and picture wrap repeat exactly
        Mesh m = Mesh::Cube(1.0f);
        m.ProjectUVBox();
        m.triColors.assign((std::size_t)m.TriangleCount(), Color{1, 0, 0, 1});
        m.triColors[3] = Color{0, 1, 0, 1};
        const Mesh one = m;
        CHECK(RadialArray(m, 4, 2, 360.0f, Vec3{2, 0, 0}));
        CHECK(m.HasFaceColors() && m.HasUVs());
        CHECK(m.triColors[(std::size_t)one.TriangleCount() * 2 + 3].g == 1 && m.triColors[(std::size_t)one.TriangleCount() * 2 + 4].r == 1);
        CHECK(m.uvs[one.vertices.size() * 3 + 5].x == one.uvs[5].x);
        const Vec3 c2 = MiddleOfCopy(m, 2, one.vertices.size());                  // half a turn about (2,0,0): lands at (4,0,0)
        CHECK_NEAR(c2.x, 4.0f, 1e-4f); CHECK_NEAR(c2.y, 0.0f, 1e-4f);
    }
    {
        Mesh m = Mesh::Cube(1.0f);
        const ModelOpResult r = RunModelOp(m, "grid_array", ModelOpArgs().Set("count_x", 2).Set("count_y", 3).Set("count_z", 1).Set("spacing_x", 2.0).Set("spacing_y", 1.5));
        CHECK(r.ok && m.TriangleCount() == 6 * 12);
        CHECK_NEAR(m.Size().x, 3.0f, 1e-6f); CHECK_NEAR(m.Size().y, 4.0f, 1e-6f); CHECK_NEAR(m.Size().z, 1.0f, 1e-6f);
        std::set<std::pair<int, int>> at;                                           // where the six copies sit, in half units
        for (std::size_t i = 0; i < 6; ++i) { const Vec3 c = MiddleOfCopy(m, i, m.vertices.size() / 6); at.insert({(int)std::lround(c.x * 2), (int)std::lround(c.y * 2)}); }
        CHECK(at.size() == 6 && at.count({0, 0}) && at.count({4, 0}) && at.count({0, 3}) && at.count({4, 6}));
        CHECK(m.normals.empty());                                                   // a flat-shaded cube stays flat-shaded
    }
    {   // refusals leave the mesh alone
        Mesh m = Mesh::Cube(1.0f);
        const Mesh was = m;
        std::string why;
        CHECK(!RadialArray(m, 1, 1) && !RadialArray(m, 6, 7) && !RadialArray(m, 6, 1, NAN) && SameMesh(m, was));
        CHECK(!RadialArray(m, 2000000, 1, 360.0f, Vec3{0, 0, 0}, &why) && Has(why, "Too many triangles") && SameMesh(m, was));
        CHECK(!GridArray(m, 1, 1, 1, Vec3{1, 1, 1}) && !GridArray(m, 0, 2, 2, Vec3{1, 1, 1}) && !GridArray(m, 2, 2, 2, Vec3{NAN, 1, 1}) && SameMesh(m, was));
        CHECK(!GridArray(m, 1000, 1000, 1000, Vec3{1, 1, 1}, &why) && Has(why, "Too many triangles") && SameMesh(m, was));
        CHECK(!GridArray(m, 2147483647, 2147483647, 2147483647, Vec3{1, 1, 1}) && SameMesh(m, was));
    }
    {   // the row of copies, any direction
        Mesh m = Mesh::Cube(1.0f);
        CHECK(RunModelOp(m, "array", ModelOpArgs().Set("count", 4).Set("axis", "z").Set("spacing", 2.0)).ok);
        CHECK(m.TriangleCount() == 48); CHECK_NEAR(m.Size().z, 7.0f, 1e-6f); CHECK_NEAR(m.Size().x, 1.0f, 1e-6f);
    }
}

static void RowsOverExistingFunctions() {
    RUN_SUITE("rows with numbers");
    { Mesh m = Mesh::Cube(1.0f); CHECK(RunModelOp(m, "stretch", ModelOpArgs().Set("axis", "x").Set("factor", 3.0)).ok); CHECK_NEAR(m.Size().x, 3.0f, 1e-6f); CHECK_NEAR(m.Size().y, 1.0f, 1e-6f); }
    { Mesh m = Mesh::Cube(1.0f); CHECK(RunModelOp(m, "fit_to_size", ModelOpArgs().Set("size", 4.0)).ok); CHECK_NEAR(m.Size().y, 4.0f, 1e-5f); }
    { Mesh m = Mesh::Cube(1.0f); const int n = m.TriangleCount(); CHECK(RunModelOp(m, "slice", ModelOpArgs().Set("axis", "x").Set("count", 3)).ok); CHECK(m.TriangleCount() > n && m.Topology().Closed()); }
    { Mesh m = Mesh::Cube(1.0f); CHECK(RunModelOp(m, "taper", ModelOpArgs().Set("end_scale", 0.0)).ok); Vec3 lo, hi; BoxOf(m, FacesFacing(m, Vec3{0, -1, 0}), lo, hi); CHECK_NEAR(hi.x - lo.x, 1.0f, 1e-6f); }
    { Mesh m = Mesh::Cube(1.0f); ModelOpSelection s; s.faces = {0, 1};
      CHECK(RunModelOp(m, "face_colour", ModelOpArgs().Set("red", 0.0).Set("green", 1.0).Set("blue", 0.0), s).ok);
      CHECK(m.HasFaceColors() && m.triColors[0].g == 1 && m.triColors[0].r == 0 && m.triColors[5].r == 1); }
    { Mesh m = Mesh::Cube(1.0f); ModelOpSelection s; s.faces = {2, 3};
      CHECK(RunModelOp(m, "assign_slot", ModelOpArgs().Set("slot", 2), s).ok); CHECK(m.HasSlots() && m.triSlot[2] == 2 && m.triSlot[0] == 0); }
    { Mesh m = Mesh::Cube(1.0f); const ModelOpResult r = RunModelOp(m, "unwrap"); CHECK(r.ok && m.HasUVs() && Has(r.message, "pieces")); }
    { Mesh m = Mesh::Cube(1.0f); ModelOpSelection s = PickedFor(m, *FindModelOp("loop_cut")); const int n = m.TriangleCount();
      CHECK(RunModelOp(m, "loop_cut", ModelOpArgs().Set("cuts", 2), s).ok); CHECK(m.TriangleCount() == n + 16 && m.Topology().Closed()); }
    { Mesh m = Mesh::Cube(1.0f); ModelOpSelection s = PickedFor(m, *FindModelOp("bevel_edges")); const int n = m.TriangleCount();
      CHECK(RunModelOp(m, "bevel_edges", ModelOpArgs().Set("width", 0.1).Set("segments", 3), s).ok); CHECK(m.TriangleCount() > n); }
    {   // the combine row says what it throws away, in its result as well as its tip
        Mesh m = Mesh::Cube(1.0f);
        const Mesh other = Mesh::Cube(1.0f).Transformed(Vec3{1, 1, 1}, Vec3{0.5f, 0, 0});
        const ModelOpResult r = RunModelOp(m, "boolean", ModelOpArgs().Set("operation", "join").Set("detail", 0.1).With(other));
        CHECK(r.ok && r.changed && Has(r.message, "not kept") && m.Size().x > 1.3f);
    }
    {   // the triangle budget: a refused row leaves the mesh as it was
        Mesh m = Mesh::Icosphere(0.5f, 6);                      // 81,920 triangles
        const Mesh was = m;
        const ModelOpResult r = RunModelOp(m, "subdivide_smooth", ModelOpArgs().Set("rounds", 4));
        CHECK(!r.ok && Has(r.message, "Too many triangles") && SameMesh(m, was));
        const ModelOpResult a = RunModelOp(m, "array", ModelOpArgs().Set("count", 1000));
        CHECK(!a.ok && Has(a.message, "Too many triangles") && SameMesh(m, was));
    }
    // Size-relative defaults: about a tenth of the longest side for a width or distance, the fixed default otherwise.
    CHECK_NEAR(DefaultAmountFor("push_out", "distance", Vec3{2, 30, 4}), 3.0, 1e-6);
    CHECK_NEAR(DefaultAmountFor("push.out", "distance", Vec3{1, 1, 1}), 0.1, 1e-6);
    CHECK_NEAR(DefaultAmountFor("inset", "width", Vec3{4, 1, 0.2f}), 0.4, 1e-6);
    CHECK(DefaultAmountFor("push_out", "end_scale", Vec3{2, 30, 4}) == 1.0);
    CHECK(DefaultAmountFor("push_out", "distance", Vec3{0, 0, 0}) == 0.3 && DefaultAmountFor("push_out", "distance", Vec3{NAN, 1, 1}) > 0);
    CHECK(DefaultAmountFor("nope", "distance", Vec3{1, 1, 1}) == 0 && DefaultAmountFor("push_out", "nope", Vec3{1, 1, 1}) == 0);
    CHECK(DefaultAmountFor("push_out", "distance", Vec3{1e9f, 1, 1}) == 1000.0);     // never outside the setting's range
}

static void HostileInputIsRefused() {
    RUN_SUITE("hostile input");
    const Mesh cube = Mesh::Cube(1.0f);
    const std::vector<int> top = FacesFacing(cube, Vec3{0, 1, 0});
    auto refused = [&](const char* id, const ModelOpArgs& a, const ModelOpSelection& s, const char* names) {
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, id, a, s);
        const bool good = !r.ok && !r.changed && Has(r.message, names) && SameMesh(m, cube) && r.triangles == 12;
        if (!good) std::printf("  not refused as expected: %s -> ok=%d '%s' (wanted '%s')\n", id, (int)r.ok, r.message.c_str(), names);
        return good;
    };
    ModelOpSelection faces; faces.faces = top;
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(refused("push_out", ModelOpArgs().Set("distance", (double)NAN), faces, "'distance'"));
    CHECK(refused("push_out", ModelOpArgs().Set("distance", inf), faces, "'distance'"));
    CHECK(refused("push_out", ModelOpArgs().Set("distance", 1e30), faces, "'distance'"));
    CHECK(refused("push_out", ModelOpArgs().Set("end_scale", -1.0), faces, "'end_scale'"));
    CHECK(refused("push_out", ModelOpArgs().Set("direction", "sideways"), faces, "'direction'"));
    CHECK(refused("push_out", ModelOpArgs().Set("direction", 7), faces, "'direction'"));
    CHECK(refused("push_out", ModelOpArgs().Set("direction", 1.5), faces, "whole number"));
    CHECK(refused("push_out", ModelOpArgs().Set("distanse", 1.0), faces, "'distanse'"));          // a misspelt setting is not ignored
    CHECK(refused("push_out", ModelOpArgs().Set("distance", "far"), faces, "'distance'"));         // a word where a number belongs
    CHECK(refused("inset", ModelOpArgs().Set("width", -0.1), faces, "'width'"));
    CHECK(refused("radial_array", ModelOpArgs().Set("count", -5), {}, "'count'"));
    CHECK(refused("radial_array", ModelOpArgs().Set("count", 1e18), {}, "'count'"));
    CHECK(refused("radial_array", ModelOpArgs().Set("count", 2.5), {}, "'count'"));
    CHECK(refused("radial_array", ModelOpArgs().Set("count", (double)NAN), {}, "'count'"));
    CHECK(refused("grid_array", ModelOpArgs().Set("count_y", 0), {}, "'count_y'"));
    CHECK(refused("grid_array", ModelOpArgs().Set("count_x", 2147483648.0), {}, "'count_x'"));
    CHECK(refused("slice", ModelOpArgs().Set("count", 100000), {}, "'count'"));
    CHECK(refused("mirror", ModelOpArgs().Set("axis", "w"), {}, "'axis'"));
    CHECK(refused("mirror", ModelOpArgs().Set("axis", 3), {}, "'axis'"));
    CHECK(refused("loop_cut", ModelOpArgs().Set("cuts", 1000), {}, "'cuts'"));
    CHECK(refused("no_such_thing", {}, faces, "no_such_thing"));
    CHECK(refused("", {}, faces, "no modeling operation"));
    // Selections: nothing picked, the wrong kind picked, numbers that do not exist.
    CHECK(refused("push_out", {}, {}, "pick at least one face"));
    { ModelOpSelection s; s.corners = {0, 1}; CHECK(refused("push_out", {}, s, "works on faces")); }
    { ModelOpSelection s; s.faces = top; CHECK(refused("bevel_corners", {}, s, "pick at least one corner")); }
    { ModelOpSelection s; s.faces = top; CHECK(refused("bevel_edges", {}, s, "pick at least one edge")); }
    { ModelOpSelection s; s.faces = {0, 12}; CHECK(refused("push_out", {}, s, "Face 12 does not exist")); }
    { ModelOpSelection s; s.faces = {-1}; CHECK(refused("inset", {}, s, "Face -1")); }
    { ModelOpSelection s; s.faces = {2147483647}; CHECK(refused("delete_faces", {}, s, "does not exist")); }
    { ModelOpSelection s; s.faces = {99}; CHECK(refused("subdivide", {}, s, "Face 99")); }       // optional faces are checked too
    { ModelOpSelection s; s.corners = {24}; CHECK(refused("bevel_corners", {}, s, "Corner 24")); }
    { ModelOpSelection s; s.edges = {{0, 999}}; CHECK(refused("bevel_edges", {}, s, "Edge 0-999")); }
    { ModelOpSelection s; s.edges = {{3, 3}}; CHECK(refused("loop_cut", {}, s, "Edge 3-3")); }
    {   // a repeated face number counts once (the same result as giving it once), it does not damage the mesh
        Mesh a = cube, b = cube;
        ModelOpSelection once; once.faces = top;
        ModelOpSelection twice; twice.faces = {top[0], top[1], top[0], top[0], top[1]};
        const ModelOpResult ra = RunModelOp(a, "push_out", ModelOpArgs().Set("distance", 1.0), once);
        const ModelOpResult rb = RunModelOp(b, "push_out", ModelOpArgs().Set("distance", 1.0), twice);
        CHECK(ra.ok && rb.ok && SameMesh(a, b) && Valid(b));
    }
    {   // a damaged or empty model is refused before anything runs
        Mesh bad = cube; bad.triangles[4] = 500;
        const Mesh was = bad;
        CHECK(!RunModelOp(bad, "smooth").ok && SameMesh(bad, was));
        Mesh nan = cube; nan.vertices[3].y = NAN;
        CHECK(!RunModelOp(nan, "mirror").ok);
        Mesh empty;
        const ModelOpResult r = RunModelOp(empty, "subdivide");
        CHECK(!r.ok && r.triangles == 0 && Has(r.message, "empty"));
        Mesh m = cube;
        CHECK(!RunModelOp(m, "boolean", ModelOpArgs().With(empty)).ok && SameMesh(m, cube));
        CHECK(!RunModelOp(m, "boolean", ModelOpArgs().With(nan)).ok && SameMesh(m, cube));
    }
    // Every row, with every setting pushed far outside its range one at a time: refused, mesh untouched.
    for (const ModelOpDef& d : ModelOps())
        for (const ModelOpParam& p : d.params)
            for (double v : {p.max + 1e6, p.min - 1e6, (double)NAN, -inf}) {
                Mesh m = cube;
                const ModelOpResult r = RunModelOp(m, d.id, ModelOpArgs().Set(p.id, v), PickedFor(m, d));
                CHECK(!r.ok && Has(r.message, p.id) && SameMesh(m, cube));
            }
}

static void StepListsAreAllOrNothing() {
    RUN_SUITE("step lists");
    const Mesh cube = Mesh::Cube(1.0f);
    const std::vector<int> top = FacesFacing(cube, Vec3{0, 1, 0});
    std::vector<ModelStep> steps(5);
    steps[0].op = "push_out";  steps[0].args.Set("distance", 1.0); steps[0].picked.faces = top;
    steps[1].op = "inset";     steps[1].args.Set("width", 0.2);    steps[1].picked.faces = top;
    steps[2].op = "push_out";  steps[2].args.Set("distance", 0.5).Set("end_scale", 0.5); steps[2].picked.faces = top;
    steps[3].op = "face_colour"; steps[3].args.Set("red", 0.2).Set("green", 0.4).Set("blue", 0.9); steps[3].picked.faces = top;
    steps[4].op = "ground";
    Mesh one = cube, many = cube;
    const std::vector<ModelOpResult> rs = RunModelSteps(many, steps);
    CHECK(rs.size() == 5);
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const ModelOpResult r = RunModelOp(one, steps[i].op, steps[i].args, steps[i].picked);
        CHECK(r.ok && i < rs.size() && rs[i].ok && rs[i].triangles == r.triangles && rs[i].message == r.message && rs[i].changed == r.changed);
    }
    CHECK(SameMesh(one, many) && Valid(many) && many.Topology().Closed());
    CHECK_NEAR(many.Size().y, 2.5f, 1e-6f);
    Vec3 lo, hi; many.Bounds(lo, hi);
    CHECK(lo.y == 0.0f);
    {   // a failing third step: nothing is kept, and the result says which step
        std::vector<ModelStep> bad = steps;
        bad[2].args.Set("distance", (double)NAN);
        Mesh m = cube;
        const std::vector<ModelOpResult> out = RunModelSteps(m, bad);
        CHECK(out.size() == 3 && out[0].ok && out[1].ok && !out[2].ok);
        CHECK(Has(out[2].message, "Step 3 of 5") && Has(out[2].message, "'distance'"));
        CHECK(SameMesh(m, cube) && out[2].triangles == 12);
    }
    {   // an unknown operation in the list, and an empty list
        std::vector<ModelStep> bad = steps;
        bad[4].op = "fly";
        Mesh m = cube;
        const std::vector<ModelOpResult> out = RunModelSteps(m, bad);
        CHECK(out.size() == 5 && !out[4].ok && SameMesh(m, cube));
        CHECK(RunModelSteps(m, {}).empty() && SameMesh(m, cube));
    }
}

int main() {
    TableIsWellFormed();
    EveryRowRunsOnACube();
    PushOutIsExact();
    InsetIsEvenWidth();
    ArraysAreExact();
    RowsOverExistingFunctions();
    HostileInputIsRefused();
    StepListsAreAllOrNothing();
    TEST_MAIN_RESULT();
}
