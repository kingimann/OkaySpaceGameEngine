// Rigging (tracker rows M-40, M-41; docs/design/modeling_expansion.md section 2.9): heat-diffusion skin weights
// (Baran and Popovic 2007) against distance weights, the deformation test (bend each joint 90 degrees: volume kept
// within 10%, no new crossing faces), on a tube, two close tubes (the "thighs" case) and the guided human, then the
// commands model.rig (weights heat) and model.rig.test on the editor with no window. With OKAY_SHOT_DIR set it saves
// pictures of the bent joints there (never in the repo). Our own code.
#include "test_framework.hpp"
#include "automation_modeling_driver.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Modeling/Guided.hpp"
#include "okay/Modeling/GuidedRig.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Scene/Scene.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::modeling;
namespace gd = okay::modeling::guided;

namespace {

// A closed tube along +y from `base`: `rings` rings of `sides` corners, capped at both ends.
Mesh Tube(float radius, float height, int sides, int rings, Vec3 base) {
    Mesh m;
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < sides; ++s) {
            const float a = 6.2831853f * (float)s / (float)sides;
            m.vertices.push_back(base + Vec3{radius * std::cos(a), height * (float)r / (float)(rings - 1), radius * std::sin(a)});
        }
    const int bottom = (int)m.vertices.size(); m.vertices.push_back(base);
    const int top = (int)m.vertices.size(); m.vertices.push_back(base + Vec3{0, height, 0});
    auto tri = [&](int a, int b, int c) { m.triangles.push_back(a); m.triangles.push_back(b); m.triangles.push_back(c); };
    for (int r = 0; r + 1 < rings; ++r)
        for (int s = 0; s < sides; ++s) {
            const int a = r * sides + s, b = r * sides + (s + 1) % sides, c = a + sides, d = b + sides;
            tri(a, c, b); tri(b, c, d);
        }
    for (int s = 0; s < sides; ++s) {
        tri(bottom, s, (s + 1) % sides);
        tri(top, (rings - 1) * sides + (s + 1) % sides, (rings - 1) * sides + s);
    }
    return m;
}

float WeightOn(const std::array<int, 4>& idx, const std::array<float, 4>& wt, int bone) {
    float w = 0;
    for (int k = 0; k < 4; ++k) if (idx[(size_t)k] == bone) w += wt[(size_t)k];
    return w;
}

void SaveBent(GameObject* body, const std::string& bone, float degrees, const std::string& file) {
    const char* shots = modeltest::ShotDir();
    if (!shots) return;
    auto* sm = body->GetComponent<SkinnedMesh>();
    auto* mr = body->GetComponent<MeshRenderer>();
    if (!sm || !mr) return;
    Transform* jt = nullptr;
    for (size_t j = 0; j < sm->joints.size(); ++j) if (j < sm->jointNames.size() && sm->jointNames[j] == bone) jt = sm->joints[j];
    if (!jt) return;
    const Quat saved = jt->localRotation;
    jt->SetRotation((Quat::AngleAxis(degrees, jt->TransformDirection(Vec3{1, 0, 0})) * jt->Rotation()).Normalized());
    sm->Skin();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(shots), ec);
    ViewModel(mr->mesh, ViewSide::Right, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(shots) + "/" + file + "_side.png");
    ViewModel(mr->mesh, ViewSide::Corner, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(shots) + "/" + file + "_corner.png");
    jt->localRotation = saved;
    sm->Skin();
}

void PrintRigTest(const char* what, const gd::RigTestReport& r) {
    std::printf("  %s: %s (%.2f s)\n", what, r.message.c_str(), r.seconds);
    for (const gd::JointBend& j : r.joints)
        std::printf("    %-12s faces %5d  volume %5.1f%% / %5.1f%%  through %3d / %3d  folds %3d / %3d  %s\n", j.bone.c_str(), j.regionTriangles,
                    (double)j.volumeChange[j.better] * 100, (double)j.volumeChange[1 - j.better] * 100, j.newCrossings[j.better], j.newCrossings[1 - j.better],
                    j.creaseFolds[j.better], j.creaseFolds[1 - j.better], j.passed ? "pass" : "FAIL");
}

// ---- Heat weights against distance weights -----------------------------------------------------------------------------------

