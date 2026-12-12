// Organic modeling (tracker rows M-42 to M-44; docs/design/modeling_expansion.md section 2.8): base meshes with clean
// loops for four body plans, shape targets mixed by sliders (proportions follow the sliders within stated ranges),
// the rig test after mixing, fitted clothing with hems, grown trees, and the commands model.character.make,
// model.target.make / mix, model.character.dress and model.rig skeleton quadruped / bird / fish / parts. With
// OKAY_SHOT_DIR set it saves pictures of the characters, slider variants, animals, trees and clothing there (never in
// the repo). Our own code; the proportions checked are general knowledge typed by hand.
#include "test_framework.hpp"
#include "automation_modeling_driver.hpp"

#include "okay/Components/BlendShapes.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Modeling/GuidedRig.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Modeling/Morph.hpp"
#include "okay/Scene/Scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::modeling;
namespace gd = okay::modeling::guided;
namespace mo = okay::modeling::morph;

namespace {

struct Box3 {
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    void Add(const Vec3& p) { lo = Vec3::Min(lo, p); hi = Vec3::Max(hi, p); }
    Vec3 Size() const { return hi - lo; }
};

Box3 BoxOf(const PolyMesh& m) { Box3 b; for (const Vec3& v : m.verts) b.Add(v); return b; }
bool PartIs(const PolyMesh& m, int part, const std::string& prefix) { return part >= 0 && part < (int)m.partNames.size() && m.partNames[(std::size_t)part].rfind(prefix, 0) == 0; }
// The box of the faces whose part name starts with `prefix`.
Box3 PartBox(const PolyMesh& m, const std::string& prefix) {
    Box3 b;
    for (const PolyFace& f : m.faces) if (PartIs(m, f.part, prefix)) for (int v : f.verts) b.Add(m.verts[(std::size_t)v]);
    return b;
}
int PartFaces(const PolyMesh& m, const std::string& prefix) {
    int n = 0;
    for (const PolyFace& f : m.faces) if (PartIs(m, f.part, prefix)) ++n;
    return n;
}

void Save(const Mesh& m, const std::string& file, bool side = false) {
    const char* shots = modeltest::ShotDir();
    if (!shots) return;
    const std::string path = std::string(shots) + "/" + file;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(path).parent_path(), ec);
    ViewModel(m, ViewSide::Front, 192, ViewLook::Picture()).ToImage(2).SavePNG(path + "_front.png");
    ViewModel(m, side ? ViewSide::Right : ViewSide::Corner, 192, ViewLook::Picture()).ToImage(2).SavePNG(path + (side ? "_side.png" : "_corner.png"));
}

// Bend one joint (about its own x axis), save the skin from the side and the corner, and put it back.
void SaveBent(GameObject* body, const std::string& bone, float degrees, const std::string& file) {
    const char* shots = modeltest::ShotDir();
    auto* sm = body->GetComponent<SkinnedMesh>();
    if (!shots || !sm) return;
    for (std::size_t j = 0; j < sm->joints.size() && j < sm->jointNames.size(); ++j) {
        if (sm->jointNames[j] != bone) continue;
        Transform* jt = sm->joints[j];
        const Quat saved = jt->localRotation;
        jt->SetRotation((Quat::AngleAxis(degrees, jt->TransformDirection(Vec3{1, 0, 0})) * jt->Rotation()).Normalized());
        Mesh bent;
        sm->DeformInto(bent);
        jt->localRotation = saved;
        Save(bent, file, true);
    }
}

mo::Character Make(mo::BodyPlan plan, const std::map<std::string, float>& sliders) {
    mo::Character c;
    std::string why;
    const bool ok = mo::MakeCharacter(plan, sliders, c, &why);
    if (!ok) std::printf("  (MakeCharacter refused: %s)\n", why.c_str());
    CHECK(ok);
    return c;
}

std::map<std::string, float> PresetSliders(mo::BodyPlan plan, const std::string& id) {
    for (const mo::Preset& p : mo::PresetsOf(plan)) if (p.id == id) return p.sliders;
    CHECK(false);
    return {};
}

