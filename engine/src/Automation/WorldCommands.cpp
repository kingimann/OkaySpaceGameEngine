// World Building as automation commands: thin wrappers over okay/Scene/WorldBuild.hpp (the engine functions scripts and
// a rule-based generator call directly), plus the scene's sky / fog / base light (Scene::RenderSettings) and the Scene
// view's camera (Host::EditorView / SetEditorView).
//   world.objects        the scene read back compactly (rows, paged, filtered)
//   world.bounds         one object's box, and how it sits on the ground
//   world.ground         the ground's height, slope and water at points
//   world.distance       the gap between two objects
//   world.place          many objects in one call and one undo step
//   world.snap_to_ground rest objects on the ground
//   world.scatter        plant a nature shape over a terrain (the Terrain inspector's Scatter)
//   world.check / fix    floating, sunk, overlapping, on a steep slope, under water, on a road; fix settles what can be settled
//   world.terrain        make a terrain, or reshape a whole one (generate, erode, terrace, smooth, fit a height range)
//   world.water          make a water surface from a preset
//   world.road           a road or path along points that lies on the ground
//   world.building       a building from parts (walls, door, windows, roof) as one object
//   world.street         buildings along a road, every door facing it
//   world.lighting       the sun, the base light and how dark or blown out the picture is, with advice
//   world.build          several building commands in one call and one undo step
//   scene.environment    read or set the sky, fog and base light
//   view.get / view.set  the Scene view's camera: an eye and a target, or an object / box framed from a named side
// Results are kept small on purpose (numbers to two decimals, rows instead of one object per field, paging): the
// caller is often a language model with a limited context. Our own code.
#include "okay/Automation/Automation.hpp"

