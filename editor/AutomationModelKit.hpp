#pragma once
// AutomationModelKit.hpp: what the files of the modeling commands (model.*) share: reading JSON, answers, the step reader,
// the shape reader, the template helpers, and the editor-side helpers (find an editable model, place a made object,
// write Model Files). The commands are one table (the Registry); they are kept in one file per area so the areas can be
// worked on apart:
//   AutomationModeling.cpp          the core: guide, ops, apply, faces, pick, shape, template.*, save, parts, separate
//   AutomationModelInspect.cpp      reading a model back and judging it: info, check, repair, views, compare
//   AutomationModelMaterial.cpp     how it looks: material, bake, detail_image
//   AutomationModelOrganic.cpp      sculpt strokes and rigging: sculpt, rig
//   AutomationModelGameReady.cpp    the game copy: to_game_ready, lod, collision
//   AutomationModelBuild.cpp        model.build, model.measure and the sculpt recipes
//   AutomationModelRecipe.cpp       recipes as data, parts and features: model.recipe.*, model.part.*, model.feature.*
//   AutomationModelModifiers.cpp    the modifier stack: model.modifier.*
//   AutomationModelCurves.cpp       curves and surfaces from them, constraints: model.curve.*, model.constrain, model.shape's
//                                   loft / sweep / revolve / patch / skin
//   AutomationModelGeometry.cpp     exact booleans and volumes: model.cut, model.join, model.blob
// These helpers were the top of AutomationModeling.cpp; they are unchanged. Internal to those files.
// Written on those APIs; the only logic here is reading JSON and writing JSON. Our own code and names.
#include "AutomationEditor.hpp"

#include "ModelingEasyOps.hpp"
#include "okay/Core/SafeCast.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Modeling/Bake.hpp"
#include "okay/Modeling/Curve.hpp"
#include "okay/Modeling/GuidedRig.hpp"
#include "okay/Modeling/MeshAsset.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/MeshExport.hpp"
#include "okay/Modeling/MeshLibrary.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/Sculpt.hpp"
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Physics/ColliderFit.hpp"
#include "okay/Render/ProcTexture.hpp"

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