void HeatOnTube() {
    RUN_SUITE("Heat weights on a tube: smooth from one bone to the next, every corner weighted, sums of 1");
    const Mesh tube = Tube(0.1f, 1.0f, 16, 21, {0, 0, 0});
    std::vector<gd::RigJoint> bones = {{"lower", -1, {0, 0, 0}, {0, 0.5f, 0}}, {"upper", 0, {0, 0.5f, 0}, {0, 1.0f, 0}}};
    std::vector<std::array<int, 4>> idx;
    std::vector<std::array<float, 4>> wt;
    gd::HeatWeightReport hr;
    CHECK(gd::HeatSkinWeights(tube, bones, idx, wt, &hr));
    std::printf("  %d corners, %d piece(s), %d unseen, %d solves, %.3f s\n", hr.corners, hr.pieces, hr.unseen, hr.solverSteps, hr.seconds);
    CHECK(hr.pieces == 1 && hr.blindPieces == 0);
    const gd::SkinReport sr = gd::CheckSkinWeights(idx, wt, 2);
    CHECK(sr.Sound());
    CHECK(sr.unusedBones == 0);
    // Per ring: the upper bone's mean weight rises from the bottom to the top without going back.
    float prev = -1, bottom = 0, top = 0, middle = 0;
    bool rising = true;
    for (int r = 0; r < 21; ++r) {
        float sum = 0;
        for (int s = 0; s < 16; ++s) sum += WeightOn(idx[(size_t)(r * 16 + s)], wt[(size_t)(r * 16 + s)], 1);
        const float mean = sum / 16.0f;
        if (mean < prev - 1e-3f) rising = false;
        prev = mean;
        if (r == 0) bottom = mean;
        if (r == 20) top = mean;
        if (r == 10) middle = mean;
    }
    std::printf("  upper bone's weight: bottom %.3f middle %.3f top %.3f\n", (double)bottom, (double)middle, (double)top);
    CHECK(rising);
    CHECK(bottom < 0.05f && top > 0.95f);
    CHECK(middle > 0.25f && middle < 0.75f);
}

void HeatAcrossAGap() {
    RUN_SUITE("Heat weights do not jump a gap: two tubes 1 cm apart (like thighs) each follow only their own bone");
    Mesh both = Tube(0.1f, 0.8f, 16, 9, {-0.105f, 0, 0});
    const Mesh right = Tube(0.1f, 0.8f, 16, 9, {0.105f, 0, 0});
    const int off = (int)both.vertices.size();
    for (const Vec3& v : right.vertices) both.vertices.push_back(v);
    for (int t : right.triangles) both.triangles.push_back(t + off);
    std::vector<gd::RigJoint> bones = {{"hips", -1, {0, 0.9f, 0}, {0, 1.0f, 0}}, {"thigh_r", 0, {-0.105f, 0.8f, 0}, {-0.105f, 0, 0}},
                                       {"thigh_l", 0, {0.105f, 0.8f, 0}, {0.105f, 0, 0}}};
    std::vector<std::array<int, 4>> hi, di;
    std::vector<std::array<float, 4>> hw, dw;
    CHECK(gd::HeatSkinWeights(both, bones, hi, hw));
    gd::SkinVertices(both.vertices, bones, di, dw);
    float heatBleed = 0, distBleed = 0;
    for (size_t v = 0; v < both.vertices.size(); ++v) {
        const int other = (int)v < off ? 2 : 1;
        heatBleed = std::max(heatBleed, WeightOn(hi[v], hw[v], other));
        distBleed = std::max(distBleed, WeightOn(di[v], dw[v], other));
    }
    std::printf("  most weight on the other leg's bone: heat %.3f, distance %.3f\n", (double)heatBleed, (double)distBleed);
    CHECK(heatBleed < 0.02f);
    CHECK(distBleed > 0.2f);   // what heat weights fix
}

// ---- The deformation test --------------------------------------------------------------------------------------------------

void RigTestTube() {
    RUN_SUITE("The deformation test on a tube: bent 90 degrees at the middle it keeps its volume and does not cross itself");
    Scene scene; scene.physicsEnabled = false;
    GameObject* g = scene.CreateGameObject("Tube");
    auto* mr = g->AddComponent<MeshRenderer>();
    mr->mesh = Tube(0.1f, 1.0f, 16, 21, {0, 0, 0});
    const std::vector<gd::RigJoint> chain = gd::ChainSkeleton(mr->mesh, 2, 1);
    std::string why;
    CHECK(gd::RigObject(scene, g, chain, gd::SkinWeighting::Heat, &why));
    const gd::RigTestReport heat = gd::TestRig(g);
    PrintRigTest("heat", heat);
    CHECK(heat.ok && heat.tested == 1);
    CHECK(heat.Passed());
    CHECK(heat.worstVolumeChange <= 0.10f && heat.newCrossings == 0);
    SaveBent(g, "bone_2", 90, "rig/tube_heat_bent90");
    // A rig with no blend at the joint (every corner on one bone) folds the inside of the bend into itself: the test
    // reports those folds (they are not judged, as the crease of any bent joint folds a little).
    auto* sm = g->GetComponent<SkinnedMesh>();
    for (size_t v = 0; v < sm->bind.vertices.size(); ++v) { sm->jointIdx[v] = {sm->bind.vertices[v].y < 0.5f ? 0 : 1, 0, 0, 0}; sm->jointWt[v] = {1, 0, 0, 0}; }
    const gd::RigTestReport hard = gd::TestRig(g);
    PrintRigTest("no blend", hard);
    CHECK(hard.ok && hard.creaseFolds > heat.creaseFolds + 10);
    // The pose is put back: the bone has not moved.
    CHECK(std::fabs(sm->joints[1]->localRotation.w - 1.0f) < 1e-6f);
    // Not rigged: refused in words.
    GameObject* plain = scene.CreateGameObject("Plain");
    plain->AddComponent<MeshRenderer>()->mesh = Tube(0.1f, 1, 8, 3, {0, 0, 0});
    const gd::RigTestReport none = gd::TestRig(plain);
    CHECK(!none.ok && none.message.find("no skin") != std::string::npos);
}