#include "okay/Components/Terrain.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/WorldBuild.hpp"
#include "okay/Testing/Regression.hpp"   // world.lighting looks at a small picture

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace okay::automation {

using json::Value;

/// A colour: "#rrggbb" / "#rrggbbaa", [r, g, b(, a)] or {r, g, b(, a)} with parts from 0 to 1 (Automation.hpp).
bool ReadColor(const Value& v, Color& out) {
    if (v.IsString()) {
        std::string s = v.string;
        if (!s.empty() && s[0] == '#') s.erase(0, 1);
        if (s.size() != 6 && s.size() != 8) return false;
        for (char ch : s) if (!std::isxdigit((unsigned char)ch)) return false;
        auto byte = [&](std::size_t i) { return (int)std::strtol(s.substr(i, 2).c_str(), nullptr, 16); };
        out = Color::FromBytes(byte(0), byte(2), byte(4), s.size() == 8 ? byte(6) : 255);
        return true;
    }
    float f[4] = {0, 0, 0, 1};
    const char* keys[4] = {"r", "g", "b", "a"};
    if (v.IsArray()) {
        if (v.array.size() != 3 && v.array.size() != 4) return false;
        for (std::size_t i = 0; i < v.array.size(); ++i) { if (!v.array[i].IsNumber()) return false; f[i] = (float)v.array[i].number; }
    } else if (v.IsObject()) {
        for (int i = 0; i < 4; ++i) {
            const Value* c = v.Get(keys[i]);
            if (!c) { if (i < 3) return false; continue; }
            if (!c->IsNumber()) return false;
            f[i] = (float)c->number;
        }
    } else return false;
    for (float x : f) if (!std::isfinite(x) || x < 0.0f || x > 1.0f) return false;
    out = Color{f[0], f[1], f[2], f[3]};
    return true;
}
/// "#rrggbb" (Automation.hpp).
Value ColorJson(const Color& c) {
    char buf[16];
    auto b = [](float v) { return (int)std::lround(std::min(1.0f, std::max(0.0f, v)) * 255.0f); };
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", b(c.r), b(c.g), b(c.b));
    return Value::Str(buf);
}

namespace {

double R2(float v) { return std::isfinite(v) ? std::round((double)v * 100.0) / 100.0 : 0.0; }
Value Arr3(const Vec3& v) { Value a = Value::Arr(); a.Push(Value::Num(R2(v.x))); a.Push(Value::Num(R2(v.y))); a.Push(Value::Num(R2(v.z))); return a; }
Value BoxJson(const Bounds& b) {
    if (b.IsEmpty()) return Value();
    return Value::Obj().Set("min", Arr3(b.Min())).Set("max", Arr3(b.Max())).Set("size", Arr3(b.Size()));
}

bool ReadVec(const Value& v, Vec3& out) {
    float f[3];
    if (!JsonToVec3(v, f)) return false;
    out = Vec3{f[0], f[1], f[2]};
    return true;
}

const Param kObject = Arg("object", ParamType::String, "The object: its id (GUID), a path such as Parent/Child, or a unique name.", true);

/// Objects named by a parameter that is a list of ids, paths or names.
bool ReadObjects(Call& c, const char* name, std::vector<GameObject*>& out, Result& fail) {
    const Value* list = c.Get(name);
    if (!list) return true;
    for (const Value& v : list->array) {
        if (!v.IsString()) { fail = Result::Fail(code::InvalidParams, std::string(name) + " holds ids, paths or names (text)."); return false; }
        Error e;
        GameObject* g = FindObject(c.scene(), v.string, e);
        if (!g) { fail = Fail(e); return false; }
        out.push_back(g);
    }
    return true;
}

/// A box: {"min":[x,y,z],"max":[x,y,z]} (corners in any order).
bool ReadBox(const Value& v, Bounds& out) {
    if (!v.IsObject() || !v.Get("min") || !v.Get("max")) return false;
    Vec3 a, b;
    if (!ReadVec(*v.Get("min"), a) || !ReadVec(*v.Get("max"), b)) return false;
    out = Bounds::FromMinMax(Vec3{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}, Vec3{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)});
    return true;
}

/// Points on the ground plane: [[x, z], [x, y, z], {"x":..,"z":..}, ...]. False with `why` for a bad one.
bool ReadPoints(const Value& list, std::vector<Vec3>& out, std::string& why) {
    for (std::size_t i = 0; i < list.array.size(); ++i) {
        const Value& p = list.array[i];
        const Value* x = nullptr; const Value* y = nullptr; const Value* z = nullptr;
        if (p.IsArray() && (p.array.size() == 2 || p.array.size() == 3)) { x = &p.array[0]; z = &p.array[p.array.size() - 1]; if (p.array.size() == 3) y = &p.array[1]; }
        else if (p.IsObject()) { x = p.Get("x"); y = p.Get("y"); z = p.Get("z"); }
        auto ok = [](const Value* v) { return v && v->IsNumber() && std::isfinite((float)v->number); };
        if (!ok(x) || !ok(z) || (y && !ok(y))) { why = "Point " + std::to_string(i) + " is not [x, z], [x, y, z] or {\"x\":..,\"z\":..} with finite numbers."; return false; }
        out.push_back(Vec3{(float)x->number, y ? (float)y->number : 0.0f, (float)z->number});
    }
    return true;
}

/// An optional colour parameter: false with `fail` set when it is given and is not a colour.
bool ColorParam(Call& c, const char* name, bool& has, Color& out, Result& fail) {
    const Value* v = c.Get(name);
    if (!v || v->IsNull()) return true;
    if (!ReadColor(*v, out)) { fail = Result::Fail(code::InvalidParams, std::string(name) + " is \"#rrggbb\" or [r, g, b] with parts from 0 to 1."); return false; }
    has = true;
    return true;
}

/// An optional parent object: an existing one, or a new empty object with that name.
GameObject* ParentParam(Call& c, Result& fail, bool& failed) {
    failed = false;
    if (!c.Has("parent")) return nullptr;
    Error e;
    GameObject* p = FindObject(c.scene(), c.Str("parent"), e);
    if (!p && e.code == code::Ambiguous) { fail = Fail(e); failed = true; return nullptr; }
    return p ? p : c.scene().CreateGameObject(c.Str("parent"));
}

Value BuildingJson(const world::BuildingResult& b) {
    return Value::Obj().Set("path", Value::Str(b.building ? b.building->Path() : std::string())).Set("parts", Value::Num(b.parts)).Set("box", BoxJson(b.box))
        .Set("door", Arr3(b.door)).Set("doorFacing", Arr3(b.doorFacing));
}

/// A building's options from a command's parameters (world.building and world.street share them).
bool BuildingParams(Call& c, world::BuildingOptions& o, Result& fail) {
    if (c.Has("name")) o.name = c.Str("name");
    o.width = (float)c.Num("width", o.width);
    o.depth = (float)c.Num("depth", o.depth);
    o.floors = (int)std::max<long long>(-1, std::min<long long>(1000, c.Int("floors", o.floors)));
    o.floorHeight = (float)c.Num("floorHeight", o.floorHeight);
    o.roof = c.Str("roof", o.roof);
    o.windows = c.Bool("windows", o.windows);
    if (!ColorParam(c, "wallColor", o.hasWallColor, o.wallColor, fail) || !ColorParam(c, "roofColor", o.hasRoofColor, o.roofColor, fail)) return false;
    return true;
}

std::vector<Param> BuildingArgs() {
    return {ArgDefault("width", ParamType::Number, "Along the door's wall, metres (3 to 100).", Value::Num(8)),
            ArgDefault("depth", ParamType::Number, "From the door's wall to the back, metres (3 to 100).", Value::Num(6)),
            ArgDefault("floors", ParamType::Integer, "1 to 30.", Value::Num(1)),
            ArgDefault("floorHeight", ParamType::Number, "Metres per floor (2.4 to 8).", Value::Num(3)),
            ArgChoice("roof", {"gable", "hip", "flat"}, "gable: two slopes; hip: four slopes; flat.", "gable"),
            ArgDefault("windows", ParamType::Boolean, "A row of windows on every wall of every floor.", Value::Boolean(true)),
            Arg("wallColor", ParamType::Any, "\"#rrggbb\" (default: a light plaster)."),
            Arg("roofColor", ParamType::Any, "\"#rrggbb\" (default: a tile red).")};
}

Value IssueJson(const world::Issue& i) {
    Value j = Value::Obj();
    j.Set("problem", Value::Str(world::ProblemName(i.problem)));
    j.Set("object", Value::Str(i.object ? i.object->Path() : std::string()));
    if (i.other && (i.problem == world::Problem::Overlap || i.problem == world::Problem::OnRoad)) j.Set("other", Value::Str(i.other->Path()));
    j.Set("amount", Value::Num(R2(i.amount)));
    if (i.fixable) j.Set("fixable", Value::Boolean(true));
    j.Set("message", Value::Str(i.message));
    return j;
}

world::CheckOptions CheckOptionsOf(Call& c) {
    world::CheckOptions o;
    o.under = c.Str("under");
    o.floatTolerance = (float)std::min(1000.0, std::max(0.0, c.Num("floatTolerance", o.floatTolerance)));
    o.sinkTolerance = (float)std::min(1000.0, std::max(0.0, c.Num("sinkTolerance", o.sinkTolerance)));
    o.overlapTolerance = (float)std::min(1000.0, std::max(0.0, c.Num("overlapTolerance", o.overlapTolerance)));
    o.maxSlopeDegrees = (float)std::min(90.0, std::max(0.0, c.Num("maxSlope", o.maxSlopeDegrees)));
    o.maxIssues = (std::size_t)std::min<long long>(1000, std::max<long long>(1, c.Int("max", 100)));
    return o;
}
Value ReportJson(const world::CheckReport& rep) {
    Value counts = Value::Obj();
    for (int p = 0; p < world::kProblemCount; ++p) if (rep.counts[p]) counts.Set(world::ProblemName((world::Problem)p), Value::Num((double)rep.counts[p]));
    Value issues = Value::Arr();
    for (const world::Issue& i : rep.issues) issues.Push(IssueJson(i));
    return Value::Obj().Set("ok", Value::Boolean(rep.Total() == 0)).Set("checked", Value::Num((double)rep.checked)).Set("problems", Value::Num((double)rep.Total()))
        .Set("counts", std::move(counts)).Set("listed", Value::Num((double)rep.issues.size())).Set("issues", std::move(issues));
}
std::vector<Param> CheckParams() {
    return {Arg("under", ParamType::String, "Only objects below this one (default: the whole scene)."),
            ArgDefault("floatTolerance", ParamType::Number, "Higher above the ground than this (metres) is floating.", Value::Num(0.15)),
            ArgDefault("sinkTolerance", ParamType::Number, "Deeper in the ground than this (metres, and a quarter of its height) is sunk.", Value::Num(0.25)),
            ArgDefault("overlapTolerance", ParamType::Number, "Boxes deeper inside each other than this (metres) overlap.", Value::Num(0.2)),
            ArgDefault("maxSlope", ParamType::Number, "Buildings on ground steeper than this (degrees) are reported.", Value::Num(30)),
            ArgDefault("max", ParamType::Integer, "List at most this many issues (the counts cover all of them).", Value::Num(100))};
}

// ---- world.* -----------------------------------------------------------------------------------------------------------

void AddWorld(Registry& r) {
    r.Add(MakeCommand("world.objects", "The scene read back in a compact form for building and checking a level: one row per object with its path, kind, world position, rotation and the size of its box. Filter by name, kind, parent or a box; page with offset and limit. Use this instead of scene.hierarchy on a big scene.",
              {Arg("name", ParamType::String, "Only objects whose name contains this (any case)."),
               Arg("kind", ParamType::String, "Only this kind: a shape's name (Tree, House, Cube) or Terrain, Water, Light, Camera, Mesh, Group, Empty."),
               Arg("under", ParamType::String, "Only objects below this one."),
               Arg("boxMin", ParamType::Vec3, "With boxMax: only objects that touch this box (world)."), Arg("boxMax", ParamType::Vec3, "See boxMin."),
               ArgDefault("roots", ParamType::Boolean, "Only the top level (of the scene, or of `under`).", Value::Boolean(false)),
               ArgDefault("offset", ParamType::Integer, "Skip this many matches.", Value::Num(0)),
               ArgDefault("limit", ParamType::Integer, "At most this many rows (1 to 500).", Value::Num(100)),
               ArgDefault("ids", ParamType::Boolean, "Add each object's id (GUID) as a last column.", Value::Boolean(false))},
              "{total, offset, count, more, box: {min, max, size}, columns, rows: [[path, kind, [x,y,z], [rx,ry,rz], [w,h,d] or null, children]]}", 0, [](Call& c) {
                  world::ListFilter f;
                  f.nameContains = c.Str("name");
                  f.kind = c.Str("kind");
                  f.under = c.Str("under");
                  f.rootsOnly = c.Bool("roots", false);
                  if (c.Has("boxMin") != c.Has("boxMax")) return Result::Fail(code::InvalidParams, "Give both boxMin and boxMax.");
                  if (c.Has("boxMin")) {
                      float a[3], b[3];
                      c.Vec("boxMin", a); c.Vec("boxMax", b);
                      f.useBox = true;
                      f.boxMin = Vec3{std::min(a[0], b[0]), std::min(a[1], b[1]), std::min(a[2], b[2])};
                      f.boxMax = Vec3{std::max(a[0], b[0]), std::max(a[1], b[1]), std::max(a[2], b[2])};
                  }
                  f.offset = (std::size_t)std::max<long long>(0, c.Int("offset", 0));
                  f.limit = (std::size_t)std::min<long long>(500, std::max<long long>(1, c.Int("limit", 100)));
                  if (!f.under.empty()) { Error e; if (!FindObject(c.scene(), f.under, e)) return Fail(e); }
                  const bool ids = c.Bool("ids", false);
                  const world::ListResult res = world::ListObjects(c.scene(), f);
                  Value rows = Value::Arr();
                  for (const world::ObjectBrief& o : res.objects) {
                      Value row = Value::Arr();
                      row.Push(Value::Str(o.path));
                      row.Push(Value::Str(o.kind));
                      row.Push(Arr3(o.position));
                      row.Push(Arr3(o.rotation));
                      row.Push(o.box.IsEmpty() ? Value() : Arr3(o.box.Size()));
                      row.Push(Value::Num(o.children));
                      if (ids) row.Push(Value::Str(o.id));
                      rows.Push(std::move(row));
                  }
                  Value cols = Value::Arr();
                  for (const char* n : {"path", "kind", "position", "rotation", "size", "children"}) cols.Push(Value::Str(n));
                  if (ids) cols.Push(Value::Str("id"));
                  const std::size_t shown = res.objects.size();
                  return Result::Ok(Value::Obj().Set("total", Value::Num((double)res.total)).Set("offset", Value::Num((double)f.offset)).Set("count", Value::Num((double)shown))
                                        .Set("more", Value::Boolean(f.offset + shown < res.total)).Set("box", BoxJson(res.box)).Set("columns", std::move(cols)).Set("rows", std::move(rows)));
              }, {code::NotFound, code::Ambiguous}));

    r.Add(MakeCommand("world.bounds", "An object's world box (with what is below it): its lowest and highest corner, size and centre, and how it sits on the ground under it (the gap: above 0 it floats, below 0 it is sunk).",
              {kObject}, "{min, max, size, center, ground: {height, gap, slope, underWater}}", 0, [](Call& c) {
                  Error e;
                  GameObject* g = FindObject(c.scene(), c.Str("object"), e);
                  if (!g) return Fail(e);
                  const Bounds b = world::ObjectBounds(*g);
                  Value v = Value::Obj();
                  const Vec3 pos = g->transform ? g->transform->Position() : Vec3{0, 0, 0};
                  if (b.IsEmpty()) v.Set("size", Value()).Set("center", Arr3(pos));
                  else v.Set("min", Arr3(b.Min())).Set("max", Arr3(b.Max())).Set("size", Arr3(b.Size())).Set("center", Arr3(b.center));
                  const Vec3 at = b.IsEmpty() ? pos : b.center;
                  const world::GroundHit gh = world::GroundAt(c.scene(), at.x, at.z, g);
                  if (gh.hit) {
                      Value gr = Value::Obj().Set("height", Value::Num(R2(gh.height))).Set("gap", Value::Num(R2((b.IsEmpty() ? pos.y : b.Min().y) - gh.height)))
                                     .Set("slope", Value::Num(R2(gh.slopeDegrees)));
                      if (gh.underWater) gr.Set("underWater", Value::Boolean(true)).Set("waterHeight", Value::Num(R2(gh.waterHeight)));
                      v.Set("ground", std::move(gr));
                  } else v.Set("ground", Value());
                  return Result::Ok(std::move(v));
              }, {code::NotFound, code::Ambiguous}));

    r.Add(MakeCommand("world.ground", "The ground at points: its height (world Y), slope in degrees, what it is, and whether water covers it. Ask before placing things on a terrain.",
              {Arg("points", ParamType::Array, "Where: [[x, z], ...] or [{\"x\":..,\"z\":..}, ...] (at most 500).", true)},
              "{points: [[x, z, height or null, slope, waterHeight or null]], hits}", 0, [](Call& c) {
                  const Value& pts = *c.Get("points");
                  if (pts.array.empty() || pts.array.size() > 500) return Result::Fail(code::InvalidParams, "Give 1 to 500 points.");
                  Value out = Value::Arr();
                  int hits = 0;
                  for (const Value& p : pts.array) {
                      const Value* x = nullptr; const Value* z = nullptr;
                      if (p.IsArray() && p.array.size() >= 2) { x = &p.array[0]; z = &p.array[p.array.size() - 1]; }
                      else if (p.IsObject()) { x = p.Get("x"); z = p.Get("z"); }
                      if (!x || !z || !x->IsNumber() || !z->IsNumber() || !std::isfinite((float)x->number) || !std::isfinite((float)z->number))
                          return Result::Fail(code::InvalidParams, "A point is [x, z] or {\"x\":..,\"z\":..} with finite numbers.");
                      const world::GroundHit g = world::GroundAt(c.scene(), (float)x->number, (float)z->number);
                      Value row = Value::Arr();
                      row.Push(Value::Num(R2((float)x->number)));
                      row.Push(Value::Num(R2((float)z->number)));
                      row.Push(g.hit ? Value::Num(R2(g.height)) : Value());
                      row.Push(Value::Num(g.hit ? R2(g.slopeDegrees) : 0.0));
                      row.Push(g.underWater ? Value::Num(R2(g.waterHeight)) : Value());
                      if (g.hit) ++hits;
                      out.Push(std::move(row));
                  }
                  return Result::Ok(Value::Obj().Set("points", std::move(out)).Set("hits", Value::Num(hits)));
              }));

    r.Add(MakeCommand("world.distance", "The gap in metres between two objects' boxes (0 when they touch or overlap) and how deep they overlap.",
              {Arg("a", ParamType::String, "One object.", true), Arg("b", ParamType::String, "The other.", true)},
              "{distance, overlap}", 0, [](Call& c) {
                  Error e;
                  GameObject* a = FindObject(c.scene(), c.Str("a"), e);
                  if (!a) return Fail(e);
                  GameObject* b = FindObject(c.scene(), c.Str("b"), e);
                  if (!b) return Fail(e);
                  return Result::Ok(Value::Obj().Set("distance", Value::Num(R2(world::Distance(*a, *b))))
                                        .Set("overlap", Value::Num(R2(world::OverlapDepth(world::ObjectBounds(*a), world::ObjectBounds(*b))))));
              }, {code::NotFound, code::Ambiguous}));

    r.Add(MakeCommand("world.place", "Make many objects in one call and one undo step: ready-made shapes (object.kinds and the registry list them with their sizes), lights, empty objects and prefab files, each with a position, rotation, scale and colour. onGround rests each one on the ground under it. A bad item is skipped and reported; the others are made.",
              {Arg("items", ParamType::Array, "What to make: [{\"kind\":\"mesh:Tree\", \"name\":\"Oak 1\", \"position\":[x,y,z], \"rotation\":[rx,ry,rz] (degrees), \"scale\":[sx,sy,sz] or a number, \"color\":\"#rrggbb\", \"onGround\":true}, ...] (at most 2000). kind is a kind id or a .okayprefab file; with onGround, position's y is the lift above the ground.", true),
               Arg("parent", ParamType::String, "Put them all under this object (made as an empty object with this name when there is none)."),
               ArgDefault("onGround", ParamType::Boolean, "The default for items that do not say.", Value::Boolean(false))},
              "{placed, failed, parent, objects: [path or null], errors: [text], box}", flag::Undoable, [](Call& c) {
                  const Value& list = *c.Get("items");
                  if (list.array.empty() || list.array.size() > 2000) return Result::Fail(code::InvalidParams, "Give 1 to 2000 items.");
                  GameObject* parent = nullptr;
                  if (c.Has("parent")) {
                      Error e;
                      parent = FindObject(c.scene(), c.Str("parent"), e);
                      if (!parent && e.code == code::Ambiguous) return Fail(e);
                  }
                  const bool defGround = c.Bool("onGround", false);
                  std::vector<world::PlaceItem> items;
                  items.reserve(list.array.size());
                  for (std::size_t i = 0; i < list.array.size(); ++i) {
                      const Value& j = list.array[i];
                      auto bad = [&](const std::string& why) { return Result::Fail(code::InvalidParams, "Item " + std::to_string(i) + ": " + why); };
                      if (!j.IsObject()) return bad("it must be an object such as {\"kind\":\"cube\",\"position\":[0,0,0]}.");
                      world::PlaceItem it;
                      it.onGround = defGround;
                      for (const auto& kv : j.object) {
                          const std::string& k = kv.first;
                          const Value& v = kv.second;
                          if (v.IsNull()) continue;
                          if (k == "kind") { if (!v.IsString()) return bad("kind is text."); it.kind = v.string; }
                          else if (k == "name") { if (!v.IsString()) return bad("name is text."); it.name = v.string; }
                          else if (k == "position") { if (!ReadVec(v, it.position)) return bad("position is [x, y, z] with finite numbers."); }
                          else if (k == "rotation") { if (!ReadVec(v, it.rotation)) return bad("rotation is [rx, ry, rz] in degrees."); }
                          else if (k == "scale") {
                              if (v.IsNumber() && std::isfinite((float)v.number)) it.scale = Vec3{(float)v.number, (float)v.number, (float)v.number};
                              else if (!ReadVec(v, it.scale)) return bad("scale is a number or [sx, sy, sz].");
                          }
                          else if (k == "color" || k == "colour") { if (!ReadColor(v, it.color)) return bad("color is \"#rrggbb\" or [r, g, b] with parts from 0 to 1."); it.hasColor = true; }
                          else if (k == "onGround") { if (!v.IsBool()) return bad("onGround is true or false."); it.onGround = v.boolean; }
                          else if (k == "collider") { if (!v.IsBool()) return bad("collider is true or false."); it.collider = v.boolean; }
                          else return bad("'" + k + "' is not a field of an item (kind, name, position, rotation, scale, color, onGround, collider).");
                      }
                      if (it.kind.size() > 11 && it.kind.compare(it.kind.size() - 11, 11, ".okayprefab") == 0) it.kind = ProjectPath(c.host().projectDir(), it.kind, true);
                      items.push_back(std::move(it));
                  }
                  if (!parent && c.Has("parent")) parent = c.scene().CreateGameObject(c.Str("parent"));
                  for (world::PlaceItem& it : items) it.parent = parent;
                  const world::PlaceResult res = world::Place(c.scene(), items);
                  Value paths = Value::Arr();
                  Bounds box;
                  int placed = 0;
                  // The paths are only listed for a small batch: for a big one the count and the box say enough.
                  const bool listPaths = res.objects.size() <= 60;
                  for (GameObject* g : res.objects) {
                      if (g) { ++placed; const Bounds b = world::ObjectBounds(*g); if (!b.IsEmpty()) box.Encapsulate(b); }
                      if (listPaths) paths.Push(g ? Value::Str(g->Path()) : Value());
                  }
                  Value errs = Value::Arr();
                  for (std::size_t i = 0; i < res.errors.size() && i < 20; ++i) errs.Push(Value::Str(res.errors[i]));
                  Value v = Value::Obj().Set("placed", Value::Num(placed)).Set("failed", Value::Num((double)res.errors.size()));
                  if (parent) v.Set("parent", Value::Str(parent->Path()));
                  if (listPaths) v.Set("objects", std::move(paths));
                  v.Set("errors", std::move(errs)).Set("box", BoxJson(box));
                  if (placed == 0) return Result::Fail(code::Failed, res.errors.empty() ? "Nothing was placed." : "Nothing was placed: " + res.errors.front() + ".", std::move(v));
                  return Result::Ok(std::move(v));
              }, {code::InvalidParams, code::Ambiguous, code::Failed}));

    r.Add(MakeCommand("world.snap_to_ground", "Rest objects on the ground under them (their lowest point on the surface), as one undo step.",
              {Arg("objects", ParamType::Array, "The objects (ids, paths or names).", true),
               ArgDefault("lift", ParamType::Number, "Leave this gap above the ground (metres; below 0 sinks them in).", Value::Num(0))},
              "{moved, noGround: [path]}", flag::Undoable, [](Call& c) {
                  std::vector<GameObject*> list;
                  Result fail;
                  if (!ReadObjects(c, "objects", list, fail)) return fail;
                  if (list.empty()) return Result::Fail(code::InvalidParams, "Name at least one object.");
                  const double lift = c.Num("lift", 0);
                  if (!(std::fabs(lift) <= 10000.0)) return Result::Fail(code::InvalidParams, "lift must be between -10000 and 10000.");
                  int moved = 0;
                  Value none = Value::Arr();
                  for (GameObject* g : list) { if (world::SnapToGround(c.scene(), *g, (float)lift)) ++moved; else none.Push(Value::Str(g->Path())); }
                  return Result::Ok(Value::Obj().Set("moved", Value::Num(moved)).Set("noGround", std::move(none)));
              }, {code::NotFound, code::Ambiguous}));

    r.Add(MakeCommand("world.scatter", "Plant many copies of a nature shape over a terrain at random, as the Terrain's Scatter button does (one undo step): they go into the terrain's layer for that shape (\"Scatter Tree\"), drawn in chunks, so thousands of plants stay cheap. Keep them off steep ground with maxSlope and out of water with minHeight.",
              {Arg("terrain", ParamType::String, "The object with the Terrain.", true),
               ArgChoice("kind", {"Tree", "Pine", "PalmTree", "DeadTree", "Bush", "Rock", "Mushroom", "Cactus", "Crystal"}, "What to plant.", "Tree"),
               ArgDefault("count", ParamType::Integer, "How many to try to plant (1 to 20000; places that are too steep or outside the height band are skipped).", Value::Num(80)),
               ArgDefault("minScale", ParamType::Number, "Smallest size (1 = the shape's own size).", Value::Num(0.7)),
               ArgDefault("maxScale", ParamType::Number, "Largest size.", Value::Num(1.5)),
               ArgDefault("maxSlope", ParamType::Number, "Skip ground steeper than this (degrees).", Value::Num(35)),
               Arg("minHeight", ParamType::Number, "Only plant above this world height (for example just above the water)."),
               Arg("maxHeight", ParamType::Number, "Only plant below this world height (for example below the snow)."),
               ArgDefault("seed", ParamType::Integer, "The same seed plants the same places.", Value::Num(1)),
               Arg("keepOut", ParamType::Array, "Areas left bare: [{\"min\":[x,y,z],\"max\":[x,y,z]}, ...] (only x and z count; at most 100)."),
               ArgDefault("avoidRoads", ParamType::Boolean, "Nothing on a road or path, nor within a metre of it.", Value::Boolean(true)),
               ArgDefault("avoidBuildings", ParamType::Boolean, "Nothing in or right beside a building or structure.", Value::Boolean(true)),
               ArgDefault("avoidWater", ParamType::Boolean, "Nothing where water covers the ground.", Value::Boolean(true))},
              "{planted, keptOut, total, layer}", flag::Undoable, [](Call& c) {
                  Error e;
                  GameObject* g = FindObject(c.scene(), c.Str("terrain"), e);
                  if (!g) return Fail(e);
                  world::ScatterOptions o;
                  o.mesh = c.Str("kind", "Tree");
                  o.count = (int)std::min<long long>(1000000, std::max<long long>(-1, c.Int("count", 80)));
                  o.minScale = (float)c.Num("minScale", 0.7);
                  o.maxScale = (float)c.Num("maxScale", 1.5);
                  o.maxSlope = (float)c.Num("maxSlope", 35);
                  o.minHeight = (float)c.Num("minHeight", -10000);
                  o.maxHeight = (float)c.Num("maxHeight", 10000);
                  o.seed = (unsigned)(c.Int("seed", 1) & 0x7fffffff);
                  o.avoidRoads = c.Bool("avoidRoads", true);
                  o.avoidBuildings = c.Bool("avoidBuildings", true);
                  o.avoidWater = c.Bool("avoidWater", true);
                  if (const Value* ko = c.Get("keepOut")) {
                      if (ko->array.size() > 100) return Result::Fail(code::InvalidParams, "Give at most 100 keepOut areas.");
                      for (const Value& b : ko->array) {
                          Bounds box;
                          if (!ReadBox(b, box)) return Result::Fail(code::InvalidParams, "A keepOut area is {\"min\":[x,y,z],\"max\":[x,y,z]} with finite numbers.");
                          o.keepOut.push_back(box);
                      }
                  }
                  const world::ScatterResult res = world::Scatter(c.scene(), *g, o);
                  if (!res.layer) return Result::Fail(res.error.find("no Terrain") != std::string::npos ? code::NotFound : code::InvalidParams, res.error + ".");
                  return Result::Ok(Value::Obj().Set("planted", Value::Num(res.planted)).Set("keptOut", Value::Num(res.keptOut)).Set("total", Value::Num(res.total)).Set("layer", Value::Str(res.layer->Path())));
              }, {code::NotFound, code::Ambiguous, code::InvalidParams}));

    r.Add(MakeCommand("world.check", "Check how things are placed: floating above the ground, sunk into it, solid things inside each other, buildings on steep slopes, things under water or past the edge of the ground. Run it after building and before saying a level is finished; world.fix settles the floating and sunk ones.",
              CheckParams(), "{ok, checked, problems, counts: {floating, sunk, overlap, steep_slope, under_water, no_ground, far_away}, listed, issues: [{problem, object, other, amount, fixable, message}]}", 0, [](Call& c) {
                  const world::CheckOptions o = CheckOptionsOf(c);
                  if (!o.under.empty()) { Error e; if (!FindObject(c.scene(), o.under, e)) return Fail(e); }
                  return Result::Ok(ReportJson(world::Check(c.scene(), o)));
              }, {code::NotFound, code::Ambiguous}));

    r.Add(MakeCommand("world.fix", "Run world.check and rest every floating or sunk object on the ground, as one undo step; what is left (overlaps, slopes, water) is listed for you to move.",
              CheckParams(), "{fixed, left: {ok, checked, problems, counts, listed, issues}}", flag::Undoable, [](Call& c) {
                  world::CheckOptions o = CheckOptionsOf(c);
                  if (!o.under.empty()) { Error e; if (!FindObject(c.scene(), o.under, e)) return Fail(e); }
                  const std::size_t show = o.maxIssues;
                  o.maxIssues = 100000;   // fix all of them, not only the ones that would be listed
                  const int fixed = world::Fix(c.scene(), world::Check(c.scene(), o));
                  o.maxIssues = show;
                  return Result::Ok(Value::Obj().Set("fixed", Value::Num(fixed)).Set("left", ReportJson(world::Check(c.scene(), o))));
              }, {code::NotFound, code::Ambiguous}));
}

// ---- Land, roads, buildings, light ---------------------------------------------------------------------------------------

void AddLand(Registry& r) {
    r.Add(MakeCommand("world.terrain", "Make a terrain (land you can sculpt, with hills, erosion and colour bands), or with `object` reshape the whole of an existing one: generate a shape from a seed, erode it, smooth it, cut it into terraces and fit it into a height range, as one undo step. Then world.ground gives heights on it.",
              {Arg("object", ParamType::String, "Reshape this existing terrain instead of making one."),
               Arg("name", ParamType::String, "A new terrain's name (default Terrain)."),
               Arg("center", ParamType::Vec3, "A new terrain's middle; heights are measured from its y (default [0, 0, 0])."),
               ArgDefault("size", ParamType::Number, "A new terrain's width and depth in metres (4 to 8000).", Value::Num(200)),
               ArgDefault("resolution", ParamType::Integer, "A new terrain's cells per side (8 to 512): detail is size / resolution metres.", Value::Num(128)),
               ArgChoice("shape", {"hills", "mountains", "plains", "plateau", "islands", "ridges", "canyons", "flat"}, "What to generate (for an existing terrain: leave out to keep its heights).", "hills"),
               ArgDefault("height", ParamType::Number, "How tall the generated land is, metres (0 to 2000); for flat the ground's height.", Value::Num(20)),
               ArgDefault("frequency", ParamType::Number, "How many hills across the map (0.2 to 64).", Value::Num(3)),
               ArgDefault("octaves", ParamType::Integer, "Layers of detail (1 to 10).", Value::Num(5)),
               ArgDefault("seed", ParamType::Integer, "The same seed makes the same land.", Value::Num(1)),
               ArgDefault("erosion", ParamType::Integer, "Rain drops of erosion that carve valleys (0 to 300000; 20000 is a good start).", Value::Num(0)),
               ArgDefault("erosionStrength", ParamType::Number, "0 to 1.", Value::Num(0.3)),
               ArgDefault("thermal", ParamType::Integer, "Passes of slumping that soften cliffs into scree (0 to 200).", Value::Num(0)),
               ArgDefault("smooth", ParamType::Integer, "Smoothing passes over the whole map (0 to 50).", Value::Num(0)),
               ArgDefault("terrace", ParamType::Integer, "Cut into this many flat bands (0 = none, else 2 to 64).", Value::Num(0)),
               Arg("low", ParamType::Number, "With high: fit the heights so the lowest point is low and the highest high (metres above center)."),
               Arg("high", ParamType::Number, "See low."),
               Arg("parent", ParamType::String, "Put a new terrain under this object.")},
              "{path, size, resolution, low, high}", flag::Undoable, [](Call& c) {
                  world::TerrainShape shape;
                  shape.generate = c.Has("shape") || !c.Has("object") ? c.Str("shape", "hills") : std::string();
                  shape.height = (float)c.Num("height", 20);
                  shape.frequency = (float)c.Num("frequency", 3);
                  shape.octaves = (int)std::max<long long>(-1, std::min<long long>(1000, c.Int("octaves", 5)));
                  shape.seed = (unsigned)(c.Int("seed", 1) & 0x7fffffff);
                  shape.erosion = (int)std::max<long long>(-1, std::min<long long>(100000000, c.Int("erosion", 0)));
                  shape.erosionStrength = (float)c.Num("erosionStrength", 0.3);
                  shape.thermal = (int)std::max<long long>(-1, std::min<long long>(100000, c.Int("thermal", 0)));
                  shape.smooth = (int)std::max<long long>(-1, std::min<long long>(100000, c.Int("smooth", 0)));
                  shape.terrace = (int)std::max<long long>(-1, std::min<long long>(100000, c.Int("terrace", 0)));
                  if (c.Has("low") != c.Has("high")) return Result::Fail(code::InvalidParams, "Give both low and high.");
                  shape.fit = c.Has("low");
                  shape.low = (float)c.Num("low", 0);
                  shape.high = (float)c.Num("high", 20);
                  GameObject* g = nullptr;
                  if (c.Has("object")) {
                      Error e;
                      g = FindObject(c.scene(), c.Str("object"), e);
                      if (!g) return Fail(e);
                      const std::string bad = world::ShapeTerrain(*g, shape);
                      if (!bad.empty()) return Result::Fail(bad.find("no Terrain") != std::string::npos ? code::NotFound : code::InvalidParams, bad + ".");
                  } else {
                      world::TerrainOptions o;
                      o.name = c.Str("name", "Terrain");
                      if (c.Has("center")) { float f[3]; c.Vec("center", f); o.center = Vec3{f[0], f[1], f[2]}; }
                      o.size = (float)c.Num("size", 200);
                      o.resolution = (int)std::max<long long>(-1, std::min<long long>(100000, c.Int("resolution", 128)));
                      o.shape = shape;
                      Result fail;
                      bool failed = false;
                      o.parent = ParentParam(c, fail, failed);
                      if (failed) return fail;
                      std::string why;
                      g = world::MakeTerrain(c.scene(), o, &why);
                      if (!g) return Result::Fail(code::InvalidParams, why + ".");
                  }
                  const auto* t = g->GetComponent<Terrain>();
                  float lo = 0, hi = 0;
                  t->HeightRange(lo, hi);
                  return Result::Ok(Value::Obj().Set("path", Value::Str(g->Path())).Set("size", Value::Num(R2(t->size))).Set("resolution", Value::Num(t->resolution))
                                        .Set("low", Value::Num(R2(lo))).Set("high", Value::Num(R2(hi))));
              }, {code::InvalidParams, code::NotFound, code::Ambiguous}));

    r.Add(MakeCommand("world.water", "Make a water surface (a lake, pond, sea or river look) at a height, as one undo step. Things below its level are under water (world.check reports them); keep plants out with world.scatter's avoidWater.",
              {Arg("center", ParamType::Vec3, "The middle of the surface; its y is the water level.", true),
               ArgDefault("size", ParamType::Number, "Width and depth in metres (1 to 20000).", Value::Num(100)),
               ArgDefault("depth", ParamType::Number, "How deep things sink and swim, metres (0 to 1000).", Value::Num(4)),
               ArgChoice("preset", {"lake", "pond", "ocean", "stormy", "river", "swamp", "tropical", "icy", "plain"}, "The look and the waves.", "lake"),
               Arg("name", ParamType::String, "Its name (default: the preset's)."),
               Arg("parent", ParamType::String, "Put it under this object.")},
              "{path, level, size}", flag::Undoable, [](Call& c) {
                  world::WaterOptions o;
                  float f[3];
                  c.Vec("center", f);
                  o.center = Vec3{f[0], f[1], f[2]};
                  o.size = (float)c.Num("size", 100);
                  o.depth = (float)c.Num("depth", 4);
                  o.preset = c.Str("preset", "lake");
                  o.name = c.Str("name");
                  Result fail;
                  bool failed = false;
                  o.parent = ParentParam(c, fail, failed);
                  if (failed) return fail;
                  std::string why;
                  GameObject* g = world::MakeWater(c.scene(), o, &why);
                  if (!g) return Result::Fail(code::InvalidParams, why + ".");
                  return Result::Ok(Value::Obj().Set("path", Value::Str(g->Path())).Set("level", Value::Num(R2(o.center.y))).Set("size", Value::Num(R2(o.size))));
              }, {code::InvalidParams, code::Ambiguous}));

    r.Add(MakeCommand("world.road", "Lay a road or a path along points so it lies on the ground: a terrain under it is levelled across its width and smoothed along it, then one object sweeps the road's shape along a curve through the points. It is ground for world.check, which reports trees and buildings standing on it.",
              {Arg("points", ParamType::Array, "Where it goes, in order: [[x, z], ...] (y is ignored; 2 to 256 points).", true),
               ArgDefault("width", ParamType::Number, "Metres across (0.5 to 40; a street 6 to 8, a lane 4, a path 1.5 to 2).", Value::Num(4)),
               ArgChoice("style", {"road", "path"}, "road: a slab with sides; path: a thin strip.", "road"),
               ArgDefault("flatten", ParamType::Boolean, "Level a terrain under it.", Value::Boolean(true)),
               Arg("color", ParamType::Any, "\"#rrggbb\" (default: asphalt grey, or earth brown for a path)."),
               Arg("name", ParamType::String, "Its name (default Road or Path)."),
               Arg("parent", ParamType::String, "Put it under this object.")},
              "{path, length, samples, worstGap}", flag::Undoable, [](Call& c) {
                  world::RoadOptions o;
                  std::string why;
                  if (!ReadPoints(*c.Get("points"), o.points, why)) return Result::Fail(code::InvalidParams, why);
                  o.width = (float)c.Num("width", 4);
                  o.style = c.Str("style", "road");
                  o.flatten = c.Bool("flatten", true);
                  o.name = c.Str("name");
                  Result fail;
                  if (!ColorParam(c, "color", o.hasColor, o.color, fail)) return fail;
                  bool failed = false;
                  o.parent = ParentParam(c, fail, failed);
                  if (failed) return fail;
                  const world::RoadResult res = world::MakeRoad(c.scene(), o);
                  if (!res.road) return Result::Fail(code::InvalidParams, res.error + ".");
                  return Result::Ok(Value::Obj().Set("path", Value::Str(res.road->Path())).Set("length", Value::Num(R2(res.length))).Set("samples", Value::Num(res.samples))
                                        .Set("worstGap", Value::Num(R2(res.worstGap))));
              }, {code::InvalidParams, code::Ambiguous}));

    std::vector<Param> bp = {Arg("position", ParamType::Vec3, "The middle of its footprint (with onGround, y is a lift above the ground).", true),
                             Arg("name", ParamType::String, "Its name (default Building).")};
    for (Param& p : BuildingArgs()) bp.push_back(std::move(p));
    bp.push_back(ArgDefault("yaw", ParamType::Number, "Degrees around the up axis; 0 puts the door on the +Z side.", Value::Num(0)));
    bp.push_back(Arg("door", ParamType::String, "Instead of yaw: the door faces north (+Z), south (-Z), east (+X) or west (-X)."));
    bp.push_back(Arg("toward", ParamType::Vec3, "Instead of both: turn the door towards this point (a road, a square)."));
    bp.push_back(ArgDefault("onGround", ParamType::Boolean, "Stand it on the ground (a terrain under it is levelled).", Value::Boolean(true)));
    bp.push_back(Arg("parent", ParamType::String, "Put it under this object."));
    r.Add(MakeCommand("world.building", "Make a building from parts as one object and one undo step: walls with a doorway and a door, windows on every floor, a ceiling and a roof, standing on the ground (a terrain under it is levelled). Turn its door to a side or towards a point such as a road. For a row of them along a road use world.street.",
              std::move(bp), "{path, parts, box: {min, max, size}, door, doorFacing}", flag::Undoable, [](Call& c) {
                  world::BuildingOptions o;
                  Result fail;
                  if (!BuildingParams(c, o, fail)) return fail;
                  float f[3];
                  c.Vec("position", f);
                  o.position = Vec3{f[0], f[1], f[2]};
                  o.yaw = (float)c.Num("yaw", 0);
                  o.door = c.Str("door");
                  if (c.Has("toward")) { c.Vec("toward", f); o.faceToward = true; o.toward = Vec3{f[0], f[1], f[2]}; }
                  o.onGround = c.Bool("onGround", true);
                  const std::string bad = world::CheckBuilding(o);
                  if (!bad.empty()) return Result::Fail(code::InvalidParams, bad + ".");
                  bool failed = false;
                  o.parent = ParentParam(c, fail, failed);
                  if (failed) return fail;
                  const world::BuildingResult res = world::MakeBuilding(c.scene(), o);
                  if (!res.building) return Result::Fail(code::Failed, res.error + ".");
                  return Result::Ok(BuildingJson(res));
              }, {code::InvalidParams, code::Ambiguous, code::Failed}));

    std::vector<Param> sp = {Arg("road", ParamType::String, "The road to line (a world.road object).", true),
                             ArgDefault("name", ParamType::String, "The buildings are called this and a number.", Value::Str("House"))};
    for (Param& p : BuildingArgs()) sp.push_back(std::move(p));
    sp.push_back(ArgDefault("spacing", ParamType::Number, "Gap between neighbours along the road, metres (0 to 100).", Value::Num(3)));
    sp.push_back(ArgDefault("setback", ParamType::Number, "Gap between the road's edge and the door wall, metres (0 to 100).", Value::Num(2)));
    sp.push_back(ArgChoice("sides", {"both", "left", "right"}, "Which sides of the road.", "both"));
    sp.push_back(ArgDefault("max", ParamType::Integer, "At most this many buildings (1 to 200).", Value::Num(20)));
    sp.push_back(ArgDefault("vary", ParamType::Boolean, "Vary the colours and floors a little from house to house.", Value::Boolean(true)));
    sp.push_back(ArgDefault("seed", ParamType::Integer, "The same seed gives the same variation.", Value::Num(1)));
    sp.push_back(Arg("parent", ParamType::String, "Put them under this object (made when missing)."));
    r.Add(MakeCommand("world.street", "Line a road with buildings, as one undo step: lots at a regular spacing on one or both sides, every door facing the road, set back from its edge. A lot where something already stands, the ground is steeper than 20 degrees or under water, or there is no ground, is left empty (skipped).",
              std::move(sp), "{built, skipped, buildings: [{path, door, doorFacing}]}", flag::Undoable, [](Call& c) {
                  world::StreetOptions o;
                  Error e;
                  o.road = FindObject(c.scene(), c.Str("road"), e);
                  if (!o.road) return Fail(e);
                  o.building.name = c.Str("name", "House");
                  Result fail;
                  if (!BuildingParams(c, o.building, fail)) return fail;
                  o.spacing = (float)c.Num("spacing", 3);
                  o.setback = (float)c.Num("setback", 2);
                  o.sides = c.Str("sides", "both");
                  o.maxCount = (int)std::max<long long>(-1, std::min<long long>(100000, c.Int("max", 20)));
                  o.vary = c.Bool("vary", true);
                  o.seed = (unsigned)(c.Int("seed", 1) & 0x7fffffff);
                  bool failed = false;
                  GameObject* parent = ParentParam(c, fail, failed);
                  if (failed) return fail;
                  o.building.parent = parent;
                  const world::StreetResult res = world::MakeStreet(c.scene(), o);
                  if (!res.error.empty()) return Result::Fail(code::InvalidParams, res.error + ".");
                  Value list = Value::Arr();
                  for (const world::BuildingResult& b : res.buildings)
                      list.Push(Value::Obj().Set("path", Value::Str(b.building->Path())).Set("door", Arr3(b.door)).Set("doorFacing", Arr3(b.doorFacing)));
                  return Result::Ok(Value::Obj().Set("built", Value::Num((double)res.buildings.size())).Set("skipped", Value::Num(res.skipped)).Set("buildings", std::move(list)));
              }, {code::InvalidParams, code::NotFound, code::Ambiguous}));

    r.Add(MakeCommand("world.lighting", "How the scene is lit, with plain advice: the sun (the brightest directional light: how high it stands, where it comes from, its strength, shadows), the other lights, the base light, fog and sky, and from a small picture of the whole scene how much is nearly black or blown out to white.",
              {ArgDefault("look", ParamType::Boolean, "Draw a small picture of the scene (software renderer, from a corner) and measure it.", Value::Boolean(true))},
              "{sun: {path, elevation, heading, intensity, shadows} or null, otherLights, ambient, fog, sky, picture: {dark, bright, mean} or null, advice: [text]}", 0, [](Call& c) {
                  std::vector<unsigned char> drawn;
                  if (c.Bool("look", true)) {
                      testing::SceneRenderOptions opt;
                      opt.width = 192;
                      opt.height = 108;
                      opt.background = Color::FromBytes(255, 0, 255);   // a colour no lit scene has: left out of the measure
                      world::ListFilter all;
                      all.limit = 0;
                      const world::View v = world::FrameView(world::ListObjects(c.scene(), all).box, 45.0f, 35.0f, 60.0f, 16.0f / 9.0f);
                      opt.view.use = true;
                      opt.view.eye = v.eye;
                      opt.view.target = v.target;
                      opt.view.farClip = std::max(1000.0f, v.distance * 4.0f);
                      Image img;
                      if (testing::RenderSceneToImage(c.scene(), img, opt)) {
                          const std::uint8_t* px = img.Data();
                          for (int i = 0; i < img.Width() * img.Height(); ++i)
                              if (!(px[i * 4] == 255 && px[i * 4 + 1] == 0 && px[i * 4 + 2] == 255)) drawn.insert(drawn.end(), px + i * 4, px + i * 4 + 4);
                      }
                  }
                  const world::LightingReport rep = world::Lighting(c.scene(), drawn.empty() ? nullptr : drawn.data(), (int)(drawn.size() / 4), drawn.empty() ? 0 : 1);
                  Value sun;
                  if (rep.sun)
                      sun = Value::Obj().Set("path", Value::Str(rep.sun->Path())).Set("elevation", Value::Num(R2(rep.sunElevation))).Set("heading", Value::Num(R2(rep.sunHeading)))
                                .Set("intensity", Value::Num(R2(rep.sunIntensity))).Set("shadows", Value::Boolean(rep.sunShadows));
                  Value pic;
                  if (rep.hasPicture) pic = Value::Obj().Set("dark", Value::Num(R2(rep.darkShare))).Set("bright", Value::Num(R2(rep.brightShare))).Set("mean", Value::Num(R2(rep.meanLuma)));
                  Value advice = Value::Arr();
                  for (const std::string& a : rep.advice) advice.Push(Value::Str(a));
                  return Result::Ok(Value::Obj().Set("sun", std::move(sun)).Set("otherLights", Value::Num(rep.otherLights)).Set("ambient", Value::Num(R2(rep.ambient)))
                                        .Set("fog", Value::Boolean(rep.fog)).Set("sky", Value::Boolean(rep.sky)).Set("picture", std::move(pic)).Set("advice", std::move(advice)));
              }));

    r.Add(MakeCommand("world.build", "Run several building commands in one call and ONE undo step: a whole plan (terrain, water, roads, buildings, streets, placing, scattering, sky) at once, so a level takes a few calls instead of dozens. Each step is {\"command\":\"world.road\", \"params\":{...}}; allowed: world.*, scene.environment, terrain.*, object.*, transform.*, component.*, material.*, model.*, prefab.instantiate. Steps run in order; it stops at the first failure unless keepGoing.",
              {Arg("steps", ParamType::Array, "The commands to run, in order (1 to 40): [{\"command\":\"world.terrain\",\"params\":{...}}, ...].", true),
               ArgDefault("keepGoing", ParamType::Boolean, "Run the remaining steps after one fails.", Value::Boolean(false))},
              "{ran, failed, steps: [{command, ok, result or error}]}", flag::Undoable, [](Call& c) {
                  const Value& steps = *c.Get("steps");
                  if (steps.array.empty() || steps.array.size() > 40) return Result::Fail(code::InvalidParams, "Give 1 to 40 steps.");
                  static const char* const kAllowed[] = {"world.", "scene.environment", "terrain.", "object.", "transform.", "component.", "material.", "model.", "prefab.instantiate"};
                  // Check every step before running any: a typo in step 9 must not leave steps 1 to 8 done.
                  for (std::size_t i = 0; i < steps.array.size(); ++i) {
                      const Value& st = steps.array[i];
                      const Value* cmd = st.IsObject() ? st.Get("command") : nullptr;
                      const Value* params = st.IsObject() ? st.Get("params") : nullptr;
                      if (!cmd || !cmd->IsString() || (params && !params->IsNull() && !params->IsObject()))
                          return Result::Fail(code::InvalidParams, "Step " + std::to_string(i) + " is {\"command\": name, \"params\": {...}}.");
                      std::string name = cmd->string;
                      for (char& ch : name) if (ch == '_') ch = '.';
                      bool allowed = name != "world.build";
                      bool prefix = false;
                      for (const char* a : kAllowed) prefix |= name.rfind(a, 0) == 0;
                      if (!allowed || !prefix) return Result::Fail(code::InvalidParams, "Step " + std::to_string(i) + ": " + cmd->string + " cannot run inside world.build.");
                      const Command* known = Commands().Find(name);
                      if (!known) return Result::Fail(code::InvalidParams, "Step " + std::to_string(i) + ": there is no command " + cmd->string + ".");
                      const std::string bad = Registry::Validate(*known, params ? *params : Value());
                      if (!bad.empty()) return Result::Fail(code::InvalidParams, "Step " + std::to_string(i) + " (" + name + "): " + bad + ".");
                  }
                  const bool keepGoing = c.Bool("keepGoing", false);
                  // The budget: a build that runs for more than 20 seconds stops at the next step (the editor is frozen while it runs).
                  const auto start = std::chrono::steady_clock::now();
                  Value out = Value::Arr();
                  int ran = 0, failed = 0;
                  for (std::size_t i = 0; i < steps.array.size(); ++i) {
                      const Value& st = steps.array[i];
                      std::string name = st.Get("command")->string;
                      for (char& ch : name) if (ch == '_') ch = '.';
                      if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > 20.0) {
                          out.Push(Value::Obj().Set("command", Value::Str(name)).Set("ok", Value::Boolean(false)).Set("error", Value::Str("not run: the 20 second budget of one world.build was used")));
                          ++failed;
                          continue;
                      }
                      const Value* params = st.Get("params");
                      const Result r = Commands().Run(c.host(), name, params ? *params : Value());
                      ++ran;
                      Value row = Value::Obj().Set("command", Value::Str(name)).Set("ok", Value::Boolean(r.ok));
                      if (r.ok) {
                          // Each step's answer as it would come alone, cut when long (a big world.place lists its paths).
                          const std::string text = json::Write(r.data);
                          row.Set("result", text.size() <= 1500 ? r.data : Value::Str(text.substr(0, 1500) + " ..."));
                      } else {
                          row.Set("error", Value::Str(r.error.code + ": " + r.error.message));
                          ++failed;
                      }
                      out.Push(std::move(row));
                      if (!r.ok && !keepGoing) break;
                  }
                  Value v = Value::Obj().Set("ran", Value::Num(ran)).Set("failed", Value::Num(failed)).Set("steps", std::move(out));
                  if (failed && ran == failed) return Result::Fail(code::Failed, "No step of the build worked.", std::move(v));
                  return Result::Ok(std::move(v));
              }, {code::InvalidParams, code::Failed}));
}

