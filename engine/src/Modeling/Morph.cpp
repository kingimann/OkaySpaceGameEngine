// Body plans, base meshes, shape targets and fitted clothing (Morph.hpp). Written from: Catmull and Clark (1978) for the
// smoothing (PolyOps CatmullClark), box modelling by extrusion as general practice, MakeHuman's published description of
// one base mesh plus targets mixed by macro sliders (the idea only: no mesh, target or data of theirs), and general
// knowledge of human and animal proportions typed by hand. Our own code.
#include "okay/Modeling/Morph.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include "okay/Modeling/Boolean.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Math/Quat.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <cstdio>

namespace okay::modeling::morph {

using guided::RigJoint;

namespace {

constexpr float kPi = 3.14159265f;

// ---- Cage building ----------------------------------------------------------------------------------------------------------

// Face picks made on the neutral build and replayed on every target build, so every build has the same corners.
struct Memo {
    std::vector<std::vector<int>> picks;
    std::size_t next = 0;
    bool record = true;
    std::vector<int> Pick(const std::function<std::vector<int>()>& choose) {
        if (record) { picks.push_back(choose()); return picks.back(); }
        return next < picks.size() ? picks[next++] : std::vector<int>{};
    }
};

struct Build {
    PolyMesh pm;
    std::vector<RigJoint> joints;
    Memo* memo = nullptr;
    bool low = false;   ///< one round of smoothing fewer (Smooth)
    int Part(const std::string& name) {
        for (std::size_t i = 0; i < pm.partNames.size(); ++i) if (pm.partNames[i] == name) return (int)i;
        pm.partNames.push_back(name);
        return (int)pm.partNames.size() - 1;
    }
    int Vert(const Vec3& p) { pm.verts.push_back(p); return (int)pm.verts.size() - 1; }
    int Face(std::vector<int> v, int part) {
        PolyFace f;
        f.verts = std::move(v);
        f.part = part;
        pm.faces.push_back(std::move(f));
        return (int)pm.faces.size() - 1;
    }
    Vec3 Centre(int f) const {
        Vec3 c{0, 0, 0};
        for (int v : pm.faces[(std::size_t)f].verts) c = c + pm.verts[(std::size_t)v];
        return c * (1.0f / (float)std::max<std::size_t>(1, pm.faces[(std::size_t)f].verts.size()));
    }
    void Joint(const std::string& name, const std::string& parent, Vec3 head, Vec3 tail) {
        RigJoint j;
        j.name = name;
        j.parent = -1;
        for (std::size_t i = 0; i < joints.size(); ++i) if (joints[i].name == parent) j.parent = (int)i;
        j.pos = head;
        j.tail = tail;
        joints.push_back(j);
    }
};

// The boundary of a region of faces as one ordered loop (each edge in the direction the region's faces run it).
std::vector<int> BoundaryLoop(const PolyMesh& pm, const std::vector<int>& region) {
    std::set<std::pair<int, int>> dir;
    for (int f : region) {
        const auto& v = pm.faces[(std::size_t)f].verts;
        for (std::size_t k = 0; k < v.size(); ++k) dir.insert({v[k], v[(k + 1) % v.size()]});
    }
    std::map<int, int> next;
    for (const auto& e : dir) if (!dir.count({e.second, e.first})) next[e.first] = e.second;
    std::vector<int> loop;
    if (next.empty()) return loop;
    int v = next.begin()->first;
    for (std::size_t guard = 0; guard <= next.size(); ++guard) {
        loop.push_back(v);
        auto it = next.find(v);
        if (it == next.end()) break;
        v = it->second;
        if (v == loop.front()) break;
    }
    return loop;
}

// Extrude a region: its boundary corners are copied, the region's faces take the copies, and a wall of four-sided faces
// (part `sidePart`) joins the old boundary to the new one. Returns the new loop (in order) and the wall faces (in order).
struct Extruded { std::vector<int> oldLoop, loop, sides; };
Extruded ExtrudeRegion(Build& B, const std::vector<int>& region, int sidePart) {
    Extruded e;
    e.oldLoop = BoundaryLoop(B.pm, region);
    std::map<int, int> copy;
    for (int v : e.oldLoop) { copy[v] = B.Vert(B.pm.verts[(std::size_t)v]); e.loop.push_back(copy[v]); }
    for (int f : region)
        for (int& v : B.pm.faces[(std::size_t)f].verts) { auto it = copy.find(v); if (it != copy.end()) v = it->second; }
    const std::size_t n = e.oldLoop.size();
    for (std::size_t i = 0; i < n; ++i) {
        const int a = e.oldLoop[i], b = e.oldLoop[(i + 1) % n];
        e.sides.push_back(B.Face({a, b, copy[b], copy[a]}, sidePart));
    }
    return e;
}

std::vector<int> InteriorVerts(const PolyMesh& pm, const std::vector<int>& region, const std::vector<int>& loop) {
    std::set<int> onLoop(loop.begin(), loop.end()), seen;
    std::vector<int> out;
    for (int f : region) for (int v : pm.faces[(std::size_t)f].verts) if (!onLoop.count(v) && seen.insert(v).second) out.push_back(v);
    return out;
}

Vec3 RegionNormal(const PolyMesh& pm, const std::vector<int>& region) {
    Vec3 n{0, 0, 0};
    for (int f : region) n = n + pm.FaceNormal(f);
    return n.SqrMagnitude() > 1e-12f ? n.Normalized() : Vec3{0, 1, 0};
}

// One ring of a grown limb: its middle, its half sizes across (rx along the ring's first axis, ry along the second) and
// the part its wall faces belong to.
struct Ring { Vec3 c; float rx, ry; int part; };

// Grow a region outward through rings: each ring is one extrusion (an edge loop), its corners placed on the ring by the
// region's own outline (kept from the start, so a square of faces stays a square). The rings' first axis starts as
// `ref` (laid into the region's plane) and is carried along the path. The region ends as the cap past the last ring,
// pushed out by `bulge` times the smaller half size. `round` (0..1) moves the outline's corners toward the ellipse through
// the ring (a square of faces becomes a rounder loop: 1 puts every corner on the ellipse by its direction from the middle).
// Returns the wall faces of each ring.
std::vector<std::vector<int>> Grow(Build& B, const std::vector<int>& region, const std::vector<Ring>& rings, Vec3 ref, float bulge = 0.3f, float round = 0.0f) {
    std::vector<std::vector<int>> rows;
    if (region.empty() || rings.empty()) return rows;
    const std::vector<int> loop0 = BoundaryLoop(B.pm, region);
    if (loop0.size() < 3) return rows;
    const std::vector<int> inner = InteriorVerts(B.pm, region, loop0);
    const Vec3 n0 = RegionNormal(B.pm, region);
    Vec3 c0{0, 0, 0};
    for (int v : loop0) c0 = c0 + B.pm.verts[(std::size_t)v];
    c0 = c0 * (1.0f / (float)loop0.size());
    Vec3 e1 = ref - n0 * Vec3::Dot(ref, n0);
    if (e1.SqrMagnitude() < 1e-8f) e1 = std::fabs(n0.x) < 0.9f ? Vec3::Cross(n0, Vec3{1, 0, 0}) : Vec3::Cross(n0, Vec3{0, 1, 0});
    e1 = e1.Normalized();
    Vec3 e2 = Vec3::Cross(n0, e1).Normalized();
    // The outline in its own plane, each axis to -1..1.
    auto shapeOf = [&](const std::vector<int>& vs, std::vector<float>& u, std::vector<float>& w) {
        for (int v : vs) { const Vec3 d = B.pm.verts[(std::size_t)v] - c0; u.push_back(Vec3::Dot(d, e1)); w.push_back(Vec3::Dot(d, e2)); }
    };
    std::vector<float> lu, lv, iu, iv;
    shapeOf(loop0, lu, lv);
    shapeOf(inner, iu, iv);
    float s1 = 1e-6f, s2 = 1e-6f;
    for (std::size_t i = 0; i < lu.size(); ++i) { s1 = std::max(s1, std::fabs(lu[i])); s2 = std::max(s2, std::fabs(lv[i])); }
    if (round > 0.0f)
        for (std::size_t i = 0; i < lu.size(); ++i) {
            const float a = lu[i] / s1, b = lv[i] / s2, e = std::sqrt(a * a + b * b), m = std::max(std::fabs(a), std::fabs(b));
            if (e < 1e-6f) continue;
            const float f = (1.0f - round) + round * m / e;
            lu[i] *= f;
            lv[i] *= f;
        }
    Vec3 prevDir = n0, prevC = c0;
    for (std::size_t k = 0; k < rings.size(); ++k) {
        const Ring& r = rings[k];
        Extruded ex = ExtrudeRegion(B, region, r.part);
        for (int f : region) B.pm.faces[(std::size_t)f].part = r.part;
        rows.push_back(ex.sides);
        // The ring faces between the way in and the way out (a mitre), so a bend keeps its thickness.
        Vec3 in = r.c - prevC;
        if (in.SqrMagnitude() < 1e-12f) in = prevDir;
        Vec3 dir = in.Normalized();
        if (k + 1 < rings.size()) {
            const Vec3 out = rings[k + 1].c - r.c;
            if (out.SqrMagnitude() > 1e-12f) { const Vec3 m = dir + out.Normalized(); if (m.SqrMagnitude() > 1e-6f) dir = m.Normalized(); }
        }
        const Quat q = Quat::FromToRotation(prevDir, dir);
        e1 = q * e1;
        e1 = (e1 - dir * Vec3::Dot(e1, dir)).Normalized();
        e2 = Vec3::Cross(dir, e1).Normalized();
        // ExtrudeRegion walks the boundary from its smallest corner, and the copies are made in loop order, so ring k's
        // corner i is always the copy of loop0's corner i.
        for (std::size_t i = 0; i < ex.loop.size() && i < lu.size(); ++i)
            B.pm.verts[(std::size_t)ex.loop[i]] = r.c + e1 * (lu[i] / s1 * r.rx) + e2 * (lv[i] / s2 * r.ry);
        const bool last = k + 1 == rings.size();
        for (std::size_t i = 0; i < inner.size(); ++i)
            B.pm.verts[(std::size_t)inner[i]] = r.c + e1 * (iu[i] / s1 * r.rx) + e2 * (iv[i] / s2 * r.ry) + dir * (last ? bulge * std::min(r.rx, r.ry) : 0.0f);
        prevDir = in.Normalized();
        prevC = r.c;
    }
    return rows;
}

// A closed slab: two nx x ny grids around `c` (e1 across nx cells of half size a, e2 across ny cells of half size b),
// `thick` apart along n = e1 x e2: `front` faces +n, `back` faces -n, joined by one row of wall faces.
struct Slab { std::vector<int> front, back; };
Slab MakeSlab(Build& B, Vec3 c, Vec3 e1, Vec3 e2, int nx, int ny, float a, float b, float thick, int part) {
    const Vec3 n = Vec3::Cross(e1, e2).Normalized();
    Slab s;
    std::vector<int> fv, bv;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const Vec3 p = c + e1 * (a * (2.0f * (float)i / (float)nx - 1.0f)) + e2 * (b * (2.0f * (float)j / (float)ny - 1.0f));
            fv.push_back(B.Vert(p + n * (thick * 0.5f)));
            bv.push_back(B.Vert(p - n * (thick * 0.5f)));
        }
    auto at = [&](const std::vector<int>& g, int i, int j) { return g[(std::size_t)(j * (nx + 1) + i)]; };
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            s.front.push_back(B.Face({at(fv, i, j), at(fv, i + 1, j), at(fv, i + 1, j + 1), at(fv, i, j + 1)}, part));
            s.back.push_back(B.Face({at(bv, i, j), at(bv, i, j + 1), at(bv, i + 1, j + 1), at(bv, i + 1, j)}, part));
        }
    // The wall: each boundary edge a->b of the front grid with its copy on the back.
    const std::vector<int> loop = BoundaryLoop(B.pm, s.front);
    std::map<int, int> back;
    for (std::size_t k = 0; k < fv.size(); ++k) back[fv[k]] = bv[k];
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const int p = loop[i], q = loop[(i + 1) % loop.size()];
        B.Face({q, p, back[p], back[q]}, part);
    }
    return s;
}

