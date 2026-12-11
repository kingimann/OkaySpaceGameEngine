// The table of modeling operations (okay/Modeling/ModelOps.hpp): every row is well formed and runs on a cube,
// the new low-poly building blocks give exact sizes (push out along a direction, even-width inset, radial and
// grid array), hostile input is refused with the setting named and the mesh untouched, and a step list either
// happens whole or not at all. Needs only the mesh and modeling sources, so it also builds on its own.
#include "test_framework.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Modeling/ModelOpUndo.hpp"   // SameMesh
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Modeling/ShapeOps.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include <cmath>
#include <cstdlib>
#include <cstring>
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
// The box around the corners of the given faces (Mesh::Bounds of just those corners).
static void FaceBox(const Mesh& m, const std::vector<int>& faces, Vec3& lo, Vec3& hi) {
    Mesh corners;
    for (int f : faces)
        for (int k = 0; k < 3; ++k) corners.vertices.push_back(m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + k]]);
    corners.Bounds(lo, hi);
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
        Vec3 lo, hi; FaceBox(m, s.faces, lo, hi);                    // the picked numbers are the moved face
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
        Vec3 lo, hi; FaceBox(m, s.faces, lo, hi);
        CHECK_NEAR(hi.x - lo.x, 0.5f, 1e-6f); CHECK_NEAR(hi.z - lo.z, 0.5f, 1e-6f); CHECK(lo.y == 1.5f && hi.y == 1.5f);
        CHECK(m.Size().x == 1.0f);
    }
    {   // the plain function, any direction, no table
        Mesh m = Mesh::Cube(1.0f);
        const std::vector<int> top = FacesFacing(m, Vec3{0, 1, 0});
        std::string why;
        CHECK(ExtrudeFacesAlong(m, top, Vec3{0, 3, 4}, 5.0f, 1.0f, &why));    // a 3-4-5 direction: 3 up and 4 forward
        Vec3 lo, hi; FaceBox(m, top, lo, hi);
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
    Vec3 lo0, hi0; FaceBox(wall, front, lo0, hi0);
    CHECK_NEAR(hi0.x - lo0.x, 4.0f, 1e-6f); CHECK_NEAR(hi0.y - lo0.y, 1.0f, 1e-6f);
    {
        Mesh m = wall;
        ModelOpSelection s; s.faces = front;
        const ModelOpResult r = RunModelOp(m, "inset", ModelOpArgs().Set("width", 0.1), s);
        CHECK(r.ok && r.changed && r.newFaces.size() == 8);
        Vec3 lo, hi; FaceBox(m, front, lo, hi);
        CHECK_NEAR(lo.x - lo0.x, 0.1f, 1e-5f); CHECK_NEAR(hi0.x - hi.x, 0.1f, 1e-5f);      // left and right
        CHECK_NEAR(lo.y - lo0.y, 0.1f, 1e-5f); CHECK_NEAR(hi0.y - hi.y, 0.1f, 1e-5f);      // bottom and top
        CHECK_NEAR(lo.z, lo0.z, 1e-6f);                                                    // level: no depth asked
        CHECK(m.Topology().Closed());
    }
    {   // the old share inset is NOT even on a long face (which is why the width one exists)
        Mesh m = wall;
        m.InsetFaces(front, 0.2f);
        Vec3 lo, hi; FaceBox(m, front, lo, hi);
        CHECK(std::fabs((lo.x - lo0.x) - (lo.y - lo0.y)) > 0.2f);
    }
    {   // depth sinks the inner face into the wall
        Mesh m = wall;
        ModelOpSelection s; s.faces = front;
        CHECK(RunModelOp(m, "inset", ModelOpArgs().Set("width", 0.1).Set("depth", 0.05), s).ok);
        Vec3 lo, hi; FaceBox(m, front, lo, hi);
        CHECK_NEAR(lo.z, lo0.z - 0.05f, 1e-6f); CHECK_NEAR(hi.z, hi0.z - 0.05f, 1e-6f);
        CHECK_NEAR(hi.x - lo.x, 3.8f, 1e-5f);
    }
    {   // too wide: cut down so the sides do not cross, and the message says so
        Mesh m = wall;
        ModelOpSelection s; s.faces = front;
        const ModelOpResult r = RunModelOp(m, "inset", ModelOpArgs().Set("width", 3.0), s);
        CHECK(r.ok && Has(r.message, "0.49"));
        Vec3 lo, hi; FaceBox(m, front, lo, hi);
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
    { Mesh m = Mesh::Cube(1.0f); CHECK(RunModelOp(m, "taper", ModelOpArgs().Set("end_scale", 0.0)).ok); Vec3 lo, hi; FaceBox(m, FacesFacing(m, Vec3{0, -1, 0}), lo, hi); CHECK_NEAR(hi.x - lo.x, 1.0f, 1e-6f); }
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

// ---- Review fixes (2026-12-09) -------------------------------------------------------------------------------

// Twice the area of triangle `f`, signed: above 0 while it still faces `facing`.
static float SignedArea2(const Mesh& m, int f, const Vec3& facing) {
    const Vec3& a = m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3]];
    const Vec3& b = m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + 1]];
    const Vec3& c = m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + 2]];
    return Vec3::Dot(Vec3::Cross(b - a, c - a), facing);
}
// The first number that follows `after` in `text` (0 when there is none).
static double NumberAfter(const std::string& text, const char* after) {
    const std::size_t at = text.find(after);
    return at == std::string::npos ? 0.0 : std::atof(text.c_str() + at + std::strlen(after));
}

