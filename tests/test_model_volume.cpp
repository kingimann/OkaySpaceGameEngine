// Volume modeling (okay/Modeling/Volume.hpp, tracker rows M-28 and M-29): simple shapes and blends come out as closed,
// two-manifold meshes with the volumes their geometry gives; a sharp surface keeps a box's edges; an offset grows a cube
// by the amount a rolling ball says; overlapping parts are rebuilt as one shell; a solid is made hollow with the wall it
// was asked for, with and without a drain hole. With OKAY_SHOT_DIR set it saves pictures of the blends.
#include "test_framework.hpp"
#include "okay/Modeling/Volume.hpp"
#include "okay/Modeling/Boolean.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <tuple>

using namespace okay;
using namespace okay::modeling;

namespace {
constexpr double kPi = 3.14159265358979323846;

double Volume(const Mesh& m) {
    double v = 0;
    for (std::size_t i = 0; i + 2 < m.triangles.size(); i += 3) {
        const Vec3 &a = m.vertices[(std::size_t)m.triangles[i]], &b = m.vertices[(std::size_t)m.triangles[i + 1]], &c = m.vertices[(std::size_t)m.triangles[i + 2]];
        v += ((double)a.x * ((double)b.y * c.z - (double)b.z * c.y) - (double)a.y * ((double)b.x * c.z - (double)b.z * c.x) + (double)a.z * ((double)b.x * c.y - (double)b.y * c.x)) / 6.0;
    }
    return v;
}
bool ClosedByPlace(const Mesh& m) {
    if (m.triangles.empty()) return false;
    std::map<std::tuple<float, float, float>, int> id;
    std::vector<int> w(m.vertices.size());
    for (std::size_t i = 0; i < m.vertices.size(); ++i) w[i] = id.emplace(std::make_tuple(m.vertices[i].x, m.vertices[i].y, m.vertices[i].z), (int)id.size()).first->second;
    std::map<std::pair<int, int>, int> dir;
    for (std::size_t i = 0; i + 2 < m.triangles.size(); i += 3)
        for (int k = 0; k < 3; ++k) dir[{w[(std::size_t)m.triangles[i + (std::size_t)k]], w[(std::size_t)m.triangles[i + (std::size_t)((k + 1) % 3)]]}] += 1;
    for (const auto& kv : dir) {
        auto r = dir.find({kv.first.second, kv.first.first});
        if (kv.second != 1 || r == dir.end() || r->second != 1) return false;
    }
    return true;
}
bool Near(double a, double b, double rel) { return std::fabs(a - b) <= rel * std::fabs(b); }
void Shot(const Mesh& m, const char* name) {
    const char* dir = std::getenv("OKAY_SHOT_DIR");
    if (!dir || !*dir) return;
    for (ViewSide side : {ViewSide::Front, ViewSide::Corner})
        ViewModel(m, side, 320, ViewLook::Picture()).ToImage(1).SavePNG(std::string(dir) + "/" + name + "_" + ViewSideName(side) + ".png");
}
VolumeStep Step(VolumeShapeKind k, VolumeBlend b = VolumeBlend::Add, float smooth = 0) { VolumeStep s; s.shape.kind = k; s.blend = b; s.smooth = smooth; return s; }

void SimpleShapes() {
    VolumeOptions o;
    o.cell = 0.02f;
    VolumeReport r;
    VolumeStep s = Step(VolumeShapeKind::Sphere);
    s.shape.radius = 0.5f;
    const Mesh ball = BuildVolume({s}, o, &r);
    const double vb = Volume(ball), eb = 4.0 / 3.0 * kPi * 0.125;
    std::printf("sphere: volume %.5f expected %.5f (%d blocks, %d corners, %.1f ms)\n", vb, eb, r.blocks, r.surfaceCells, r.ms);
    CHECK(r.ok && ClosedByPlace(ball) && Near(vb, eb, 0.01));
    VolumeStep c = Step(VolumeShapeKind::Capsule);
    c.shape.position = Vec3{-0.4f, 0, 0}; c.shape.end = Vec3{0.4f, 0.1f, 0}; c.shape.radius = 0.2f;
    const Mesh cap = BuildVolume({c}, o, &r);
    const double ec = kPi * 0.04 * std::sqrt(0.8 * 0.8 + 0.01) + 4.0 / 3.0 * kPi * 0.008;
    std::printf("capsule: volume %.5f expected %.5f\n", Volume(cap), ec);
    CHECK(ClosedByPlace(cap) && Near(Volume(cap), ec, 0.01));
    // A box: sharp edges and corners kept by the sharp surface.
    VolumeStep b = Step(VolumeShapeKind::Box);
    b.shape.size = Vec3{1.0f, 0.6f, 0.8f};
    o.cell = 0.03f;
    const Mesh box = BuildVolume({b}, o, &r);
    Vec3 lo, hi;
    box.Bounds(lo, hi);
    float cornerGap = 1e9f;
    for (const Vec3& v : box.vertices) cornerGap = std::min(cornerGap, (v - Vec3{0.5f, 0.3f, 0.4f}).Magnitude());
    std::printf("box: volume %.5f expected 0.48, size %.4f x %.4f x %.4f, nearest corner to (0.5,0.3,0.4) %.5f\n", Volume(box), hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, cornerGap);
    CHECK(ClosedByPlace(box) && Near(Volume(box), 0.48, 0.005) && cornerGap < 0.003f);
    o.sharp = false;
    const Mesh soft = BuildVolume({b}, o, &r);
    CHECK(ClosedByPlace(soft) && Volume(soft) < Volume(box));   // the smooth surface rounds the edges off
    // A cone (two balls' hull) and a torus.
    VolumeStep k = Step(VolumeShapeKind::Cone);
    k.shape.position = Vec3{0, 0, 0}; k.shape.end = Vec3{0, 1, 0}; k.shape.radius = 0.3f; k.shape.radius2 = 0.1f;
    o.sharp = true; o.cell = 0.02f;
    CHECK(ClosedByPlace(BuildVolume({k}, o)));
    VolumeStep t = Step(VolumeShapeKind::Torus);
    t.shape.radius = 0.5f; t.shape.radius2 = 0.15f;
    const Mesh ring = BuildVolume({t}, o);
    const double et = 2 * kPi * kPi * 0.5 * 0.15 * 0.15;
    std::printf("torus: volume %.5f expected %.5f\n", Volume(ring), et);
    CHECK(ClosedByPlace(ring) && Near(Volume(ring), et, 0.015));
}

void Blends() {
    VolumeOptions o;
    o.cell = 0.02f;
    VolumeStep a = Step(VolumeShapeKind::Sphere), b = Step(VolumeShapeKind::Sphere);
    a.shape.radius = 0.5f; a.shape.position = Vec3{-0.3f, 0, 0};
    b.shape.radius = 0.5f; b.shape.position = Vec3{0.3f, 0, 0};
    const Mesh sharp = BuildVolume({a, b}, o);
    // Two equal balls of radius r with centres d apart: 2 * (4/3 pi r^3) minus the lens pi (4r + d)(2r - d)^2 / 12.
    const double r = 0.5, d = 0.6;
    const double expect = 2 * 4.0 / 3.0 * kPi * r * r * r - kPi * (4 * r + d) * (2 * r - d) * (2 * r - d) / 12.0;
    b.smooth = 0.3f;
    const Mesh smooth = BuildVolume({a, b}, o);
    std::printf("two balls: sharp union %.5f expected %.5f, smooth blend %.5f\n", Volume(sharp), expect, Volume(smooth));
    CHECK(ClosedByPlace(sharp) && Near(Volume(sharp), expect, 0.01));
    CHECK(ClosedByPlace(smooth) && Volume(smooth) > Volume(sharp) * 1.005);
    Shot(smooth, "volume_two_balls_blend");
    // A capsule body with a ball head and subtracted eye sockets, smooth blends: a little creature, closed.
    VolumeStep body = Step(VolumeShapeKind::Capsule), head = Step(VolumeShapeKind::Sphere, VolumeBlend::Add, 0.12f);
    body.shape.position = Vec3{-0.4f, 0, 0}; body.shape.end = Vec3{0.3f, 0.05f, 0}; body.shape.radius = 0.22f;
    head.shape.position = Vec3{0.5f, 0.25f, 0}; head.shape.radius = 0.2f;
    VolumeStep eyeL = Step(VolumeShapeKind::Sphere, VolumeBlend::Subtract, 0.02f), eyeR = eyeL;
    eyeL.shape.position = Vec3{0.66f, 0.32f, 0.08f}; eyeL.shape.radius = 0.05f;
    eyeR.shape.position = Vec3{0.66f, 0.32f, -0.08f}; eyeR.shape.radius = 0.05f;
    std::vector<VolumeStep> creature{body, head, eyeL, eyeR};
    for (int leg = 0; leg < 4; ++leg) {
        VolumeStep l = Step(VolumeShapeKind::Capsule, VolumeBlend::Add, 0.06f);
        l.shape.position = Vec3{leg < 2 ? -0.35f : 0.2f, -0.05f, leg % 2 ? 0.12f : -0.12f};
        l.shape.end = l.shape.position + Vec3{0, -0.4f, 0};
        l.shape.radius = 0.07f;
        creature.push_back(l);
    }
    VolumeReport rr;
    const Mesh cr = BuildVolume(creature, o, &rr);
    std::printf("creature from 8 shapes: %d faces, closed %d, %.1f ms\n", cr.TriangleCount(), (int)ClosedByPlace(cr), rr.ms);
    CHECK(ClosedByPlace(cr));
    Shot(cr, "volume_creature");
    // Intersect: a ball cut to a box (a rounded die).
    VolumeStep die = Step(VolumeShapeKind::Box), round = Step(VolumeShapeKind::Sphere, VolumeBlend::Intersect);
    die.shape.size = Vec3{1, 1, 1};
    round.shape.radius = 0.68f;
    const Mesh dieMesh = BuildVolume({die, round}, o);
    CHECK(ClosedByPlace(dieMesh) && Volume(dieMesh) < 1.0 && Volume(dieMesh) > 0.8);
    Shot(dieMesh, "volume_die");
}

void OffsetsAndRemesh() {
    const Mesh cube = Mesh::Box(1, 1, 1);
    VolumeOptions o;
    o.cell = 0.02f;
    VolumeReport r;
    const Mesh grown = OffsetMesh(cube, 0.1f, o, &r);
    // A unit cube grown by a ball of radius 0.1: 1 + 6 r + 3 pi r^2 + 4/3 pi r^3.
    const double expect = 1.0 + 0.6 + 3 * kPi * 0.01 + 4.0 / 3.0 * kPi * 0.001;
    std::printf("offset +0.1: volume %.5f expected %.5f (%.1f ms)\n", Volume(grown), expect, r.ms);
    CHECK(ClosedByPlace(grown) && Near(Volume(grown), expect, 0.01));
    const Mesh shrunk = OffsetMesh(cube, -0.1f, o, &r);
    std::printf("offset -0.1: volume %.5f expected 0.512\n", Volume(shrunk));
    CHECK(ClosedByPlace(shrunk) && Near(Volume(shrunk), 0.512, 0.005));
    // Two boxes pushed into each other, in one mesh: rebuilt as one shell with the union's volume.
    Mesh two = Mesh::Box(1, 1, 1);
    Mesh other = Mesh::Box(1, 1, 1);
    for (Vec3& v : other.vertices) v += Vec3{0.5f, 0.25f, 0.0f};
    two.Combine(other);
    const Mesh one = RemeshByVolume(two, o, &r);
    std::printf("two boxes rebuilt: volume %.5f expected 1.625, closed %d\n", Volume(one), (int)ClosedByPlace(one));
    CHECK(ClosedByPlace(one) && Near(Volume(one), 1.625, 0.01));
}

void Hollowing() {
    const Mesh ball = Mesh::Sphere(1.0f, 32, 48);
    HollowOptions h;
    h.thickness = 0.1f;
    HollowReport r;
    const Mesh shell = HollowSolid(ball, h, &r);
    const double vin = 4.0 / 3.0 * kPi * 0.9 * 0.9 * 0.9;
    std::printf("hollow ball: outer %.4f inner %.4f (a 0.9 ball %.4f), result %.4f, wall min %.4f mean %.4f, %.0f ms\n", r.outerVolume, r.innerVolume, vin, Volume(shell), r.minWall, r.meanWall, r.ms);
    CHECK(r.ok && shell.Topology().Closed());   // (the outer sphere is kept as it is: its seam corners are a rounding apart)
    CHECK(Near(Volume(shell), r.outerVolume - r.innerVolume, 1e-6));
    CHECK(Near(r.innerVolume, vin, 0.03));
    CHECK(std::fabs(r.meanWall - 0.1f) < 0.01f && r.minWall > 0.08f);
    // With a drain hole: still closed, a little less material.
    h.drainHoles = 1;
    h.drainRadius = 0.08f;
    const Mesh drained = HollowSolid(ball, h, &r);
    std::printf("with a drain hole: %d holes, result %.4f, closed %d\n", r.drainHoles, Volume(drained), (int)ClosedByPlace(drained));
    CHECK(r.drainHoles == 1 && ClosedByPlace(drained) && Volume(drained) < Volume(shell));
    Shot(drained, "hollow_ball_drain");
    // A box thinner than two walls is refused, unchanged.
    const Mesh plate = Mesh::Box(1, 0.1f, 1);
    h.thickness = 0.08f;
    h.drainHoles = 0;
    const Mesh same = HollowSolid(plate, h, &r);
    CHECK(!r.ok && same.TriangleCount() == plate.TriangleCount());
}

// Mesh::FillHoles (M-30): a cap cut off a ball is filled so the patch bends with the ball; a box with its top missing
// gets a flat lid.
void HolesFollowTheSurface() {
    for (int kind = 0; kind < 2; ++kind) {
        Mesh m = kind == 0 ? Mesh::Sphere(1.0f, 24, 32) : Mesh::Box(1, 1, 1);
        m.WeldVertices(1e-5f);
        std::vector<int> keep;
        for (int t = 0; t < m.TriangleCount(); ++t) {
            const Vec3 c = (m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3]] + m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 1]] + m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 2]]) * (1.0f / 3.0f);
            if ((kind == 0 && c.y > 0.75f) || (kind == 1 && c.y > 0.49f)) continue;
            for (int k = 0; k < 3; ++k) keep.push_back(m.triangles[(std::size_t)t * 3 + (std::size_t)k]);
        }
        m.triangles = keep;
        m.uvs.clear(); m.normals.clear(); m.triColors.clear(); m.polyFace.clear();
        const std::size_t before = m.vertices.size();
        CHECK(m.FillHoles() == 1 && m.Topology().Closed());
        float worst = 0, mean = 0;
        for (std::size_t i = before; i < m.vertices.size(); ++i) {
            const float off = kind == 0 ? std::fabs(m.vertices[i].Magnitude() - 1.0f) : std::fabs(m.vertices[i].y - 0.5f);
            worst = std::max(worst, off);
            mean += off;
        }
        mean /= (float)std::max<std::size_t>(1, m.vertices.size() - before);
        std::printf("%s hole filled: new corners off the surface %.4f on average, %.4f at most\n", kind == 0 ? "ball" : "box", mean, worst);
        if (kind == 0) CHECK(mean < 0.07f && worst < 0.15f);   // a flat lid would be 0.29 off at its middle
        else CHECK(worst < 1e-6f);
    }
}

} // namespace

int main() {
    SimpleShapes();
    Blends();
    OffsetsAndRemesh();
    Hollowing();
    HolesFollowTheSurface();
    TEST_MAIN_RESULT();
}
