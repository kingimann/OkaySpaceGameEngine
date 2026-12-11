// AutomationModelGeometry.cpp: cutting and joining models with the exact boolean (model.cut, model.join), and solids
// blended from simple shapes as a volume (model.blob).
// Part of the modeling commands (model.*); the shared helpers are in AutomationModelKit.hpp. Both commands run the one
// "boolean" row of the ModelOps table (Modeling/Boolean.hpp underneath), so they cut exactly as model.apply does; they
// only add what a person would do around it: make the cutter from a shape, name the part the cut faces belong to, and
// switch the used-up objects off. Our own code and names.
#include "AutomationModelKit.hpp"
#include "okay/Modeling/Volume.hpp"

namespace oked::automation {
namespace {

// The cutter: another object where it stands ("with"), or a shape made here in the object's own space ("shape").
std::unique_ptr<Mesh> CutterFor(Call& c, EditorState& ed, GameObject* g, std::string& name, Result& refused) {
    const bool hasWith = c.Has("with"), hasShape = c.Has("shape");
    if (hasWith == hasShape) { refused = Bad("Give the cutter as 'with' (an object) or as 'shape' (a shape to make), one of the two."); return nullptr; }
    if (hasWith) {
        name = c.Str("with");
        std::string why;
        auto m = MeshWhereItStands(ed, name, g, why);
        if (!m) refused = Result::Fail(code::NotFound, why);
        return m;
    }
    const Value* sp = c.Get("shape");
    if (!sp || !sp->IsObject()) { refused = Bad("'shape' is an object like model.shape's settings, with 'position' and 'rotation' in the object's own space."); return nullptr; }
    auto m = std::make_unique<Mesh>();
    const Result made = modelcmd::Shape(*sp, *m);
    if (!made.ok) { refused = made; return nullptr; }
    Vec3 rot{0, 0, 0}, pos{0, 0, 0};
    if (const Value* r = sp->Get("rotation"); r && !r->IsNull() && !ReadVec3(r, rot)) { refused = Bad("'shape.rotation' is [x, y, z] in degrees."); return nullptr; }
    if (const Value* p = sp->Get("position"); p && !p->IsNull() && !ReadVec3(p, pos)) { refused = Bad("'shape.position' is [x, y, z] in the object's own units."); return nullptr; }
    if (rot.x != 0 || rot.y != 0 || rot.z != 0) m->RotateVerts(rot);
    for (Vec3& v : m->vertices) v += pos;
    const Value* k = sp->Get("kind");
    name = k && k->IsString() ? k->string : std::string("box");
    return m;
}

Value Answer(const okay::modeling::ModelOpResult& r, const Mesh& mesh) {
    const om::MeshCheckReport rep = om::CheckMesh(mesh);
    return Value::Obj().Set("message", Value::Str(r.message)).Set("triangles", Value::Num(mesh.TriangleCount()))
        .Set("summary", Value::Str(om::SummariseMesh(mesh).Text())).Set("problems", ProblemsJson(rep, false));
}

// One shape of model.blob.
bool ReadVolumeStep(const Value& v, om::VolumeStep& s, std::string& why) {
    if (!v.IsObject()) { why = "Each shape is an object {kind, ...}."; return false; }
    if (!OnlyKeys(v, {"kind", "blend", "smooth", "position", "end", "size", "radius", "radius2", "height", "rounding", "rotation"}, "a shape", why)) return false;
    const Value* k = v.Get("kind");
    const std::string kind = k && k->IsString() ? k->string : std::string();
    static const std::pair<const char*, om::VolumeShapeKind> kinds[] = {{"sphere", om::VolumeShapeKind::Sphere}, {"capsule", om::VolumeShapeKind::Capsule}, {"box", om::VolumeShapeKind::Box},
        {"cylinder", om::VolumeShapeKind::Cylinder}, {"cone", om::VolumeShapeKind::Cone}, {"torus", om::VolumeShapeKind::Torus}};
    bool found = false;
    for (const auto& kv : kinds) if (kind == kv.first) { s.shape.kind = kv.second; found = true; }
    if (!found) { why = "A shape's 'kind' is sphere, capsule, box, cylinder, cone or torus."; return false; }
    const Value* b = v.Get("blend");
    const std::string blend = b && b->IsString() ? b->string : std::string("add");
    if (blend == "add") s.blend = om::VolumeBlend::Add;
    else if (blend == "subtract") s.blend = om::VolumeBlend::Subtract;
    else if (blend == "intersect") s.blend = om::VolumeBlend::Intersect;
    else { why = "A shape's 'blend' is add, subtract or intersect."; return false; }
    auto num = [&](const char* name, float& out, double lo, double hi) {
        const Value* x = v.Get(name);
        if (!x || x->IsNull()) return true;
        double n = 0;
        if (!FiniteNumber(x, n) || n < lo || n > hi) { why = std::string("A shape's '") + name + "' is a number from " + std::to_string((int)lo) + " to " + std::to_string((int)hi) + "."; return false; }
        out = (float)n;
        return true;
    };
    auto vec = [&](const char* name, Vec3& out) {
        const Value* x = v.Get(name);
        if (!x || x->IsNull()) return true;
        if (!ReadVec3(x, out)) { why = std::string("A shape's '") + name + "' is [x, y, z]."; return false; }
        return true;
    };
    return num("smooth", s.smooth, 0, 1000) && num("radius", s.shape.radius, 0, 10000) && num("radius2", s.shape.radius2, 0, 10000) &&
           num("height", s.shape.height, 0, 10000) && num("rounding", s.shape.rounding, 0, 10000) &&
           vec("position", s.shape.position) && vec("end", s.shape.end) && vec("size", s.shape.size) && vec("rotation", s.shape.rotation);
}

} // namespace

void modelkit::AddModelGeometryCommands(ModelCommandAdder& r) {
    r.Add(EditorCommand("model.cut", "Cut a hole, a slot or a pocket out of an object's model with an exact boolean: the faces are cut along the exact lines where the cutter crosses them, flat faces stay flat, picture wrap, slots and parts are kept, and the result is closed when both were closed. The cutter is another object where it stands ('with', switched off afterwards unless keepCutter) or a shape made for the cut ('shape': model.shape's settings plus position and rotation in the object's own space). One undo step.",
              {kObject, Arg("with", ParamType::String, "The cutter: another object, used where it stands."),
               Arg("shape", ParamType::Object, "The cutter as a shape: {kind, width, height, depth, radius, sides, ..., position: [x,y,z], rotation: [x,y,z] degrees}, in the object's own space. Example: a bolt hole {kind: \"cylinder\", radius: 0.01, height: 0.2, position: [0.1, 0.45, 0.1]}."),
               ArgChoice("operation", {"cut", "overlap"}, "cut: remove the cutter's volume. overlap: keep only where the two overlap.", "cut"),
               Arg("part", ParamType::String, "The part the faces made by the cutter (the hole's walls) belong to (default: the cutter's name or kind)."),
               ArgDefault("keepCutter", ParamType::Boolean, "Leave the 'with' object switched on.", Value::Boolean(false))},
              "{message, triangles, summary, problems}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  std::string cutterName;
                  std::unique_ptr<Mesh> cutter = CutterFor(c, ed, g, cutterName, refused);
                  if (!cutter) return refused;
                  cutter->SetWholePart(c.Str("part", cutterName));
                  const std::string op = c.Str("operation", "cut");
                  const om::ModelOpResult res = om::RunModelOp(mr->mesh, "boolean", om::ModelOpArgs().Set("operation", op == "overlap" ? "overlap" : "cut").With(*cutter));
                  if (!res.ok) return Result::Fail(code::Failed, res.message);
                  MeshChanged(mr, g);
                  if (c.Has("with") && !c.Bool("keepCutter", false)) {
                      Error e;
                      if (GameObject* og = okay::automation::FindObject(ed.scene(), cutterName, e)) og->active = false;
                  }
                  return Result::Ok(Answer(res, mr->mesh));
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.join", "Join other objects' models onto an object's model with an exact boolean union: where they pass into each other the faces are cut along the exact crossing lines and the faces inside are removed, so the result is one closed skin (when each was closed) with no faces passing through each other. Each joined model's faces keep their part (or go into a part named after its object). The joined objects are switched off unless keepOthers. One undo step.",
              {kObject, Arg("with", ParamType::Array, "The objects to join on (names, paths or ids), used where they stand.", true),
               ArgDefault("keepOthers", ParamType::Boolean, "Leave the joined objects switched on.", Value::Boolean(false))},
              "{message, joined, triangles, summary, problems}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  const Value* list = c.Get("with");
                  std::vector<std::string> names;
                  if (list && list->IsString()) names.push_back(list->string);
                  else if (list && list->IsArray()) for (const Value& v : list->array) if (v.IsString()) names.push_back(v.string);
                  if (names.empty() || names.size() > 64) return Bad("'with' is a list of 1 to 64 objects.");
                  std::vector<std::unique_ptr<Mesh>> others;
                  for (const std::string& n : names) {
                      std::string why;
                      auto m = MeshWhereItStands(ed, n, g, why);
                      if (!m) return Result::Fail(code::NotFound, why);
                      if (!m->HasParts()) m->SetWholePart(n);
                      others.push_back(std::move(m));
                  }
                  Mesh work = mr->mesh;
                  om::ModelOpResult last;
                  for (std::size_t i = 0; i < others.size(); ++i) {
                      last = om::RunModelOp(work, "boolean", om::ModelOpArgs().Set("operation", "join").With(*others[i]));
                      if (!last.ok) return Result::Fail(code::Failed, "Joining " + names[i] + ": " + last.message);
                  }
                  mr->mesh = std::move(work);
                  MeshChanged(mr, g);
                  if (!c.Bool("keepOthers", false))
                      for (const std::string& n : names) {
                          Error e;
                          if (GameObject* og = okay::automation::FindObject(ed.scene(), n, e); og && og != g) og->active = false;
                      }
                  Value out = Answer(last, mr->mesh);
                  out.Set("joined", Value::Num((double)names.size()));
                  return Result::Ok(std::move(out));
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));
    r.Add(EditorCommand("model.blob", "Make a new object from simple shapes blended into one smooth solid (a volume, signed distances): spheres, capsules, boxes, cylinders, cones and tori are added, cut away or overlapped in order, each with a blend radius that rounds the join. Good for creatures, rocks, cushions and organic blocks (a dog from 20 capsules and spheres in one call). The surface is closed and two-manifold; sharp keeps flat sides and edges sharp, smooth rounds them.",
              {Arg("shapes", ParamType::Array, "1 to 64 shapes in order: {kind: sphere|capsule|box|cylinder|cone|torus, blend: add|subtract|intersect (default add), smooth: blend radius, position: [x,y,z] (capsule and cone: one end), end: [x,y,z] (the other end), size: [w,h,d] (box), radius, radius2 (cone: at the end; torus: the tube), height (cylinder), rounding (box, cylinder edges), rotation: [x,y,z] degrees}.", true),
               Arg("cell", ParamType::Number, "The grid's cell size in units (default: 1/100 of the shape's longest side; at most 384 cells a side)."),
               ArgChoice("mode", {"sharp", "smooth"}, "sharp: flat sides, edges and corners stay sharp (dual contouring). smooth: rounded everywhere.", "sharp"),
               Arg("name", ParamType::String, "The object's name (default Blob)."),
               Arg("parent", ParamType::String, "Put it under this object."),
               Arg("position", ParamType::Vec3, "Its local position (default: on clear ground near the view).")},
              "{id, name, path, components, triangles, cell, summary}", flag::Undoable, [](Call& c, EditorState& ed) {
                  const Value* list = c.Get("shapes");
                  if (!list || !list->IsArray() || list->array.empty() || list->array.size() > 64) return Bad("'shapes' is a list of 1 to 64 shapes.");
                  std::vector<om::VolumeStep> steps;
                  for (const Value& v : list->array) {
                      om::VolumeStep st;
                      std::string why;
                      if (!ReadVolumeStep(v, st, why)) return Bad(why);
                      steps.push_back(st);
                  }
                  om::VolumeOptions o;
                  o.sharp = c.Str("mode", "sharp") != "smooth";
                  if (c.Has("cell")) {
                      double cell = 0;
                      if (!FiniteNumber(c.Get("cell"), cell) || cell < 0.0005 || cell > 100) return Bad("'cell' is a size from 0.0005 to 100 units.");
                      o.cell = (float)cell;
                  } else {
                      Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
                      for (const auto& st : steps) {
                          Vec3 a, b;
                          st.shape.Bounds(a, b);
                          lo = Vec3{std::min(lo.x, a.x), std::min(lo.y, a.y), std::min(lo.z, a.z)};
                          hi = Vec3{std::max(hi.x, b.x), std::max(hi.y, b.y), std::max(hi.z, b.z)};
                      }
                      const Vec3 e = hi - lo;
                      o.cell = std::max(0.0005f, std::max(e.x, std::max(e.y, e.z)) / 100.0f);
                  }
                  om::VolumeReport rep;
                  Mesh mesh = om::BuildVolume(steps, o, &rep);
                  if (mesh.triangles.empty()) return Result::Fail(code::Failed, rep.note.empty() ? std::string("The shapes leave nothing (the first shape must add).") : rep.note);
                  const int tris = mesh.TriangleCount();
                  GameObject* go = nullptr;
                  const Result placed = PlaceMadeObject(c, ed, std::move(mesh), "Blob", &go);
                  if (!placed.ok) return placed;
                  Value out = okay::automation::ObjectSummary(*go);
                  out.Set("triangles", Value::Num(tris)).Set("cell", R3(rep.cell));
                  if (auto* mr = go->GetComponent<okay::MeshRenderer>()) out.Set("summary", Value::Str(om::SummariseMesh(mr->mesh).Text()));
                  return Result::Ok(std::move(out));
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));
}

} // namespace oked::automation