// ---- scene.environment ---------------------------------------------------------------------------------------------------

struct EnvField {
    const char* name;
    char type;                // 'b' bool, 'n' number, 'c' colour
    double lo, hi;
    const char* doc;
    bool Scene::RenderSettings::* b;
    float Scene::RenderSettings::* n;
    Color Scene::RenderSettings::* c;
};
using RS = Scene::RenderSettings;
const EnvField kEnv[] = {
    {"ambient", 'n', 0, 1, "Base light every surface gets, 0 (black shadows) to 1 (flat, no shading). Around 0.15 to 0.35 looks natural outdoors.", nullptr, &RS::ambient, nullptr},
    {"skybox", 'b', 0, 0, "Draw the sky gradient behind the scene.", &RS::skybox, nullptr, nullptr},
    {"skyTop", 'c', 0, 0, "Sky colour overhead.", nullptr, nullptr, &RS::skyTop},
    {"skyHorizon", 'c', 0, 0, "Sky colour at the horizon.", nullptr, nullptr, &RS::skyHorizon},
    {"skyBottom", 'c', 0, 0, "Colour below the horizon.", nullptr, nullptr, &RS::skyBottom},
    {"fog", 'b', 0, 0, "Fade far things into the fog colour (hides the edge of the world, adds depth).", &RS::fog, nullptr, nullptr},
    {"fogColor", 'c', 0, 0, "Fog colour (the sky's horizon colour looks natural).", nullptr, nullptr, &RS::fogColor},
    {"fogStart", 'n', 0, 100000, "Metres from the camera where fog begins.", nullptr, &RS::fogStart, nullptr},
    {"fogEnd", 'n', 0, 100000, "Metres from the camera where fog is full.", nullptr, &RS::fogEnd, nullptr},
    {"skySun", 'b', 0, 0, "Paint a sun disc in the sky.", &RS::skySun, nullptr, nullptr},
    {"skySunX", 'n', 0, 1, "Sun disc position across the view (0 left to 1 right).", nullptr, &RS::skySunX, nullptr},
    {"skySunY", 'n', 0, 1, "Sun disc position down the view (0 top to 1 bottom).", nullptr, &RS::skySunY, nullptr},
    {"skySunSize", 'n', 0, 0.5, "Sun disc radius as a part of the view height.", nullptr, &RS::skySunSize, nullptr},
    {"skySunColor", 'c', 0, 0, "Sun disc colour.", nullptr, nullptr, &RS::skySunColor},
    {"skyStars", 'b', 0, 0, "Paint stars in the upper sky (night scenes).", &RS::skyStars, nullptr, nullptr},
    {"vignette", 'n', 0, 1, "Darken the picture's corners (0 off).", nullptr, &RS::vignette, nullptr},
    {"tonemap", 'b', 0, 0, "Filmic light response (on by default; off gives the old flat look).", &RS::tonemap, nullptr, nullptr},
    {"autoBrightness", 'b', 0, 0, "Scale lights in real units so the brightest shows as fully lit.", &RS::autoBrightness, nullptr, nullptr},
};

