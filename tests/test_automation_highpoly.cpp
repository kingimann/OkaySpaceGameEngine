// Low poly to high poly and back (docs/design/automation_capabilities.md, rows M-50 to M-58), each checked on its RESULT:
//   - smooth subdivision keeps creased edges sharp (measured: the edge stays a straight line of corners, the volume and
//     size stay the box's), keeps the picture wrap and seams, and reaches millions of triangles within the high budget;
//   - multiresolution: detail sculpted at the top follows a change made to the base; middle-level edits reach the top;
//     apply / delete higher / off; the stack is saved with the scene and read back;
//   - sculpting: every brush's number at a hand-worked point, falloff curves, layer height, the mask, symmetry, a stroke
//     along a path, a stroke on more than a million triangles under a stated time, dynamic detail that stays closed;
//   - detail generators: noise layers, a height picture, panel lines, bevel profile;
//   - back down: model.to_game_ready gives the asked face count within 10%, baked maps with real detail, LODs, sound;
//   - the high-detail checks find self-intersections, spikes and thin triangles, and pass clean sculpts.
// With OKAY_SHOT_DIR set, the low block, the sculpt and the game model are saved there from several sides (never in the repo).
#include "test_framework.hpp"

#include "AutomationEditor.hpp"
#include "okay/Automation/Automation.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Graphics/Image.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Modeling/Multires.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include "okay/Modeling/Sculpt.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace okay;
using namespace okay::modeling;
using automation::Result;
using json::Value;