namespace modelkit {


/// A JSON number as an int: a huge one is held at the end of the int range, never an undefined cast.
inline int HeldInt(double v) {
    const long long n = okay::SafeInt64(v);
    const long long lo = std::numeric_limits<int>::min(), hi = std::numeric_limits<int>::max();
    return (int)(n < lo ? lo : (n > hi ? hi : n));
}


inline const okay::automation::Param kObject = Arg("object", ParamType::String, "The object: its id (GUID), a path such as Parent/Child, or a unique name.", true);

// ---- Reading JSON ------------------------------------------------------------------------------------------------------

inline Result Bad(const std::string& message) { return Result::Fail(code::InvalidParams, message); }

/// A number rounded for an answer (three decimals are plenty to choose a face by, and keep the answer short).
inline Value R3(double v) { return Value::Num(std::isfinite(v) ? std::round(v * 1000.0) / 1000.0 : 0.0); }
inline Value V3(const Vec3& v) { return Value::Arr().Push(R3(v.x)).Push(R3(v.y)).Push(R3(v.z)); }

inline bool FiniteNumber(const Value* v, double& out) {
    if (!v || !v->IsNumber() || !std::isfinite(v->number)) return false;
    out = v->number;
    return true;
}

/// {x,y,z} or [x,y,z], every part a real number.
inline bool ReadVec3(const Value* v, Vec3& out) {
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
inline bool ReadInts(const Value* v, const char* what, std::vector<int>& out, std::string& why) {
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
inline bool ReadEdges(const Value* v, std::vector<std::pair<int, int>>& out, std::string& why) {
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
inline bool OnlyKeys(const Value& o, std::initializer_list<const char*> known, const char* where, std::string& why) {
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

/// A pick rule: {side, facing, within, boxMin, boxMax, wholeInBox, slot, like, likeBy, tolerance, partOf, minArea, maxArea, part}.
inline bool ReadRule(const Value& o, om::FaceRule& rule, std::string& why) {
    if (!o.IsObject()) { why = "A pick rule is an object, such as {\"side\": \"+y\"}."; return false; }
    if (!OnlyKeys(o, {"side", "facing", "within", "boxMin", "boxMax", "wholeInBox", "slot", "like", "likeBy", "tolerance", "partOf", "minArea", "maxArea", "part"}, "A pick rule", why)) return false;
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
    if (const Value* v = o.Get("part")) {
        if (!v->IsString() || v->string.empty()) { why = "'part' is a part's name, such as \"seat\" or \"leg/2\" (model.part.list lists them)."; return false; }
        rule.part = v->string;
    }
    return true;
}

/// Whole numbers as a JSON list, at most `max` of them.
inline Value IntsJson(const std::vector<int>& v, std::size_t max) {
    Value a = Value::Arr();
    for (std::size_t i = 0; i < v.size() && i < max; ++i) a.Push(Value::Num(v[i]));
    return a;
}

inline std::string Hex(const okay::Color& c) {
    auto b = [](float v) { return (int)std::lround((v != v ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v))) * 255.0f); };
    static const char* kDigits = "0123456789abcdef";
    std::string s = "#";
    for (int v : {b(c.r), b(c.g), b(c.b)}) { s += kDigits[v >> 4]; s += kDigits[v & 15]; }
    return s;
}

inline Value ProblemsJson(const om::MeshCheckReport& rep, bool all) {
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

inline const std::initializer_list<const char*> kStepKeys = {"op", "args", "faces", "edges", "corners", "pick", "other", "strength", "color"};

inline bool ReadStep(const Value& s, StepIn& out, std::string& why) {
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

inline const gd::Template* FindTemplate(const std::string& id) {
    gd::RegisterBuiltinTemplates();
    return gd::Registry::Instance().Find(id);
}

inline const char* KindWord(gd::ParamDef::Kind k) {
    return k == gd::ParamDef::Kind::Float ? "number" : k == gd::ParamDef::Kind::Int ? "whole number" : k == gd::ParamDef::Kind::Bool ? "yes/no" : "choice";
}

/// Lay "setting"/"value", "values" {setting: value} and "designs" {part: design} over a design. Every value is checked
/// against the template (Normalize would quietly hold a value inside its range; a caller is told instead).
inline bool ChangeDesign(const gd::Template& t, const Value& params, gd::Recipe& r, std::string& why) {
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
inline bool ReadSeed(const Value& params, bool& has, std::uint32_t& seed, float& strength, std::string& why) {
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


// ---- The editor side ----


/// "X is in Shape editing ..." when the editor is editing this object's shape right now, else "".
inline std::string ShapeEditingRefusal(GameObject* g) {
    if (!ShapeEditedObject() || !g || ShapeEditedObject()() != g) return {};
    return g->name + " is in Shape editing in the editor right now, so its picked parts and undo steps count on the shape staying as it is. "
                     "Ask the person to leave Shape editing (Tab in the Scene view), then run this again.";
}

/// After a command changed an object's mesh: what the editor's own buttons do next.
inline void MeshChanged(okay::MeshRenderer* mr, GameObject* g) {
    mr->modifiedMesh.reset();        // the drawn mesh is rebuilt from the edited one
    okay::FitColliders(g, true);     // a collider that follows the model's size (auto-fit) follows it now
}

inline bool HasAutoFitCollider(GameObject* g) {
    for (auto* col : g->GetComponents<okay::Collider3D>()) if (col && col->autoFit) return true;
    return false;
}

/// The object a changing command works on and its Mesh Renderer, or null with `refused` set: not found, no Mesh
/// Renderer, or in Shape editing in the editor right now.
inline okay::MeshRenderer* EditableMesh(Call& c, EditorState& ed, GameObject*& g, Result& refused) {
    Error e;
    g = nullptr;
    okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
    if (!mr) { refused = Fail(e); return nullptr; }
    const std::string busy = ShapeEditingRefusal(g);
    if (!busy.empty()) { refused = Result::Fail(code::Refused, busy); return nullptr; }
    return mr;
}

/// A copy of another object's model where it stands, carried into `into`'s own space (the second model of a boolean,
/// the detailed model of a bake). Null with `why` set when there is no such object or it has no Mesh Renderer.
inline std::unique_ptr<Mesh> MeshWhereItStands(EditorState& ed, const std::string& name, GameObject* into, std::string& why) {
    Error oe;
    GameObject* og = okay::automation::FindObject(ed.scene(), name, oe);
    auto* omr = og ? og->GetComponent<okay::MeshRenderer>() : nullptr;
    if (!omr) { why = og ? og->name + " has no Mesh Renderer." : oe.message; return nullptr; }
    auto copy = std::make_unique<Mesh>(omr->mesh);
    if (og->transform && into && into->transform)
        for (Vec3& v : copy->vertices) v = into->transform->InverseTransformPoint(og->transform->TransformPoint(v));
    return copy;
}

/// A new object for a mesh the commands made, as GameObject > Create makes a shape (the editor's own creator: neutral
/// colour, a fitted box collider, placed on clear ground, selected), then given the mesh, a name, a parent and a place.
inline Result PlaceMadeObject(Call& c, EditorState& ed, Mesh mesh, const std::string& fallbackName, GameObject** made) {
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
inline std::string ModelFolder(const EditorState& ed) {
    namespace fs = std::filesystem;
    if (!ed.projectDir().empty()) return (fs::u8path(ed.projectDir()) / "Assets").generic_u8string();
    if (!ed.path().empty()) return fs::u8path(ed.path()).parent_path().generic_u8string();
    return {};
}

/// Write an object's mesh as its Model File (and its design beside it), both on the command's undo step.
inline Result WriteModelFiles(Call& c, okay::MeshRenderer* mr, const std::string& path, const gd::Recipe* design) {
    std::string text, err;
    if (!om::MeshAssetText(mr->mesh, text, &err)) return Result::Fail(code::Failed, "The model could not be saved: " + err + ".");
    if (!okay::automation::WriteAssetText(c, path, text, &err)) return Result::Fail(code::Failed, err);
    if (design && !okay::automation::WriteAssetText(c, gd::SidecarPath(path), design->Serialize(), &err)) return Result::Fail(code::Failed, err);
    mr->meshPath = path;
    mr->meshPathHash = om::GeometryHash(mr->mesh);
    return Result::Ok();
}

/// The design an object follows (the file next to its Model File). False with `e` when it follows none.
inline bool DesignOf(EditorState& ed, GameObject* g, okay::MeshRenderer* mr, gd::Recipe& out, std::string& file, Error& e) {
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
inline Result Redesign(Call& c, EditorState& ed) {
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


/// The box (lowest and highest corner) of each separate part of `m` (om::LooseParts): model.collision's per-part boxes
/// and model.fix's measure of them.
inline std::vector<std::pair<Vec3, Vec3>> LoosePartBoxes(const Mesh& m) {
    std::vector<std::pair<Vec3, Vec3>> out;
    for (const std::vector<int>& part : om::LooseParts(m)) {
        Vec3 a{1e30f, 1e30f, 1e30f}, b{-1e30f, -1e30f, -1e30f};
        for (int t : part)
            for (int k = 0; k < 3; ++k) { const Vec3 p = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]]; a = Vec3::Min(a, p); b = Vec3::Max(b, p); }
        out.push_back({a, b});
    }
    return out;
}

/// A model.* answer in short (the `brief` option every modeling command takes, for AI callers that pay per word):
/// numbers, true/false and short text stay; a list becomes its length (a list of problems becomes its first three codes
/// or texts); an object keeps its own short fields one level down. Our own rule, nothing dropped silently: `brief` says
/// what was shortened.
inline Value BriefAnswer(const Value& data) {
    if (!data.IsObject()) return data;
    Value out = Value::Obj();
    std::string cut;
    for (const auto& kv : data.object) {
        const std::string& k = kv.first;
        const Value& v = kv.second;
        if (v.IsNumber() || v.IsBool() || v.IsNull()) out.Set(k, v);
        else if (v.IsString()) { if (v.string.size() <= 160) out.Set(k, v); else { out.Set(k, Value::Str(v.string.substr(0, 157) + "...")); } }
        else if (v.IsArray()) {
            const bool problems = k == "problems" || k == "left" || k == "notDone";
            if (problems && !v.array.empty()) {
                Value few = Value::Arr();
                for (std::size_t i = 0; i < v.array.size() && i < 3; ++i) {
                    const Value& p = v.array[i];
                    const Value* code = p.IsObject() ? p.Get("code") : nullptr;
                    few.Push(code ? *code : p.IsString() ? Value::Str(p.string.substr(0, 120)) : p);
                }
                out.Set(k, std::move(few));
                if (v.array.size() > 3) out.Set(k + "More", Value::Num((double)v.array.size() - 3));
            } else if (v.array.size() <= 3 && std::all_of(v.array.begin(), v.array.end(), [](const Value& x) { return x.IsNumber(); })) out.Set(k, v);   // a point or a size
            else { out.Set(k + "Count", Value::Num((double)v.array.size())); cut += (cut.empty() ? "" : ", ") + k; }
        } else if (v.IsObject()) {
            Value inner = Value::Obj();
            for (const auto& ikv : v.object)
                if (ikv.second.IsNumber() || ikv.second.IsBool() || (ikv.second.IsString() && ikv.second.string.size() <= 80)) inner.Set(ikv.first, ikv.second);
            const bool whole = inner.object.size() == v.object.size();
            if (!inner.object.empty()) out.Set(k, std::move(inner));
            if (!whole) cut += (cut.empty() ? "" : ", ") + k;
        }
    }
    if (!cut.empty()) out.Set("brief", Value::Str("shortened: " + cut + " (ask again without brief for them)"));
    return out;
}

/// Adds a modeling command to the table. A name the table refuses (taken, or malformed) must not vanish silently: it is
/// logged, and counted for the test (ModelingCommandsRefused). Every model.* command also takes `brief` (BriefAnswer).
struct ModelCommandAdder {
    Registry& table;
    void Add(okay::automation::Command c) {
        bool hasBrief = false;
        for (const auto& p : c.params) hasBrief |= p.name == "brief";
        if (!hasBrief && c.name.rfind("model.", 0) == 0) {
            c.params.push_back(ArgDefault("brief", ParamType::Boolean, "Answer in short: numbers, short text and counts instead of lists.", Value::Boolean(false)));
            okay::automation::Handler inner = std::move(c.handler);
            c.handler = [inner](Call& call) {
                Result r = inner(call);
                if (r.ok && call.Bool("brief", false)) r.data = BriefAnswer(r.data);
                return r;
            };
        }
        const std::string name = c.name;
        if (table.Add(std::move(c))) return;
        ++ModelingCommandsRefused();
        okay::Log::Error("Automation: the modeling command '", name, "' was not added (its name is taken or malformed).");
    }
};

// The commands of each area (added by AddModelingCommands).
void AddModelInspectCommands(ModelCommandAdder& r);     ///< AutomationModelInspect.cpp
void AddModelMaterialCommands(ModelCommandAdder& r);    ///< AutomationModelMaterial.cpp
void AddModelOrganicCommands(ModelCommandAdder& r);     ///< AutomationModelOrganic.cpp
void AddModelGameReadyCommands(ModelCommandAdder& r);   ///< AutomationModelGameReady.cpp
void AddModelRecipeCommands(ModelCommandAdder& r);      ///< AutomationModelRecipe.cpp (model.recipe.*, model.part.*, model.feature.*)
void AddModelModifierCommands(ModelCommandAdder& r);    ///< AutomationModelModifiers.cpp (model.modifier.*)
void AddModelCurveCommands(ModelCommandAdder& r);       ///< AutomationModelCurves.cpp (model.curve.*, model.constrain)
/// The curve objects of the open scene by name, for model.shape's loft, sweep and patch (AutomationModelCurves.cpp).
modelcmd::CurveLookup SceneCurves(EditorState& ed);
void AddModelGeometryCommands(ModelCommandAdder& r);    ///< AutomationModelGeometry.cpp

} // namespace modelkit

using namespace modelkit;

} // namespace oked::automation
