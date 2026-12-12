// model.inspect and model.fix (tracker rows MV-14, MV-15), the shape rows of the health check (MV-16: thin_walls,
// tiny_features, shading_breaks, pivot, texel_density), the surface distance between two versions (MV-17's measure,
// MeasureSurfaceDistance), and two fixes that came with them: model.repair keeps the picture wrap (its corner weld used
// to join the two sides of every wrap seam), and Mesh::Combine into an empty mesh keeps the four-sided faces.
// Each check is built so it fails without the code it tests: a known defect is found, and a sound model is not
// blamed for it. With OKAY_SHOT_DIR set, pictures of the broken models before and after model.fix are saved there.
// Our own code.
#include "test_framework.hpp"
#include "automation_modeling_driver.hpp"

#include "okay/Automation/Mcp.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Modeling/PolyMesh.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <cmath>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::modeling;
using automation::Result;
using json::Value;
using modeltest::Driver;
using modeltest::J;

namespace {

MeshCheckReport Shape(const Mesh& m, bool open = false) {
    MeshCheckLimits lim;
    lim.shapeChecks = true;
    lim.allowOpenEdges = open;
    return CheckMesh(m, lim);
}
const MeshCheckRow& Row(const MeshCheckReport& r, const char* code) {
    static MeshCheckRow none;
    const MeshCheckRow* row = r.Find(code);
    CHECK(row != nullptr);
    return row ? *row : none;
}
Mesh Moved(Mesh m, const Vec3& by) { for (Vec3& v : m.vertices) v = v + by; return m; }

void ShapeRows() {
    RUN_SUITE("The shape rows find thin walls, specks, smooth shading across hard edges, an off pivot and uneven picture detail");
    TEST_STEP("thin_walls");
    {
        Mesh sheet = Moved(Mesh::Box(1.0f, 0.002f, 1.0f), {0, 0.001f, 0});   // 2 mm thick, 1 m across: limit 5 mm
        const MeshCheckReport r = Shape(sheet);
        CHECK(!Row(r, "thin_walls").passed && r.thinWallFaces > 0);
        Mesh slab = Moved(Mesh::Box(1.0f, 0.1f, 1.0f), {0, 0.05f, 0});
        CHECK(Row(Shape(slab), "thin_walls").passed);
        CHECK(Row(Shape(sheet, true), "thin_walls").passed);   // open models are not judged
        CHECK(Row(CheckMesh(sheet), "open_edges").passed && !CheckMesh(sheet).Find("thin_walls"));   // only with shapeChecks
    }
    TEST_STEP("tiny_features");
    {
        Mesh m = Moved(Mesh::Box(1, 1, 1), {0, 0.5f, 0});
        CHECK(Row(Shape(m), "tiny_features").passed);
        m.Combine(Moved(Mesh::Box(0.005f, 0.005f, 0.005f), {2.0f, 0.5f, 0}));
        const MeshCheckReport r = Shape(m);
        CHECK(!Row(r, "tiny_features").passed && r.tinyFeatures == 1);
    }
    TEST_STEP("shading_breaks");
    {
        Mesh m = Moved(Mesh::Box(1, 1, 1), {0, 0.5f, 0});
        CHECK(Row(Shape(m), "shading_breaks").passed);   // no facings of its own: not judged
        m.normals.assign(m.vertices.size(), Vec3{0, 1, 0});   // every corner says "up": the sides and bottom are wrong
        const MeshCheckReport r = Shape(m);
        CHECK(!Row(r, "shading_breaks").passed);
        CHECK(r.shadingBreaks == 10);   // all but the two top triangles
        Mesh ball = Mesh::Sphere(0.5f, 12, 16);
        ball.normals.clear();
        for (const Vec3& p : ball.vertices) ball.normals.push_back(p.Normalized());   // the true facings of a ball
        const MeshCheckReport br = Shape(ball);
        CHECK(Row(br, "shading_breaks").passed);
    }
    TEST_STEP("pivot");
    {
        Mesh m = Moved(Mesh::Box(1, 1, 1), {0, 0.5f, 0});
        CHECK(Row(Shape(m), "pivot").passed);                              // middle of the bottom
        CHECK(Row(Shape(Mesh::Box(1, 1, 1)), "pivot").passed);             // the centre
        const MeshCheckReport r = Shape(Moved(m, {2.0f, 0, 0}));
        CHECK(!Row(r, "pivot").passed && r.pivotOff);
    }
    TEST_STEP("texel_density");
    {
        Mesh m = Moved(Mesh::Box(1, 1, 1), {0, 0.5f, 0});
        CHECK(Row(Shape(m), "texel_density").passed);   // no wrap: not judged
        CHECK(modeltest::Op(m, "unwrap").ok);
        const MeshCheckReport even = Shape(m);
        // Two sides drawn three times bigger in the picture than the unwrap drew them.
        m.CaptureCornerUVs();
        for (int i = 0; i < 12; ++i) m.cornerUVs[(std::size_t)i] = m.cornerUVs[(std::size_t)i] * 3.0f;
        const MeshCheckReport uneven = Shape(m);
        std::printf("    picture detail spread: unwrapped box %.3f, two sides three times bigger %.3f\n", (double)even.densitySpread, (double)uneven.densitySpread);
        CHECK(!Row(uneven, "texel_density").passed && uneven.densitySpread > even.densitySpread + 0.2f);
    }
}

void SurfaceDistanceAndCombine() {
    RUN_SUITE("Surface distance between two versions; Combine keeps four-sided faces; repair keeps the picture wrap");
    TEST_STEP("MeasureSurfaceDistance");
    {
        const Mesh a = Mesh::Box(1, 1, 1);
        const SurfaceDistance same = MeasureSurfaceDistance(a, a, 500);
        CHECK(same.ok && same.Max() < 1e-4f);
        const SurfaceDistance up = MeasureSurfaceDistance(a, Moved(a, {0, 0.1f, 0}), 2000);
        CHECK(up.ok);
        CHECK_NEAR(up.Max(), 0.1f, 0.01f);           // the top and bottom are 0.1 apart
        CHECK(up.Mean() > 0.01f && up.Mean() < 0.1f);   // the sides slide along themselves
        const SurfaceDistance bigger = MeasureSurfaceDistance(Mesh::Box(1, 1, 1), Mesh::Box(1.2f, 1.2f, 1.2f), 2000);
        CHECK(bigger.Max() > 0.13f && bigger.Max() < std::sqrt(3.0f) * 0.1f + 1e-3f);   // up to corner to corner (0.173)
        CHECK_NEAR(bigger.meanAB, 0.1f, 0.01f);   // every point of the small box is 0.1 inside a side of the big one
        CHECK(!MeasureSurfaceDistance(Mesh(), a).ok);
    }
    TEST_STEP("Combine into an empty mesh keeps polyFace");
    {
        Mesh quads = Mesh::Box(1, 1, 1);
        const PolyMesh pm = PolyMesh::FromMesh(quads);
        quads.polyFace.assign((std::size_t)quads.TriangleCount(), 0);
        for (int t = 0; t < quads.TriangleCount(); ++t) quads.polyFace[(std::size_t)t] = t / 2;   // the box's sides, two triangles each
        Mesh all;
        all.Combine(quads);
        CHECK((int)all.polyFace.size() == all.TriangleCount() && all.polyFace == quads.polyFace);
        // Then plain triangles: the box keeps its sides, each new triangle is a face of its own.
        all.Combine(Moved(Mesh::Box(1, 1, 1), {3, 0, 0}));
        CHECK((int)all.polyFace.size() == all.TriangleCount());
        int distinct = 0;
        std::vector<int> ids = all.polyFace;
        std::sort(ids.begin(), ids.end());
        distinct = (int)(std::unique(ids.begin(), ids.end()) - ids.begin());
        CHECK(distinct == 6 + 12);
        (void)pm;
    }
    TEST_STEP("RepairMesh keeps the picture wrap");
    {
        Mesh m = Moved(Mesh::Box(1, 1, 1), {0, 0.5f, 0});
        CHECK(modeltest::Op(m, "unwrap").ok);
        if (m.HasCornerUVs()) m = m.SplitCornerUVs();   // a wrap per vertex, split at the seams, as models carry it
        CHECK(m.HasUVs());
        // A hole to repair: delete the top.
        std::vector<int> top;
        for (int t = 0; t < m.TriangleCount(); ++t) {
            float y = 0;
            for (int k = 0; k < 3; ++k) y += m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]].y;
            if (y > 2.99f) top.push_back(t);
        }
        CHECK(top.size() == 2);
        m.DeleteFaces(top);
        MeshCheckLimits lim;
        CHECK(!Row(CheckMesh(m, lim), "open_edges").passed);
        // Each face's wrap by its corner places, to find the same faces after the repair.
        auto wraps = [](const Mesh& x) {
            std::map<std::array<long, 9>, std::array<Vec2, 3>> out;
            for (int t = 0; t < x.TriangleCount(); ++t) {
                std::array<long, 9> key{};
                std::array<Vec2, 3> uv{};
                for (int k = 0; k < 3; ++k) {
                    const int v = x.triangles[(std::size_t)t * 3 + k];
                    const Vec3 p = x.vertices[(std::size_t)v];
                    key[(std::size_t)k * 3] = std::lround(p.x * 1e4f); key[(std::size_t)k * 3 + 1] = std::lround(p.y * 1e4f); key[(std::size_t)k * 3 + 2] = std::lround(p.z * 1e4f);
                    uv[(std::size_t)k] = x.HasCornerUVs() ? x.cornerUVs[(std::size_t)t * 3 + k] : x.uvs[(std::size_t)v];
                }
                out[key] = uv;
            }
            return out;
        };
        const auto before = wraps(m);
        const MeshRepairReport rep = RepairMesh(m, true, lim, true);
        CHECK(rep.after.Find("open_edges")->passed);
        // The ten faces that were there keep their wrap exactly (the weld used to join the seams and change it).
        const auto now = wraps(m);
        int same = 0, changed = 0;
        for (const auto& kv : before) {
            auto it = now.find(kv.first);
            if (it == now.end()) continue;
            bool eq = true;
            for (int k = 0; k < 3; ++k) eq &= (it->second[(std::size_t)k] - kv.second[(std::size_t)k]).Magnitude() < 1e-5f;
            (eq ? same : changed) += 1;
        }
        std::printf("    faces kept with the same wrap: %d, changed: %d\n", same, changed);
        CHECK(same == 10 && changed == 0);
        std::printf("    after repair: %d of %d triangles stretched in the wrap\n", rep.after.stretchedUvFaces, rep.after.triangles);
    }
}