namespace {

using Clock = std::chrono::steady_clock;
double Secs(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

Value J(const std::string& text) {
    Value parsed;
    std::string error;
    const bool read = json::Parse(text, parsed, &error);
    CHECK(read);
    if (!read) std::printf("  the test's JSON does not parse (%s): %s\n", error.c_str(), text.c_str());
    return parsed;
}
float Volume(const Mesh& m) { return MeasureMesh(m).volume; }
Vec3 SizeOf(const Mesh& m) { Vec3 lo, hi; m.Bounds(lo, hi); return hi - lo; }
bool Closed(const Mesh& m) { const auto t = m.Topology(); return t.boundaryEdges == 0 && t.nonManifoldEdges == 0; }
ModelOpResult Op(Mesh& m, const char* id, ModelOpArgs args = ModelOpArgs(), ModelOpSelection sel = ModelOpSelection()) {
    const ModelOpResult r = RunModelOp(m, id, args, sel);
    if (!r.ok) std::cout << "  (" << id << ": " << r.message << ")\n";
    return r;
}
// A flat n x n grid of quads (two triangles each) on y = 0 from -half to +half, facing up, with UVs 0..1.
Mesh Grid(int n, float half) {
    Mesh m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const float u = (float)i / (float)n, v = (float)j / (float)n;
            m.vertices.push_back(Vec3{-half + 2 * half * u, 0, -half + 2 * half * v});
            m.uvs.push_back(Vec2{u, v});
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
            m.triangles.insert(m.triangles.end(), {a, c, b, b, c, d});   // counter-clockwise seen from +y
        }
    m.ComputeSmoothNormals();
    return m;
}
int At(const Mesh& m, const Vec3& p) {
    for (std::size_t i = 0; i < m.vertices.size(); ++i) if ((m.vertices[i] - p).Magnitude() < 1e-4f) return (int)i;
    return -1;
}
// The highest corner near the y axis (|x|, |z| under `near`).
float TopNearAxis(const Mesh& m, float near) {
    float y = -1e30f;
    for (const Vec3& v : m.vertices) if (std::fabs(v.x) < near && std::fabs(v.z) < near) y = std::fmax(y, v.y);
    return y;
}
// How far out a box edge reaches at its middle: the largest sx * x + sy * y of the corners with |z| < 0.05.
float EdgeReach(const Mesh& m, float sx, float sy) {
    float best = -1e30f;
    for (const Vec3& v : m.vertices) if (std::fabs(v.z) < 0.05f) best = std::fmax(best, sx * v.x + sy * v.y);
    return best;
}
// A smooth sphere of about a million triangles: the 16 x 32 UV sphere welded into quads, five levels of Catmull-Clark.
Mesh MillionSphere() {
    PolyMesh pm = PolyMesh::FromMesh(Mesh::Sphere(1.0f, 16, 32));
    return CatmullClark(pm, 5, Mesh::kMaxDetailTriangles).ToMesh();
}
const char* ShotDir() { const char* d = std::getenv("OKAY_SHOT_DIR"); return d && *d ? d : nullptr; }
std::string F(float v) { char b[32]; std::snprintf(b, sizeof b, "%.4f", (double)v); return b; }

struct Driver {
    okay::editor::EditorState ed;
    oked::automation::EditorHost host{ed, "headless"};
    Result Run(const std::string& command, const std::string& json = "{}") {
        const Value args = J(json);
        Result answer = automation::Commands().Run(host, command, args);
        if (!answer.ok) std::printf("  (%s refused: %s %s)\n", command.c_str(), answer.error.code.c_str(), answer.error.message.c_str());
        return answer;
    }
    Mesh* MeshOf(const std::string& name) {
        GameObject* g = ed.scene().Find(name);
        auto* mr = g ? g->GetComponent<MeshRenderer>() : nullptr;
        return mr ? &mr->mesh : nullptr;
    }
};

// ---- 1. Subdivision with control ------------------------------------------------------------------------------------
void Subdivision() {
    RUN_SUITE("Smooth subdivision: creases stay sharp, picture wrap and seams carry on, millions of triangles");
    TEST_STEP("subdivision");
    const Mesh box = Mesh::Cube(1.0f);
    Mesh plain = box;
    CHECK(Op(plain, "subdivide_surface", ModelOpArgs().Set("levels", 4)).ok);
    CHECK(Volume(plain) < 0.75f && Closed(plain));                       // a plain cube rounds off and shrinks

    // Every edge creased (by angle, weight 1): four levels later it is still exactly the box.
    Mesh sharp = box;
    const ModelOpResult cr = Op(sharp, "crease", ModelOpArgs().Set("angle", 30.0).Set("weight", 1.0));
    CHECK(cr.ok && sharp.creases.size() == 12);
    CHECK(Op(sharp, "subdivide_surface", ModelOpArgs().Set("levels", 4)).ok);
    CHECK_NEAR(Volume(sharp), 1.0, 1e-3);
    CHECK_NEAR(SizeOf(sharp).x, 1.0, 1e-4);
    CHECK_NEAR(SizeOf(sharp).y, 1.0, 1e-4);
    CHECK(Closed(sharp) && sharp.TriangleCount() == 6 * 256 * 2);
    // Sharp at the crease, measured: the edge x = y = 0.5 is a straight line of 2^4 + 1 corners, and the corner is there.
    auto onEdge = [](const Mesh& m) {
        std::vector<long> seen;
        for (const Vec3& v : m.vertices) if (std::fabs(v.x - 0.5f) < 1e-5f && std::fabs(v.y - 0.5f) < 1e-5f) seen.push_back(std::lround(v.z * 1e4));
        std::sort(seen.begin(), seen.end());
        seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
        return (int)seen.size();
    };
    CHECK(onEdge(sharp) == 17);
    CHECK(onEdge(plain) == 0);
    CHECK(At(sharp, Vec3{0.5f, 0.5f, 0.5f}) >= 0);
    std::printf("  creased box after 4 levels: volume %.5f (plain %.5f), edge reach %.4f (plain %.4f)\n", Volume(sharp), Volume(plain), EdgeReach(sharp, 1, 1), EdgeReach(plain, 1, 1));
    // The same with the subdivision's own "keep hard edges" angle.
    Mesh hard = box;
    CHECK(Op(hard, "subdivide_surface", ModelOpArgs().Set("levels", 3).Set("hard_angle", 30.0)).ok);
    CHECK_NEAR(Volume(hard), 1.0, 1e-3);
    // A soft crease (weight 0.1 = sharp for one level) ends between the two.
    Mesh soft = box;
    CHECK(Op(soft, "crease", ModelOpArgs().Set("angle", 30.0).Set("weight", 0.1)).ok);
    CHECK(Op(soft, "subdivide_surface", ModelOpArgs().Set("levels", 4)).ok);
    CHECK(Volume(soft) > Volume(plain) + 0.02f && Volume(soft) < 0.99f);
    // Picked edges only: one top edge (x = y = 0.5) creased; it reaches further out than the edge across (x = -0.5).
    Mesh one = box;
    ModelOpSelection pick;
    for (int t = 0; t < one.TriangleCount() && pick.edges.empty(); ++t)
        for (int k = 0; k < 3; ++k) {
            const int a = one.triangles[(std::size_t)t * 3 + k], b = one.triangles[(std::size_t)t * 3 + (k + 1) % 3];
            const Vec3 pa = one.vertices[(std::size_t)a], pb = one.vertices[(std::size_t)b];
            if (pa.x > 0.4f && pb.x > 0.4f && pa.y > 0.4f && pb.y > 0.4f) { pick.edges.push_back({a, b}); break; }
        }
    CHECK(Op(one, "crease", ModelOpArgs().Set("weight", 1.0), pick).ok && one.creases.size() == 1);
    CHECK(Op(one, "subdivide_surface", ModelOpArgs().Set("levels", 3)).ok);
    std::printf("  one creased edge: reach %.4f, the edge across %.4f\n", EdgeReach(one, 1, 1), EdgeReach(one, -1, 1));
    CHECK(EdgeReach(one, 1, 1) > EdgeReach(one, -1, 1) + 0.1f);
    Mesh none = box;
    CHECK(!RunModelOp(none, "crease", ModelOpArgs().Set("weight", 1.0)).ok);   // nothing picked and no angle

    // Picture wrap: a wrapped box keeps UVs inside the square; a seam goes on along both halves of its edge.
    Mesh wrapped = box;
    CHECK(Op(wrapped, "unwrap").ok && wrapped.HasUVs());
    CHECK(Op(wrapped, "subdivide_surface", ModelOpArgs().Set("levels", 2)).ok && wrapped.HasUVs());
    bool inside = true;
    for (const Vec2& t : wrapped.uvs) if (t.x < -1e-4f || t.x > 1.0001f || t.y < -1e-4f || t.y > 1.0001f) inside = false;
    CHECK(inside);
    PolyMesh seamed = PolyMesh::FromMesh(box);
    const auto e0 = seamed.Edges()[0];
    seamed.SetSeam(e0.a, e0.b, true);
    CHECK(CatmullClark(seamed, 1).seams.size() == 2 && CatmullClark(seamed, 2).seams.size() == 4);

    // Millions: a 24 x 48 sphere, five levels, about 2.3 million triangles (over the 1.5 million game budget).
    {
        Mesh ball = Mesh::Sphere(1.0f, 24, 48);
        const int start = ball.TriangleCount();
        auto t0 = Clock::now();
        const ModelOpResult big = Op(ball, "subdivide_surface", ModelOpArgs().Set("levels", 5));
        const double secs = Secs(t0);
        std::printf("  subdivide_surface to %d triangles: %.2f s (%s)\n", ball.TriangleCount(), secs, big.message.c_str());
        CHECK(big.ok && ball.TriangleCount() > 2000000 && ball.TriangleCount() <= Mesh::kMaxDetailTriangles && Closed(ball));
        CHECK(secs < 60.0);
        Mesh over = Mesh::Sphere(1.0f, 24, 48);
        const ModelOpResult no = RunModelOp(over, "subdivide_surface", ModelOpArgs().Set("levels", 6));
        CHECK(!no.ok && no.message.find("budget") != std::string::npos && over.TriangleCount() == start);
        // Simplify may work on a sculpt above the game budget and bring it under.
        t0 = Clock::now();
        const ModelOpResult down = Op(ball, "simplify", ModelOpArgs().Set("triangles", 20000));
        std::printf("  simplify of the 2.3 million: %.2f s to %d triangles\n", Secs(t0), ball.TriangleCount());
        CHECK(down.ok && ball.TriangleCount() <= 20000);
    }
}

// ---- 2. Multiresolution ---------------------------------------------------------------------------------------------
void Multiresolution() {
    RUN_SUITE("Multiresolution: detail follows the base, middle edits reach the top, saved with the scene");
    TEST_STEP("multires");
    Mesh m = Mesh::Cube(1.0f);
    MultiresReport r = MultiresAddLevels(m, 3);
    CHECK(r.ok && m.multires && m.multires->levels == 3 && m.multires->shown == 3 && m.TriangleCount() == 6 * 64 * 2);
    if (!m.multires) return;
    const float top0 = TopNearAxis(m, 0.05f);
    // Sculpt a bump on top at the top level.
    SculptStrokeOptions o; o.brush = SculptBrushKind::Draw; o.radius = 0.25f; o.strength = 0.1f;
    CHECK(SculptStroke(m, {Vec3{0, top0, 0}}, o).ok);
    const float bump = TopNearAxis(m, 0.05f) - top0;
    CHECK(bump > 0.09f && bump < 0.11f);
    // Down to the base: it is the plain box again (8 corners), the bump is not shown there.
    r = MultiresShow(m, 0);
    CHECK(r.ok && m.multires->shown == 0 && m.multires->base.verts.size() == 8 && std::fabs(SizeOf(m).y - 1.0f) < 1e-5f);
    // Change the big shape at the base: the top half goes up by 1 (the box twice as tall).
    for (Vec3& v : m.vertices) if (v.y > 0) v.y += 1.0f;
    r = MultiresShow(m, 3);
    CHECK(r.ok);
    const PolyMesh smooth = CatmullClark(m.multires->base, 3);         // the new smooth top without detail
    float smoothTop = -1e30f;
    for (const Vec3& v : smooth.verts) if (std::fabs(v.x) < 0.05f && std::fabs(v.z) < 0.05f) smoothTop = std::fmax(smoothTop, v.y);
    const float top1 = TopNearAxis(m, 0.05f);
    std::printf("  multires: bump %.4f before, %.4f over the new smooth top after the base edit\n", bump, top1 - smoothTop);
    CHECK(smoothTop > top0 + 0.4f);                                     // the shape really changed
    CHECK(std::fabs((top1 - smoothTop) - bump) < 0.1f * bump);          // and the detail followed it
    // A middle-level edit reaches the top: pull one corner of level 1 out by 0.3; the top moves near it, not far away.
    const Mesh topBefore = m;
    r = MultiresShow(m, 1);
    CHECK(r.ok);
    int far = 0;
    for (std::size_t i = 0; i < m.vertices.size(); ++i) if (m.vertices[i].x > m.vertices[(std::size_t)far].x) far = (int)i;
    const Vec3 farAt = m.vertices[(std::size_t)far];
    for (Vec3& v : m.vertices) if ((v - farAt).Magnitude() < 1e-6f) v.x += 0.3f;
    r = MultiresShow(m, 3);
    CHECK(r.ok && m.vertices.size() == topBefore.vertices.size());
    float nearMove = 0, farMove = 0;
    for (std::size_t i = 0; i < m.vertices.size() && i < topBefore.vertices.size(); ++i) {
        const float d = (m.vertices[i] - topBefore.vertices[i]).Magnitude();
        if ((topBefore.vertices[i] - farAt).Magnitude() < 0.4f) nearMove = std::fmax(nearMove, d);
        else if ((topBefore.vertices[i] - farAt).Magnitude() > 1.5f) farMove = std::fmax(farMove, d);
    }
    std::printf("  middle-level edit: top moved %.4f near it, %.6f far away\n", nearMove, farMove);
    CHECK(nearMove > 0.1f && farMove < 1e-4f);
    // Saved and read back as text.
    std::string err;
    Multires back;
    CHECK(MultiresFromText(MultiresToText(*m.multires), back, &err));
    CHECK(back.levels == 3 && back.detail.size() == m.multires->detail.size() && back.base.faces.size() == m.multires->base.faces.size());
    CHECK(!MultiresFromText("multires 2 0 0", back, &err));
    // Delete higher: show 1, drop 2 and 3.
    Mesh dh = m;
    CHECK(MultiresShow(dh, 1).ok && MultiresDeleteHigher(dh).ok && dh.multires && dh.multires->levels == 1 && dh.TriangleCount() == 6 * 4 * 2);
    // A tool that changes the faces makes the levels stale: the next step says so and changes nothing.
    Mesh stale = m;
    CHECK(Op(stale, "push_out", ModelOpArgs().Set("distance", 0.1), ModelOpSelection{{0}, {}, {}}).ok);
    const int staleTris = stale.TriangleCount();
    r = MultiresShow(stale, 0);
    CHECK(!r.ok && r.message.find("off") != std::string::npos && stale.TriangleCount() == staleTris);
    CHECK(MultiresOff(stale).ok && !stale.multires);
    // Apply: the top is the model.
    const int topTris = m.TriangleCount();
    CHECK(MultiresApply(m).ok && !m.multires && m.TriangleCount() == topTris);
    // Through the operation table: add, show, refusals.
    Mesh viaOp = Mesh::Cube(1.0f);
    CHECK(Op(viaOp, "multires", ModelOpArgs().Set("action", "add").Set("levels", 2)).ok && viaOp.multires && viaOp.TriangleCount() == 6 * 16 * 2);
    CHECK(Op(viaOp, "multires", ModelOpArgs().Set("action", "show").Set("level", 0)).ok && viaOp.multires && viaOp.multires->shown == 0);
    CHECK(!RunModelOp(viaOp, "multires", ModelOpArgs().Set("action", "show").Set("level", 5)).ok);
    CHECK(!RunModelOp(viaOp, "multires", ModelOpArgs().Set("action", "add").Set("levels", 8)).ok);   // over the budget

    // Saved with the scene: a box with levels and a sculpted bump comes back with the same stack and can step down.
    Driver d;
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"Clay"})").ok);
    CHECK(d.Run("model.apply", R"({"object":"Clay","op":"multires","args":{"action":"add","levels":2},"check":false})").ok);
    const Mesh* clay = d.MeshOf("Clay");
    CHECK(clay && clay->multires);
    if (!clay || !clay->multires) return;
    CHECK(d.Run("model.sculpt", R"({"object":"Clay","path":[[0,)" + F(TopNearAxis(*clay, 0.1f)) + R"(,0]],"brush":"draw","radius":0.3,"strength":0.05})").ok);
    const std::string text = SceneSerializer::Serialize(d.ed.scene());
    CHECK(text.find("meshmultires multires 1") != std::string::npos);
    Scene loaded;
    CHECK(SceneSerializer::Deserialize(loaded, text, &err));
    GameObject* g = loaded.Find("Clay");
    auto* mr = g ? g->GetComponent<MeshRenderer>() : nullptr;
    CHECK(mr && mr->mesh.multires && mr->mesh.multires->levels == 2 && mr->mesh.vertices.size() == clay->vertices.size());
    if (mr && mr->mesh.multires) {
        CHECK(MultiresShow(mr->mesh, 2).ok);                            // the stroke made before saving is taken in now
        CHECK(std::fabs(TopNearAxis(mr->mesh, 0.05f) - TopNearAxis(*clay, 0.05f)) < 1e-4f);
        CHECK(MultiresShow(mr->mesh, 0).ok && mr->mesh.TriangleCount() == 12);
    }
}

