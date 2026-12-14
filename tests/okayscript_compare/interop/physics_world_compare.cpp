// The physics core's world (engine/src/Physics/Core/World.cpp, Solver.cpp and Joint.cpp: bodies, colliders, joints,
// the step with its broad and narrow phase, events, islands, waking and sleeping, the island solver and the joints)
// against its OkayScript port (okayscript/engine/physics/world.okay, solver.okay, joint.okay and world_data.okay,
// through world_c.okay, with shape_c.okay for the shapes, compiled with `okayscript build --emit obj` and linked here).
// Random worlds are built on both sides by the same calls: random settings (iterations, warm starting, friction cone or
// pyramid, block solver, sleeping, continuous margins, still pairs), a ground (a plane, a box or a height grid), 3 to 28
// bodies (dynamic, kinematic and static; spheres, boxes, capsules, cylinders, cones and hulls, some with a second
// collider, sensors, contact offsets, materials, locks, bullets, set masses), joints of every type with random limits,
// motors, springs, drives, cones, distance ropes, rods and springs, break forces and no-collide pairs; then stepped for
// 60 to 240 frames with random actions between steps (forces, impulses, torques, velocities, teleports, waking and
// sleeping, type and mass changes, removing and adding bodies, colliders and joints, joint edits, material and sensor
// changes, Advance with a frame time). After every step every body slot (pose, previous pose, centre of mass,
// velocities, forces, mass and inertia, sleep time, island, flags), every joint slot (accumulated impulses, force,
// torque, broken), every contact pair (points, impulses, normal, materials, flags) and the begin and end events and
// counts of the step must be the same bits on both sides.
// atan2f, cosf and sinf: PMath's ToRotationVector and Joint.cpp's swing-twist call atan2f, and Shape.cpp's cylinder
// and cone caps cosf and sinf. okay.math's float atan2 (a series in double, then rounded) and glibc's atan2f can round
// differently (a first run with the C++ computing atan2 in double and rounding once: 395 of 400 worlds the same bits,
// 5 parted after 41 to 93 frames), and a world is chaotic: one unit in one step grows until the worlds part. So, as
// animation_compare does, the C++ here calls okay.math's own atan2, cos and sin (physics_world_compare.okay exports them):
// then every float operation is the same on both sides. With -DOKAY_TEST_LIBM the C++ keeps the C library's (the test
// then shows how soon worlds part; it is not a test of the port).
// Each random value is drawn in its own statement (or a braced initialiser, or ?:): C++ leaves the order of function
// arguments and operands open, and GCC picks differently on arm64 and x86-64. With OKAY_INTEROP_TIMING=1 it also
// times both sides. Our own code.
#include "c_abi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "compare_util.hpp"

#ifndef OKAY_TEST_LIBM
extern "C" {
OKAY_C float okay_test_phys_atan2(float y, float x);
OKAY_C float okay_test_phys_cos(float x);
OKAY_C float okay_test_phys_sin(float x);
}
namespace std {
inline float OkayTestAtan2(float y, float x) { return okay_test_phys_atan2(y, x); }
inline float OkayTestCos(float x) { return okay_test_phys_cos(x); }
inline float OkayTestSin(float x) { return okay_test_phys_sin(x); }
}  // namespace std
#define atan2 OkayTestAtan2
#define cos OkayTestCos
#define sin OkayTestSin
#endif
// World's state is private (World::m); the test reads it in place.
#define private public
#include "okay/Physics/Core/World.hpp"
#undef private
#include "../../../engine/src/Physics/Core/DynamicTree.cpp"
#include "../../../engine/src/Physics/Core/Shape.cpp"
#include "../../../engine/src/Physics/Core/Collide.cpp"
#include "../../../engine/src/Physics/Core/World.cpp"
#include "../../../engine/src/Physics/Core/Solver.cpp"
// (Shape.cpp and Joint.cpp each have a kPi of their own; one program here, so Joint.cpp's is renamed)
#define kPi kPiJoint
#include "../../../engine/src/Physics/Core/Joint.cpp"
#undef kPi
#ifndef OKAY_TEST_LIBM
#undef atan2
#undef cos
#undef sin
#endif

using namespace okay::phys;

namespace {
// shape_c.okay's description of a shape (okay::phys::Shape's fields with the hull and the mesh as handles).
struct ShapeDesc {
    int32_t kind;
    V3 halfExtents;
    float radius, halfHeight;
    V3 tri[3];
    V3 planeNormal;
    float planeOffset;
    uint64_t hull, mesh;
};
// world_data.okay's plain structs.
struct PortSettings {
    V3 gravity;
    int32_t velocityIterations, positionIterations;
    bool warmStarting, frictionCone, blockSolver, enableSleep, continuous, reportStillPairs;
    float linearSlop, speculativeDistance, positionCorrection, maxCorrection, restitutionThreshold, sleepLinear,
        sleepAngular, timeToSleep, maxLinearSpeed, maxAngularSpeed;
};
struct PortColliderDef {
    uint64_t shape;
    Xf local;
    float density, friction, restitution, rollingResistance, contactOffset, positionCorrection;
    bool sensor;
    uint32_t layer, mask;
    uint64_t user;
};
struct PortBody {
    bool alive;
    uint8_t gen, type;
    bool awake, allowSleep, bullet, massSet;
    float setMass;
    bool inertiaSet;
    M33 setInertia;
    float sleepTime;
    Xf xf, prevXf;
    V3 localCom, com, v, w;
    float mass, invMass;
    M33 inertiaLocal, invInertiaLocal;
    float linDamp, angDamp, gravityScale;
    uint8_t lockLin, lockAng;
    V3 force, torque;
    uint64_t user;
    int32_t island, slot;
};
struct PortJoint {
    bool alive;
    uint8_t gen;
    bool broken;
    JointDef def;
    float imp[32];
    V3 linImpulse, lastForce, lastTorque;
};
struct PortStats {
    int32_t bodies, awake, islands, contacts, touching, points, warmPoints, joints, pairsCreated, proxiesMoved;
};
static_assert(sizeof(BodyDef) == 88 && sizeof(JointDef) == 424 && sizeof(JointAxis) == 36 && sizeof(ContactPair) == 336 &&
              sizeof(ContactEvent) == 48 && sizeof(ShapeDesc) == 96,
              "world_data.okay's BodyDef, JointDef, JointAxis, ContactPair and ContactEvent have these layouts");
} // namespace

