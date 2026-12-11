// AutomationModelInspect.cpp: reading a model back and judging it (model.info, check, repair, views, compare, inspect,
// fix).
// Part of the modeling commands (model.*); the shared helpers are in AutomationModelKit.hpp. Our own code and names.
#include "AutomationModelKit.hpp"

#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/ColliderShapes3D.hpp"

#include <map>

namespace oked::automation {

// ---- The mesh-only halves ----

namespace modelcmd {

Result Check(const Mesh& mesh, const Value& params) {
    om::MeshCheckLimits limits;
    if (const Value* l = params.Get("limits")) {
        std::string why;
        if (!l->IsObject() || !OnlyKeys(*l, {"maxTriangles", "allowOpenEdges", "maxLooseParts", "maxDuplicateCorners", "highDetail", "thinDegrees", "spikeRatio"}, "'limits'", why))
            return Bad(why.empty() ? "'limits' is an object, such as {\"maxTriangles\": 5000}." : why);
        double n = 0;
        auto whole = [&](const char* key, int lowest, int& out) {
            const Value* v = l->Get(key);
            if (!v) return true;
            if (!FiniteNumber(v, n) || n != std::floor(n) || n < lowest) return false;
            out = HeldInt(n);
            return true;
        };
        if (!whole("maxTriangles", 1, limits.maxTriangles) || !whole("maxLooseParts", 0, limits.maxLooseParts) || !whole("maxDuplicateCorners", -1, limits.maxDuplicateCorners))
            return Bad("The limits are whole numbers (maxTriangles from 1, maxLooseParts from 0, maxDuplicateCorners from -1 for 'not judged').");
        if (const Value* v = l->Get("allowOpenEdges")) limits.allowOpenEdges = v->IsBool() && v->boolean;
        if (const Value* v = l->Get("highDetail")) limits.highDetail = v->IsBool() && v->boolean;
        if (const Value* v = l->Get("thinDegrees")) { if (!FiniteNumber(v, n) || n < 0 || n > 59) return Bad("'thinDegrees' is from 0 to 59."); limits.thinDegrees = (float)n; }
        if (const Value* v = l->Get("spikeRatio")) { if (!FiniteNumber(v, n) || n <= 0 || n > 100) return Bad("'spikeRatio' is above 0 and at most 100."); limits.spikeRatio = (float)n; }
    }
    const om::MeshCheckReport rep = om::CheckMesh(mesh, limits);
    return Result::Ok(Value::Obj().Set("ok", Value::Boolean(rep.ok)).Set("text", Value::Str(rep.Text()))
        .Set("vertices", Value::Num(rep.vertices)).Set("triangles", Value::Num(rep.triangles)).Set("faces", Value::Num(rep.faces))
        .Set("size", V3(rep.size)).Set("volume", R3(rep.volume)).Set("checks", ProblemsJson(rep, true)));
}

Value Info(const Mesh& mesh, const Vec3& scale) {
    const om::MeshSummary s = om::SummariseMesh(mesh, scale);
    Value v = MeshJson(mesh);   // vertices, triangles, openEdges, name: the older answer's fields stay
    v.Set("boundsMin", okay::automation::Vec3Json(s.boundsMin.x, s.boundsMin.y, s.boundsMin.z))
        .Set("boundsMax", okay::automation::Vec3Json(s.boundsMax.x, s.boundsMax.y, s.boundsMax.z))
        .Set("faceColors", Value::Boolean(s.hasFaceColours)).Set("text", Value::Str(s.Text()))
        .Set("faces", Value::Num(s.faces)).Set("threeSided", Value::Num(s.threeSided)).Set("fourSided", Value::Num(s.fourSided)).Set("manySided", Value::Num(s.manySided))
        .Set("size", V3(s.size)).Set("pivotFromCentre", V3(s.pivotFromCentre)).Set("pivotFromBottom", V3(s.pivotFromBottom))
        .Set("area", R3(s.area)).Set("volume", R3(s.volume))
        .Set("hasSlots", Value::Boolean(s.hasSlots)).Set("hasVertexColours", Value::Boolean(s.hasVertexColours)).Set("hasPictureWrap", Value::Boolean(s.hasPictureWrap));
    Value slots = Value::Arr();
    for (std::size_t i = 0; i < s.slots.size() && i < 32; ++i)
        slots.Push(Value::Obj().Set("slot", Value::Num(s.slots[i].slot)).Set("colour", Value::Str(Hex(s.slots[i].colour))).Set("faces", Value::Num(s.slots[i].faces)));
    v.Set("slots", std::move(slots));
    if (s.overBudget) v.Set("overBudget", Value::Boolean(true));
    return v;
}

Result Repair(Mesh& mesh, const Value& params) {
    om::MeshCheckLimits limits;
    if (const Value* v = params.Get("allowOpenEdges")) limits.allowOpenEdges = v->IsBool() && v->boolean;
    const Value* fill = params.Get("fillHoles");
    const bool fillHoles = !fill || !fill->IsBool() || fill->boolean;
    const Value* cross = params.Get("crossings");
    const bool crossings = !cross || !cross->IsBool() || cross->boolean;
    const om::MeshRepairReport rep = om::RepairMesh(mesh, fillHoles && !limits.allowOpenEdges, limits, crossings);
    Value done = Value::Arr(), left = Value::Arr();
    for (const std::string& s : rep.done) done.Push(Value::Str(s));
    for (const std::string& s : rep.left) left.Push(Value::Str(s));
    const bool changed = !rep.done.empty();
    return Result::Ok(Value::Obj().Set("changed", Value::Boolean(changed)).Set("okBefore", Value::Boolean(rep.before.ok)).Set("okAfter", Value::Boolean(rep.after.ok))
        .Set("done", std::move(done)).Set("left", std::move(left))
        .Set("problemsBefore", ProblemsJson(rep.before, false)).Set("problemsAfter", ProblemsJson(rep.after, false))
        .Set("mesh", MeshJson(mesh)));
}

namespace {

bool ReadSides(const Value& params, std::vector<om::ViewSide>& out, std::string& why) {
    const Value* s = params.Get("sides");
    if (!s) { out = {om::ViewSide::Front, om::ViewSide::Right, om::ViewSide::Top, om::ViewSide::Corner}; return true; }
    if (!s->IsArray() || s->array.empty() || s->array.size() > 7) { why = "'sides' is a list of 1 to 7 of front, back, right, left, top, bottom, corner."; return false; }
    for (const Value& v : s->array) {
        om::ViewSide side;
        if (!v.IsString() || !om::ViewSideFromName(v.string, side)) { why = "'sides' takes front, back, right, left, top, bottom or corner."; return false; }
        out.push_back(side);
    }
    return true;
}
} // namespace

Result Views(const Mesh& mesh, const Value& params, const Vec3& scale, std::vector<om::ModelView>* views) {
    std::vector<om::ViewSide> sides;
    std::string why;
    if (!ReadSides(params, sides, why)) return Bad(why);
    double cells = 32;
    if (const Value* v = params.Get("cells")) if (!FiniteNumber(v, cells) || cells < 8 || cells > 96 || cells != std::floor(cells)) return Bad("'cells' is a whole number from 8 to 96.");
    const Value* t = params.Get("text");
    const bool text = !t || !t->IsBool() || t->boolean;
    if (mesh.triangles.empty()) return Result::Fail(code::Failed, "The model has no triangles to look at.");
    Mesh scaled = mesh;
    if (!(scale.x == 1 && scale.y == 1 && scale.z == 1)) for (Vec3& p : scaled.vertices) p = Vec3{p.x * scale.x, p.y * scale.y, p.z * scale.z};
    Value list = Value::Arr();
    std::size_t chars = 0;
    for (om::ViewSide side : sides) {
        om::ModelView v = om::ViewModel(scaled, side, (int)cells);
        Value one = Value::Obj().Set("side", Value::Str(om::ViewSideName(side))).Set("width", Value::Num(v.width)).Set("height", Value::Num(v.height))
            .Set("across", R3(v.worldWidth)).Set("up", R3(v.worldHeight)).Set("cell", R3(v.cell)).Set("coverage", R3(v.Coverage()));
        if (text) {
            const std::string s = om::ViewText(v);
            if (chars + s.size() < kAnswerChars - 600) { one.Set("text", Value::Str(s)); chars += s.size(); }
            else one.Set("note", Value::Str("Picture text left out to keep the answer short: ask for fewer sides or fewer cells."));
        }
        list.Push(std::move(one));
        if (views) views->push_back(std::move(v));
    }
    return Result::Ok(Value::Obj().Set("views", std::move(list))
        .Set("key", Value::Str("Rows from top to bottom as seen from that side; ' ' is empty, '@' nearest to '.' farthest. front looks at the +z side, right at +x, top down from +y (front at the bottom), corner from front, right and above.")));
}

Result Compare(const Mesh& mesh, const Value& params, const Vec3& scale, const std::function<bool(const std::string&, okay::Image&, std::string&)>& loadImage) {
    Mesh m = mesh;
    if (!(scale.x == 1 && scale.y == 1 && scale.z == 1)) for (Vec3& p : m.vertices) p = Vec3{p.x * scale.x, p.y * scale.y, p.z * scale.z};
    if (m.triangles.empty()) return Result::Fail(code::Failed, "The model has no triangles to compare.");
    Value rows = Value::Arr();
    int passed = 0, failed = 0;
    auto row = [&](const std::string& what, Value wanted, Value measured, bool ok, const std::string& message) {
        rows.Push(Value::Obj().Set("what", Value::Str(what)).Set("wanted", std::move(wanted)).Set("measured", std::move(measured))
                      .Set("passed", Value::Boolean(ok)).Set("message", Value::Str(message)));
        (ok ? passed : failed) += 1;
    };
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    const Vec3 size = hi - lo;
    // Sizes: each given one within the tolerance (a share: 0.05 = 5%).
    if (const Value* s = params.Get("size")) {
        if (!s->IsObject()) return Bad("'size' is {width, height, depth, tolerance}: the sizes in units (any of them) and the share they may be off (default 0.05).");
        double tol = 0.05;
        if (const Value* tv = s->Get("tolerance")) if (!FiniteNumber(tv, tol) || tol < 0 || tol > 1) return Bad("'size.tolerance' is a share from 0 to 1 (0.05 = 5%).");
        const char* names[3] = {"width", "height", "depth"};
        for (int a = 0; a < 3; ++a) {
            const Value* v = s->Get(names[a]);
            if (!v) continue;
            double want = 0;
            if (!FiniteNumber(v, want) || want <= 0) return Bad(std::string("'size.") + names[a] + "' is a size in units above 0.");
            const double got = (&size.x)[a];
            const bool ok = std::fabs(got - want) <= want * tol + 1e-6;
            row(names[a], R3(want), R3(got), ok, ok ? std::string(names[a]) + " is right." : std::string(names[a]) + " is " + std::to_string(got) + ", wanted " + std::to_string(want) + ": use stretch or fit_to_size.");
        }
    }
    // Proportions: width / height and depth / height.
    if (const Value* p = params.Get("proportions")) {
        if (!p->IsObject()) return Bad("'proportions' is {widthToHeight, depthToHeight, tolerance}.");
        double tol = 0.08;
        if (const Value* tv = p->Get("tolerance")) if (!FiniteNumber(tv, tol) || tol < 0 || tol > 1) return Bad("'proportions.tolerance' is a share from 0 to 1.");
        const std::pair<const char*, double> ratios[2] = {{"widthToHeight", size.y > 0 ? size.x / size.y : 0}, {"depthToHeight", size.y > 0 ? size.z / size.y : 0}};
        for (const auto& rr : ratios) {
            const Value* v = p->Get(rr.first);
            if (!v) continue;
            double want = 0;
            if (!FiniteNumber(v, want) || want <= 0) return Bad(std::string("'proportions.") + rr.first + "' is a ratio above 0.");
            const bool ok = std::fabs(rr.second - want) <= want * tol;
            row(rr.first, R3(want), R3(rr.second), ok, ok ? "The proportion is right." : "The proportion is off: stretch the model along one direction.");
        }
    }
    if (const Value* b = params.Get("maxTriangles")) {
        double most = 0;
        if (!FiniteNumber(b, most) || most < 1) return Bad("'maxTriangles' is a whole number from 1.");
        const bool ok = m.TriangleCount() <= most;
        row("triangles", Value::Num(most), Value::Num(m.TriangleCount()), ok, ok ? "Inside the triangle budget." : "Over the triangle budget: use simplify.");
    }
    // Mirror symmetry left and right: the front outline against itself flipped.
    if (const Value* sy = params.Get("symmetric")) {
        if (!sy->IsBool()) return Bad("'symmetric' is true or false.");
        if (sy->boolean) {
            om::ModelView front = om::ViewModel(m, om::ViewSide::Front, 64);
            om::ModelView flipped = front;
            for (int y = 0; y < front.height; ++y)
                for (int x = 0; x < front.width; ++x) flipped.covered[(std::size_t)y * front.width + x] = front.covered[(std::size_t)y * front.width + (front.width - 1 - x)];
            const om::SilhouetteMatch sm = om::CompareSilhouettes(front, flipped, 64);
            const bool ok = sm.overlap >= 0.95f;
            row("symmetric", R3(0.95), R3(sm.overlap), ok, ok ? "Left and right match (seen from the front)." : "Left and right differ: use mirror, or sculpt with mirror on.");
        }
    }
    // Reference outlines: a picture file (see-through background, or a plain one) or rows of text.
    if (const Value* refs = params.Get("references")) {
        if (!refs->IsArray() || refs->array.size() > 7) return Bad("'references' is a list of up to 7 {side, image | rows, minOverlap}.");
        for (const Value& ref : refs->array) {
            if (!ref.IsObject()) return Bad("Each reference is {side, image | rows, minOverlap}.");
            om::ViewSide side;
            const Value* sv = ref.Get("side");
            if (!sv || !sv->IsString() || !om::ViewSideFromName(sv->string, side)) return Bad("A reference needs 'side': front, back, right, left, top, bottom or corner.");
            om::ModelView target;
            if (const Value* rowsV = ref.Get("rows")) {
                std::vector<std::string> lines;
                if (!rowsV->IsArray()) return Bad("'rows' is a list of text lines, '#' (any character but space and '.') where the object is.");
                for (const Value& l : rowsV->array) if (l.IsString()) lines.push_back(l.string);
                target = om::SilhouetteFromText(lines);
            } else if (const Value* img = ref.Get("image")) {
                if (!img->IsString()) return Bad("'image' is a picture file (PNG, JPG ...).");
                okay::Image picture;
                std::string err;
                if (!loadImage || !loadImage(img->string, picture, err)) return Result::Fail(code::NotFound, "The picture " + img->string + " could not be read" + (err.empty() ? "." : ": " + err));
                target = om::SilhouetteFromImage(picture);
            } else {
                return Bad("A reference needs 'image' (a picture file) or 'rows' (text lines).");
            }
            double minOverlap = 0.8;
            if (const Value* mo = ref.Get("minOverlap")) if (!FiniteNumber(mo, minOverlap) || minOverlap < 0 || minOverlap > 1) return Bad("'minOverlap' is a share from 0 to 1.");
            const om::ModelView view = om::ViewModel(m, side, 96);
            const om::SilhouetteMatch sm = om::CompareSilhouettes(view, target, 64);
            if (!sm.ok) { row(std::string("outline ") + om::ViewSideName(side), R3(minOverlap), R3(0), false, "The reference shows nothing (it is empty, or all one colour)."); continue; }
            const bool aspectOk = sm.aspectReference > 0 && std::fabs(sm.aspectModel / sm.aspectReference - 1.0f) <= 0.1f;
            const bool ok = sm.overlap >= minOverlap && aspectOk;
            std::string msg = ok ? "The outline matches the reference." : "";
            if (!ok) {
                msg = "Overlap " + std::to_string((int)std::lround(sm.overlap * 100)) + "% (wanted " + std::to_string((int)std::lround(minOverlap * 100)) + "%)";
                if (!aspectOk) msg += "; the model is " + std::to_string(sm.aspectModel).substr(0, 4) + " wide per unit high, the reference " + std::to_string(sm.aspectReference).substr(0, 4);
                msg += ". Look at model.views for this side to see where they differ.";
            }
            row(std::string("outline ") + om::ViewSideName(side), R3(minOverlap),
                Value::Obj().Set("overlap", R3(sm.overlap)).Set("aspectModel", R3(sm.aspectModel)).Set("aspectReference", R3(sm.aspectReference)), ok, msg);
        }
    }
    if (passed + failed == 0) return Bad("Nothing to compare: give size, proportions, maxTriangles, symmetric or references.");
    return Result::Ok(Value::Obj().Set("ok", Value::Boolean(failed == 0)).Set("passed", Value::Num(passed)).Set("failed", Value::Num(failed)).Set("constraints", std::move(rows)));
}

} // namespace modelcmd

// ---- model.inspect and model.fix (MV-14, MV-15) -----------------------------------------------------------------------------
//
// model.inspect reads a whole model (an object and the part objects under it) and answers one short score card: each
// measure 0..1, the overall score, and the problems in order of how much they matter, each with where it is (by part)
// and the command that fixes it. It changes nothing. model.fix runs the safe fixes in a fixed order as ONE undo step and
// answers the score card before and after, with what it would not do and why. Both are built on the existing checks
// (CheckMesh with its high-detail and shape rows, model.measure's real sizes, LOD Groups, colliders, MeasureSurfaceDistance,
// ViewModel / CompareSilhouettes) and the existing fixes (RepairMesh, model.apply unwrap, model.lod, model.collision).

namespace {

/// The model's meshes in the root's own space as one mesh, each part named (a part object whose mesh carries no part
/// names becomes one part named after it). `lod` > 0: each object's LOD level instead (the full mesh where it has none).
Mesh ModelInRootSpace(GameObject* root, const std::vector<GameObject*>& objects, int lod = 0) {
    Mesh all;
    for (GameObject* g : objects) {
        Mesh m = g->GetComponent<okay::MeshRenderer>()->mesh;
        if (lod > 0) if (auto* group = g->GetComponent<okay::LODGroup>()) if ((int)group->lodMeshes.size() >= lod) m = group->lodMeshes[(std::size_t)lod - 1];
        if (m.HasHidden()) m.RevealHidden();
        if (!m.HasParts()) m.SetWholePart(g->name);
        if (g != root && g->transform && root->transform)
            for (Vec3& v : m.vertices) v = root->transform->InverseTransformPoint(g->transform->TransformPoint(v));
        m.normals.clear();
        all.Combine(m);
    }
    return all;
}

/// The part names a check row's sample triangles fall in, at most three, as "Seat, Leg 2".
std::string WhereIn(GameObject* g, const Mesh& m, const std::vector<int>& tris) {
    std::vector<std::string> names;
    for (int t : tris) {
        std::string n = m.HasParts() ? m.PartNameOf(t) : g->name;
        if (n.empty()) n = g->name;
        if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
        if (names.size() == 3) break;
    }
    std::string out;
    for (const std::string& n : names) out += (out.empty() ? "" : ", ") + n;
    return out.empty() ? g->name : out;
}

/// The volume of an object's 3D colliders in its own space (0 with none) and their kinds.
double ColliderVolume(GameObject* g, const Mesh& m, std::string& kinds) {
    double v = 0;
    for (okay::Collider3D* col : g->GetComponents<okay::Collider3D>()) {
        if (!col) continue;
        std::string k;
        if (dynamic_cast<okay::MeshCollider3D*>(col)) { k = "mesh"; v += std::fabs((double)om::MeasureMesh(m).volume); }
        else if (auto* b = dynamic_cast<okay::BoxCollider3D*>(col)) { k = "box"; v += (double)b->size.x * b->size.y * b->size.z; }
        else if (auto* s = dynamic_cast<okay::SphereCollider3D*>(col)) { k = "sphere"; v += 4.18879 * s->radius * s->radius * s->radius; }
        else if (auto* c = dynamic_cast<okay::CapsuleCollider3D*>(col)) { k = "capsule"; v += 3.14159 * c->radius * c->radius * std::max(0.0f, c->height - 2 * c->radius) + 4.18879 * c->radius * c->radius * c->radius; }
        else if (auto* h = dynamic_cast<okay::ConvexHullCollider3D*>(col)) { k = "convex"; v += std::fabs((double)om::MeasureMesh(Mesh::ConvexHull(h->Points())).volume); }
        else if (auto* p = dynamic_cast<okay::CompoundCollider3D*>(col)) {
            k = "parts";
            for (const auto& part : p->Parts()) {
                const auto& s = part.shape;
                if (s.kind == okay::LocalShape3D::Kind::Box) v += 8.0 * s.half.x * s.half.y * s.half.z;
                else if (s.kind == okay::LocalShape3D::Kind::Sphere) v += 4.18879 * s.radius * s.radius * s.radius;
            }
        } else k = "other";
        if (kinds.find(k) == std::string::npos) kinds += (kinds.empty() ? "" : "+") + k;
    }
    return v;
}

/// The model's furthest corner in each of 128 directions spread over a sphere: the points a convex wrap needs (a hull of
/// every corner of a 15,000-triangle body takes minutes; model.collision's wrap keeps at most 64 points too).
std::vector<Vec3> ExtremePoints(const Mesh& m) {
    std::vector<Vec3> extreme;
    if (m.vertices.empty()) return extreme;
    for (int i = 0; i < 128; ++i) {
        const float y = 1.0f - 2.0f * (i + 0.5f) / 128.0f, r = std::sqrt(std::max(0.0f, 1.0f - y * y)), a = 2.39996323f * (float)i;
        const Vec3 d{r * std::cos(a), y, r * std::sin(a)};
        std::size_t best = 0;
        float far = -1e30f;
        for (std::size_t v = 0; v < m.vertices.size(); ++v) { const float s = Vec3::Dot(m.vertices[v], d); if (s > far) { far = s; best = v; } }
        if (std::find(extreme.begin(), extreme.end(), m.vertices[best]) == extreme.end()) extreme.push_back(m.vertices[best]);
    }
    return extreme;
}

/// The tightest of the convex wrap and one box per separate part for `m`: its kind and volume over the model's.
std::pair<std::string, double> TightestShape(const Mesh& m) {
    const double model = std::fabs((double)om::MeasureMesh(m).volume);
    if (model < 1e-12) return {"", 0};
    const std::vector<Vec3> extreme = ExtremePoints(m);
    const double convex = std::fabs((double)om::MeasureMesh(Mesh::ConvexHull(extreme)).volume) / model;
    double boxes = 0;
    for (const std::vector<int>& part : om::LooseParts(m)) {
        Vec3 a{1e30f, 1e30f, 1e30f}, b{-1e30f, -1e30f, -1e30f};
        for (int t : part) for (int k = 0; k < 3; ++k) { const Vec3 p = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]]; a = Vec3::Min(a, p); b = Vec3::Max(b, p); }
        boxes += (double)(b.x - a.x) * (b.y - a.y) * (b.z - a.z);
    }
    boxes /= model;
    return convex > 0 && convex <= boxes ? std::make_pair(std::string("convex"), convex) : std::make_pair(std::string("parts"), boxes);
}