static void InsetNeverTurnsInsideOut() {
    RUN_SUITE("inset: one triangle and a short side");
    const Mesh cube = Mesh::Cube(1.0f);
    const std::vector<int> front = FacesFacing(cube, Vec3{0, 0, 1});
    CHECK(front.size() == 2);
    const ModelOpSelection one{{front[0]}, {}, {}};
    const float inradius = (2.0f - std::sqrt(2.0f)) * 0.5f;   // legs 1 and 1: (a + b - c) / 2 = 0.2929
    const float full = SignedArea2(cube, front[0], Vec3{0, 0, 1});
    CHECK_NEAR(full, 1.0f, 1e-5f);
    {   // under the limit: exact, and no "cut down" message
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, "inset", ModelOpArgs().Set("width", 0.2), one);
        CHECK(r.ok && !Has(r.message, "not 0.2"));
        const float k = 1.0f - 0.2f / inradius;
        CHECK_NEAR(SignedArea2(m, front[0], Vec3{0, 0, 1}), full * k * k, 1e-4f);
    }
    for (double w : {0.3, 0.34, 0.5, 5.0}) {   // above the triangle's inradius: cut down, never turned inside out
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, "inset", ModelOpArgs().Set("width", w), one);
        CHECK(r.ok && Has(r.message, "wide, not"));
        const double used = NumberAfter(r.message, "was made ");
        CHECK(used > 0.27 && used < (double)inradius);
        const float k = 1.0f - (float)used / inradius;
        CHECK_NEAR(SignedArea2(m, front[0], Vec3{0, 0, 1}), full * k * k, 1e-4f);   // still facing out, the size the width gives
        for (int f : r.newFaces) CHECK(SignedArea2(m, f, Vec3{0, 0, 1}) > 0.0f);   // every border face faces out too
        CHECK(m.Topology().Closed());
    }
    {   // the plain function reports the width it used
        Mesh m = cube;
        float used = 0;
        CHECK(InsetFacesByWidth(m, one.faces, 5.0f, 0.0f, nullptr, &used));
        CHECK_NEAR(used, inradius * 0.98f, 1e-4f);
    }
    {   // a hole with a frame that is too wide: the frame is narrower, says so, and does not cross
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, "make_hole", ModelOpArgs().Set("width", 5.0), one);
        CHECK(r.ok && Has(r.message, "wide, not") && m.Topology().boundaryEdges == 3);
        int frame = 0;
        for (int f = 0; f < m.TriangleCount(); ++f) {
            const float a2 = SignedArea2(m, f, Vec3{0, 0, 1});
            if (std::fabs(a2) > 1e-7f && m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3]].z > 0.49f) { CHECK(a2 > 0.0f); ++frame; }
        }
        CHECK(frame >= 6);
    }
    {   // a four-sided face with one very short side: that side runs out long before half the height (0.49)
        Mesh quad;
        quad.vertices = {{0, 0, 0}, {4, 0, 0}, {2.05f, 1, 0}, {1.95f, 1, 0}};
        quad.triangles = {0, 1, 2, 0, 2, 3};
        float used = 0;
        Mesh m = quad;
        CHECK(InsetFacesByWidth(m, {0, 1}, 0.4f, 0.0f, nullptr, &used));
        CHECK(used > 0.15f && used < 0.21f);                                       // the short side is gone at about 0.207
        CHECK(SignedArea2(m, 0, Vec3{0, 0, 1}) > 0.0f && SignedArea2(m, 1, Vec3{0, 0, 1}) > 0.0f);
        // Face 0 is corners (0, 1, 2) of the outline and face 1 is (0, 2, 3): read the inner corners through them.
        const Vec3 c0 = m.vertices[(std::size_t)m.triangles[0]], c2 = m.vertices[(std::size_t)m.triangles[2]], c3 = m.vertices[(std::size_t)m.triangles[5]];
        CHECK(c2.x > c3.x);                                                       // the short side did not swap ends
        CHECK_NEAR(c0.y, used, 1e-5f);                                            // and the border is the width used
        CHECK_NEAR(1.0f - c2.y, used, 1e-5f);
    }
}