extern "C" {
OKAY_C uint64_t okay_phys_shape_make(ShapeDesc d);
OKAY_C uint64_t okay_phys_hull_build(const V3* pts, uint64_t n);
OKAY_C void okay_phys_hull_destroy(uint64_t h);
OKAY_C uint64_t okay_phys_mesh_grid(int32_t cols, int32_t rows, float x0, float z0, float cx, float cz, const float* h,
                                    uint64_t n);
OKAY_C void okay_phys_mesh_destroy(uint64_t m);
OKAY_C uint64_t okay_phys_world_create();
OKAY_C void okay_phys_world_destroy(uint64_t h);
OKAY_C void okay_phys_world_settings(uint64_t h, const PortSettings* s);
OKAY_C uint32_t okay_phys_world_create_body(uint64_t h, const BodyDef* d);
OKAY_C void okay_phys_world_destroy_body(uint64_t h, uint32_t id);
OKAY_C uint32_t okay_phys_world_add_collider(uint64_t h, uint32_t body, const PortColliderDef* d);
OKAY_C void okay_phys_world_remove_collider(uint64_t h, uint32_t id);
OKAY_C void okay_phys_world_setup_joint(JointDef* d);
OKAY_C uint32_t okay_phys_world_create_joint(uint64_t h, const JointDef* d);
OKAY_C void okay_phys_world_destroy_joint(uint64_t h, uint32_t id);
OKAY_C void okay_phys_world_set_joint(uint64_t h, uint32_t id, const JointDef* d);
OKAY_C void okay_phys_world_set_transform(uint64_t h, uint32_t id, V3 p, Q q);
OKAY_C void okay_phys_world_set_linear_velocity(uint64_t h, uint32_t id, V3 v);
OKAY_C void okay_phys_world_set_angular_velocity(uint64_t h, uint32_t id, V3 v);
OKAY_C void okay_phys_world_apply_force(uint64_t h, uint32_t id, V3 f, V3 p);
OKAY_C void okay_phys_world_apply_impulse(uint64_t h, uint32_t id, V3 j, V3 p);
OKAY_C void okay_phys_world_apply_torque(uint64_t h, uint32_t id, V3 t);
OKAY_C void okay_phys_world_apply_angular_impulse(uint64_t h, uint32_t id, V3 j);
OKAY_C void okay_phys_world_wake(uint64_t h, uint32_t id);
OKAY_C void okay_phys_world_sleep(uint64_t h, uint32_t id);
OKAY_C void okay_phys_world_set_type(uint64_t h, uint32_t id, uint8_t type);
OKAY_C void okay_phys_world_set_mass(uint64_t h, uint32_t id, float mass);
OKAY_C void okay_phys_world_set_locks(uint64_t h, uint32_t id, uint8_t linear, uint8_t angular);
OKAY_C void okay_phys_world_set_bodies_collide(uint64_t h, uint32_t a, uint32_t b, bool collide);
OKAY_C void okay_phys_world_set_collider_material(uint64_t h, uint32_t id, float f, float r, float roll);
OKAY_C void okay_phys_world_set_collider_sensor(uint64_t h, uint32_t id, bool sensor);
OKAY_C void okay_phys_world_step(uint64_t h, float dt);
OKAY_C int32_t okay_phys_world_advance(uint64_t h, float frameDt, float fixedDt, int32_t maxSteps);
OKAY_C uint64_t okay_phys_world_body_slots(uint64_t h);
OKAY_C uint64_t okay_phys_world_joint_slots(uint64_t h);
OKAY_C uint64_t okay_phys_world_contact_count(uint64_t h);
OKAY_C bool okay_phys_world_body(uint64_t h, uint64_t slot, PortBody* out);
OKAY_C bool okay_phys_world_joint(uint64_t h, uint64_t slot, PortJoint* out);
OKAY_C bool okay_phys_world_contact(uint64_t h, uint64_t i, ContactPair* out);
OKAY_C uint64_t okay_phys_world_events(uint64_t h, int32_t end, ContactEvent* out, uint64_t room);
OKAY_C void okay_phys_world_stats(uint64_t h, PortStats* out);
OKAY_C V3 okay_phys_world_joint_angles(uint64_t h, uint32_t id);
OKAY_C void okay_phys_world_interpolated(uint64_t h, uint32_t id, float alpha, Xf* out);
}

namespace {

V3 RV(InputRandom& r, float lo, float hi) { return V3{RandIn(r, lo, hi), RandIn(r, lo, hi), RandIn(r, lo, hi)}; }
Q RQ(InputRandom& r) {
    if (r.Below(4) == 0) return Q{};
    return NormalizeQ(Q{RandIn(r, -1, 1), RandIn(r, -1, 1), RandIn(r, -1, 1), RandIn(r, -1, 1)});
}
bool Chance(InputRandom& r, uint32_t inN) { return r.Below(inN) == 0; }

// ---- comparing (the first differences are printed by compare_util's helpers)
struct Tally {
    long long steps = 0, bodies = 0, joints = 0, contacts = 0, points = 0, events = 0, bad = 0;
    long long touching = 0, warm = 0, islands = 0, asleep = 0, broken = 0, actions = 0, blocked = 0;
};
bool SameF(float a, float b, const char* what, int i) { return SameFloat(a, b, what, i, true); }
bool SameV(const V3& a, const V3& b, const char* what, int i) { return SameVec3(a, b, what, i, true); }
bool SameQ(const Q& a, const Q& b, const char* what, int i) {
    bool ok = SameF(a.x, b.x, what, i) && SameF(a.y, b.y, what, i);
    return SameF(a.z, b.z, what, i) && SameF(a.w, b.w, what, i) && ok;
}
bool SameXf(const Xf& a, const Xf& b, const char* what, int i) { return SameV(a.p, b.p, what, i) && SameQ(a.q, b.q, what, i); }
bool SameM(const M33& a, const M33& b, const char* what, int i) {
    bool ok = true;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) ok = SameF(a.m[r][c], b.m[r][c], what, i) && ok;
    return ok;
}
bool SameI(long long a, long long b, const char* what, int i) { return SameIntShown(a, b, what, i); }