// Inset a region: an extrusion that does not move out but shrinks toward the region's middle by `share` and sinks by
// `depth` (an eye socket, a mouth): it leaves one more edge loop around the region.
void InsetRegion(Build& B, const std::vector<int>& region, float share, float depth, int part) {
    if (region.empty()) return;
    const Vec3 n = RegionNormal(B.pm, region);
    Extruded ex = ExtrudeRegion(B, region, part);
    Vec3 c{0, 0, 0};
    for (int v : ex.loop) c = c + B.pm.verts[(std::size_t)v];
    c = c * (1.0f / (float)std::max<std::size_t>(1, ex.loop.size()));
    std::vector<int> moved = ex.loop;
    for (int v : InteriorVerts(B.pm, region, ex.loop)) moved.push_back(v);
    for (int v : moved) B.pm.verts[(std::size_t)v] = c + (B.pm.verts[(std::size_t)v] - c) * share - n * depth;
    for (int f : region) B.pm.faces[(std::size_t)f].part = part;
}

// Faces among `from` whose normal points along `dir` (dot above 0.5) and whose middle passes `keep`.
std::vector<int> FacesFacing(const Build& B, const std::vector<int>& from, Vec3 dir, const std::function<bool(const Vec3&)>& keep) {
    std::vector<int> out;
    for (int f : from) if (Vec3::Dot(B.pm.FaceNormal(f).Normalized(), dir) > 0.5f && keep(B.Centre(f))) out.push_back(f);
    return out;
}
std::vector<int> Join(std::initializer_list<std::vector<int>> lists) { std::vector<int> o; for (const auto& l : lists) o.insert(o.end(), l.begin(), l.end()); return o; }

// The face of `from` whose middle is nearest `p`, facing along `dir`.
int NearestFace(const Build& B, const std::vector<int>& from, Vec3 p, Vec3 dir) {
    int best = -1;
    float bd = 1e30f;
    for (int f : from) {
        if (Vec3::Dot(B.pm.FaceNormal(f).Normalized(), dir) < 0.3f) continue;
        const float d = (B.Centre(f) - p).SqrMagnitude();
        if (d < bd) { bd = d; best = f; }
    }
    return best;
}

std::vector<int> AllFaces(const PolyMesh& pm) { std::vector<int> o((std::size_t)pm.faces.size()); for (std::size_t i = 0; i < o.size(); ++i) o[i] = (int)i; return o; }

// Smooth the cage: `before` rounds of subdivision, then `between` (insets that need the finer faces), then `after` more.
void Smooth(Build& B, int before, const std::function<void(Build&)>& between, int after) {
    if (B.low) { if (after > 0) --after; else if (before > 1) --before; }
    const std::vector<std::string> names = B.pm.partNames;
    if (before > 0) { B.pm = CatmullClark(B.pm, before); B.pm.partNames = names; }
    if (between) between(B);
    const std::vector<std::string> names2 = B.pm.partNames;
    if (after > 0) { B.pm = CatmullClark(B.pm, after); B.pm.partNames = names2; }
}

// ---- The human ---------------------------------------------------------------------------------------------------------------
// Numbers for an adult about 1.8 m before the even scale (it faces +z, its left is +x). Ring radii are the cage's: the
// smoothed surface lies a little inside them. Every number is our own, from general knowledge of proportions (an adult
// is about 7.5 heads tall, legs about half the height, the crotch near 0.47 of the height).
struct HumanDims {
    float crotch = 0.84f, hipHX = 0.175f, hipHZ = 0.115f;
    float waistHX = 0.15f, waistHZ = 0.105f, chestHX = 0.175f, chestHZ = 0.12f, shoulderHX = 0.178f, shoulderHZ = 0.1f;
    float torsoTop = 1.47f, belly = 0.0f, stoop = 0.0f;   // stoop: forward lean of the upper body, in units at the shoulders
    float neckLen = 0.1f, neckR = 0.062f;
    float headH = 0.225f, headHX = 0.083f, headHZ = 0.103f;
    float legSpread = 0.099f, thighR = 0.09f, kneeR = 0.06f, calfR = 0.068f, ankleR = 0.04f, footLen = 0.24f;
    float upperArm = 0.3f, foreArm = 0.26f, hand = 0.18f, armR = 0.055f, elbowR = 0.042f, foreR = 0.046f, wristR = 0.031f;
    float armAngle = 9.5f;    // degrees out from hanging straight down (the standing rest pose)
    float armOut = 0.036f;    // how far past the shoulder ring the arm's root sits (a heavier body's arms sit further out)
    float foreAngle = -100.0f; // degrees out for the forearm and hand (below -90: the same as armAngle; a heavy body's upper
                               // arms go out round the belly while the forearms hang nearly straight down)
    float girth = 1.0f, limbGirth = 1.0f, armGirth = 1.0f;
};