// ---- 3. Sculpting -----------------------------------------------------------------------------------------------------
void Sculpting() {
    RUN_SUITE("Sculpting: brushes, falloff, layer, mask, symmetry, paths, a million triangles, dynamic detail");
    TEST_STEP("sculpt");
    // Falloff curves at t = 0.75 (distance 0.25 of a radius of 1).
    CHECK_NEAR(SculptWeight(SculptFalloff::Smooth, 0.25f, 1.0f), 0.84375, 1e-5);
    CHECK_NEAR(SculptWeight(SculptFalloff::Linear, 0.25f, 1.0f), 0.75, 1e-6);
    CHECK_NEAR(SculptWeight(SculptFalloff::Sharp, 0.25f, 1.0f), 0.5625, 1e-6);
    CHECK_NEAR(SculptWeight(SculptFalloff::Root, 0.25f, 1.0f), std::sqrt(0.75), 1e-6);
    CHECK_NEAR(SculptWeight(SculptFalloff::Sphere, 0.25f, 1.0f), std::sqrt(1 - 0.0625), 1e-6);
    CHECK_NEAR(SculptWeight(SculptFalloff::Constant, 0.25f, 1.0f), 1.0, 1e-6);
    CHECK(SculptWeight(SculptFalloff::Constant, 1.0f, 1.0f) == 0.0f);
    CHECK(SculptBrushFromWord("clay") == 6 && std::string(SculptBrushWord(SculptBrushKind::Layer)) == "layer" && SculptBrushFromWord("paint") == -1);

    const Mesh flat = Grid(40, 1.0f);                                    // corners every 0.05
    const int centre = At(flat, Vec3{0, 0, 0}), side = At(flat, Vec3{0.25f, 0, 0});
    CHECK(centre >= 0 && side >= 0);
    if (centre < 0 || side < 0) return;
    auto stroke = [&](SculptBrushKind b, float r, float s, std::vector<Vec3> path, SculptFalloff f = SculptFalloff::Smooth, float spacing = 0.25f) {
        Mesh m = flat;
        SculptStrokeOptions o; o.brush = b; o.radius = r; o.strength = s; o.falloff = f; o.spacing = spacing;
        const SculptStrokeReport rep = SculptStroke(m, path, o);
        CHECK(rep.ok);
        return m;
    };
    // Draw: the middle rises by the strength, a corner at half the radius by s(0.5) = 0.5 of it.
    Mesh m = stroke(SculptBrushKind::Draw, 0.5f, 0.1f, {Vec3{0, 0, 0}});
    CHECK_NEAR(m.vertices[(std::size_t)centre].y, 0.1, 1e-5);
    CHECK_NEAR(m.vertices[(std::size_t)side].y, 0.05, 1e-5);
    m = stroke(SculptBrushKind::Draw, 0.5f, 0.1f, {Vec3{0, 0, 0}}, SculptFalloff::Linear);
    CHECK_NEAR(m.vertices[(std::size_t)side].y, 0.05, 1e-5);
    m = stroke(SculptBrushKind::Draw, 0.5f, 0.1f, {Vec3{0, 0, 0}}, SculptFalloff::Sharp);
    CHECK_NEAR(m.vertices[(std::size_t)side].y, 0.025, 1e-5);
    // Layer: four dabs over one place stay at the layer height; draw adds up.
    m = stroke(SculptBrushKind::Layer, 0.5f, 0.05f, {Vec3{0, 0, 0}, Vec3{0.015f, 0, 0}}, SculptFalloff::Smooth, 0.01f);
    CHECK_NEAR(m.vertices[(std::size_t)centre].y, 0.05, 1e-3);
    m = stroke(SculptBrushKind::Draw, 0.5f, 0.05f, {Vec3{0, 0, 0}, Vec3{0.015f, 0, 0}}, SculptFalloff::Smooth, 0.01f);
    CHECK(m.vertices[(std::size_t)centre].y > 0.12f);
    // Clay: builds up toward a plane 0.05 over the surface; never past it.
    m = stroke(SculptBrushKind::Clay, 0.5f, 0.05f, {Vec3{0, 0, 0}});
    CHECK(m.vertices[(std::size_t)centre].y > 0.04f && m.vertices[(std::size_t)centre].y <= 0.0501f);
    // Crease: the middle goes down, the sides are drawn in toward it.
    m = stroke(SculptBrushKind::Crease, 0.5f, 0.02f, {Vec3{0, 0, 0}});
    CHECK_NEAR(m.vertices[(std::size_t)centre].y, -0.02, 1e-5);
    CHECK_NEAR(m.vertices[(std::size_t)side].x, 0.1875, 1e-5);
    CHECK_NEAR(m.vertices[(std::size_t)side].y, -0.01, 1e-5);
    // Grab and pinch keep their old numbers (Mesh::SculptBrush runs through the same engine).
    m = stroke(SculptBrushKind::Grab, 1.0f, 0.2f, {Vec3{0, 0, 0}});
    CHECK_NEAR(m.vertices[(std::size_t)centre].y, 0.2, 1e-5);
    m = flat;
    m.SculptBrush(Vec3{0, 0, 0}, Vec3{0, 1, 0}, 1.0f, 1.0f, 4);
    CHECK_NEAR(m.vertices[(std::size_t)side].x, 0.25f * (1 - 0.84375f), 1e-5);

    // Mask: hold a spot, then a big draw moves everything else.
    m = flat;
    { SculptStrokeOptions o; o.brush = SculptBrushKind::Mask; o.radius = 0.2f; o.strength = 1.0f; o.falloff = SculptFalloff::Constant;
      CHECK(SculptStroke(m, {Vec3{0.5f, 0, 0}}, o).ok); }
    CHECK(m.sculptMask.size() == m.vertices.size());
    const int held = At(flat, Vec3{0.5f, 0, 0});
    if (m.sculptMask.size() == m.vertices.size()) CHECK(m.sculptMask[(std::size_t)held] == 1.0f && m.sculptMask[(std::size_t)centre] == 0.0f);
    { SculptStrokeOptions o; o.brush = SculptBrushKind::Draw; o.radius = 3.0f; o.strength = 0.1f; CHECK(SculptStroke(m, {Vec3{0, 0, 0}}, o).ok); }
    CHECK(m.vertices[(std::size_t)held].y == 0.0f && m.vertices[(std::size_t)centre].y > 0.09f);
    CHECK(Op(m, "sculpt_mask", ModelOpArgs().Set("action", "invert")).ok && m.sculptMask.size() == m.vertices.size() && m.sculptMask[(std::size_t)held] == 0.0f);
    CHECK(Op(m, "sculpt_mask", ModelOpArgs().Set("action", "clear")).ok && m.sculptMask.empty());
    CHECK(Op(m, "sculpt_mask", ModelOpArgs().Set("action", "facing").Set("dir_y", 1.0).Set("within", 30.0)).ok && m.sculptMask.size() == m.vertices.size());

    // Symmetry across x = 0: a stroke at x = 0.3 moves x = -0.3 the same.
    m = flat;
    { SculptStrokeOptions o; o.brush = SculptBrushKind::Draw; o.radius = 0.2f; o.strength = 0.05f; o.symmetryAxis = 0; CHECK(SculptStroke(m, {Vec3{0.3f, 0, 0.1f}}, o).ok); }
    CHECK_NEAR(m.vertices[(std::size_t)At(flat, Vec3{-0.3f, 0, 0.1f})].y, m.vertices[(std::size_t)At(flat, Vec3{0.3f, 0, 0.1f})].y, 1e-5);
    CHECK(m.vertices[(std::size_t)At(flat, Vec3{-0.3f, 0, 0.1f})].y > 0.04f);

    // A path: dabs every quarter radius along a 1-unit line.
    m = flat;
    { SculptStrokeOptions o; o.brush = SculptBrushKind::Draw; o.radius = 0.1f; o.strength = 0.01f;
      const SculptStrokeReport rep = SculptStroke(m, {Vec3{-0.5f, 0, 0}, Vec3{0.5f, 0, 0}}, o);
      CHECK(rep.ok && rep.dabs >= 40 && rep.dabs <= 42);
      CHECK(m.vertices[(std::size_t)At(flat, Vec3{-0.25f, 0, 0})].y > 0.01f && m.vertices[(std::size_t)At(flat, Vec3{0, 0, 0.5f})].y == 0.0f); }
    // Refusals: no path, a zero radius, a NaN.
    { Mesh n = flat; SculptStrokeOptions o; CHECK(!SculptStroke(n, {}, o).ok); o.radius = 0; CHECK(!SculptStroke(n, {Vec3{0, 0, 0}}, o).ok);
      o.radius = 0.1f; o.strength = NAN; CHECK(!SculptStroke(n, {Vec3{0, 0, 0}}, o).ok); }
    // Through the table: a line stroke with the clay brush and a falloff.
    m = flat;
    const ModelOpResult tr = Op(m, "sculpt", ModelOpArgs().Set("mode", "clay").Set("stroke", "line").Set("centre_x", -0.5).Set("centre_y", 0.0).Set("end_x", 0.5).Set("end_y", 0.0)
                                                 .Set("radius", 0.1).Set("strength", 0.01).Set("falloff", "sphere"));
    CHECK(tr.ok && m.vertices[(std::size_t)centre].y > 0.005f);

    // A million triangles: a stroke along a 1.2-unit arc over the top of the sphere.
    {
        Mesh big = MillionSphere();
        CHECK(big.TriangleCount() >= 1000000);
        std::vector<Vec3> path;
        for (int i = 0; i < 20; ++i) { const float a = -0.6f + 1.2f * (float)i / 19.0f; path.push_back(Vec3{std::sin(a), std::cos(a), 0}); }
        SculptStrokeOptions o; o.brush = SculptBrushKind::Draw; o.radius = 0.1f; o.strength = 0.004f;
        const SculptStrokeReport rep = SculptStroke(big, path, o);
        std::printf("  stroke of %d dabs on %d triangles: set-up %.2f s, dabs %.2f s, total %.2f s; %d corners moved\n",
                    rep.dabs, rep.trianglesBefore, rep.setupSeconds, rep.dabSeconds, rep.totalSeconds, rep.moved);
        CHECK(rep.ok && rep.dabs > 40 && rep.moved > 1000);
        CHECK(rep.totalSeconds < 15.0);                                  // stated limit for the -O1 test build
        CHECK(rep.dabSeconds < 5.0);
    }

    // Dynamic detail on a coarse ball: triangles are added under the brush only, and it stays closed.
    {
        Mesh ball = Mesh::Sphere(1.0f, 8, 12);
        const int before = ball.TriangleCount();
        SculptStrokeOptions o; o.brush = SculptBrushKind::Draw; o.radius = 0.4f; o.strength = 0.01f; o.detail = 0.06f;
        const SculptStrokeReport rep = SculptStroke(ball, {Vec3{-0.3f, 0.95f, 0}, Vec3{0.3f, 0.95f, 0}}, o);
        std::printf("  dynamic detail: %s\n", rep.message.c_str());
        CHECK(rep.ok && rep.split > 50 && ball.TriangleCount() > before * 3);
        CHECK(Closed(ball));
        // Edges near the stroke are at most about the detail size; far ones (the bottom) kept their length.
        float worstNear = 0, longestFar = 0;
        for (int t = 0; t < ball.TriangleCount(); ++t)
            for (int k = 0; k < 3; ++k) {
                const Vec3 a = ball.vertices[(std::size_t)ball.triangles[(std::size_t)t * 3 + k]], b = ball.vertices[(std::size_t)ball.triangles[(std::size_t)t * 3 + (k + 1) % 3]];
                const float len = (a - b).Magnitude();
                if (std::fabs(a.x) < 0.25f && std::fabs(a.z) < 0.15f && a.y > 0.8f && std::fabs(b.x) < 0.25f && std::fabs(b.z) < 0.15f && b.y > 0.8f) worstNear = std::fmax(worstNear, len);
                if (a.y < -0.5f && b.y < -0.5f) longestFar = std::fmax(longestFar, len);
            }
        std::printf("  dynamic detail: longest edge under the stroke %.4f (detail 0.06), far away %.4f\n", worstNear, longestFar);
        CHECK(worstNear > 0 && worstNear < 0.06f * 1.6f);
        CHECK(longestFar > 0.2f);
        MeshCheckLimits lim; lim.highDetail = true;
        const MeshCheckReport chk = CheckMesh(ball, lim);
        CHECK(chk.Find("self_intersections") && chk.Find("self_intersections")->passed && chk.Find("open_edges")->passed && chk.Find("shared_edges")->passed);
        // Through the table, and refused when the detail is far too small for the brush.
        Mesh viaOp = Mesh::Sphere(1.0f, 8, 12);
        CHECK(Op(viaOp, "sculpt", ModelOpArgs().Set("mode", "inflate").Set("centre_y", 1.0).Set("radius", 0.4).Set("strength", 0.01).Set("detail", 0.08)).ok);
        CHECK(viaOp.TriangleCount() > Mesh::Sphere(1.0f, 8, 12).TriangleCount() && Closed(viaOp));
        CHECK(!RunModelOp(viaOp, "sculpt", ModelOpArgs().Set("centre_y", 1.0).Set("radius", 0.4).Set("detail", 0.0001)).ok);
    }
}