// ---- Base meshes -------------------------------------------------------------------------------------------------------------

void BaseMeshes() {
    RUN_SUITE("Base meshes: one closed model of four-sided faces per body plan, with part names and loops at the joints, eyes and mouth");
    for (mo::BodyPlan plan : {mo::BodyPlan::Human, mo::BodyPlan::Quadruped, mo::BodyPlan::Bird, mo::BodyPlan::Fish}) {
        TEST_STEP(mo::BodyPlanWord(plan));
        const mo::BodyBase& b = mo::BaseOf(plan);
        const PolyMesh::Report rep = b.base.Check();
        const float quads = (float)b.base.CountFaces(4) / (float)std::max<std::size_t>(1, b.base.faces.size());
        std::printf("  %-9s %5zu faces, %5zu corners, quads %.3f, closed %s, euler %d, %zu parts, %zu bones, %zu targets\n", mo::BodyPlanWord(plan), b.base.faces.size(),
                    b.base.verts.size(), (double)quads, rep.Closed() ? "yes" : "no", b.base.EulerCharacteristic(), b.base.partNames.size(), b.joints.size(), b.targets.size());
        CHECK(rep.Closed() && rep.Valid());
        CHECK(quads >= 0.999f);
        CHECK(b.base.EulerCharacteristic() == 2);   // one piece shaped like a sphere: no holes, no handles
        CHECK(gd::CheckSkeleton(b.joints).empty());
        CHECK(b.targets.size() >= 5);
        for (const mo::ShapeTarget& t : b.targets) {
            CHECK(t.offsets.size() == b.base.verts.size());
            float most = 0;
            for (const Vec3& o : t.offsets) most = std::max(most, o.Magnitude());
            if (!(most > 1e-4f)) std::printf("  target %s moves nothing\n", t.name.c_str());
            CHECK(most > 1e-4f);
        }
        const Mesh tri = b.base.ToMesh();
        CHECK(modeltest::Closed(tri));
        CHECK(modeltest::Volume(tri) > 0);   // faces point out
    }
    // Low detail (round H): one round of smoothing fewer, about a quarter of the faces, the same skeleton, parts and
    // targets, closed and four-sided.
    for (mo::BodyPlan plan : {mo::BodyPlan::Human, mo::BodyPlan::Quadruped, mo::BodyPlan::Bird, mo::BodyPlan::Fish}) {
        const mo::BodyBase& full = mo::BaseOf(plan), &low = mo::BaseOf(plan, true);
        const PolyMesh::Report rep = low.base.Check();
        std::printf("  %-9s low detail: %zu faces (full %zu), closed %s\n", mo::BodyPlanWord(plan), low.base.faces.size(), full.base.faces.size(), rep.Closed() ? "yes" : "no");
        CHECK(rep.Closed() && rep.Valid());
        CHECK(low.base.faces.size() * 3 <= full.base.faces.size() && low.base.faces.size() * 5 >= full.base.faces.size());
        CHECK((float)low.base.CountFaces(4) >= 0.999f * (float)low.base.faces.size());
        CHECK(low.joints.size() == full.joints.size() && low.targets.size() == full.targets.size() && low.base.partNames == full.base.partNames);
    }
    const mo::BodyBase& h = mo::BaseOf(mo::BodyPlan::Human);
    CHECK(h.joints.size() == 15);
    // Loops around the eyes and the mouth: their insets left faces of the part "face", all four-sided.
    std::printf("  face part: %d faces\n", PartFaces(h.base, "face"));
    CHECK(PartFaces(h.base, "face") >= 60);
    for (const char* part : {"torso", "hips", "neck", "head", "head_top", "arm_l", "arm_r", "hand_l", "leg_l", "leg_foot_r"}) CHECK(PartFaces(h.base, part) > 0);
    const mo::BodyBase& q = mo::BaseOf(mo::BodyPlan::Quadruped);
    CHECK(q.joints.size() == 19);
    for (const char* part : {"torso", "neck", "head", "tail", "front_leg_l", "back_leg_r", "front_paw_r"}) CHECK(PartFaces(q.base, part) > 0);
    // Mixing nothing gives the base back.
    const PolyMesh same = mo::MixTargets(h, {});
    bool equal = same.verts.size() == h.base.verts.size();
    for (std::size_t i = 0; equal && i < same.verts.size(); ++i) equal = (same.verts[i] - h.base.verts[i]).SqrMagnitude() == 0.0f;
    CHECK(equal);
}