Mesh ObjectMesh(Driver& d, const std::string& name) { Mesh* m = d.MeshOf(name); return m ? *m : Mesh(); }
std::size_t Bytes(const Result& r) { return json::Write(r.data).size(); }

void Inspect(Driver& d) {
    RUN_SUITE("model.inspect: one short score card, the worst problems first with where and how to fix");
    // A 0.6 m box with its top deleted: a hole (broken), no LODs, no wrap.
    CHECK(d.Run("model.shape", R"({"kind":"box","width":0.6,"height":0.6,"depth":0.6,"name":"Holed","pivot":"bottom"})").ok);
    CHECK(d.Run("model.apply", R"({"object":"Holed","op":"delete_faces","pick":{"side":"+y"}})").ok);
    const Result brief = d.Run("model.inspect", R"({"object":"Holed","as":"crate"})");
    CHECK(brief.ok);
    if (!brief.ok) return;
    std::printf("    brief (%zu bytes): %s\n", Bytes(brief), json::Write(brief.data).c_str());
    CHECK(Bytes(brief) < 1024);
    const Value* probs = brief.data.Get("problems");
    CHECK(probs && probs->array.size() <= 3 && !probs->array.empty());
    if (probs && !probs->array.empty()) {
        CHECK(probs->array[0].Get("code")->string == "open_edges");   // broken comes first
        CHECK(probs->array[0].Get("where")->string == "Holed");
        CHECK(probs->array[0].Get("fix")->string == "model.fix");
    }
    CHECK(brief.data.Get("broken")->number >= 1 && !brief.data.Get("ok")->boolean);
    CHECK(brief.data.Get("score")->number < 0.8);
    // normal: every problem with its text, the measures and facts; full: the outlines as text too.
    const Result normal = d.Run("model.inspect", R"({"object":"Holed","detail":"normal","references":{"front":["##","##"],"top":["#  ","## ","###"]}})");
    CHECK(normal.ok && normal.data.Get("card") && normal.data.Get("facts") && normal.data.Get("views"));
    if (normal.ok) {
        bool lods = false, outline = false;
        for (const Value& p : normal.data.Get("problems")->array) { lods |= p.Get("code")->string == "lods"; outline |= p.Get("code")->string == "outline"; }
        CHECK(lods && outline);   // the square front matches, the triangle top does not
        CHECK(normal.data.Get("card")->Get("outlines") != nullptr);
        CHECK(Bytes(normal) > Bytes(brief));
    }
    const Result full = d.Run("model.inspect", R"({"object":"Holed","detail":"full"})");
    CHECK(full.ok && full.data.Get("views")->array.size() == 3 && full.data.Get("views")->array[0].Get("text"));
    // A sound, finished box has no broken or off problems.
    CHECK(d.Run("model.shape", R"({"kind":"box","width":0.6,"height":0.6,"depth":0.6,"name":"Sound","pivot":"bottom"})").ok);
    CHECK(d.Run("model.apply", R"({"object":"Sound","op":"unwrap"})").ok);
    CHECK(d.Run("model.lod", R"({"object":"Sound"})").ok);
    const Result sound = d.Run("model.inspect", R"({"object":"Sound"})");
    CHECK(sound.ok && sound.data.Get("broken")->number == 0 && sound.data.Get("off")->number == 0);
    CHECK(sound.ok && sound.data.Get("score")->number > brief.data.Get("score")->number);
    // Errors.
    CHECK(!d.Run("model.inspect", R"({"object":"Nobody"})").ok);
    CHECK(!d.Run("model.inspect", R"({"object":"Holed","budget":-1})").ok);
}

void Fix(Driver& d) {
    RUN_SUITE("model.fix: the safe fixes in order, one undo step, before and after, and what it will not do");
    modeltest::SaveViews(ObjectMesh(d, "Holed"), "fix_holed_before");
    const Result dry = d.Run("model.fix", R"({"object":"Holed","dryRun":true})");
    CHECK(dry.ok && dry.data.Get("dryRun")->boolean && !dry.data.Get("after"));
    CHECK(!modeltest::Closed(ObjectMesh(d, "Holed")));   // a dry run changes nothing
    const int depth = d.ed.UndoDepth();
    const Result fix = d.Run("model.fix", R"({"object":"Holed"})");
    CHECK(fix.ok);
    if (!fix.ok) return;
    std::printf("    fix (%zu bytes): %s\n", Bytes(fix), json::Write(fix.data).c_str());
    const Mesh after = ObjectMesh(d, "Holed");
    modeltest::SaveViews(after, "fix_holed_after");
    CHECK(modeltest::Closed(after));
    CHECK(after.HasUVs() || after.HasCornerUVs());
    auto* lod = d.ed.scene().Find("Holed")->GetComponent<LODGroup>();
    CHECK(lod && lod->lodMeshes.size() >= 3);
    std::vector<std::string> fixes;
    for (const Value& v : fix.data.Get("done")->array) fixes.push_back(v.Get("fix")->string);
    CHECK(std::find(fixes.begin(), fixes.end(), "repair") != fixes.end());
    CHECK(std::find(fixes.begin(), fixes.end(), "lods") != fixes.end());
    CHECK(fix.data.Get("after")->Get("broken")->number == 0);
    CHECK(fix.data.Get("after")->Get("score")->number > fix.data.Get("before")->Get("score")->number);
    CHECK(Bytes(fix) < 2048);
    // One undo step takes all of it back.
    CHECK(d.ed.UndoDepth() == depth + 1);
    CHECK(d.ed.Undo());
    CHECK(!modeltest::Closed(ObjectMesh(d, "Holed")));
    CHECK(d.ed.Redo());
    CHECK(modeltest::Closed(ObjectMesh(d, "Holed")));

    // Two parts pushed into each other in one mesh, an off pivot and a smooth-shaded box: crossing faces cut, the pivot
    // moved to the middle of the bottom without moving the model, shading by angle; a 2 mm sheet is left (a design choice).
    CHECK(d.Run("model.shape", R"({"kind":"box","width":0.5,"height":0.5,"depth":0.5,"name":"Crossing"})").ok);
    Mesh* cm = d.MeshOf("Crossing");
    CHECK(cm != nullptr);
    if (!cm) return;
    {
        Mesh two = Moved(Mesh::Box(0.5f, 0.5f, 0.5f), {1.0f, 0.25f, 0});
        two.Combine(Moved(Mesh::Box(0.5f, 0.5f, 0.5f), {1.3f, 0.45f, 0.1f}));
        two.Combine(Moved(Mesh::Box(1.2f, 0.002f, 0.6f), {1.1f, 0.001f, 0.9f}));   // a thin sheet beside them
        two.normals.assign(two.vertices.size(), Vec3{0, 1, 0});
        *cm = two;
    }
    GameObject* cg = d.ed.scene().Find("Crossing");
    Vec3 blo, bhi;
    cm->Bounds(blo, bhi);
    const Vec3 worldFoot = cg->transform->TransformPoint(Vec3{(blo.x + bhi.x) * 0.5f, blo.y, (blo.z + bhi.z) * 0.5f});
    modeltest::SaveViews(*cm, "fix_crossing_before");
    const Result inspect = d.Run("model.inspect", R"({"object":"Crossing","detail":"normal"})");
    CHECK(inspect.ok);
    bool crossing = false, pivot = false, shading = false;
    if (inspect.ok) for (const Value& p : inspect.data.Get("problems")->array) {
        crossing |= p.Get("code")->string == "self_intersections";
        pivot |= p.Get("code")->string == "pivot";
        shading |= p.Get("code")->string == "shading_breaks";
    }
    CHECK(crossing && pivot && shading);
    const Result fix2 = d.Run("model.fix", R"({"object":"Crossing"})");
    CHECK(fix2.ok);
    if (!fix2.ok) return;
    std::printf("    fix: %s\n", json::Write(fix2.data).c_str());
    const Mesh m2 = ObjectMesh(d, "Crossing");
    modeltest::SaveViews(m2, "fix_crossing_after");
    MeshCheckLimits deep;
    deep.highDetail = true;
    deep.shapeChecks = true;
    const MeshCheckReport rep = CheckMesh(m2, deep);
    CHECK(rep.Find("self_intersections")->passed);
    CHECK(rep.Find("shading_breaks")->passed);
    CHECK(rep.Find("pivot")->passed);
    CHECK(!rep.Find("thin_walls")->passed);   // left: a design choice
    bool thinRefused = false;
    for (const Value& v : fix2.data.Get("notDone")->array) thinRefused |= v.Get("fix")->string == "thin_walls";
    CHECK(thinRefused);
    // The model did not move in the scene: the bottom middle of the bounds is where it was.
    Vec3 lo, hi;
    m2.Bounds(lo, hi);
    const Vec3 nowFoot = cg->transform->TransformPoint(Vec3{(lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f});
    CHECK((nowFoot - worldFoot).Magnitude() < 1e-3f);
    // skip leaves a fix out.
    CHECK(d.Run("model.shape", R"({"kind":"box","width":0.5,"height":0.5,"depth":0.5,"name":"NoLods"})").ok);
    const Result skipped = d.Run("model.fix", R"({"object":"NoLods","skip":["lods","unwrap"]})");
    CHECK(skipped.ok && !d.ed.scene().Find("NoLods")->GetComponent<LODGroup>());
}

void McpAndTokens(Driver& d) {
    RUN_SUITE("The modeling prompt and guide over MCP; a 'make a chair, check, fix' flow in fewer answer bytes");
    automation::McpServer s(automation::Commands(), d.host);
    Value v = J(s.Handle(R"({"jsonrpc":"2.0","id":1,"method":"prompts/get","params":{"name":"modeling","arguments":{"what":"a dining chair 0.9 m high"}}})"));
    const Value* msgs = v.Get("result") ? v.Get("result")->Get("messages") : nullptr;
    CHECK(msgs && msgs->array.size() == 1);
    if (msgs && !msgs->array.empty()) {
        const std::string text = msgs->array[0].Get("content")->Get("text")->string;
        CHECK(text.find("a dining chair 0.9 m high") != std::string::npos && text.find("model_inspect") != std::string::npos && text.find("model_fix") != std::string::npos);
    }
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":2,"method":"resources/read","params":{"uri":"okay://model/guide"}})"));
    const Value* contents = v.Get("result") ? v.Get("result")->Get("contents") : nullptr;
    CHECK(contents && !contents->array.empty() && contents->array[0].Get("text")->string.find("model.inspect") != std::string::npos);

    // The same chair made, checked and fixed two ways; the answer bytes are what an AI reads (about 4 bytes a token).
    std::size_t before = 0, after = 0;
    int callsBefore = 0, callsAfter = 0;
    auto run = [&](std::size_t& bytes, int& calls, const char* cmd, const std::string& args) {
        const Result r = d.Run(cmd, args);
        CHECK(r.ok);
        bytes += r.ok ? json::Write(r.data).size() : r.error.message.size();
        ++calls;
        return r;
    };
    // Before (the commands as they were): make, the full health check, its outline from three sides, repair, check again.
    run(before, callsBefore, "model.template.make", R"({"template":"furniture","start":"chair","name":"ChairA"})");
    run(before, callsBefore, "model.check", R"({"object":"ChairA"})");
    run(before, callsBefore, "model.measure", R"({"object":"ChairA","as":"chair"})");
    run(before, callsBefore, "model.views", R"({"object":"ChairA","sides":["front","right","top"]})");
    run(before, callsBefore, "model.repair", R"({"object":"ChairA"})");
    run(before, callsBefore, "model.apply", R"({"object":"ChairA","op":"unwrap"})");
    run(before, callsBefore, "model.lod", R"({"object":"ChairA"})");
    run(before, callsBefore, "model.check", R"({"object":"ChairA"})");
    // After: make (brief), inspect, fix (its answer is the card before and after).
    run(after, callsAfter, "model.template.make", R"({"template":"furniture","start":"chair","name":"ChairB","brief":true})");
    run(after, callsAfter, "model.inspect", R"({"object":"ChairB","as":"chair"})");
    const Result fixed = run(after, callsAfter, "model.fix", R"({"object":"ChairB","as":"chair"})");
    std::printf("    make, check, fix a chair: %d calls and %zu answer bytes (about %zu tokens) before; %d calls and %zu bytes (about %zu tokens) now\n",
                callsBefore, before, before / 4, callsAfter, after, after / 4);
    if (fixed.ok) std::printf("    chair score %.2f -> %.2f\n", fixed.data.Get("before")->Get("score")->number, fixed.data.Get("after")->Get("score")->number);
    CHECK(callsAfter < callsBefore);
    CHECK(after * 3 < before);
    // brief on any model.* command: counts instead of lists, and it says what it shortened.
    const Result full = d.Run("model.check", R"({"object":"ChairB"})");
    const Result shortAnswer = d.Run("model.check", R"({"object":"ChairB","brief":true})");
    CHECK(full.ok && shortAnswer.ok && json::Write(shortAnswer.data).size() * 2 < json::Write(full.data).size());
    CHECK(shortAnswer.ok && shortAnswer.data.Get("checksCount") && shortAnswer.data.Get("brief"));
}

} // namespace

int main() {
    RUN_SUITE("model_inspect");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    ShapeRows();
    SurfaceDistanceAndCombine();
    Driver d;
    Inspect(d);
    Fix(d);
    McpAndTokens(d);
    TEST_MAIN_RESULT();
}
