// The modeling commands (model.*): how an agent, a script through automation, or a person at `okay automation` models
// on purpose. Every command is a thin wrapper; the work is the engine's and runs with no Claude involved:
//   model.ops / model.apply          the table of operations and its one runner (okay/Modeling/ModelOps.hpp), with the
//                                    Modeling window's Easy ids and amounts (ModelingEasyOps.hpp) for the older ids
//   model.faces / pick / check / info   reading a model back and checking it (okay/Modeling/MeshDescribe.hpp)
//   model.shape                      Mesh::Box / Cylinder / Sphere / Cone / Prism / Stairs / Lathe / Extrude, CurvePipe
//   model.template.*                 Guided creation (okay/Modeling/Guided.hpp): templates, designs, seeded variation
//   model.save / model.parts         Model Files (.okaymesh; okay/Modeling/MeshAsset.hpp, MeshLibrary.hpp)
//   model.guide                      the conventions in a few lines
// The mesh-only half of each command is in namespace modelcmd (declared in AutomationEditor.hpp), so it is tested on
// a bare Mesh; the command finds the object, calls it, then does what the editor's own buttons do afterwards (drop
// the cached drawn mesh, refit an auto-fitted collider).
// Answers are kept under the AI agent's cut-off (8,000 characters): lists are pages, and a page stops early when it
// would be too long.
// Written on those APIs; the only logic here is reading JSON and writing JSON. Our own code and names.
#include "AutomationEditor.hpp"

#include "ModelingEasyOps.hpp"
#include "okay/Core/SafeCast.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Modeling/Curve.hpp"
#include "okay/Modeling/MeshAsset.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/MeshExport.hpp"
#include "okay/Modeling/MeshLibrary.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Physics/ColliderFit.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>

namespace oked::automation {

using okay::automation::Arg;
using okay::automation::ArgChoice;
using okay::automation::ArgDefault;
using okay::automation::Call;
using okay::automation::Error;
using okay::automation::Fail;
using okay::automation::ParamType;
using okay::automation::Registry;
using okay::automation::Result;
using okay::json::Value;
namespace code = okay::automation::code;
namespace flag = okay::automation::flag;
using okay::GameObject;
using okay::Mesh;
using okay::Vec3;
using okay::editor::EditorState;
namespace om = okay::modeling;
namespace gd = okay::modeling::guided;

// ---- The helpers the mesh command files share (AutomationEditor.hpp) ---------------------------------------------------

okay::MeshRenderer* MeshOf(Call& c, EditorState& ed, Error& e, GameObject** out) {
    GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
    if (!g) return nullptr;
    if (out) *out = g;
    auto* mr = g->GetComponent<okay::MeshRenderer>();
    if (!mr) e = {code::NotFound, g->name + " has no Mesh Renderer.", {}};
    return mr;
}

Value MeshJson(const Mesh& m) {
    const auto topo = m.Topology();
    return Value::Obj().Set("vertices", Value::Num((double)m.vertices.size())).Set("triangles", Value::Num(m.TriangleCount()))
        .Set("openEdges", Value::Num((double)topo.boundaryEdges)).Set("name", Value::Str(m.name));
}

namespace {

/// A JSON number as an int: a huge one is held at the end of the int range, never an undefined cast.
int HeldInt(double v) {
    const long long n = okay::SafeInt64(v);
    const long long lo = std::numeric_limits<int>::min(), hi = std::numeric_limits<int>::max();
    return (int)(n < lo ? lo : (n > hi ? hi : n));
}

} // namespace

std::vector<int> IntList(Call& c, const char* name) {
    std::vector<int> v;
    if (const Value* a = c.Get(name)) for (const Value& x : a->array) if (x.IsNumber()) v.push_back(HeldInt(x.number));
    return v;
}

namespace {

const okay::automation::Param kObject = Arg("object", ParamType::String, "The object: its id (GUID), a path such as Parent/Child, or a unique name.", true);

// ---- Reading JSON ------------------------------------------------------------------------------------------------------

Result Bad(const std::string& message) { return Result::Fail(code::InvalidParams, message); }

/// A number rounded for an answer (three decimals are plenty to choose a face by, and keep the answer short).
Value R3(double v) { return Value::Num(std::isfinite(v) ? std::round(v * 1000.0) / 1000.0 : 0.0); }
Value V3(const Vec3& v) { return Value::Arr().Push(R3(v.x)).Push(R3(v.y)).Push(R3(v.z)); }

bool FiniteNumber(const Value* v, double& out) {
    if (!v || !v->IsNumber() || !std::isfinite(v->number)) return false;
    out = v->number;
    return true;
}

/// {x,y,z} or [x,y,z], every part a real number.
bool ReadVec3(const Value* v, Vec3& out) {
    if (!v) return false;
    double x = 0, y = 0, z = 0;
    if (v->IsArray()) {
        if (v->array.size() != 3 || !FiniteNumber(&v->array[0], x) || !FiniteNumber(&v->array[1], y) || !FiniteNumber(&v->array[2], z)) return false;
    } else if (v->IsObject()) {
        if (!FiniteNumber(v->Get("x"), x) || !FiniteNumber(v->Get("y"), y) || !FiniteNumber(v->Get("z"), z)) return false;
    } else return false;
    out = Vec3{(float)x, (float)y, (float)z};
    return true;
}

/// A list of whole numbers ("faces", "corners"). False with `why` for anything else in the list.
bool ReadInts(const Value* v, const char* what, std::vector<int>& out, std::string& why) {
    out.clear();
    if (!v || v->IsNull()) return true;
    if (!v->IsArray()) { why = std::string("'") + what + "' must be a list of whole numbers."; return false; }
    for (const Value& x : v->array) {
        if (!x.IsNumber() || !std::isfinite(x.number) || x.number != std::floor(x.number)) { why = std::string("'") + what + "' must hold whole numbers only."; return false; }
        out.push_back(HeldInt(x.number));
    }
    return true;
}

/// Edges as pairs of corner numbers: [[0,1],[2,3]].
bool ReadEdges(const Value* v, std::vector<std::pair<int, int>>& out, std::string& why) {
    out.clear();
    if (!v || v->IsNull()) return true;
    const char* shape = "'edges' must be a list of pairs of corner numbers, such as [[0,1],[2,3]].";
    if (!v->IsArray()) { why = shape; return false; }
    for (const Value& e : v->array) {
        std::vector<int> pair;
        std::string ignored;
        if (!e.IsArray() || e.array.size() != 2 || !ReadInts(&e, "edges", pair, ignored)) { why = shape; return false; }
        out.push_back({pair[0], pair[1]});
    }
    return true;
}

/// Every key of `o` is one of `known` (a mistyped setting is refused by name, not ignored).
bool OnlyKeys(const Value& o, std::initializer_list<const char*> known, const char* where, std::string& why) {
    for (const auto& kv : o.object) {
        bool ok = false;
        for (const char* k : known) if (kv.first == k) ok = true;
        if (ok) continue;
        why = std::string(where) + " has no '" + kv.first + "'. It takes:";
        for (const char* k : known) why += std::string(" ") + k;
        why += ".";
        return false;
    }
    return true;
}

/// A pick rule: {side, facing, within, boxMin, boxMax, wholeInBox, slot, like, likeBy, tolerance, partOf, minArea, maxArea}.
bool ReadRule(const Value& o, om::FaceRule& rule, std::string& why) {
    if (!o.IsObject()) { why = "A pick rule is an object, such as {\"side\": \"+y\"}."; return false; }
    if (!OnlyKeys(o, {"side", "facing", "within", "boxMin", "boxMax", "wholeInBox", "slot", "like", "likeBy", "tolerance", "partOf", "minArea", "maxArea"}, "A pick rule", why)) return false;
    double n = 0;
    if (const Value* v = o.Get("side")) {
        Vec3 dir;
        if (!v->IsString() || !om::SideDirection(v->string, dir)) { why = "'side' is one of +x, -x, +y, -y, +z, -z (+y is up)."; return false; }
        rule.side = v->string;
    }
    if (const Value* v = o.Get("facing")) {
        if (!ReadVec3(v, rule.facing)) { why = "'facing' is a direction, such as [0,1,0] for up."; return false; }
        rule.useFacing = true;
    }
    if (const Value* v = o.Get("within")) {
        if (!FiniteNumber(v, n) || n < 0 || n > 180) { why = "'within' is an angle from 0 to 180 degrees."; return false; }
        rule.withinDegrees = (float)n;
    }
    const bool lo = o.Get("boxMin") != nullptr, hi = o.Get("boxMax") != nullptr;
    if (lo || hi) {
        if (!lo || !hi || !ReadVec3(o.Get("boxMin"), rule.boxMin) || !ReadVec3(o.Get("boxMax"), rule.boxMax)) { why = "A box needs both 'boxMin' and 'boxMax', each [x,y,z]."; return false; }
        rule.useBox = true;
    }
    if (const Value* v = o.Get("wholeInBox")) rule.wholeInBox = v->IsBool() && v->boolean;
    auto whole = [&](const char* key, int& out) {
        const Value* v = o.Get(key);
        if (!v) return true;
        if (!FiniteNumber(v, n) || n != std::floor(n) || n < 0) { why = std::string("'") + key + "' is a whole number, 0 or more."; return false; }
        out = HeldInt(n);
        return true;
    };
    if (!whole("slot", rule.slot) || !whole("like", rule.similarTo) || !whole("partOf", rule.connectedTo)) return false;
    if (const Value* v = o.Get("likeBy")) {
        const std::string w = v->IsString() ? okay::str::LowerAscii(v->string) : std::string();
        if (w == "facing") rule.similarKind = om::SimilarKind::Normal;
        else if (w == "area") rule.similarKind = om::SimilarKind::Area;
        else if (w == "slot") rule.similarKind = om::SimilarKind::Slot;
        else if (w == "plane") rule.similarKind = om::SimilarKind::Coplanar;
        else { why = "'likeBy' is one of facing, area, slot, plane."; return false; }
    }
    if (const Value* v = o.Get("tolerance")) {
        if (!FiniteNumber(v, n) || n < 0) { why = "'tolerance' is a number, 0 or more."; return false; }
        rule.similarTolerance = (float)n;
    }
    const Value* a0 = o.Get("minArea");
    const Value* a1 = o.Get("maxArea");
    if (a0 || a1) {
        double mn = 0, mx = -1;
        if ((a0 && (!FiniteNumber(a0, mn) || mn < 0)) || (a1 && (!FiniteNumber(a1, mx) || mx < 0))) { why = "'minArea' and 'maxArea' are areas, 0 or more."; return false; }
        rule.useArea = true;
        rule.minArea = (float)mn;
        rule.maxArea = (float)mx;
    }
    return true;
}

/// Whole numbers as a JSON list, at most `max` of them.
Value IntsJson(const std::vector<int>& v, std::size_t max) {
    Value a = Value::Arr();
    for (std::size_t i = 0; i < v.size() && i < max; ++i) a.Push(Value::Num(v[i]));
    return a;
}

std::string Hex(const okay::Color& c) {
    auto b = [](float v) { return (int)std::lround((v != v ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v))) * 255.0f); };
    static const char* kDigits = "0123456789abcdef";
    std::string s = "#";
    for (int v : {b(c.r), b(c.g), b(c.b)}) { s += kDigits[v >> 4]; s += kDigits[v & 15]; }
    return s;
}