// ---- 4. Detail generators --------------------------------------------------------------------------------------------
void DetailGenerators() {
    RUN_SUITE("Detail: noise layers, a height picture, panel lines, bevel shape");
    TEST_STEP("detail");
    Mesh ball = Mesh::Sphere(1.0f, 16, 24);
    CHECK(Op(ball, "subdivide_surface", ModelOpArgs().Set("levels", 2)).ok);
    Mesh one = ball, same = ball, layered = ball, ridged = ball;
    CHECK(Op(one, "displace", ModelOpArgs().Set("amount", 0.05).Set("frequency", 3.0).Set("seed", 4)).ok);
    same.Displace(0.05f, 3.0f, 4);                                        // the old single layer, exactly
    bool equal = one.vertices.size() == same.vertices.size();
    for (std::size_t i = 0; equal && i < one.vertices.size(); ++i) equal = (one.vertices[i] - same.vertices[i]).Magnitude() == 0.0f;
    CHECK(equal);
    CHECK(Op(layered, "displace", ModelOpArgs().Set("amount", 0.05).Set("frequency", 3.0).Set("seed", 4).Set("layers", 4).Set("roughness", 0.5)).ok);
    CHECK(Op(ridged, "displace", ModelOpArgs().Set("amount", 0.05).Set("frequency", 3.0).Set("seed", 4).Set("layers", 3).Set("style", "ridged")).ok);
    float dl = 0, dr = 0;
    for (std::size_t i = 0; i < one.vertices.size(); ++i) { dl = std::fmax(dl, (layered.vertices[i] - one.vertices[i]).Magnitude()); dr = std::fmax(dr, (ridged.vertices[i] - one.vertices[i]).Magnitude()); }
    CHECK(dl > 1e-3f && dr > 1e-3f && Closed(layered) && Closed(ridged));

    // Height picture: left half white, right half black, mid grey 0.5, amount 0.1: left up 0.05, right down 0.05.
    const Mesh grid0 = Grid(40, 1.0f);
    Mesh grid = grid0;
    Image img(64, 64);
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) img.SetPixel(x, y, x < 32 ? Color{1, 1, 1, 1} : Color{0, 0, 0, 1});
    const int moved = SculptDisplaceImage(grid, img, 0.1f, 0.5f);
    CHECK(moved > 1000);
    CHECK_NEAR(grid.vertices[(std::size_t)At(grid0, Vec3{-0.5f, 0, 0})].y, 0.05, 1e-3);
    CHECK_NEAR(grid.vertices[(std::size_t)At(grid0, Vec3{0.5f, 0, 0})].y, -0.05, 1e-3);
    Mesh noUv = Mesh::Sphere(1.0f, 8, 8);
    noUv.uvs.clear();
    CHECK(SculptDisplaceImage(noUv, img, 0.1f) == 0);

    // Panel line across x = 0: the corners on the line go 0.01 down, those 0.2 away stay.
    Mesh panel = grid0;
    CHECK(Op(panel, "panel_line", ModelOpArgs().Set("axis", "x").Set("position", 0.0).Set("depth", 0.01).Set("width", 0.06)).ok);
    CHECK_NEAR(panel.vertices[(std::size_t)At(grid0, Vec3{0, 0, 0.3f})].y, -0.01, 1e-5);
    CHECK(panel.vertices[(std::size_t)At(grid0, Vec3{0.2f, 0, 0.3f})].y == 0.0f);
    CHECK(!RunModelOp(panel, "panel_line", ModelOpArgs().Set("axis", "x").Set("position", 50.0)).ok);

    // Bevel shape: a flatter and a fuller round of the same edge give different volumes, both closed.
    auto bevelled = [](double profile) {
        Mesh b = Mesh::Cube(1.0f);
        ModelOpSelection sel;
        for (int t = 0; t < b.TriangleCount() && sel.edges.empty(); ++t)
            for (int k = 0; k < 3; ++k) {
                const int a = b.triangles[(std::size_t)t * 3 + k], c = b.triangles[(std::size_t)t * 3 + (k + 1) % 3];
                if (b.vertices[(std::size_t)a].y > 0.4f && b.vertices[(std::size_t)c].y > 0.4f && b.vertices[(std::size_t)a].x > 0.4f && b.vertices[(std::size_t)c].x > 0.4f) { sel.edges.push_back({a, c}); break; }
            }
        const ModelOpResult r = Op(b, "bevel_edges", ModelOpArgs().Set("width", 0.2).Set("segments", 4).Set("profile", profile), sel);
        CHECK(r.ok);
        return Volume(b);
    };
    const float flatter = bevelled(0.15), fuller = bevelled(0.9);
    std::printf("  bevel volume: profile 0.15 %.5f, profile 0.9 %.5f\n", flatter, fuller);
    CHECK(flatter < fuller - 1e-3f);
}