bool SameBody(const BodyData& c, const PortBody& o, int i) {
    bool ok = SameI(c.alive, o.alive, "body alive", i) && SameI(c.gen, o.gen, "body gen", i);
    ok = SameI(int(c.type), o.type, "body type", i) && SameI(c.awake, o.awake, "body awake", i) && ok;
    ok = SameI(c.allowSleep, o.allowSleep, "body allowSleep", i) && SameI(c.bullet, o.bullet, "body bullet", i) && ok;
    ok = SameI(c.massSet, o.massSet, "body massSet", i) && SameF(c.setMass, o.setMass, "body setMass", i) && ok;
    ok = SameI(c.inertiaSet, o.inertiaSet, "body inertiaSet", i) && SameM(c.setInertia, o.setInertia, "body setInertia", i) && ok;
    ok = SameF(c.sleepTime, o.sleepTime, "body sleepTime", i) && SameXf(c.xf, o.xf, "body pose", i) && ok;
    ok = SameXf(c.prevXf, o.prevXf, "body previous pose", i) && SameV(c.localCom, o.localCom, "body localCom", i) && ok;
    ok = SameV(c.com, o.com, "body com", i) && SameV(c.v, o.v, "body v", i) && SameV(c.w, o.w, "body w", i) && ok;
    ok = SameF(c.mass, o.mass, "body mass", i) && SameF(c.invMass, o.invMass, "body invMass", i) && ok;
    ok = SameM(c.inertiaLocal, o.inertiaLocal, "body inertia", i) && SameM(c.invInertiaLocal, o.invInertiaLocal, "body invInertia", i) && ok;
    ok = SameF(c.linDamp, o.linDamp, "body linDamp", i) && SameF(c.angDamp, o.angDamp, "body angDamp", i) && ok;
    ok = SameF(c.gravityScale, o.gravityScale, "body gravityScale", i) && SameI(c.lockLin, o.lockLin, "body lockLin", i) && ok;
    ok = SameI(c.lockAng, o.lockAng, "body lockAng", i) && SameV(c.force, o.force, "body force", i) && ok;
    ok = SameV(c.torque, o.torque, "body torque", i) && SameI((long long)c.user, (long long)o.user, "body user", i) && ok;
    ok = SameI(c.island, o.island, "body island", i) && SameI(c.slot, o.slot, "body slot", i) && ok;
    return ok;
}
bool SameJoint(const JointData& c, const PortJoint& o, int i) {
    bool ok = SameI(c.alive, o.alive, "joint alive", i) && SameI(c.gen, o.gen, "joint gen", i);
    ok = SameI(c.broken, o.broken, "joint broken", i) && SameI(int(c.def.type), int(o.def.type), "joint type", i) && ok;
    ok = SameI(c.def.bodyA, o.def.bodyA, "joint bodyA", i) && SameI(c.def.bodyB, o.def.bodyB, "joint bodyB", i) && ok;
    ok = SameXf(c.def.frameA, o.def.frameA, "joint frameA", i) && SameXf(c.def.frameB, o.def.frameB, "joint frameB", i) && ok;
    ok = SameQ(c.def.driveTarget, o.def.driveTarget, "joint driveTarget", i) && ok;
    const float* groups[8] = {c.linAxisImpulse, c.linMotorImpulse, c.linLowImpulse, c.linHighImpulse,
                              c.angLowImpulse, c.angHighImpulse, c.angAxisImpulse, c.angMotorImpulse};
    for (int g = 0; g < 8; ++g)
        for (int k = 0; k < 3; ++k) ok = SameF(groups[g][k], o.imp[g * 3 + k], "joint impulse", i) && ok;
    for (int k = 0; k < 3; ++k) {
        ok = SameF(c.driveImpulse[k], o.imp[24 + k], "joint drive impulse", i) && ok;
        ok = SameF(c.linDriveImpulse[k], o.imp[27 + k], "joint position drive impulse", i) && ok;
    }
    ok = SameF(c.coneImpulse, o.imp[30], "joint cone impulse", i) && SameF(c.distImpulse, o.imp[31], "joint distance impulse", i) && ok;
    ok = SameV(c.linImpulse, o.linImpulse, "joint point impulse", i) && ok;
    ok = SameV(c.lastForce, o.lastForce, "joint force", i) && SameV(c.lastTorque, o.lastTorque, "joint torque", i) && ok;
    return ok;
}
bool SameContact(const ContactPair& c, const ContactPair& o, int i) {
    bool ok = SameI((long long)c.key, (long long)o.key, "contact key", i) && SameI(c.a, o.a, "contact a", i);
    ok = SameI(c.b, o.b, "contact b", i) && SameI(c.alive, o.alive, "contact alive", i) && ok;
    ok = SameI(c.sensor, o.sensor, "contact sensor", i) && SameI(c.touching, o.touching, "contact touching", i) && ok;
    ok = SameI(c.wasTouching, o.wasTouching, "contact wasTouching", i) && SameI(c.active, o.active, "contact active", i) && ok;
    ok = SameI(c.recheck, o.recheck, "contact recheck", i) && SameV(c.normal, o.normal, "contact normal", i) && ok;
    ok = SameI(c.mixed, o.mixed, "contact mixed", i) && SameI(c.count, o.count, "contact count", i) && ok;
    for (int k = 0; k < 4; ++k) {
        const ContactPointState& p = c.pts[k];
        const ContactPointState& q = o.pts[k];
        ok = SameV(p.localA, q.localA, "point localA", i) && SameV(p.localB, q.localB, "point localB", i) && ok;
        ok = SameV(p.normal, q.normal, "point normal", i) && SameF(p.separation, q.separation, "point separation", i) && ok;
        ok = SameF(p.normalImpulse, q.normalImpulse, "point normal impulse", i) && ok;
        ok = SameF(p.tangentImpulse[0], q.tangentImpulse[0], "point tangent impulse", i) && ok;
        ok = SameF(p.tangentImpulse[1], q.tangentImpulse[1], "point tangent impulse", i) && ok;
        ok = SameF(p.maxNormalImpulse, q.maxNormalImpulse, "point max impulse", i) && ok;
        ok = SameF(p.relativeVelocity, q.relativeVelocity, "point relative velocity", i) && SameI(p.warm, q.warm, "point warm", i) && ok;
    }
    ok = SameF(c.friction, o.friction, "contact friction", i) && SameF(c.restitution, o.restitution, "contact restitution", i) && ok;
    ok = SameF(c.rolling, o.rolling, "contact rolling", i) && SameF(c.staticFriction, o.staticFriction, "contact still grip", i) && ok;
    ok = SameF(c.approach, o.approach, "contact approach", i) && SameF(c.closing, o.closing, "contact closing", i) && ok;
    ok = SameF(c.minSeparation, o.minSeparation, "contact min separation", i) && ok;
    ok = SameF(c.preApproach, o.preApproach, "contact pre-approach", i) && ok;
    return ok;
}
bool SameEvents(const std::vector<ContactEvent>& c, uint64_t h, int end, int i, Tally& t) {
    std::vector<ContactEvent> o(c.size() + 8);
    const uint64_t n = okay_phys_world_events(h, end, o.data(), o.size());
    if (!SameI((long long)c.size(), (long long)n, end ? "end events" : "begin events", i)) return false;
    bool ok = true;
    for (size_t k = 0; k < c.size(); ++k) {
        ok = SameI(c[k].a, o[k].a, "event a", i) && SameI(c[k].b, o[k].b, "event b", i) && ok;
        ok = SameI(c[k].bodyA, o[k].bodyA, "event bodyA", i) && SameI(c[k].bodyB, o[k].bodyB, "event bodyB", i) && ok;
        ok = SameV(c[k].normal, o[k].normal, "event normal", i) && SameV(c[k].point, o[k].point, "event point", i) && ok;
        ok = SameF(c[k].approachSpeed, o[k].approachSpeed, "event approach speed", i) && SameI(c[k].sensor, o[k].sensor, "event sensor", i) && ok;
    }
    t.events += (long long)c.size();
    return ok;
}
// Everything after a step (or an action): false at the first world state that differs.
bool SameWorld(World& c, uint64_t o, int i, Tally& t) {
    World::Impl& w = *c.m;
    bool ok = SameI((long long)w.bodies.size(), (long long)okay_phys_world_body_slots(o), "body slots", i);
    ok = SameI((long long)w.joints.size(), (long long)okay_phys_world_joint_slots(o), "joint slots", i) && ok;
    ok = SameI((long long)w.contacts.size(), (long long)okay_phys_world_contact_count(o), "contacts", i) && ok;
    if (!ok) return false;
    for (size_t s = 0; s < w.bodies.size(); ++s) {
        PortBody b;
        okay_phys_world_body(o, s, &b);
        ok = SameBody(w.bodies.v[s], b, i) && ok;
        t.bodies += w.bodies.v[s].alive;
        t.asleep += w.bodies.v[s].alive && w.bodies.v[s].type == BodyType::Dynamic && !w.bodies.v[s].awake;
    }
    for (size_t s = 0; s < w.joints.size(); ++s) {
        PortJoint j;
        okay_phys_world_joint(o, s, &j);
        ok = SameJoint(w.joints.v[s], j, i) && ok;
        t.joints += w.joints.v[s].alive;
        t.broken += w.joints.v[s].alive && w.joints.v[s].broken;
    }
    for (size_t k = 0; k < w.contacts.size(); ++k) {
        ContactPair cp;
        okay_phys_world_contact(o, k, &cp);
        ok = SameContact(w.contacts[k], cp, i) && ok;
        t.contacts += w.contacts[k].alive;
        t.touching += w.contacts[k].alive && w.contacts[k].touching;
        t.points += w.contacts[k].count;
        for (int p = 0; p < w.contacts[k].count; ++p) t.warm += w.contacts[k].pts[p].warm;
    }
    ok = SameEvents(c.m_begin, o, 0, i, t) && ok;
    ok = SameEvents(c.m_end, o, 1, i, t) && ok;
    PortStats st;
    okay_phys_world_stats(o, &st);
    const WorldStats& cs = c.m_stats;
    const int a[10] = {cs.bodies, cs.awake, cs.islands, cs.contacts, cs.touching, cs.points, cs.warmPoints, cs.joints,
                       cs.pairsCreated, cs.proxiesMoved};
    const int b[10] = {st.bodies, st.awake, st.islands, st.contacts, st.touching, st.points, st.warmPoints, st.joints,
                       st.pairsCreated, st.proxiesMoved};
    for (int k = 0; k < 10; ++k) ok = SameI(a[k], b[k], "stats", i) && ok;
    t.islands += cs.islands;
    return ok;
}

