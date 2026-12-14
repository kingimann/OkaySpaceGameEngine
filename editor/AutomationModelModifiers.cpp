// AutomationModelModifiers.cpp: the modifier stack as commands (model.modifier.list / add / set / move / remove / apply).
// Part of the modeling commands (model.*); the shared helpers are in AutomationModelKit.hpp. The stack itself is the
// Modifiers system (okay/Modeling/Modifiers.hpp, the MeshModifiers component): non-destructive, saved with the scene,
// the same stack the Inspector shows. This file reads and writes its settings as JSON. Our own code and names.
#include "AutomationModelKit.hpp"

#include "okay/Components/MeshModifiers.hpp"
#include "okay/Components/MeshRenderer.hpp"

#include <cstdio>
#include <cstring>

namespace oked::automation {

namespace {

using T = okay::MeshModifier::Type;

struct TypeWord { T type; const char* word; const char* keys; const char* about; };
const std::vector<TypeWord>& Types() {
    static const std::vector<TypeWord> k = {
        {T::Mirror, "mirror", "x, y, z (which planes, true/false), merge", "reflect across the object's own planes; the halves join"},
        {T::Array, "array", "count, offset [x, y, z], relative (offset times the size)", "copies in a row"},
        {T::Subdivision, "subdivision", "levels (0 to 4), smooth", "smooth subdivision (Catmull-Clark)"},
        {T::Solidify, "solidify", "thickness", "give a surface thickness"},
        {T::Bevel, "bevel", "width, segments, angle (edges sharper than it), weights (only weighted edges)", "round the sharp edges"},
        {T::Boolean, "boolean", "target (an object's name), op (union, subtract, intersect), voxel", "combine with another object"},
        {T::Decimate, "decimate", "cell (merge corners within this size)", "fewer faces"},
        {T::Displace, "displace", "strength, frequency, seed", "bumpy surface from noise"},
        {T::CurveArray, "curve_array", "count, path [[x, y, z], ...], align", "copies along a curve"},
        {T::Weld, "weld", "distance", "join corners closer than a distance"},
        {T::Smooth, "smooth", "iterations, factor, parts", "relax the surface (corners toward their neighbours)"},
        {T::Shrinkwrap, "shrinkwrap", "target (an object's name), distance (stand-off), factor (1 = onto it), parts", "pull the surface onto another object's"},
        {T::Lattice, "lattice", "offsets (eight [x, y, z], corner k at x = k&1, y = k&2, z = k&4 of the box), factor, parts", "bend the model with a cage of eight corners"},
        {T::WeightedNormals, "weighted_normals", "angle (split sharper edges), factor (bigger faces count more: the area to this power)", "shading led by the big faces"},
        {T::UVProject, "uv_project", "mode (box, flat, tube, ball), axis (flat: x, y, z), tile", "lay a picture wrap from outside"},
        {T::Triangulate, "triangulate", "", "every triangle a face of its own"},
        {T::EdgeSplit, "edge_split", "angle", "split the corners along edges sharper than the angle (hard edges)"},
    };
    return k;
}
const TypeWord* FindType(const std::string& w) {
    const std::string k = okay::str::LowerAscii(w);
    for (const TypeWord& t : Types()) {
        std::string a = t.word, b = k;
        for (char& ch : b) if (ch == ' ' || ch == '-') ch = '_';
        if (a == b) return &t;
    }
    return nullptr;
}
const TypeWord* WordOf(T t) { for (const TypeWord& x : Types()) if (x.type == t) return &x; return nullptr; }
std::string TypeList() { std::string s; for (const TypeWord& t : Types()) s += (s.empty() ? "" : ", ") + std::string(t.word); return s; }

const char* kModes[4] = {"box", "flat", "tube", "ball"};
const char* kOps[3] = {"union", "subtract", "intersect"};

/// Lay `args` over `m` (only the settings its type has; a setting it does not have is refused by name).
bool ReadSettings(const Value& args, okay::MeshModifier& m, std::string& why) {
    if (!args.IsObject()) { why = "'settings' is an object."; return false; }
    const TypeWord* tw = WordOf(m.type);
    auto num = [&](const char* key, float lo, float hi, float& out) {
        const Value* v = args.Get(key);
        if (!v) return true;
        double n = 0;
        if (!FiniteNumber(v, n) || n < lo || n > hi) { char b[160]; std::snprintf(b, sizeof b, "'%s' is a number from %g to %g.", key, (double)lo, (double)hi); why = b; return false; }
        out = (float)n;
        return true;
    };
    auto whole = [&](const char* key, int lo, int hi, int& out) {
        const Value* v = args.Get(key);
        if (!v) return true;
        double n = 0;
        if (!FiniteNumber(v, n) || n != std::floor(n) || n < lo || n > hi) { why = std::string("'") + key + "' is a whole number from " + std::to_string(lo) + " to " + std::to_string(hi) + "."; return false; }
        out = (int)n;
        return true;
    };
    auto flag = [&](const char* key, bool& out) {
        const Value* v = args.Get(key);
        if (!v) return true;
        if (!v->IsBool()) { why = std::string("'") + key + "' is true or false."; return false; }
        out = v->boolean;
        return true;
    };
    auto text = [&](const char* key, std::string& out) {
        const Value* v = args.Get(key);
        if (!v) return true;
        if (!v->IsString()) { why = std::string("'") + key + "' is text."; return false; }
        out = v->string;
        return true;
    };
    auto word = [&](const char* key, const char* const* words, int n, int& out) {
        const Value* v = args.Get(key);
        if (!v) return true;
        for (int i = 0; i < n; ++i) if (v->IsString() && v->string == words[i]) { out = i; return true; }
        why = std::string("'") + key + "' is one of:";
        for (int i = 0; i < n; ++i) why += std::string(" ") + words[i];
        why += ".";
        return false;
    };
    std::initializer_list<const char*> common = {"on", "editMode"};
    std::vector<const char*> allowed(common);
    auto allow = [&](std::initializer_list<const char*> ks) { for (const char* k : ks) allowed.push_back(k); };
    switch (m.type) {
        case T::Mirror: allow({"x", "y", "z", "merge"}); break;
        case T::Array: allow({"count", "offset", "relative"}); break;
        case T::Subdivision: allow({"levels", "smooth"}); break;
        case T::Solidify: allow({"thickness"}); break;
        case T::Bevel: allow({"width", "segments", "angle", "weights"}); break;
        case T::Boolean: allow({"target", "op", "voxel"}); break;
        case T::Decimate: allow({"cell"}); break;
        case T::Displace: allow({"strength", "frequency", "seed"}); break;
        case T::CurveArray: allow({"count", "path", "align"}); break;
        case T::Weld: allow({"distance"}); break;
        case T::Smooth: allow({"iterations", "factor", "parts"}); break;
        case T::Shrinkwrap: allow({"target", "distance", "factor", "parts"}); break;
        case T::Lattice: allow({"offsets", "factor", "parts"}); break;
        case T::WeightedNormals: allow({"angle", "factor"}); break;
        case T::UVProject: allow({"mode", "axis", "tile"}); break;
        case T::Triangulate: break;
        case T::EdgeSplit: allow({"angle"}); break;
        default: break;
    }
    for (const auto& kv : args.object)
        if (std::find_if(allowed.begin(), allowed.end(), [&](const char* k) { return kv.first == k; }) == allowed.end()) {
            why = std::string("A ") + (tw ? tw->word : "modifier") + " modifier has no setting '" + kv.first + "' (it has: " + (tw && *tw->keys ? tw->keys : "none") + "; and on, editMode).";
            return false;
        }
    if (!flag("on", m.enabled) || !flag("editMode", m.showInEditMode)) return false;
    if (!flag("x", m.mirrorX) || !flag("y", m.mirrorY) || !flag("z", m.mirrorZ) || !flag("merge", m.mirrorMerge)) return false;
    if (!whole("count", 1, 1000, m.count) || !flag("relative", m.relative)) return false;
    if (const Value* o = args.Get("offset")) if (!ReadVec3(o, m.offset)) { why = "'offset' is [x, y, z]."; return false; }
    if (!whole("levels", 0, 4, m.levels) || !flag("smooth", m.smoothShading) || !num("thickness", -100, 100, m.thickness)) return false;
    if (!num("width", 0.0001f, 100, m.width) || !whole("segments", 1, 8, m.segments) || !num("angle", 0, 180, m.angle) || !flag("weights", m.useBevelWeights)) return false;
    if (!text("target", m.target) || !word("op", kOps, 3, m.boolOp) || !num("voxel", 0.005f, 10, m.voxel) || !num("cell", 0.0001f, 100, m.cellSize)) return false;
    if (!num("strength", -100, 100, m.strength) || !num("frequency", 0.001f, 1000, m.frequency) || !whole("seed", 0, 1000000, m.seed)) return false;
    if (!flag("align", m.align)) return false;
    if (const Value* p = args.Get("path")) {
        if (!p->IsArray() || p->array.size() < 2 || p->array.size() > 1000) { why = "'path' is 2 to 1000 points [x, y, z]."; return false; }
        m.path.clear();
        for (const Value& q : p->array) { Vec3 v; if (!ReadVec3(&q, v)) { why = "Each point of 'path' is [x, y, z]."; return false; } m.path.push_back(v); }
    }
    if (!num("distance", -100, 100, m.distance) || !whole("iterations", 0, 200, m.iterations) || !text("parts", m.parts)) return false;
    if (m.type == T::UVProject) { if (!num("tile", 0.001f, 1000, m.factor)) return false; }
    else if (!num("factor", -8, 8, m.factor)) return false;
    if (!word("mode", kModes, 4, m.mode)) return false;
    if (const Value* a = args.Get("axis")) {
        const char* axes[3] = {"x", "y", "z"};
        int ax = -1;
        for (int i = 0; i < 3; ++i) if (a->IsString() && a->string == axes[i]) ax = i;
        if (ax < 0) { why = "'axis' is x, y or z."; return false; }
        m.levels = ax;
    }
    if (const Value* o = args.Get("offsets")) {
        if (!o->IsArray() || o->array.size() != 8) { why = "'offsets' is eight [x, y, z], one per corner of the cage."; return false; }
        m.path.clear();
        for (const Value& q : o->array) { Vec3 v; if (!ReadVec3(&q, v)) { why = "Each of 'offsets' is [x, y, z]."; return false; } m.path.push_back(v); }
    }
    return true;
}

Value R(float v) { return R3(v); }

/// A modifier's settings (only its type's), and one line of text.
Value Settings(const okay::MeshModifier& m, std::string& line) {
    Value s = Value::Obj();
    char b[200] = {0};
    switch (m.type) {
        case T::Mirror: s.Set("x", Value::Boolean(m.mirrorX)).Set("y", Value::Boolean(m.mirrorY)).Set("z", Value::Boolean(m.mirrorZ)).Set("merge", Value::Boolean(m.mirrorMerge));
            std::snprintf(b, sizeof b, "%s%s%s", m.mirrorX ? "x " : "", m.mirrorY ? "y " : "", m.mirrorZ ? "z " : ""); break;
        case T::Array: s.Set("count", Value::Num(m.count)).Set("offset", V3(m.offset)).Set("relative", Value::Boolean(m.relative));
            std::snprintf(b, sizeof b, "%d copies, offset %g %g %g%s", m.count, (double)m.offset.x, (double)m.offset.y, (double)m.offset.z, m.relative ? " (times the size)" : ""); break;
        case T::Subdivision: s.Set("levels", Value::Num(m.levels)).Set("smooth", Value::Boolean(m.smoothShading)); std::snprintf(b, sizeof b, "%d levels", m.levels); break;
        case T::Solidify: s.Set("thickness", R(m.thickness)); std::snprintf(b, sizeof b, "thickness %g", (double)m.thickness); break;
        case T::Bevel: s.Set("width", R(m.width)).Set("segments", Value::Num(m.segments)).Set("angle", R(m.angle)).Set("weights", Value::Boolean(m.useBevelWeights));
            std::snprintf(b, sizeof b, "width %g, %d segments, edges over %g degrees%s", (double)m.width, m.segments, (double)m.angle, m.useBevelWeights ? ", weighted only" : ""); break;
        case T::Boolean: s.Set("target", Value::Str(m.target)).Set("op", Value::Str(kOps[std::clamp(m.boolOp, 0, 2)])).Set("voxel", R(m.voxel));
            std::snprintf(b, sizeof b, "%s %s", kOps[std::clamp(m.boolOp, 0, 2)], m.target.c_str()); break;
        case T::Decimate: s.Set("cell", R(m.cellSize)); std::snprintf(b, sizeof b, "cell %g", (double)m.cellSize); break;
        case T::Displace: s.Set("strength", R(m.strength)).Set("frequency", R(m.frequency)).Set("seed", Value::Num(m.seed));
            std::snprintf(b, sizeof b, "strength %g, frequency %g, seed %d", (double)m.strength, (double)m.frequency, m.seed); break;
        case T::CurveArray: s.Set("count", Value::Num(m.count)).Set("points", Value::Num((double)m.path.size())).Set("align", Value::Boolean(m.align));
            std::snprintf(b, sizeof b, "%d copies along %zu points", m.count, m.path.size()); break;
        case T::Weld: s.Set("distance", Value::Num(m.distance)); std::snprintf(b, sizeof b, "within %g", (double)m.distance); break;
        case T::Smooth: s.Set("iterations", Value::Num(m.iterations)).Set("factor", R(m.factor)); std::snprintf(b, sizeof b, "%d passes of %g", m.iterations, (double)m.factor); break;
        case T::Shrinkwrap: s.Set("target", Value::Str(m.target)).Set("distance", R(m.distance)).Set("factor", R(m.factor));
            std::snprintf(b, sizeof b, "onto %s, off %g, %g of the way", m.target.c_str(), (double)m.distance, (double)m.factor); break;
        case T::Lattice: { Value o = Value::Arr(); for (const Vec3& v : m.path) o.Push(V3(v)); s.Set("offsets", std::move(o)).Set("factor", R(m.factor)); std::snprintf(b, sizeof b, "cage of 8, factor %g", (double)m.factor); break; }
        case T::WeightedNormals: s.Set("angle", R(m.angle)).Set("factor", R(m.factor)); std::snprintf(b, sizeof b, "split over %g degrees, area to the power %g", (double)m.angle, (double)m.factor); break;
        case T::UVProject: s.Set("mode", Value::Str(kModes[std::clamp(m.mode, 0, 3)])).Set("axis", Value::Str(std::string(1, "xyz"[std::clamp(m.levels, 0, 2)]))).Set("tile", R(m.factor));
            std::snprintf(b, sizeof b, "%s, tile %g", kModes[std::clamp(m.mode, 0, 3)], (double)m.factor); break;
        case T::Triangulate: break;
        case T::EdgeSplit: s.Set("angle", R(m.angle)); std::snprintf(b, sizeof b, "edges over %g degrees", (double)m.angle); break;
        default: break;
    }
    if ((m.type == T::Smooth || m.type == T::Shrinkwrap || m.type == T::Lattice) && !m.parts.empty()) { s.Set("parts", Value::Str(m.parts)); std::strncat(b, (", parts " + m.parts).c_str(), sizeof b - std::strlen(b) - 1); }
    line = b;
    return s;
}

/// The object's stack (made when `make`), or null with `refused`.
okay::MeshModifiers* Stack(Call& c, EditorState& ed, GameObject*& g, bool make, Result& refused) {
    okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
    if (!mr) return nullptr;
    auto* mm = g->GetComponent<okay::MeshModifiers>();
    if (!mm && make) mm = g->AddComponent<okay::MeshModifiers>();
    if (!mm) refused = Result::Fail(code::NotFound, g->name + " has no modifiers (model.modifier.add adds one).");
    return mm;
}

bool Index(Call& c, const okay::MeshModifiers* mm, const char* key, int& out, Result& refused) {
    const Value* v = c.Get(key);
    double n = 0;
    if (!v || !FiniteNumber(v, n) || n != std::floor(n) || n < 1 || n > (double)mm->modifiers.size()) {
        refused = Bad(std::string("'") + key + "' is a modifier's place in the stack, 1 to " + std::to_string(mm->modifiers.size()) + " (model.modifier.list).");
        return false;
    }
    out = (int)n - 1;
    return true;
}

Value ListOf(GameObject* g, okay::MeshModifiers* mm) {
    mm->Refresh(true);
    Value rows = Value::Arr();
    std::string text;
    for (std::size_t i = 0; i < mm->modifiers.size(); ++i) {
        const okay::MeshModifier& m = mm->modifiers[i];
        std::string line;
        const TypeWord* tw = WordOf(m.type);
        Value row = Value::Obj().Set("index", Value::Num((double)i + 1)).Set("type", Value::Str(tw ? tw->word : "?")).Set("on", Value::Boolean(m.enabled))
                        .Set("settings", Settings(m, line));
        if (i < mm->errors.size() && !mm->errors[i].empty()) row.Set("error", Value::Str(mm->errors[i]));
        if (i < mm->costMs.size()) row.Set("ms", R3(mm->costMs[i]));
        text += std::to_string(i + 1) + ". " + (tw ? tw->word : "?") + (m.enabled ? "" : " (off)") + (line.empty() ? "" : ": " + line) +
                (i < mm->errors.size() && !mm->errors[i].empty() ? " [" + mm->errors[i] + "]" : "") + "\n";
        rows.Push(std::move(row));
    }
    auto* mr = g->GetComponent<okay::MeshRenderer>();
    return Value::Obj().Set("object", Value::Str(g->Path())).Set("modifiers", std::move(rows)).Set("text", Value::Str(text))
        .Set("baseTriangles", Value::Num(mr->mesh.TriangleCount())).Set("resultTriangles", Value::Num(mr->DisplayMesh().TriangleCount()));
}

} // namespace

void modelkit::AddModelModifierCommands(ModelCommandAdder& r) {
    std::string types;
    for (const TypeWord& t : Types()) types += std::string(types.empty() ? "" : "; ") + t.word + " (" + t.about + (*t.keys ? ": " + std::string(t.keys) : std::string()) + ")";
    const std::string addAbout = "Add a modifier to an object's stack (non-destructive: the base mesh is kept, the stack is saved with the scene). Types: " + types + ".";
    const std::string typeAbout = "The modifier: " + TypeList() + ".";
    r.Add(EditorCommand("model.modifier.list", "An object's modifier stack, one line per modifier in order: its type, settings, whether it is on, its error and cost. The base mesh stays as it is; the stack's result is what is drawn and exported.",
              {kObject}, "{object, modifiers: [{index, type, on, settings, error, ms}], text, baseTriangles, resultTriangles}", 0,
              [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  auto* mm = g->GetComponent<okay::MeshModifiers>();
                  if (!mm) return Result::Ok(Value::Obj().Set("object", Value::Str(g->Path())).Set("modifiers", Value::Arr()).Set("text", Value::Str("(no modifiers)")));
                  return Result::Ok(ListOf(g, mm));
              }, {code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.modifier.add", addAbout.c_str(),
              {kObject, Arg("type", ParamType::String, typeAbout.c_str(), true),
               Arg("settings", ParamType::Object, "Its settings (see the type), such as {\"width\": 0.01, \"segments\": 3}."),
               Arg("at", ParamType::Integer, "Its place in the stack, 1 = first (default: last).")},
              "{object, modifiers, text, baseTriangles, resultTriangles}", flag::Undoable, [](Call& c, EditorState& ed) {
                  const TypeWord* tw = FindType(c.Str("type"));
                  if (!tw) return Bad("'type' is one of: " + TypeList() + ".");
                  okay::MeshModifier m = okay::MeshModifier::Make(tw->type);
                  std::string why;
                  if (const Value* s = c.Get("settings")) if (!ReadSettings(*s, m, why)) return Bad(why);
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshModifiers* mm = Stack(c, ed, g, true, refused);
                  if (!mm) return refused;
                  int at = (int)mm->modifiers.size();
                  if (c.Has("at")) {
                      double n = 0;
                      if (!FiniteNumber(c.Get("at"), n) || n != std::floor(n) || n < 1 || n > (double)mm->modifiers.size() + 1) return Bad("'at' is 1 to " + std::to_string(mm->modifiers.size() + 1) + ".");
                      at = (int)n - 1;
                  }
                  mm->modifiers.insert(mm->modifiers.begin() + at, m);
                  return Result::Ok(ListOf(g, mm));
              }, {code::InvalidParams, code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.modifier.set", "Change one modifier's settings (or turn it on or off) by its place in the stack.",
              {kObject, Arg("index", ParamType::Integer, "Its place, 1 = first (model.modifier.list).", true),
               Arg("settings", ParamType::Object, "The settings to change; {\"on\": false} turns it off.", true)},
              "{object, modifiers, text}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshModifiers* mm = Stack(c, ed, g, false, refused);
                  if (!mm) return refused;
                  int i = 0;
                  if (!Index(c, mm, "index", i, refused)) return refused;
                  okay::MeshModifier m = mm->modifiers[(std::size_t)i];
                  std::string why;
                  if (!ReadSettings(*c.Get("settings"), m, why)) return Bad(why);
                  mm->modifiers[(std::size_t)i] = m;
                  return Result::Ok(ListOf(g, mm));
              }, {code::InvalidParams, code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.modifier.move", "Move a modifier to another place in the stack (the order changes the result: a bevel before a subdivision is not the same as after it).",
              {kObject, Arg("index", ParamType::Integer, "Its place now, 1 = first.", true), Arg("to", ParamType::Integer, "Its new place.", true)},
              "{object, modifiers, text}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshModifiers* mm = Stack(c, ed, g, false, refused);
                  if (!mm) return refused;
                  int from = 0, to = 0;
                  if (!Index(c, mm, "index", from, refused) || !Index(c, mm, "to", to, refused)) return refused;
                  mm->Move(from, to);
                  return Result::Ok(ListOf(g, mm));
              }, {code::InvalidParams, code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.modifier.remove", "Take a modifier out of the stack; the base mesh is as it was.",
              {kObject, Arg("index", ParamType::Integer, "Its place, 1 = first.", true)},
              "{object, modifiers, text}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshModifiers* mm = Stack(c, ed, g, false, refused);
                  if (!mm) return refused;
                  int i = 0;
                  if (!Index(c, mm, "index", i, refused)) return refused;
                  mm->modifiers.erase(mm->modifiers.begin() + i);
                  return Result::Ok(ListOf(g, mm));
              }, {code::InvalidParams, code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.modifier.apply", "Bake a modifier into the base mesh for good and take it out of the stack (or every modifier in order, with no index). One undo step.",
              {kObject, Arg("index", ParamType::Integer, "Its place, 1 = first (none: the whole stack).")},
              "{object, modifiers, text, baseTriangles}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshModifiers* mm = Stack(c, ed, g, false, refused);
                  if (!mm) return refused;
                  auto* mr = g->GetComponent<okay::MeshRenderer>();
                  if (c.Has("index")) {
                      int i = 0;
                      if (!Index(c, mm, "index", i, refused)) return refused;
                      std::string why;
                      if (!mm->Apply(i, &why)) return Result::Fail(code::Failed, "The modifier could not be applied: " + why);
                  } else mm->ApplyAll();
                  MeshChanged(mr, g);
                  return Result::Ok(ListOf(g, mm));
              }, {code::InvalidParams, code::NotFound, code::Refused, code::Failed}));
}

} // namespace oked::automation