Value EnvJson(const RS& s) {
    Value v = Value::Obj();
    for (const EnvField& f : kEnv) {
        if (f.type == 'b') v.Set(f.name, Value::Boolean(s.*(f.b)));
        else if (f.type == 'n') v.Set(f.name, Value::Num(R2(s.*(f.n))));
        else v.Set(f.name, ColorJson(s.*(f.c)));
    }
    return v;
}

void AddEnvironment(Registry& r) {
    std::vector<Param> params;
    for (const EnvField& f : kEnv) params.push_back(Arg(f.name, f.type == 'b' ? ParamType::Boolean : f.type == 'n' ? ParamType::Number : ParamType::Any, f.doc));
    r.Add(MakeCommand("scene.environment", "Read the scene's sky, fog and base light (Scene settings; saved with the scene), and change any of them as one undo step. Colours are \"#rrggbb\". The sun itself is a directional Light object: turn it to move the shadows.",
              std::move(params), "{ambient, skybox, skyTop, skyHorizon, skyBottom, fog, fogColor, fogStart, fogEnd, skySun, ...}", flag::Undoable, [](Call& c) {
                  RS& s = c.scene().renderSettings;
                  RS next = s;   // all or nothing: a bad value changes nothing
                  for (const EnvField& f : kEnv) {
                      const Value* v = c.Get(f.name);
                      if (!v || v->IsNull()) continue;
                      if (f.type == 'b') next.*(f.b) = v->boolean;
                      else if (f.type == 'n') {
                          if (!(v->number >= f.lo && v->number <= f.hi))
                              return Result::Fail(code::InvalidParams, std::string(f.name) + " must be between " + json::Write(Value::Num(f.lo)) + " and " + json::Write(Value::Num(f.hi)) + ".");
                          next.*(f.n) = (float)v->number;
                      } else if (!ReadColor(*v, next.*(f.c)))
                          return Result::Fail(code::InvalidParams, std::string(f.name) + " is a colour: \"#rrggbb\" or [r, g, b] with parts from 0 to 1.");
                  }
                  if (next.fogEnd < next.fogStart) return Result::Fail(code::InvalidParams, "fogEnd must not be below fogStart.");
                  s = next;
                  return Result::Ok(EnvJson(s));
              }));
}

