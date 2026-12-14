// AutomationModelCurves.cpp: curves as commands (model.curve.*), the surfaces model.shape makes from curves (loft, sweep,
// revolve, patch, skin) and constraints kept true over a model's parts (model.constrain). Part of the modeling commands
// (model.*); the shared helpers are in AutomationModelKit.hpp.
//
// A curve is an object of its own: its definition (kind, points, rounded corners ...) rides on the object
// (GameObject::modelCurve) and its mesh is a thin tube drawn along it, so it shows in the scene, can be edited later, and
// a loft or sweep can name it. The geometry is the engine's (okay/Modeling/Curve.hpp, Constraints.hpp); this file only
// reads and writes JSON. Our own code and names.
#include "AutomationModelKit.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Math/Bounds.hpp"
#include "okay/Modeling/Constraints.hpp"
#include "okay/Scene/Transform.hpp"

#include <set>

namespace oked::automation {

namespace {

constexpr float kPi = 3.14159265358979f;

bool ReadPointRows(const Value* v, int width, std::vector<Vec3>& out, const char* what, std::string& why) {
    out.clear();
    if (!v || !v->IsArray() || v->array.empty() || v->array.size() > 1024) { why = std::string("'") + what + "' is a list of 1 to 1024 points."; return false; }
    for (const Value& row : v->array) {
        double n[3] = {0, 0, 0};
        if (!row.IsArray() || (int)row.array.size() != width) { why = std::string("'") + what + "' points are each " + (width == 2 ? "[a, b]." : "[x, y, z]."); return false; }
        for (int k = 0; k < width; ++k)
            if (!FiniteNumber(&row.array[(std::size_t)k], n[k]) || std::fabs(n[k]) > 10000) { why = std::string("'") + what + "' has a point that is not a number from -10000 to 10000."; return false; }
        out.push_back(Vec3{(float)n[0], (float)n[1], (float)n[2]});
    }
    return true;
}
bool Flag(const Value& o, const char* key, bool def) { const Value* v = o.Get(key); return v && v->IsBool() ? v->boolean : def; }
bool Number(const Value& o, const char* key, double lo, double hi, double def, double& out, std::string& why) {
    out = def;
    const Value* v = o.Get(key);
    if (!v || v->IsNull()) return true;
    if (!FiniteNumber(v, out) || out < lo || out > hi) {
        char b[160];
        std::snprintf(b, sizeof b, "'%s' is a number from %g to %g.", key, lo, hi);
        why = b;
        return false;
    }
    return true;
}
int Axis(const std::string& w) { return w == "x" ? 0 : w == "y" ? 1 : w == "z" ? 2 : -1; }

const char* kCurveKinds = "through (a smooth curve through the points), polyline (straight runs; corners can be rounded), arc (an exact circle arc), conic (an exact ellipse, parabola or hyperbola arc)";

} // namespace

namespace modelcmd {

bool CurvePoints(const Value& spec, std::vector<Vec3>& pts, bool& closed, std::string& why) {
    if (!spec.IsObject()) { why = "A curve is an object such as {\"kind\": \"through\", \"points\": [[0,0,0], [1,1,0], [2,0,0]]}."; return false; }
    const Value* k = spec.Get("kind");
    const std::string kind = k && k->IsString() ? k->string : std::string("through");
    closed = Flag(spec, "closed", false);
    double samples = 0;
    if (kind == "through" || kind == "polyline") {
        std::vector<Vec3> p;
        if (!ReadPointRows(spec.Get("points"), 3, p, "points", why)) return false;
        if (p.size() < 2) { why = "A curve needs at least two points."; return false; }
        if (kind == "polyline") {
            if (const Value* f = spec.Get("fillets")) {
                if (!f->IsArray()) { why = "'fillets' is a list of {corner, radius, segments}."; return false; }
                // Highest corner first, so the corner numbers of the others stay as given.
                std::vector<std::pair<int, std::pair<float, int>>> list;
                for (const Value& one : f->array) {
                    double c = 0, r = 0, s = 0;
                    if (!one.IsObject() || !FiniteNumber(one.Get("corner"), c) || c != std::floor(c) || !Number(one, "radius", 1e-6, 10000, 0.1, r, why) || !Number(one, "segments", 1, 64, 6, s, why)) {
                        if (why.empty()) why = "Each fillet is {corner (a point number from 0), radius, segments}.";
                        return false;
                    }
                    list.push_back({(int)c, {(float)r, (int)s}});
                }
                std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                for (const auto& one : list) {
                    std::string err;
                    if (!om::FilletCorner(p, one.first, one.second.first, one.second.second, closed, nullptr, &err)) { why = "Corner " + std::to_string(one.first) + ": " + err; return false; }
                }
            }
            pts = std::move(p);
        } else {
            double tension = 0.5;
            if (!Number(spec, "tension", 0, 1, 0.5, tension, why) || !Number(spec, "samples", 1, 64, 8, samples, why)) return false;
            pts = om::SampleCurve(om::CurveThrough(p, closed, (float)tension), (int)samples);
            closed = closed && p.size() >= 3;
        }
    } else if (kind == "arc") {
        Vec3 centre{0, 0, 0};
        if (const Value* c = spec.Get("centre")) if (!ReadVec3(c, centre)) { why = "'centre' is [x, y, z]."; return false; }
        double r = 1, from = 0, to = 360;
        if (!Number(spec, "radius", 1e-6, 10000, 1, r, why) || !Number(spec, "from", -3600, 3600, 0, from, why) || !Number(spec, "to", -3600, 3600, 360, to, why) ||
            !Number(spec, "samples", 3, 1024, 32, samples, why))
            return false;
        const Value* pl = spec.Get("plane");
        const std::string plane = pl && pl->IsString() ? pl->string : std::string("xz");
        Vec3 x{1, 0, 0}, y{0, 0, 1};
        if (plane == "xy") y = Vec3{0, 1, 0};
        else if (plane == "yz") { x = Vec3{0, 1, 0}; y = Vec3{0, 0, 1}; }
        else if (plane != "xz") { why = "'plane' is xz (flat on the ground), xy (upright, facing +z) or yz (upright, facing +x)."; return false; }
        const om::RationalCurve arc = om::ArcCurve(centre, (float)r, (float)from, (float)to, x, y);
        if (!arc.Valid()) { why = "That arc has no length ('from' and 'to' are the same)."; return false; }
        pts = om::SampleRational(arc, (int)samples);
        closed = arc.closed;
    } else if (kind == "conic") {
        std::vector<Vec3> p;
        if (!ReadPointRows(spec.Get("points"), 3, p, "points", why)) return false;
        if (p.size() != 3) { why = "A conic's 'points' are its start, the corner it bends toward, and its end."; return false; }
        double w = 0.7071, s = 24;
        if (!Number(spec, "weight", 1e-4, 1e4, 0.70710678, w, why) || !Number(spec, "samples", 2, 1024, 24, s, why)) return false;
        pts = om::SampleRational(om::ConicCurve(p[0], p[1], p[2], (float)w), (int)s);
        closed = false;
    } else {
        why = std::string("'kind' is one of: ") + kCurveKinds + ".";
        return false;
    }
    // Edits on the finished points: moved sideways, mirrored.
    double off = 0;
    if (!Number(spec, "offset", -10000, 10000, 0, off, why)) return false;
    if (off != 0) {
        Vec3 n{0, 1, 0};
        if (const Value* nv = spec.Get("normal")) if (!ReadVec3(nv, n) || n.SqrMagnitude() < 1e-12f) { why = "'normal' is [x, y, z], not all 0."; return false; }
        pts = om::OffsetPoints(pts, (float)off, n, closed);
    }
    if (const Value* m = spec.Get("mirror")) {
        const int ax = m->IsString() ? Axis(m->string) : -1;
        if (ax < 0) { why = "'mirror' is x, y or z (across the plane through 0)."; return false; }
        pts = om::MirrorPoints(pts, ax, 0.0f);
    }
    if (pts.size() < 2) { why = "The curve has fewer than two points."; return false; }
    return true;
}

/// A curve given as points ([[x,y,z], ...]), a curve object's name (through `look`) or a curve definition ({kind, ...}).
bool AnyCurve(const Value& v, const CurveLookup& look, std::vector<Vec3>& pts, bool& closed, std::string& why, const char* what) {
    if (v.IsArray()) {
        closed = false;
        if (!ReadPointRows(&v, 3, pts, what, why)) return false;
        return true;
    }
    if (v.IsString()) {
        Value spec;
        if (!look) { why = std::string("'") + what + "' names the curve object '" + v.string + "', but curve objects can only be named in model.shape (give the points or a curve definition here)."; return false; }
        if (!look(v.string, spec, why)) return false;
        if (!CurvePoints(spec, pts, closed, why)) { why = v.string + ": " + why; return false; }
        return true;
    }
    if (v.IsObject()) return CurvePoints(v, pts, closed, why);
    why = std::string("'") + what + "' is a list of points, a curve object's name or a curve definition ({kind, points ...}).";
    return false;
}

bool IsCurveShape(const std::string& kind) { return kind == "loft" || kind == "sweep" || kind == "revolve" || kind == "patch" || kind == "skin"; }

Result CurveShape(const std::string& kind, const Value& p, const CurveLookup& look, Mesh& out) {
    std::string why;
    om::SurfaceOptions opt;
    opt.caps = Flag(p, "caps", true);
    Mesh m;
    if (kind == "loft") {
        const Value* secs = p.Get("sections");
        if (!secs || !secs->IsArray() || secs->array.size() < 2 || secs->array.size() > 256) return Bad("'sections' is a list of 2 to 256 sections, each a list of points, a curve object's name or a curve definition.");
        std::vector<std::vector<Vec3>> rows;
        bool allClosed = true;
        for (std::size_t i = 0; i < secs->array.size(); ++i) {
            std::vector<Vec3> pts;
            bool closed = false;
            const std::string what = "sections[" + std::to_string(i) + "]";
            if (!AnyCurve(secs->array[i], look, pts, closed, why, what.c_str())) return Bad(why);
            allClosed = allClosed && (closed || secs->array[i].IsArray());
            rows.push_back(std::move(pts));
        }
        double match = 0, between = 0;
        if (!Number(p, "match", 0, 512, 0, match, why) || !Number(p, "between", 0, 32, 0, between, why)) return Bad(why);
        const bool closedSections = Flag(p, "closed", allClosed);
        m = om::Loft(rows, closedSections, Flag(p, "loop", false), (int)match, (int)between, opt);
    } else if (kind == "sweep") {
        const Value* path = p.Get("path");
        if (!path) return Bad("A sweep needs a 'path': a list of points, a curve object's name or a curve definition.");
        std::vector<Vec3> line;
        bool closedPath = false;
        if (!AnyCurve(*path, look, line, closedPath, why, "path")) return Bad(why);
        if (path->IsArray() && line.size() >= 3) line = om::SampleCurve(om::CurveThrough(line, Flag(p, "loop", false), Flag(p, "straight", false) ? 0.0f : 0.5f), Flag(p, "straight", false) ? 1 : 8);
        if (path->IsArray()) closedPath = Flag(p, "loop", false) && line.size() >= 3;
        std::vector<okay::Vec2> prof;
        bool closedProfile = Flag(p, "closed_profile", true);
        if (const Value* pr = p.Get("profile")) {
            std::vector<Vec3> q;
            if (!ReadPointRows(pr, 2, q, "profile", why)) return Bad(why);
            if (q.size() < 2) return Bad("'profile' needs at least two points [across, up].");
            for (const Vec3& v : q) prof.push_back(okay::Vec2{v.x, v.y});
        } else {
            double r = 0.1, sides = 12;
            if (!Number(p, "radius", 0.001, 10000, 0.1, r, why) || !Number(p, "sides", 3, 128, 12, sides, why)) return Bad(why);
            for (int k = 0; k < (int)sides; ++k) { const float a = 2 * kPi * (float)k / (float)(int)sides; prof.push_back(okay::Vec2{(float)r * std::cos(a), (float)r * std::sin(a)}); }
            closedProfile = true;
        }
        double twist = 0;
        if (!Number(p, "twist", -36000, 36000, 0, twist, why)) return Bad(why);
        std::vector<float> scales;
        if (const Value* sc = p.Get("scales")) {
            if (!sc->IsArray() || sc->array.empty() || sc->array.size() > 64) return Bad("'scales' is a list of 1 to 64 size factors spread from the start to the end, such as [1, 0.5].");
            for (const Value& x : sc->array) { double f = 0; if (!FiniteNumber(&x, f) || f < 0 || f > 1000) return Bad("Each of 'scales' is a factor from 0 to 1000."); scales.push_back((float)f); }
        }
        m = om::SweepAlong(line, closedPath, prof, closedProfile, (float)twist, scales, opt);
    } else if (kind == "revolve") {
        std::vector<Vec3> q;
        if (!ReadPointRows(p.Get("points"), 2, q, "points", why)) return Bad(why);
        if (q.size() < 2) return Bad("'points' needs at least two points [distance from the middle, height].");
        std::vector<okay::Vec2> prof;
        for (const Vec3& v : q) { if (v.x < 0) return Bad("A revolve point is [distance from the middle, height]; the distance cannot be below 0."); prof.push_back(okay::Vec2{v.x, v.y}); }
        double from = 0, to = 360, sides = 24;
        if (!Number(p, "from", -3600, 3600, 0, from, why) || !Number(p, "to", -3600, 3600, 360, to, why) || !Number(p, "sides", 3, 256, 24, sides, why)) return Bad(why);
        m = om::Revolve(prof, Flag(p, "closed", false), (int)sides, (float)from, (float)to, opt);
    } else if (kind == "patch") {
        std::vector<Vec3> c[4];
        const char* names[4] = {"bottom", "top", "left", "right"};
        for (int i = 0; i < 4; ++i) {
            const Value* v = p.Get(names[i]);
            if (!v) return Bad("A patch needs four curves: 'bottom' and 'top' (running the same way) and 'left' and 'right' (running from the bottom to the top).");
            bool closed = false;
            if (!AnyCurve(*v, look, c[i], closed, why, names[i])) return Bad(why);
        }
        double nu = 12, nv = 12;
        if (!Number(p, "nu", 1, 256, 12, nu, why) || !Number(p, "nv", 1, 256, 12, nv, why)) return Bad(why);
        m = om::CoonsPatch(c[0], c[1], c[2], c[3], (int)nu, (int)nv, Flag(p, "both_sides", false), &why, opt);
        if (m.triangles.empty()) return Bad(why.empty() ? "The patch could not be made." : why);
    } else if (kind == "skin") {
        om::StickSkeleton s;
        const Value* j = p.Get("joints");
        if (!j || !j->IsArray() || j->array.size() < 2 || j->array.size() > 512) return Bad("'joints' is a list of 2 to 512 joints, each [x, y, z, radius].");
        for (const Value& row : j->array) {
            double n[4];
            if (!row.IsArray() || row.array.size() != 4) return Bad("Each joint is [x, y, z, radius].");
            for (int k = 0; k < 4; ++k) if (!FiniteNumber(&row.array[(std::size_t)k], n[k]) || std::fabs(n[k]) > 10000) return Bad("Each joint is [x, y, z, radius], numbers from -10000 to 10000.");
            s.joints.push_back(Vec3{(float)n[0], (float)n[1], (float)n[2]});
            s.radii.push_back((float)n[3]);
        }
        std::vector<std::pair<int, int>> bones;
        if (!ReadEdges(p.Get("bones"), bones, why)) return Bad("'bones' is a list of [joint, joint] pairs (joints count from 0).");
        s.bones = std::move(bones);
        if (const Value* nm = p.Get("names")) {
            if (!nm->IsArray()) return Bad("'names' is a list of part names, one per joint (\"\" for none).");
            for (const Value& x : nm->array) s.names.push_back(x.IsString() ? x.string : std::string());
        }
        double sides = 12, per = 4;
        if (!Number(p, "sides", 3, 64, 12, sides, why) || !Number(p, "per_bone", 1, 64, 4, per, why)) return Bad(why);
        m = om::SkinSticks(s, (int)sides, (int)per, &why, opt);
        if (m.triangles.empty()) return Bad(why.empty() ? "The skeleton could not be skinned." : why);
    } else return Bad("Not a surface from curves: " + kind + ".");
    if (m.triangles.empty()) return Result::Fail(code::Failed, "Those curves did not make a surface (check that sections have points, a path has length and a profile has area).");
    out = std::move(m);
    return Result::Ok();
}

} // namespace modelcmd

namespace {

// ---- Curve objects ------------------------------------------------------------------------------------------------------

/// The spec of a curve object, or false with `why`.
bool StoredCurve(GameObject* g, Value& spec, std::string& why) {
    if (!g || g->modelCurve.empty()) { why = (g ? g->name : std::string("That object")) + " is not a curve (model.curve.make makes one)."; return false; }
    if (!okay::json::Parse(g->modelCurve, spec, &why) || !spec.IsObject()) { why = g->name + "'s curve could not be read: " + why; return false; }
    return true;
}
modelcmd::CurveLookup LookupIn(EditorState& ed) {
    return [&ed](const std::string& name, Value& spec, std::string& why) {
        Error e;
        GameObject* g = okay::automation::FindObject(ed.scene(), name, e);
        if (!g) { why = e.message; return false; }
        return StoredCurve(g, spec, why);
    };
}
float Length(const std::vector<Vec3>& p, bool closed) {
    float l = 0;
    for (std::size_t i = 1; i < p.size(); ++i) l += (p[i] - p[i - 1]).Magnitude();
    if (closed && p.size() > 2) l += (p.front() - p.back()).Magnitude();
    return l;
}
/// The thin tube a curve object shows as.
Mesh CurveTube(const std::vector<Vec3>& pts, bool closed, float thickness) {
    std::vector<okay::Vec2> ring;
    for (int k = 0; k < 6; ++k) { const float a = 2 * kPi * (float)k / 6; ring.push_back(okay::Vec2{thickness * std::cos(a), thickness * std::sin(a)}); }
    Mesh m = om::SweepAlong(pts, closed, ring, true);
    return m;
}
float Thickness(const Value& spec, const std::vector<Vec3>& pts) {
    double t = 0;
    if (const Value* v = spec.Get("thickness")) if (FiniteNumber(v, t) && t > 0) return (float)t;
    okay::Bounds b;
    for (const Vec3& p : pts) b.Encapsulate(p);
    const Vec3 s = b.Size();
    return std::max(0.002f, 0.01f * std::max({s.x, s.y, s.z}));
}
Value CurveAnswer(GameObject* g, const Value& spec, const std::vector<Vec3>& pts, bool closed) {
    okay::Bounds b;
    for (const Vec3& p : pts) b.Encapsulate(p);
    const Value* k = spec.Get("kind");
    Value o = okay::automation::ObjectSummary(*g);
    return o.Set("kind", Value::Str(k && k->IsString() ? k->string : "through")).Set("samples", Value::Num((double)pts.size()))
        .Set("closed", Value::Boolean(closed)).Set("length", R3(Length(pts, closed))).Set("boxMin", V3(b.Min())).Set("boxMax", V3(b.Max()));
}
/// Read, check and draw a curve definition onto `g` (its spec stored, its tube made).
Result ApplyCurve(GameObject* g, okay::MeshRenderer* mr, const Value& spec) {
    std::vector<Vec3> pts;
    bool closed = false;
    std::string why;
    if (!modelcmd::CurvePoints(spec, pts, closed, why)) return Bad(why);
    Mesh tube = CurveTube(pts, closed, Thickness(spec, pts));
    if (tube.triangles.empty()) return Result::Fail(code::Failed, "The curve has no length to draw.");
    tube.SetWholePart("curve");
    mr->mesh = std::move(tube);
    g->modelCurve = okay::json::Write(spec);
    MeshChanged(mr, g);
    return Result::Ok(CurveAnswer(g, spec, pts, closed));
}

const char* kCurveFieldsAbout =
    "kind: through (default), polyline, arc or conic. points: [[x,y,z], ...] (through, polyline; conic: start, bend corner, end). "
    "closed: a loop. tension: 0..1 (through, 0.5). samples: per span (through, 8) or in all (arc 32, conic 24). "
    "arc: centre [x,y,z], radius, from and to in degrees, plane xz|xy|yz. conic: weight (under 1 an ellipse, 1 a parabola, over 1 a hyperbola; 0.7071 with a square corner is a circle quarter). "
    "fillets: [{corner, radius, segments}] (polyline: round those corners with exact arcs; a radius that does not fit is cut down). "
    "offset: move the whole curve sideways by this much (left of the way it runs, seen from 'normal', default [0,1,0] = from above). mirror: x|y|z. thickness: of the tube it is drawn as.";

// ---- model.constrain ------------------------------------------------------------------------------------------------------

namespace cn = okay::modeling::constraints;

/// A part of a model for the solver: a mesh object at or under the root, named by its faces' one part (a recipe's part id,
/// "leg/2") or else by its own name, with its box in the root's space.
struct PartObject { GameObject* go; std::string id; Vec3 lo, hi; };
void Collect(GameObject* g, GameObject* root, std::vector<PartObject>& out) {
    if (!g || g->IsDestroyed()) return;
    if (auto* mr = g->GetComponent<okay::MeshRenderer>())
        if (!mr->mesh.vertices.empty() && g->transform && root->transform) {
            const Mesh& m = mr->mesh;
            std::string id = g->name;
            if (m.HasParts() && m.TriangleCount() > 0) {
                const std::string first = m.PartNameOf(0);
                bool one = !first.empty();
                for (int t = 1; one && t < m.TriangleCount(); ++t) one = m.PartNameOf(t) == first;
                if (one) id = first;
            }
            Vec3 lo, hi;
            m.Bounds(lo, hi);
            okay::Bounds b;
            for (int k = 0; k < 8; ++k)
                b.Encapsulate(root->transform->InverseTransformPoint(g->transform->TransformPoint(Vec3{(k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z})));
            out.push_back({g, id, b.Min(), b.Max()});
        }
    if (g->transform) for (auto* ch : g->transform->Children()) if (ch) Collect(ch->gameObject, root, out);
}
bool ReadNames(const Value* v, std::set<std::string>& out, std::string& why, const char* what) {
    if (!v) return true;
    if (!v->IsArray()) { why = std::string("'") + what + "' is a list of part names."; return false; }
    for (const Value& x : v->array) if (x.IsString()) out.insert(x.string);
    return true;
}
Value StoredConstraints(GameObject* root) {
    Value list;
    std::string why;
    if (root->modelConstraints.empty() || !okay::json::Parse(root->modelConstraints, list, &why) || !list.IsArray()) return Value::Arr();
    return list;
}

/// Solve the root's constraints over its parts and move them (and resize the ones listed in `resize`).
Result SolveOn(GameObject* root, const Value& list, const std::set<std::string>& fixed, const std::set<std::string>& resize, bool apply) {
    std::vector<cn::Constraint> cs;
    std::string why;
    int where = -1;
    if (!cn::Read(list, cs, why, &where)) return Bad("constraints" + (where >= 0 ? "[" + std::to_string(where) + "]" : std::string()) + ": " + why);
    std::vector<PartObject> parts;
    Collect(root, root, parts);
    if (parts.empty()) return Result::Fail(code::NotFound, root->name + " has no parts with a model to place.");
    std::vector<cn::Item> items;
    for (const PartObject& p : parts) {
        cn::Item it;
        it.id = p.id; it.lo = p.lo; it.hi = p.hi;
        it.fixed = fixed.count(p.id) > 0 || p.go == root;   // the root itself is where the model stands
        it.resizable = resize.count(p.id) > 0;
        items.push_back(it);
    }
    const cn::Report rep = cn::Solve(items, cs);
    Value out = rep.Json();
    if (!rep.error.empty()) return Result::Fail(code::InvalidParams, rep.error + " (parts are named by their part id or object name; model.part.list lists them)", out);
    if (!rep.ok) return Result::Fail(code::Refused, "The constraints cannot all be met together; nothing was moved. " + rep.unmet.front().text, out);
    if (apply)
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const cn::Placement& pl = rep.placed[i];
            GameObject* g = parts[i].go;
            if (items[i].fixed) continue;
            if (items[i].resizable) g->transform->localScale = Vec3{g->transform->localScale.x * pl.scale.x, g->transform->localScale.y * pl.scale.y, g->transform->localScale.z * pl.scale.z};
            // Where its box's middle must go, in the root's space; then move the object so its (new) box middle is there.
            std::vector<PartObject> now;
            Collect(g, root, now);
            const Vec3 want = (pl.lo + pl.hi) * 0.5f, have = now.empty() ? want : (now.front().lo + now.front().hi) * 0.5f;
            const Vec3 worldShift = root->transform->TransformPoint(want) - root->transform->TransformPoint(have);
            g->transform->SetPosition(g->transform->Position() + worldShift);
        }
    out.Set("parts", Value::Num((double)parts.size())).Set("constraints", Value::Num((double)cs.size()));
    return Result::Ok(std::move(out));
}

} // namespace

void modelkit::AddModelCurveCommands(ModelCommandAdder& r) {
    r.Add(EditorCommand("model.constrain", "Constraints kept over a model's parts: add some (they are solved at once and the parts are moved as little as they allow), list them, remove one, or solve again after an edit. Kinds: distance, gap, on_top, centred, symmetric, aligned, equal, ratio, height (above the floor), range (a real-world size or place). A set that cannot all be met is refused with each one that is off and by how much; nothing moves then. Parts are named by their part id (a recipe's \"leg/2\") or their object name. A recipe can carry the same list as its \"constraints\", solved every time it is built.",
              {kObject, ArgChoice("action", {"add", "list", "remove", "solve", "clear"}, "What to do.", "solve"),
               Arg("constraints", ParamType::Array, "add: [{kind, a, b, axis (x|y|z), value, min, max, side (min|max|centre), measure (width|height|depth|x|y|z|bottom|top), label}]."),
               Arg("index", ParamType::Integer, "remove: the constraint's number (from 0, as list shows)."),
               Arg("fixed", ParamType::Array, "Parts that must not move (by part id or name)."),
               Arg("resize", ParamType::Array, "Parts that may be resized (per axis, about their middle) to meet a ratio, equal or range of size.")},
              "{ok, worst, freeDirections, moved: [{id, move, scale}], unmet: [{index, kind, a, b, off, text}], parts, constraints} or {constraints: [...]}", flag::Undoable,
              [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
                  if (!g) return Fail(e);
                  GameObject* root = g;   // the model's root: the object with a recipe above, else the object itself
                  for (GameObject* x = g; x; x = x->transform && x->transform->Parent() ? x->transform->Parent()->gameObject : nullptr)
                      if (!x->modelRecipe.empty() || !x->modelConstraints.empty()) { root = x; break; }
                  const std::string action = c.Str("action", "solve");
                  Value list = StoredConstraints(root);
                  std::set<std::string> fixed, resize;
                  std::string why;
                  if (!ReadNames(c.Get("fixed"), fixed, why, "fixed") || !ReadNames(c.Get("resize"), resize, why, "resize")) return Bad(why);
                  if (action == "list") return Result::Ok(Value::Obj().Set("object", Value::Str(root->Path())).Set("constraints", list));
                  if (action == "clear") { root->modelConstraints.clear(); return Result::Ok(Value::Obj().Set("object", Value::Str(root->Path())).Set("constraints", Value::Arr())); }
                  if (action == "remove") {
                      double i = -1;
                      if (!FiniteNumber(c.Get("index"), i) || i != std::floor(i) || i < 0 || i >= (double)list.array.size()) return Bad("'index' is 0 to " + std::to_string((int)list.array.size() - 1) + " (model.constrain list).");
                      list.array.erase(list.array.begin() + (std::ptrdiff_t)i);
                      root->modelConstraints = list.array.empty() ? std::string() : okay::json::Write(list);
                      return Result::Ok(Value::Obj().Set("object", Value::Str(root->Path())).Set("constraints", list));
                  }
                  if (action == "add") {
                      const Value* add = c.Get("constraints");
                      if (!add || !add->IsArray() || add->array.empty()) return Bad("'constraints' is a list of constraints to add, such as [{\"kind\": \"on_top\", \"a\": \"lamp\", \"b\": \"table\"}].");
                      for (const Value& x : add->array) list.Push(x);
                  }
                  if (list.array.empty()) return Bad(root->name + " has no constraints yet (action add).");
                  const Result solved = SolveOn(root, list, fixed, resize, true);
                  if (!solved.ok) return solved;
                  root->modelConstraints = okay::json::Write(list);
                  Value out = solved.data;
                  out.Set("object", Value::Str(root->Path()));
                  return Result::Ok(std::move(out));
              }, {code::InvalidParams, code::NotFound, code::Refused}));

    const std::string makeAbout = std::string("Make a curve object: a smooth curve through points, straight runs with rounded corners, an exact arc or an exact conic. "
                                              "It shows as a thin tube, keeps its definition (model.curve.edit changes it later), and model.shape's loft, sweep and patch can use it by name. ") + kCurveFieldsAbout;
    r.Add(EditorCommand("model.curve.make", makeAbout.c_str(),
              {ArgChoice("kind", {"through", "polyline", "arc", "conic"}, "What kind of curve.", "through"),
               Arg("points", ParamType::Array, "through, polyline: [[x, y, z], ...]; conic: start, bend corner, end."),
               Arg("closed", ParamType::Boolean, "A loop: the end joins the start."),
               Arg("tension", ParamType::Number, "through: 0 (straight runs) to 1. Default 0.5."),
               Arg("samples", ParamType::Integer, "Points drawn per span (through, 8) or in all (arc 32, conic 24)."),
               Arg("centre", ParamType::Vec3, "arc: its centre."), Arg("radius", ParamType::Number, "arc: its radius."),
               Arg("from", ParamType::Number, "arc: start angle in degrees (0 = +x)."), Arg("to", ParamType::Number, "arc: end angle in degrees (360 = a full circle)."),
               ArgChoice("plane", {"xz", "xy", "yz"}, "arc: the plane it lies in (xz = flat on the ground).", "xz"),
               Arg("weight", ParamType::Number, "conic: how hard it bends toward the corner."),
               Arg("fillets", ParamType::Array, "polyline: [{corner, radius, segments}] corners rounded with exact arcs."),
               Arg("offset", ParamType::Number, "Move the whole curve sideways by this much."), Arg("normal", ParamType::Vec3, "offset: seen from this direction (default up)."),
               ArgChoice("mirror", {"x", "y", "z"}, "Mirror it across the plane through 0.", "x"),
               Arg("thickness", ParamType::Number, "The drawn tube's radius (default 1% of the curve's size)."),
               Arg("name", ParamType::String, "The object's name (default Curve)."), Arg("parent", ParamType::String, "Put it under this object."),
               Arg("position", ParamType::Vec3, "Its local position (default 0,0,0: the points are where they are).")},
              "{id, name, path, components, kind, samples, closed, length, boxMin, boxMax}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Value spec = Value::Obj();
                  for (const char* k : {"kind", "points", "closed", "tension", "samples", "centre", "radius", "from", "to", "plane", "weight", "fillets", "offset", "normal", "mirror", "thickness"})
                      if (const Value* v = c.Get(k)) spec.Set(k, *v);
                  std::vector<Vec3> pts;
                  bool closed = false;
                  std::string why;
                  if (!modelcmd::CurvePoints(spec, pts, closed, why)) return Bad(why);
                  GameObject* go = nullptr;
                  Mesh tube = CurveTube(pts, closed, Thickness(spec, pts));
                  if (tube.triangles.empty()) return Result::Fail(code::Failed, "The curve has no length to draw.");
                  const Result made = PlaceMadeObject(c, ed, std::move(tube), "Curve", &go);
                  if (!made.ok) return made;
                  if (!c.Has("position") && go->transform) go->transform->localPosition = Vec3{0, 0, 0};   // the points are where they are
                  return ApplyCurve(go, go->GetComponent<okay::MeshRenderer>(), spec);
              }, {code::InvalidParams, code::NotFound, code::Failed}));