static void SubdivideReportsTheRightFaces() {
    RUN_SUITE("subdivide: face numbers");
    const Mesh cube = Mesh::Cube(1.0f);
    CHECK(!FindModelOp("subdivide")->keepsFaceNumbers);   // every later triangle moves, so it must not promise this
    {
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, "subdivide", ModelOpArgs(), ModelOpSelection{{0}, {}, {}});
        CHECK(r.ok && m.TriangleCount() == 15 && r.newFaces.size() == 4);
        // The four reported triangles are the pieces of old triangle 0: same plane, and together its area.
        const Vec3 n = Vec3::Cross(cube.vertices[(std::size_t)cube.triangles[1]] - cube.vertices[(std::size_t)cube.triangles[0]],
                                   cube.vertices[(std::size_t)cube.triangles[2]] - cube.vertices[(std::size_t)cube.triangles[0]]);
        float sum = 0;
        for (int f : r.newFaces) {
            CHECK(f >= 0 && f < m.TriangleCount());
            if (f < 0 || f >= m.TriangleCount()) continue;
            sum += SignedArea2(m, f, n);
            for (int k = 0; k < 3; ++k) {
                const Vec3 p = m.vertices[(std::size_t)m.triangles[(std::size_t)f * 3 + k]];
                bool onOld = false;   // each corner is a corner of old triangle 0 or the middle of one of its sides
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b) {
                        const Vec3 mid = (cube.vertices[(std::size_t)cube.triangles[(std::size_t)a]] + cube.vertices[(std::size_t)cube.triangles[(std::size_t)b]]) * 0.5f;
                        if ((mid - p).Magnitude() < 1e-6f) onOld = true;
                    }
                CHECK(onOld);
            }
        }
        CHECK_NEAR(sum, Vec3::Dot(n, n), 1e-5f);
    }
    {   // two picked faces, given out of order and one twice
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, "subdivide", ModelOpArgs(), ModelOpSelection{{5, 2, 5}, {}, {}});
        CHECK(r.ok && m.TriangleCount() == 18 && r.newFaces.size() == 8);
        CHECK((r.newFaces == std::vector<int>{2, 3, 4, 5, 8, 9, 10, 11}));
    }
    {   // nothing picked: every triangle was replaced, and every one is reported
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, "subdivide");
        CHECK(r.ok && m.TriangleCount() == 48 && r.newFaces.size() == 48);
    }
}