void BuildHuman(Build& B, const HumanDims& d) {
    const int torso = B.Part("torso"), hips = B.Part("hips"), neck = B.Part("neck"), head = B.Part("head"), crown = B.Part("head_top");
    const float g = d.girth;
    // The slab at the crotch: its top grid grows up the body, its bottom grid gives the legs.
    Slab s = MakeSlab(B, {0, d.crotch, 0}, {1, 0, 0}, {0, 0, -1}, 4, 2, d.hipHX * g, d.hipHZ * g, 0.06f, hips);
    const float top = d.torsoTop, lo = d.crotch + 0.03f;
    auto lean = [&](float y) { const float t = std::clamp((y - 1.0f) / (top - 1.0f), 0.0f, 1.0f); return d.stoop * t * t; };
    auto ring = [&](float y, float hx, float hz, float z, int part) { return Ring{{0, y, z + lean(y)}, hx, hz, part}; };
    const float span = top - lo;
    std::vector<Ring> tr = {
        ring(lo + span * 0.14f, d.hipHX * g * 1.02f, d.hipHZ * g * 1.02f, -0.01f, hips),
        ring(lo + span * 0.30f, d.waistHX * g * 1.04f, (d.waistHZ + d.belly) * g, 0.004f + d.belly * 0.5f, torso),
        ring(lo + span * 0.64f, d.chestHX * std::sqrt(g), d.chestHZ * std::sqrt(g), 0.012f, torso),
        ring(lo + span * 0.80f, d.chestHX * 1.04f * std::sqrt(g), d.chestHZ * 0.95f * std::sqrt(g), 0.008f, torso),
        ring(lo + span * 0.93f, d.shoulderHX, d.shoulderHZ, 0.0f, torso),
        ring(top, d.shoulderHX * 0.88f, d.shoulderHZ * 0.82f, -0.005f, torso)};
    const std::vector<std::vector<int>> rows = Grow(B, s.front, tr, {1, 0, 0}, 0.0f);
    const std::vector<int> upper = Join({rows[4], rows[5]});
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.0f : -1.0f;                // 0: the left (+x)
        const std::string sfx = side == 0 ? "_l" : "_r";
        const int arm = B.Part("arm" + sfx), handP = B.Part("hand" + sfx), leg = B.Part("leg" + sfx), foot = B.Part("leg_foot" + sfx);
        // Arm: from the side faces of the top two rows, out and down.
        const std::vector<int> armRegion = B.memo->Pick([&] { return FacesFacing(B, upper, {sx, 0, 0}, [](const Vec3&) { return true; }); });
        const float a = d.armAngle * kPi / 180.0f, fa = (d.foreAngle < -90.0f ? d.armAngle : d.foreAngle) * kPi / 180.0f;
        const Vec3 S{sx * (d.shoulderHX + d.armOut), top - 0.065f, lean(top)};   // (a stoop carries the shoulders forward)
        const Vec3 dirA{sx * std::sin(a), -std::cos(a), 0}, dirF{sx * std::sin(fa), -std::cos(fa), 0};
        const Vec3 E = S + dirA * d.upperArm, W = E + dirF * d.foreArm, Hd = W + dirF * d.hand;
        const float ag = d.armGirth;
        std::vector<Ring> ar = {
            {S + dirA * 0.02f + Vec3{sx * 0.01f, 0.02f, 0}, d.armR * 1.25f * ag, d.armR * 1.15f * ag, arm},
            {S + dirA * (d.upperArm * 0.5f), d.armR * 0.95f * ag, d.armR * 1.0f * ag, arm},
            {E - dirA * 0.035f, d.elbowR * ag, d.elbowR * 1.05f * ag, arm},
            {E + dirF * 0.035f, d.elbowR * 1.02f * ag, d.elbowR * 1.05f * ag, arm},
            {E + dirF * (d.foreArm * 0.35f), d.foreR * ag, d.foreR * 0.95f * ag, arm},
            {E + dirF * (d.foreArm * 0.68f), (d.foreR * 0.5f + d.wristR * 0.5f) * ag, (d.foreR * 0.5f + d.wristR * 0.45f) * ag, arm},
            {W - dirF * 0.02f, d.wristR * 1.05f, d.wristR * 0.9f, arm},
            {W + dirF * (d.hand * 0.22f), d.wristR * 1.3f, d.wristR * 0.88f, handP},
            {W + dirF * (d.hand * 0.55f), d.wristR * 1.45f, d.wristR * 0.85f, handP},
            {Hd, d.wristR * 1.15f, d.wristR * 0.7f, handP}};
        Grow(B, armRegion, ar, {0, 0, 1}, 0.4f);
        // Leg: from the bottom grid's half on this side, down, then the foot forward.
        const std::vector<int> legRegion = B.memo->Pick([&] { return FacesFacing(B, s.back, {0, -1, 0}, [&](const Vec3& c) { return c.x * sx > 0; }); });
        const float x = sx * d.legSpread, lg = d.limbGirth;
        const float hipY = d.crotch + 0.06f, ankleY = 0.085f, kneeY = ankleY + (hipY - ankleY) * 0.5f;
        std::vector<Ring> lr = {
            {{x * 0.97f, d.crotch - 0.08f, -0.005f}, d.thighR * lg * std::sqrt(g), d.thighR * 1.05f * lg * g, leg},
            {{x, kneeY + 0.07f, 0.008f}, d.kneeR * 1.1f * lg * std::sqrt(g), d.kneeR * 1.12f * lg * std::sqrt(g), leg},
            {{x, kneeY, 0.01f}, d.kneeR * lg, d.kneeR * 1.05f * lg, leg},
            {{x, kneeY - 0.15f, -0.012f}, d.calfR * lg, d.calfR * 1.12f * lg, leg},
            {{x, ankleY + 0.1f, -0.01f}, d.ankleR * 1.05f, d.ankleR * 1.1f, leg},
            {{x, ankleY + 0.03f, -0.012f}, d.ankleR * 1.05f, d.ankleR * 1.15f, foot},
            {{x * 1.02f, 0.045f, 0.035f}, d.ankleR * 1.2f, d.ankleR * 0.95f, foot},
            {{x * 1.04f, 0.035f, d.footLen * 0.6f}, d.ankleR * 1.3f, d.ankleR * 0.7f, foot},
            {{x * 1.05f, 0.028f, d.footLen * 0.92f}, d.ankleR * 1.1f, d.ankleR * 0.5f, foot}};
        Grow(B, legRegion, lr, {1, 0, 0}, 0.3f);
    }
    // Neck and head from the middle of the top grid.
    const std::vector<int> neckRegion = B.memo->Pick([&] { return FacesFacing(B, s.front, {0, 1, 0}, [&](const Vec3& c) { return std::fabs(c.x) < d.shoulderHX * 0.5f; }); });
    const float nb = top + lean(top), hb = nb + d.neckLen, hh = d.headH;
    // A stooped body carries its neck and head further forward again above the shoulders (the lean goes on past them).
    const float zN = lean(top);
    auto zHead = [&](float y) { return zN + d.stoop * 1.4f * (y - top) / (top - 1.0f); };
    std::vector<Ring> hr = {
        {{0, nb + d.neckLen * 0.35f, zHead(nb + d.neckLen * 0.35f)}, d.neckR, d.neckR, neck},
        {{0, nb + d.neckLen * 0.8f, zHead(nb + d.neckLen * 0.8f) + 0.005f}, d.neckR * 0.96f, d.neckR, neck},
        {{0, hb + hh * 0.06f, zHead(hb + hh * 0.06f) + 0.022f}, d.headHX * 0.72f, d.headHZ * 0.72f, head},
        {{0, hb + hh * 0.26f, zHead(hb + hh * 0.26f) + 0.016f}, d.headHX * 0.9f, d.headHZ * 0.95f, head},
        {{0, hb + hh * 0.56f, zHead(hb + hh * 0.56f)}, d.headHX, d.headHZ, head},
        {{0, hb + hh * 0.74f, zHead(hb + hh * 0.74f) - 0.006f}, d.headHX * 0.98f, d.headHZ * 0.98f, crown},
        {{0, hb + hh * 0.9f, zHead(hb + hh * 0.9f) - 0.012f}, d.headHX * 0.8f, d.headHZ * 0.82f, crown}};
    Grow(B, neckRegion, hr, {1, 0, 0}, 0.5f);
    // The skeleton (the engine's 15-bone humanoid names, so the humanoid retarget maps it).
    const float hipY = d.crotch + 0.06f;
    B.Joint("pelvis", "", {0, hipY + 0.04f, 0}, {0, hipY + 0.25f, lean(hipY + 0.25f)});
    B.Joint("spine_01", "pelvis", {0, hipY + 0.25f, lean(hipY + 0.25f)}, {0, top, lean(top)});
    B.Joint("head", "spine_01", {0, nb + d.neckLen * 0.3f, zHead(nb + d.neckLen * 0.3f)}, {0, hb + hh, zHead(hb + hh)});
    const float a = d.armAngle * kPi / 180.0f, fa = (d.foreAngle < -90.0f ? d.armAngle : d.foreAngle) * kPi / 180.0f;
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.0f : -1.0f;
        const char* sf = side == 0 ? "_l" : "_r";
        const Vec3 S{sx * (d.shoulderHX + d.armOut), top - 0.065f, lean(top)};   // (a stoop carries the shoulders forward)
        const Vec3 dirA{sx * std::sin(a), -std::cos(a), 0}, dirF{sx * std::sin(fa), -std::cos(fa), 0};
        const Vec3 E = S + dirA * d.upperArm, W = E + dirF * d.foreArm;
        B.Joint(std::string("upperarm") + sf, "spine_01", S, E);
        B.Joint(std::string("lowerarm") + sf, std::string("upperarm") + sf, E, W);
        B.Joint(std::string("hand") + sf, std::string("lowerarm") + sf, W, W + dirF * d.hand);
    }
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.0f : -1.0f;
        const char* sf = side == 0 ? "_l" : "_r";
        const float x = sx * d.legSpread, ankleY = 0.085f, kneeY = ankleY + (hipY - ankleY) * 0.5f;
        B.Joint(std::string("thigh") + sf, "pelvis", {x, hipY - 0.02f, 0}, {x, kneeY, 0.01f});
        B.Joint(std::string("calf") + sf, std::string("thigh") + sf, {x, kneeY, 0.01f}, {x, ankleY, -0.012f});
        B.Joint(std::string("foot") + sf, std::string("calf") + sf, {x, ankleY, -0.012f}, {x * 1.05f, 0.03f, d.footLen * 0.85f});
    }
    // Smooth, with loops around the eyes and the mouth put in between the two rounds.
    Smooth(B, 1, [&](Build& b) {
        const std::vector<int> all = AllFaces(b.pm);
        const float eyeY = hb + hh * 0.52f, mouthY = hb + hh * 0.22f, front = zHead(eyeY) + d.headHZ;
        const std::vector<int> eyes = b.memo->Pick([&] {
            const int l = NearestFace(b, all, {d.headHX * 0.38f, eyeY, front}, {0, 0, 1});
            const int r = NearestFace(b, all, {-d.headHX * 0.38f, eyeY, front}, {0, 0, 1});
            return std::vector<int>{l, r};
        });
        const std::vector<int> mouth = b.memo->Pick([&] {
            const int l = NearestFace(b, all, {d.headHX * 0.12f, mouthY, front}, {0, 0, 1});
            const int r = NearestFace(b, all, {-d.headHX * 0.12f, mouthY, front}, {0, 0, 1});
            if (l < 0 || r < 0 || l == r) return std::vector<int>{std::max(l, r)};
            // The two faces must share an edge to be one region; else the one on the left alone.
            int shared = 0;
            for (int a : b.pm.faces[(std::size_t)l].verts) for (int c : b.pm.faces[(std::size_t)r].verts) shared += a == c;
            return shared >= 2 ? std::vector<int>{l, r} : std::vector<int>{l};
        });
        const int face = b.Part("face");
        for (int e : eyes) if (e >= 0) { InsetRegion(b, {e}, 0.7f, 0.0f, face); InsetRegion(b, {e}, 0.6f, 0.004f, face); }
        if (!mouth.empty() && mouth[0] >= 0) { InsetRegion(b, mouth, 0.75f, 0.0f, face); InsetRegion(b, mouth, 0.55f, 0.003f, face); }
    }, 1);
}

// ---- The quadruped ---------------------------------------------------------------------------------------------------------------
// A dog of about 0.6 m at the shoulder before the even scale; it faces +z.
struct QuadDims {
    float legH = 0.3f, bodyLen = 0.56f, bodyHX = 0.1f, bodyHY = 0.12f, girth = 1.0f;
    float neckLen = 0.13f, neckRise = 0.17f, headLen = 0.2f, headR = 0.07f, muzzle = 0.5f, headDrop = 0.12f;   // headDrop: how far the muzzle points down (share of the head's length)
    float tailLen = 0.3f, tailRise = 0.12f, tailR = 0.025f, tailHang = 0.0f;   // tailHang: 0 carried out, 1 hanging down (a horse's)
    float legR = 0.038f, pawR = 0.026f;
    float earH = 0.05f;
};

// How far out the legs stand, as a share of the body's half width: a dog's, horse's or cat's legs stand under the outer
// part of the chest and hips (seen from the front the gap between them is about as wide as each pair is apart from the
// side), not near the middle.
constexpr float kQuadLegOut = 0.68f;