Value ProblemsJson(const om::MeshCheckReport& rep, bool all) {
    Value rows = Value::Arr();
    for (const om::MeshCheckRow& row : rep.checks) {
        if (!all && row.passed) continue;
        Value r = Value::Obj().Set("code", Value::Str(row.code)).Set("count", Value::Num(row.count)).Set("message", Value::Str(row.message));
        if (all) r.Set("passed", Value::Boolean(row.passed));
        if (!row.sampleFaces.empty()) r.Set("sampleTriangles", IntsJson(row.sampleFaces, 8));
        rows.Push(std::move(r));
    }
    return rows;
}

// ---- model.apply: one step ---------------------------------------------------------------------------------------------

struct StepIn {
    std::string op;        // as the caller wrote it
    std::string row;       // the table row it runs
    om::ModelOpArgs args;
    om::ModelOpSelection picked;
    bool hasRule = false;
    om::FaceRule rule;
    std::string other;
};

const std::initializer_list<const char*> kStepKeys = {"op", "args", "faces", "edges", "corners", "pick", "other", "strength", "color"};

bool ReadStep(const Value& s, StepIn& out, std::string& why) {
    const Value* op = s.Get("op");
    if (!op || !op->IsString() || op->string.empty()) { why = "Name the operation in 'op' (model.ops lists them)."; return false; }
    out.op = op->string;
    om::ModelOpArgs given;
    if (const Value* a = s.Get("args")) {
        if (!a->IsObject()) { why = "'args' is an object of settings, such as {\"distance\": 1.5}."; return false; }
        for (const auto& kv : a->object) {
            if (kv.second.IsNumber()) given.Set(kv.first, kv.second.number);   // (a number that is not finite is refused by name in RunModelOp)
            else if (kv.second.IsString()) given.Set(kv.first, kv.second.string);
            else if (kv.second.IsBool()) given.Set(kv.first, kv.second.boolean ? 1.0 : 0.0);
            else { why = "The setting '" + kv.first + "' must be a number or a word."; return false; }
        }
    }
    if (!ReadInts(s.Get("faces"), "faces", out.picked.faces, why) || !ReadInts(s.Get("corners"), "corners", out.picked.corners, why) ||
        !ReadEdges(s.Get("edges"), out.picked.edges, why)) return false;
    if (const Value* p = s.Get("pick")) {
        if (!out.picked.faces.empty()) { why = "Give 'faces' or a 'pick' rule, not both."; return false; }
        if (!ReadRule(*p, out.rule, why)) return false;
        out.hasRule = true;
    }
    if (const Value* o = s.Get("other")) { if (!o->IsString()) { why = "'other' names the second model's object."; return false; } out.other = o->string; }
    // The Modeling window's Easy ids keep the Easy amounts ("push.out" is 0.3 out, "hollow" 0.1 thick) unless a setting is given.
    oked::easymodel::ToolArgs easy;
    double n = 0;
    if (FiniteNumber(s.Get("strength"), n)) easy.strength = (float)n;
    if (const Value* col = s.Get("color")) {
        if (FiniteNumber(col->Get("r"), n)) easy.r = (float)n;
        if (FiniteNumber(col->Get("g"), n)) easy.g = (float)n;
        if (FiniteNumber(col->Get("b"), n)) easy.b = (float)n;
    }
    const oked::easymodel::EasyRow e = oked::easymodel::EasyRowWith(out.op, easy, &given);
    out.row = e.row.empty() ? out.op : e.row;
    out.args = e.row.empty() ? given : e.amounts;
    if (out.op == "paint.all") out.picked.faces.clear();   // "Paint all" is the whole model whatever is picked
    if (!om::FindModelOp(out.row)) { why = "There is no operation '" + out.op + "' (model.ops lists them)."; return false; }
    return true;
}

// ---- model.shape -------------------------------------------------------------------------------------------------------

struct ShapeReader {
    const Value& p;
    std::string why;
    /// A length in units: 0.001 to 10000.
    float Size(const char* name, double def) {
        const Value* v = p.Get(name);
        if (!v || v->IsNull()) return (float)def;
        double n = 0;
        if (!FiniteNumber(v, n) || n < 0.001 || n > 10000) { if (why.empty()) why = std::string("'") + name + "' is a size from 0.001 to 10000 units."; return (float)def; }
        return (float)n;
    }
    int Count(const char* name, int def, int lo, int hi) {
        const Value* v = p.Get(name);
        if (!v || v->IsNull()) return def;
        double n = 0;
        if (!FiniteNumber(v, n) || n != std::floor(n) || n < lo || n > hi) {
            if (why.empty()) why = std::string("'") + name + "' is a whole number from " + std::to_string(lo) + " to " + std::to_string(hi) + ".";
            return def;
        }
        return (int)n;
    }
    /// "points": `least` to 256 rows of `width` numbers each.
    bool Points(int width, std::size_t least, std::vector<std::vector<double>>& out) {
        const Value* v = p.Get("points");
        const std::string shape = "'points' is a list of " + std::to_string(least) + " to 256 points, each " + (width == 2 ? "[a, b]" : "[x, y, z]") + ".";
        if (!v || !v->IsArray() || v->array.size() < least || v->array.size() > 256) { if (why.empty()) why = shape; return false; }
        for (const Value& row : v->array) {
            std::vector<double> nums;
            if (row.IsArray()) for (const Value& x : row.array) { double n = 0; if (FiniteNumber(&x, n) && std::fabs(n) <= 10000) nums.push_back(n); }
            else if (row.IsObject()) for (const char* k : {"x", "y", "z"}) { double n = 0; if (FiniteNumber(row.Get(k), n) && std::fabs(n) <= 10000) nums.push_back(n); }
            if ((int)nums.size() != width) { if (why.empty()) why = shape; return false; }
            out.push_back(std::move(nums));
        }
        return true;
    }
};

// ---- model.template.* --------------------------------------------------------------------------------------------------

const gd::Template* FindTemplate(const std::string& id) {
    gd::RegisterBuiltinTemplates();
    return gd::Registry::Instance().Find(id);
}

const char* KindWord(gd::ParamDef::Kind k) {
    return k == gd::ParamDef::Kind::Float ? "number" : k == gd::ParamDef::Kind::Int ? "whole number" : k == gd::ParamDef::Kind::Bool ? "yes/no" : "choice";
}

/// Lay "setting"/"value", "values" {setting: value} and "designs" {part: design} over a design. Every value is checked
/// against the template (Normalize would quietly hold a value inside its range; a caller is told instead).
bool ChangeDesign(const gd::Template& t, const Value& params, gd::Recipe& r, std::string& why) {
    auto set = [&](const std::string& id, const Value& v) {
        const gd::ParamDef* def = nullptr;
        for (const gd::ParamDef& p : t.params) if (p.id == id) def = &p;
        if (!def) {
            why = t.name + " has no setting '" + id + "'. It has:";
            for (const gd::ParamDef& p : t.params) why += " " + p.id;
            why += ".";
            return false;
        }
        double n = 0;
        if (v.IsBool()) n = v.boolean ? 1 : 0;
        else if (v.IsString() && def->kind == gd::ParamDef::Kind::Choice) {
            int found = -1;
            for (std::size_t i = 0; i < def->choices.size(); ++i) if (okay::str::LowerAscii(def->choices[i]) == okay::str::LowerAscii(v.string)) found = (int)i;
            if (found < 0) {
                why = "'" + id + "' is one of:";
                for (const std::string& c : def->choices) why += " " + c + ",";
                why.back() = '.';
                return false;
            }
            n = found;
        } else if (!FiniteNumber(&v, n)) { why = "'" + id + "' (" + def->label + ") must be a number."; return false; }
        const bool wholeOnly = def->kind != gd::ParamDef::Kind::Float;
        if (n < def->min || n > def->max || (wholeOnly && n != std::floor(n))) {
            why = "'" + id + "' (" + def->label + ") is a " + KindWord(def->kind) + " from " + okay::json::Write(R3(def->min)) + " to " + okay::json::Write(R3(def->max)) + ".";
            return false;
        }
        r.params[id] = n;
        return true;
    };
    if (const Value* s = params.Get("setting")) {
        const Value* v = params.Get("value");
        if (!s->IsString() || !v) { why = "Give the setting's name in 'setting' and what to set it to in 'value'."; return false; }
        if (!set(s->string, *v)) return false;
    }
    if (const Value* vals = params.Get("values")) {
        if (!vals->IsObject()) { why = "'values' is an object of settings, such as {\"height\": 2}."; return false; }
        for (const auto& kv : vals->object) if (!set(kv.first, kv.second)) return false;
    }
    if (const Value* ds = params.Get("designs")) {
        if (!ds->IsObject()) { why = "'designs' is an object of part to design, such as {\"post\": \"round\"}."; return false; }
        for (const auto& kv : ds->object) {
            const gd::SlotDef* slot = nullptr;
            for (const gd::SlotDef& s : t.slots) if (s.id == kv.first) slot = &s;
            if (!slot) {
                why = t.name + " has no part '" + kv.first + "'. It has:";
                for (const gd::SlotDef& s : t.slots) why += " " + s.id;
                why += ".";
                return false;
            }
            bool ok = false;
            if (kv.second.IsString()) for (const gd::DesignDef& d : slot->designs) if (d.id == kv.second.string) ok = true;
            if (!ok) {
                why = "The part '" + slot->id + "' has these designs:";
                for (const gd::DesignDef& d : slot->designs) why += " " + d.id;
                why += ".";
                return false;
            }
            r.slotDesign[slot->id] = kv.second.string;
        }
    }
    return true;
}