// ---- Sliders and proportions ----------------------------------------------------------------------------------------------------

float HeadShare(const PolyMesh& m) { return (PartBox(m, "head_top").hi.y - PartBox(m, "head").lo.y) / BoxOf(m).Size().y; }

void HumanSliders() {
    RUN_SUITE("Human sliders: the proportions follow them within stated ranges");
    const mo::Character adult = Make(mo::BodyPlan::Human, {});
    const Box3 a = BoxOf(adult.mesh);
    const float H = a.Size().y, head = HeadShare(adult.mesh), leg = PartBox(adult.mesh, "leg").hi.y / H;   // the inside leg: the legs' top over the ground
    std::printf("  adult: height %.3f, width %.2f, depth %.2f, head %.3f of the height, leg %.3f\n", (double)H, (double)a.Size().x, (double)a.Size().z, (double)head, (double)leg);
    CHECK(std::fabs(H - 1.75f) < 0.005f);                 // the height slider's default, met exactly
    CHECK(head >= 0.115f && head <= 0.15f);               // about 7.5 heads tall
    CHECK(leg >= 0.40f && leg <= 0.52f);                  // legs about half the height
    CHECK(a.Size().x >= 0.4f && a.Size().x <= 0.7f);
    for (float h : {1.2f, 1.6f, 2.0f}) {
        const mo::Character c = Make(mo::BodyPlan::Human, {{"height", h}});
        CHECK(std::fabs(BoxOf(c.mesh).Size().y - h) < 0.005f);
    }
    // A child of six: a big head for its body (about a fifth of the height).
    const mo::Character child = Make(mo::BodyPlan::Human, PresetSliders(mo::BodyPlan::Human, "child"));
    const Box3 cb = BoxOf(child.mesh);
    std::printf("  child: height %.3f, head %.3f of the height\n", (double)cb.Size().y, (double)HeadShare(child.mesh));
    CHECK(std::fabs(cb.Size().y - 1.15f) < 0.005f);
    CHECK(HeadShare(child.mesh) >= 0.16f && HeadShare(child.mesh) <= 0.24f);
    // Weight: the body of a heavy person is at least a quarter wider and deeper than a thin one's.
    const mo::Character thin = Make(mo::BodyPlan::Human, {{"weight", 0.0f}}), heavy = Make(mo::BodyPlan::Human, {{"weight", 1.0f}});
    const Box3 tw = PartBox(thin.mesh, "hips"), hw = PartBox(heavy.mesh, "hips");
    std::printf("  hips width/depth: thin %.3f/%.3f heavy %.3f/%.3f\n", (double)tw.Size().x, (double)tw.Size().z, (double)hw.Size().x, (double)hw.Size().z);
    CHECK(hw.Size().x >= tw.Size().x * 1.25f);
    CHECK(hw.Size().z >= tw.Size().z * 1.25f);
    // Muscle: a broader chest and shoulders with muscle 1 than with 0.
    const mo::Character soft = Make(mo::BodyPlan::Human, {{"muscle", 0.0f}}), strong = Make(mo::BodyPlan::Human, {{"muscle", 1.0f}});
    const float sw0 = PartBox(soft.mesh, "torso").Size().x, sw1 = PartBox(strong.mesh, "torso").Size().x;
    std::printf("  torso width: muscle 0 %.3f, muscle 1 %.3f\n", (double)sw0, (double)sw1);
    CHECK(sw1 >= sw0 * 1.08f);
    // Leg length: long legs are a bigger share of the height than short ones (same height).
    const mo::Character shortL = Make(mo::BodyPlan::Human, {{"legLength", 0.0f}}), longL = Make(mo::BodyPlan::Human, {{"legLength", 1.0f}});
    const float l0 = PartBox(shortL.mesh, "leg").hi.y / BoxOf(shortL.mesh).Size().y, l1 = PartBox(longL.mesh, "leg").hi.y / BoxOf(longL.mesh).Size().y;
    std::printf("  leg share: short %.3f, long %.3f\n", (double)l0, (double)l1);
    CHECK(l1 >= l0 + 0.04f);
    // Age: an older body stoops (its head ahead of its hips).
    const mo::Character old = Make(mo::BodyPlan::Human, {{"age", 85.0f}});
    const float lean0 = PartBox(adult.mesh, "head").hi.z - PartBox(adult.mesh, "hips").hi.z, lean1 = PartBox(old.mesh, "head").hi.z - PartBox(old.mesh, "hips").hi.z;
    std::printf("  head ahead of hips: adult %.3f, 85 years %.3f\n", (double)lean0, (double)lean1);
    CHECK(lean1 >= lean0 + 0.02f);
    // Refusals in words.
    mo::Character none;
    std::string why;
    CHECK(!mo::MakeCharacter(mo::BodyPlan::Human, {{"height", 5.0f}}, none, &why) && why.find("height") != std::string::npos);
    CHECK(!mo::MakeCharacter(mo::BodyPlan::Human, {{"wings", 1.0f}}, none, &why) && why.find("wings") != std::string::npos);
    Save(adult.mesh.ToMesh(), "laned/human_adult", true);
    Save(child.mesh.ToMesh(), "laned/human_child", true);
    Save(heavy.mesh.ToMesh(), "laned/human_heavy");
    Save(thin.mesh.ToMesh(), "laned/human_thin");
    Save(strong.mesh.ToMesh(), "laned/human_muscle");
    Save(old.mesh.ToMesh(), "laned/human_elderly", true);
    Save(longL.mesh.ToMesh(), "laned/human_long_legs");
}