void BuildQuadruped(Build& B, const QuadDims& d) {
    const int torso = B.Part("torso"), neck = B.Part("neck"), head = B.Part("head"), tail = B.Part("tail");
    const float g = d.girth;
    const float z0 = -d.bodyLen * 0.5f, cy = d.legH + d.bodyHY * g;
    Slab s = MakeSlab(B, {0, cy, z0}, {-1, 0, 0}, {0, 1, 0}, 4, 2, d.bodyHX * g * 0.85f, d.bodyHY * g * 0.85f, 0.04f, torso);
    // front faces +z (e1 = -x, e2 = +y: (-x) x (+y) = -z ... the front grid faces -z: so `back` faces +z).
    auto at = [&](float t) { return z0 + 0.02f + (d.bodyLen - 0.02f) * t; };
    std::vector<Ring> tr = {
        {{0, cy, at(0.12f)}, d.bodyHX * g * 0.86f, d.bodyHY * g * 0.95f, torso},
        {{0, cy - 0.005f, at(0.28f)}, d.bodyHX * g * 0.98f, d.bodyHY * g, torso},
        {{0, cy - 0.01f, at(0.48f)}, d.bodyHX * g * 1.04f, d.bodyHY * g * 0.98f, torso},
        {{0, cy, at(0.66f)}, d.bodyHX * g * 1.05f, d.bodyHY * g * 1.05f, torso},
        {{0, cy + 0.01f, at(0.84f)}, d.bodyHX * g * 0.98f, d.bodyHY * g * 1.1f, torso},
        {{0, cy + 0.02f, at(1.0f)}, d.bodyHX * g * 0.84f, d.bodyHY * g * 0.98f, torso}};
    // (rounded toward an ellipse: a four-legged body is oval across, not a box with rounded corners)
    const std::vector<std::vector<int>> rows = Grow(B, s.back, tr, {1, 0, 0}, 0.0f, 0.4f);
    const float zFront = at(1.0f);
    // Legs: back legs from the bottom faces of rows 1 and 2, front legs from rows 4 and 5.
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.0f : -1.0f;
        const std::string sf = side == 0 ? "_l" : "_r";
        for (int fr = 0; fr < 2; ++fr) {
            const int leg = B.Part(std::string(fr ? "front_leg" : "back_leg") + sf), paw = B.Part(std::string(fr ? "front_paw" : "back_paw") + sf);
            const std::vector<int> from = fr ? Join({rows[3], rows[4]}) : Join({rows[0], rows[1]});
            const std::vector<int> region = B.memo->Pick([&] { return FacesFacing(B, from, {0, -1, 0}, [&](const Vec3& c) { return c.x * sx > 0; }); });
            const float x = sx * d.bodyHX * g * kQuadLegOut;
            const float zl = fr ? at(0.85f) : at(0.12f);
            const float L = d.legH;
            std::vector<Ring> lr;
            if (fr) lr = {{{x, L - 0.05f, zl}, d.legR * 1.1f * std::sqrt(g), d.legR * 1.3f * std::sqrt(g), leg},
                          {{x, L * 0.66f, zl - 0.005f}, d.legR * 1.0f, d.legR * 1.05f, leg},
                          {{x, L * 0.42f, zl}, d.legR * 0.8f, d.legR * 0.85f, leg},
                          {{x, L * 0.2f, zl + 0.005f}, d.legR * 0.72f, d.legR * 0.75f, leg},
                          {{x, L * 0.08f, zl + 0.01f}, d.pawR, d.pawR, paw},
                          {{x, L * 0.05f, zl + d.pawR * 1.8f}, d.pawR * 0.95f, d.pawR * 0.7f, paw}};
            else lr = {{{x, L - 0.05f, zl}, d.legR * 1.15f * std::sqrt(g), d.legR * 1.45f * std::sqrt(g), leg},
                       {{x, L * 0.66f, zl + 0.015f}, d.legR * 1.05f, d.legR * 1.15f, leg},
                       {{x, L * 0.45f, zl - 0.005f}, d.legR * 0.8f, d.legR * 0.9f, leg},
                       {{x, L * 0.25f, zl - 0.025f}, d.legR * 0.7f, d.legR * 0.75f, leg},
                       {{x, L * 0.08f, zl - 0.015f}, d.pawR, d.pawR, paw},
                       {{x, L * 0.05f, zl + d.pawR * 1.5f}, d.pawR * 0.95f, d.pawR * 0.7f, paw}};
            Grow(B, region, lr, {1, 0, 0}, 0.3f);
        }
    }
    // Neck and head from the whole front cap.
    const Vec3 nb{0, cy + 0.03f, zFront};
    const Vec3 hb = nb + Vec3{0, d.neckRise, d.neckLen};
    std::vector<Ring> hr = {
        {nb + Vec3{0, d.neckRise * 0.3f, d.neckLen * 0.35f}, d.bodyHX * 0.75f * g, d.bodyHY * 0.78f * g, neck},
        {nb + Vec3{0, d.neckRise * 0.7f, d.neckLen * 0.75f}, d.headR * 0.95f, d.headR * 1.0f, neck},
        {hb + Vec3{0, d.headR * 0.2f, 0.0f}, d.headR * 1.05f, d.headR * 1.0f, head},
        {hb + Vec3{0, d.headR * 0.15f - d.headDrop * d.headLen * 0.3f, d.headLen * 0.3f}, d.headR, d.headR * 0.85f, head},
        {hb + Vec3{0, -d.headR * 0.15f - d.headDrop * d.headLen * 0.62f, d.headLen * 0.62f}, d.headR * 0.62f * (0.6f + d.muzzle * 0.8f), d.headR * 0.55f, head},
        {hb + Vec3{0, -d.headR * 0.25f - d.headDrop * d.headLen * 0.92f, d.headLen * 0.92f}, d.headR * 0.42f * (0.6f + d.muzzle * 0.8f), d.headR * 0.38f, head}};
    Grow(B, s.back, hr, {1, 0, 0}, 0.4f);
    // The tail from the upper middle of the rump.
    const std::vector<int> tailRegion = B.memo->Pick([&] { return FacesFacing(B, s.front, {0, 0, -1}, [&](const Vec3& c) { return std::fabs(c.x) < d.bodyHX * g * 0.45f && c.y > cy; }); });
    const Vec3 tb{0, cy + d.bodyHY * g * 0.45f, z0 - 0.02f};
    // The first two rings stay put whatever the tail's length, so a tail target changes the tail alone (the smoothing
    // reaches two rings across a seam).
    std::vector<Ring> tl;
    const QuadDims base0;
    // The tail's line: back and up by `rise` (curving up toward the tip), or, as `tailHang` grows, curving down from the
    // root until it hangs (a horse's tail falls from the dock nearly straight down).
    auto tailAt = [&](float t, float len, float rise, float hang) {
        return tb + Vec3{0, rise * t * t * (1.0f - hang) - hang * len * 0.95f * std::pow(t, 1.4f), -len * t * (1.0f - 0.72f * hang * std::min(1.0f, t * 1.6f))};
    };
    for (int i = 1; i <= 14; ++i) {
        const float t = (float)i / 14.0f;
        const bool root = i <= 2;   // (rings 1 and 2)
        tl.push_back({tailAt(t, root ? base0.tailLen : d.tailLen, root ? base0.tailRise : d.tailRise, root ? 0.0f : d.tailHang), d.tailR * (1.15f - 0.75f * t), d.tailR * (1.15f - 0.75f * t), tail});
    }
    Grow(B, tailRegion, tl, {1, 0, 0}, 0.5f);
    // The skeleton.
    const float zb = at(0.12f), zf = at(0.85f);
    B.Joint("hips", "", {0, cy, zb}, {0, cy, at(0.5f)});
    B.Joint("spine", "hips", {0, cy, at(0.5f)}, {0, cy + 0.01f, zf});
    B.Joint("chest", "spine", {0, cy + 0.01f, zf}, nb);
    B.Joint("neck", "chest", nb, hb);
    B.Joint("head", "neck", hb, hb + Vec3{0, -d.headR * 0.25f - d.headDrop * d.headLen, d.headLen});
    const Vec3 tailMid = tailAt(0.4f, d.tailLen, d.tailRise, d.tailHang);
    B.Joint("tail_1", "hips", tb, tailMid);
    B.Joint("tail_2", "tail_1", tailMid, tailAt(1.0f, d.tailLen, d.tailRise, d.tailHang));
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.0f : -1.0f;
        const std::string sf = side == 0 ? "_l" : "_r";
        const float x = sx * d.bodyHX * g * kQuadLegOut, L = d.legH;
        B.Joint("back_thigh" + sf, "hips", {x, L + d.bodyHY * 0.3f, zb}, {x, L * 0.45f, zb - 0.01f});
        B.Joint("back_shin" + sf, "back_thigh" + sf, {x, L * 0.45f, zb - 0.01f}, {x, L * 0.08f, zb - 0.015f});
        B.Joint("back_foot" + sf, "back_shin" + sf, {x, L * 0.08f, zb - 0.015f}, {x, L * 0.05f, zb + d.pawR * 2.5f});
        B.Joint("front_upper" + sf, "chest", {x, L + d.bodyHY * 0.3f, zf}, {x, L * 0.42f, zf});
        B.Joint("front_lower" + sf, "front_upper" + sf, {x, L * 0.42f, zf}, {x, L * 0.08f, zf + 0.01f});
        B.Joint("front_foot" + sf, "front_lower" + sf, {x, L * 0.08f, zf + 0.01f}, {x, L * 0.05f, zf + d.pawR * 2.8f});
    }
    Smooth(B, 2, nullptr, 0);
}

// ---- The bird (perched) ------------------------------------------------------------------------------------------------------------
struct BirdDims {
    float legH = 0.13f, bodyLen = 0.36f, bodyR = 0.1f, girth = 1.0f, tilt = 45.0f;
    float neckLen = 0.06f, headR = 0.055f, beak = 0.07f, tailLen = 0.18f, wingLen = 0.3f;
};

void BuildBird(Build& B, const BirdDims& d) {
    const int body = B.Part("torso"), neck = B.Part("neck"), head = B.Part("head"), beak = B.Part("beak"), tail = B.Part("tail");
    const float g = d.girth, t = d.tilt * kPi / 180.0f;
    const Vec3 axis{0, std::sin(t), std::cos(t)};   // from the tail end up to the chest
    const Vec3 base{0, d.legH + d.bodyR * 0.9f, -d.bodyLen * 0.25f};
    const Vec3 up = Vec3::Cross(axis, Vec3{1, 0, 0}).Normalized();
    Slab s = MakeSlab(B, base, {-1, 0, 0}, up, 4, 2, d.bodyR * 0.55f * g, d.bodyR * 0.5f * g, 0.03f, body);
    auto at = [&](float k) { return base + axis * (d.bodyLen * k); };
    std::vector<Ring> br = {
        {at(0.15f), d.bodyR * 0.85f * g, d.bodyR * 0.8f * g, body},
        {at(0.38f), d.bodyR * g, d.bodyR * 0.98f * g, body},
        {at(0.62f), d.bodyR * 1.02f * g, d.bodyR * g, body},
        {at(0.84f), d.bodyR * 0.85f * g, d.bodyR * 0.82f * g, body},
        {at(1.0f), d.bodyR * 0.58f, d.bodyR * 0.55f, body}};
    const std::vector<std::vector<int>> rows = Grow(B, s.back, br, {1, 0, 0}, 0.0f);
    const Vec3 nb = at(1.0f);
    const Vec3 hc = nb + Vec3{0, d.neckLen + d.headR * 0.5f, d.headR * 0.3f};
    std::vector<Ring> hr = {
        {nb + Vec3{0, d.neckLen * 0.6f, 0.005f}, d.headR * 0.8f, d.headR * 0.8f, neck},
        {hc + Vec3{0, -d.headR * 0.1f, d.headR * 0.05f}, d.headR * 1.0f, d.headR * 1.0f, head},
        {hc + Vec3{0, 0.05f * d.headR, d.headR * 0.5f}, d.headR * 0.9f, d.headR * 0.85f, head},
        {hc + Vec3{0, -d.headR * 0.1f, d.headR * 0.95f}, d.headR * 0.42f, d.headR * 0.38f, beak},
        {hc + Vec3{0, -d.headR * 0.3f, d.headR * 0.95f + d.beak}, d.headR * 0.08f, d.headR * 0.07f, beak}};
    Grow(B, s.back, hr, {1, 0, 0}, 0.3f);
    // The tail feathers: the whole rear grid, flattened.
    const Vec3 tb = base - axis * 0.02f;
    const Vec3 tdir = (Vec3{0, -0.55f, -1.0f}).Normalized();
    const float t0 = BirdDims().tailLen;   // the first two rings stay put (see the quadruped's tail)
    std::vector<Ring> tl = {
        {tb + tdir * (t0 * 0.2f), d.bodyR * 0.55f, d.bodyR * 0.22f, tail},
        {tb + tdir * (t0 * 0.4f), d.bodyR * 0.6f, d.bodyR * 0.14f, tail},
        {tb + tdir * (d.tailLen * 0.7f), d.bodyR * 0.62f, d.bodyR * 0.09f, tail},
        {tb + tdir * d.tailLen, d.bodyR * 0.6f, d.bodyR * 0.05f, tail}};
    Grow(B, s.front, tl, {1, 0, 0}, 0.2f);
    B.Joint("hips", "", at(0.3f), at(0.6f));
    B.Joint("chest", "hips", at(0.6f), nb);
    B.Joint("neck", "chest", nb, nb + Vec3{0, d.neckLen, 0.01f});
    B.Joint("head", "neck", nb + Vec3{0, d.neckLen, 0.01f}, hc + Vec3{0, 0, d.headR + d.beak});
    B.Joint("tail", "hips", base, tb + tdir * d.tailLen);
    // Legs from under the body, wings folded along its sides.
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.0f : -1.0f;
        const std::string sf = side == 0 ? "_l" : "_r";
        const int leg = B.Part("leg" + sf), foot = B.Part("foot" + sf), wing = B.Part("wing" + sf);
        const std::vector<int> from = Join({rows[1], rows[2]});
        const std::vector<int> legRegion = B.memo->Pick([&] { return FacesFacing(B, from, {0, -1, 0}, [&](const Vec3& c) { return c.x * sx > 0; }); });
        const float x = sx * d.bodyR * 0.4f;
        const float z = at(0.45f).z;
        std::vector<Ring> lr = {
            {{x, d.legH + 0.02f, z}, d.bodyR * 0.4f, d.bodyR * 0.44f, leg},   // (feathered thighs: broad where they leave the body)
            {{x, d.legH * 0.7f, z + 0.005f}, d.bodyR * 0.24f, d.bodyR * 0.26f, leg},
            {{x, d.legH * 0.35f, z - 0.01f}, d.bodyR * 0.1f, d.bodyR * 0.1f, leg},
            {{x, d.legH * 0.08f, z}, d.bodyR * 0.11f, d.bodyR * 0.11f, foot},
            {{x, d.legH * 0.04f, z + d.bodyR * 0.55f}, d.bodyR * 0.22f, d.bodyR * 0.06f, foot}};
        Grow(B, legRegion, lr, {1, 0, 0}, 0.2f);
        const std::vector<int> wfrom = Join({rows[2], rows[3]});
        const std::vector<int> wingRegion = B.memo->Pick([&] { return FacesFacing(B, wfrom, {sx, 0, 0}, [](const Vec3&) { return true; }); });
        const Vec3 ws = at(0.75f) + Vec3{sx * d.bodyR * 1.05f * g, 0.0f, 0.0f};
        const Vec3 wd = (Vec3{0, -std::sin(t) * 0.6f - 0.4f, -1.0f}).Normalized();
        std::vector<Ring> wr = {
            {ws + Vec3{sx * 0.012f, 0, 0}, d.bodyR * 0.55f, d.bodyR * 0.16f, wing},
            {ws + wd * (d.wingLen * 0.35f) + Vec3{sx * 0.02f, 0, 0}, d.bodyR * 0.62f, d.bodyR * 0.1f, wing},
            {ws + wd * (d.wingLen * 0.7f) + Vec3{sx * 0.016f, 0, 0}, d.bodyR * 0.45f, d.bodyR * 0.07f, wing},
            {ws + wd * d.wingLen + Vec3{sx * 0.008f, 0, 0}, d.bodyR * 0.18f, d.bodyR * 0.04f, wing}};
        Grow(B, wingRegion, wr, {0, 1, 0}, 0.2f);
        B.Joint("thigh" + sf, "hips", {x, d.legH + 0.02f, z}, {x, d.legH * 0.4f, z - 0.01f});
        B.Joint("shin" + sf, "thigh" + sf, {x, d.legH * 0.4f, z - 0.01f}, {x, d.legH * 0.06f, z});
        B.Joint("foot" + sf, "shin" + sf, {x, d.legH * 0.06f, z}, {x, d.legH * 0.04f, z + d.bodyR * 0.6f});
        B.Joint("wing" + sf, "chest", ws, ws + wd * (d.wingLen * 0.5f));
        B.Joint("wing_tip" + sf, "wing" + sf, ws + wd * (d.wingLen * 0.5f), ws + wd * d.wingLen);
    }
    Smooth(B, 2, nullptr, 0);
}