// ---- building the same world on both sides
struct Pair {
    World c;
    uint64_t o = 0;
    std::vector<BodyId> bodies;
    std::vector<ColliderId> colliders;
    std::vector<JointId> joints;
    Pair() { o = okay_phys_world_create(); }
    ~Pair() { okay_phys_world_destroy(o); }
};

ShapeDesc DescOf(const Shape& s, uint64_t hull, uint64_t mesh) {
    ShapeDesc d{};
    d.kind = int32_t(s.type);
    d.halfExtents = s.halfExtents;
    d.radius = s.radius;
    d.halfHeight = s.halfHeight;
    d.tri[0] = s.tri[0];
    d.tri[1] = s.tri[1];
    d.tri[2] = s.tri[2];
    d.planeNormal = s.planeNormal;
    d.planeOffset = s.planeOffset;
    d.hull = hull;
    d.mesh = mesh;
    return d;
}
// A solid shape for a body: the same on both sides (the port's is a handle the world takes over).
Shape BodyShape(InputRandom& r, uint64_t& handle) {
    Shape s;
    uint64_t hull = 0;
    switch (r.Below(6)) {
    case 0: s = Shape::Sphere(RandIn(r, 0.1f, 0.7f)); break;
    case 1: s = Shape::Box(RV(r, 0.08f, 0.7f)); break;
    case 2: { const float rad = RandIn(r, 0.08f, 0.45f); const float half = RandIn(r, 0.05f, 0.6f); s = Shape::Capsule(rad, half); break; }
    case 3: { const float rad = RandIn(r, 0.1f, 0.6f); const float half = RandIn(r, 0.05f, 0.6f); s = Shape::Cylinder(rad, half); break; }
    case 4: { const float rad = RandIn(r, 0.1f, 0.6f); const float half = RandIn(r, 0.1f, 0.6f); s = Shape::Cone(rad, half); break; }
    default: {
        std::vector<V3> pts;
        for (int i = 0, n = 6 + int(r.Below(16)); i < n; ++i) pts.push_back(RV(r, -0.6f, 0.6f));
        s = Shape::Hull(pts);
        hull = okay_phys_hull_build(pts.data(), pts.size());
    }
    }
    handle = okay_phys_shape_make(DescOf(s, hull, 0));
    if (hull) okay_phys_hull_destroy(hull);
    return s;
}