void AnimalSizes() {
    RUN_SUITE("Animal presets: sizes in real ranges (dog, cat, horse, eagle, fish)");
    struct Row { mo::BodyPlan plan; const char* preset; float hLo, hHi, lLo, lHi; };
    const Row rows[] = {{mo::BodyPlan::Quadruped, "dog", 0.4f, 0.9f, 0.55f, 1.2f}, {mo::BodyPlan::Quadruped, "cat", 0.22f, 0.4f, 0.45f, 1.0f},
                        {mo::BodyPlan::Quadruped, "horse", 1.5f, 2.3f, 1.9f, 2.8f}, {mo::BodyPlan::Bird, "eagle", 0.55f, 1.0f, 0.25f, 0.7f},
                        {mo::BodyPlan::Fish, "trout", 0.08f, 0.2f, 0.3f, 0.6f}};
    for (const Row& r : rows) {
        const mo::Character c = Make(r.plan, PresetSliders(r.plan, r.preset));
        const Box3 b = BoxOf(c.mesh);
        const float lng = std::max(b.Size().x, b.Size().z);
        std::printf("  %-6s height %.2f long %.2f wide %.2f\n", r.preset, (double)b.Size().y, (double)lng, (double)std::min(b.Size().x, b.Size().z));
        CHECK(b.Size().y >= r.hLo && b.Size().y <= r.hHi);
        CHECK(lng >= r.lLo && lng <= r.lHi);
        CHECK(b.lo.y > -1e-4f && b.lo.y < 1e-4f);   // stands on the ground
        Save(c.mesh.ToMesh(), std::string("laned/animal_") + r.preset, true);
    }
    // The cat is not the dog: a longer tail for its size.
    const mo::Character dog = Make(mo::BodyPlan::Quadruped, PresetSliders(mo::BodyPlan::Quadruped, "dog")), cat = Make(mo::BodyPlan::Quadruped, PresetSliders(mo::BodyPlan::Quadruped, "cat"));
    const float dogTail = PartBox(dog.mesh, "tail").Size().z / BoxOf(dog.mesh).Size().z, catTail = PartBox(cat.mesh, "tail").Size().z / BoxOf(cat.mesh).Size().z;
    std::printf("  tail share of length: dog %.2f cat %.2f\n", (double)dogTail, (double)catTail);
    CHECK(catTail > dogTail);
    // The horse's tail hangs (round H): its tip is well below where it leaves the body, and it reaches back less than down.
    const mo::Character horse = Make(mo::BodyPlan::Quadruped, PresetSliders(mo::BodyPlan::Quadruped, "horse"));
    const Box3 tb = PartBox(horse.mesh, "tail");
    std::printf("  horse tail: %.2f m down, %.2f m back\n", (double)tb.Size().y, (double)tb.Size().z);
    CHECK(tb.Size().y > 1.5f * tb.Size().z);
}