// ---- The fish ---------------------------------------------------------------------------------------------------------------------
struct FishDims {
    float len = 0.34f, hy = 0.06f, hx = 0.032f, girth = 1.0f, tailFin = 0.075f, dorsal = 0.04f, head = 0.5f;
};

void BuildFish(Build& B, const FishDims& d) {
    const int body = B.Part("body"), head = B.Part("head"), tail = B.Part("tail"), fin = B.Part("fin");
    const float g = d.girth, cy = d.hy * g + 0.01f;
    const float z0 = -d.len * 0.5f;
    Slab s = MakeSlab(B, {0, cy, z0}, {-1, 0, 0}, {0, 1, 0}, 2, 4, d.hx * 0.35f * g, d.hy * 0.35f * g, 0.02f, body);
    auto at = [&](float k) { return z0 + d.len * k; };
    std::vector<Ring> br = {
        {{0, cy, at(0.12f)}, d.hx * 0.55f * g, d.hy * 0.6f * g, body},
        {{0, cy, at(0.3f)}, d.hx * 0.85f * g, d.hy * 0.88f * g, body},
        {{0, cy, at(0.5f)}, d.hx * g, d.hy * g, body},
        {{0, cy, at(0.68f)}, d.hx * 0.97f * g, d.hy * 0.95f * g, body},
        {{0, cy - 0.002f, at(0.8f)}, d.hx * 0.85f * g, d.hy * 0.82f * g, head}};
    const std::vector<std::vector<int>> rows = Grow(B, s.back, br, {1, 0, 0}, 0.0f);
    std::vector<Ring> hr = {
        {{0, cy - 0.004f, at(0.9f)}, d.hx * 0.62f * g, d.hy * 0.58f * g, head},
        {{0, cy - 0.008f, at(0.97f)}, d.hx * 0.32f * g, d.hy * 0.28f * g, head}};
    Grow(B, s.back, hr, {1, 0, 0}, 0.3f);
    // The tail fin from the narrow end: thin across, tall.
    const float f0 = FishDims().tailFin;   // the first two rings stay put (see the quadruped's tail)
    std::vector<Ring> tl = {
        {{0, cy, z0 - 0.015f}, d.hx * 0.42f, d.hy * 0.4f, tail},
        {{0, cy, z0 - f0 * 0.35f}, d.hx * 0.4f, f0 * 0.55f, tail},
        {{0, cy, z0 - d.tailFin * 0.7f}, d.hx * 0.36f, d.tailFin * 0.75f, tail},
        {{0, cy, z0 - d.tailFin}, d.hx * 0.3f, d.tailFin * 0.85f, tail}};
    Grow(B, s.front, tl, {1, 0, 0}, 0.1f);
    // The back fin from the top faces of the middle rows.
    const std::vector<int> dfrom = Join({rows[2], rows[3]});
    const std::vector<int> dorsal = B.memo->Pick([&] { return FacesFacing(B, dfrom, {0, 1, 0}, [](const Vec3&) { return true; }); });
    std::vector<Ring> dr = {
        {{0, cy + d.hy * g + d.dorsal * 0.3f, at(0.56f)}, d.hx * 0.4f, d.len * 0.08f, fin},
        {{0, cy + d.hy * g + d.dorsal, at(0.5f)}, d.hx * 0.32f, d.len * 0.045f, fin}};
    Grow(B, dorsal, dr, {1, 0, 0}, 0.1f);
    B.Joint("spine_1", "", {0, cy, at(0.5f)}, {0, cy, at(0.78f)});
    B.Joint("head", "spine_1", {0, cy, at(0.78f)}, {0, cy - 0.008f, at(1.0f)});
    B.Joint("spine_2", "spine_1", {0, cy, at(0.5f)}, {0, cy, at(0.25f)});
    B.Joint("spine_3", "spine_2", {0, cy, at(0.25f)}, {0, cy, z0});
    B.Joint("tail", "spine_3", {0, cy, z0}, {0, cy, z0 - d.tailFin});
    Smooth(B, 2, nullptr, 0);
}

// ---- Plans, targets and sliders ---------------------------------------------------------------------------------------------------

struct TargetDef { const char* name; const char* about; std::function<void(void*)> apply; };

template <class D>
std::vector<TargetDef> Defs(std::initializer_list<std::tuple<const char*, const char*, std::function<void(D&)>>> list) {
    std::vector<TargetDef> out;
    for (const auto& t : list) {
        auto f = std::get<2>(t);
        out.push_back({std::get<0>(t), std::get<1>(t), [f](void* p) { f(*static_cast<D*>(p)); }});
    }
    return out;
}

template <class D>
BodyBase MakeBase(BodyPlan plan, const std::function<void(Build&, const D&)>& build, const std::vector<TargetDef>& defs, bool low) {
    BodyBase out;
    out.plan = plan;
    Memo memo;
    Build b;
    b.memo = &memo;
    b.low = low;
    build(b, D());
    out.base = b.pm;
    out.joints = b.joints;
    for (const TargetDef& t : defs) {
        D dims;
        t.apply(&dims);
        memo.record = false;
        memo.next = 0;
        Build tb;
        tb.memo = &memo;
        tb.low = low;
        build(tb, dims);
        if (tb.pm.verts.size() != out.base.verts.size() || tb.joints.size() != out.joints.size()) continue;   // cannot happen: same picks, same corners
        ShapeTarget st;
        st.name = t.name;
        st.about = t.about;
        st.offsets.resize(out.base.verts.size());
        for (std::size_t i = 0; i < st.offsets.size(); ++i) st.offsets[i] = tb.pm.verts[i] - out.base.verts[i];
        for (std::size_t j = 0; j < tb.joints.size(); ++j) { st.jointOffsets.push_back(tb.joints[j].pos - out.joints[j].pos); st.tailOffsets.push_back(tb.joints[j].tail - out.joints[j].tail); }
        out.targets.push_back(std::move(st));
    }
    return out;
}

BodyBase MakeHumanBase(bool low) {
    using D = HumanDims;
    return MakeBase<D>(BodyPlan::Human, BuildHuman, Defs<D>({
        {"child", "a child of about six: a big head for the body, short legs and arms, narrow shoulders", [](D& d) {
             d.crotch = 0.62f; d.torsoTop = 1.08f; d.hipHX = 0.135f; d.hipHZ = 0.088f; d.waistHX = 0.125f; d.waistHZ = 0.088f; d.chestHX = 0.132f; d.chestHZ = 0.094f;
             d.shoulderHX = 0.136f; d.shoulderHZ = 0.078f; d.neckLen = 0.07f; d.neckR = 0.048f; d.headH = 0.235f; d.headHX = 0.083f; d.headHZ = 0.1f;
             d.legSpread = 0.085f; d.thighR = 0.06f; d.kneeR = 0.045f; d.calfR = 0.048f; d.ankleR = 0.03f; d.footLen = 0.16f;
             d.upperArm = 0.2f; d.foreArm = 0.17f; d.hand = 0.12f; d.armR = 0.04f; d.elbowR = 0.032f; d.foreR = 0.034f; d.wristR = 0.024f; }},
        {"old", "older: a stoop, a narrower chest and thinner limbs, a little shorter", [](D& d) {
             d.stoop = 0.075f; d.torsoTop = 1.44f; d.chestHX *= 0.95f; d.shoulderHX *= 0.95f; d.limbGirth = 0.9f; d.armGirth = 0.9f; d.belly = 0.012f; d.crotch = 0.82f; }},
        {"heavy", "heavier: a wider, deeper body and thicker limbs, a rounder belly", [](D& d) {
             d.girth = 1.4f; d.limbGirth = 1.2f; d.armGirth = 1.25f; d.belly = 0.04f; d.legSpread = 0.138f; d.armAngle = 17.0f; d.foreAngle = 4.0f; d.armOut = 0.065f; d.shoulderHX = 0.185f; d.neckR = 0.075f; d.headHX *= 1.05f; }},
        {"thin", "thinner: a narrower body and slimmer limbs", [](D& d) {
             d.girth = 0.82f; d.limbGirth = 0.85f; d.armGirth = 0.82f; d.neckR = 0.054f; }},
        {"muscle", "more muscle: broader shoulders and chest, thicker arms and thighs, a slimmer waist", [](D& d) {
             d.shoulderHX = 0.215f; d.chestHX = 0.195f; d.chestHZ = 0.13f; d.waistHX = 0.145f; d.armGirth = 1.25f; d.limbGirth = 1.15f; d.neckR = 0.07f; }},
        {"long_legs", "longer legs (the body sits higher)", [](D& d) { d.crotch = 0.96f; d.torsoTop = 1.59f; }},
        {"long_arms", "longer arms", [](D& d) { d.upperArm = 0.345f; d.foreArm = 0.3f; d.hand = 0.2f; }},
        {"big_head", "a bigger head (the neck and body stay)", [](D& d) { d.headH = 0.29f; d.headHX = 0.1f; d.headHZ = 0.125f; }},
        {"broad_shoulders", "broader shoulders", [](D& d) { d.shoulderHX = 0.22f; d.chestHX = 0.19f; }},
    }), low);
}