// ---- 5. Back down to game-ready, with pictures -----------------------------------------------------------------------
int FacesFromMessage(const std::string& msg) {   // "Rebuilt as N four-sided and M three-sided faces."
    int quads = -1, tris = 0;
    if (std::sscanf(msg.c_str(), "Rebuilt as %d four-sided and %d three-sided", &quads, &tris) < 1) return -1;
    return quads + tris;
}

void GameReady(const std::string& scratch) {
    RUN_SUITE("Back down: retopology to the asked count, baked maps with detail, LODs, sound; the high-detail checks");
    TEST_STEP("game ready");
    Driver d;
    const std::string project = scratch + "/project";
    std::error_code ec;
    fs::create_directories(fs::u8path(project + "/Assets"), ec);
    d.ed.setProjectDir(project);
    const char* shots = ShotDir();
    auto views = [&](const std::string& object, const char* stage) {
        if (!shots) return;
        const std::string folder = std::string(shots) + "/" + stage;
        CHECK(d.Run("model.views", R"({"object":")" + object + R"(","sides":["front","corner","top"],"text":false,"pixels":512,"folder":")" + folder + R"("})").ok);
    };
    // A low block: a box, its edges creased a little so subdivision rounds them only softly.
    CHECK(d.Run("model.shape", R"({"kind":"box","width":1.2,"height":1,"depth":0.8,"name":"Head","position":{"x":0,"y":0,"z":0}})").ok);
    views("Head", "1_low_block");
    CHECK(d.Run("model.apply", R"({"object":"Head","steps":[{"op":"crease","args":{"angle":30,"weight":0.2}},{"op":"subdivide_surface","args":{"levels":3}},
                                    {"op":"multires","args":{"action":"add","levels":4}}],"check":false})").ok);
    const Mesh* head = d.MeshOf("Head");
    CHECK(head && head->multires && head->TriangleCount() > 150000);
    if (!head) return;
    std::printf("  sculpt base: %d triangles\n", head->TriangleCount());
    Vec3 lo, hi;
    head->Bounds(lo, hi);
    const float front = hi.z - 0.01f, cy = (lo.y + hi.y) * 0.5f;
    auto pt = [&](float x, float y) { return "[" + F(x) + "," + F(cy + y) + "," + F(front) + "]"; };
    // Sculpt a face: a brow (clay along a line, mirrored), eye sockets (crease), a nose (draw), a chin (inflate), smoothing.
    Result r = d.Run("model.sculpt", R"({"object":"Head","brush":"clay","path":[)" + pt(0.05f, 0.2f) + "," + pt(0.4f, 0.2f) + R"(],"radius":0.12,"strength":0.03,"mirror":"x"})");
    CHECK(r.ok);
    if (r.ok) std::printf("  clay stroke: %s (%.3f s)\n", r.data.Get("message")->string.c_str(), r.data.Get("seconds")->number);
    CHECK(d.Run("model.sculpt", R"({"object":"Head","brush":"crease","path":[)" + pt(0.22f, 0.05f) + R"(],"radius":0.1,"strength":0.03,"mirror":"x"})").ok);
    CHECK(d.Run("model.sculpt", R"({"object":"Head","brush":"draw","path":[)" + pt(0, 0.05f) + "," + pt(0, -0.15f) + R"(],"radius":0.1,"strength":0.02})").ok);
    CHECK(d.Run("model.sculpt", R"({"object":"Head","brush":"inflate","path":[)" + pt(0, -0.3f) + R"(],"radius":0.15,"strength":0.02,"falloff":"sphere"})").ok);
    CHECK(d.Run("model.sculpt", R"({"object":"Head","brush":"smooth","path":[)" + pt(0, 0.2f) + "," + pt(0, -0.3f) + R"(],"radius":0.1,"strength":0.3})").ok);
    CHECK(d.Run("model.apply", R"({"object":"Head","op":"panel_line","args":{"axis":"y","position":)" + F(lo.y + 0.08f) + R"(,"depth":0.008,"width":0.015},"check":false})").ok);
    CHECK(!d.Run("model.sculpt", R"({"object":"Head","path":[]})").ok);
    CHECK(!d.Run("model.sculpt", R"({"object":"Head","path":[[0,0,0]],"radius":0})").ok);
    // The high-detail check: closed, no folds, no spikes.
    r = d.Run("model.check", R"({"object":"Head","limits":{"highDetail":true,"maxTriangles":4000000}})");
    CHECK(r.ok && r.data.Get("checks")->array.size() == 15);
    if (r.ok)
        for (const Value& row : r.data.Get("checks")->array) {
            const std::string code = row.Get("code")->string;
            if (code == "open_edges" || code == "shared_edges" || code == "self_intersections" || code == "spikes" || code == "inside_out") {
                CHECK(row.Get("passed")->boolean);
                if (!row.Get("passed")->boolean) std::printf("  %s: %s\n", code.c_str(), row.Get("message")->string.c_str());
            }
        }
    views("Head", "2_high_sculpt");
    const int highTris = d.MeshOf("Head")->TriangleCount();

    // Down to a game model of about 1500 faces, baked from the sculpt, with LODs.
    const auto t0 = Clock::now();
    r = d.Run("model.to_game_ready", R"({"object":"Head","faces":1500,"size":256})");
    std::printf("  to_game_ready: %.2f s\n", Secs(t0));
    CHECK(r.ok);
    if (!r.ok) return;
    const std::string lowName = r.data.Get("object")->string;
    CHECK(lowName == "Head Game");
    const Mesh* low = d.MeshOf(lowName);
    CHECK(low && !low->multires);
    if (!low) return;
    const Value* steps = r.data.Get("steps");
    CHECK(steps && steps->array.size() >= 6);
    int faces = -1;
    if (steps)
        for (const Value& s : steps->array)
            if (s.Get("command")->string == "model.apply" && s.Get("answer")->Get("steps"))
                faces = FacesFromMessage(s.Get("answer")->Get("steps")->array[0].Get("message")->string);
    std::printf("  game model: %d faces, %d triangles (from %d)\n", faces, low->TriangleCount(), highTris);
    CHECK(std::abs(faces - 1500) <= 150);                                // the asked count within 10%
    CHECK(low->HasUVs() && low->TriangleCount() <= 2 * 1650);
    GameObject* original = d.ed.scene().Find("Head");
    CHECK(original && !original->active);
    // The baked normal map has the sculpt in it: many texels differ from flat (0.5, 0.5, 1).
    GameObject* lg = d.ed.scene().Find(lowName);
    auto* lmr = lg ? lg->GetComponent<MeshRenderer>() : nullptr;
    CHECK(lmr && !lmr->normalMap.empty() && !lmr->heightMap.empty() && !lmr->aoMap.empty());
    if (lmr && !lmr->normalMap.empty()) {
        Image nm;
        std::string why;
        CHECK(nm.Load(lmr->normalMap, &why));
        int tilted = 0, covered = 0;
        for (int y = 0; y < nm.Height(); ++y)
            for (int x = 0; x < nm.Width(); ++x) {
                const Color c = nm.GetPixel(x, y);
                if (c.a < 0.5f) continue;
                ++covered;
                if (std::fabs(c.r - 0.5f) > 0.06f || std::fabs(c.g - 0.5f) > 0.06f) ++tilted;
            }
        std::printf("  normal map: %d of %d covered texels tilted\n", tilted, covered);
        CHECK(covered > 1000 && tilted > covered / 20);
        if (shots)
            for (const std::string& f : {lmr->normalMap, lmr->heightMap, lmr->aoMap})
                fs::copy_file(fs::u8path(f), fs::u8path(std::string(shots) + "/3_game_ready_" + fs::u8path(f).filename().generic_u8string()), fs::copy_options::overwrite_existing, ec);
    }
    auto* lod = lg ? lg->GetComponent<LODGroup>() : nullptr;
    CHECK(lod && lod->levels.size() == 4);
    const Value* check = r.data.Get("check");
    CHECK(check && check->Get("checks"));
    if (check && check->Get("checks"))
        for (const Value& row : check->Get("checks")->array) {
            const std::string code = row.Get("code")->string;
            if (code == "open_edges" || code == "shared_edges" || code == "triangle_budget") {
                CHECK(row.Get("passed")->boolean);
                if (!row.Get("passed")->boolean) std::printf("  game model %s: %s\n", code.c_str(), row.Get("message")->string.c_str());
            }
        }
    views(lowName, "3_game_ready");
    CHECK(!d.Run("model.to_game_ready", R"({"object":"Head","faces":3})").ok);
    CHECK(!d.Run("model.to_game_ready", R"({"object":"Nobody"})").ok);

    // Simplify as the other way down.
    CHECK(d.Run("object.set_active", R"({"object":"Head","active":true})").ok);
    r = d.Run("model.to_game_ready", R"({"object":"Head","faces":1000,"method":"simplify","name":"Head Simple","lods":false,"size":64,"maps":["normal"]})");
    CHECK(r.ok && d.MeshOf("Head Simple") && d.MeshOf("Head Simple")->TriangleCount() <= 2000);
}