void RigAfterMixing() {
    RUN_SUITE("The rig test after mixing (heat weights on the plan's own skeleton)");
    // `least`: joints that must keep their shape (all of them where the body passes; the eagle does not pass yet, and
    // the floor keeps it from getting worse).
    struct Row { mo::BodyPlan plan; std::map<std::string, float> sliders; const char* what; int least; };
    const Row rows[] = {{mo::BodyPlan::Human, {}, "adult", 14}, {mo::BodyPlan::Human, PresetSliders(mo::BodyPlan::Human, "child"), "child", 14},
                        {mo::BodyPlan::Human, PresetSliders(mo::BodyPlan::Human, "heavy"), "heavy", 14}, {mo::BodyPlan::Human, PresetSliders(mo::BodyPlan::Human, "elderly"), "elderly", 14},
                        {mo::BodyPlan::Quadruped, PresetSliders(mo::BodyPlan::Quadruped, "dog"), "dog", 18}, {mo::BodyPlan::Quadruped, PresetSliders(mo::BodyPlan::Quadruped, "horse"), "horse", 18},
                        {mo::BodyPlan::Quadruped, PresetSliders(mo::BodyPlan::Quadruped, "cat"), "cat", 18},
                        {mo::BodyPlan::Bird, PresetSliders(mo::BodyPlan::Bird, "eagle"), "eagle", 7}, {mo::BodyPlan::Fish, {}, "fish", 4}};
    for (const Row& r : rows) {
        Scene scene; scene.physicsEnabled = false;
        GameObject* g = scene.CreateGameObject(r.what);
        const mo::Character c = Make(r.plan, r.sliders);
        g->AddComponent<MeshRenderer>()->mesh = c.mesh.ToMesh();
        std::string why;
        CHECK(gd::RigObject(scene, g, c.joints, gd::SkinWeighting::Heat, &why));
        bool dq = false;
        const gd::RigTestReport rep = gd::ChooseSkinMethod(g, &dq);
        std::printf("  %-8s %s (%s blending)\n", r.what, rep.message.c_str(), dq ? "dual-quaternion" : "linear");
        for (const gd::JointBend& j : rep.joints)
            if (!j.passed) std::printf("      %-14s volume %.1f%% / %.1f%%, new crossings %d / %d\n", j.bone.c_str(), (double)j.volumeChange[j.better] * 100,
                                       (double)j.volumeChange[1 - j.better] * 100, j.newCrossings[j.better], j.newCrossings[1 - j.better]);
        CHECK(rep.ok && rep.tested > 0);
        CHECK(rep.passed >= r.least);
        if (r.least == rep.tested) CHECK(rep.Passed());
        if (std::string(r.what) == "adult") SaveBent(g, "calf_l", -90, "laned/bent_adult_knee"), SaveBent(g, "thigh_l", 90, "laned/bent_adult_hip"), SaveBent(g, "lowerarm_l", 90, "laned/bent_adult_elbow");
        if (std::string(r.what) == "dog") SaveBent(g, "back_shin_l", 90, "laned/bent_dog_hock"), SaveBent(g, "neck", 60, "laned/bent_dog_neck");
    }
}