BodyBase MakeQuadBase(bool low) {
    using D = QuadDims;
    return MakeBase<D>(BodyPlan::Quadruped, BuildQuadruped, Defs<D>({
        {"long_legs", "longer legs", [](D& d) { d.legH = 0.56f; d.legR = 0.045f; }},
        {"short_legs", "shorter legs", [](D& d) { d.legH = 0.17f; }},
        {"long_neck", "a longer, higher neck", [](D& d) { d.neckLen = 0.24f; d.neckRise = 0.36f; }},
        {"long_head", "a longer head and muzzle, pointing further down (a horse's)", [](D& d) { d.headLen = 0.34f; d.muzzle = 0.75f; d.headDrop = 0.45f; }},
        {"short_muzzle", "a short, round face on a short neck (a cat)", [](D& d) { d.headLen = 0.13f; d.muzzle = 0.2f; d.headR = 0.075f; d.neckRise = 0.08f; d.headDrop = 0.0f; }},
        {"long_tail", "a longer tail (the base stays)", [](D& d) { d.tailLen = 0.55f; d.tailRise = 0.18f; }},
        {"tail_up", "the tail carried high", [](D& d) { d.tailRise = 0.3f; }},
        {"tail_down", "the tail hanging down (a horse's)", [](D& d) { d.tailHang = 1.0f; }},
        {"long_body", "a longer body", [](D& d) { d.bodyLen = 0.8f; }},
        {"heavy", "a heavier, deeper body", [](D& d) { d.girth = 1.35f; d.bodyHY = 0.14f; d.legR = 0.045f; }},
        {"thin", "a slimmer body", [](D& d) { d.girth = 0.8f; d.legR = 0.032f; }},
    }), low);
}

BodyBase MakeBirdBase(bool low) {
    using D = BirdDims;
    return MakeBase<D>(BodyPlan::Bird, BuildBird, Defs<D>({
        {"long_legs", "longer legs", [](D& d) { d.legH = 0.34f; }},
        {"long_neck", "a longer neck", [](D& d) { d.neckLen = 0.14f; }},
        {"long_tail", "a longer tail", [](D& d) { d.tailLen = 0.3f; }},
        {"long_beak", "a longer beak", [](D& d) { d.beak = 0.12f; }},
        {"heavy", "a rounder body", [](D& d) { d.girth = 1.3f; }},
        {"upright", "stands more upright", [](D& d) { d.tilt = 60.0f; }},
    }), low);
}

BodyBase MakeFishBase(bool low) {
    using D = FishDims;
    return MakeBase<D>(BodyPlan::Fish, BuildFish, Defs<D>({
        {"tall", "a taller, flatter body", [](D& d) { d.hy = 0.09f; }},
        {"round", "a rounder body", [](D& d) { d.hx = 0.05f; }},
        {"big_tail", "a bigger tail fin", [](D& d) { d.tailFin = 0.11f; }},
        {"big_fin", "a taller back fin", [](D& d) { d.dorsal = 0.07f; }},
        {"long", "a longer body", [](D& d) { d.len = 0.46f; }},
    }), low);
}

// Sliders: id, range, default, about; each drives targets linearly (Drive) or is the final even scale ("height", "size").
struct Drive { std::string slider; float from, to; std::string target; float weightAtTo; };

struct PlanInfo {
    std::vector<SliderInfo> sliders;
    std::vector<Drive> drives;
    std::vector<Preset> presets;
    std::string scaleSlider;   ///< "height" or "size"
    bool scaleIsHeight = true; ///< true: the size slider is the overall height; false: the overall length (z)
};

const PlanInfo& Info(BodyPlan plan) {
    static const PlanInfo human = [] {
        PlanInfo p;
        p.scaleSlider = "height";
        p.sliders = {{"height", 0.8f, 2.2f, 1.75f, "overall height in metres"},
                     {"age", 4.0f, 90.0f, 30.0f, "years: under 18 mixes in the child shape (fully at 6), over 40 the older shape (fully at 85)"},
                     {"weight", 0.0f, 1.0f, 0.5f, "0 thin, 0.5 average, 1 heavy"},
                     {"muscle", 0.0f, 1.0f, 0.5f, "0 soft, 0.5 average, 1 muscular"},
                     {"legLength", 0.0f, 1.0f, 0.5f, "0 short legs, 1 long legs"},
                     {"armLength", 0.0f, 1.0f, 0.5f, "0 short arms, 1 long arms"},
                     {"headSize", 0.0f, 1.0f, 0.5f, "0 small head, 1 big head"},
                     {"shoulders", 0.0f, 1.0f, 0.5f, "0 narrow, 1 broad shoulders"}};
        p.drives = {{"age", 18.0f, 6.0f, "child", 1.0f}, {"age", 40.0f, 85.0f, "old", 1.0f},
                    {"weight", 0.5f, 1.0f, "heavy", 1.0f}, {"weight", 0.5f, 0.0f, "thin", 1.0f},
                    {"muscle", 0.5f, 1.0f, "muscle", 1.0f}, {"muscle", 0.5f, 0.0f, "muscle", -0.6f},
                    {"legLength", 0.5f, 1.0f, "long_legs", 1.0f}, {"legLength", 0.5f, 0.0f, "long_legs", -0.8f},
                    {"armLength", 0.5f, 1.0f, "long_arms", 1.0f}, {"armLength", 0.5f, 0.0f, "long_arms", -0.8f},
                    {"headSize", 0.5f, 1.0f, "big_head", 1.0f}, {"headSize", 0.5f, 0.0f, "big_head", -0.6f},
                    {"shoulders", 0.5f, 1.0f, "broad_shoulders", 1.0f}, {"shoulders", 0.5f, 0.0f, "broad_shoulders", -0.8f}};
        p.presets = {{"average", {}, "an average adult"},
                     {"child", {{"age", 6.0f}, {"height", 1.15f}}, "a child of about six"},
                     {"heavy", {{"weight", 1.0f}, {"height", 1.72f}}, "a heavy adult"},
                     {"elderly", {{"age", 80.0f}, {"height", 1.65f}, {"weight", 0.45f}}, "an older person"},
                     {"athlete", {{"muscle", 1.0f}, {"weight", 0.45f}, {"height", 1.82f}, {"shoulders", 0.8f}}, "a muscular adult"},
                     {"tall", {{"height", 1.95f}, {"legLength", 0.7f}}, "a tall adult with long legs"}};
        return p;
    }();
    static const PlanInfo quad = [] {
        PlanInfo p;
        p.scaleSlider = "size";
        p.scaleIsHeight = false;
        p.sliders = {{"size", 0.2f, 3.5f, 1.0f, "nose to tail-base length in metres"},
                     {"legLength", 0.0f, 1.0f, 0.5f, "0 short legs, 1 long legs"},
                     {"neckLength", 0.0f, 1.0f, 0.0f, "0 a dog's neck, 1 a horse's"},
                     {"headLength", 0.0f, 1.0f, 0.5f, "0 a short round face, 0.5 a dog's, 1 a long head"},
                     {"tailLength", 0.0f, 1.0f, 0.3f, "how long the tail is"},
                     {"tailUp", 0.0f, 1.0f, 0.0f, "how high the tail is carried"},
                     {"tailHang", 0.0f, 1.0f, 0.0f, "0 the tail carried out, 1 hanging down (a horse's)"},
                     {"bodyLength", 0.0f, 1.0f, 0.0f, "0 compact, 1 long body"},
                     {"weight", 0.0f, 1.0f, 0.5f, "0 slim, 1 heavy"}};
        p.drives = {{"legLength", 0.5f, 1.0f, "long_legs", 1.0f}, {"legLength", 0.5f, 0.0f, "short_legs", 1.0f},
                    {"neckLength", 0.0f, 1.0f, "long_neck", 1.0f},
                    {"headLength", 0.5f, 1.0f, "long_head", 1.0f}, {"headLength", 0.5f, 0.0f, "short_muzzle", 1.0f},
                    {"tailLength", 0.3f, 1.0f, "long_tail", 1.0f}, {"tailLength", 0.3f, 0.0f, "long_tail", -0.5f},
                    {"tailUp", 0.0f, 1.0f, "tail_up", 1.0f}, {"tailHang", 0.0f, 1.0f, "tail_down", 1.0f}, {"bodyLength", 0.0f, 1.0f, "long_body", 1.0f},
                    {"weight", 0.5f, 1.0f, "heavy", 1.0f}, {"weight", 0.5f, 0.0f, "thin", 1.0f}};
        p.presets = {{"dog", {{"size", 0.95f}, {"weight", 0.55f}}, "a medium dog"},
                     {"cat", {{"size", 0.6f}, {"legLength", 0.55f}, {"headLength", 0.0f}, {"tailLength", 0.7f}, {"tailUp", 0.9f}, {"weight", 0.6f}}, "a house cat"},
                     {"horse", {{"size", 2.45f}, {"legLength", 1.0f}, {"neckLength", 1.0f}, {"headLength", 1.0f}, {"tailLength", 0.6f}, {"tailHang", 1.0f}, {"bodyLength", 1.0f}, {"weight", 1.0f}}, "a horse"},
                     {"cow", {{"size", 2.3f}, {"legLength", 0.55f}, {"neckLength", 0.3f}, {"headLength", 0.9f}, {"tailLength", 0.9f}, {"tailHang", 1.0f}, {"bodyLength", 0.8f}, {"weight", 1.0f}}, "a cow"}};
        return p;
    }();
    static const PlanInfo bird = [] {
        PlanInfo p;
        p.scaleSlider = "size";
        p.sliders = {{"size", 0.08f, 2.0f, 0.7f, "standing height in metres"},
                     {"legLength", 0.0f, 1.0f, 0.0f, "0 short legs, 1 a wader's"},
                     {"neckLength", 0.0f, 1.0f, 0.0f, "how long the neck is"},
                     {"tailLength", 0.0f, 1.0f, 0.3f, "how long the tail is"},
                     {"beakLength", 0.0f, 1.0f, 0.2f, "how long the beak is"},
                     {"weight", 0.0f, 1.0f, 0.3f, "how round the body is"},
                     {"upright", 0.0f, 1.0f, 0.3f, "how upright it stands"}};
        p.drives = {{"legLength", 0.0f, 1.0f, "long_legs", 1.0f}, {"neckLength", 0.0f, 1.0f, "long_neck", 1.0f},
                    {"tailLength", 0.3f, 1.0f, "long_tail", 1.0f}, {"tailLength", 0.3f, 0.0f, "long_tail", -0.5f},
                    {"beakLength", 0.2f, 1.0f, "long_beak", 1.0f}, {"weight", 0.3f, 1.0f, "heavy", 1.0f},
                    {"upright", 0.3f, 1.0f, "upright", 1.0f}, {"upright", 0.3f, 0.0f, "upright", -0.5f}};
        p.presets = {{"eagle", {{"size", 0.8f}, {"upright", 0.8f}, {"beakLength", 0.3f}, {"weight", 0.5f}}, "a large bird of prey, perched"},
                     {"sparrow", {{"size", 0.14f}, {"tailLength", 0.5f}}, "a small songbird"},
                     {"heron", {{"size", 1.0f}, {"legLength", 1.0f}, {"neckLength", 1.0f}, {"beakLength", 1.0f}, {"upright", 0.9f}}, "a wading bird"}};
        return p;
    }();
    static const PlanInfo fish = [] {
        PlanInfo p;
        p.scaleSlider = "size";
        p.scaleIsHeight = false;
        p.sliders = {{"size", 0.03f, 3.0f, 0.42f, "nose to tail-fin tip in metres"},
                     {"height", 0.0f, 1.0f, 0.3f, "how tall (deep) the body is"},
                     {"roundness", 0.0f, 1.0f, 0.3f, "how round across"},
                     {"tailFin", 0.0f, 1.0f, 0.3f, "how big the tail fin is"},
                     {"backFin", 0.0f, 1.0f, 0.3f, "how tall the back fin is"},
                     {"length", 0.0f, 1.0f, 0.0f, "how long and slim"}};
        p.drives = {{"height", 0.3f, 1.0f, "tall", 1.0f}, {"height", 0.3f, 0.0f, "tall", -0.5f}, {"roundness", 0.3f, 1.0f, "round", 1.0f},
                    {"tailFin", 0.3f, 1.0f, "big_tail", 1.0f}, {"tailFin", 0.3f, 0.0f, "big_tail", -0.5f},
                    {"backFin", 0.3f, 1.0f, "big_fin", 1.0f}, {"backFin", 0.3f, 0.0f, "big_fin", -0.5f}, {"length", 0.0f, 1.0f, "long", 1.0f}};
        p.presets = {{"trout", {}, "a trout-like fish"}, {"bream", {{"height", 1.0f}, {"length", 0.0f}}, "a deep-bodied fish"}};
        return p;
    }();
    switch (plan) {
        case BodyPlan::Quadruped: return quad;
        case BodyPlan::Bird: return bird;
        case BodyPlan::Fish: return fish;
        default: return human;
    }
}

} // namespace