// ---- view.* ------------------------------------------------------------------------------------------------------------

Value ViewJson(const world::View& v, bool ortho, float size) {
    Value j = Value::Obj().Set("eye", Arr3(v.eye)).Set("target", Arr3(v.target)).Set("distance", Value::Num(R2(v.distance)))
                  .Set("yaw", Value::Num(R2(v.yawDegrees))).Set("pitch", Value::Num(R2(v.pitchDegrees)));
    if (ortho) j.Set("orthographic", Value::Boolean(true)).Set("size", Value::Num(R2(size)));
    return j;
}

} // namespace

namespace detail {
/// The view that fits what a command asks to frame: the object named `what` (with what is below it), the box given as
/// boxMin / boxMax, or with neither the whole scene; from `side`, or from `yaw` and `pitch` when given. view.set and
/// viewport.screenshot's view "frame" share it. False with `fail` set when the object does not exist or an angle is bad.
bool FrameRequest(Call& c, const std::string& what, float fovDegrees, float aspect, world::View& out, std::string& framed, Result& fail) {
    Bounds box;
    if (!what.empty() && what != "scene") {
        Error e;
        GameObject* g = FindObject(c.scene(), what, e);
        if (!g) { fail = Fail(e); return false; }
        box = world::ObjectBounds(*g);
        if (box.IsEmpty() && g->transform) box = Bounds(g->transform->Position(), Vec3{2, 2, 2});
        framed = g->Path();
    } else if (c.Has("boxMin") || c.Has("boxMax")) {
        if (!c.Has("boxMin") || !c.Has("boxMax")) { fail = Result::Fail(code::InvalidParams, "Give both boxMin and boxMax."); return false; }
        float a[3], b[3];
        c.Vec("boxMin", a); c.Vec("boxMax", b);
        box = Bounds::FromMinMax(Vec3{std::min(a[0], b[0]), std::min(a[1], b[1]), std::min(a[2], b[2])}, Vec3{std::max(a[0], b[0]), std::max(a[1], b[1]), std::max(a[2], b[2])});
        framed = "box";
    } else {
        world::ListFilter f;
        f.limit = 0;
        box = world::ListObjects(c.scene(), f).box;
        framed = "scene";
    }
    float yaw = 45.0f, pitch = 35.0f;
    world::ViewAngles(c.Str("side", "corner"), yaw, pitch);
    if (c.Has("yaw")) yaw = (float)c.Num("yaw", yaw);
    if (c.Has("pitch")) pitch = (float)c.Num("pitch", pitch);
    if (!std::isfinite(yaw) || !(pitch >= -89.0f && pitch <= 89.0f)) { fail = Result::Fail(code::InvalidParams, "pitch must be -89 to 89 and yaw a finite number."); return false; }
    out = world::FrameView(box, yaw, pitch, fovDegrees, aspect);
    return true;
}
} // namespace detail