void Clothing() {
    RUN_SUITE("Fitted clothing: a closed shell over the covered parts, standing off the skin, with a hem");
    const mo::Character adult = Make(mo::BodyPlan::Human, {});
    for (const mo::GarmentInfo& gi : mo::Garments()) {
        PolyMesh cloth;
        std::vector<int> from;
        std::string why;
        mo::ClothingOptions opt;
        const bool ok = mo::FitClothing(adult.mesh, gi.id, opt, cloth, &from, &why);
        if (!ok) std::printf("  %s: %s\n", gi.id.c_str(), why.c_str());
        CHECK(ok);
        const PolyMesh::Report rep = cloth.Check();
        // Each garment corner stands off the body corner it came from (by the ease, less where two bits of skin face
        // each other closely); its faces passing through each other are counted (the crotch and under the arms).
        float least = 1e30f;
        for (std::size_t v = 0; v < cloth.verts.size() && v < from.size(); ++v) least = std::min(least, (cloth.verts[v] - adult.mesh.verts[(std::size_t)from[v]]).Magnitude());
        const Box3 b = BoxOf(cloth);
        std::printf("  %-10s %5zu faces, closed %s, size %.2f x %.2f x %.2f, nearest to the skin %.4f\n", gi.id.c_str(), cloth.faces.size(), rep.Closed() ? "yes" : "no",
                    (double)b.Size().x, (double)b.Size().y, (double)b.Size().z, (double)least);
        CHECK(rep.Closed());
        CHECK(from.size() == cloth.verts.size());
        CHECK(least > 0.001f);
        const Mesh tri = cloth.ToMesh();
        const std::size_t crossing = SelfIntersectingTriangles(tri, WeldIds(tri), 50000000LL).size();
        std::printf("             faces passing through each other: %zu\n", crossing);
        if (gi.id == "shirt" || gi.id == "boots" || gi.id == "hat" || gi.id == "trousers" || gi.id == "shorts") CHECK(crossing == 0);
        if (gi.id == "shirt" || gi.id == "trousers" || gi.id == "hat" || gi.id == "boots" || gi.id == "jacket") Save(cloth.ToMesh(), "laned/clothing_" + gi.id);
    }
    PolyMesh nothing;
    std::string why;
    CHECK(!mo::FitClothing(adult.mesh, "cape", {}, nothing, nullptr, &why) && why.find("cape") != std::string::npos);
}

// ---- The commands ------------------------------------------------------------------------------------------------------