/// "seed" (a whole number from 0) and "strength" (0 to 1), when given.
bool ReadSeed(const Value& params, bool& has, std::uint32_t& seed, float& strength, std::string& why) {
    has = false;
    strength = 0.15f;
    double n = 0;
    if (const Value* v = params.Get("seed")) {
        if (!FiniteNumber(v, n) || n != std::floor(n) || n < 0 || n > 4294967295.0) { why = "'seed' is a whole number from 0 to 4294967295."; return false; }
        seed = (std::uint32_t)n;
        has = true;
    }
    if (const Value* v = params.Get("strength")) {
        if (!FiniteNumber(v, n) || n < 0 || n > 1) { why = "'strength' is from 0 to 1 (0.15 is a gentle variation)."; return false; }
        strength = (float)n;
    }
    return true;
}

} // namespace

// ---- The mesh-only halves ----------------------------------------------------------------------------------------------

namespace modelcmd {

Result Ops(const Value& params) {
    const Value* one = params.Get("op");
    if (one && one->IsString() && !one->string.empty()) {
        const om::ModelOpDef* d = om::FindModelOp(one->string);
        if (!d) return Result::Fail(code::NotFound, "There is no operation '" + one->string + "' (model.ops with no 'op' lists them).");
        Value settings = Value::Arr();
        for (const om::ModelOpParam& p : d->params) {
            Value s = Value::Obj().Set("id", Value::Str(p.id)).Set("label", Value::Str(p.label)).Set("unit", Value::Str(om::ModelOpUnitWord(p.unit)));
            if (p.choices.empty()) s.Set("min", Value::Num(p.min)).Set("max", Value::Num(p.max)).Set("default", Value::Num(p.def));
            else {
                Value words = Value::Arr();
                for (const char* w : p.choices) words.Push(Value::Str(w));
                const std::size_t def = (std::size_t)(p.def < 0 ? 0 : p.def);
                s.Set("choices", std::move(words)).Set("default", Value::Str(def < p.choices.size() ? p.choices[def] : ""));
            }
            if (p.sizeShare > 0) s.Set("goodStart", Value::Str("about " + okay::json::Write(R3(p.sizeShare)) + " of the model's longest side"));
            s.Set("about", Value::Str(p.tip));
            settings.Push(std::move(s));
        }
        Value older = Value::Arr();
        for (const char* a : d->aliases) older.Push(Value::Str(a));
        Value row = Value::Obj().Set("id", Value::Str(d->id)).Set("label", Value::Str(d->name)).Set("about", Value::Str(d->tip))
            .Set("needs", Value::Str(om::ModelOpNeedsWord(d->needs))).Set("alsoUses", Value::Str(om::ModelOpNeedsWord(d->alsoUses)))
            .Set("needsOther", Value::Boolean(d->needsOther)).Set("dropsSurfaceData", Value::Boolean(d->dropsSurfaceData))
            .Set("keepsFaceNumbers", Value::Boolean(d->keepsFaceNumbers)).Set("settings", std::move(settings)).Set("sameAs", std::move(older));
        return Result::Ok(Value::Obj().Set("op", std::move(row)));
    }
    // The short list: one line a row. `row` is kept for callers of the older answer (an operation is its own row).
    Value ops = Value::Arr();
    for (const om::ModelOpDef& d : om::ModelOps()) {
        std::string settings;
        for (const om::ModelOpParam& p : d.params) settings += (settings.empty() ? "" : ", ") + std::string(p.id);
        Value row = Value::Obj().Set("id", Value::Str(d.id)).Set("label", Value::Str(d.name)).Set("needs", Value::Str(om::ModelOpNeedsWord(d.needs)))
            .Set("settings", Value::Str(settings)).Set("row", Value::Str(d.id));
        if (d.dropsSurfaceData) row.Set("dropsSurfaceData", Value::Boolean(true));
        if (!d.aliases.empty()) {
            std::string same;
            for (const char* a : d.aliases) same += (same.empty() ? "" : ", ") + std::string(a);
            row.Set("sameAs", Value::Str(same));
        }
        ops.Push(std::move(row));
    }
    return Result::Ok(Value::Obj().Set("ops", std::move(ops))
        .Set("note", Value::Str("Ask again with 'op' for one operation's settings (unit, lowest, highest, default). 'sameAs' lists older ids that run "
                                "the same operation; squash, smooth, mirror, cut.half, hollow, round.it and round.corners are older ids that run it with "
                                "the Modeling window's Easy amounts unless you give the setting. dropsSurfaceData: picture wrap, slots and colours are lost.")));
}

Result Apply(Mesh& mesh, const Value& params, const OtherModel& otherModel) {
    // What to run: "steps" (a list), or one operation written at the top.
    std::vector<StepIn> steps;
    std::string why;
    const Value* list = params.Get("steps");
    if (list && !list->IsNull()) {
        if (params.Get("op")) return Bad("Give one operation in 'op' or a list in 'steps', not both.");
        if (!list->IsArray() || list->array.empty() || list->array.size() > 64) return Bad("'steps' is a list of 1 to 64 steps, each {op, args, faces or pick ...}.");
        for (std::size_t i = 0; i < list->array.size(); ++i) {
            const Value& s = list->array[i];
            const std::string where = "Step " + std::to_string(i + 1);
            StepIn in;
            if (!s.IsObject()) return Bad(where + " must be an object such as {\"op\": \"push_out\", \"args\": {\"distance\": 1}}.");
            if (!OnlyKeys(s, kStepKeys, where.c_str(), why) || !ReadStep(s, in, why)) return Bad(where + ": " + why);
            steps.push_back(std::move(in));
        }
    } else {
        StepIn in;
        if (!ReadStep(params, in, why)) return Bad(why);
        steps.push_back(std::move(in));
    }
    const bool many = list && !list->IsNull();

    Mesh before;
    try { before = mesh; } catch (...) { return Result::Fail(code::Failed, "The model is too big to change safely."); }
    auto refuse = [&](std::size_t i, const char* errorCode, const std::string& message) {
        mesh = std::move(before);   // all or nothing
        std::string m = message;
        if (many) m = "Step " + std::to_string(i + 1) + " of " + std::to_string(steps.size()) + " (" + steps[i].op + ") was refused, so none of the steps were kept. " + m;
        return Result::Fail(errorCode, m, Value::Obj().Set("step", Value::Num((double)i + 1)).Set("op", Value::Str(steps[i].op)));
    };
    Value done = Value::Arr();
    bool changed = false;
    std::string message;
    std::vector<int> lastNew;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        StepIn& s = steps[i];
        if (s.hasRule) {   // the rule reads the model as the steps before left it
            std::string err;
            s.picked.faces = om::PickFaces(mesh, s.rule, nullptr, &err);
            if (!err.empty()) return refuse(i, code::InvalidParams, err);
            if (s.picked.faces.empty()) return refuse(i, code::Failed, "The pick rule matched no face of the model.");
        }
        if (!s.other.empty()) {
            const Mesh* second = otherModel ? otherModel(s.other, why) : nullptr;
            if (!second) return refuse(i, code::NotFound, why.empty() ? "The second model '" + s.other + "' was not found." : why);
            s.args.With(*second);
        }
        const om::ModelOpResult r = om::RunModelOp(mesh, s.row, s.args, s.picked);
        if (!r.ok) return refuse(i, code::Failed, r.message);
        changed = changed || r.changed;
        message = r.message;
        lastNew = r.newFaces;
        if (many) {
            Value row = Value::Obj().Set("op", Value::Str(s.op)).Set("changed", Value::Boolean(r.changed)).Set("message", Value::Str(r.message));
            if (!r.newFaces.empty()) row.Set("newTriangles", IntsJson(r.newFaces, 16)).Set("newTriangleCount", Value::Num((double)r.newFaces.size()));
            done.Push(std::move(row));
        }
    }
    Value out = Value::Obj().Set("op", Value::Str(many ? "steps" : steps[0].op)).Set("changed", Value::Boolean(changed)).Set("message", Value::Str(message));
    if (many) out.Set("steps", std::move(done));
    else if (!lastNew.empty()) out.Set("newTriangles", IntsJson(lastNew, 32)).Set("newTriangleCount", Value::Num((double)lastNew.size()));
    out.Set("summary", Value::Str(om::SummariseMesh(mesh).Text()));
    const Value* check = params.Get("check");
    if (!check || !check->IsBool() || check->boolean) {
        const om::MeshCheckReport rep = om::CheckMesh(mesh);
        out.Set("problems", ProblemsJson(rep, false));
        out.Set("mesh", Value::Obj().Set("vertices", Value::Num(rep.vertices)).Set("triangles", Value::Num(rep.triangles)).Set("openEdges", Value::Num(rep.openEdges)));
    } else {
        out.Set("mesh", Value::Obj().Set("vertices", Value::Num((double)mesh.vertices.size())).Set("triangles", Value::Num(mesh.TriangleCount())));
    }
    return Result::Ok(std::move(out));
}