ColliderId AddCollider(Pair& p, BodyId b, const ColliderDef& cd, uint64_t shape, bool& same, int i) {
    PortColliderDef od{};
    od.shape = shape;
    od.local = cd.local;
    od.density = cd.density;
    od.friction = cd.friction;
    od.restitution = cd.restitution;
    od.rollingResistance = cd.rollingResistance;
    od.contactOffset = cd.contactOffset;
    od.positionCorrection = cd.positionCorrection;
    od.sensor = cd.sensor;
    od.layer = cd.layer;
    od.mask = cd.mask;
    od.user = cd.user;
    const ColliderId c = p.c.AddCollider(b, cd);
    const uint32_t o = okay_phys_world_add_collider(p.o, b, &od);
    same = SameI(c, o, "collider id", i) && same;
    if (c != kInvalidId) p.colliders.push_back(c);
    return c;
}

void RandomMaterial(InputRandom& r, ColliderDef& cd) {
    cd.density = RandIn(r, 100.0f, 3000.0f);
    cd.friction = Chance(r, 6) ? 0.0f : RandIn(r, 0.0f, 1.2f);
    cd.restitution = Chance(r, 3) ? RandIn(r, 0.0f, 0.9f) : 0.0f;
    cd.rollingResistance = Chance(r, 3) ? RandIn(r, 0.0f, 0.5f) : 0.0f;
    cd.contactOffset = Chance(r, 6) ? RandIn(r, 0.0f, 0.03f) : 0.0f;
    cd.positionCorrection = Chance(r, 5) ? RandIn(r, 0.0f, 0.8f) : 0.0f;
    if (Chance(r, 10)) { cd.layer = r.Below(4); cd.mask = 0xFFFFFFFFu & ~(1u << r.Below(4)); }
}

BodyId AddBody(Pair& p, InputRandom& r, bool& same, int i) {
    BodyDef d;
    const uint32_t kind = r.Below(12);
    d.type = kind == 0 ? BodyType::Static : (kind == 1 ? BodyType::Kinematic : BodyType::Dynamic);
    d.position = V3{RandIn(r, -3, 3), RandIn(r, 0.2f, 5.0f), RandIn(r, -3, 3)};
    d.rotation = RQ(r);
    if (Chance(r, 2)) {
        const V3 v = RV(r, -3, 3);
        d.linearVelocity = v * (Chance(r, 8) ? 15.0f : 1.0f);
    }
    if (Chance(r, 3)) d.angularVelocity = RV(r, -4, 4);
    if (Chance(r, 4)) d.linearDamping = RandIn(r, 0, 1);
    if (Chance(r, 4)) d.angularDamping = RandIn(r, 0, 2);
    if (Chance(r, 8)) d.gravityScale = RandIn(r, -0.5f, 2.0f);
    d.allowSleep = !Chance(r, 8);
    d.awake = !Chance(r, 6);
    d.bullet = Chance(r, 8);
    if (Chance(r, 8)) { d.lockLinear = 4; d.lockAngular = 3; }   // kept in the x/y plane, turning about z only
    else if (Chance(r, 12)) { d.lockLinear = uint8_t(r.Below(8)); d.lockAngular = uint8_t(r.Below(8)); }
    d.user = r.Next();
    const BodyId c = p.c.CreateBody(d);
    const uint32_t o = okay_phys_world_create_body(p.o, &d);
    same = SameI(c, o, "body id", i) && same;
    p.bodies.push_back(c);
    for (int k = 0, n = Chance(r, 4) ? 2 : 1; k < n; ++k) {
        ColliderDef cd;
        uint64_t h = 0;
        cd.shape = BodyShape(r, h);
        if (k > 0 || Chance(r, 5)) cd.local = Xf{RV(r, -0.5f, 0.5f), RQ(r)};
        RandomMaterial(r, cd);
        cd.sensor = Chance(r, 14);
        AddCollider(p, c, cd, h, same, i);
    }
    if (Chance(r, 10)) {
        const float m = Chance(r, 3) ? 0.0f : RandIn(r, 0.2f, 20.0f);
        p.c.SetMass(c, m);
        okay_phys_world_set_mass(p.o, c, m);
    }
    return c;
}

void Ground(Pair& p, InputRandom& r, bool& same, int i) {
    BodyDef d;
    d.type = BodyType::Static;
    const BodyId c = p.c.CreateBody(d);
    const uint32_t o = okay_phys_world_create_body(p.o, &d);
    same = SameI(c, o, "body id", i) && same;
    p.bodies.push_back(c);
    ColliderDef cd;
    cd.friction = RandIn(r, 0.2f, 1.0f);
    cd.restitution = Chance(r, 3) ? RandIn(r, 0.0f, 0.6f) : 0.0f;
    uint64_t h = 0;
    switch (r.Below(3)) {
    case 0: {
        cd.shape = Shape::Plane(Normalize(V3{RandIn(r, -0.2f, 0.2f), 1.0f, RandIn(r, -0.2f, 0.2f)}), 0.0f);
        h = okay_phys_shape_make(DescOf(cd.shape, 0, 0));
        break;
    }
    case 1: {
        cd.shape = Shape::Box(V3{8.0f, 0.5f, 8.0f});
        cd.local = Xf{V3{0.0f, -0.5f, 0.0f}, Chance(r, 2) ? Q{} : NormalizeQ(Q{RandIn(r, -0.1f, 0.1f), 0, RandIn(r, -0.1f, 0.1f), 1})};
        h = okay_phys_shape_make(DescOf(cd.shape, 0, 0));
        break;
    }
    default: {   // a height grid: 12 x 12 cells of 1 m, gentle bumps
        const int cols = 13, rows = 13;
        std::vector<float> hs;
        for (int k = 0; k < cols * rows; ++k) hs.push_back(RandIn(r, -0.25f, 0.25f));
        cd.shape = Shape::Mesh(std::make_shared<HeightGridSource>(cols, rows, -6.0f, -6.0f, 1.0f, 1.0f, hs));
        const uint64_t m = okay_phys_mesh_grid(cols, rows, -6.0f, -6.0f, 1.0f, 1.0f, hs.data(), hs.size());
        h = okay_phys_shape_make(DescOf(cd.shape, 0, m));
        okay_phys_mesh_destroy(m);
    }
    }
    AddCollider(p, c, cd, h, same, i);
}

