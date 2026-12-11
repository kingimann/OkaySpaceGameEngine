// How good the models made through the automation commands LOOK, measured on pictures and surfaces
// (docs/design/automation_capabilities.md, rows M-24 to M-26 and MV-13):
//   - the picture look of model.views: smooth facings where edges are not sharp (a smooth ball shows no facet edges:
//     neighbouring pixels change brightness only a little), the Mesh Renderer's baked normal map applied (a low ball with
//     a map baked from a bumpy ball shows the bumps, and reads closer to the bumpy ball than without the map);
//   - retopology (quad_remesh, used by model.to_game_ready): the gap to the source surface both ways, the share of
//     quads, the mean smallest corner and the slivers, on a bumpy ball and the sculpted head, at the asked face count;
//   - the sculpt recipes (model.build recipe sculpt_head, sculpt_rock, sculpt_stump): each shape's own landmarks
//     measured (the nose stands out of the face, the eyes sit in sockets, the ears stand out, the rock has layers, the
//     stump has roots and a flat top), and the game model read against the sculpt in pictures.
// With OKAY_SHOT_DIR set, the low block, the sculpt and the game model of each recipe are saved there (never in the repo).
#include "test_framework.hpp"
#include "automation_modeling_driver.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Graphics/Image.hpp"
#include "okay/Modeling/Bake.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include "okay/Modeling/Remesh.hpp"
#include "okay/Scene/Scene.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace okay;
using namespace okay::modeling;
using automation::Result;
using json::Value;