Result Faces(const Mesh& mesh, const Value& params, const Vec3& scale) {
    double first = 0, max = 50;
    if (const Value* v = params.Get("first")) if (!FiniteNumber(v, first) || first < 0 || first != std::floor(first)) return Bad("'first' is a whole number, 0 or more.");
    if (const Value* v = params.Get("max")) if (!FiniteNumber(v, max) || max < 1 || max != std::floor(max)) return Bad("'max' is a whole number, 1 or more.");
    first = std::min(first, (double)Mesh::kMaxTriangles);   // (no mesh that is walked has more faces; a huge number is simply past the end)
    const om::FaceList list = om::DescribeFaces(mesh, HeldInt(first), HeldInt(std::min(max, (double)om::kMaxFaceRows)), scale);
    if (list.overBudget) return Result::Fail(code::Refused, "The model has more triangles than the budget (" + std::to_string(Mesh::kMaxTriangles) + "), so its faces are not listed.");
    Value rows = Value::Arr();
    std::size_t used = 200;   // the fields around the rows
    int given = 0;
    for (const om::FaceInfo& f : list.faces) {
        Value row = Value::Obj().Set("face", Value::Num(f.face)).Set("triangles", IntsJson(f.triangles, 6)).Set("corners", Value::Num(f.corners))
            .Set("centre", V3(f.centre)).Set("facing", V3(f.normal)).Set("area", R3(f.area));
        if ((int)f.triangles.size() > 6) row.Set("triangleCount", Value::Num((double)f.triangles.size()));
        if (f.slot != 0) row.Set("slot", Value::Num(f.slot));
        if (f.hasColour) row.Set("colour", Value::Str(Hex(f.colour)));
        const std::size_t size = okay::json::Write(row).size() + 1;
        if (given > 0 && used + size > kAnswerChars) break;   // a page stops early instead of being cut in the middle
        used += size;
        rows.Push(std::move(row));
        ++given;
    }
    const int next = list.first + given;
    Value out = Value::Obj().Set("totalFaces", Value::Num(list.totalFaces)).Set("first", Value::Num(list.first)).Set("count", Value::Num(given));
    if (next < list.totalFaces) out.Set("next", Value::Num(next));   // ask again with first = next
    out.Set("faces", std::move(rows));
    return Result::Ok(std::move(out));
}

Result Pick(const Mesh& mesh, const Value& params) {
    om::FaceRule rule;
    std::string why;
    const Value* r = params.Get("rule");
    if (!r) return Bad("Give a 'rule', such as {\"side\": \"+y\"} for the faces that face up.");
    if (!ReadRule(*r, rule, why)) return Bad(why);
    std::vector<int> faces;
    const std::vector<int> tris = om::PickFaces(mesh, rule, &faces, &why);
    if (!why.empty()) return Bad(why);
    const std::size_t kMost = 800;   // about 5,000 characters of numbers
    Value out = Value::Obj().Set("faceCount", Value::Num((double)faces.size())).Set("triangleCount", Value::Num((double)tris.size()))
        .Set("triangles", IntsJson(tris, kMost));
    if (tris.size() > kMost) out.Set("truncated", Value::Boolean(true))
        .Set("note", Value::Str("Only the first " + std::to_string(kMost) + " triangle numbers are listed. model.apply takes the same rule in 'pick' and uses every face it matches."));
    return Result::Ok(std::move(out));
}