void RandomAxis(InputRandom& r, JointAxis& a, bool angular) {
    const uint32_t m = r.Below(4);
    a.mode = m == 0 ? AxisMode::Locked : (m == 1 ? AxisMode::Free : AxisMode::Limited);
    const float span = angular ? 1.2f : 0.6f;
    a.lower = RandIn(r, -span, 0.0f);
    a.upper = RandIn(r, 0.0f, span);
    if (Chance(r, 8)) a.upper = a.lower;   // a stop on both sides at one place
    a.motor = Chance(r, 4);
    a.motorSpeed = RandIn(r, -3, 3);
    a.motorMaxForce = RandIn(r, 0, 200);
    if (Chance(r, 6)) {
        a.springFrequency = RandIn(r, 0.5f, 8.0f);
        a.springDamping = RandIn(r, 0.0f, 1.5f);
        a.springTarget = RandIn(r, -span, span);
    }
}

JointId AddJoint(Pair& p, InputRandom& r, bool& same, int i) {
    if (p.bodies.empty()) return kInvalidId;
    JointDef d;
    d.type = JointType(r.Below(7));
    const BodyId b = p.bodies[r.Below(uint32_t(p.bodies.size()))];
    BodyId a = Chance(r, 5) ? kInvalidId : p.bodies[r.Below(uint32_t(p.bodies.size()))];
    if (a == b) a = kInvalidId;
    d.bodyA = a;
    d.bodyB = b;
    d.frameA = Xf{RV(r, -0.6f, 0.6f), RQ(r)};
    d.frameB = Xf{RV(r, -0.6f, 0.6f), RQ(r)};
    if (a == kInvalidId && p.c.IsValid(b)) d.frameA.p = p.c.GetPosition(b) + RV(r, -0.8f, 0.8f);
    d.collideConnected = Chance(r, 4);
    for (int k = 0; k < 3; ++k) {
        RandomAxis(r, d.linear[k], false);
        RandomAxis(r, d.angular[k], true);
    }
    d.swingSpan1 = RandIn(r, 0.0f, 1.5f);
    d.swingSpan2 = RandIn(r, 0.0f, 1.5f);
    d.minLength = RandIn(r, 0.0f, 1.5f);
    d.maxLength = Chance(r, 3) ? d.minLength : d.minLength + RandIn(r, 0.0f, 1.0f);
    if (Chance(r, 4)) { d.distanceSpring = RandIn(r, 0.5f, 6.0f); d.distanceDamping = RandIn(r, 0.0f, 1.2f); }
    else if (Chance(r, 6)) { d.distanceStiffness = RandIn(r, 10, 500); d.distanceDamper = RandIn(r, 0, 20); }
    if (Chance(r, 4)) {
        d.drive = true;
        d.driveTarget = RQ(r);
        if (Chance(r, 3)) d.driveTargetVelocity = RV(r, -1, 1);
        if (Chance(r, 2)) { d.driveFrequency = RandIn(r, 0.5f, 8.0f); d.driveDampingRatio = RandIn(r, 0.2f, 1.5f); }
        else { d.driveStiffness = Chance(r, 5) ? 0.0f : RandIn(r, 0, 300); d.driveDamping = RandIn(r, 0, 30); }
        if (Chance(r, 2)) d.driveMaxTorque = RandIn(r, 1, 200);
    }
    if (Chance(r, 6)) {
        d.linearDrive = true;
        d.linearTarget = RV(r, -0.4f, 0.4f);
        d.linearFrequency = RandIn(r, 0.5f, 6.0f);
        d.linearDampingRatio = RandIn(r, 0.2f, 1.5f);
        if (Chance(r, 2)) d.linearMaxForce = RandIn(r, 1, 300);
    }
    if (Chance(r, 6)) d.breakForce = RandIn(r, 5, 400);
    if (Chance(r, 6)) d.breakTorque = RandIn(r, 2, 200);
    if (Chance(r, 3)) d.positionCorrection = RandIn(r, 0.0f, 1.2f);
    d.user = r.Next();
    JointDef od = d;
    if (d.type != JointType::SixDof || Chance(r, 2)) {
        SetupJoint(d);
        okay_phys_world_setup_joint(&od);
    }
    const JointId c = p.c.CreateJoint(d);
    const uint32_t o = okay_phys_world_create_joint(p.o, &od);
    same = SameI(c, o, "joint id", i) && same;
    if (c != kInvalidId) p.joints.push_back(c);
    return c;
}