struct Problem {
    int severity = 3;          ///< 1 = broken (it will look or behave wrong), 2 = off (sizes, budget, missing game parts), 3 = polish
    std::string code, where, fix, text;
    int count = 0;
};

struct Inspection {
    Value card = Value::Obj();     ///< measure -> score
    std::vector<Problem> problems;
    double score = 0;
    Value facts = Value::Obj();    ///< size, triangles, parts, lods ...
    Value views = Value::Arr();
};

/// Everything model.inspect measures. `params`: as, budget, open, references.
Result InspectModel(Call& c, EditorState& ed, GameObject* root, const Value& params, int detail, Inspection& in) {
    (void)ed;
    std::vector<GameObject*> objects;
    modelcmd::MeshParts(root, objects);
    if (objects.empty()) return Result::Fail(code::NotFound, root->name + " has no model (no Mesh Renderer on it or below it).");
    const Value* openV = params.Get("open");
    const bool open = openV && openV->IsBool() && openV->boolean;
    double budget = 20000;
    if (const Value* b = params.Get("budget")) if (!FiniteNumber(b, budget) || budget < 1) return Bad("'budget' is a triangle count from 1.");
    auto add = [&](int sev, const std::string& code, const std::string& where, int count, const std::string& text, const std::string& fix) {
        Problem p; p.severity = sev; p.code = code; p.where = where; p.count = count; p.text = text; p.fix = fix;
        in.problems.push_back(std::move(p));
    };
    const Mesh all = ModelInRootSpace(root, objects);
    Vec3 lo, hi;
    all.Bounds(lo, hi);
    const Vec3 size = hi - lo;
    const float diag = std::max(size.Magnitude(), 1e-6f);

    // Integrity and the shape rows, object by object, located by part.
    const char* gateRows[] = {"bad_vertex_numbers", "bad_positions", "open_edges", "shared_edges", "zero_area_faces", "inside_out", "self_intersections", "flipped_neighbours", "overlapping_faces"};
    std::map<std::string, std::pair<int, std::string>> found;   // row -> count, where
    std::map<std::string, std::string> message;
    int stretched = 0, uvTris = 0, slotless = 0;
    bool uvs = true;
    double spread = 0;
    for (GameObject* g : objects) {
        auto* mr = g->GetComponent<okay::MeshRenderer>();
        Mesh m = mr->mesh;
        if (m.HasHidden()) m.RevealHidden();
        om::MeshCheckLimits lim;
        lim.highDetail = true;
        lim.shapeChecks = true;
        lim.allowOpenEdges = open;
        const om::MeshCheckReport rep = om::CheckMesh(m, lim);
        for (const om::MeshCheckRow& row : rep.checks) {
            if (row.passed || row.code == "pivot" || row.code == "loose_parts" || row.code == "duplicate_corners") continue;
            auto& f = found[row.code];
            f.first += row.count;
            const std::string w = WhereIn(g, m, row.sampleFaces);
            if (f.second.size() < 60 && f.second.find(w) == std::string::npos) f.second += (f.second.empty() ? "" : "; ") + w;
            if (!message.count(row.code)) message[row.code] = row.message;
        }
        if (!rep.hasUvs) uvs = false;
        stretched += rep.stretchedUvFaces;
        uvTris += rep.triangles;
        spread = std::max(spread, (double)rep.densitySpread);
        if (m.HasSlots() && m.SlotCount() > (int)m.slotColors.size()) ++slotless;
    }
    int gatePassed = 0;
    for (const char* r : gateRows) if (!found.count(r)) ++gatePassed;
    in.card.Set("integrity", R3((double)gatePassed / 9.0));
    for (const auto& kv : found) {
        const std::string& code = kv.first;
        const bool gate = std::find(std::begin(gateRows), std::end(gateRows), code) != std::end(gateRows);
        const bool repairable = code == "open_edges" || code == "zero_area_faces" || code == "inside_out" || code == "flipped_neighbours" || code == "overlapping_faces" || code == "self_intersections";
        std::string fix = repairable ? "model.fix" : code == "uv_stretch" || code == "texel_density" || code == "shading_breaks" ? "model.fix" :
                          code == "thin_walls" ? "model.apply offset (thicker), by hand" : code == "tiny_features" ? "model.apply delete_faces, by hand" :
                          code == "triangle_budget" ? "model.apply simplify" : "model.check for details";
        add(gate ? 1 : code == "triangle_budget" ? 2 : 3, code, kv.second.second, kv.second.first, message[code], fix);
    }

    // Proportions: model.measure's real sizes and its floating or separate parts.
    const std::string as = params.Get("as") && params.Get("as")->IsString() ? params.Get("as")->string : std::string();
    const Result measured = okay::automation::Commands().Run(c.host(), "model.measure", Value::Obj().Set("object", Value::Str(root->Guid())).Set("as", Value::Str(as)));
    if (measured.ok) {
        int n = 0, met = 0;
        if (const Value* real = measured.data.Get("real")) if (const Value* checks = real->Get("checks"))
            for (const Value& ch : checks->array) {
                ++n;
                if (ch.Get("ok") && ch.Get("ok")->boolean) { ++met; continue; }
                add(2, "real_size", root->name, 1, ch.Get("text") ? ch.Get("text")->string : "", "model.apply stretch, or the recipe's sizes");
            }
        if (const Value* real = measured.data.Get("real")) if (real->IsString()) in.facts.Set("realSizes", *real);
        if (n) in.card.Set("proportions", R3((double)met / n));
        if (const Value* pr = measured.data.Get("problems"))
            for (const Value& p : pr->array)
                if (p.IsString() && (p.string.find(" floats:") != std::string::npos || p.string.find(" stands apart:") != std::string::npos))
                    add(2, "floating_part", p.string.substr(0, p.string.find(' ')), 1, p.string, "move the part to touch the model (model.part.set or object.transform)");
    }

    // Topology: the share of four-sided faces and slivers.
    const om::PolyMesh pm = om::PolyMesh::FromMesh(all);
    int quads = 0;
    for (const om::PolyFace& f : pm.faces) if (f.Size() == 4) ++quads;
    in.facts.Set("quadShare", R3(pm.faces.empty() ? 0.0 : (double)quads / pm.faces.size()));

    // Outlines: from the front, right and top; against reference rows when given.
    const std::pair<const char*, om::ViewSide> sides[] = {{"front", om::ViewSide::Front}, {"side", om::ViewSide::Right}, {"top", om::ViewSide::Top}};
    const Value* refs = params.Get("references");
    double overlapSum = 0;
    int overlapN = 0;
    for (const auto& s : sides) {
        const om::ModelView v = om::ViewModel(all, s.second, 64);
        Value one = Value::Obj().Set("side", Value::Str(s.first)).Set("aspect", R3(v.worldHeight > 0 ? v.worldWidth / v.worldHeight : 0)).Set("fill", R3(v.Coverage()));
        if (refs && refs->IsObject() && refs->Get(s.first) && refs->Get(s.first)->IsArray()) {
            std::vector<std::string> rows;
            for (const Value& r : refs->Get(s.first)->array) if (r.IsString()) rows.push_back(r.string);
            const om::SilhouetteMatch sm = om::CompareSilhouettes(v, om::SilhouetteFromText(rows));
            one.Set("overlap", R3(sm.overlap));
            overlapSum += sm.overlap; ++overlapN;
            if (sm.overlap < 0.8f) add(2, "outline", s.first, 1, std::string("The ") + s.first + " outline overlaps the reference " + std::to_string((int)std::lround(sm.overlap * 100)) + "% (wanted 80%).", "model.views " + std::string(s.first == std::string("side") ? "right" : s.first) + " to see where");
        }
        if (detail >= 2) one.Set("text", Value::Str(om::ViewText(om::ViewModel(all, s.second, 20))));
        in.views.Push(std::move(one));
    }
    if (overlapN) in.card.Set("outlines", R3(overlapSum / overlapN));

    // Picture wrap and materials.
    const double stretchShare = uvTris ? (double)stretched / uvTris : 1.0;
    if (!uvs) add(2, "no_uvs", root->name, 1, "A part has no picture wrap, so textures cannot be put on it.", "model.fix (unwraps it)");
    if (slotless) add(3, "slot_without_colour", root->name, slotless, "A material slot has no colour set (it shows white).", "model.fix (gives it the part's colour)");
    in.card.Set("materials", R3(((uvs ? 1 : 0) + (uvs && stretchShare <= 0.02 ? 1 : 0) + (uvs && spread <= 0.25 ? 1 : 0) + (slotless == 0 ? 1 : 0)) / 4.0));

    // Game readiness: budget, levels of detail and their error, collision, pivot.
    const int tris = all.TriangleCount();
    if (tris > budget) add(2, "over_budget", root->name, tris, std::to_string(tris) + " triangles, over the budget of " + std::to_string((int)budget) + ".", "model.apply simplify, or fewer segments");
    int levels = 99;
    for (GameObject* g : objects) { auto* grp = g->GetComponent<okay::LODGroup>(); levels = std::min(levels, grp ? (int)grp->lodMeshes.size() : 0); }
    if (levels < 3) add(2, "lods", root->name, levels, "Fewer than three levels of detail on every part.", "model.fix (model.lod)");
    double lodOverlap = 1, lodError = 0;
    if (levels >= 1) {
        const int worst = std::min(levels, 3);
        const Mesh low = ModelInRootSpace(root, objects, worst);
        lodOverlap = om::CompareSilhouettes(om::ViewModel(low, om::ViewSide::Front, 64), om::ViewModel(all, om::ViewSide::Front, 64)).overlap;
        const om::SurfaceDistance sd = om::MeasureSurfaceDistance(all, low, 600);
        lodError = sd.ok ? sd.Max() / diag : 0;
        if (lodOverlap < 0.8 || lodError > 0.05)
            add(3, "lod_error", "level " + std::to_string(worst), 1, "The lowest level loses the shape: outline " + std::to_string((int)std::lround(lodOverlap * 100)) + "% of the full model's, surface up to " +
                std::to_string((int)std::lround(lodError * 100)) + "% of the size away.", "model.lod with higher ratios");
    }
    double model = 0, shape = 0;
    std::string kinds;
    for (GameObject* g : objects) {
        const Mesh& m = g->GetComponent<okay::MeshRenderer>()->mesh;
        std::string k;
        const double v = ColliderVolume(g, m, k);
        if (v > 0) { shape += v; model += std::fabs((double)om::MeasureMesh(m).volume); if (kinds.find(k) == std::string::npos) kinds += (kinds.empty() ? "" : "+") + k; }
    }
    const double fit = model > 1e-12 ? shape / model : 0;
    if (fit > 1.25) add(3, "loose_collision", kinds, 1, "The collision shapes are " + std::to_string((int)std::lround((fit - 1) * 100)) + "% bigger than the model.", "model.fix (tighter shapes)");
    const Vec3 bottom{(lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f};
    const bool pivotOk = bottom.Magnitude() <= 0.05f * diag || ((lo + hi) * 0.5f).Magnitude() <= 0.05f * diag;
    if (!pivotOk) add(3, "pivot", root->name, 1, "The pivot is neither at the middle of the bottom nor at the centre.", "model.fix (one-object models)");
    in.card.Set("gameReady", R3(((tris <= budget ? 1 : 0) + (levels >= 3 && levels != 99 ? 1 : 0) + (lodOverlap >= 0.8 && lodError <= 0.05 ? 1 : 0) + (fit <= 1.25 ? 1 : 0) + (pivotOk ? 1 : 0)) / 5.0));

    // The overall score: the measures' weighted average (as the benchmark weighs them).
    const std::pair<const char*, double> weights[] = {{"integrity", 0.25}, {"proportions", 0.2}, {"outlines", 0.2}, {"materials", 0.15}, {"gameReady", 0.2}};
    double w = 0, s = 0;
    for (const auto& kv : weights) if (const Value* v = in.card.Get(kv.first)) { w += kv.second; s += kv.second * v->number; }
    in.score = w > 0 ? s / w : 0;
    std::stable_sort(in.problems.begin(), in.problems.end(), [](const Problem& a, const Problem& b) { return a.severity < b.severity; });
    in.facts.Set("size", V3(size)).Set("triangles", Value::Num(tris)).Set("parts", Value::Num((double)objects.size())).Set("lods", Value::Num(levels == 99 ? 0 : levels));
    if (shape > 0) in.facts.Set("collision", Value::Obj().Set("kinds", Value::Str(kinds)).Set("fit", R3(fit)));
    return Result::Ok();
}

/// The score card as an answer: brief (detail 0: the score, counts and the three worst problems), normal (1: every
/// problem and the facts), full (2: also each side's outline as text).
Value CardJson(const Inspection& in, int detail) {
    Value out = Value::Obj().Set("score", R3(in.score)).Set("ok", Value::Boolean(in.problems.empty() || in.problems.front().severity > 2));
    int sev[4] = {0, 0, 0, 0};
    for (const Problem& p : in.problems) ++sev[std::clamp(p.severity, 1, 3)];
    out.Set("broken", Value::Num(sev[1])).Set("off", Value::Num(sev[2])).Set("polish", Value::Num(sev[3]));
    Value list = Value::Arr();
    const std::size_t most = detail == 0 ? 3 : 40;
    for (std::size_t i = 0; i < in.problems.size() && i < most; ++i) {
        const Problem& p = in.problems[i];
        Value one = Value::Obj().Set("code", Value::Str(p.code)).Set("where", Value::Str(p.where)).Set("fix", Value::Str(p.fix));
        if (p.count > 1) one.Set("count", Value::Num(p.count));
        if (detail > 0) one.Set("text", Value::Str(p.text));
        list.Push(std::move(one));
    }
    out.Set("problems", std::move(list));
    if (detail == 0) {
        out.Set("size", *in.facts.Get("size")).Set("triangles", *in.facts.Get("triangles"));
        if (in.problems.size() > most) out.Set("more", Value::Num((double)(in.problems.size() - most)));
        return out;
    }
    out.Set("card", in.card).Set("facts", in.facts).Set("views", in.views);
    return out;
}

int DetailLevel(const std::string& d) { return d == "full" ? 2 : d == "normal" ? 1 : 0; }

} // namespace

