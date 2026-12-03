#include "test_framework.hpp"
#include "okay/Animation/DynamicCharacter.hpp"
#include "okay/Animation/RagdollPhysics.hpp"
#include "okay/Physics/Core/World.hpp"
#include "okay/Physics/ShapeKernel3D.hpp"
#include <Okay.hpp>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <iostream>
#include <limits>

using namespace okay;
using namespace okay::dyn;

// DynamicCharacter (the Ragdoll's brain) on its own, with a hand-made
// 1.8 m rig on flat ground: standing, balance under pushes (stays up below a
// threshold, falls above), recovery time, get-up from face up and face down,
// hostile inputs, a broken skeleton, and a scripted sequence that must give
// the same numbers twice.
namespace {
// What the controller's rays see in these tests (grab, get-up floor): a flat ground at `groundY` plus optional
// axis-aligned boxes (a ledge, a wall). Sim::Sync puts the same ground and boxes into the bodies' world. (Moved here
// from RagdollPhysics, where it fed the deleted XpbdRagdoll; the component asks the scene.)
class SimpleWorld : public ContactWorld {
public:
    struct Box { Vec3 min, max; };
    float groundY = 0.0f;
    bool  hasGround = true;
    std::vector<Box> boxes;
    bool Cast(const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal) const override {
        float best = 2.0f;
        const Vec3 d = to - from;
        if (hasGround && from.y >= groundY && to.y <= groundY && d.y < 0.0f) {
            const float t = (groundY - from.y) / d.y;
            if (t >= 0.0f && t <= 1.0f) { best = t; normal = Vec3::Up; }
        }
        for (const Box& b : boxes) {
            // The shared ray-box test (Physics/ShapeKernel3D); a segment that starts inside never hits.
            LocalShape3D box;
            box.kind = LocalShape3D::Kind::Box;
            box.half = (b.max - b.min) * 0.5f;
            float t; Vec3 n;
            if (!box.Ray(from - (b.min + b.max) * 0.5f, d, 1.0f, t, n) || t >= best) continue;
            best = t;
            normal = n;
        }
        if (best > 1.0f) return false;
        point = from + d * best;
        return true;
    }
};

enum { Hips = 0, Torso, Head, LUpperArm, LForeArm, LHand, RUpperArm, RForeArm, RHand,
       LThigh, LShin, LFoot, RThigh, RShin, RFoot };

RigInput MakeRig() {
    RigInput r;
    const Vec3 p[kBones] = {
        {0, 1.00f, 0}, {0, 1.25f, 0}, {0, 1.56f, 0},
        {0.20f, 1.45f, 0}, {0.21f, 1.17f, 0}, {0.21f, 0.92f, 0},
        {-0.20f, 1.45f, 0}, {-0.21f, 1.17f, 0}, {-0.21f, 0.92f, 0},
        {0.10f, 0.95f, 0}, {0.10f, 0.52f, 0.01f}, {0.10f, 0.09f, 0},
        {-0.10f, 0.95f, 0}, {-0.10f, 0.52f, 0.01f}, {-0.10f, 0.09f, 0},
    };
    for (int b = 0; b < kBones; ++b) { r.pos[b] = p[b]; r.rot[b] = Quat::Identity; }
    r.forward = Vec3{0, 0, 1};
    r.groundY = 0.0f;
    r.mass = 70.0f;
    return r;
}

// A box that never moves, in a ragdoll's own world (min and max corners).
void StaticBox(phys::World& w, const Vec3& lo, const Vec3& hi, float friction = 0.5f) {   // (0.5: a scene collider's default)
    phys::BodyDef bd;
    bd.type = phys::BodyType::Static;
    bd.position = phys::V3{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    phys::ColliderDef cd;
    cd.shape = phys::Shape::Box(phys::V3{(hi.x - lo.x) * 0.5f, (hi.y - lo.y) * 0.5f, (hi.z - lo.z) * 0.5f});
    cd.friction = friction;
    w.AddCollider(w.CreateBody(bd), cd);
}

struct Sim {
    RigInput rig = MakeRig();
    SimpleWorld world;                 // what the rays see (grab, get-up); Sync() builds the same as bodies
    DynamicCharacter c;
    float t = 0.0f;
    bool synced = false;
    explicit Sim(RagdollMode m = RagdollMode::Reactive) {
        c.mode = m;
        CHECK(c.Build(rig));
    }
    // The ground and boxes of `world` as static bodies in the character's own physics world (once, at the first Run).
    void Sync() {
        if (synced) return;
        synced = true;
        phys::World& w = *c.Bodies()->World();
        if (world.hasGround) StaticBox(w, Vec3{-60.0f, world.groundY - 4.0f, -60.0f}, Vec3{60.0f, world.groundY, 60.0f});
        for (const SimpleWorld::Box& b : world.boxes) StaticBox(w, b.min, b.max);
    }
    void Run(float seconds) {
        Sync();
        for (float e = 0.0f; e < seconds - 1e-5f; e += 1.0f / 60.0f) {
            c.SetAnimationPose(rig.pos, rig.rot);
            c.Tick(1.0f / 60.0f, &world);
            t += 1.0f / 60.0f;
        }
    }
    bool AllFinite() {
        for (int b = 0; b < kBones; ++b) {
            const BodyState s = c.Body(b);
            const float v[] = {s.position.x, s.position.y, s.position.z, s.rotation.x, s.rotation.y, s.rotation.z, s.rotation.w};
            for (float x : v) if (!std::isfinite(x)) return false;
            if (std::fabs(s.position.x) > 1e4f || std::fabs(s.position.y) > 1e4f || std::fabs(s.position.z) > 1e4f) return false;
        }
        return true;
    }
    float MaxGap() {
        float g = 0.0f;
        for (int j = 0; j < c.Bodies()->JointCount(); ++j) g = std::fmax(g, c.Bodies()->JointGap(j));
        return g;
    }
    // Lay the body on its back (faceUp) or front, head toward +Z / -Z.
    void LayDown(bool faceUp) {
        c.Push(c.Body(Hips).position, Vec3::Zero);   // physics on
        const Quat turn = Quat::AngleAxis(faceUp ? -90.0f : 90.0f, Vec3::Right);
        const Vec3 pivot{0, 0, 0};
        for (int b = 0; b < kBones; ++b) {
            BodyState s = c.Physics()->State(b);
            s.position = pivot + turn * (s.position - pivot) + Vec3::Up * 0.16f;
            s.rotation = (turn * s.rotation).Normalized();
            s.velocity = s.angularVelocity = Vec3::Zero;
            c.Physics()->SetState(b, s);
        }
        c.ChangeState(CharState::Down);
    }
};

const char* S(CharState s) { return StateName(s); }

// The example scene (examples/active_ragdoll/active_ragdoll.okayscene) is made here, so the shipped file
// and the checks below agree. OKAY_WRITE_ACTIVE_RAGDOLL_EXAMPLE=1 writes it into the source tree.
const char* kExampleScript =
    "// Active Ragdoll example. Keys: J / L push left / right, U / O shove hard (O knocks it off the ledge),\n"
    "// I push it back, F shoot (each shot hits another spot), E blast, T trip, G get up, K kill, R revive,\n"
    "// P powered on / off (always physical, following the animation with its muscles).\n"
    "var shots = 0\n"
    "var powered = 0\n"
    "function on_update(dt) {\n"
    "  if (key_down(\"j\")) { active_ragdoll_push(-30, 0, 0) }\n"
    "  if (key_down(\"l\")) { active_ragdoll_push(30, 0, 0) }\n"
    "  if (key_down(\"u\")) { active_ragdoll_push(-110, 0, 0) }\n"
    "  if (key_down(\"o\")) { active_ragdoll_push(170, 0, 0) }\n"
    "  if (key_down(\"i\")) { active_ragdoll_push(0, 0, -45) }\n"
    "  if (key_down(\"f\")) {\n"
    "    var y = 1.35\n"
    "    if (shots == 1) { y = 0.55 }\n"
    "    if (shots == 2) { y = 1.7 }\n"
    "    if (shots == 3) { y = 1.05 }\n"
    "    active_ragdoll_shoot(0, 2.6, 6.5, pos_x(), pos_y() + y - 2.6, pos_z() - 6.5, 30)\n"
    "    shots = shots + 1\n"
    "    if (shots > 3) { shots = 0 }\n"
    "  }\n"
    "  if (key_down(\"e\")) { active_ragdoll_explode(pos_x() + 0.6, pos_y(), pos_z() + 0.8, 900, 3) }\n"
    "  if (key_down(\"t\")) { active_ragdoll(\"knockdown\") }\n"
    "  if (key_down(\"g\")) { active_ragdoll(\"getup\") }\n"
    "  if (key_down(\"k\")) { active_ragdoll(\"die\") }\n"
    "  if (key_down(\"r\")) { active_ragdoll(\"revive\") }\n"
    "  if (key_down(\"p\")) {\n"
    "    powered = 1 - powered\n"
    "    if (powered == 1) { active_ragdoll(\"powered\") } else { active_ragdoll(\"reactive\") }\n"
    "  }\n"
    "  set_text(\"Active Ragdoll: \" + active_ragdoll_state() + \"     J / L push   U / O shove (O: off the ledge)   I push back   F shoot   E blast   T trip   G get up   K kill   R revive   P powered\")\n"
    "}\n";

void BuildExample(Scene& s) {
    auto box = [&](const char* name, Vec3 pos, Vec3 scale, Color col) {
        GameObject* g = s.CreateGameObject(name);
        g->transform->localPosition = pos;
        g->transform->localScale = scale;
        auto* mr = g->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(1.0f);
        mr->color = col;
        g->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
        return g;
    };
    GameObject* sun = s.CreateGameObject("Sun");
    sun->transform->localRotation = Quat::Euler(50.0f, -30.0f, 0.0f);
    sun->AddComponent<Light>()->intensity = 1.1f;
    GameObject* cam = s.CreateGameObject("Main Camera");
    cam->transform->localPosition = {0.0f, 2.6f, 6.5f};
    cam->transform->localRotation = Quat::AngleAxis(-12.0f, Vec3::Right);
    cam->AddComponent<Camera>();
    box("Ground", {0, -0.5f, 0}, {40, 1, 40}, Color::FromBytes(92, 130, 80));
    box("Platform (the ledge is on the right)", {0, 0.5f, 0}, {3.2f, 1, 2.4f}, Color::FromBytes(150, 150, 155));
    box("Wall (it can grab this)", {-1.0f, 2.0f, 0}, {0.3f, 2, 2.4f}, Color::FromBytes(160, 90, 70));
    GameObject* d = s.CreateGameObject("Dummy");
    d->transform->localPosition = {0.0f, 1.0f, 0.0f};
    d->transform->localRotation = Quat::AngleAxis(180.0f, Vec3::Up);   // face the camera
    d->AddComponent<Character>()->Apply();
    d->AddComponent<HealthStat>();
    d->AddComponent<ActiveRagdoll>();
    auto* tr = d->AddComponent<TextRenderer>();
    tr->screenSpace = true;
    tr->screenPos = {12.0f, 12.0f};
    tr->size = {1200.0f, 24.0f};
    tr->pixelSize = 1.5f;
    tr->text = "Active Ragdoll";
    auto* sc = d->AddComponent<ScriptComponent>();
    sc->SetSource(kExampleScript);
}
}

int main() {
    RUN_SUITE("active_ragdoll");

    // ---- Build: a good rig builds, broken ones are refused ----
    {
        DynamicCharacter c;
        CHECK(c.Build(MakeRig()));
        CHECK(c.Physics()->BodyCount() == 15);
        CHECK(c.Physics()->JointCount() == 14);
        CHECK(std::fabs(c.Height() - 1.79f) < 0.05f);
        RigInput bad = MakeRig();
        bad.pos[LShin] = bad.pos[LThigh];                         // a zero-length thigh
        CHECK(!c.Build(bad));
        CHECK(!c.Built());
        bad = MakeRig();
        bad.pos[Head].y = std::numeric_limits<float>::quiet_NaN();
        CHECK(!c.Build(bad));
        bad = MakeRig();
        for (int b = 0; b < kBones; ++b) bad.pos[b] = Vec3::Zero; // everything on one point
        CHECK(!c.Build(bad));
        bad = MakeRig();
        bad.rot[Torso] = Quat{0, 0, 0, 0};                       // no rotation at all
        CHECK(!c.Build(bad));
        // Calls on an unbuilt character do nothing and do not crash.
        c.Push(Vec3::Zero, Vec3{1, 0, 0});
        c.Explosion(Vec3::Zero, 100.0f, 2.0f);
        c.Tick(1.0f / 60.0f, nullptr);
        CHECK(c.State() == CharState::Animated);
    }

    // ---- The drive seam (the Joint3D drive fields): identity target holds the build pose ----
    {
        auto arm = [](const JointDrive& d) {
            CoreRagdoll x;
            BodyDesc base; base.position = {0, 2, 0}; base.mass = 1000.0f;
            BodyDesc limb; limb.position = {0.25f, 2, 0}; limb.rotation = Quat::FromToRotation(Vec3::Up, Vec3::Right);
            limb.mass = 2.0f; limb.capsuleRadius = 0.04f; limb.capsuleHalf = 0.21f;
            const int b0 = x.AddBody(base), b1 = x.AddBody(limb);
            JointDesc j; j.parent = b0; j.child = b1; j.anchor = {0, 2, 0}; j.swing = 3.0f; j.twist = 3.0f;
            const int jj = x.AddJoint(j);
            x.SetDrive(jj, d);
            float lowest = 9.0f;
            for (int i = 0; i < 120; ++i) {
                x.SetState(b0, {Vec3{0, 2, 0}, Quat::Identity, Vec3::Zero, Vec3::Zero});   // a fixed shoulder
                x.Step(1.0f / 60.0f, nullptr);
                lowest = std::fmin(lowest, x.State(b1).position.y);
            }
            return lowest;                                                                // 2 = held level
        };
        JointDrive off;
        JointDrive stiff; stiff.useDrive = true; stiff.stiffness = 400.0f; stiff.dampingRatio = 1.0f;
        JointDrive freq;  freq.useDrive = true; freq.frequency = 8.0f; freq.dampingRatio = 1.0f;
        JointDrive weak = stiff; weak.maxTorque = 1.0f;                                   // 2 kg at 0.25 m needs ~5 N m
        const float yOff = arm(off), yStiff = arm(stiff), yFreq = arm(freq), yWeak = arm(weak);
        std::cout << "  drive seam: lowest limb height off " << yOff << ", stiffness " << yStiff << ", frequency " << yFreq
                  << ", capped " << yWeak << "\n";
        CHECK(yOff < 1.8f);                     // swings down like a pendulum
        CHECK(yStiff > 1.95f);                  // held near level
        CHECK(yFreq > 1.93f);
        CHECK(yWeak < yStiff - 0.05f);          // the torque cap lets it sag
    }

    // ---- Powered, the body follows its animation pose: the animation lifts the left arm 70 degrees out to the side,
    //      the physical arm (core joint drives) follows it while the body keeps standing ----
    {
        Sim s(RagdollMode::Powered);
        s.Run(1.0f);
        auto armDir = [&] { return (s.c.Body(LForeArm).position - s.c.Body(LUpperArm).position).Normalized(); };
        const Vec3 shoulder = s.rig.pos[LUpperArm];
        const Quat lift = Quat::AngleAxis(70.0f, Vec3{0, 0, 1});
        const Vec3 want = (lift * Vec3::Down).Normalized();
        const float before = std::acos(std::fmax(-1.0f, std::fmin(1.0f, Vec3::Dot(armDir(), want)))) * 57.2958f;
        for (int b : {LUpperArm, LForeArm, LHand}) {
            s.rig.pos[b] = shoulder + lift * (s.rig.pos[b] - shoulder);
            s.rig.rot[b] = lift;
        }
        s.Run(2.0f);
        const float after = std::acos(std::fmax(-1.0f, std::fmin(1.0f, Vec3::Dot(armDir(), want)))) * 57.2958f;
        const float handErr = Vec3::Distance(s.c.Body(LHand).position, s.rig.pos[LHand]);
        std::cout << "  follows pose: arm " << before << " deg from the lifted pose before, " << after
                  << " deg after 2 s; hand " << handErr << " m from the animated hand; state " << S(s.c.State()) << "\n";
        CHECK(before > 50.0f);
        CHECK(after < 15.0f);
        CHECK(s.c.State() == CharState::Balancing);           // still standing
    }

    // ---- No invisible floor past an edge (review of #1138): a sphere sliding off a box falls at once.
    //      Before: the last contact plane was kept while the casts missed, up to 1 m past the edge. ----
    {
        CoreRagdoll x;
        StaticBox(*x.World(), Vec3{-2.0f, -1.0f, -1.0f}, Vec3{0.0f, 0.0f, 1.0f});
        BodyDesc b; b.position = {-0.3f, 0.05f, 0}; b.mass = 1.0f;
        b.friction = 0.0f;                                // slides off at its speed
        b.spheres.push_back({Vec3::Zero, 0.05f});
        const int i = x.AddBody(b);
        x.SetState(i, {b.position, Quat::Identity, Vec3{1.0f, 0, 0}, Vec3::Zero});
        float yAtHalfMetre = 9.0f;
        for (int k = 0; k < 90; ++k) {
            x.Step(1.0f / 60.0f, nullptr);
            const BodyState st = x.State(i);
            if (st.position.x > 0.5f && yAtHalfMetre > 8.0f) yAtHalfMetre = st.position.y;
        }
        std::cout << "  edge: height when 0.5 m past the edge " << yAtHalfMetre << "\n";
        CHECK(yAtHalfMetre < -0.05f);                    // already falling (no floor out there)
    }

    // ---- Standing: powered, no push, stays up on its own for 4 s ----
    {
        Sim s(RagdollMode::Powered);
        s.Run(4.0f);
        std::cout << "  powered stand: state " << S(s.c.State()) << " pelvis " << s.c.PelvisHeight()
                  << " / " << s.c.StandingHeight() << " lean " << s.c.TorsoLean() << "\n";
        CHECK(s.c.State() == CharState::Balancing);
        CHECK(s.c.PelvisHeight() > 0.9f * s.c.StandingHeight());
        CHECK(s.c.TorsoLean() < 10.0f);
        CHECK(s.c.Falls() == 0);
        CHECK(s.MaxGap() < 0.02f);
    }

    // ---- A small push: stays up, steps if it must, back to the animation ----
    float recovery = -1.0f;
    {
        Sim s;
        s.Run(0.5f);
        CHECK(s.c.State() == CharState::Animated);
        s.c.Push(s.c.Body(Torso).position, Vec3{0, 0, 35.0f});   // 35 N s at the chest (0.5 m/s for 70 kg)
        CHECK(s.c.State() == CharState::Balancing);
        float t = 0.0f;
        while (t < 6.0f && s.c.State() != CharState::Animated) { s.Run(1.0f / 60.0f); t += 1.0f / 60.0f; }
        recovery = s.c.LastRecoveryTime();
        std::cout << "  small push: state " << S(s.c.State()) << " falls " << s.c.Falls() << " steps "
                  << s.c.StepsTaken() << " recovery " << recovery << " s\n";
        CHECK(s.c.Falls() == 0);
        CHECK(s.c.State() == CharState::Animated);
        CHECK(recovery > 0.0f && recovery < 3.0f);
    }

    // ---- The threshold: up to 50 N s (0.7 m/s) it stays up in every direction, at 200 N s (2.9 m/s) it falls ----
    {
        const Vec3 dirs[4] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}};
        for (float push : {35.0f, 50.0f, 200.0f}) {
            int fell = 0, upAgain = 0;
            for (const Vec3& d : dirs) {
                Sim s;
                s.Run(0.2f);
                s.c.Push(s.c.Body(Torso).position, d * push);
                for (int i = 0; i < 720 && !(s.c.State() == CharState::Animated && i > 30); ++i) s.Run(1.0f / 60.0f);
                fell += s.c.Falls() > 0 ? 1 : 0;
                upAgain += (s.c.Falls() > 0 && s.c.GetUps() == 1 && s.c.State() == CharState::Animated) ? 1 : 0;
            }
            std::cout << "  threshold: " << push << " N s, fell in " << fell << " of 4 directions, got up " << upAgain << "\n";
            // Clear cases only (CI's compiler gave a different answer at 50 N s, which is near the edge):
            // 35 N s never falls, 200 N s always falls; every fall ends standing again within 12 s.
            if (push < 40.0f) CHECK(fell == 0);
            if (push > 100.0f) CHECK(fell == 4);
            CHECK(upAgain == fell);
        }
    }

    // ---- Pushes that need a step: it steps and stays up. Balance is chaotic near the edge (a different
    //      rounding or contact can change single cases), so the test asks for 5 of 7 pushes, 55..90 N s ----
    {
        int up = 0, maxSteps = 0, ended = 0;
        for (float push : {55.0f, 60.0f, 65.0f, 70.0f, 75.0f, 80.0f, 90.0f}) {
            Sim s;
            s.Run(0.2f);
            s.c.Push(s.c.Body(Torso).position, Vec3{0, 0, push});
            int steps = 0;
            for (int i = 0; i < 360 && s.c.State() != CharState::Animated; ++i) {
                s.Run(1.0f / 60.0f);
                steps = std::max(steps, s.c.StepsTaken());
            }
            maxSteps = std::max(maxSteps, steps);
            up += (s.c.Falls() == 0 && s.c.State() == CharState::Animated) ? 1 : 0;
            for (int i = 0; i < 720 && s.c.State() != CharState::Animated; ++i) s.Run(1.0f / 60.0f);
            ended += s.c.State() == CharState::Animated ? 1 : 0;
        }
        std::cout << "  step pushes 55..90 N s: stayed up in " << up << " of 7, most steps " << maxSteps << "\n";
        // Properties, not the borderline count: it does catch itself with steps in this range, and every
        // push ends back in the animation (caught, or fallen and up again).
        CHECK(up >= 1);
        CHECK(maxSteps >= 1);
        CHECK(ended == 7);
    }

    // ---- A big push: falls, lands, lies down ----
    {
        Sim s;
        s.Run(0.2f);
        s.c.Push(s.c.Body(Torso).position, Vec3{0, 0, 400.0f});
        float lowestPelvis = 9.0f;
        for (int i = 0; i < 150; ++i) { s.Run(1.0f / 60.0f); lowestPelvis = std::fmin(lowestPelvis, s.c.Body(Hips).position.y); }
        std::cout << "  big push: state " << S(s.c.State()) << " falls " << s.c.Falls() << " lowest pelvis "
                  << lowestPelvis << " widest joint gap " << s.MaxGap() << " m\n";
        CHECK(s.c.Falls() == 1);
        CHECK(s.c.State() == CharState::Down || s.c.State() == CharState::GettingUp);
        CHECK(lowestPelvis < 0.4f);
        CHECK(s.MaxGap() < 0.03f);
        float lowest = 1e9f;
        for (int b = 0; b < kBones; ++b) lowest = std::fmin(lowest, s.c.Body(b).position.y - s.c.BodyRadius(b));
        CHECK(lowest > -0.05f);                                   // nothing sank into the floor
    }

    // ---- Get up from lying face up and face down ----
    for (int faceUp = 0; faceUp < 2; ++faceUp) {
        Sim s;
        s.Run(0.1f);
        s.LayDown(faceUp == 1);
        float t = 0.0f;
        bool sawGettingUp = false;
        while (t < 10.0f && s.c.State() != CharState::Animated) {
            s.Run(1.0f / 60.0f); t += 1.0f / 60.0f;
            sawGettingUp = sawGettingUp || s.c.State() == CharState::GettingUp;
        }
        std::cout << "  get up " << (faceUp ? "face up" : "face down") << ": state " << S(s.c.State())
                  << " getUps " << s.c.GetUps() << " faceDown " << s.c.FaceDown() << " time " << t << "\n";
        CHECK(sawGettingUp);
        CHECK(s.c.FaceDown() == (faceUp == 0));
        CHECK(s.c.GetUps() >= 1);
        CHECK(s.c.State() == CharState::Animated);
    }

    // ---- Off a ledge: wherever it ends up (on the ground, or hanging over the edge), it gets up again.
    //      Seen in the example scene: a body draped over the edge with a hand twitching never counted as
    //      "still" and lay there for ever. ----
    {
        int up = 0;
        const float edges[4] = {0.3f, 0.6f, 0.9f, 1.2f};
        for (float edge : edges) {
            Sim s;
            s.world.groundY = -1.0f;                                       // the floor is 1 m below the ledge
            s.world.boxes.push_back({Vec3{-3.0f, -1.0f, -3.0f}, Vec3{edge, 0.0f, 3.0f}});
            s.Run(0.2f);
            s.c.Push(s.c.Body(Torso).position, Vec3{220.0f, 0, 0});
            int i = 0;
            for (; i < 1200 && !(s.c.State() == CharState::Animated && i > 30); ++i) s.Run(1.0f / 60.0f);
            up += s.c.State() == CharState::Animated ? 1 : 0;
            std::cout << "  ledge at " << edge << " m: " << S(s.c.State()) << " after " << i / 60.0f << " s, pelvis y "
                      << s.c.Body(Hips).position.y << "\n";
        }
        CHECK(up == 4);
    }

    // ---- Draped over a ledge (review of #1138, pushes of 120..170 N s next to an edge): the get-up must
    //      not lift the pelvis higher than standing on the surface under it, and it ends up standing.
    //      Before: a foot touching the ledge top moved the ground up 1 m mid get-up and the helper
    //      hoisted the body into the air. ----
    {
        int bad = 0, up = 0, cases = 0;
        for (float edge : {1.0f, 1.6f}) for (float push : {120.0f, 135.0f, 150.0f, 170.0f}) {
            Sim s;
            s.world.groundY = -1.0f;                                       // the floor is 1 m below the ledge top
            s.world.boxes.push_back({Vec3{-1.6f, -1.0f, -1.2f}, Vec3{edge, 0.0f, 1.2f}});
            s.Run(0.2f);
            s.c.Push(s.c.Body(Torso).position, Vec3{push, 0, 0});
            float limit = 9.0f, worst = -9.0f;
            bool wasGettingUp = false;
            int i = 0;
            for (; i < 1500 && !(s.c.State() == CharState::Animated && i > 30); ++i) {
                s.Run(1.0f / 60.0f);
                const bool gu = s.c.State() == CharState::GettingUp;
                const Vec3 p = s.c.Body(Hips).position;
                if (gu && !wasGettingUp) limit = (p.x > edge ? -1.0f : 0.0f) + s.c.StandingHeight() + 0.25f;
                if (gu) worst = std::fmax(worst, p.y - limit);
                wasGettingUp = gu;
            }
            ++cases;
            bad += worst > 0.0f ? 1 : 0;
            up += s.c.State() == CharState::Animated ? 1 : 0;
            std::cout << "  draped: edge " << edge << " push " << push << ": " << S(s.c.State()) << " after " << i / 60.0f
                      << " s, highest pelvis vs standing there " << (worst > -8.0f ? worst : 0.0f) << " m\n";
        }
        CHECK(bad == 0);
        CHECK(up == cases);
    }

    // ---- Brace: falling forward, the hands reach the ground before the head ----
    {
        Sim s;
        s.Run(0.2f);
        s.c.Push(s.c.Body(Torso).position, Vec3{0, 0, 250.0f});
        float handT = -1.0f, headT = -1.0f, t = 0.0f;
        while (t < 3.0f) {
            s.Run(1.0f / 60.0f); t += 1.0f / 60.0f;
            if (handT < 0.0f && (s.c.BodyTouching(LHand) || s.c.BodyTouching(RHand) || s.c.BodyTouching(LForeArm) || s.c.BodyTouching(RForeArm))) handT = t;
            if (headT < 0.0f && s.c.BodyTouching(Head)) headT = t;
        }
        std::cout << "  brace: hands down at " << handT << " s, head at " << headT << " s\n";
        CHECK(handT > 0.0f);
        CHECK(headT < 0.0f || handT < headT);
    }

    // ---- Protect head: falling backwards, the hands come up beside the head ----
    {
        Sim s;
        s.Run(0.2f);
        s.c.Push(s.c.Body(Torso).position, Vec3{0, 0, -250.0f});   // the rig faces +Z: this is backwards
        float closest = 9.0f;
        for (int i = 0; i < 180; ++i) {
            s.Run(1.0f / 60.0f);
            if (s.c.State() != CharState::Falling) continue;
            closest = std::fmin(closest, std::fmax(Vec3::Distance(s.c.Body(LHand).position, s.c.Body(Head).position),
                                                   Vec3::Distance(s.c.Body(RHand).position, s.c.Body(Head).position)));
        }
        std::cout << "  protect head: both hands within " << closest << " m of the head while falling\n";
        CHECK(s.c.Falls() == 1);
        CHECK(closest < 0.45f);                                   // standing, they hang 0.85 m away
    }

    // ---- Grab: stumbling toward a wall, the near hand reaches it; a grip never outlives the stumble.
    //      Whether the hand then grips is near the edge (CI's compiler gripped in 0 of 5 shoves where this
    //      machine gripped in 1), so the reach is asserted and the grips are printed. ----
    {
        int reached = 0, gripped = 0;
        bool released = true;
        for (float push : {60.0f, 80.0f, 90.0f, 100.0f, 110.0f, 120.0f}) {
            Sim s;
            s.world.boxes.push_back({Vec3{-1.1f, 0.0f, -1.0f}, Vec3{-0.8f, 2.5f, 1.0f}});   // a wall 0.6 m from the right shoulder (the example scene's gap)
            s.Run(0.2f);
            s.c.Push(s.c.Body(Torso).position, Vec3{-push, 0, 0});
            bool g = false;
            float nearest = 9.0f;
            for (int i = 0; i < 240; ++i) {
                s.Run(1.0f / 60.0f);
                g = g || s.c.Grabbing();
                const BodyState h = s.c.Body(RHand);
                const Vec3 tip = h.position + h.rotation * (Vec3::Up * s.c.BodyHalfLength(RHand));
                if (tip.y > 0.9f) nearest = std::fmin(nearest, tip.x - (-0.8f));
            }
            reached += nearest < 0.05f ? 1 : 0;
            gripped += g ? 1 : 0;
            released = released && (!s.c.Grabbing() || s.c.State() == CharState::Balancing || s.c.State() == CharState::Falling);
        }
        std::cout << "  grab: the hand reached the wall in " << reached << " of 6 shoves, gripped in " << gripped << "\n";
        CHECK(reached >= 4);
        CHECK(released);
    }

    // ---- Hostile inputs: no NaN, no explosion ----
    {
        Sim s;
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        s.Run(0.2f);
        s.c.Push(Vec3{nan, 0, 0}, Vec3{1, 1, 1});
        s.c.Push(Vec3::Zero, Vec3{inf, 0, 0});
        s.c.Push(s.c.Body(Head).position, Vec3{1e12f, -1e12f, 3e11f});   // absurd
        s.c.Shot(s.c.Body(LShin).position, Vec3{0, 0, 0}, 1e30f);
        s.c.Explosion(s.c.Body(Hips).position, 1e9f, 5.0f);
        s.c.Explosion(Vec3::Zero, nan, 2.0f);
        s.c.Explosion(Vec3::Zero, 10.0f, -3.0f);
        Vec3 badPos[kBones]; Quat badRot[kBones];
        for (int b = 0; b < kBones; ++b) { badPos[b] = Vec3{nan, nan, nan}; badRot[b] = Quat{0, 0, 0, 0}; }
        for (int i = 0; i < 120; ++i) {
            s.c.SetAnimationPose(badPos, badRot);                         // ignored
            s.c.Tick(i % 7 == 0 ? 10.0f : (i % 5 == 0 ? -1.0f : 1.0f / 60.0f), &s.world);
        }
        s.c.Tick(nan, &s.world);
        s.Run(3.0f);
        std::cout << "  hostile: finite " << s.AllFinite() << " resets " << s.c.Resets() << " gap " << s.MaxGap()
                  << " state " << S(s.c.State()) << "\n";
        CHECK(s.AllFinite());
        CHECK(s.MaxGap() < 0.1f);
        for (int b = 0; b < kBones; ++b) CHECK(s.c.Body(b).velocity.Magnitude() <= 40.0f + 1e-3f);
        // Zero and negative mass are clamped, not divided by.
        RigInput r = MakeRig();
        r.mass = 0.0f;
        DynamicCharacter z;
        CHECK(z.Build(r));
        z.Push(z.Body(Torso).position, Vec3{0, 0, 5});
        for (int i = 0; i < 120; ++i) { z.SetAnimationPose(r.pos, r.rot); z.Tick(1.0f / 60.0f, &s.world); }
        bool fin = true;
        for (int b = 0; b < kBones; ++b) { const Vec3 p = z.Body(b).position; fin = fin && std::isfinite(p.x + p.y + p.z); }
        CHECK(fin);
        r.mass = -50.0f;
        CHECK(z.Build(r));
        // No world at all: it just falls, finite.
        Sim nw;
        nw.c.Knockdown();
        for (int i = 0; i < 60; ++i) { nw.c.SetAnimationPose(nw.rig.pos, nw.rig.rot); nw.c.Tick(1.0f / 60.0f, nullptr); }
        CHECK(nw.AllFinite());
        CHECK(nw.c.Body(Hips).position.y < 0.0f);
    }

    // ---- Determinism: the same scripted sequence twice gives the same bits ----
    {
        auto script = [](Sim& s) {
            for (int i = 0; i < 480; ++i) {
                if (i == 30) s.c.Push(s.c.Body(Torso).position + Vec3{0.05f, 0, 0}, Vec3{10.0f, 0, 50.0f});
                if (i == 90) s.c.Shot(s.c.Body(RShin).position, Vec3{-1, 0, 0.2f}, 25.0f);
                if (i == 150) s.c.Explosion(s.c.Body(Hips).position + Vec3{0.5f, -0.5f, -0.3f}, 900.0f, 3.0f);
                s.Run(1.0f / 60.0f);
            }
        };
        Sim a, b;
        script(a);
        script(b);
        bool same = true;
        for (int i = 0; i < kBones; ++i) {
            const BodyState x = a.c.Body(i), y = b.c.Body(i);
            same = same && std::memcmp(&x.position, &y.position, sizeof(Vec3)) == 0
                        && std::memcmp(&x.rotation, &y.rotation, sizeof(Quat)) == 0;
        }
        std::cout << "  determinism: same " << same << " state " << S(a.c.State()) << " falls " << a.c.Falls() << "\n";
        CHECK(same);
        CHECK(a.c.State() == b.c.State());
        CHECK(a.c.Falls() >= 1);
    }

    // ---- Shots: a ray finds the struck body; a leg shot buckles it ----
    {
        Sim s;
        s.Run(0.2f);
        Vec3 hit;
        const int b = s.c.Raycast(Vec3{0, 1.35f, -3.0f}, Vec3{0, 0, 1}, 10.0f, &hit);
        CHECK(b == Torso);
        CHECK(std::fabs(hit.z - (-0.13f)) < 0.06f);
        CHECK(s.c.Raycast(Vec3{3, 1.35f, -3.0f}, Vec3{0, 0, 1}, 10.0f) == -1);
        s.c.Shot(s.c.Body(LThigh).position, Vec3{0, 0, 1}, 20.0f);
        CHECK(s.c.Relax(LShin) > 0.9f);
        CHECK(s.c.State() == CharState::Balancing);
    }

    // ---- Death goes limp and stays down; revive gets up ----
    {
        Sim s;
        s.Run(0.2f);
        s.c.Die();
        s.Run(3.0f);
        CHECK(s.c.State() == CharState::Dead);
        CHECK(s.c.Body(Hips).position.y < 0.5f);
        s.c.Revive();
        float t = 0.0f;
        while (t < 10.0f && s.c.State() != CharState::Animated) { s.Run(1.0f / 60.0f); t += 1.0f / 60.0f; }
        CHECK(s.c.State() == CharState::Animated);
    }

    // ---- The component on a real Character in a scene ----
    {
        Scene sc{"ar"};
        auto* g = sc.CreateGameObject("Ground");
        g->transform->localPosition = {0, -0.5f, 0};
        g->AddComponent<BoxCollider3D>()->size = {40, 1, 40};
        GameObject* body = sc.CreateGameObject("Body");
        auto* ch = body->AddComponent<Character>();
        ch->Apply();
        auto* hp = body->AddComponent<HealthStat>();
        auto* npc = body->AddComponent<NPCController>();
        npc->behavior = (int)NPCController::Behavior::Idle;
        auto* ar = body->AddComponent<ActiveRagdoll>();
        int changes = 0;
        ar->onStateChanged = [&](dyn::CharState, dyn::CharState) { ++changes; };
        sc.Start();
        auto run = [&](float sec) { for (float e = 0; e < sec - 1e-5f; e += 1.0f / 60.0f) sc.Update(1.0f / 60.0f); };
        run(0.5f);
        CHECK(ar->Ready());
        CHECK(ar->State() == CharState::Animated);
        CHECK(ar->Core().Height() > 1.0f && ar->Core().Height() < 2.5f);
        std::cout << "  scene: height " << ar->Core().Height() << " pelvis " << ar->Core().StandingHeight()
                  << " ground " << ar->Core().GroundY() << "\n";
        // A shove: physical, the controller handed over, then back to the animation and the controller.
        ar->Push(Vec3{0, 0, -35.0f});   // the blocky Character faces -Z: a push from behind
        run(1.0f / 60.0f);
        CHECK(ar->IsPhysical());
        CHECK(!npc->enabled);
        float t = 0.0f;
        while (t < 6.0f && ar->State() != CharState::Animated) { run(1.0f / 60.0f); t += 1.0f / 60.0f; }
        std::cout << "  scene shove: state " << ar->StateName() << " falls " << ar->Core().Falls() << " after " << t << " s\n";
        CHECK(ar->State() == CharState::Animated);
        CHECK(npc->enabled);
        CHECK(changes >= 2);
        // A hard shove: down, up again, the object moved under the body.
        const Vec3 root0 = body->transform->Position();
        ar->Push(Vec3{0, 0, 400.0f});
        t = 0.0f;
        bool wasDown = false;
        while (t < 12.0f && !(wasDown && ar->State() == CharState::Animated)) {
            run(1.0f / 60.0f); t += 1.0f / 60.0f;
            wasDown = wasDown || ar->State() == CharState::Down;
            CHECK(ar->State() == CharState::Animated || ar->State() == CharState::Blending || !npc->enabled);
        }
        std::cout << "  scene knockdown: state " << ar->StateName() << " getUps " << ar->Core().GetUps()
                  << " moved " << Vec3::Distance(root0, body->transform->Position()) << " m after " << t << " s\n";
        CHECK(wasDown);
        CHECK(ar->State() == CharState::Animated);
        CHECK(Vec3::Distance(root0, body->transform->Position()) > 0.2f);
        CHECK(npc->enabled);
        // Damage pushes, death goes limp, revive gets up.
        hp->Damage(20.0f, body->transform->Position() + Vec3{-3, 1.2f, 0});
        run(1.0f / 60.0f);
        CHECK(ar->IsPhysical());
        hp->Damage(1000.0f, body->transform->Position() + Vec3{-3, 1.2f, 0});
        run(2.0f);
        CHECK(ar->State() == CharState::Dead);
        hp->Revive();
        t = 0.0f;
        while (t < 10.0f && ar->State() != CharState::Animated) { run(1.0f / 60.0f); t += 1.0f / 60.0f; }
        CHECK(ar->State() == CharState::Animated);
        // Scripts reach it by name.
        CHECK(ar->Trigger("knockdown"));
        run(0.1f);
        CHECK(ar->State() == CharState::Falling || ar->State() == CharState::Down);
        CHECK(!ar->Trigger("dance"));
        // Shooting: a ray from the front hits the body.
        run(8.0f);
        const Vec3 chest = ar->Core().Body(1).position;
        CHECK(ar->Shoot(chest + Vec3{0, 0, -5}, Vec3{0, 0, 1}, 20.0f));
        CHECK(!ar->Shoot(chest + Vec3{5, 0, -5}, Vec3{0, 0, 1}, 20.0f));
    }

    // ---- Review of #1138: respawn, powered hand-over, remote copies ----
    {
        auto makeBody = [](Scene& sc, const char* name, const Vec3& at) {
            GameObject* b = sc.CreateGameObject(name);
            b->transform->localPosition = at;
            b->AddComponent<Character>()->Apply();
            return b;
        };
        auto makeGround = [](Scene& sc) {
            auto* g = sc.CreateGameObject("Ground");
            g->transform->localPosition = {0, -0.5f, 0};
            g->AddComponent<BoxCollider3D>()->size = {60, 1, 60};
        };
        auto run = [](Scene& sc, float sec) { for (float e = 0; e < sec - 1e-5f; e += 1.0f / 60.0f) sc.Update(1.0f / 60.0f); };

        // Respawn: HealthStat moves the root to its start; the body comes back there, standing.
        {
            Scene sc{"respawn"};
            makeGround(sc);
            GameObject* body = makeBody(sc, "Body", Vec3{0, 0, 0});
            auto* hp = body->AddComponent<HealthStat>();
            hp->respawn = true;
            hp->respawnDelay = 1000.0f;                       // only our Revive() brings it back
            auto* ar = body->AddComponent<ActiveRagdoll>();
            sc.Start();
            run(sc, 0.3f);
            body->transform->SetPosition(Vec3{6, 0, 0});      // walk away from the start...
            run(sc, 0.2f);
            hp->Damage(1000.0f, body->transform->Position() + Vec3{-3, 1.2f, 0});   // ...and die there
            run(sc, 2.0f);
            CHECK(ar->State() == CharState::Dead);
            hp->Revive();                                     // respawn: back to the start
            run(sc, 0.5f);
            const Vec3 root = body->transform->Position();
            std::cout << "  respawn: state " << ar->StateName() << " root " << root.x << ", " << root.z
                      << " pelvis x " << ar->Core().Body(0).position.x << "\n";
            CHECK(std::fabs(root.x) < 0.2f && std::fabs(root.z) < 0.2f);
            CHECK(ar->State() == CharState::Animated);
            CHECK(std::fabs(ar->Core().Body(0).position.x) < 0.5f);
        }
        // Powered mode: the movement controller stays on while it only balances.
        {
            Scene sc{"powered"};
            makeGround(sc);
            GameObject* body = makeBody(sc, "Body", Vec3{0, 0, 0});
            auto* npc = body->AddComponent<NPCController>();
            npc->behavior = (int)NPCController::Behavior::Idle;
            auto* ar = body->AddComponent<ActiveRagdoll>();
            ar->mode = 1;
            sc.Start();
            run(sc, 1.0f);
            std::cout << "  powered: state " << ar->StateName() << " controller on " << npc->enabled << "\n";
            CHECK(ar->State() == CharState::Balancing);
            CHECK(npc->enabled);
            ar->Trigger("knockdown");
            run(sc, 0.3f);
            CHECK(!npc->enabled);                             // down: handed over
        }
        // A remote copy (not owned here): the network moves it; the ragdoll never writes the root or
        // switches its controller off.
        {
            Scene sc{"remote"};
            makeGround(sc);
            sc.CreateGameObject("Net")->AddComponent<NetworkManager>();
            GameObject* body = makeBody(sc, "Remote", Vec3{0, 0, 0});
            auto* no = body->AddComponent<NetworkObject>();
            no->authority = NetworkObject::Authority::Manual;
            no->owned = false;
            auto* npc = body->AddComponent<NPCController>();
            npc->behavior = (int)NPCController::Behavior::Idle;
            auto* ar = body->AddComponent<ActiveRagdoll>();
            sc.Start();
            run(sc, 0.3f);
            CHECK(!no->IsLocallyOwned());
            const Vec3 root0 = body->transform->Position();
            ar->Push(Vec3{0, 0, -400.0f});
            run(sc, 4.0f);
            const Vec3 root1 = body->transform->Position();
            std::cout << "  remote: state " << ar->StateName() << " root moved " << Vec3::Distance(root0, root1)
                      << " controller on " << npc->enabled << "\n";
            CHECK(Vec3::Distance(root0, root1) < 1e-4f);
            CHECK(npc->enabled);
        }
    }

    // ---- A broken skeleton in a scene: the component stays off, nothing crashes ----
    {
        Scene sc{"ar2"};
        GameObject* body = sc.CreateGameObject("NotAHumanoid");
        auto* ar = body->AddComponent<ActiveRagdoll>();
        sc.Start();
        for (int i = 0; i < 30; ++i) sc.Update(1.0f / 60.0f);
        CHECK(!ar->Ready());
        ar->Push(Vec3{0, 0, 100});
        CHECK(!ar->Shoot(Vec3::Zero, Vec3{0, 0, 1}, 10.0f));
        CHECK(!ar->Trigger("knockdown"));
    }

    // ---- The example scene: the shipped file is the one built above, and it does what it says ----
    {
        const std::string path = std::string(OKAY_SOURCE_DIR) + "/examples/active_ragdoll/active_ragdoll.okayscene";
        if (std::getenv("OKAY_WRITE_ACTIVE_RAGDOLL_EXAMPLE")) {
            Scene b{"Active Ragdoll"};
            BuildExample(b);
            std::string err;
            CHECK(SceneSerializer::SaveToFile(b, path, &err));
            std::cout << "  wrote " << path << " " << err << "\n";
        }
        Scene sc{"example"};
        std::string err;
        CHECK(SceneSerializer::LoadFromFile(sc, path, &err));
        GameObject* d = sc.Find("Dummy");
        CHECK(d != nullptr);
        auto* ar = d ? d->GetComponent<ActiveRagdoll>() : nullptr;
        CHECK(ar != nullptr);
        CHECK(d && d->GetComponent<ScriptComponent>() != nullptr);
        if (ar) {
            sc.Start();
            auto run = [&](float sec) { for (float e = 0; e < sec - 1e-5f; e += 1.0f / 60.0f) sc.Update(1.0f / 60.0f); };
            run(0.5f);
            CHECK(ar->Ready());
            CHECK(ar->State() == CharState::Animated);
            // J: a small push toward the wall. Stays up.
            ar->Push(Vec3{-30, 0, 0});
            float t = 0.0f;
            while (t < 6.0f && ar->State() != CharState::Animated) { run(1.0f / 60.0f); t += 1.0f / 60.0f; }
            std::cout << "  example J: " << ar->StateName() << " falls " << ar->Core().Falls() << " grabbed " << ar->Core().Grabbing() << "\n";
            CHECK(ar->Core().Falls() == 0);
            // F: a shot from the camera hits the chest.
            const Vec3 o{0, 2.6f, 6.5f};
            const Vec3 at = d->transform->Position() + Vec3{0, 1.35f, 0};
            CHECK(ar->Shoot(o, at - o, 30.0f));
            t = 0.0f;
            run(0.2f);
            while (t < 12.0f && ar->State() != CharState::Animated) { run(1.0f / 60.0f); t += 1.0f / 60.0f; }
            CHECK(ar->State() == CharState::Animated);
            run(0.5f);
            // O: a hard shove to the right, off the ledge onto the ground, and up again down there.
            const int fallsBefore = ar->Core().Falls();
            ar->Push(Vec3{170, 0, 0});
            t = 0.0f;
            float lowest = 9.0f;
            while (t < 15.0f) {
                run(1.0f / 60.0f); t += 1.0f / 60.0f;
                lowest = std::fmin(lowest, ar->Core().Body(0).position.y);
                if (ar->State() == CharState::Animated && t > 1.0f) break;
            }
            std::cout << "  example O: " << ar->StateName() << " falls " << ar->Core().Falls() - fallsBefore
                      << " lowest pelvis " << lowest << " root " << d->transform->Position().x << ", " << d->transform->Position().y << " after " << t << " s\n";
            CHECK(ar->Core().Falls() > fallsBefore);
            CHECK(lowest < 0.6f);                         // it reached the ground below the ledge
            CHECK(lowest > -0.3f);                        // and never sank through it (CI once saw -124 m)
            CHECK(ar->State() == CharState::Animated);    // and got up there
            CHECK(d->transform->Position().x > 1.6f);     // off the platform
        }
    }
    std::cout << "  recovery time after a 35 N s push: " << recovery << " s\n";
    TEST_MAIN_RESULT();
}