Result Check(const Mesh& mesh, const Value& params) {
    om::MeshCheckLimits limits;
    if (const Value* l = params.Get("limits")) {
        std::string why;
        if (!l->IsObject() || !OnlyKeys(*l, {"maxTriangles", "allowOpenEdges", "maxLooseParts", "maxDuplicateCorners"}, "'limits'", why))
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

Result Shape(const Value& params, Mesh& out) {
    const Value* k = params.Get("kind");
    const std::string kind = k && k->IsString() ? k->string : std::string("box");
    ShapeReader in{params, {}};
    Mesh m;
    if (kind == "box") {
        const float w = in.Size("width", 1), h = in.Size("height", 1), d = in.Size("depth", 1);
        if (in.why.empty()) m = Mesh::Box(w, h, d);
    } else if (kind == "cylinder") {
        const float r = in.Size("radius", 0.5), h = in.Size("height", 1);
        const int sides = in.Count("sides", 12, 3, 128);
        if (in.why.empty()) m = Mesh::Cylinder(r, h, sides);
    } else if (kind == "sphere") {
        const float r = in.Size("radius", 0.5);
        const int rings = in.Count("rings", 8, 2, 64), sides = in.Count("sides", 12, 3, 128);
        if (in.why.empty()) m = Mesh::Sphere(r, rings, sides);
    } else if (kind == "cone") {
        const float r = in.Size("radius", 0.5), h = in.Size("height", 1);
        const int sides = in.Count("sides", 16, 3, 128);
        if (in.why.empty()) m = Mesh::Cone(r, h, sides);
    } else if (kind == "prism") {
        const float r = in.Size("radius", 0.5), h = in.Size("height", 1);
        const int sides = in.Count("sides", 6, 3, 128);
        if (in.why.empty()) m = Mesh::Prism(sides, r, h);
    } else if (kind == "stairs") {
        const float w = in.Size("width", 1), h = in.Size("height", 1), d = in.Size("depth", 1);
        const int steps = in.Count("steps", 5, 1, 200);
        if (in.why.empty()) m = Mesh::Stairs(steps, w, h, d);
    } else if (kind == "lathe") {
        std::vector<std::vector<double>> pts;
        const int sides = in.Count("sides", 16, 3, 128);
        if (in.Points(2, 2, pts) && in.why.empty()) {
            std::vector<okay::Vec2> profile;
            for (const auto& p : pts) {
                if (p[0] < 0) return Bad("A lathe point is [distance from the middle, height]; the distance cannot be below 0.");
                profile.push_back(okay::Vec2{(float)p[0], (float)p[1]});
            }
            m = Mesh::Lathe(profile, sides);
        }
    } else if (kind == "outline") {
        std::vector<std::vector<double>> pts;
        const float depth = in.Size("depth", 1);
        if (in.Points(2, 3, pts) && in.why.empty()) {
            // Mesh::Extrude wants the corners counter-clockwise and the outline without dents: turn a clockwise one
            // round, refuse one with a dent (its caps would be wrong).
            double area = 0;
            const std::size_t n = pts.size();
            for (std::size_t i = 0; i < n; ++i) area += pts[i][0] * pts[(i + 1) % n][1] - pts[(i + 1) % n][0] * pts[i][1];
            if (std::fabs(area) < 1e-9) return Bad("The outline has no area.");
            if (area < 0) std::reverse(pts.begin(), pts.end());
            for (std::size_t i = 0; i < n; ++i) {
                const auto& a = pts[i]; const auto& b = pts[(i + 1) % n]; const auto& c = pts[(i + 2) % n];
                if ((b[0] - a[0]) * (c[1] - b[1]) - (b[1] - a[1]) * (c[0] - b[0]) < -1e-9)
                    return Bad("The outline has a dent at point " + std::to_string((i + 1) % n + 1) + ". An outline must bulge outward everywhere (be convex); build a dented shape from two outlines, or push faces out of a box.");
            }
            std::vector<okay::Vec2> outline;
            for (const auto& p : pts) outline.push_back(okay::Vec2{(float)p[0], (float)p[1]});
            m = Mesh::Extrude(outline, depth);
        }
    } else if (kind == "pipe") {
        std::vector<std::vector<double>> pts;
        const float r = in.Size("radius", 0.1);
        const int sides = in.Count("sides", 8, 3, 64);
        const Value* closed = params.Get("closed");
        const Value* straight = params.Get("straight");
        const bool isStraight = straight && straight->IsBool() && straight->boolean;
        if (in.Points(3, 2, pts) && in.why.empty()) {
            std::vector<Vec3> path;
            for (const auto& p : pts) path.push_back(Vec3{(float)p[0], (float)p[1], (float)p[2]});
            const bool loop = closed && closed->IsBool() && closed->boolean;
            m = om::CurvePipe(om::CurveThrough(path, loop, isStraight ? 0.0f : 0.5f), r, sides, isStraight ? 1 : 6, !loop);
        }
    } else return Bad("'kind' is one of box, cylinder, sphere, cone, prism, stairs, lathe, outline, pipe.");
    if (!in.why.empty()) return Bad(in.why);
    if (m.triangles.empty()) return Result::Fail(code::Failed, "Those sizes and points did not make a shape.");
    if (Mesh::WouldExceedBudget(m.TriangleCount())) return Result::Fail(code::Refused, "That shape would have too many triangles.");
    m.name.clear();   // its real sizes are saved, not a named shape rebuilt at the default size
    const Value* pivot = params.Get("pivot");
    if (pivot && pivot->IsString() && pivot->string == "bottom") m.GroundPivot();
    out = std::move(m);
    return Result::Ok(Value::Obj().Set("kind", Value::Str(kind)).Set("summary", Value::Str(om::SummariseMesh(out).Text())));
}

Result TemplateList(const Value& params) {
    gd::RegisterBuiltinTemplates();
    const Value* one = params.Get("template");
    if (one && one->IsString() && !one->string.empty()) {
        const gd::Template* t = gd::Registry::Instance().Find(one->string);
        if (!t) return Result::Fail(code::NotFound, "There is no template '" + one->string + "' (model.template.list with no 'template' lists them).");
        // One template in full. With the tips it can pass the answer's length for the biggest templates: then the tips go.
        for (int pass = 0; pass < 2; ++pass) {
            Value settings = Value::Arr();
            for (const gd::ParamDef& p : t->params) {
                Value s = Value::Obj().Set("id", Value::Str(p.id)).Set("label", Value::Str(p.label)).Set("kind", Value::Str(KindWord(p.kind)));
                if (p.kind == gd::ParamDef::Kind::Choice) {
                    Value words = Value::Arr();
                    for (const std::string& c : p.choices) words.Push(Value::Str(c));
                    const std::size_t def = (std::size_t)(p.def < 0 ? 0 : p.def);
                    s.Set("choices", std::move(words)).Set("default", Value::Str(def < p.choices.size() ? p.choices[def] : ""));
                } else if (p.kind == gd::ParamDef::Kind::Bool) s.Set("default", Value::Boolean(p.def != 0));
                else s.Set("min", R3(p.min)).Set("max", R3(p.max)).Set("default", R3(p.def));
                if (pass == 0 && !p.tip.empty()) s.Set("about", Value::Str(p.tip));
                settings.Push(std::move(s));
            }
            Value parts = Value::Arr();
            for (const gd::SlotDef& slot : t->slots) {
                std::string designs;
                for (const gd::DesignDef& d : slot.designs) designs += (designs.empty() ? "" : ", ") + d.id;
                parts.Push(Value::Obj().Set("id", Value::Str(slot.id)).Set("name", Value::Str(slot.name)).Set("designs", Value::Str(designs)));
            }
            Value starts = Value::Arr();
            for (const gd::StartDesign& st : t->starts) starts.Push(Value::Obj().Set("id", Value::Str(st.id)).Set("name", Value::Str(st.name)));
            Value row = Value::Obj().Set("id", Value::Str(t->id)).Set("name", Value::Str(t->name)).Set("category", Value::Str(t->category))
                .Set("about", Value::Str(t->description)).Set("followsPath", Value::Boolean(t->usesPath))
                .Set("settings", std::move(settings)).Set("parts", std::move(parts)).Set("starts", std::move(starts));
            Value out = Value::Obj().Set("template", std::move(row));
            if (pass == 1) out.Set("note", Value::Str("The settings' descriptions were left out to keep this answer short."));
            if (pass == 1 || okay::json::Write(out).size() <= kAnswerChars) return Result::Ok(std::move(out));
        }
    }
    const Value* cat = params.Get("category");
    const std::string want = cat && cat->IsString() ? okay::str::LowerAscii(cat->string) : std::string();
    Value rows = Value::Arr();
    for (const gd::Template& t : gd::Registry::Instance().All()) {
        if (!want.empty() && okay::str::LowerAscii(t.category) != want) continue;
        rows.Push(Value::Obj().Set("id", Value::Str(t.id)).Set("name", Value::Str(t.name)).Set("category", Value::Str(t.category))
                      .Set("settings", Value::Num((double)t.params.size())).Set("starts", Value::Num((double)t.starts.size())));
    }
    return Result::Ok(Value::Obj().Set("templates", std::move(rows)).Set("words", PropWords())
        .Set("note", Value::Str("Ask again with 'template' for one template's settings, parts and start designs. model.template.make also takes a word (chair, car, tree, house, table lamp ...): its template and start design, or model.build's parts recipe.")));
}

Result TemplateDesign(const Value& params, gd::Recipe& out) {
    const Value* id = params.Get("template");
    if (!id || !id->IsString()) return Bad("Name the template in 'template' (model.template.list lists them).");
    const gd::Template* t = FindTemplate(id->string);
    std::string start, wordTemplate, wordStart, wordParts;
    if (!t && FindPropWord(id->string, wordTemplate, wordStart, wordParts) && !wordTemplate.empty()) {
        t = FindTemplate(wordTemplate);   // a common word ("chair", "car"): its template and start design
        if (!params.Get("start")) start = wordStart;
    }
    if (!t && !wordParts.empty()) return Bad("'" + id->string + "' is made from parts: model.build with recipe \"" + wordParts + "\" (model.template.make does that itself).");
    if (!t) return Result::Fail(code::NotFound, "There is no template '" + id->string + "' (model.template.list lists them and the common words they make).");
    if (const Value* s = params.Get("start")) {
        bool ok = false;
        if (s->IsString()) for (const gd::StartDesign& st : t->starts) if (st.id == s->string) ok = true;
        if (!ok) {
            std::string why = t->name + " has these start designs:";
            for (const gd::StartDesign& st : t->starts) why += " " + st.id;
            return Bad(why + ".");
        }
        start = s->string;
    }
    gd::Recipe r = gd::DefaultRecipe(*t, start);
    std::string why;
    bool hasSeed = false;
    std::uint32_t seed = 0;
    float strength = 0.15f;
    if (!ReadSeed(params, hasSeed, seed, strength, why)) return Bad(why);
    if (hasSeed) r = gd::Randomise(*t, r, seed, strength);   // the variation first, so a setting that is given wins over it
    if (!ChangeDesign(*t, params, r, why)) return Bad(why);
    if (const Value* path = params.Get("path")) {
        if (!t->usesPath) return Bad(t->name + " does not follow a path.");
        if (!path->IsArray() || path->array.size() < 2 || path->array.size() > 64) return Bad("'path' is 2 to 64 points on the ground, each [x, y, z].");
        for (const Value& p : path->array) {
            Vec3 v;
            if (!ReadVec3(&p, v)) return Bad("'path' is 2 to 64 points on the ground, each [x, y, z].");
            r.path.push_back(v);
        }
    }
    out = gd::Normalize(*t, r);
    return Result::Ok();
}

Result TemplateChange(const gd::Recipe& stored, const Value& params, gd::Recipe& out) {
    const gd::Template* t = FindTemplate(stored.templateId);
    if (!t) return Result::Fail(code::NotFound, "The object's template '" + stored.templateId + "' is not one this editor has.");
    gd::Recipe r = stored;
    std::string why;
    bool hasSeed = false;
    std::uint32_t seed = 0;
    float strength = 0.15f;
    if (!ReadSeed(params, hasSeed, seed, strength, why)) return Bad(why);
    if (hasSeed) r = gd::Randomise(*t, r, seed, strength);
    if (!ChangeDesign(*t, params, r, why)) return Bad(why);
    out = gd::Normalize(*t, r);
    return Result::Ok();
}

Result TemplateMesh(const gd::Recipe& design, Mesh& out) {
    std::string err;
    const om::PolyMesh pm = gd::Create(design, &err);
    if (pm.faces.empty()) return Result::Fail(code::Failed, "The model could not be made: " + (err.empty() ? std::string("nothing was generated.") : err));
    if (Mesh::WouldExceedBudget(gd::TriangleCount(pm))) return Result::Fail(code::Refused, "That design would have too many triangles; lower its 'detail'.");
    Mesh m = pm.ToMesh();
    m.name.clear();
    // As the Step by step page shades a guided model: smooth from High detail (people from Medium, unless blocky).
    const bool person = design.templateId == "human" && (int)design.Param("style", 0) != 1;
    if (gd::DetailOf(design) >= (person ? 0.9f : 1.5f)) m.ComputeAutoSmoothNormals(40.0f);   // dup-allow: the two-line shading rule of GuidedPanel.cpp's SetMesh, which is an ImGui file the editor core cannot link
    out = std::move(m);
    return Result::Ok(Value::Obj().Set("template", Value::Str(design.templateId)).Set("faces", Value::Num((double)pm.faces.size()))
                          .Set("vertices", Value::Num((double)out.vertices.size())).Set("triangles", Value::Num(out.TriangleCount()))
                          .Set("summary", Value::Str(om::SummariseMesh(out).Text())));
}

Result TemplateCheck(const gd::Recipe& design) {
    std::string err;
    const std::vector<gd::GeneratedPart> parts = gd::Generate(design, &err);
    if (parts.empty()) return Result::Fail(code::Failed, "The design makes no parts: " + (err.empty() ? std::string("nothing was generated.") : err));
    const gd::ValidationReport rep = gd::Validate(parts, gd::DetailOf(design) < 2.5f);   // (a subdivided, Ultra model's volume is not judged)
    Value problems = Value::Arr();
    for (std::size_t i = 0; i < rep.problems.size() && i < 20; ++i) problems.Push(Value::Str(rep.problems[i]));
    return Result::Ok(Value::Obj().Set("ok", Value::Boolean(rep.Ok())).Set("template", Value::Str(design.templateId))
                          .Set("parts", Value::Num(rep.parts)).Set("groups", Value::Num(rep.components))
                          .Set("openParts", Value::Num(rep.openParts)).Set("insideOutParts", Value::Num(rep.invertedParts))
                          .Set("problems", std::move(problems)));
}

const char* Guide() {
    return "Modeling in OkayEngine, in short.\n"
           "- Directions: +x is right, +y is up, +z is forward. Sizes are in the object's own units (1 unit is 1 metre at scale 1). Angles are degrees.\n"
           "- A face is what a person sees (a square side is one face). The tools take triangle numbers: a flat four-sided face is two of them. "
           "model.faces lists each face with its triangle numbers, centre, facing and area; model.pick finds faces by rule.\n"
           "- A pick rule: {side: \"+y\"} (faces that face up), {facing: [x,y,z], within: degrees}, {boxMin, boxMax}, {slot}, {like: triangle, likeBy: facing|area|slot|plane}, "
           "{partOf: triangle}, {minArea, maxArea}. Parts of a rule narrow each other.\n"
           "- model.ops lists the operations; model.ops {op} gives one operation's settings with unit, lowest, highest and default. Good widths and distances are about a tenth of the model's longest side.\n"
           "- model.apply runs one operation, or 'steps' (up to 64) as ONE undo step: all of them or none. A step takes 'faces' or a 'pick' rule; the rule reads the model as the steps before left it. "
           "Push out and Inset keep the picked numbers valid (they are the moved or inner face). After any other operation the numbers change: read the faces again.\n"
           "- A worked order for a house: model.shape {kind: box, width: 4, height: 3, depth: 5, pivot: bottom}; model.apply steps: "
           "[{op: push_out, pick: {side: \"+y\"}, args: {distance: 1.5, end_scale: 0.05}} (a roof), {op: inset, pick: {side: \"+z\"}, args: {width: 1.2}}, "
           "{op: push_out, pick: {side: \"+z\", maxArea: 2}, args: {distance: -0.2}} (a doorway)]; then model.check.\n"
           "- Check after you change: model.apply answers with a one-line summary and any problems (open edges, faces with no area, inside-out parts, triangle budget). model.check gives the whole report.\n"
           "- Whole things (fences, buildings, vehicles, props, people): model.template.list, then model.template.make with settings and a seed; the same seed gives the same model.\n"
           "- model.save writes a Model File (.okaymesh) into the project so other objects and scenes can use it; model.parts lists them.\n"
           "- An object that is in Shape editing in the editor is not changed by these commands: the person leaves Shape editing first.";
}

} // namespace modelcmd

// ---- The commands ------------------------------------------------------------------------------------------------------

namespace {

/// "X is in Shape editing ..." when the editor is editing this object's shape right now, else "".
std::string ShapeEditingRefusal(GameObject* g) {
    if (!ShapeEditedObject() || !g || ShapeEditedObject()() != g) return {};
    return g->name + " is in Shape editing in the editor right now, so its picked parts and undo steps count on the shape staying as it is. "
                     "Ask the person to leave Shape editing (Tab in the Scene view), then run this again.";
}

/// After a command changed an object's mesh: what the editor's own buttons do next.
void MeshChanged(okay::MeshRenderer* mr, GameObject* g) {
    mr->modifiedMesh.reset();        // the drawn mesh is rebuilt from the edited one
    okay::FitColliders(g, true);     // a collider that follows the model's size (auto-fit) follows it now
}

bool HasAutoFitCollider(GameObject* g) {
    for (auto* col : g->GetComponents<okay::Collider3D>()) if (col && col->autoFit) return true;
    return false;
}

/// A new object for a mesh the commands made, as GameObject > Create makes a shape (the editor's own creator: neutral
/// colour, a fitted box collider, placed on clear ground, selected), then given the mesh, a name, a parent and a place.
Result PlaceMadeObject(Call& c, EditorState& ed, Mesh mesh, const std::string& fallbackName, GameObject** made) {
    GameObject* parent = nullptr;
    if (c.Has("parent")) {
        Error e;
        parent = okay::automation::FindObject(ed.scene(), c.Str("parent"), e);
        if (!parent) return Fail(e);
    }
    GameObject* go = ed.CreateCube(c.Str("name", fallbackName));
    auto* mr = go ? go->GetComponent<okay::MeshRenderer>() : nullptr;
    if (!mr) return Result::Fail(code::Failed, "The object could not be made.");
    mr->mesh = std::move(mesh);
    if (mr->mesh.HasFaceColors()) mr->color = okay::Color{1, 1, 1, 1};   // the faces carry their own colours
    MeshChanged(mr, go);
    if (parent && go->transform && parent->transform) go->transform->SetParent(parent->transform, false);
    if (c.Has("position") && go->transform) { float f[3]; c.Vec("position", f); go->transform->localPosition = Vec3{f[0], f[1], f[2]}; }
    else if (!parent) ed.SettleSpawn(go);   // its real size, not the cube's
    okay::FitColliders(go, true);           // (the collider's place is worked out through the transform it has now)
    ed.Select(go);
    *made = go;
    return Result::Ok();
}

/// Where new Model Files go: the project's Assets folder, else next to the open scene. "" when there is neither.
std::string ModelFolder(const EditorState& ed) {
    namespace fs = std::filesystem;
    if (!ed.projectDir().empty()) return (fs::u8path(ed.projectDir()) / "Assets").generic_u8string();
    if (!ed.path().empty()) return fs::u8path(ed.path()).parent_path().generic_u8string();
    return {};
}

/// Write an object's mesh as its Model File (and its design beside it), both on the command's undo step.
Result WriteModelFiles(Call& c, okay::MeshRenderer* mr, const std::string& path, const gd::Recipe* design) {
    std::string text, err;
    if (!om::MeshAssetText(mr->mesh, text, &err)) return Result::Fail(code::Failed, "The model could not be saved: " + err + ".");
    if (!okay::automation::WriteAssetText(c, path, text, &err)) return Result::Fail(code::Failed, err);
    if (design && !okay::automation::WriteAssetText(c, gd::SidecarPath(path), design->Serialize(), &err)) return Result::Fail(code::Failed, err);
    mr->meshPath = path;
    mr->meshPathHash = om::GeometryHash(mr->mesh);
    return Result::Ok();
}

/// The design an object follows (the file next to its Model File). False with `e` when it follows none.
bool DesignOf(EditorState& ed, GameObject* g, okay::MeshRenderer* mr, gd::Recipe& out, std::string& file, Error& e) {
    file = mr->meshPath.empty() ? std::string() : ProjectFile(ed, mr->meshPath);
    std::error_code ec;
    std::string err;
    if (file.empty() || !std::filesystem::exists(std::filesystem::u8path(gd::SidecarPath(file)), ec)) {
        e = {code::Refused, g->name + " does not follow a template (there is no saved design next to a Model File of its own). model.template.make makes one that does; model.check checks any model.", {}};
        return false;
    }
    if (!gd::LoadRecipe(gd::SidecarPath(file), out, &err)) { e = {code::Failed, "Its saved design could not be read: " + err, {}}; return false; }
    return true;
}

/// model.template.set / randomise: rebuild the object from its changed design, keeping what was done by hand.
Result Redesign(Call& c, EditorState& ed) {
    Error e;
    GameObject* g = nullptr;
    okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
    if (!mr) return Fail(e);
    const std::string busy = ShapeEditingRefusal(g);
    if (!busy.empty()) return Result::Fail(code::Refused, busy);
    gd::Recipe stored, next;
    std::string file;
    if (!DesignOf(ed, g, mr, stored, file, e)) return Fail(e);
    Result r = modelcmd::TemplateChange(stored, c.params(), next);
    if (!r.ok) return r;
    gd::RegenOptions opt;
    const std::string edited = c.Str("edited", "ask");
    opt.all = edited == "keep" ? gd::Decision::Keep : edited == "discard" ? gd::Decision::Discard : gd::Decision::Ask;
    const om::PolyMesh current = om::PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f});
    const gd::RegenResult regen = gd::Regenerate(current, stored, next, opt);
    if (regen.needsDecision) {
        std::string which;
        for (std::size_t i = 0; i < regen.conflicts.size() && i < 8; ++i) which += (which.empty() ? "" : ", ") + regen.conflicts[i].id;
        return Result::Fail(code::Refused, std::to_string(regen.conflicts.size()) + " parts were changed by hand (" + which + "). Say edited: \"keep\" to keep them as they are, or \"discard\" to build them again from the design.");
    }
    if (!regen.ok) return Result::Fail(code::Failed, regen.message);
    Mesh mesh = regen.mesh.ToMesh();
    mesh.name.clear();
    if (mr->mesh.HasNormals()) mesh.ComputeAutoSmoothNormals(40.0f);   // it stays shaded as it was
    mr->mesh = std::move(mesh);
    MeshChanged(mr, g);
    r = WriteModelFiles(c, mr, file, &regen.recipe);
    if (!r.ok) return r;
    return Result::Ok(Value::Obj().Set("message", Value::Str(regen.message)).Set("rebuilt", Value::Num(regen.regenerated)).Set("kept", Value::Num(regen.kept))
                          .Set("discarded", Value::Num(regen.discarded)).Set("summary", Value::Str(om::SummariseMesh(mr->mesh).Text())));
}

} // namespace