static void BooleanSaysTheBlockSizeItUsed() {
    RUN_SUITE("boolean: real block size");
    auto shortestEdge = [](const Mesh& m) {
        float best = 1e30f;
        for (std::size_t i = 0; i + 2 < m.triangles.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                const float l = (m.vertices[(std::size_t)m.triangles[i + (std::size_t)k]] - m.vertices[(std::size_t)m.triangles[i + (std::size_t)((k + 1) % 3)]]).Magnitude();
                if (l > 1e-6f && l < best) best = l;
            }
        return best;
    };
    {   // big models: the grid has at most 96 blocks a side, so the blocks are much bigger than asked
        Mesh m = Mesh::Cube(10.0f);
        const Mesh other = Mesh::Cube(10.0f).Transformed(Vec3{1, 1, 1}, Vec3{0.4f, 0.3f, 0.2f});
        const ModelOpResult r = RunModelOp(m, "boolean", ModelOpArgs().Set("detail", 0.005).With(other));
        CHECK(r.ok);
        const float real = shortestEdge(m);
        CHECK(real > 0.05f);
        CHECK(!Has(r.message, "blocks 0.005 wide"));
        CHECK(Has(r.message, "not 0.005"));
        CHECK(std::fabs(NumberAfter(r.message, "blocks ") - (double)real) < 0.02 * (double)real);
    }
    {   // small models: the size asked for is the size used, and nothing else is claimed
        Mesh m = Mesh::Cube(1.0f);
        const Mesh other = Mesh::Cube(1.0f).Transformed(Vec3{1, 1, 1}, Vec3{0.4f, 0.3f, 0.2f});
        const ModelOpResult r = RunModelOp(m, "boolean", ModelOpArgs().Set("detail", 0.04).With(other));
        CHECK(r.ok && Has(r.message, "blocks 0.04 wide") && !Has(r.message, ", not "));
        CHECK_NEAR(shortestEdge(m), 0.04f, 1e-4f);
    }
}

static void BigModelsAreNotRefusedOnAGuess() {
    RUN_SUITE("budget: big models");
    const Mesh big = Mesh::Grid(10.0f, 10.0f, 548, 548);   // 600,608 triangles: over a third of the budget
    CHECK(big.TriangleCount() > Mesh::kMaxTriangles / 3 && big.TriangleCount() < Mesh::kMaxTriangles / 2);
    {   // copy to the other side: at most twice the model
        Mesh m = big;
        const ModelOpResult r = RunModelOp(m, "mirror", ModelOpArgs().Set("axis", "x"));
        if (!r.ok) std::printf("  mirror: %s\n", r.message.c_str());
        CHECK(r.ok && m.TriangleCount() <= big.TriangleCount() * 2 && Valid(m));
    }
    {   // a cut only splits the triangles it crosses (two cuts, so that neither falls on a line of the grid)
        Mesh m = big;
        const ModelOpResult r = RunModelOp(m, "slice", ModelOpArgs().Set("axis", "x").Set("count", 2));
        if (!r.ok) std::printf("  slice: %s\n", r.message.c_str());
        CHECK(r.ok && m.TriangleCount() > big.TriangleCount() && m.TriangleCount() <= big.TriangleCount() + 2 * 4 * 548 && Valid(m));
    }
    {   // hollow: twice the model plus the rim
        Mesh m = big;
        const ModelOpResult r = RunModelOp(m, "hollow", ModelOpArgs().Set("thickness", 0.1));
        if (!r.ok) std::printf("  hollow: %s\n", r.message.c_str());
        CHECK(r.ok && m.TriangleCount() >= big.TriangleCount() * 2 && Valid(m));
    }
    {   // a slice that really would pass the budget is still refused, and nothing changes
        Mesh many;
        for (int i = 0; i < 30000; ++i) {
            const float z = (float)i * 0.01f;
            const int b = (int)many.vertices.size();
            many.vertices.push_back({0, 0, z}); many.vertices.push_back({10, 0, z}); many.vertices.push_back({10, 1, z});
            many.triangles.insert(many.triangles.end(), {b, b + 1, b + 2});
        }
        Mesh m = many;
        const ModelOpResult r = RunModelOp(m, "slice", ModelOpArgs().Set("axis", "x").Set("count", 64));
        CHECK(!r.ok && Has(r.message, "Too many triangles") && SameMesh(m, many));
        Mesh direct = many;
        std::string why;
        CHECK(!direct.SliceAxis(0, 64, &why) && Has(why, "Too many triangles") && SameMesh(direct, many));   // the mesh function itself, no table
        CHECK(direct.SliceAxis(0, 2) && direct.TriangleCount() > many.TriangleCount());
    }
}