// ---- 6. The high-detail checks ----------------------------------------------------------------------------------------
void Checks() {
    RUN_SUITE("High-detail checks: self-intersections, spikes, thin triangles");
    TEST_STEP("checks");
    MeshCheckLimits lim; lim.highDetail = true;
    // Two boxes pushed into each other in one model.
    Mesh two = Mesh::Cube(1.0f);
    two.Add(Mesh::Cube(1.0f), Vec3{0.5f, 0.3f, 0.2f});
    MeshCheckReport rep = CheckMesh(two, lim);
    CHECK(rep.checks.size() == 15 && rep.selfIntersecting > 0 && rep.Find("self_intersections") && !rep.Find("self_intersections")->passed);
    Mesh apart = Mesh::Cube(1.0f);
    apart.Add(Mesh::Cube(1.0f), Vec3{3, 0, 0});
    CHECK(CheckMesh(apart, lim).selfIntersecting == 0);
    CHECK(CheckMesh(two).checks.size() == 12);                          // without highDetail: the twelve rows
    // A smooth ball has no spikes; one corner pulled far out is one.
    Mesh ball = Mesh::Sphere(1.0f, 16, 24);
    CHECK(Op(ball, "subdivide_surface", ModelOpArgs().Set("levels", 1)).ok);
    rep = CheckMesh(ball, lim);
    CHECK(rep.spikes == 0 && rep.selfIntersecting == 0 && rep.thinTriangles == 0);
    const Vec3 tip = ball.vertices[0];
    for (Vec3& v : ball.vertices) if ((v - tip).Magnitude() < 1e-6f) v = v * 2.0f;
    rep = CheckMesh(ball, lim);
    CHECK(rep.spikes >= 1 && rep.Find("spikes") && !rep.Find("spikes")->passed);
    // A sliver triangle is thin.
    Mesh sliver;
    sliver.vertices = {Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{0.5f, 0.001f, 0}, Vec3{0, 1, 0}};
    sliver.triangles = {0, 1, 2, 0, 2, 3};
    MeshCheckLimits open = lim; open.allowOpenEdges = true;
    rep = CheckMesh(sliver, open);
    CHECK(rep.thinTriangles == 1);
    // A sculpt above the game budget is walked with highDetail (not "Not checked").
    Mesh big = MillionSphere();
    // (make it 1.6 million by adding a copy of a quarter of it far away, so it is over the 1.5 million game budget)
    {
        Mesh part = big;
        part.triangles.resize((part.triangles.size() / 12) * 3);
        big.Add(part, Vec3{5, 0, 0});
    }
    const auto t0 = Clock::now();
    MeshCheckLimits bigLim = lim; bigLim.maxTriangles = Mesh::kMaxDetailTriangles; bigLim.allowOpenEdges = true;
    rep = CheckMesh(big, bigLim);
    std::printf("  high-detail check of %d triangles: %.2f s\n", big.TriangleCount(), Secs(t0));
    CHECK(big.TriangleCount() > Mesh::kMaxTriangles);
    CHECK(rep.faces > 0 && rep.Find("shared_edges")->passed && rep.Find("self_intersections")->passed && rep.Find("triangle_budget")->passed);
    // Without highDetail the same model is over the walk limit: not checked, and the budget row fails.
    rep = CheckMesh(big);
    CHECK(rep.faces == 0 && !rep.Find("triangle_budget")->passed);
}

} // namespace

int main() {
    RUN_SUITE("automation_highpoly");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    std::error_code ec;
    const std::string scratch = (fs::temp_directory_path(ec) / ("okay_automation_highpoly_" + std::to_string((long long)Clock::now().time_since_epoch().count()))).generic_string();
    fs::create_directories(fs::u8path(scratch), ec);
    Subdivision();
    Multiresolution();
    Sculpting();
    DetailGenerators();
    GameReady(scratch);
    Checks();
    fs::remove_all(fs::u8path(scratch), ec);
    TEST_MAIN_RESULT();
}