bool BodyPlanFromWord(const std::string& word, BodyPlan& out) {
    if (word == "human" || word == "humanoid") { out = BodyPlan::Human; return true; }
    if (word == "quadruped" || word == "animal") { out = BodyPlan::Quadruped; return true; }
    if (word == "bird") { out = BodyPlan::Bird; return true; }
    if (word == "fish") { out = BodyPlan::Fish; return true; }
    return false;
}
const char* BodyPlanWord(BodyPlan plan) {
    switch (plan) {
        case BodyPlan::Quadruped: return "quadruped";
        case BodyPlan::Bird: return "bird";
        case BodyPlan::Fish: return "fish";
        default: return "human";
    }
}

const std::vector<SliderInfo>& SlidersOf(BodyPlan plan) { return Info(plan).sliders; }
const std::vector<Preset>& PresetsOf(BodyPlan plan) { return Info(plan).presets; }

const ShapeTarget* BodyBase::Find(const std::string& name) const {
    for (const ShapeTarget& t : targets) if (t.name == name) return &t;
    return nullptr;
}

const BodyBase& BaseOf(BodyPlan plan, bool low) {
    // Built once per plan and detail, on first use (function statics: thread-safe to start, and no <mutex>, rule 21a).
    if (low) switch (plan) {
        case BodyPlan::Quadruped: { static const BodyBase b = MakeQuadBase(true); return b; }
        case BodyPlan::Bird: { static const BodyBase b = MakeBirdBase(true); return b; }
        case BodyPlan::Fish: { static const BodyBase b = MakeFishBase(true); return b; }
        default: { static const BodyBase b = MakeHumanBase(true); return b; }
    }
    switch (plan) {
        case BodyPlan::Quadruped: { static const BodyBase b = MakeQuadBase(false); return b; }
        case BodyPlan::Bird: { static const BodyBase b = MakeBirdBase(false); return b; }
        case BodyPlan::Fish: { static const BodyBase b = MakeFishBase(false); return b; }
        default: { static const BodyBase b = MakeHumanBase(false); return b; }
    }
}

bool TargetWeights(BodyPlan plan, const std::map<std::string, float>& sliders, std::map<std::string, float>& weights, std::string* why) {
    const PlanInfo& info = Info(plan);
    std::map<std::string, float> v;
    for (const SliderInfo& s : info.sliders) v[s.id] = s.def;
    for (const auto& kv : sliders) {
        const SliderInfo* s = nullptr;
        for (const SliderInfo& k : info.sliders) if (k.id == kv.first) s = &k;
        if (!s) { if (why) *why = "A " + std::string(BodyPlanWord(plan)) + " has no slider '" + kv.first + "'."; return false; }
        if (!(kv.second >= s->min && kv.second <= s->max)) {
            if (why) { char b[160]; std::snprintf(b, sizeof b, "'%s' is from %g to %g.", kv.first.c_str(), (double)s->min, (double)s->max); *why = b; }
            return false;
        }
        v[kv.first] = kv.second;
    }
    std::map<std::string, float> w;
    for (const Drive& d : info.drives) {
        const float x = v[d.slider];
        const float t = (x - d.from) / (d.to - d.from);
        if (t <= 0) continue;
        w[d.target] += std::min(1.0f, t) * d.weightAtTo;
    }
    weights.clear();
    for (const auto& kv : w) if (std::fabs(kv.second) > 1e-6f) weights[kv.first] = kv.second;
    return true;
}

PolyMesh MixTargets(const BodyBase& body, const std::map<std::string, float>& weights, std::vector<RigJoint>* joints) {
    PolyMesh out = body.base;
    std::vector<RigJoint> js = body.joints;
    for (const auto& kv : weights) {
        const ShapeTarget* t = body.Find(kv.first);
        if (!t || t->offsets.size() != out.verts.size()) continue;
        for (std::size_t i = 0; i < out.verts.size(); ++i) out.verts[i] = out.verts[i] + t->offsets[i] * kv.second;
        for (std::size_t j = 0; j < js.size() && j < t->jointOffsets.size(); ++j) { js[j].pos = js[j].pos + t->jointOffsets[j] * kv.second; js[j].tail = js[j].tail + t->tailOffsets[j] * kv.second; }
    }
    if (joints) *joints = js;
    return out;
}

bool MakeCharacter(BodyPlan plan, const std::map<std::string, float>& sliders, Character& out, std::string* why, bool low) {
    std::map<std::string, float> w;
    if (!TargetWeights(plan, sliders, w, why)) return false;
    const BodyBase& body = BaseOf(plan, low);
    out.weights = w;
    out.mesh = MixTargets(body, w, &out.joints);
    const PlanInfo& info = Info(plan);
    float want = 0;
    for (const SliderInfo& s : info.sliders) if (s.id == info.scaleSlider) want = s.def;
    auto it = sliders.find(info.scaleSlider);
    if (it != sliders.end()) want = it->second;
    // Stand it on y = 0, centred over x = z = 0, then scale evenly about the ground so the size is met.
    Vec3 lo = out.mesh.verts.empty() ? Vec3{0, 0, 0} : out.mesh.verts[0], hi = lo;
    for (const Vec3& p : out.mesh.verts) { lo = Vec3::Min(lo, p); hi = Vec3::Max(hi, p); }
    const float have = info.scaleIsHeight ? hi.y - lo.y : hi.z - lo.z;
    out.scale = have > 1e-6f ? want / have : 1.0f;
    const Vec3 shift{-(lo.x + hi.x) * 0.5f, -lo.y, -(lo.z + hi.z) * 0.5f};
    auto place = [&](const Vec3& p) { return (p + shift) * out.scale; };
    for (Vec3& p : out.mesh.verts) p = place(p);
    for (RigJoint& j : out.joints) { j.pos = place(j.pos); j.tail = place(j.tail); }
    return true;
}

// ---- Clothing ---------------------------------------------------------------------------------------------------------------

const std::vector<GarmentInfo>& Garments() {
    static const std::vector<GarmentInfo> g = {
        {"shirt", {"torso", "hips", "arm_l", "arm_r"}, "a short-sleeved shirt over the chest, belly and the top of the arms"},
        {"longsleeve", {"torso", "hips", "arm_l", "arm_r"}, "a long-sleeved top down to the wrists"},
        {"jacket", {"torso", "hips", "arm_l", "arm_r", "neck"}, "a jacket with long sleeves and a collar, a little looser"},
        {"trousers", {"hips", "leg_l", "leg_r"}, "trousers from the waist to the ankles"},
        {"shorts", {"hips", "leg_l", "leg_r"}, "shorts to above the knee"},
        {"boots", {"leg_foot_l", "leg_foot_r", "leg_l", "leg_r"}, "boots over the feet and up the shins"},
        {"hat", {"head_top"}, "a close cap over the top of the head"}};
    return g;
}