    r.Add(EditorCommand("model.curve.edit", "Change a curve object: lay new fields over its definition ('set', as in model.curve.make; null removes one), move, add or remove a point, round a corner, offset or mirror it. The tube is redrawn; surfaces made from it earlier are not changed (make them again).",
              {kObject, Arg("set", ParamType::Object, "Fields to lay over the definition, such as {\"tension\": 0.2} or {\"kind\": \"polyline\"}."),
               Arg("move", ParamType::Object, "{point (from 0), to: [x,y,z]} or {point, by: [x,y,z]}."),
               Arg("insert", ParamType::Object, "{after (a point number, -1 = before the first), at: [x,y,z]}."),
               Arg("remove", ParamType::Integer, "Remove this point (from 0)."),
               Arg("fillet", ParamType::Object, "{corner, radius, segments}: round this corner (the curve becomes a polyline: straight runs between the points)."),
               Arg("offset", ParamType::Number, "Move every point sideways by this much (the points themselves change)."),
               ArgChoice("mirror", {"x", "y", "z"}, "Mirror every point across the plane through 0 (the points themselves change).", "x")},
              "{id, name, path, components, kind, samples, closed, length, boxMin, boxMax}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  Value spec;
                  std::string why;
                  if (!StoredCurve(g, spec, why)) return Result::Fail(code::NotFound, why);
                  if (const Value* s = c.Get("set")) {
                      if (!s->IsObject()) return Bad("'set' is an object of fields.");
                      for (const auto& kv : s->object) {
                          if (kv.second.IsNull()) spec.object.erase(std::remove_if(spec.object.begin(), spec.object.end(), [&](const auto& e) { return e.first == kv.first; }), spec.object.end());
                          else spec.Set(kv.first, kv.second);
                      }
                  }
                  auto points = [&]() -> Value* { Value* p = const_cast<Value*>(spec.Get("points")); return p && p->IsArray() ? p : nullptr; };
                  auto needPoints = [&](const char* what) { return std::string("Only a curve with points (through, polyline, conic) can ") + what + "."; };
                  if (const Value* mv = c.Get("move")) {
                      Value* p = points();
                      if (!p) return Bad(needPoints("move a point"));
                      double i = -1;
                      if (!mv->IsObject() || !FiniteNumber(mv->Get("point"), i) || i != std::floor(i) || i < 0 || i >= (double)p->array.size()) return Bad("'move' is {point (0 to " + std::to_string((int)p->array.size() - 1) + "), to or by: [x,y,z]}.");
                      Vec3 at;
                      Value& row = p->array[(std::size_t)i];
                      Vec3 old{(float)row.array[0].number, (float)row.array[1].number, (float)row.array[2].number};
                      if (ReadVec3(mv->Get("to"), at)) old = at;
                      else if (ReadVec3(mv->Get("by"), at)) old += at;
                      else return Bad("'move' needs 'to' or 'by' as [x, y, z].");
                      row = V3(old);
                  }
                  if (const Value* in = c.Get("insert")) {
                      Value* p = points();
                      if (!p) return Bad(needPoints("take a new point"));
                      double after = 0;
                      Vec3 at;
                      if (!in->IsObject() || !FiniteNumber(in->Get("after"), after) || after != std::floor(after) || after < -1 || after >= (double)p->array.size() || !ReadVec3(in->Get("at"), at))
                          return Bad("'insert' is {after (-1 to " + std::to_string((int)p->array.size() - 1) + "), at: [x,y,z]}.");
                      p->array.insert(p->array.begin() + (std::ptrdiff_t)(after + 1), V3(at));
                  }
                  if (const Value* rm = c.Get("remove")) {
                      Value* p = points();
                      if (!p) return Bad(needPoints("lose a point"));
                      double i = -1;
                      if (!FiniteNumber(rm, i) || i != std::floor(i) || i < 0 || i >= (double)p->array.size()) return Bad("'remove' is a point number from 0.");
                      if (p->array.size() <= 2) return Bad("A curve keeps at least two points.");
                      p->array.erase(p->array.begin() + (std::ptrdiff_t)i);
                  }
                  if (const Value* f = c.Get("fillet")) {
                      if (!points()) return Bad(needPoints("have a corner rounded"));
                      if (!f->IsObject()) return Bad("'fillet' is {corner, radius, segments}.");
                      spec.Set("kind", Value::Str("polyline"));
                      Value list = spec.Get("fillets") && spec.Get("fillets")->IsArray() ? *spec.Get("fillets") : Value::Arr();
                      list.Push(*f);
                      spec.Set("fillets", std::move(list));
                  }
                  double off = 0;
                  if (c.Has("offset") || c.Has("mirror")) {
                      Value* p = points();
                      if (!p) return Bad(needPoints("be offset or mirrored"));
                      std::vector<Vec3> pts;
                      if (!ReadPointRows(p, 3, pts, "points", why)) return Bad(why);
                      if (c.Has("offset")) {
                          if (!FiniteNumber(c.Get("offset"), off)) return Bad("'offset' is a number.");
                          Vec3 n{0, 1, 0};
                          if (const Value* nv = spec.Get("normal")) ReadVec3(nv, n);
                          pts = om::OffsetPoints(pts, (float)off, n, Flag(spec, "closed", false));
                      }
                      if (c.Has("mirror")) pts = om::MirrorPoints(pts, Axis(c.Str("mirror")), 0.0f);
                      Value rows = Value::Arr();
                      for (const Vec3& v : pts) rows.Push(V3(v));
                      spec.Set("points", std::move(rows));
                  }
                  return ApplyCurve(g, mr, spec);
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.curve.list", "The curve objects in the scene (name, kind, closed, length), or with 'object' one curve's whole definition and its size.",
              {Arg("object", ParamType::String, "One curve object: its id, path or unique name.")},
              "{curves: [{id, name, path, kind, samples, closed, length, boxMin, boxMax}]} or {curve: {...}, definition}", 0, [](Call& c, EditorState& ed) {
                  std::string why;
                  if (c.Has("object")) {
                      Error e;
                      GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
                      if (!g) return Fail(e);
                      Value spec;
                      if (!StoredCurve(g, spec, why)) return Result::Fail(code::NotFound, why);
                      std::vector<Vec3> pts;
                      bool closed = false;
                      if (!modelcmd::CurvePoints(spec, pts, closed, why)) return Result::Fail(code::Failed, why);
                      return Result::Ok(Value::Obj().Set("curve", CurveAnswer(g, spec, pts, closed)).Set("definition", spec));
                  }
                  Value list = Value::Arr();
                  for (const auto& up : ed.scene().Objects()) {
                      GameObject* g = up.get();
                      if (!g || g->modelCurve.empty()) continue;
                      Value spec;
                      std::vector<Vec3> pts;
                      bool closed = false;
                      if (!StoredCurve(g, spec, why) || !modelcmd::CurvePoints(spec, pts, closed, why)) continue;
                      list.Push(CurveAnswer(g, spec, pts, closed));
                      if (list.array.size() >= 100) break;
                  }
                  return Result::Ok(Value::Obj().Set("curves", std::move(list)));
              }, {code::NotFound, code::Failed}));
}

modelcmd::CurveLookup modelkit::SceneCurves(EditorState& ed) { return LookupIn(ed); }

} // namespace oked::automation