void RigTestHuman() {
    RUN_SUITE("The deformation test on the guided human (heat weights): every joint bent 90 degrees");
    gd::RegisterBuiltinTemplates();
    const gd::Template* human = gd::Registry::Instance().Find("human");
    CHECK(human != nullptr);
    if (!human) return;
    Scene scene; scene.physicsEnabled = false;
    std::string why;
    GameObject* root = gd::BuildRiggedHuman(scene, gd::DefaultRecipe(*human), "Human", &why);
    CHECK(root != nullptr);
    if (!root) return;
    GameObject* body = scene.Find("Body");
    CHECK(body && body->GetComponent<SkinnedMesh>());
    if (!body) return;
    auto* sm = body->GetComponent<SkinnedMesh>();
    const gd::SkinReport sr = gd::CheckSkinWeights(sm->jointIdx, sm->jointWt, (int)sm->joints.size());
    CHECK(sr.Sound());
    const gd::RigTestReport r = gd::TestRig(body);
    PrintRigTest("human, heat weights", r);
    CHECK(r.ok && r.tested == 14);
    // Distance weights on the same body, for the record.
    std::vector<gd::RigJoint> joints;
    CHECK(gd::HumanoidSkeleton(gd::DefaultRecipe(*human), joints));
    gd::SkinVertices(sm->bind.vertices, joints, sm->jointIdx, sm->jointWt);
    const gd::RigTestReport dr = gd::TestRig(body);
    std::printf("  human, distance weights: %s\n", dr.message.c_str());
    CHECK(gd::HeatSkinWeights(sm->bind, joints, sm->jointIdx, sm->jointWt));
    SaveBent(body, "calf_l", -90, "rig/human_knee_bent90");
    SaveBent(body, "lowerarm_l", 90, "rig/human_elbow_bent90");
    SaveBent(body, "thigh_l", 90, "rig/human_hip_bent90");
}

// ---- The commands ---------------------------------------------------------------------------------------------------------

void Commands() {
    RUN_SUITE("model.rig weights heat and model.rig.test through the command table");
    modeltest::Driver d;
    auto r = d.Run("model.shape", R"({"kind":"lathe","name":"Pole","points":[[0,0],[0.1,0],[0.1,0.1],[0.1,0.2],[0.1,0.3],[0.1,0.4],[0.1,0.5],[0.1,0.6],[0.1,0.7],[0.1,0.8],[0.1,0.9],[0.1,1.0],[0,1.0]],"sides":16})");
    CHECK(r.ok);
    r = d.Run("model.rig", R"({"object":"Pole","skeleton":"chain","count":2,"axis":"y"})");
    CHECK(r.ok && r.data.Get("sound") && r.data.Get("sound")->boolean);
    CHECK(r.ok && r.data.Get("weights") && r.data.Get("weights")->string == "heat");
    r = d.Run("model.rig.test", R"({"object":"Pole"})");
    CHECK(r.ok);
    if (r.ok) std::printf("  pole: %s\n", r.data.Get("message")->string.c_str());
    CHECK(r.ok && r.data.Get("passed")->boolean && r.data.Get("tested")->number == 1);
    r = d.Run("model.rig", R"({"object":"Pole","skeleton":"chain","count":2,"axis":"y","weights":"distance"})");
    CHECK(r.ok && r.data.Get("weights")->string == "distance");
    r = d.Run("model.rig.test", R"({"object":"Pole","degrees":45,"bones":["bone_2"]})");
    CHECK(r.ok && r.data.Get("tested")->number == 1);
    CHECK(!d.Run("model.rig.test", R"({"object":"Pole","degrees":0})").ok);
    CHECK(!d.Run("model.rig.test", R"({"object":"Pole","maxVolumeChange":3})").ok);
    CHECK(!d.Run("model.rig", R"({"object":"Pole","weights":"magic"})").ok);
    r = d.Run("model.shape", R"({"kind":"box","name":"Crate"})");
    const auto none = d.Run("model.rig.test", R"({"object":"Crate"})");
    CHECK(!none.ok && none.error.message.find("no skin") != std::string::npos);
    // The template human with the humanoid skeleton (heat weights by default).
    r = d.Run("model.template.make", R"({"template":"human","name":"Person","start":"average"})");
    CHECK(r.ok);
    r = d.Run("model.rig", R"({"object":"Person","skeleton":"humanoid"})");
    CHECK(r.ok && r.data.Get("sound")->boolean);
    if (r.ok) std::printf("  person rigged in %.2f s\n", r.data.Get("seconds")->number);
    r = d.Run("model.rig.test", R"({"object":"Person"})");
    CHECK(r.ok && r.data.Get("tested")->number == 14);
    if (r.ok) std::printf("  person: %s\n", r.data.Get("message")->string.c_str());
}

} // namespace

int main() {
    RUN_SUITE("model_rig");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    HeatOnTube();
    HeatAcrossAGap();
    RigTestTube();
    RigTestHuman();
    Commands();
    TEST_MAIN_RESULT();
}