bool FitClothing(const PolyMesh& body, const std::string& garment, const ClothingOptions& opt, PolyMesh& out, std::vector<int>* fromCorner, std::string* why) {
    const GarmentInfo* gi = nullptr;
    for (const GarmentInfo& g : Garments()) if (g.id == garment) gi = &g;
    if (!gi) { if (why) *why = "There is no garment '" + garment + "'."; return false; }
    // How much of each part it covers, measured from the end that joins the body (share of the part's length).
    std::map<std::string, float> cover;
    for (const std::string& p : gi->parts) cover[p] = 1.0f;
    if (garment == "shirt") { cover["arm_l"] = cover["arm_r"] = 0.32f; cover["hips"] = 0.75f; }
    if (garment == "longsleeve" || garment == "jacket") { cover["hips"] = garment == "jacket" ? 1.0f : 0.8f; cover["neck"] = 0.45f; }
    if (garment == "trousers") { cover["leg_l"] = cover["leg_r"] = 0.93f; }
    if (garment == "shorts") { cover["leg_l"] = cover["leg_r"] = 0.42f; }
    if (garment == "boots") { cover["leg_l"] = cover["leg_r"] = -0.3f; }   // negative: the far end's share (the boot shaft from the ankle up)
    for (const auto& kv : opt.shorten) cover[kv.first] = kv.second;
    // The body's middle, to tell a part's near end from its far end.
    Vec3 mid{0, 0, 0};
    for (const Vec3& p : body.verts) mid = mid + p;
    mid = mid * (1.0f / (float)std::max<std::size_t>(1, body.verts.size()));
    std::map<int, float> share;
    std::map<int, std::pair<Vec3, Vec3>> ends;   // part -> near end, far end
    for (std::size_t pi = 0; pi < body.partNames.size(); ++pi) {
        auto it = cover.find(body.partNames[pi]);
        if (it == cover.end()) continue;
        share[(int)pi] = it->second;
        Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const PolyFace& f : body.faces) if (f.part == (int)pi) for (int v : f.verts) { const Vec3 p = body.verts[(std::size_t)v]; lo = Vec3::Min(lo, p); hi = Vec3::Max(hi, p); }
        const Vec3 e = hi - lo;
        const int ax = e.y >= e.x && e.y >= e.z ? 1 : (e.x >= e.z ? 0 : 2);
        Vec3 a = (lo + hi) * 0.5f, b = a;
        (&a.x)[ax] = (&lo.x)[ax]; (&b.x)[ax] = (&hi.x)[ax];
        if ((a - mid).SqrMagnitude() > (b - mid).SqrMagnitude()) std::swap(a, b);
        // Body parts measure from their lower end, except the hips under a top (measured from the waist down).
        const std::string& pn = body.partNames[pi];
        const bool top = garment == "shirt" || garment == "longsleeve" || garment == "jacket";
        if (pn == "torso" || pn == "neck" || (pn == "hips" && !top)) { if (a.y > b.y) std::swap(a, b); }
        if (pn == "hips" && top) { if (a.y < b.y) std::swap(a, b); }
        ends[(int)pi] = {a, b};
    }
    std::vector<int> faces;
    for (std::size_t f = 0; f < body.faces.size(); ++f) {
        auto it = share.find(body.faces[f].part);
        if (it == share.end()) continue;
        const auto& e = ends[body.faces[f].part];
        Vec3 c{0, 0, 0};
        for (int v : body.faces[f].verts) c = c + body.verts[(std::size_t)v];
        c = c * (1.0f / (float)body.faces[f].verts.size());
        const Vec3 L = e.second - e.first;
        const float t = L.SqrMagnitude() > 1e-12f ? Vec3::Dot(c - e.first, L) / L.SqrMagnitude() : 0.0f;
        const float s = it->second;
        const bool keep = s >= 0 ? t <= s : t >= 1.0f + s;
        if (keep) faces.push_back((int)f);
    }
    if (faces.empty()) { if (why) *why = "The body has none of the parts a " + garment + " covers."; return false; }
    // Smoothed corner normals of the body.
    std::vector<Vec3> nrm(body.verts.size(), Vec3{0, 0, 0});
    for (std::size_t f = 0; f < body.faces.size(); ++f) { const Vec3 n = body.FaceNormal((int)f); for (int v : body.faces[f].verts) nrm[(std::size_t)v] = nrm[(std::size_t)v] + n; }
    for (Vec3& n : nrm) n = n.SqrMagnitude() > 1e-20f ? n.Normalized() : Vec3{0, 1, 0};
    // Smoothed a few times over the corners' neighbours, so in a crease (the crotch, under the arms) the two sides push
    // out the same way instead of into each other.
    std::vector<std::vector<int>> nb(body.verts.size());   // each corner's neighbours along the edges
    for (const PolyFace& f : body.faces)
        for (std::size_t k = 0; k < f.verts.size(); ++k) { nb[(std::size_t)f.verts[k]].push_back(f.verts[(k + 1) % f.verts.size()]); nb[(std::size_t)f.verts[(k + 1) % f.verts.size()]].push_back(f.verts[k]); }
    {
        for (int it = 0; it < 6; ++it) {
            std::vector<Vec3> next(nrm.size());
            for (std::size_t v = 0; v < nrm.size(); ++v) {
                Vec3 sum = nrm[v] * 2.0f;
                for (int q : nb[v]) sum = sum + nrm[(std::size_t)q];
                next[v] = sum.SqrMagnitude() > 1e-20f ? sum.Normalized() : nrm[v];
            }
            nrm.swap(next);
        }
    }
    // Where two bits of skin face each other closely (the inside of the thighs, under the arms), the shell would cross
    // itself: there each corner stands off by at most 0.45 of the gap (found among the body's corners in front of it
    // that face back toward it), shrinking the whole offset in proportion.
    const float reach = 3.0f * (opt.ease + 2.0f * opt.thickness);
    std::unordered_map<long long, std::vector<int>> cells;
    auto cellKey = [&](long long x, long long y, long long z) { return (x * 73856093LL) ^ (y * 19349663LL) ^ (z * 83492791LL); };
    auto cellOf = [&](float v) { return (long long)std::floor(v / reach); };
    for (std::size_t v = 0; v < body.verts.size(); ++v) cells[cellKey(cellOf(body.verts[v].x), cellOf(body.verts[v].y), cellOf(body.verts[v].z))].push_back((int)v);
    // Every entry of `grid` in the 27 cells around p.
    auto forNear = [&](const std::unordered_map<long long, std::vector<int>>& grid, const Vec3& p, const std::function<void(int)>& fn) {
        const long long cx = cellOf(p.x), cy = cellOf(p.y), cz = cellOf(p.z);
        for (long long dx = -1; dx <= 1; ++dx) for (long long dy = -1; dy <= 1; ++dy) for (long long dz = -1; dz <= 1; ++dz) {
            auto it = grid.find(cellKey(cx + dx, cy + dy, cz + dz));
            if (it != grid.end()) for (int q : it->second) fn(q);
        }
    };
    std::vector<float> room(body.verts.size(), 1.0f);
    for (int f : faces)
        for (int v : body.faces[(std::size_t)f].verts) {
            if (room[(std::size_t)v] < 1.0f) continue;
            const Vec3 p = body.verts[(std::size_t)v], n = nrm[(std::size_t)v];
            float gap = 1e30f;
            forNear(cells, p, [&](int q) {
                const Vec3 d = body.verts[(std::size_t)q] - p;
                const float len = d.Magnitude();
                if (len < 1e-6f || len > reach) return;
                if (Vec3::Dot(d, n) > 0.5f * len && Vec3::Dot(nrm[(std::size_t)q], n) < -0.3f) gap = std::min(gap, len);
            });
            if (gap < 1e29f) room[(std::size_t)v] = std::min(1.0f, 0.45f * gap / (opt.ease + 2.0f * opt.thickness));
        }
    // Also along each corner's own push direction: the nearest body face a ray from the corner meets within reach (the
    // ray-triangle test of Moller and Trumbore, 1997), so in a crease (the armpit, the crotch), where the smoothed
    // normals no longer face each other, the two sides still stop short of each other. Then the smaller room spreads to
    // the neighbouring corners (twice), so the shell does not step sharply where it narrows.
    {
        std::unordered_map<long long, std::vector<int>> faceCells;
        for (std::size_t f = 0; f < body.faces.size(); ++f) {
            Vec3 c{0, 0, 0};
            for (int v : body.faces[f].verts) c = c + body.verts[(std::size_t)v];
            c = c * (1.0f / (float)std::max<std::size_t>(1, body.faces[f].verts.size()));
            faceCells[cellKey(cellOf(c.x), cellOf(c.y), cellOf(c.z))].push_back((int)f);
        }
        auto rayHit = [](const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c, float& t) {
            const Vec3 e1 = b - a, e2 = c - a, pv = Vec3::Cross(d, e2);
            const float det = Vec3::Dot(e1, pv);
            if (std::fabs(det) < 1e-12f) return false;
            const float inv = 1.0f / det;
            const Vec3 tv = o - a;
            const float u = Vec3::Dot(tv, pv) * inv;
            if (u < 0 || u > 1) return false;
            const Vec3 qv = Vec3::Cross(tv, e1);
            const float w = Vec3::Dot(d, qv) * inv;
            if (w < 0 || u + w > 1) return false;
            t = Vec3::Dot(e2, qv) * inv;
            return t > 0;
        };
        std::set<int> corners;
        for (int f : faces) for (int v : body.faces[(std::size_t)f].verts) corners.insert(v);
        for (int v : corners) {
            const Vec3 p = body.verts[(std::size_t)v], n = nrm[(std::size_t)v];
            float best = reach;
            forNear(faceCells, p, [&](int f) {
                const std::vector<int>& fv = body.faces[(std::size_t)f].verts;
                if (std::find(fv.begin(), fv.end(), v) != fv.end()) return;
                for (std::size_t k = 1; k + 1 < fv.size(); ++k) {
                    float t = 0;
                    if (rayHit(p, n, body.verts[(std::size_t)fv[0]], body.verts[(std::size_t)fv[k]], body.verts[(std::size_t)fv[k + 1]], t) && t > 1e-5f && t < best) best = t;
                }
            });
            // (at least 0.15 of the offset: the cloth never lies on the skin; what still crosses is joined below)
            if (best < reach) room[(std::size_t)v] = std::min(room[(std::size_t)v], std::clamp(0.45f * best / (opt.ease + 2.0f * opt.thickness), 0.15f, 1.0f));
        }
        for (int it = 0; it < 2; ++it) {
            std::vector<float> next = room;
            for (int v : corners) { float lo = room[(std::size_t)v]; for (int q : nb[(std::size_t)v]) lo = std::min(lo, room[(std::size_t)q]); next[(std::size_t)v] = 0.5f * (room[(std::size_t)v] + lo); }
            room.swap(next);
        }
    }
    // The garment's corners, outer and inner, and its open edges.
    std::map<int, int> outer, inner;
    out = PolyMesh();
    out.partNames = {garment};
    std::vector<int> from;
    auto corner = [&](std::map<int, int>& m, int v, float off) {
        auto it = m.find(v);
        if (it != m.end()) return it->second;
        out.verts.push_back(body.verts[(std::size_t)v] + nrm[(std::size_t)v] * (off * room[(std::size_t)v]));
        from.push_back(v);
        return m[v] = (int)out.verts.size() - 1;
    };
    std::set<std::pair<int, int>> dir;
    for (int f : faces) { const auto& v = body.faces[(std::size_t)f].verts; for (std::size_t k = 0; k < v.size(); ++k) dir.insert({v[k], v[(k + 1) % v.size()]}); }
    std::set<int> rim;
    for (const auto& e : dir) if (!dir.count({e.second, e.first})) { rim.insert(e.first); rim.insert(e.second); }
    const float o = opt.ease + opt.thickness, in = opt.ease;
    for (int f : faces) {
        PolyFace a, b;
        for (int v : body.faces[(std::size_t)f].verts) a.verts.push_back(corner(outer, v, rim.count(v) ? o + opt.thickness : o));   // the hem: a raised band at the edge
        for (auto it = body.faces[(std::size_t)f].verts.rbegin(); it != body.faces[(std::size_t)f].verts.rend(); ++it) b.verts.push_back(corner(inner, *it, in));
        a.part = b.part = 0;
        out.faces.push_back(a);
        out.faces.push_back(b);
    }
    // The rim: outer edge to inner edge, closing the shell.
    for (const auto& e : dir) {
        if (dir.count({e.second, e.first})) continue;
        PolyFace r;
        r.verts = {outer[e.second], outer[e.first], inner[e.first], inner[e.second]};
        r.part = 0;
        out.faces.push_back(r);
    }
    // Where the shell still passes through itself (the crotch of trousers, under the arms of sleeves: two bits of skin
    // close together, each pushed out toward the other), it is joined into one solid by the exact union of lane A
    // (ResolveSelfCrossings): the faces inside are dropped and the crossings cut. Each new corner takes the body
    // corner of the nearest old garment corner (for its skin weights).
    {
        const Mesh tri = out.ToMesh();
        if (!SelfIntersectingTriangles(tri, WeldIds(tri), 50000000LL).empty()) {
            BooleanReport rep;
            const Mesh joined = ResolveSelfCrossings(tri, BooleanOptions(), &rep);
            PolyMesh fixed = rep.ok && !joined.triangles.empty() ? PolyMesh::FromMesh(joined) : PolyMesh();
            if (!fixed.faces.empty() && fixed.Check().Closed()) {   // (kept only when the joined shell is closed)
                fixed.partNames = {garment};
                for (PolyFace& f : fixed.faces) f.part = 0;
                std::unordered_map<long long, std::vector<int>> grid;
                for (std::size_t v = 0; v < out.verts.size(); ++v) grid[cellKey(cellOf(out.verts[v].x), cellOf(out.verts[v].y), cellOf(out.verts[v].z))].push_back((int)v);
                std::vector<int> from2(fixed.verts.size(), from.empty() ? 0 : from[0]);
                for (std::size_t v = 0; v < fixed.verts.size(); ++v) {
                    const Vec3 p = fixed.verts[v];
                    float best = 1e30f;
                    forNear(grid, p, [&](int q) { const float d = (out.verts[(std::size_t)q] - p).SqrMagnitude(); if (d < best) { best = d; from2[v] = from[(std::size_t)q]; } });
                }
                out = std::move(fixed);
                from = std::move(from2);
            }
        }
    }
    if (fromCorner) *fromCorner = from;
    return true;
}

} // namespace okay::modeling::morph