static void WeldNeverEmptiesTheModel() {
    RUN_SUITE("weld: too far");
    const Mesh cube = Mesh::Cube(1.0f);
    {
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, "weld", ModelOpArgs().Set("distance", 10.0));
        CHECK(!r.ok && !r.changed && SameMesh(m, cube) && r.triangles == 12);
        CHECK(Has(r.message, "'distance'") && Has(r.message, "nothing was changed"));
        CHECK(RunModelOp(m, "smooth").ok);   // the model is still there for the next operation
    }
    {   // in a step list the whole list is refused
        Mesh m = cube;
        std::vector<ModelStep> steps(2);
        steps[0].op = "weld"; steps[0].args.Set("distance", 10.0);
        steps[1].op = "smooth";
        const std::vector<ModelOpResult> out = RunModelSteps(m, steps);
        CHECK(out.size() == 1 && !out[0].ok && SameMesh(m, cube));
    }
    {   // a weld that flattens part of the model says how many faces it cost
        Mesh m = Mesh::Box(4.0f, 1.0f, 0.2f);
        const int before = m.TriangleCount();
        const ModelOpResult r = RunModelOp(m, "weld", ModelOpArgs().Set("distance", 0.5));
        CHECK(r.ok && m.TriangleCount() > 0 && m.TriangleCount() < before);
        CHECK(Has(r.message, std::to_string(before - m.TriangleCount()).c_str()) && Has(r.message, "faces"));
    }
    {   // the ordinary clean-up weld is as before
        Mesh m = cube;
        const ModelOpResult r = RunModelOp(m, "weld");
        CHECK(r.ok && m.TriangleCount() == 12 && Has(r.message, "Joined") && !Has(r.message, "faces"));
    }
}

static void ShapeButtonsAndRowsAreOneThing() {
    RUN_SUITE("shape buttons = rows");
    for (int i = 0; i < (int)ShapeOp::Count; ++i) {
        const ShapeOp op = (ShapeOp)i;
        // One home for the words: the row's name and tip are the ones in ShapeOps.hpp, and the button's tooltip
        // (the same tip) starts with the plain name, so "Smooth" the button reads "Make round: ...".
        const ModelOpDef* row = FindModelOp(ShapeOpId(op));
        CHECK(row && std::string(row->name) == ShapeOpName(op) && std::string(row->tip) == ShapeOpTip(op));
        CHECK(std::string(ShapeOpTip(op)).rfind(std::string(ShapeOpName(op)) + ":", 0) == 0);
        Mesh viaButton = Mesh::Box(2.0f, 1.0f, 0.5f).Transformed(Vec3{1, 1, 1}, Vec3{0.4f, 0.3f, 0.2f}), viaRow = viaButton;
        const std::string said = ApplyShapeOp(viaButton, op);
        const ModelOpResult r = RunModelOp(viaRow, ShapeOpId(op));
        CHECK(r.ok && SameMesh(viaButton, viaRow));                 // the same code, the same amounts
        if (!said.empty()) CHECK(r.message == said);                // and the same words
    }
}


// ---- Parts on the mesh (Mesh::triPart) go with every operation ---------------------------------------------------------
// A two-part model: a seat (a slab at y 0.9..1.1) on a leg (a post at y 0..0.9). After each operation every face must
// still be in a part, and the faces well above the joint in the seat, well below it in the leg (a few faces that a
// rebuilt surface lays across the joint may go either way: at most 5 percent).
static Mesh SeatOnLeg() {
    Mesh seat = Mesh::Cube(1.0f);
    for (Vec3& v : seat.vertices) v = Vec3{v.x * 1.0f, v.y * 0.2f + 1.0f, v.z * 1.0f};
    seat.SetWholePart("seat");
    Mesh leg = Mesh::Cube(1.0f);
    for (Vec3& v : leg.vertices) v = Vec3{v.x * 0.2f, v.y * 0.9f + 0.45f, v.z * 0.2f};
    leg.SetWholePart("leg");
    seat.Combine(leg);
    return seat;
}
static Vec3 Middle(const Mesh& m, int t) {
    return (m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3]] + m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 1]] +
            m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 2]]) * (1.0f / 3.0f);
}
// The share of faces whose part is wrong by place (seat above y 0.95, leg below y 0.8), or -1 when the list is not in step.
static float WrongPartShare(const Mesh& m) {
    if (!m.HasParts()) return -1.0f;
    const int seat = m.FindPart("seat"), leg = m.FindPart("leg"), cutter = m.FindPart("cutter");
    int wrong = 0, judged = 0;
    for (int t = 0; t < m.TriangleCount(); ++t) {
        const int p = m.triPart[(std::size_t)t];
        if (p < 0) { ++wrong; ++judged; continue; }
        if (p == cutter && cutter >= 0) continue;   // a boolean's faces from the second model (checked on their own)
        const float y = Middle(m, t).y;
        if (y > 0.95f) { ++judged; if (p != seat) ++wrong; }
        else if (y < 0.8f) { ++judged; if (p != leg) ++wrong; }
    }
    return judged ? (float)wrong / (float)judged : 0.0f;
}