PortSettings RandomSettings(InputRandom& r, World& c) {
    c.gravity = Chance(r, 6) ? RV(r, -12, 12) : V3{0.0f, -9.81f, 0.0f};
    c.velocityIterations = Chance(r, 4) ? int(r.Below(12)) : 8;
    c.positionIterations = Chance(r, 4) ? int(r.Below(5)) : 3;
    c.warmStarting = !Chance(r, 5);
    c.frictionCone = !Chance(r, 3);
    c.blockSolver = !Chance(r, 4);
    c.enableSleep = !Chance(r, 5);
    c.continuous = !Chance(r, 5);
    c.reportStillPairs = Chance(r, 5);
    if (Chance(r, 4)) c.speculativeDistance = RandIn(r, 0.0f, 0.06f);
    if (Chance(r, 4)) c.positionCorrection = RandIn(r, 0.05f, 0.6f);
    if (Chance(r, 4)) c.maxCorrection = RandIn(r, 0.02f, 0.4f);
    if (Chance(r, 4)) c.restitutionThreshold = RandIn(r, 0.1f, 2.0f);
    if (Chance(r, 4)) c.timeToSleep = RandIn(r, 0.1f, 1.0f);
    if (Chance(r, 6)) { c.maxLinearSpeed = RandIn(r, 2, 40); c.maxAngularSpeed = RandIn(r, 2, 40); }
    PortSettings s;
    s.gravity = c.gravity;
    s.velocityIterations = c.velocityIterations;
    s.positionIterations = c.positionIterations;
    s.warmStarting = c.warmStarting;
    s.frictionCone = c.frictionCone;
    s.blockSolver = c.blockSolver;
    s.enableSleep = c.enableSleep;
    s.continuous = c.continuous;
    s.reportStillPairs = c.reportStillPairs;
    s.linearSlop = c.linearSlop;
    s.speculativeDistance = c.speculativeDistance;
    s.positionCorrection = c.positionCorrection;
    s.maxCorrection = c.maxCorrection;
    s.restitutionThreshold = c.restitutionThreshold;
    s.sleepLinear = c.sleepLinear;
    s.sleepAngular = c.sleepAngular;
    s.timeToSleep = c.timeToSleep;
    s.maxLinearSpeed = c.maxLinearSpeed;
    s.maxAngularSpeed = c.maxAngularSpeed;
    return s;
}

BodyId AnyBody(Pair& p, InputRandom& r) { return p.bodies.empty() ? kInvalidId : p.bodies[r.Below(uint32_t(p.bodies.size()))]; }

// One random change between steps, on both sides.
void Action(Pair& p, InputRandom& r, bool& same, int i, Tally& t) {
    ++t.actions;
    const BodyId b = AnyBody(p, r);
    switch (r.Below(20)) {
    case 0: { const V3 f = RV(r, -200, 200), at = p.c.GetCenterOfMass(b) + RV(r, -0.3f, 0.3f);
              p.c.ApplyForce(b, f, at); okay_phys_world_apply_force(p.o, b, f, at); break; }
    case 1: { const V3 j = RV(r, -8, 8), at = p.c.GetCenterOfMass(b) + RV(r, -0.3f, 0.3f);
              p.c.ApplyImpulse(b, j, at); okay_phys_world_apply_impulse(p.o, b, j, at); break; }
    case 2: { const V3 tq = RV(r, -20, 20); p.c.ApplyTorque(b, tq); okay_phys_world_apply_torque(p.o, b, tq); break; }
    case 3: { const V3 j = RV(r, -2, 2); p.c.ApplyAngularImpulse(b, j); okay_phys_world_apply_angular_impulse(p.o, b, j); break; }
    case 4: { const V3 v = RV(r, -5, 5); p.c.SetLinearVelocity(b, v); okay_phys_world_set_linear_velocity(p.o, b, v); break; }
    case 5: { const V3 v = RV(r, -5, 5); p.c.SetAngularVelocity(b, v); okay_phys_world_set_angular_velocity(p.o, b, v); break; }
    case 6: { const V3 at = V3{RandIn(r, -3, 3), RandIn(r, 0.3f, 4), RandIn(r, -3, 3)}; const Q q = RQ(r);
              p.c.SetTransform(b, at, q); okay_phys_world_set_transform(p.o, b, at, q); break; }
    case 7: p.c.Wake(b); okay_phys_world_wake(p.o, b); break;
    case 8: p.c.Sleep(b); okay_phys_world_sleep(p.o, b); break;
    case 9: { const BodyType ty = BodyType(r.Below(3)); p.c.SetType(b, ty); okay_phys_world_set_type(p.o, b, uint8_t(ty)); break; }
    case 10: { const float m = Chance(r, 3) ? 0.0f : RandIn(r, 0.3f, 15); p.c.SetMass(b, m); okay_phys_world_set_mass(p.o, b, m); break; }
    case 11: p.c.DestroyBody(b); okay_phys_world_destroy_body(p.o, b); break;
    case 12: AddBody(p, r, same, i); break;
    case 13: if (!p.colliders.empty()) {
                 const ColliderId c = p.colliders[r.Below(uint32_t(p.colliders.size()))];
                 p.c.RemoveCollider(c); okay_phys_world_remove_collider(p.o, c);
             } break;
    case 14: AddJoint(p, r, same, i); break;
    case 15: if (!p.joints.empty()) {
                 const JointId j = p.joints[r.Below(uint32_t(p.joints.size()))];
                 p.c.DestroyJoint(j); okay_phys_world_destroy_joint(p.o, j);
             } break;
    case 16: if (!p.joints.empty()) {   // EditJoint: new motor speeds, targets and limits
                 const JointId j = p.joints[r.Below(uint32_t(p.joints.size()))];
                 if (!p.c.IsValidJoint(j)) break;
                 JointDef& d = p.c.EditJoint(j);
                 d.angular[0].motorSpeed = RandIn(r, -4, 4);
                 d.linear[0].motorSpeed = RandIn(r, -2, 2);
                 d.driveTarget = RQ(r);
                 d.angular[0].upper = RandIn(r, 0, 1.5f);
                 okay_phys_world_set_joint(p.o, j, &d);
             } break;
    case 17: if (!p.colliders.empty()) {
                 const ColliderId c = p.colliders[r.Below(uint32_t(p.colliders.size()))];
                 if (Chance(r, 3)) { const bool s = Chance(r, 2); p.c.SetColliderSensor(c, s); okay_phys_world_set_collider_sensor(p.o, c, s); }
                 else { const float f = RandIn(r, 0, 1), e = RandIn(r, 0, 0.8f), ro = RandIn(r, 0, 0.3f);
                        p.c.SetColliderMaterial(c, f, e, ro); okay_phys_world_set_collider_material(p.o, c, f, e, ro); }
             } break;
    case 18: { const BodyId a = AnyBody(p, r); const bool col = Chance(r, 3);
               p.c.SetBodiesCollide(a, b, col); okay_phys_world_set_bodies_collide(p.o, a, b, col); break; }
    default: { const uint8_t l = uint8_t(r.Below(8)), a = uint8_t(r.Below(8));
               p.c.SetLocks(b, l, a); okay_phys_world_set_locks(p.o, b, l, a); break; }
    }
}