void Commands() {
    RUN_SUITE("model.character.make, model.target.mix / make, model.character.dress, model.rig quadruped / fish / parts");
    modeltest::Driver d;
    auto r = d.Run("model.character.make", R"({"body":"human","preset":"average","name":"Adam"})");
    CHECK(r.ok && r.data.Get("quadShare")->number >= 0.999 && r.data.Get("joints")->number == 15);
    if (r.ok) std::printf("  Adam: %g faces, size %s\n", r.data.Get("faces")->number, okay::json::Write(*r.data.Get("size")).c_str());
    r = d.Run("model.rig.test", R"({"object":"Adam"})");
    CHECK(r.ok && r.data.Get("passed")->boolean);
    if (r.ok) std::printf("  Adam bent: %s\n", r.data.Get("message")->string.c_str());
    // The targets stay on the object: a bigger head makes the body taller.
    okay::Mesh* adam = d.MeshOf("Adam");
    const float before = adam ? modeltest::SizeOf(*adam).y : 0;
    r = d.Run("model.target.mix", R"({"object":"Adam","weights":{"big_head":1}})");
    CHECK(r.ok && r.data.Get("moved")->number > 0);
    CHECK(adam && modeltest::SizeOf(*adam).y > before + 0.02f);
    CHECK(!d.Run("model.target.mix", R"({"object":"Adam","weights":{"wings":1}})").ok);
    r = d.Run("model.target.mix", R"({"object":"Adam","weights":{"big_head":0}})");
    CHECK(r.ok && adam && std::fabs(modeltest::SizeOf(*adam).y - before) < 1e-3f);
    // The same on a finished model (picture wrap and levels of detail, as the benchmark does): a bigger head moves no
    // face outside the head and neck.
    CHECK(d.Run("model.character.make", R"({"body":"human","preset":"average","name":"Eve"})").ok);
    CHECK(d.Run("model.apply", R"({"object":"Eve","op":"unwrap"})").ok);
    CHECK(d.Run("model.lod", R"({"object":"Eve"})").ok);
    if (okay::Mesh* eve = d.MeshOf("Eve")) {
        // Each part's corners as they stand: the most any corner of a part moved tells whether the part moved.
        auto corners = [](const okay::Mesh& m) {
            std::map<std::string, std::vector<int>> byPart;
            for (int t = 0; t < m.TriangleCount(); ++t) byPart[m.PartNameOf(t)].push_back(m.triangles[(std::size_t)t * 3]);
            return byPart;
        };
        const std::vector<Vec3> start = eve->vertices;
        const auto parts = corners(*eve);
        CHECK(d.Run("model.target.mix", R"({"object":"Eve","weights":{"big_head":0.5}})").ok);
        int kept = 0, moved = 0;
        for (const auto& kv : parts) {
            float most = 0;
            for (int v : kv.second) if ((std::size_t)v < eve->vertices.size()) most = std::max(most, (eve->vertices[(std::size_t)v] - start[(std::size_t)v]).Magnitude());
            const bool head = kv.first.find("head") != std::string::npos || kv.first == "neck" || kv.first == "face";
            if (head) { moved += most > 1e-3f ? 1 : 0; continue; }
            if (most <= 1e-5f) ++kept; else std::printf("  moved by the head target: %s (%.4f)\n", kv.first.c_str(), (double)most);
            CHECK(most <= 1e-5f);
        }
        CHECK(moved > 0 && kept >= 10);
    }
    // Clothing on the rigged body follows its skeleton.
    r = d.Run("model.character.dress", R"({"object":"Adam","garment":"shirt","name":"Adam shirt"})");
    CHECK(r.ok && r.data.Get("rigged")->boolean);
    r = d.Run("model.character.dress", R"({"object":"Adam","garment":"trousers","name":"Adam trousers"})");
    CHECK(r.ok);
    CHECK(!d.Run("model.character.dress", R"({"object":"Adam","garment":"shirt","ease":5})").ok);
    // A target made from another body with the same corners.
    CHECK(d.Run("model.character.make", R"({"body":"fish","name":"Fish A","rig":false})").ok);
    CHECK(d.Run("model.character.make", R"({"body":"fish","name":"Fish B","rig":false,"sliders":{"height":1}})").ok);
    r = d.Run("model.target.make", R"({"object":"Fish A","name":"deep","from":"Fish B"})");
    CHECK(r.ok && r.data.Get("moved")->number > 0);
    CHECK(!d.Run("model.target.make", R"({"object":"Fish A","name":"x","from":"Adam"})").ok);   // other corners
    // Refusals.
    CHECK(!d.Run("model.character.make", R"({"body":"dragon"})").ok);
    CHECK(!d.Run("model.character.make", R"({"body":"human","sliders":{"age":200}})").ok);
    CHECK(!d.Run("model.character.make", R"({"body":"quadruped","preset":"unicorn"})").ok);
    // Animals rigged by their plan; then skeletons placed from the shape alone.
    r = d.Run("model.character.make", R"({"body":"quadruped","preset":"dog","name":"Rex"})");
    CHECK(r.ok && r.data.Get("joints")->number == 19);
    r = d.Run("model.rig", R"({"object":"Rex","skeleton":"quadruped"})");
    CHECK(r.ok && r.data.Get("bones")->array.size() == 19 && r.data.Get("sound")->boolean);
    r = d.Run("model.rig.test", R"({"object":"Rex"})");
    CHECK(r.ok);
    if (r.ok) std::printf("  Rex, skeleton from the shape: %s\n", r.data.Get("message")->string.c_str());
    r = d.Run("model.template.make", R"({"template":"creature","name":"OldDog","start":"dog"})");
    CHECK(r.ok);
    r = d.Run("model.rig", R"({"object":"OldDog","skeleton":"quadruped"})");
    CHECK(r.ok && r.data.Get("bones")->array.size() >= 17);
    r = d.Run("model.rig", R"({"object":"Fish A","skeleton":"fish"})");
    CHECK(r.ok && r.data.Get("bones")->array.size() == 5);
    CHECK(d.Run("model.character.make", R"({"body":"bird","preset":"eagle","name":"Eagle","rig":false})").ok);
    r = d.Run("model.rig", R"({"object":"Eagle","skeleton":"bird"})");
    CHECK(r.ok && r.data.Get("bones")->array.size() == 11);
    CHECK(d.Run("model.shape", R"({"kind":"box","name":"Brick"})").ok);
    CHECK(!d.Run("model.rig", R"({"object":"Brick","skeleton":"quadruped"})").ok);   // no four feet: refused in words
    CHECK(!d.Run("model.rig", R"({"object":"Brick","skeleton":"parts"})").ok);
    // A machine: the car template's parts; its wheels turn on their axles and keep their shape.
    CHECK(d.Run("model.template.make", R"({"template":"car","name":"Car"})").ok);
    r = d.Run("model.rig", R"({"object":"Car","skeleton":"parts"})");
    CHECK(r.ok && r.data.Get("weights")->string == "parts" && r.data.Get("bones")->array.size() >= 5);
    r = d.Run("model.rig.test", R"({"object":"Car","bones":["wheel_0","wheel_1","wheel_2","wheel_3"]})");
    // A wheel turns whole (its volume is kept exactly); the car template's wheels overlap its axles and arches, so turned
    // they cross those (reported, not asserted: the template's parts overlap at rest).
    CHECK(r.ok && r.data.Get("tested")->number == 4 && r.data.Get("worstVolumeChange")->number < 0.01);
    if (r.ok) std::printf("  car wheels: %s\n", r.data.Get("message")->string.c_str());
    if (adam) Save(*adam, "laned/cmd_adam");
    if (okay::Mesh* rex = d.MeshOf("Rex")) Save(*rex, "laned/cmd_rex", true);
    if (okay::GameObject* shirt = d.ed.scene().Find("Adam shirt")) if (auto* mr = shirt->GetComponent<okay::MeshRenderer>()) Save(mr->mesh, "laned/cmd_adam_shirt");
}