static void PartsGoWithEveryOperation() {
    RUN_SUITE("parts on the mesh go with every operation");
    const Mesh base = SeatOnLeg();
    CHECK(base.HasParts());
    CHECK(base.partNames.size() == 2 && base.partNames[0] == "seat" && base.partNames[1] == "leg");
    CHECK(base.PartTriangles(0).size() == 12 && base.PartTriangles(1).size() == 12);
    CHECK(WrongPartShare(base) == 0.0f);
    // The seat's top faces and one of their edges, the leg's bottom corner.
    std::vector<int> seatTop;
    for (int t : FacesFacing(base, Vec3{0, 1, 0})) if (base.triPart[(std::size_t)t] == 0) seatTop.push_back(t);
    CHECK(seatTop.size() == 2);
    ModelOpSelection top; top.faces = seatTop;
    ModelOpSelection edge;
    for (int k = 0; k < 3 && edge.edges.empty(); ++k) {
        const int a = base.triangles[(std::size_t)seatTop[0] * 3 + k], b = base.triangles[(std::size_t)seatTop[0] * 3 + (k + 1) % 3];
        const Vec3 d = base.vertices[(std::size_t)a] - base.vertices[(std::size_t)b];
        if ((d.x == 0.0f) != (d.z == 0.0f)) edge.edges.push_back({a, b});
    }
    ModelOpSelection corner; corner.corners = {base.triangles[(std::size_t)seatTop[0] * 3]};
    Mesh cutter = Mesh::Sphere(0.3f, 12, 16);
    for (Vec3& v : cutter.vertices) v = v + Vec3{0.5f, 1.1f, 0.5f};
    cutter.SetWholePart("cutter");
    struct Case { const char* op; ModelOpArgs args; ModelOpSelection picked; float allowWrong; bool mayKeep = false; };
    std::vector<Case> cases = {
        {"push_out", ModelOpArgs().Set("distance", 0.2), top, 0.0f},
        {"inset", ModelOpArgs().Set("width", 0.1), top, 0.0f},
        {"make_hole", ModelOpArgs(), top, 0.0f},
        {"delete_faces", ModelOpArgs(), top, 0.0f},
        {"flip", ModelOpArgs(), ModelOpSelection(), 0.0f},
        {"bevel_edges", ModelOpArgs().Set("width", 0.05).Set("segments", 2), edge, 0.0f},
        {"bevel_corners", ModelOpArgs().Set("width", 0.05), corner, 0.0f},
        {"loop_cut", ModelOpArgs().Set("cuts", 2), edge, 0.0f},
        {"poke", ModelOpArgs(), top, 0.0f},
        {"subdivide", ModelOpArgs(), ModelOpSelection(), 0.0f},
        {"subdivide_surface", ModelOpArgs().Set("levels", 1), ModelOpSelection(), 0.05f},
        {"smooth", ModelOpArgs().Set("amount", 0.2), ModelOpSelection(), 0.0f},
        {"hollow", ModelOpArgs().Set("thickness", 0.02), ModelOpSelection(), 0.0f},
        {"mirror", ModelOpArgs(), ModelOpSelection(), 0.0f},
        {"array", ModelOpArgs().Set("count", 3), ModelOpSelection(), 0.0f},
        {"radial_array", ModelOpArgs().Set("count", 3), ModelOpSelection(), 0.0f},
        {"weld", ModelOpArgs(), ModelOpSelection(), 0.0f, true},     // nothing to join on two closed boxes
        {"repair", ModelOpArgs(), ModelOpSelection(), 0.0f, true},
        {"simplify", ModelOpArgs().Set("keep", 0.5), ModelOpSelection(), 0.05f},
        {"quad_remesh", ModelOpArgs().Set("faces", 300), ModelOpSelection(), 0.05f},
        {"voxel_remesh", ModelOpArgs().Set("size", 0.05), ModelOpSelection(), 0.05f},
        {"boolean", ModelOpArgs().Set("operation", "join").Set("detail", 0.05).With(cutter), ModelOpSelection(), 0.05f},
        {"boolean", ModelOpArgs().Set("operation", "cut").Set("detail", 0.05).With(cutter), ModelOpSelection(), 0.05f},
    };
    for (const Case& c : cases) {
        Mesh m = base;
        const ModelOpResult r = RunModelOp(m, c.op, c.args, c.picked);
        const float wrong = WrongPartShare(m);
        const bool ok = r.ok && (r.changed || c.mayKeep) && wrong >= 0.0f && wrong <= c.allowWrong + 1e-6f;
        if (!ok) std::printf("  %s: ok %d changed %d, wrong part share %.3f (%s)\n", c.op, (int)r.ok, (int)r.changed, (double)wrong, r.message.c_str());
        CHECK(ok);
        CHECK(m.FindPart("seat") >= 0 && m.FindPart("leg") >= 0);
        if (std::strcmp(c.op, "boolean") == 0 && c.args.words.size() && c.args.words[0].second == "join") {
            // The faces that came from the second model are in its part.
            const int cut = m.FindPart("cutter");
            int inCutter = 0;
            for (int t = 0; t < m.TriangleCount(); ++t) if (m.triPart[(std::size_t)t] == cut && Middle(m, t).y > 1.15f) ++inCutter;
            CHECK(cut >= 0 && inCutter > 0);
        }
    }

    // Joined, copied out, hidden and shown, a polygon round trip, the Model File text and the scene record.
    Mesh joined = base;
    Mesh third = Mesh::Cube(0.2f);
    third.SetWholePart("leg");   // the same name joins the same part
    joined.Combine(third);
    CHECK(joined.partNames.size() == 2 && joined.PartTriangles(joined.FindPart("leg")).size() == 24);
    Mesh cut = base;
    const Mesh off = cut.SeparateFaces(base.PartTriangles(1));
    CHECK(off.HasParts() && off.PartNameOf(0) == "leg" && cut.HasParts() && cut.TriangleCount() == 12 && cut.PartNameOf(0) == "seat");
    Mesh hid = base;
    hid.HideTriangles(base.PartTriangles(0));
    CHECK(hid.HasParts() && hid.PartNameOf(0) == "leg");
    hid.RevealHidden();
    CHECK(hid.HasParts() && WrongPartShare(hid) == 0.0f);
    const PolyMesh pm = PolyMesh::FromMesh(base);
    const Mesh back = pm.ToMesh();
    CHECK(WrongPartShare(back) == 0.0f && back.partNames == base.partNames);
    PolyMesh parsed;
    std::string why;
    CHECK(PolyMesh::Parse(pm.Serialize(), parsed, &why));
    CHECK(parsed.partNames == base.partNames && WrongPartShare(parsed.ToMesh()) == 0.0f);
    Mesh named = base;
    named.partNames[1] = "front left leg";   // a name with spaces survives the file
    PolyMesh pn;
    CHECK(PolyMesh::Parse(PolyMesh::FromMesh(named).Serialize(), pn, &why) && pn.partNames[1] == "front left leg");
    {
        Scene scene;
        GameObject* go = scene.CreateGameObject("Stool");
        auto* mr = go->AddComponent<MeshRenderer>();
        mr->mesh = named;
        const std::string text = SceneSerializer::Serialize(scene);
        Scene again;
        CHECK(SceneSerializer::Deserialize(again, text, &why));
        GameObject* g2 = again.Find("Stool");
        auto* mr2 = g2 ? g2->GetComponent<MeshRenderer>() : nullptr;
        CHECK(mr2 && mr2->mesh.HasParts() && mr2->mesh.partNames == named.partNames && mr2->mesh.triPart == named.triPart);
    }
    // A model with no parts stays without them: nothing is added to it.
    Mesh plain = Mesh::Cube(1.0f);
    CHECK(RunModelOp(plain, "subdivide").ok && plain.triPart.empty() && plain.partNames.empty());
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
    InsetNeverTurnsInsideOut();
    SubdivideReportsTheRightFaces();
    BooleanSaysTheBlockSizeItUsed();
    BigModelsAreNotRefusedOnAGuess();
    WeldNeverEmptiesTheModel();
    ShapeButtonsAndRowsAreOneThing();
    PartsGoWithEveryOperation();
    TEST_MAIN_RESULT();
}