// The queries a scene asks between steps: joint angles and the interpolated pose.
bool SameQueries(Pair& p, InputRandom& r, int i) {
    bool ok = true;
    for (JointId j : p.joints) ok = SameV(p.c.JointAngles(j), okay_phys_world_joint_angles(p.o, j), "joint angles", i) && ok;
    const BodyId b = AnyBody(p, r);
    const float alpha = RandIn(r, -0.2f, 1.2f);
    Xf x;
    okay_phys_world_interpolated(p.o, b, alpha, &x);
    return SameXf(p.c.InterpolatedTransform(b, alpha), x, "interpolated pose", i) && ok;
}

int RunWorld(int i, Tally& t, int& partedAt) {
    InputRandom r(0x77a1dULL + uint64_t(i) * 2654435761u);
    Pair p;
    const PortSettings s = RandomSettings(r, p.c);
    okay_phys_world_settings(p.o, &s);
    bool same = true;
    Ground(p, r, same, i);
    for (int k = 0, n = 3 + int(r.Below(26)); k < n; ++k) AddBody(p, r, same, i);
    for (int k = 0, n = int(r.Below(10)); k < n; ++k) AddJoint(p, r, same, i);
    for (int k = 0, n = Chance(r, 4) ? 2 : 0; k < n; ++k) {
        const BodyId a = AnyBody(p, r), b = AnyBody(p, r);
        p.c.SetBodiesCollide(a, b, false);
        okay_phys_world_set_bodies_collide(p.o, a, b, false);
    }
    same = SameWorld(p.c, p.o, i, t) && same;
    const float dt = Chance(r, 4) ? (Chance(r, 2) ? 1.0f / 30.0f : 1.0f / 120.0f) : 1.0f / 60.0f;
    const int frames = 60 + int(r.Below(181));
    for (int f = 0; f < frames && same; ++f) {
        if (Chance(r, 6)) Action(p, r, same, i, t);
        if (Chance(r, 10)) {
            const float frame = RandIn(r, 0.0f, 3.5f) * dt;
            const int maxSteps = 1 + int(r.Below(4));
            same = SameI(p.c.Advance(frame, dt, maxSteps), okay_phys_world_advance(p.o, frame, dt, maxSteps), "advance", i) && same;
        } else {
            p.c.Step(dt);
            okay_phys_world_step(p.o, dt);
        }
        ++t.steps;
        same = SameWorld(p.c, p.o, i, t) && same;
        if (Chance(r, 8)) same = SameQueries(p, r, i) && same;
        if (!same) partedAt = f;
    }
    return same ? 0 : 1;
}

// ---- timing: the same scene stepped on both sides
void BuildStack(Pair& p, int n, bool joints) {
    BodyDef g;
    g.type = BodyType::Static;
    const BodyId gc = p.c.CreateBody(g);
    okay_phys_world_create_body(p.o, &g);
    ColliderDef gd;
    gd.shape = Shape::Plane(V3{0, 1, 0}, 0.0f);
    bool same = true;
    AddCollider(p, gc, gd, okay_phys_shape_make(DescOf(gd.shape, 0, 0)), same, 0);
    for (int k = 0; k < n; ++k) {
        BodyDef d;
        d.position = V3{float(k % 5) * 1.1f - 2.2f, 0.5f + float(k / 25) * 1.05f, float((k / 5) % 5) * 1.1f - 2.2f};
        const BodyId b = p.c.CreateBody(d);
        okay_phys_world_create_body(p.o, &d);
        ColliderDef cd;
        cd.shape = k % 2 ? Shape::Box(V3{0.5f, 0.5f, 0.5f}) : Shape::Sphere(0.5f);
        AddCollider(p, b, cd, okay_phys_shape_make(DescOf(cd.shape, 0, 0)), same, 0);
        if (joints && k > 0) {
            JointDef jd;
            jd.type = JointType::Ball;
            jd.bodyA = b - 1;
            jd.bodyB = b;
            jd.frameA.p = V3{0.5f, 0, 0};
            jd.frameB.p = V3{-0.5f, 0, 0};
            JointDef od = jd;
            SetupJoint(jd);
            okay_phys_world_setup_joint(&od);
            p.c.CreateJoint(jd);
            okay_phys_world_create_joint(p.o, &od);
        }
    }
}
void Timing() {
    if (!TimingWanted()) return;
    struct Scene { const char* name; int n; bool joints; };
    const Scene scenes[] = {{"pile of 100", 100, false}, {"pile of 250", 250, false}, {"chain of 60", 60, true}};
    for (const Scene& sc : scenes) {
        const int steps = 120;
        const double c = BestSeconds([&] { Pair p; BuildStack(p, sc.n, sc.joints); for (int k = 0; k < steps; ++k) p.c.Step(1.0f / 60.0f); });
        const double o = BestSeconds([&] { Pair p; BuildStack(p, sc.n, sc.joints); for (int k = 0; k < steps; ++k) okay_phys_world_step(p.o, 1.0f / 60.0f); });
        TimingLine(sc.name, c, o, double(steps), "step");
    }
}

} // namespace

int main() {
    Tally t;
    int bad = 0, parted = 0;
    const int worlds = 400;
    for (int i = 0; i < worlds; ++i) {
        int at = -1;
        const int b = RunWorld(i, t, at);
        bad += b;
        if (b && parted++ < 5) std::printf("  world %d parted at frame %d\n", i, at);
    }
    ReportCount("worlds", worlds, bad);
    std::printf("steps: %lld, actions between steps: %lld\n", t.steps, t.actions);
    std::printf("compared after every step: bodies %lld (asleep %lld), joints %lld (broken %lld), contact pairs %lld "
                "(touching %lld), points %lld (warm-started %lld), events %lld, islands %lld\n",
                t.bodies, t.asleep, t.joints, t.broken, t.contacts, t.touching, t.points, t.warm, t.events, t.islands);
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