namespace {

void AddView(Registry& r) {
    r.Add(MakeCommand("view.get", "Where the editor's Scene view camera is: its eye, what it looks at, the distance, and its yaw and pitch in degrees.",
              {}, "{eye, target, distance, yaw, pitch}", 0, [](Call& c) {
                  float eye[3], target[3];
                  bool ortho = false;
                  float size = 5.0f;
                  if (!c.host().EditorView(eye, target, ortho, size)) return Result::Fail(code::Unavailable, "This host has no Scene view camera.");
                  return Result::Ok(ViewJson(world::ViewFromEye(Vec3{eye[0], eye[1], eye[2]}, Vec3{target[0], target[1], target[2]}), ortho, size));
              }));
    r.Add(MakeCommand("view.set", "Move the editor's Scene view camera so you (and the person) can look at the work: frame an object, a box or the whole scene from a named side or from a yaw and pitch, or give an eye and a target. Follow it with viewport.screenshot view editor to see the picture.",
              {Arg("object", ParamType::String, "Frame this object (with what is below it)."),
               Arg("boxMin", ParamType::Vec3, "With boxMax: frame this box."), Arg("boxMax", ParamType::Vec3, "See boxMin."),
               ArgChoice("side", {"corner", "top", "front", "back", "left", "right", "low"}, "From where: corner (from above at 45 degrees), top (straight down), front, back, left, right, low (near the ground).", "corner"),
               Arg("yaw", ParamType::Number, "Instead of side: degrees around the up axis (0 looks from +Z, 90 from +X)."),
               Arg("pitch", ParamType::Number, "Instead of side: degrees above the horizon (-89 to 89)."),
               Arg("distance", ParamType::Number, "Stand this far from the target instead of the framing distance (metres)."),
               Arg("eye", ParamType::Vec3, "With target: put the camera exactly here."), Arg("target", ParamType::Vec3, "What it looks at.")},
              "{eye, target, distance, yaw, pitch, framed}", 0, [](Call& c) {
                  float curEye[3], curTarget[3];
                  bool ortho = false;
                  float size = 5.0f;
                  if (!c.host().EditorView(curEye, curTarget, ortho, size)) return Result::Fail(code::Unavailable, "This host has no Scene view camera.");
                  world::View v;
                  std::string framed = "scene";
                  if (c.Has("eye") || c.Has("target")) {
                      if (!c.Has("eye") || !c.Has("target")) return Result::Fail(code::InvalidParams, "Give both eye and target.");
                      float e[3], t[3];
                      c.Vec("eye", e); c.Vec("target", t);
                      v = world::ViewFromEye(Vec3{e[0], e[1], e[2]}, Vec3{t[0], t[1], t[2]});
                      if (!(v.distance > 0.01f)) return Result::Fail(code::InvalidParams, "eye and target are the same point.");
                      framed = "eye";
                  } else {
                      Result fail;
                      if (!detail::FrameRequest(c, c.Has("object") ? c.Str("object") : std::string(), 60.0f, 16.0f / 9.0f, v, framed, fail)) return fail;
                      if (c.Has("distance")) {
                          const double d = c.Num("distance", v.distance);
                          if (!(d >= 0.05 && d <= 1000000.0)) return Result::Fail(code::InvalidParams, "distance must be 0.05 to 1000000.");
                          const Vec3 dir = (v.eye - v.target) * (1.0f / v.distance);
                          v.distance = (float)d;
                          v.eye = v.target + dir * v.distance;
                      }
                  }
                  const float e[3] = {v.eye.x, v.eye.y, v.eye.z}, t[3] = {v.target.x, v.target.y, v.target.z};
                  if (!c.host().SetEditorView(e, t)) return Result::Fail(code::Unavailable, "This host's Scene view camera cannot be moved.");
                  Value j = ViewJson(v, false, 0.0f);
                  j.Set("framed", Value::Str(framed));
                  return Result::Ok(std::move(j));
              }, {code::NotFound, code::Ambiguous, code::Unavailable}));
}

} // namespace

namespace detail {
void RegisterWorldCommands(Registry& r) {
    AddWorld(r);
    AddLand(r);
    AddEnvironment(r);
    AddView(r);
}
/// scene.environment's fields as data for the engine registry (EngineRegistry.cpp): name, type, range, text.
json::Value EnvironmentFieldsJson() {
    Value out = Value::Arr();
    const Scene::RenderSettings defaults;
    for (const EnvField& f : kEnv) {
        Value j = Value::Obj().Set("name", Value::Str(f.name)).Set("type", Value::Str(f.type == 'b' ? "bool" : f.type == 'n' ? "number" : "color"));
        if (f.type == 'n') j.Set("min", Value::Num(f.lo)).Set("max", Value::Num(f.hi)).Set("default", Value::Num(R2(defaults.*(f.n))));
        else if (f.type == 'b') j.Set("default", Value::Boolean(defaults.*(f.b)));
        else j.Set("default", ColorJson(defaults.*(f.c)));
        j.Set("doc", Value::Str(f.doc));
        out.Push(std::move(j));
    }
    return out;
}
} // namespace detail

} // namespace okay::automation