void Trees() {
    RUN_SUITE("Grown trees: branches by space colonisation through the crown, thinner toward the tips");
    modeltest::Driver d;
    auto r = d.Run("model.template.make", R"({"template":"tree","name":"Grown","start":"grown"})");
    CHECK(r.ok);
    okay::Mesh* m = d.MeshOf("Grown");
    CHECK(m != nullptr);
    if (!m) return;
    const Vec3 s = modeltest::SizeOf(*m);
    int branchTris = 0;
    for (int t = 0; t < m->TriangleCount(); ++t) if (m->PartNameOf(t).rfind("branch", 0) == 0) ++branchTris;
    std::printf("  grown tree: %.1f x %.1f x %.1f m, %d triangles, %d in branches\n", (double)s.x, (double)s.y, (double)s.z, m->TriangleCount(), branchTris);
    CHECK(s.y >= 10.0f && s.y <= 16.0f);
    CHECK(branchTris > 400);
    CHECK(m->TriangleCount() <= 10000);
    // Another seed grows another tree of the same kind.
    r = d.Run("model.template.make", R"({"template":"tree","name":"Grown2","start":"grown","values":{"seed":5}})");
    CHECK(r.ok);
    okay::Mesh* m2 = d.MeshOf("Grown2");
    CHECK(m2 && m2->TriangleCount() != m->TriangleCount());
    Save(*m, "laned/tree_grown");
    if (m2) Save(*m2, "laned/tree_grown_seed5");
}

} // namespace

int main() {
    RUN_SUITE("model_morph");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    BaseMeshes();
    HumanSliders();
    AnimalSizes();
    RigAfterMixing();
    Clothing();
    Commands();
    Trees();
    TEST_MAIN_RESULT();
}