namespace {

/// model.fix: the safe fixes in order, on every part object. `dryRun` only says what it would do.
Result FixModel(Call& c, EditorState& ed, GameObject* root, bool dryRun) {
    std::vector<GameObject*> objects;
    modelcmd::MeshParts(root, objects);
    if (objects.empty()) return Result::Fail(code::NotFound, root->name + " has no model (no Mesh Renderer on it or below it).");
    for (GameObject* g : objects) { const std::string busy = ShapeEditingRefusal(g); if (!busy.empty()) return Result::Fail(code::Refused, busy); }
    const bool open = c.Bool("open", false);
    std::vector<std::string> skip;
    if (const Value* s = c.Get("skip")) for (const Value& v : s->array) if (v.IsString()) skip.push_back(v.string);
    auto wanted = [&](const char* fix) { return std::find(skip.begin(), skip.end(), fix) == skip.end(); };
    Value inspectArgs = Value::Obj();
    if (c.Has("as")) inspectArgs.Set("as", Value::Str(c.Str("as")));
    if (c.Has("budget")) inspectArgs.Set("budget", *c.Get("budget"));
    inspectArgs.Set("open", Value::Boolean(open));
    Inspection before;
    Result ir = InspectModel(c, ed, root, inspectArgs, 0, before);
    if (!ir.ok) return ir;
    Value done = Value::Arr(), refused = Value::Arr();
    auto did = [&](const std::string& fix, const std::string& where, const std::string& what) {
        done.Push(Value::Obj().Set("fix", Value::Str(fix)).Set("where", Value::Str(where)).Set("what", Value::Str(what)));
    };
    auto& table = okay::automation::Commands();
    for (GameObject* g : objects) {
        auto* mr = g->GetComponent<okay::MeshRenderer>();
        om::MeshCheckLimits lim;
        lim.highDetail = true;
        lim.shapeChecks = true;
        lim.allowOpenEdges = open;
        const om::MeshCheckReport rep = om::CheckMesh(mr->mesh, lim);
        auto failing = [&](const char* row) { const om::MeshCheckRow* r = rep.Find(row); return r && !r->passed; };
        bool changed = false;
        // 1. Repair: weld, flat and doubled faces, faces out, holes, then the faces that pass through each other.
        if (wanted("repair") && (failing("open_edges") || failing("zero_area_faces") || failing("inside_out") || failing("flipped_neighbours") || failing("overlapping_faces") || failing("self_intersections"))) {
            if (dryRun) did("repair", g->name, "would weld, turn faces out, fill holes and cut crossing faces");
            else {
                Mesh m = mr->mesh;
                const Result r = modelcmd::Repair(m, Value::Obj().Set("allowOpenEdges", Value::Boolean(open)));
                if (r.ok && r.data.Get("changed") && r.data.Get("changed")->boolean) {
                    mr->mesh = std::move(m);
                    changed = true;
                    std::string what;
                    for (const Value& v : r.data.Get("done")->array) what += (what.empty() ? "" : " ") + v.string;
                    did("repair", g->name, what);
                }
                if (r.ok) for (const Value& v : r.data.Get("left")->array)
                    refused.Push(Value::Obj().Set("fix", Value::Str("repair")).Set("where", Value::Str(g->name)).Set("why", Value::Str(v.string)));
            }
        }
        // 2. Smooth shading across hard edges: shade by angle (edges sharper than 60 degrees stay hard).
        if (wanted("shading") && failing("shading_breaks")) {
            if (!dryRun) { mr->mesh.ComputeAutoSmoothNormals(60.0f); changed = true; }
            did("shading", g->name, "shaded by angle: edges sharper than 60 degrees stay hard");
        }
        // 3. Material slots with no colour: the part's own colour.
        if (wanted("slots") && mr->mesh.HasSlots() && mr->mesh.SlotCount() > (int)mr->mesh.slotColors.size()) {
            const int n = mr->mesh.SlotCount() - (int)mr->mesh.slotColors.size();
            if (!dryRun) { while ((int)mr->mesh.slotColors.size() < mr->mesh.SlotCount()) mr->mesh.slotColors.push_back(mr->color); changed = true; }
            did("slots", g->name, std::to_string(n) + " slot(s) given the part's colour " + Hex(mr->color));
        }
        if (changed) MeshChanged(mr, g);
        // 4. Picture wrap: missing, or more than 2% of the faces stretched (also after a repair that cut faces).
        const om::MeshCheckReport now = dryRun ? rep : om::CheckMesh(mr->mesh, lim);
        const bool noWrap = !now.hasUvs, badWrap = now.hasUvs && now.triangles > 0 && now.stretchedUvFaces > 0.02 * now.triangles;
        if (wanted("unwrap") && (noWrap || badWrap)) {
            if (dryRun) did("unwrap", g->name, noWrap ? "would unwrap (no picture wrap)" : "would unwrap again (stretched)");
            else {
                const Result r = table.Run(c.host(), "model.apply", Value::Obj().Set("object", Value::Str(g->Guid())).Set("check", Value::Boolean(false))
                                                                         .Set("steps", Value::Arr().Push(Value::Obj().Set("op", Value::Str("unwrap"))).Push(Value::Obj().Set("op", Value::Str("pack_uvs")))));
                if (r.ok) { did("unwrap", g->name, noWrap ? "unwrapped (it had no picture wrap)" : "unwrapped again (the wrap was stretched)"); changed = true; }
                else refused.Push(Value::Obj().Set("fix", Value::Str("unwrap")).Set("where", Value::Str(g->name)).Set("why", Value::Str(r.error.message)));
            }
        }
        // 5. Levels of detail: missing, fewer than three, or made before the model changed.
        auto* grp = g->GetComponent<okay::LODGroup>();
        if (wanted("lods") && (!grp || grp->lodMeshes.size() < 3 || changed) && mr->mesh.TriangleCount() >= 4) {
            if (dryRun) did("lods", g->name, "would make three levels of detail");
            else {
                const Result r = table.Run(c.host(), "model.lod", Value::Obj().Set("object", Value::Str(g->Guid())));
                if (r.ok) did("lods", g->name, std::to_string(r.data.Get("levels")->array.size() - 1) + " levels of detail");
                else refused.Push(Value::Obj().Set("fix", Value::Str("lods")).Set("where", Value::Str(g->name)).Set("why", Value::Str(r.error.message)));
            }
        }
        // 6. Collision: an existing shape more than 25% over the model is replaced by the tightest of convex and per-part boxes.
        std::string kinds;
        const double shape = ColliderVolume(g, mr->mesh, kinds), model = std::fabs((double)om::MeasureMesh(mr->mesh).volume);
        if (wanted("collision") && shape > 0 && model > 1e-12 && shape / model > 1.25) {
            const auto best = TightestShape(mr->mesh);
            if (!best.first.empty() && best.second < shape / model * 0.95) {
                if (dryRun) did("collision", g->name, "would use " + best.first + " shapes");
                else {
                    // The wrap is made here from the extreme points (model.collision's convex hulls every corner first).
                    bool ok = true;
                    if (best.first == "convex") {
                        const std::vector<okay::Collider3D*> old = g->GetComponents<okay::Collider3D>();
                        for (okay::Collider3D* col : old) g->RemoveComponent(col);
                        auto* h = g->AddComponent<okay::ConvexHullCollider3D>();
                        h->SetPoints(ExtremePoints(mr->mesh), 64);
                    } else ok = table.Run(c.host(), "model.collision", Value::Obj().Set("object", Value::Str(g->Guid())).Set("kind", Value::Str(best.first))).ok;
                    if (ok) did("collision", g->name, kinds + " (x" + std::to_string(shape / model).substr(0, 4) + ") replaced by " + best.first + " (x" + std::to_string(best.second).substr(0, 4) + ")");
                }
            } else refused.Push(Value::Obj().Set("fix", Value::Str("collision")).Set("where", Value::Str(g->name)).Set("why", Value::Str("No tighter shape: the model's own form is that far from a box or a wrap (use mesh for things that do not move).")));
        }
        // What it does not change, and why.
        if (failing("thin_walls")) refused.Push(Value::Obj().Set("fix", Value::Str("thin_walls")).Set("where", Value::Str(g->name)).Set("why", Value::Str("Thickening a wall changes the shape: thicken it on purpose (model.apply offset).")));
        if (failing("tiny_features")) refused.Push(Value::Obj().Set("fix", Value::Str("tiny_features")).Set("where", Value::Str(g->name)).Set("why", Value::Str("A small piece may be a real detail (a rivet, a button): delete it on purpose (model.apply delete_faces).")));
    }
    // 7. Pivot: a one-object model is moved so its 0,0,0 is the middle of its bottom, without moving it in the scene.
    if (wanted("pivot") && objects.size() == 1 && objects[0] == root) {
        auto* mr = root->GetComponent<okay::MeshRenderer>();
        Vec3 lo, hi;
        mr->mesh.Bounds(lo, hi);
        const Vec3 bottom{(lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f}, mid = (lo + hi) * 0.5f;
        const float tol = 0.05f * std::max((hi - lo).Magnitude(), 1e-6f);
        if (bottom.Magnitude() > tol && mid.Magnitude() > tol) {
            if (!dryRun && root->transform) {
                const Vec3 s = root->transform->localScale;
                root->transform->localPosition = root->transform->localPosition + root->transform->localRotation * Vec3{bottom.x * s.x, bottom.y * s.y, bottom.z * s.z};
                for (Vec3& v : mr->mesh.vertices) v = v - bottom;
                mr->mesh.name = "";
                MeshChanged(mr, root);
                if (auto* grp = root->GetComponent<okay::LODGroup>()) for (Mesh& m : grp->lodMeshes) for (Vec3& v : m.vertices) v = v - bottom;
            }
            did("pivot", root->name, "pivot moved to the middle of the bottom (the model stays where it is)");
        }
    } else if (wanted("pivot") && objects.size() > 1) {
        for (const Problem& p : before.problems) if (p.code == "pivot") refused.Push(Value::Obj().Set("fix", Value::Str("pivot")).Set("where", Value::Str(root->name)).Set("why", Value::Str("A model of several part objects keeps its parts' places: move the root's pivot by hand.")));
    }
    for (const Problem& p : before.problems) {
        if (p.code == "real_size" || p.code == "floating_part" || p.code == "outline")
            refused.Push(Value::Obj().Set("fix", Value::Str(p.code)).Set("where", Value::Str(p.where)).Set("why", Value::Str("A size or a shape is a design choice: change the recipe or stretch it on purpose.")));
        if (p.code == "over_budget")
            refused.Push(Value::Obj().Set("fix", Value::Str(p.code)).Set("where", Value::Str(p.where)).Set("why", Value::Str("Fewer triangles changes the shape: simplify on purpose (model.apply simplify) or use the LODs.")));
    }
    Inspection after;
    if (!dryRun) { Result ar = InspectModel(c, ed, root, inspectArgs, 0, after); if (!ar.ok) return ar; }
    Value out = Value::Obj().Set("done", std::move(done)).Set("notDone", std::move(refused)).Set("before", CardJson(before, 0));
    if (!dryRun) out.Set("after", CardJson(after, 0));
    out.Set("dryRun", Value::Boolean(dryRun));
    return Result::Ok(std::move(out));
}

} // namespace

// ---- The commands ----

void modelkit::AddModelInspectCommands(ModelCommandAdder& r) {
    r.Add(EditorCommand("model.info", "An object's model in short: counts, open edges, bounds and size, where its pivot sits, faces by kind, area and volume, slots and colours in use.", {kObject},
              "{vertices, triangles, openEdges, name, boundsMin, boundsMax, faceColors, text, faces, threeSided, fourSided, manySided, size, pivotFromCentre, pivotFromBottom, area, volume, hasSlots, hasVertexColours, hasPictureWrap, slots: [{slot, colour, faces}]}",
              0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  return Result::Ok(modelcmd::Info(mr->mesh));
              }, {code::NotFound}));