void AddModelingCommands(Registry& registry) {
    // A name the table refuses (taken, or malformed) must not vanish silently: it is logged, and counted for the test.
    struct Adder {
        Registry& table;
        void Add(okay::automation::Command c) {
            const std::string name = c.name;
            if (table.Add(std::move(c))) return;
            ++ModelingCommandsRefused();
            okay::Log::Error("Automation: the modeling command '", name, "' was not added (its name is taken or malformed).");
        }
    } r{registry};
    r.Add(EditorCommand("model.guide", "How modeling works here, in a few lines: directions, units, faces and triangle numbers, pick rules, a worked order of steps. Read it once before modeling.",
              {}, "{text}", 0, [](Call&, EditorState&) { return Result::Ok(Value::Obj().Set("text", Value::Str(modelcmd::Guide()))); }));

    r.Add(EditorCommand("model.ops", "The modeling operations model.apply runs (the engine's one table, the same one the Modeling window uses): a short list, or with 'op' one operation's settings with unit, lowest, highest and default.",
              {Arg("op", ParamType::String, "One operation's id, for its settings in full.")},
              "{ops: [{id, label, needs, settings, row, sameAs, dropsSurfaceData}], note} or {op: {id, label, about, needs, alsoUses, needsOther, dropsSurfaceData, keepsFaceNumbers, settings: [{id, label, unit, min, max, default, choices, about}], sameAs}}",
              0, [](Call& c, EditorState&) { return modelcmd::Ops(c.params()); }, {code::NotFound}));

    r.Add(EditorCommand("model.apply", "Change an object's model with real numbers: one operation, or a list of steps, as ONE undo step (all of the steps or none). Faces are given as triangle numbers or by a pick rule. Afterwards an auto-fitted collider is refitted, and the answer carries a one-line summary and any problems found. model.ops lists the operations; older ids such as push.out and shape.subdivide still work.",
              {kObject, Arg("op", ParamType::String, "The operation's id (model.ops). Leave out when 'steps' is given."),
               Arg("args", ParamType::Object, "The operation's settings by id, such as {\"distance\": 1.5, \"direction\": \"+y\"}. A setting left out takes its default."),
               Arg("faces", ParamType::Array, "Triangle numbers (model.faces and model.pick give them; a flat four-sided face is two)."),
               Arg("edges", ParamType::Array, "Edges as pairs of corner numbers: [[0,1],[2,3]]."),
               Arg("corners", ParamType::Array, "Corner (vertex) numbers."),
               Arg("pick", ParamType::Object, "A rule instead of 'faces': {side: \"+y\"}, {facing: [x,y,z], within: degrees}, {boxMin, boxMax, wholeInBox}, {slot}, {like: triangle, likeBy: facing|area|slot|plane, tolerance}, {partOf: triangle}, {minArea, maxArea}."),
               Arg("other", ParamType::String, "The second model's object, for an operation that needs one (boolean). It is used where it stands in the scene."),
               Arg("steps", ParamType::Array, "Up to 64 steps, each {op, args, faces | edges | corners | pick, other}. A step's pick rule reads the model as the steps before left it."),
               Arg("strength", ParamType::Number, "Older ids only (smooth, squash, round.it, round.corners): 0.1 to 1."),
               Arg("color", ParamType::Object, "Older ids only (paint.all, paint.faces): {r,g,b}. New: op face_colour with args red, green, blue."),
               ArgDefault("check", ParamType::Boolean, "Also run the health check and list its problems.", Value::Boolean(true))},
              "{op, changed, message, newTriangles, steps: [{op, changed, message, newTriangles}], summary, problems: [{code, count, message, sampleTriangles}], mesh: {vertices, triangles, openEdges}, colliderRefitted}",
              flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  const std::string busy = ShapeEditingRefusal(g);
                  if (!busy.empty()) return Result::Fail(code::Refused, busy);
                  // A second model is read where it stands: its corners are carried into this object's own space.
                  std::vector<std::unique_ptr<Mesh>> seconds;
                  auto other = [&](const std::string& name, std::string& why) -> const Mesh* {
                      Error oe;
                      GameObject* og = okay::automation::FindObject(ed.scene(), name, oe);
                      auto* omr = og ? og->GetComponent<okay::MeshRenderer>() : nullptr;
                      if (!omr) { why = og ? og->name + " has no Mesh Renderer." : oe.message; return nullptr; }
                      auto copy = std::make_unique<Mesh>(omr->mesh);
                      if (og->transform && g->transform)
                          for (Vec3& v : copy->vertices) v = g->transform->InverseTransformPoint(og->transform->TransformPoint(v));
                      seconds.push_back(std::move(copy));
                      return seconds.back().get();
                  };
                  Result res = modelcmd::Apply(mr->mesh, c.params(), other);
                  if (!res.ok) return res;
                  MeshChanged(mr, g);
                  res.data.Set("colliderRefitted", Value::Boolean(HasAutoFitCollider(g)));
                  return res;
              }, {code::NotFound, code::Failed, code::InvalidParams, code::Refused}));

    r.Add(EditorCommand("model.info", "An object's model in short: counts, open edges, bounds and size, where its pivot sits, faces by kind, area and volume, slots and colours in use.", {kObject},
              "{vertices, triangles, openEdges, name, boundsMin, boundsMax, faceColors, text, faces, threeSided, fourSided, manySided, size, pivotFromCentre, pivotFromBottom, area, volume, hasSlots, hasVertexColours, hasPictureWrap, slots: [{slot, colour, faces}]}",
              0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  return Result::Ok(modelcmd::Info(mr->mesh));
              }, {code::NotFound}));

    r.Add(EditorCommand("model.faces", "The faces of an object's model as a person sees them (a square side is one face), a page at a time: each with its triangle numbers (what model.apply takes), centre, facing, area, slot and colour. Sizes are in the model's own units.",
              {kObject, ArgDefault("first", ParamType::Integer, "The first face to list.", Value::Num(0)),
               ArgDefault("max", ParamType::Integer, "How many faces at most (a page also stops when the answer would get too long).", Value::Num(50))},
              "{totalFaces, first, count, next (ask again with first = next; absent on the last page), faces: [{face, triangles, corners, centre [x,y,z], facing [x,y,z], area, slot, colour}]}",
              0, [](Call& c, EditorState& ed) {
                  Error e;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e);
                  if (!mr) return Fail(e);
                  return modelcmd::Faces(mr->mesh, c.params());
              }, {code::NotFound, code::InvalidParams, code::Refused}));

    r.Add(EditorCommand("model.pick", "Find faces of an object's model by rule and get their triangle numbers: facing a side or a direction, inside a box, in a slot, like another face, the separate part a face belongs to, or by area. Nothing is changed; model.apply takes the same rule in 'pick'.",
              {kObject, Arg("rule", ParamType::Object, "{side: \"+y\"} (+y is up), {facing: [x,y,z], within: degrees}, {boxMin: [x,y,z], boxMax: [x,y,z], wholeInBox}, {slot}, {like: triangle, likeBy: facing|area|slot|plane, tolerance}, {partOf: triangle}, {minArea, maxArea}; parts narrow each other.", true)},
              "{faceCount, triangleCount, triangles, truncated}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e);
                  if (!mr) return Fail(e);
                  return modelcmd::Pick(mr->mesh, c.params());
              }, {code::NotFound, code::InvalidParams}));

    r.Add(EditorCommand("model.check", "A health report for an object's model in plain words: damaged numbers, open edges, edges shared by more than two faces, faces with no area, inside-out parts, loose parts, doubled corners and the triangle budget, each with a count and sample triangles.",
              {kObject, Arg("limits", ParamType::Object, "What counts as a failure: {maxTriangles, allowOpenEdges (true for a model meant to be open, such as a flat plane), maxLooseParts (0 = any number), maxDuplicateCorners (-1 = not judged)}.")},
              "{ok, text, vertices, triangles, faces, size, volume, checks: [{code, count, passed, message, sampleTriangles}]}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e);
                  if (!mr) return Fail(e);
                  return modelcmd::Check(mr->mesh, c.params());
              }, {code::NotFound, code::InvalidParams}));

    r.Add(EditorCommand("model.shape", "Make a new object from a shape with real sizes (in units; +y is up): a box, cylinder, sphere, cone, prism, stairs, a lathe profile turned around the middle, an outline pushed into depth, or a pipe along points. It gets a fitted collider and is selected.",
              {ArgChoice("kind", {"box", "cylinder", "sphere", "cone", "prism", "stairs", "lathe", "outline", "pipe"}, "The shape.", "box"),
               Arg("width", ParamType::Number, "box, stairs: the size along x. Default 1."),
               Arg("height", ParamType::Number, "box, cylinder, cone, prism, stairs: the size along y (up). Default 1."),
               Arg("depth", ParamType::Number, "box, stairs: the size along z; outline: how far it is pushed. Default 1."),
               Arg("radius", ParamType::Number, "cylinder, sphere, cone, prism: default 0.5. pipe: its thickness, default 0.1."),
               Arg("sides", ParamType::Integer, "How many sides around (cylinder 12, sphere 12, cone 16, prism 6, lathe 16, pipe 8). Fewer is more low-poly."),
               Arg("rings", ParamType::Integer, "sphere: bands from top to bottom, 2 to 64. Default 8."),
               Arg("steps", ParamType::Integer, "stairs: how many steps, 1 to 200. Default 5."),
               Arg("points", ParamType::Array, "lathe: [[distance from the middle, height], ...] from bottom to top. outline: [[x, y], ...] around the shape, no dents. pipe: [[x, y, z], ...] along it."),
               Arg("closed", ParamType::Boolean, "pipe: join the end back to the start."),
               Arg("straight", ParamType::Boolean, "pipe: straight runs between the points instead of a smooth curve."),
               ArgChoice("pivot", {"centre", "bottom"}, "Where the object's own 0,0,0 sits: the shape's own (the middle for most) or the middle of its bottom, so it stands on its position.", "centre"),
               Arg("name", ParamType::String, "The object's name (default: the kind)."),
               Arg("parent", ParamType::String, "Put it under this object."),
               Arg("position", ParamType::Vec3, "Its local position (default: on clear ground near the view).")},
              "{id, name, path, components, kind, summary}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Mesh mesh;
                  Result made = modelcmd::Shape(c.params(), mesh);
                  if (!made.ok) return made;
                  GameObject* go = nullptr;
                  std::string name = c.Str("kind", "box");
                  if (!name.empty()) name[0] = (char)std::toupper((unsigned char)name[0]);
                  const Result placed = PlaceMadeObject(c, ed, std::move(mesh), name, &go);
                  if (!placed.ok) return placed;
                  Value out = okay::automation::ObjectSummary(*go);
                  out.Set("kind", Value::Str(c.Str("kind", "box"))).Set("summary", *made.data.Get("summary"));
                  return Result::Ok(std::move(out));
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.template.list", "The guided templates that make whole models from a few settings (fences, buildings, vehicles, props, people ...): a short list, or with 'template' one template's settings, parts with their designs, and start designs.",
              {Arg("template", ParamType::String, "One template's id, for its settings in full."), Arg("category", ParamType::String, "Only this category (Architecture, Vehicles, Characters, Environment, Props).")},
              "{templates: [{id, name, category, settings, starts}], note} or {template: {id, name, category, about, followsPath, settings: [{id, label, kind, min, max, default, choices, about}], parts: [{id, name, designs}], starts: [{id, name}]}}",
              0, [](Call& c, EditorState&) { return modelcmd::TemplateList(c.params()); }, {code::NotFound}));

    r.Add(EditorCommand("model.template.make", "Make a new object from a guided template: a start design, your settings, and a seed for a repeatable variation (the same seed gives the same model). In a project its Model File and design are saved in Assets, so model.template.set can change it later.",
              {Arg("template", ParamType::String, "The template's id (model.template.list).", true),
               Arg("start", ParamType::String, "A start design's id (default: the template's first)."),
               Arg("values", ParamType::Object, "Settings by id, such as {\"height\": 2, \"detail\": 1}. A choice takes its word."),
               Arg("designs", ParamType::Object, "A design per part, such as {\"post\": \"round\"}."),
               Arg("seed", ParamType::Integer, "Vary the design in a repeatable way. Settings you give are kept."),
               Arg("strength", ParamType::Number, "How far the variation moves each setting, 0 to 1. Default 0.15."),
               Arg("path", ParamType::Array, "For a template that follows a path (a fence, a wall): points on the ground, [[x,y,z], ...]."),
               Arg("name", ParamType::String, "The object's name (default: the template's)."),
               Arg("parent", ParamType::String, "Put it under this object."),
               Arg("position", ParamType::Vec3, "Its local position (default: on clear ground near the view).")},
              "{id, name, path, components, template, faces, vertices, triangles, summary, file, followsTemplate} (a word made from parts: model.build's answer)", flag::Undoable, [](Call& c, EditorState& ed) {
                  std::string wt, ws, wp;
                  if (!FindTemplate(c.Str("template")) && modelcmd::FindPropWord(c.Str("template"), wt, ws, wp) && wt.empty()) {
                      // A word with no template ("table lamp"): model.build makes it from its parts recipe.
                      Value p = Value::Obj().Set("recipe", Value::Str(wp));
                      for (const char* k : {"name", "parent", "position"}) if (const Value* v = c.Get(k)) p.Set(k, *v);
                      return okay::automation::Commands().Run(c.host(), "model.build", p);
                  }
                  gd::Recipe design;
                  Result r = modelcmd::TemplateDesign(c.params(), design);
                  if (!r.ok) return r;
                  Mesh mesh;
                  Result made = modelcmd::TemplateMesh(design, mesh);
                  if (!made.ok) return made;
                  const gd::Template* t = FindTemplate(design.templateId);
                  GameObject* go = nullptr;
                  std::string shown = t ? t->name : design.templateId;
                  if (!FindTemplate(c.Str("template")) && !c.Str("template").empty()) {   // a word: the object is called by it ("Chair")
                      shown = c.Str("template");
                      for (char& ch : shown) if (ch == '_') ch = ' ';
                      shown[0] = (char)std::toupper((unsigned char)shown[0]);
                  }
                  const Result placed = PlaceMadeObject(c, ed, std::move(mesh), shown, &go);
                  if (!placed.ok) return placed;
                  Value out = okay::automation::ObjectSummary(*go);
                  for (const auto& kv : made.data.object) out.Set(kv.first, kv.second);
                  const std::string folder = ModelFolder(ed);
                  if (folder.empty()) {
                      out.Set("followsTemplate", Value::Boolean(false))
                          .Set("note", Value::Str("No project or saved scene is open, so the design was not saved with the object: it is an ordinary model, and model.template.set cannot change it."));
                  } else {
                      const std::string file = om::NextFreeExportPath(std::filesystem::u8path(folder), go->name, ".okaymesh");
                      const Result saved = WriteModelFiles(c, go->GetComponent<okay::MeshRenderer>(), file, &design);
                      if (!saved.ok) return saved;
                      out.Set("followsTemplate", Value::Boolean(true)).Set("file", Value::Str(file));
                  }
                  return Result::Ok(std::move(out));
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.template.set", "Change settings or part designs of an object made from a guided template and rebuild it, keeping what was added by hand. Parts changed by hand need a choice: keep them or build them again.",
              {kObject, Arg("setting", ParamType::String, "One setting's id."), Arg("value", ParamType::Any, "What to set it to (a number, yes/no, or a choice's word)."),
               Arg("values", ParamType::Object, "Several settings at once, by id."), Arg("designs", ParamType::Object, "A design per part."),
               ArgChoice("edited", {"ask", "keep", "discard"}, "What to do with parts that were changed by hand: ask refuses and lists them.", "ask")},
              "{message, rebuilt, kept, discarded, summary}", flag::Undoable, [](Call& c, EditorState& ed) {
                  if (!c.Has("setting") && !c.Has("values") && !c.Has("designs")) return Bad("Give a 'setting' with its 'value', or 'values', or 'designs'.");
                  return Redesign(c, ed);
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.template.randomise", "Vary an object made from a guided template in a repeatable way: every setting moves a little, some parts get another design. The same seed gives the same result.",
              {kObject, Arg("seed", ParamType::Integer, "The variation's number.", true), Arg("strength", ParamType::Number, "How far each setting moves, 0 to 1. Default 0.15."),
               ArgChoice("edited", {"ask", "keep", "discard"}, "What to do with parts that were changed by hand: ask refuses and lists them.", "ask")},
              "{message, rebuilt, kept, discarded, summary}", flag::Undoable, [](Call& c, EditorState& ed) { return Redesign(c, ed); },
              {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.template.check", "Check a guided design part by part (closed, faces pointing out, real numbers, how many groups of parts touch): the design an object follows, or a design described as for model.template.make before anything is made.",
              {Arg("object", ParamType::String, "An object made from a template."), Arg("template", ParamType::String, "Or: a template's id ..."),
               Arg("start", ParamType::String, "... with a start design,"), Arg("values", ParamType::Object, "settings,"), Arg("designs", ParamType::Object, "part designs,"),
               Arg("seed", ParamType::Integer, "a seed"), Arg("strength", ParamType::Number, "and its strength.")},
              "{ok, template, parts, groups, openParts, insideOutParts, problems}", 0, [](Call& c, EditorState& ed) {
                  gd::Recipe design;
                  if (c.Has("object")) {
                      Error e;
                      GameObject* g = nullptr;
                      okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                      if (!mr) return Fail(e);
                      std::string file;
                      if (!DesignOf(ed, g, mr, design, file, e)) return Fail(e);
                  } else {
                      const Result r = modelcmd::TemplateDesign(c.params(), design);
                      if (!r.ok) return r;
                  }
                  return modelcmd::TemplateCheck(design);
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.save", "Save an object's model as a Model File (.okaymesh) in the project's Assets and make the object use it, so other objects and scenes can share the model. An object that already uses a Model File is written back to it.",
              {kObject, Arg("name", ParamType::String, "The file's name without the ending (default: the object's name). Giving one always makes a new file.")},
              "{file, faces, vertices}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  std::string file;
                  if (!c.Has("name") && om::IsOkayMeshPath(mr->meshPath)) file = ProjectFile(ed, mr->meshPath);
                  else {
                      const std::string folder = ModelFolder(ed);
                      if (folder.empty()) return Result::Fail(code::Unavailable, "No project or saved scene is open, so there is nowhere to save a Model File.");
                      file = om::NextFreeExportPath(std::filesystem::u8path(folder), c.Str("name", g->name), ".okaymesh");
                  }
                  const Result saved = WriteModelFiles(c, mr, file, nullptr);
                  if (!saved.ok) return saved;
                  return Result::Ok(Value::Obj().Set("file", Value::Str(file)).Set("vertices", Value::Num((double)mr->mesh.vertices.size()))
                                        .Set("faces", Value::Num(om::SummariseMesh(mr->mesh).faces)));
              }, {code::NotFound, code::Failed, code::Unavailable}));

    r.Add(EditorCommand("model.parts", "The Model Files (.okaymesh) saved in the project's Assets, to reuse a model: name, folder, and its counts.",
              {Arg("filter", ParamType::String, "Only names or folders that contain this."), ArgDefault("max", ParamType::Integer, "How many at most (1 to 100).", Value::Num(50))},
              "{total, parts: [{name, folder, file, vertices, faces}]}", 0, [](Call& c, EditorState& ed) {
                  const std::string folder = ModelFolder(ed);
                  Value parts = Value::Arr();
                  std::size_t total = 0;
                  if (!folder.empty()) {
                      const std::vector<om::MeshAssetInfo> all = om::FilterMeshAssets(om::ListMeshAssets(folder), c.Str("filter", ""));
                      total = all.size();
                      const long long most = std::max(1LL, std::min(100LL, c.Int("max", 50)));
                      for (std::size_t i = 0; i < all.size() && (long long)i < most; ++i)
                          parts.Push(Value::Obj().Set("name", Value::Str(all[i].name)).Set("folder", Value::Str(all[i].folder)).Set("file", Value::Str(all[i].path))
                                         .Set("vertices", Value::Num(all[i].vertices)).Set("faces", Value::Num(all[i].faces)));
                  }
                  return Result::Ok(Value::Obj().Set("total", Value::Num((double)total)).Set("parts", std::move(parts)));
              }));
    AddModelBuildCommands(registry);
}

} // namespace oked::automation