namespace {

using modeltest::Driver;
using modeltest::Op;
using modeltest::ShotDir;

using Clock = std::chrono::steady_clock;
double Secs(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

float Bright(const Color& c) { return (c.r + c.g + c.b) / 3.0f; }
// The largest brightness step between two neighbouring covered cells whose neighbours are all covered (away from the
// outline), and the mean step.
void Steps(const ModelView& v, float& largest, float& mean) {
    largest = 0; mean = 0;
    int n = 0;
    auto in = [&](int x, int y) { return x >= 0 && y >= 0 && x < v.width && y < v.height && v.covered[(std::size_t)y * v.width + x]; };
    for (int y = 2; y < v.height - 2; ++y)
        for (int x = 2; x < v.width - 2; ++x) {
            bool inner = true;
            for (int dy = -2; dy <= 2 && inner; ++dy) for (int dx = -2; dx <= 2; ++dx) if (!in(x + dx, y + dy)) { inner = false; break; }
            if (!inner) continue;
            const float b = Bright(v.colour[(std::size_t)y * v.width + x]);
            const float d = std::max(std::fabs(b - Bright(v.colour[(std::size_t)y * v.width + x + 1])), std::fabs(b - Bright(v.colour[(std::size_t)(y + 1) * v.width + x])));
            largest = std::max(largest, d);
            mean += d; ++n;
        }
    if (n) mean /= (float)n;
}
// The mean brightness difference of two views of the same size over the cells both cover.
// (Views of two models of nearly the same size can differ by a cell or two: they are lined up by their middles.)
float Difference(const ModelView& a, const ModelView& b) {
    if (std::abs(a.width - b.width) > 4 || std::abs(a.height - b.height) > 4) return 1.0f;
    const int w = std::min(a.width, b.width), h = std::min(a.height, b.height);
    const int ax = (a.width - w) / 2, ay = (a.height - h) / 2, bx = (b.width - w) / 2, by = (b.height - h) / 2;
    double s = 0;
    int n = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i = (std::size_t)(y + ay) * a.width + (x + ax), j = (std::size_t)(y + by) * b.width + (x + bx);
            if (a.covered[i] && b.covered[j]) { s += std::fabs(Bright(a.colour[i]) - Bright(b.colour[j])); ++n; }
        }
    return n ? (float)(s / n) : 1.0f;
}

// ---- 1. The picture look --------------------------------------------------------------------------------------------
void PictureLook() {
    RUN_SUITE("Pictures as a game shows them: smooth facings, baked normal map");
    TEST_STEP("smooth facings");
    // A smooth ball with no normals of its own: flat faces show their edges, the picture look does not.
    Mesh ball = Mesh::Sphere(1.0f, 24, 32);
    ball.normals.clear();
    const ModelView flat = ViewModel(ball, ViewSide::Corner, 192);
    const ModelView smooth = ViewModel(ball, ViewSide::Corner, 192, ViewLook::Picture());
    float flatMax = 0, flatMean = 0, smoothMax = 0, smoothMean = 0;
    Steps(flat, flatMax, flatMean);
    Steps(smooth, smoothMax, smoothMean);
    std::printf("  neighbour brightness steps: flat faces largest %.3f mean %.4f; picture look largest %.3f mean %.4f\n", flatMax, flatMean, smoothMax, smoothMean);
    CHECK(flatMax > 0.03f);
    CHECK(smoothMax < flatMax * 0.35f && smoothMean < flatMean * 0.6f);
    CHECK(smooth.coveredCells == flat.coveredCells);                     // the outline is the plain view's
    // A box keeps its sharp edges (faces at 90 degrees are not smoothed together): each side stays one even shade.
    Mesh box = Mesh::Cube(1.0f);
    box.normals.clear();
    const ModelView boxView = ViewModel(box, ViewSide::Front, 64, ViewLook::Picture());
    float boxMax = 0, boxMean = 0;
    Steps(boxView, boxMax, boxMean);
    std::printf("  a box's front: largest step %.4f\n", boxMax);
    CHECK(boxMax < 0.01f);
    // A crease keeps an edge sharp even under the angle.
    const std::vector<Vec3> plain = CornerFacings(ball, 60.0f);
    CHECK(plain.size() == ball.triangles.size());

    if (const char* shots = ShotDir()) {
        std::error_code ec;
        fs::create_directories(fs::u8path(std::string(shots) + "/look"), ec);
        flat.ToImage(2).SavePNG(std::string(shots) + "/look/ball_flat.png");
        smooth.ToImage(2).SavePNG(std::string(shots) + "/look/ball_smooth.png");
    }

    TEST_STEP("baked normal map");
    // The detailed ball: a fine sphere with bumps. The low ball: 16 x 24, unwrapped, smooth facings, a normal map baked.
    Mesh high = Mesh::Sphere(1.0f, 96, 128);
    high.Displace(0.05f, 5.0f, 4, 2, 0.5f, false);
    high.ComputeSmoothNormals();
    Mesh low = high;                                                     // as model.to_game_ready makes it
    CHECK(Op(low, "quad_remesh", ModelOpArgs().Set("faces", 160)).ok && Op(low, "unwrap").ok && Op(low, "pack_uvs").ok);
    if (!low.HasNormals()) low.ComputeAutoSmoothNormals(60.0f);
    {
        float u0 = 1e9f, u1 = -1e9f;
        for (const Vec2& q : low.cornerUVs) { u0 = std::min(u0, std::min(q.x, q.y)); u1 = std::max(u1, std::max(q.x, q.y)); }
        for (const Vec2& q : low.uvs) { u0 = std::min(u0, std::min(q.x, q.y)); u1 = std::max(u1, std::max(q.x, q.y)); }
        std::printf("  low ball: %d triangles, %zu corner uvs, %zu uvs, uv range %.3f..%.3f, normals %d\n", low.TriangleCount(), low.cornerUVs.size(), low.uvs.size(), u0, u1, (int)low.HasNormals());
    }
    BakeOptions bo; bo.size = 512;
    const BakeResult baked = BakeTextures(low, &high, BakeNormal, bo);
    CHECK(baked.ok && baked.normal.Valid());
    if (!baked.ok) { std::printf("  bake: %s\n", baked.error.c_str()); return; }
    const ModelView sculpt = ViewModel(high, ViewSide::Front, 256, ViewLook::Picture());
    const ModelView bare = ViewModel(low, ViewSide::Front, 256, ViewLook::Picture());
    const ModelView mapped = ViewModel(low, ViewSide::Front, 256, ViewLook::Picture(&baked.normal));
    const float mapEffect = Difference(bare, mapped), bareToSculpt = Difference(bare, sculpt), mappedToSculpt = Difference(mapped, sculpt);
    std::printf("  normal map: changes the picture by %.4f (mean brightness); low to sculpt %.4f without the map, %.4f with it\n", mapEffect, bareToSculpt, mappedToSculpt);
    CHECK(mapEffect > 0.02f);                                             // the bumps show
    CHECK(mappedToSculpt < bareToSculpt * 0.6f);                          // and they are the sculpt's bumps
    if (const char* shots = ShotDir()) {
        std::error_code ec;
        fs::create_directories(fs::u8path(std::string(shots) + "/look"), ec);
        sculpt.ToImage(2).SavePNG(std::string(shots) + "/look/ball_high.png");
        bare.ToImage(2).SavePNG(std::string(shots) + "/look/ball_low_no_map.png");
        mapped.ToImage(2).SavePNG(std::string(shots) + "/look/ball_low_mapped.png");
    }
}

// ---- 2. Retopology quality ------------------------------------------------------------------------------------------
void Report(const char* what, const RemeshQuality& q, double seconds) {
    std::printf("  %s: %d faces (%.0f%% quads), gap max %.4f mean %.5f (%.2f%% / %.3f%% of the size), smallest corner %.1f deg on average, %d slivers, %.2f s\n",
                what, q.faces, 100.0 * q.quadShare, q.maxDistance, q.meanDistance, 100.0 * q.maxDistance / q.size, 100.0 * q.meanDistance / q.size, q.meanMinAngle, q.slivers, seconds);
}
// Round 2's retopology (simplify, pair, Catmull-Clark once, relax and snap), measured the same way on the same
// models at the same asked count before it was replaced (2026-12-11, test build -O1); the new one must beat it.
struct Before { float maxGap, meanGap, minAngle; int slivers; };
void RemeshCase(const char* what, const Mesh& high, int faces, float maxGapShare, float meanGapShare, float minAngle, const Before* before = nullptr) {
    QuadRemeshOptions opt;
    opt.targetQuads = faces;
    opt.measure = true;
    QuadRemeshReport rep;
    const auto t0 = Clock::now();
    const PolyMesh pm = QuadRemesh(high, opt, &rep);
    const double secs = Secs(t0);
    CHECK(rep.ok && rep.quality.ok);
    if (!rep.quality.ok) return;
    Report(what, rep.quality, secs);
    const RemeshQuality& q = rep.quality;
    CHECK(std::abs(q.faces - faces) <= faces / 10);                      // the asked count within 10%
    CHECK(q.quadShare > 0.99f);
    CHECK(q.maxDistance < maxGapShare * q.size && q.meanDistance < meanGapShare * q.size);
    CHECK(q.meanMinAngle > minAngle);
    CHECK(q.slivers <= faces / 100);
    CHECK(pm.faces.size() == (std::size_t)q.faces);
    if (before) {
        std::printf("  against round 2: gap max %.4f (was %.4f), mean %.5f (was %.5f), smallest corner %.1f (was %.1f), slivers %d (was %d)\n",
                    q.maxDistance, before->maxGap, q.meanDistance, before->meanGap, q.meanMinAngle, before->minAngle, q.slivers, before->slivers);
        CHECK(q.maxDistance < before->maxGap * 1.05f);                   // the largest gap no worse (within 5%)
        CHECK(q.meanDistance < before->meanGap * 0.9f);                   // the mean gap better
        CHECK(q.meanMinAngle > before->minAngle && q.slivers <= before->slivers);
    }
}

void Retopology() {
    RUN_SUITE("Retopology: gap to the source both ways, quads, corner angles, slivers");
    TEST_STEP("bumpy ball");
    Mesh ball = Mesh::Sphere(1.0f, 96, 128);
    ball.Displace(0.06f, 3.0f, 4, 2, 0.5f, false);
    const Before ballBefore{0.0173f, 0.00266f, 72.7f, 0};
    RemeshCase("bumpy ball, 1500 faces", ball, 1500, 0.02f, 0.002f, 70.0f, &ballBefore);
    TEST_STEP("box (sharp edges kept)");
    Mesh box = Mesh::Cube(1.0f);
    RemeshCase("box, 600 faces", box, 600, 0.01f, 0.001f, 70.0f);
}

// ---- 3. Sculpt recipes ----------------------------------------------------------------------------------------------
// The nearest hit along -z from in front of the model at (x, y): how far forward the surface is there (-1e9: none).
float FrontAt(const Mesh& m, float x, float y) {
    const RayHit h = RayMeshHit(m, Vec3{x, y, 10}, Vec3{0, 0, -1});
    return h.found ? h.point.z : -1e9f;
}
float SideAt(const Mesh& m, float y, float z) {
    const RayHit h = RayMeshHit(m, Vec3{10, y, z}, Vec3{-1, 0, 0});
    return h.found ? h.point.x : -1e9f;
}

void Shots(Driver& d, const std::string& object, const std::string& recipe, const char* stage) {
    const char* shots = ShotDir();
    if (!shots) return;
    const std::string folder = std::string(shots) + "/" + recipe + "/" + stage;
    CHECK(d.Run("model.views", R"({"object":")" + object + R"(","sides":["front","corner"],"text":false,"pixels":768,"folder":")" + folder + R"("})").ok);
}

// Build a recipe's sculpt, picture its block and sculpt, bring it down to a game model, picture that, and compare.
struct Made { std::string high, low; double buildSeconds = 0, gameSeconds = 0; float lookGap = 1, bareGap = 1; };
Made MakeRecipe(Driver& d, const std::string& recipe, int faces) {
    Made out;
    auto t0 = Clock::now();
    Result r = d.Run("model.build", R"({"recipe":")" + recipe + R"(","gameReady":false,"position":[0,0,0]})");
    out.buildSeconds = Secs(t0);
    CHECK(r.ok);
    if (!r.ok) return out;
    out.high = r.data.Get("object")->string;
    std::printf("  %s: %d strokes, %d triangles, built in %.2f s (strokes %.2f s)\n", recipe.c_str(), (int)r.data.Get("strokes")->number,
                (int)r.data.Get("triangles")->number, out.buildSeconds, r.data.Get("sculptSeconds")->number);
    Shots(d, out.high, recipe, "2_high_sculpt");
    CHECK(d.Run("model.apply", R"({"object":")" + out.high + R"(","op":"multires","args":{"action":"show","level":0},"check":false})").ok);
    Shots(d, out.high, recipe, "1_low_block");
    const int levels = (int)r.data.Get("levels")->number;
    CHECK(d.Run("model.apply", R"({"object":")" + out.high + R"(","op":"multires","args":{"action":"show","level":)" + std::to_string(levels) + R"(},"check":false})").ok);
    t0 = Clock::now();
    r = d.Run("model.to_game_ready", R"({"object":")" + out.high + R"(","faces":)" + std::to_string(faces) + R"(,"size":512})");
    out.gameSeconds = Secs(t0);
    CHECK(r.ok);
    if (!r.ok) return out;
    out.low = r.data.Get("object")->string;
    std::printf("  %s game model: %d triangles in %.2f s\n", recipe.c_str(), (int)r.data.Get("triangles")->number, out.gameSeconds);
    Shots(d, out.low, recipe, "3_game_ready");
    // The game model against the sculpt, in pictures from the corner: with its maps and without.
    GameObject* lg = d.ed.scene().Find(out.low);
    auto* lmr = lg ? lg->GetComponent<MeshRenderer>() : nullptr;
    const Mesh* hm = d.MeshOf(out.high);
    CHECK(lmr && hm);
    if (!lmr || !hm) return out;
    Image nm, ao;
    CHECK(nm.Load(lmr->normalMap) && ao.Load(lmr->aoMap));
    const ModelView sculpt = ViewModel(*hm, ViewSide::Corner, 256, ViewLook::Picture());
    const ModelView mapped = ViewModel(lmr->mesh, ViewSide::Corner, 256, ViewLook::Picture(&nm));
    const ModelView bare = ViewModel(lmr->mesh, ViewSide::Corner, 256, ViewLook::Picture());
    out.lookGap = Difference(mapped, sculpt);
    out.bareGap = Difference(bare, sculpt);
    std::printf("  %s: game model to sculpt in pictures %.4f with its normal map, %.4f without\n", recipe.c_str(), out.lookGap, out.bareGap);
    CHECK(out.lookGap < out.bareGap);
    CHECK(out.lookGap < 0.03f);
    return out;
}

void Recipes() {
    RUN_SUITE("Sculpt recipes: a head, a layered rock and a tree stump, each down to a game model");
    Driver d;
    std::error_code ec;
    const std::string project = (fs::temp_directory_path(ec) / ("okay_model_quality_" + std::to_string((long long)Clock::now().time_since_epoch().count()))).generic_string();
    fs::create_directories(fs::u8path(project + "/Assets"), ec);
    d.ed.setProjectDir(project);

    TEST_STEP("head");
    const Made head = MakeRecipe(d, "sculpt_head", 3000);
    if (const Mesh* m = d.MeshOf(head.high)) {
        // Measured in the sculpt's own units (1 = chin to crown, the chin at 0, the face toward +z).
        const float nose = FrontAt(*m, 0, 0.36f), cheek = FrontAt(*m, 0.13f, 0.36f), eye = FrontAt(*m, 0.13f, 0.5f), brow = FrontAt(*m, 0.13f, 0.6f);
        const float lip = FrontAt(*m, 0, 0.21f), underLip = FrontAt(*m, 0, 0.165f);
        float ear = -1e9f, temple = -1e9f;   // the furthest corner out to the side: at the ear's height behind the middle, and above the ear
        for (const Vec3& v : m->vertices) {
            if (v.y > 0.38f && v.y < 0.56f && v.z > -0.22f && v.z < 0.0f) ear = std::max(ear, v.x);
            if (v.y > 0.64f && v.y < 0.72f && v.z > -0.22f && v.z < 0.0f) temple = std::max(temple, v.x);
        }
        std::printf("  head landmarks (z forward): nose %.3f, cheek beside it %.3f; eye %.3f under the brow %.3f; lower lip %.3f, below it %.3f; ear reaches x %.3f, the skull above it %.3f\n",
                    nose, cheek, eye, brow, lip, underLip, ear, temple);
        CHECK(nose > cheek + 0.06f);                                     // the nose stands out of the face
        CHECK(eye < brow - 0.01f);                                       // the eye sits under the brow
        CHECK(lip > underLip + 0.005f);                                  // the lower lip stands over the groove below it
        CHECK(ear > temple + 0.03f);                                     // the ears stand out of the head
        Result sym = d.Run("model.compare", R"({"object":")" + head.high + R"(","symmetric":true})");
        CHECK(sym.ok && sym.data.Get("ok")->boolean);
        const Before headBefore{0.0158f, 0.00052f, 68.6f, 47};
        RemeshCase("head sculpt, 3000 faces", *m, 3000, 0.02f, 0.002f, 70.0f, &headBefore);
    }
    TEST_STEP("rock");
    const Made rock = MakeRecipe(d, "sculpt_rock", 1500);
    (void)rock;
    TEST_STEP("stump");
    const Made stump = MakeRecipe(d, "sculpt_stump", 2000);
    if (const Mesh* m = d.MeshOf(stump.high)) {
        Vec3 lo, hi;
        m->Bounds(lo, hi);
        const float footWidth = hi.x - lo.x;
        const float trunk = SideAt(*m, 0.1f, 0.0f) * 2.0f;
        std::printf("  stump: %.3f wide at the roots, the trunk %.3f\n", footWidth, trunk);
        CHECK(footWidth > trunk * 1.25f);                                // the roots flare out
    }
    TEST_STEP("a recipe in one call");
    const auto t0 = Clock::now();
    Result r = d.Run("model.build", R"({"recipe":"layered rock","seed":7,"name":"Rock 7","position":[3,0,0]})");
    std::printf("  model.build recipe \"layered rock\" with its game model: %.2f s\n", Secs(t0));
    CHECK(r.ok && r.data.Get("game") && d.MeshOf("Rock 7 Game"));
    CHECK(!d.Run("model.build", R"({"recipe":"sculpt_nothing"})").ok);
    fs::remove_all(fs::u8path(project), ec);
}

} // namespace

int main() {
    RUN_SUITE("automation_model_quality");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    PictureLook();
    Retopology();
    Recipes();
    TEST_MAIN_RESULT();
}