    r.Add(EditorCommand("model.check", "A health report for an object's model in plain words: damaged numbers, open edges, edges shared by more than two faces, faces with no area, inside-out parts, loose parts, doubled corners and the triangle budget, each with a count and sample triangles.",
              {kObject, Arg("limits", ParamType::Object, "What counts as a failure: {maxTriangles, allowOpenEdges (true for a model meant to be open, such as a flat plane), maxLooseParts (0 = any number), maxDuplicateCorners (-1 = not judged), highDetail (true for a sculpt: walked up to 4,000,000 triangles, and three more rows: self_intersections, thin_triangles, spikes), thinDegrees (default 1), spikeRatio (default 2)}.")},
              "{ok, text, vertices, triangles, faces, size, volume, checks: [{code, count, passed, message, sampleTriangles}]}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e);
                  if (!mr) return Fail(e);
                  return modelcmd::Check(mr->mesh, c.params());
              }, {code::NotFound, code::InvalidParams}));

    r.Add(EditorCommand("model.repair", "Fix an object's model in one step, as far as it safely can: join corners at one place, remove faces with no area and doubled faces, turn faces to point out, fill holes, and cut faces that pass through each other (parts pushed into each other) where they cross, removing the faces left inside. Corners are never moved. The answer says what was done and what is left, with the health check before and after.",
              {kObject, ArgDefault("fillHoles", ParamType::Boolean, "Close holes with new faces.", Value::Boolean(true)),
               ArgDefault("allowOpenEdges", ParamType::Boolean, "The model is meant to be open (a plane, a leaf card): holes are left alone.", Value::Boolean(false)),
               ArgDefault("crossings", ParamType::Boolean, "Cut faces that pass through each other and remove the faces left inside (parts keep their names).", Value::Boolean(true))},
              "{changed, okBefore, okAfter, done: [text], left: [text], problemsBefore, problemsAfter, mesh: {vertices, triangles, openEdges}, colliderRefitted}",
              flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  Result res = modelcmd::Repair(mr->mesh, c.params());
                  if (!res.ok) return res;
                  MeshChanged(mr, g);
                  res.data.Set("colliderRefitted", Value::Boolean(HasAutoFitCollider(g)));
                  return res;
              }, {code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.views", "Look at an object's model from several sides without the scene: each side's outline as rows of text (near parts dark, far parts light), its size across and up, and how much of the view it fills. With 'folder', each side is also saved as a shaded PNG picture.",
              {kObject, Arg("sides", ParamType::Array, "Any of front, back, right, left, top, bottom, corner (default front, right, top, corner). front looks at the +z side."),
               ArgDefault("cells", ParamType::Integer, "Text columns across the longer side, 8 to 96.", Value::Num(32)),
               ArgDefault("text", ParamType::Boolean, "Include the outlines as text.", Value::Boolean(true)),
               Arg("folder", ParamType::String, "Save each side as <object>_<side>.png in this folder (inside the project when relative)."),
               ArgDefault("pixels", ParamType::Integer, "Picture size along the longer side when saving, 64 to 1024.", Value::Num(384)),
               ArgDefault("look", ParamType::Boolean, "Pictures as a game shows the model: smooth facings (sharp and creased edges stay sharp), the Mesh Renderer's normal map, ambient occlusion map and colour picture, three lights and smooth edges. false: flat faces and one light.", Value::Boolean(true))},
              "{views: [{side, width, height, across, up, cell, coverage, text}], key, files: [path], maps: {normal, ao, colour}}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  const Vec3 scale = g->transform ? g->transform->localScale : Vec3{1, 1, 1};
                  Result res = modelcmd::Views(mr->mesh, c.params(), scale);
                  if (!res.ok || !c.Has("folder")) return res;
                  namespace fs = std::filesystem;
                  const std::string folder = ProjectFile(ed, c.Str("folder"), true);
                  std::error_code ec;
                  fs::create_directories(fs::u8path(folder), ec);
                  const long long px = std::max(64LL, std::min(1024LL, c.Int("pixels", 384)));
                  std::vector<om::ViewSide> sides;
                  for (const Value& v : res.data.Get("views")->array) { om::ViewSide s; if (om::ViewSideFromName(v.Get("side")->string, s)) sides.push_back(s); }
                  Mesh scaled = mr->mesh;
                  for (Vec3& p : scaled.vertices) p = Vec3{p.x * scale.x, p.y * scale.y, p.z * scale.z};
                  if (!scaled.HasFaceColors() && !scaled.HasSlots() && !scaled.HasVertexColors()) scaled.triColors.assign((std::size_t)scaled.TriangleCount(), mr->color);
                  // The Mesh Renderer's pictures, read as a game would (a file that cannot be read is left out and named).
                  const bool look = c.Bool("look", true);
                  okay::Image normalMap, aoMap, colourMap;
                  Value unread = Value::Arr();
                  auto load = [&](const std::string& file, okay::Image& into) {
                      if (!look || file.empty()) return;
                      std::string why;
                      if (into.Load(file, &why)) return;
                      if (into.Load(ProjectFile(ed, file, false), &why)) return;
                      if (fs::exists(fs::u8path(file), ec) || fs::exists(fs::u8path(ProjectFile(ed, file, false)), ec)) unread.Push(Value::Str(file));
                  };
                  load(mr->normalMap, normalMap);
                  load(mr->aoMap, aoMap);
                  load(mr->texture, colourMap);
                  om::ViewLook viewLook = look ? om::ViewLook::Picture(normalMap.Valid() ? &normalMap : nullptr, aoMap.Valid() ? &aoMap : nullptr, colourMap.Valid() ? &colourMap : nullptr) : om::ViewLook();
                  if (look) viewLook.normalStrength = mr->normalStrength;
                  Value files = Value::Arr();
                  for (om::ViewSide s : sides) {
                      const om::ModelView v = look ? om::ViewModel(scaled, s, (int)px, viewLook) : om::ViewModel(scaled, s, (int)std::min(1024LL, px / 2));
                      const std::string path = (fs::u8path(folder) / (g->name + "_" + om::ViewSideName(s) + ".png")).generic_u8string();
                      if (!v.ToImage(look ? 1 : 2).SavePNG(path)) return Result::Fail(code::Failed, "The picture " + path + " could not be written.");
                      files.Push(Value::Str(path));
                  }
                  res.data.Set("files", std::move(files));
                  if (look) res.data.Set("maps", Value::Obj().Set("normal", Value::Boolean(normalMap.Valid())).Set("ao", Value::Boolean(aoMap.Valid())).Set("colour", Value::Boolean(colourMap.Valid())));
                  if (!unread.array.empty()) res.data.Set("unreadPictures", std::move(unread));
                  return res;
              }, {code::NotFound, code::InvalidParams, code::Failed}));

    r.Add(EditorCommand("model.compare", "Check an object's model against measurable goals: real sizes (width, height, depth in units), proportions, a triangle budget, left-right symmetry, and the outline seen from a side against a reference picture or text rows (overlap of the two outlines, each fitted to its own bounds, and their proportions). Each goal passes or fails with the measured number.",
              {kObject, Arg("size", ParamType::Object, "{width, height, depth, tolerance}: sizes in units (any of them) and the share they may be off (default 0.05)."),
               Arg("proportions", ParamType::Object, "{widthToHeight, depthToHeight, tolerance (default 0.08)}."),
               Arg("maxTriangles", ParamType::Integer, "The triangle budget."),
               Arg("symmetric", ParamType::Boolean, "true: left and right must match, seen from the front."),
               Arg("references", ParamType::Array, "Up to 7 {side, image: a picture file with a see-through or plain background, or rows: [\"  ##  \", ...], minOverlap (default 0.8)}.")},
              "{ok, passed, failed, constraints: [{what, wanted, measured, passed, message}]}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  const Vec3 scale = g->transform ? g->transform->localScale : Vec3{1, 1, 1};
                  auto load = [&ed](const std::string& file, okay::Image& img, std::string& why) { return img.Load(ProjectFile(ed, file), &why); };
                  return modelcmd::Compare(mr->mesh, c.params(), scale, load);
              }, {code::NotFound, code::InvalidParams, code::Failed}));

    r.Add(EditorCommand("model.inspect", "Judge a whole model in one call (an object and the part objects under it) and answer a short score card: the overall score 0..1 and the problems in order of how much they matter (broken, off, polish), each with where it is by part and the command that fixes it. It runs the health check with the high-detail and shape rows (thin walls, tiny pieces, shading breaks, picture detail), the real sizes for 'as', the share of four-sided faces, the outlines from the front, side and top (against 'references' when given), the picture wrap and slots, the triangle budget, the levels of detail and how far the lowest strays from the full model, the collision shapes' fit and the pivot. Changes nothing.",
              {Arg("object", ParamType::String, "The model: its id (GUID), a path such as Parent/Child, or a unique name.", true),
               Arg("as", ParamType::String, "Judge its sizes as this real thing (chair, car, tree ...; model.template.list lists the words)."),
               ArgDefault("budget", ParamType::Integer, "The triangle budget.", Value::Num(20000)),
               ArgDefault("open", ParamType::Boolean, "The model is meant to be open (clothing, a leaf card): open edges are fine.", Value::Boolean(false)),
               Arg("references", ParamType::Object, "Outlines to match: {front, side, top}, each rows of text ('#' where the object is)."),
               ArgChoice("detail", {"brief", "normal", "full"}, "brief: the score, counts and the three worst problems (a few hundred characters). normal: every problem with its text, each measure and the facts. full: also each side's outline as text.", "brief")},
              "{score, ok, broken, off, polish, problems: [{code, where, fix, count, text}], size, triangles, more | card, facts, views}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
                  if (!g) return Fail(e);
                  Inspection in;
                  const int detail = DetailLevel(c.Str("detail", "brief"));
                  Result r = InspectModel(c, ed, g, c.params(), detail, in);
                  if (!r.ok) return r;
                  return Result::Ok(CardJson(in, detail));
              }, {code::NotFound, code::InvalidParams}));

    r.Add(EditorCommand("model.fix", "Fix a whole model's safe problems in one call and ONE undo step, in this order on every part: repair (join corners, remove flat and doubled faces, turn faces out, fill holes, cut parts that pass through each other where that leaves it sound), shade by angle where smooth shading crosses a hard edge, give slots with no colour the part's colour, unwrap again where the picture wrap is missing or stretched, levels of detail, tighter collision shapes, and a one-object model's pivot to the middle of its bottom. It answers model.inspect's brief card before and after, what it did, and what it would not change and why (sizes, outlines, thin walls, tiny pieces and the budget are design choices).",
              {Arg("object", ParamType::String, "The model: its id (GUID), a path such as Parent/Child, or a unique name.", true),
               Arg("as", ParamType::String, "Judge its sizes as this real thing (for the before and after cards)."),
               ArgDefault("budget", ParamType::Integer, "The triangle budget (for the cards).", Value::Num(20000)),
               ArgDefault("open", ParamType::Boolean, "The model is meant to be open (clothing, a leaf card): holes are left alone.", Value::Boolean(false)),
               Arg("skip", ParamType::Array, "Fixes to leave out: any of repair, shading, slots, unwrap, lods, collision, pivot."),
               ArgDefault("dryRun", ParamType::Boolean, "Only say what it would do.", Value::Boolean(false))},
              "{done: [{fix, where, what}], notDone: [{fix, where, why}], before, after, dryRun}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
                  if (!g) return Fail(e);
                  return FixModel(c, ed, g, c.Bool("dryRun", false));
              }, {code::NotFound, code::InvalidParams, code::Refused}, "Fix Model"));
}

} // namespace oked::automation
