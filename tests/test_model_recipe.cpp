// Modeling recipes as data (okay/Modeling/Recipe.hpp, editor/AutomationModelRecipe.cpp; tracker rows M-32, M-33, M-34):
// the expression language's arithmetic (okay/Components/UIVars.hpp), a recipe worked out with no editor (parameters,
// repeats, conditions, sub-recipes, seeded variation, overrides, and a structured error with the path to every kind of
// bad field), and the commands on the editor with no window: a chair recipe gives the sizes asked for; a table set is a
// table and four chairs (built-in, from the furniture template; and written as recipes using recipes); seeds give
// different, valid chairs and the same seed the same mesh; an edit rebuilds only the parts it changes (the benchmark's
// editability gate: at least 95% of the other faces unchanged); removing a feature gives back the part as it was without
// it; the part commands on a recipe model and on a guided template; the recipe survives a save and load of the scene;
// model.build still builds through it; and the bytes of one recipe call against the single commands it replaces.
// With OKAY_SHOT_DIR set it saves pictures of the chairs, their variations and the table set.
#include "test_framework.hpp"

#include "automation_modeling_driver.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/UIVars.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Modeling/Recipe.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/Transform.hpp"

#include <chrono>
#include <filesystem>
#include <map>
#include <set>

using namespace okay;
using json::Value;
using modeltest::Driver;
using modeltest::J;
namespace rc = okay::modeling::recipe;
namespace fs = std::filesystem;

namespace {

// A dining chair as an AI would write it in one call: sizes from parameters, four legs by a repeat, a backrest with
// slats, arms by a condition, round or square legs by a choice, a taper on every leg as a feature.
const char* kChair = R"J({
 "name": "Chair", "kind": "chair",
 "params": {
  "seat_h": {"default": 0.46, "min": 0.3, "max": 0.7, "vary": 0.03},
  "width": {"default": 0.44, "min": 0.3, "max": 0.8, "vary": 0.04}, "depth": {"default": 0.44, "min": 0.3, "max": 0.8, "vary": 0.03},
  "back_h": {"default": 0.44, "min": 0.1, "max": 0.9, "vary": 0.06},
  "leg": {"default": 0.04, "min": 0.015, "max": 0.1}, "slats": {"default": 3, "type": "int", "min": 0, "max": 8, "vary": 1},
  "arms": false, "legs": {"default": "square", "choices": ["square", "round"]}},
 "vars": {"seat_t": 0.035, "leg_h": "seat_h - seat_t", "lx": "width/2 - leg/2", "lz": "depth/2 - leg/2"},
 "parts": [
  {"name": "seat", "shape": "box", "size": ["width", "seat_t", "depth"], "at": [0, "seat_h - seat_t/2", 0], "color": "#9a6a3a"},
  {"name": "leg", "if": "legs == \"square\"", "repeat": 4, "shape": "box", "size": ["leg", "leg_h", "leg"], "at": ["(i%2*2-1)*lx", "leg_h/2", "(floor(i/2)*2-1)*lz"],
   "color": "#7a5230", "ops": [{"id": "taper", "op": "taper", "args": {"axis": "y", "end_scale": 0.8}}]},
  {"name": "leg", "if": "legs == \"round\"", "repeat": 4, "shape": "cylinder", "radius": "leg/2", "height": "leg_h", "sides": 12, "at": ["(i%2*2-1)*lx", "leg_h/2", "(floor(i/2)*2-1)*lz"], "color": "#7a5230"},
  {"name": "back_post", "repeat": {"values": [-1, 1], "as": "s"}, "shape": "box", "size": ["leg", "back_h", "leg"], "at": ["s*lx", "seat_h + back_h/2", "-lz"], "color": "#7a5230"},
  {"name": "back_rail", "shape": "box", "size": ["width - 2*leg", 0.07, 0.022], "at": [0, "seat_h + back_h - 0.035", "-lz"], "color": "#9a6a3a"},
  {"name": "slat", "repeat": "slats", "shape": "box", "size": [0.035, "back_h - 0.07", 0.016], "at": ["(i - (slats-1)/2) * (width - 2*leg)/(slats+1)", "seat_h + (back_h - 0.07)/2", "-lz"], "color": "#9a6a3a"},
  {"name": "arm", "if": "arms", "repeat": {"values": [-1, 1], "as": "s"}, "shape": "box", "size": [0.05, 0.03, "depth*0.85"], "at": ["s*(width/2 + 0.025)", "seat_h + 0.22", 0]}]})J";

Value Chair() { return J(kChair); }

// A table written as data, and a table set that uses both recipes (composition), in one recipe.
Value TableSet() {
    Value set = J(R"J({
 "name": "Dining set",
 "params": {"chairs": {"default": 4, "type": "int", "min": 0, "max": 4}, "length": 1.4, "width": 0.85},
 "parts": [
  {"name": "table", "use": "table", "with": {"length": "length", "width": "width"}},
  {"name": "chair", "use": "chair", "repeat": "chairs", "with": {"seat_h": 0.45},
   "at": ["(i%2*2-1)*length/4", 0, "(floor(i/2)*2-1)*(width/2 + 0.12)"], "rotation": [0, "if(floor(i/2) == 1, 180, 0)", 0]}],
 "recipes": {
  "table": {"params": {"length": 1.4, "width": 0.85, "height": 0.75},
   "parts": [{"name": "top", "shape": "box", "size": ["length", 0.035, "width"], "at": [0, "height - 0.0175", 0]},
             {"name": "leg", "repeat": 4, "shape": "box", "size": [0.06, "height - 0.035", 0.06], "at": ["(i%2*2-1)*(length/2 - 0.08)", "(height - 0.035)/2", "(floor(i/2)*2-1)*(width/2 - 0.08)"]}]}}})J");
    Value recipes = *set.Get("recipes");
    recipes.Set("chair", Chair());
    set.Set("recipes", std::move(recipes));
    return set;
}

GameObject* Find(Driver& d, const std::string& path) {
    automation::Error e;
    return automation::FindObject(d.ed.scene(), path, e);
}

/// The objects with a mesh at or under `root`, walked with a stack (deepest last).
void MeshObjects(GameObject* root, std::vector<GameObject*>& out) {
    std::vector<GameObject*> todo{root};
    while (!todo.empty()) {
        GameObject* g = todo.back();
        todo.pop_back();
        if (!g || g->IsDestroyed()) continue;
        if (auto* mr = g->GetComponent<MeshRenderer>()) if (!mr->mesh.vertices.empty()) out.push_back(g);
        if (!g->transform) continue;
        const auto& kids = g->transform->Children();
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) if (*it) todo.push_back((*it)->gameObject);
    }
}

/// The whole model in its root's space, one mesh, parts named on the faces.
Mesh Combined(GameObject* root) {
    std::vector<GameObject*> objs;
    MeshObjects(root, objs);
    Mesh all;
    for (GameObject* g : objs) {
        Mesh m = g->GetComponent<MeshRenderer>()->mesh;
        if (!m.HasParts()) m.SetWholePart(g->name);
        for (Vec3& v : m.vertices) v = root->transform->InverseTransformPoint(g->transform->TransformPoint(v));
        m.normals.clear();
        all.Combine(m);
    }
    return all;
}

/// Per part: its triangles' corners (rounded to 0.1 mm), sorted, to tell whether a part's faces stayed where they were.
std::map<std::string, std::vector<std::string>> PartFaces(const Mesh& m) {
    std::map<std::string, std::vector<std::string>> out;
    for (int t = 0; t < m.TriangleCount(); ++t) {
        std::string key;
        for (int k = 0; k < 3; ++k) {
            const Vec3& v = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]];
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.4f,%.4f,%.4f;", (double)v.x, (double)v.y, (double)v.z);
            key += buf;
        }
        out[m.PartNameOf(t)].push_back(key);
    }
    for (auto& kv : out) std::sort(kv.second.begin(), kv.second.end());
    return out;
}

/// Of the faces of parts not under any of `changed`, the share still exactly where they were.
float KeptShare(const Mesh& before, const Mesh& after, const std::vector<std::string>& changed, int* otherFaces = nullptr) {
    const auto a = PartFaces(before), b = PartFaces(after);
    std::size_t kept = 0, total = 0;
    for (const auto& kv : a) {
        bool skip = false;
        for (const std::string& c : changed) skip |= rc::IdUnder(kv.first, c);
        if (skip) continue;
        total += kv.second.size();
        auto it = b.find(kv.first);
        if (it != b.end() && it->second == kv.second) kept += kv.second.size();
    }
    if (otherFaces) *otherFaces = (int)total;
    return total ? (float)kept / (float)total : 1.0f;
}

Vec3 BoxSize(const Mesh& m) { Vec3 lo, hi; m.Bounds(lo, hi); return hi - lo; }

void SavePicture(const Mesh& m, const std::string& name) {
    const char* dir = modeltest::ShotDir();
    if (!dir) return;
    using namespace okay::modeling;
    ViewModel(m, ViewSide::Corner, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_corner.png");
    ViewModel(m, ViewSide::Front, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_front.png");
}

// ---- The expression language ----

void Expressions() {
    RUN_SUITE("Expressions: arithmetic, functions, names, errors (UIVars extended)");
    auto look = [](const std::string& n) {
        uivars::Value v;
        if (n == "w") { v.found = v.isNumber = true; v.number = 0.5f; v.text = "0.5"; }
        if (n == "seat.top") { v.found = v.isNumber = true; v.number = 0.46f; v.text = "0.46"; }
        if (n == "style") { v.found = true; v.text = "round"; }
        return v;
    };
    auto num = [&](const char* e) { float f = -999; std::string err; const bool ok = uivars::EvaluateNumberWith(look, e, f, &err); if (!ok) std::printf("  (%s: %s)\n", e, err.c_str()); return f; };
    CHECK_NEAR(num("2 + 3 * 4"), 14.0f, 1e-6f);
    CHECK_NEAR(num("(2 + 3) * 4"), 20.0f, 1e-6f);
    CHECK_NEAR(num("-(1 + 1) - -3"), 1.0f, 1e-6f);
    CHECK_NEAR(num("w / 2 - 0.05"), 0.2f, 1e-6f);
    CHECK_NEAR(num("7 % 3"), 1.0f, 1e-6f);
    CHECK_NEAR(num("min(3, 1, 2) + max(4, 9)"), 10.0f, 1e-6f);
    CHECK_NEAR(num("if(style == \"round\", 1, 2)"), 1.0f, 1e-6f);
    CHECK_NEAR(num("seat.top + 0.04"), 0.5f, 1e-6f);
    CHECK_NEAR(num("cos(60) + floor(2.7) + sqrt(9) + clamp(5, 0, 1) + lerp(0, 10, 0.25)"), 0.5f + 2 + 3 + 1 + 2.5f, 1e-5f);
    float f = 0;
    std::string err;
    CHECK(!uivars::EvaluateNumberWith(look, "seat_hh + 1", f, &err) && err.find("unknown name 'seat_hh'") != std::string::npos);
    CHECK(!uivars::EvaluateNumberWith(look, "1 / (w - 0.5)", f, &err) && err.find("division by zero") != std::string::npos);
    CHECK(!uivars::EvaluateNumberWith(look, "style", f, &err) && err.find("text") != std::string::npos);
    CHECK(!uivars::EvaluateNumberWith(look, "nope(1)", f, &err) && err.find("no function") != std::string::npos);
    CHECK(!uivars::EvaluateNumberWith(look, "2 +", f, &err) && !err.empty());
    // The conditions the UI already used read as before.
    CHECK(uivars::EvaluateWith(look, "w < 1 && style == 'round'"));
    CHECK(!uivars::EvaluateWith(look, "unset_name"));
    CHECK(uivars::EvaluateWith(look, "w > -5"));
    CHECK(uivars::EvaluateWith(look, "w * 2 == 1"));
}

// ---- Recipes worked out with no editor ----

void ExpandOnly() {
    RUN_SUITE("Recipes: parameters, repeats, conditions, choices, uses, seeds and overrides, worked out with no meshes");
    rc::Options opt;
    rc::Expansion ex = rc::Expand(Chair(), opt);
    CHECK(ex.ok);
    // seat, 4 legs, 2 back posts, a rail, 3 slats; no arms.
    CHECK(ex.Parts() == 11);
    CHECK(ex.Find("seat") && ex.Find("leg/3") && ex.Find("slat/2") && !ex.Find("arm/0"));
    if (const rc::Node* s = ex.Find("seat")) CHECK_NEAR(s->at.y, 0.46f - 0.0175f, 1e-5f);
    if (const rc::Node* l = ex.Find("leg/3")) { CHECK(l->features.size() == 1 && l->features[0] == "taper"); CHECK(l->at.x > 0 && l->at.z > 0); }
    opt.values = J(R"J({"arms": true, "legs": "round", "slats": 5, "seat_h": 0.5})J");
    ex = rc::Expand(Chair(), opt);
    CHECK(ex.ok && ex.Parts() == 15 && ex.Find("arm/1"));
    if (const rc::Node* l = ex.Find("leg/0")) CHECK(l->spec.Get("shape")->string == "cylinder" && l->features.empty());
    CHECK(ex.values.Get("seat_h") && std::fabs(ex.values.Get("seat_h")->number - 0.5) < 1e-6);

    // Composition: the dining set is a table group and four chair groups, each chair's parts under its own id.
    opt.values = Value::Obj();
    ex = rc::Expand(TableSet(), opt);
    CHECK(ex.ok);
    int groups = 0;
    for (const rc::Node& n : ex.nodes) groups += n.group ? 1 : 0;
    CHECK(groups == 5 && ex.Parts() == 5 + 4 * 11);
    CHECK(ex.Find("chair/3/seat") && ex.Find("chair/3/seat")->parent == "chair/3" && ex.Find("table/top"));
    if (const rc::Node* c3 = ex.Find("chair/3")) CHECK_NEAR(c3->rotation.y, 180.0f, 1e-4f);
    if (const rc::Node* s = ex.Find("chair/0/seat")) CHECK_NEAR(s->at.y, 0.45f - 0.0175f, 1e-5f);   // "with" reached the chair

    // Seeds: the same seed the same recipe; other seeds other sizes, inside the ranges.
    rc::Options a;
    a.vary = true;
    a.seed = 7;
    const rc::Expansion e1 = rc::Expand(Chair(), a), e2 = rc::Expand(Chair(), a);
    std::string s1, s2;
    for (const rc::Node& n : e1.nodes) s1 += n.id + n.signature;
    for (const rc::Node& n : e2.nodes) s2 += n.id + n.signature;
    CHECK(e1.ok && s1 == s2);
    std::set<std::string> seen;
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        a.seed = seed;
        const rc::Expansion e = rc::Expand(Chair(), a);
        CHECK(e.ok);
        const double h = e.values.Get("seat_h")->number, w = e.values.Get("width")->number;
        CHECK(h >= 0.43 - 1e-6 && h <= 0.49 + 1e-6 && w >= 0.40 - 1e-6 && w <= 0.48 + 1e-6);
        seen.insert(json::Write(e.values));
    }
    CHECK(seen.size() == 6);
    // rand() in a part draws from the seed and the part's id: one part's draws do not move another's.
    const Value r = J(R"J({"parts": [{"name": "a", "shape": "box", "size": ["rand(0.1, 0.2)", 0.1, 0.1]},
                                    {"name": "b", "shape": "box", "size": ["rand(0.1, 0.2)", 0.1, 0.1]}]})J");
    const Value r2 = J(R"J({"parts": [{"name": "b", "shape": "box", "size": ["rand(0.1, 0.2)", 0.1, 0.1]}]})J");
    rc::Options o3;
    o3.seed = 3;
    const rc::Expansion ra = rc::Expand(r, o3), rb = rc::Expand(r2, o3);
    CHECK(ra.ok && rb.ok && ra.Find("b")->signature == rb.Find("b")->signature && ra.Find("a")->signature != ra.Find("b")->signature);

    // Overrides: one leg's taper removed, one part left out, one part's fields changed.
    rc::Options ov;
    ov.overrides = J(R"J({"leg/2": {"features": {"taper": null}}, "slat/1": {"remove": true}, "seat": {"set": {"color": "#ff0000"}}})J");
    ex = rc::Expand(Chair(), ov);
    CHECK(ex.ok && ex.Find("leg/2")->features.empty() && ex.Find("leg/1")->features.size() == 1 && !ex.Find("slat/1") && ex.Find("slat/2"));
    CHECK(ex.ok && ex.Find("seat")->spec.Get("color")->string == "#ff0000");

    // Anchors and "on": a cushion resting on the seat, centred on it.
    const Value on = J(R"J({"parts": [{"name": "seat", "shape": "box", "size": [0.5, 0.04, 0.5], "at": [0.1, 0.45, 0]},
                                     {"name": "cushion", "shape": "box", "size": [0.4, 0.06, 0.4], "on": "seat"},
                                     {"name": "tag", "shape": "box", "size": [0.02, 0.02, 0.02], "at": ["seat.right", "cushion.top + 0.01", "seat.front"]}]})J");
    ex = rc::Expand(on, rc::Options{});
    CHECK(ex.ok);
    if (ex.ok) {
        CHECK_NEAR(ex.Find("cushion")->at.y, 0.47f + 0.03f, 1e-5f);
        CHECK_NEAR(ex.Find("cushion")->at.x, 0.1f, 1e-5f);
        CHECK_NEAR(ex.Find("tag")->at.x, 0.35f, 1e-5f);
        CHECK_NEAR(ex.Find("tag")->at.y, 0.54f, 1e-5f);
    }
}

void Errors() {
    RUN_SUITE("Recipes: a wrong recipe gives a structured error with the path to the bad field");
    auto problem = [](const Value& recipe, const std::string& values = "{}") {
        rc::Options o;
        o.values = J(values);
        const rc::Expansion e = rc::Expand(recipe, o);
        if (e.ok) return std::string("(ok)");
        std::printf("    %s\n", e.problem.Text().c_str());
        return e.problem.path;
    };
    CHECK(problem(Chair(), R"J({"seat_hh": 0.5})J") == "values.seat_hh");
    CHECK(problem(Chair(), R"J({"seat_h": 0.95})J") == "values.seat_h");
    CHECK(problem(Chair(), R"J({"legs": "curly"})J") == "values.legs");
    CHECK(problem(Chair(), R"J({"slats": 2.5})J") == "values.slats");
    Value bad = Chair();
    for (auto& kv : bad.object) if (kv.first == "parts") kv.second.array[3].Set("at", J(R"J(["s*lx", "seat_h + bck_h/2", "-lz"])J"));
    CHECK(problem(bad) == "parts[3].at[1]");
    bad = Chair();
    for (auto& kv : bad.object) if (kv.first == "parts") kv.second.array[0].Set("colour", Value::Str("#ffffff"));
    CHECK(problem(bad) == "parts[0].colour");
    bad = Chair();
    for (auto& kv : bad.object) if (kv.first == "parts") kv.second.array[1].Set("repeat", Value::Str("-2"));
    CHECK(problem(bad) == "parts[1].repeat");
    CHECK(problem(J(R"J({"parts": [{"name": "a", "use": "no_such_recipe"}]})J")) == "parts[0].use");
    CHECK(problem(J(R"J({"parts": [{"name": "a", "shape": "box"}, {"name": "a", "shape": "box"}]})J")) == "parts[1]");
    CHECK(problem(J(R"J({"parts": [{"name": "a", "use": "loop"}], "recipes": {"loop": {"parts": [{"name": "b", "use": "loop"}]}}})J")) == "parts[0].use(loop).parts[0].use");
    CHECK(problem(J(R"J({"params": {"h": {"default": 2, "min": 0, "max": 1}}, "parts": []})J")) == "params.h.default");
    CHECK(problem(J(R"J({"parts": [{"name": "a", "shape": "box", "ops": [{"id": "x", "op": "stretch", "args": {"factor": "=1/0"}}]}]})J")) == "parts[0].ops[0].args.factor");
    CHECK(problem(J(R"J({"parts": [{"name": "a", "shape": "box", "at": [0, 1]}]})J")) == "parts[0].at");
    CHECK(problem(J(R"J({"parts": [{"name": "a", "shape": "box", "on": "nothing"}]})J")) == "parts[0].on");
    CHECK(problem(J(R"J({"parts": {"name": "a"}})J")) == "parts");
    // Every built-in recipe works out.
    for (const rc::Builtin& b : rc::Builtins()) {
        Value v;
        CHECK(rc::FindBuiltin(b.id, v));
        const rc::Expansion e = rc::Expand(v, rc::Options{});
        if (!e.ok) std::printf("    built-in %s: %s\n", b.id, e.problem.Text().c_str());
        CHECK(e.ok && e.Parts() >= 1);
    }
    Value lamp;
    CHECK(rc::FindBuiltin("Table Lamp", lamp) && rc::FindBuiltin("table-lamp", lamp));
}

// ---- The commands ----

int ParseCount(const automation::Result& r, const char* key) { const Value* v = r.ok ? r.data.Get(key) : nullptr; return v && v->IsNumber() ? (int)v->number : -1; }

void Commands(Driver& d, const std::string& scratch) {
    RUN_SUITE("model.recipe.make: a chair with the sizes asked for");
    Value call = Value::Obj().Set("recipe", Chair()).Set("values", J(R"J({"seat_h": 0.5, "width": 0.5, "back_h": 0.4})J")).Set("name", Value::Str("RChair"))
                     .Set("position", J("[0, 0, 0]"));
    automation::Result r = okay::automation::Commands().Run(d.host, "model.recipe.make", call);
    CHECK(r.ok);
    if (!r.ok) std::printf("  %s\n", r.error.message.c_str());
    CHECK(ParseCount(r, "parts") == 11 && ParseCount(r, "made") == 11);
    const std::size_t callBytes = json::Write(call).size(), answerBytes = r.ok ? json::Write(r.data).size() : 0;
    GameObject* chair = Find(d, "RChair");
    CHECK(chair != nullptr && !chair->modelRecipe.empty());
    if (!chair) return;
    Mesh whole = Combined(chair);
    {
        const Vec3 size = BoxSize(whole);
        CHECK_NEAR(size.x, 0.5f, 2e-3f);
        CHECK_NEAR(size.y, 0.9f, 2e-3f);   // seat 0.5 + back 0.4
        Mesh seat;
        for (int t = 0; t < whole.TriangleCount(); ++t) (void)t;
        std::vector<int> st;
        for (int t = 0; t < whole.TriangleCount(); ++t) if (whole.PartNameOf(t) == "seat") st.push_back(t);
        float top = -1;
        for (int t : st) for (int k = 0; k < 3; ++k) top = std::max(top, whole.vertices[(std::size_t)whole.triangles[(std::size_t)t * 3 + k]].y);
        CHECK_NEAR(top, 0.5f, 1e-3f);
        // Every part is a closed, healthy mesh of its own.
        std::vector<GameObject*> objs;
        MeshObjects(chair, objs);
        int bad = 0;
        for (GameObject* g : objs) if (!okay::modeling::CheckMesh(g->GetComponent<MeshRenderer>()->mesh, okay::modeling::MeshCheckLimits{}).ok) ++bad;
        CHECK(bad == 0 && objs.size() == 11);
    }
    SavePicture(whole, "recipe_chair");

    // Token measure: the same chair as single commands (a model.shape per part with its place, and a model.apply per feature).
    {
        automation::Result run = d.Run("model.recipe.run", json::Write(Value::Obj().Set("recipe", Chair()).Set("values", J(R"J({"seat_h": 0.5, "width": 0.5, "back_h": 0.4})J")).Set("full", Value::Boolean(true))));
        CHECK(run.ok && ParseCount(run, "parts") == 11);
        std::size_t singles = 0;
        int commands = 0;
        if (run.ok)
            for (const Value& p : run.data.Get("list")->array) {
                const Value* spec = p.Get("spec");
                Value shape = Value::Obj();
                for (const auto& kv : spec->object) if (kv.first != "ops" && kv.first != "color") shape.Set(kv.first == "shape" ? "kind" : kv.first, kv.second);
                shape.Set("name", p.Get("id")->string == "" ? Value::Str("x") : *p.Get("id")).Set("position", *p.Get("at")).Set("parent", Value::Str("Chair"));
                singles += json::Write(Value::Obj().Set("command", Value::Str("model.shape")).Set("args", shape)).size();
                ++commands;
                if (const Value* ops = spec->Get("ops")) for (const Value& st : ops->array) {
                    singles += json::Write(Value::Obj().Set("command", Value::Str("model.apply")).Set("args", Value::Obj().Set("object", Value::Str("Chair/" + p.Get("id")->string)).Set("op", *st.Get("op")).Set("args", *st.Get("args")))).size();
                    ++commands;
                }
                if (spec->Get("color")) { singles += 80; ++commands; }   // a colour each (object.set on the Mesh Renderer, about 80 bytes)
            }
        std::printf("  token measure: one model.recipe.make call %zu bytes (answer %zu bytes) vs %d single commands %zu bytes (%.1fx)\n",
                    callBytes, answerBytes, commands, singles, callBytes ? (double)singles / (double)callBytes : 0.0);
        CHECK(commands >= 20 && answerBytes < 1500);
    }

    RUN_SUITE("model.recipe.make: a table set is a table and four chairs (built-in, and written with uses)");
    r = d.Run("model.recipe.make", R"J({"recipe": "table set", "name": "RSet", "position": [4, 0, 0]})J");
    CHECK(r.ok && ParseCount(r, "parts") == 5);
    if (GameObject* set = Find(d, "RSet")) {
        const Mesh m = Combined(set);
        int chairs = 0;
        std::set<std::string> roots;
        for (const std::string& n : m.partNames) roots.insert(n.substr(0, n.find('/', n.find('/') + 1)));
        for (const std::string& n : roots) chairs += n.rfind("chair/", 0) == 0 ? 1 : 0;
        CHECK(chairs == 4 && roots.count("table/") == 0);
        const Vec3 s = BoxSize(m);
        CHECK(s.x > 1.3f && s.x < 1.6f && s.z > 1.3f && s.y > 0.74f && s.y < 1.2f);
        SavePicture(m, "recipe_table_set_builtin");
    }
    r = okay::automation::Commands().Run(d.host, "model.recipe.make", Value::Obj().Set("recipe", TableSet()).Set("name", Value::Str("RSet2")).Set("position", J("[8, 0, 0]")));
    CHECK(r.ok && ParseCount(r, "parts") == 49 && ParseCount(r, "groups") == 5);
    if (GameObject* set = Find(d, "RSet2")) {
        CHECK(Find(d, "RSet2/chair 2/seat") != nullptr && Find(d, "RSet2/table/top") != nullptr);
        SavePicture(Combined(set), "recipe_table_set_uses");
    }

    RUN_SUITE("model.recipe.make: seeds give different, valid chairs; the same seed the same mesh");
    {
        std::vector<Mesh> made;
        for (int seed = 1; seed <= 4; ++seed) {
            const std::string name = "RVary" + std::to_string(seed);
            r = okay::automation::Commands().Run(d.host, "model.recipe.make", Value::Obj().Set("recipe", Chair()).Set("seed", Value::Num(seed)).Set("name", Value::Str(name)).Set("position", J("[0, 0, 4]")));
            CHECK(r.ok);
            GameObject* g = Find(d, name);
            if (!g) continue;
            made.push_back(Combined(g));
            std::vector<GameObject*> objs;
            MeshObjects(g, objs);
            int bad = 0;
            for (GameObject* o : objs) if (!okay::modeling::CheckMesh(o->GetComponent<MeshRenderer>()->mesh, okay::modeling::MeshCheckLimits{}).ok) ++bad;
            CHECK(bad == 0);
            const Vec3 s = BoxSize(made.back());
            CHECK(s.y > 0.75f && s.y < 1.1f && s.x > 0.38f && s.x < 0.5f);
            SavePicture(made.back(), "recipe_chair_seed" + std::to_string(seed));
        }
        CHECK(made.size() == 4);
        int differ = 0;
        for (std::size_t i = 1; i < made.size(); ++i) differ += (made[i].vertices != made[0].vertices) ? 1 : 0;
        CHECK(differ == 3);
        r = okay::automation::Commands().Run(d.host, "model.recipe.make", Value::Obj().Set("recipe", Chair()).Set("seed", Value::Num(2)).Set("name", Value::Str("RVary2b")).Set("position", J("[0, 0, 4]")));
        GameObject* again = Find(d, "RVary2b");
        CHECK(again != nullptr && made.size() == 4);
        if (again && made.size() == 4) {
            const Mesh m = Combined(again);
            CHECK(m.vertices == made[1].vertices && m.triangles == made[1].triangles && m.partNames == made[1].partNames);
        }
    }

    RUN_SUITE("model.recipe.edit: only the changed parts are rebuilt; the others keep at least 95% of their faces");
    {
        const Mesh before = Combined(chair);
        r = d.Run("model.recipe.edit", R"J({"object": "RChair", "values": {"back_h": 0.55}})J");
        CHECK(r.ok);
        // The backrest's parts change (posts and slats rebuilt, the rail only moved up); the seat and the legs are not touched.
        CHECK(ParseCount(r, "rebuilt") == 5 && ParseCount(r, "moved") == 1 && ParseCount(r, "kept") == 5);
        int others = 0;
        const float share = KeptShare(before, Combined(chair), {"back_post", "back_rail", "slat"}, &others);
        std::printf("  back_h 0.40 -> 0.55: %d other faces, %.1f%% unchanged\n", others, share * 100.0);
        CHECK(share >= 0.95f && others > 0);
        CHECK_NEAR(BoxSize(Combined(chair)).y, 1.05f, 2e-3f);
        // A node change by name: the seat's colour only.
        r = d.Run("model.recipe.edit", R"J({"object": "RChair", "node": {"seat": {"color": "#aa3333"}}})J");
        CHECK(r.ok && ParseCount(r, "rebuilt") == 1);
        // A wrong edit changes nothing and says where.
        const Mesh now = Combined(chair);
        r = okay::automation::Commands().Run(d.host, "model.recipe.edit", J(R"J({"object": "RChair", "values": {"seat_h": 2}})J"));
        CHECK(!r.ok && r.error.code == automation::code::InvalidParams && r.error.details.Get("path") && r.error.details.Get("path")->string == "values.seat_h");
        CHECK(Combined(chair).vertices == now.vertices);
        // A hand-moved part that the edit does not touch stays where it was put.
        GameObject* slat = Find(d, "RChair/slat 1");
        CHECK(slat != nullptr);
        if (slat) {
            slat->transform->localPosition = slat->transform->localPosition + Vec3{0, 0, -0.01f};
            const Vec3 put = slat->transform->localPosition;
            r = d.Run("model.recipe.edit", R"J({"object": "RChair", "values": {"width": 0.5}})J");   // the same width: nothing changes
            CHECK(r.ok && ParseCount(r, "rebuilt") == 0 && ParseCount(r, "moved") == 0);
            CHECK(slat->transform->localPosition.z == put.z);
        }
    }

    RUN_SUITE("model.feature.*: list, remove one leg's taper (the leg as it was without it), change every leg's");
    {
        automation::Result fl = d.Run("model.feature.list", R"J({"object": "RChair"})J");
        CHECK(fl.ok && fl.data.Get("features")->array.size() == 4);
        const Mesh before = Combined(chair);
        r = d.Run("model.feature.remove", R"J({"object": "RChair", "part": "leg/2", "feature": "taper"})J");
        CHECK(r.ok && ParseCount(r, "rebuilt") == 1);
        const Mesh after = Combined(chair);
        CHECK(KeptShare(before, after, {"leg/2"}) == 1.0f);
        // The same chair made from a recipe with no taper on its legs: leg/2 matches it face for face.
        Value plain = Chair();
        for (auto& kv : plain.object) if (kv.first == "parts") { auto& o = kv.second.array[1].object; o.erase(std::remove_if(o.begin(), o.end(), [](const std::pair<std::string, Value>& x) { return x.first == "ops"; }), o.end()); }
        r = okay::automation::Commands().Run(d.host, "model.recipe.make", Value::Obj().Set("recipe", plain).Set("values", J(R"J({"seat_h": 0.5, "width": 0.5, "back_h": 0.55})J")).Set("name", Value::Str("RPlain")).Set("position", J("[0, 0, 0]")));
        GameObject* pl = Find(d, "RPlain");
        CHECK(pl != nullptr);
        if (pl) {
            const auto a = PartFaces(after), b = PartFaces(Combined(pl));
            CHECK(a.count("leg/2") && b.count("leg/2") && a.at("leg/2") == b.at("leg/2"));
            CHECK(a.count("leg/1") && b.count("leg/1") && a.at("leg/1") != b.at("leg/1"));   // still tapered
        }
        r = d.Run("model.feature.set", R"J({"object": "RChair", "part": "leg", "feature": "taper", "args": {"end_scale": 0.5}})J");
        CHECK(r.ok && ParseCount(r, "rebuilt") == 3);   // leg/2 has no taper any more
        CHECK(!d.Run("model.feature.remove", R"J({"object": "RChair", "part": "seat", "feature": "taper"})J").ok);
    }

    RUN_SUITE("model.part.*: list, select, edit and remove on a recipe model and on a guided template");
    {
        automation::Result pl = d.Run("model.part.list", R"J({"object": "RChair"})J");
        CHECK(pl.ok && ParseCount(pl, "count") == 11 && pl.data.Get("recipe")->boolean);
        automation::Result sel = d.Run("model.part.select", R"J({"object": "RChair", "part": "leg"})J");
        CHECK(sel.ok && sel.data.Get("objects")->array.size() == 4);
        // The pick rule finds a part's faces for model.apply.
        r = d.Run("model.apply", R"J({"object": "RChair/seat", "op": "face_colour", "args": {"red": 0.1, "green": 0.1, "blue": 0.1}, "pick": {"part": "seat"}})J");
        CHECK(r.ok);
        // Remove one part: kept in the recipe, so a later edit does not bring it back.
        r = d.Run("model.part.edit", R"J({"object": "RChair", "part": "slat/0", "remove": true})J");
        CHECK(r.ok && ParseCount(r, "removed") == 1 && Find(d, "RChair/slat 0") == nullptr);
        r = d.Run("model.recipe.edit", R"J({"object": "RChair", "values": {"seat_h": 0.48}})J");
        CHECK(r.ok && Find(d, "RChair/slat 0") == nullptr && Find(d, "RChair/slat 2") != nullptr);
        // Replace one leg's shape (kept in the recipe), the others untouched.
        const Mesh before = Combined(chair);
        r = d.Run("model.part.edit", R"J({"object": "RChair", "part": "leg/0", "replace": {"shape": "cylinder", "radius": 0.025, "height": "leg_h", "size": null, "ops": null}})J");
        CHECK(r.ok && ParseCount(r, "rebuilt") == 1);
        CHECK(KeptShare(before, Combined(chair), {"leg/0"}) == 1.0f);

        // A guided template (one joined mesh with part names): make the backrest 5 cm taller, the rest stays.
        r = d.Run("model.template.make", R"J({"template": "furniture", "start": "chair", "name": "TChair", "position": [-4, 0, 0]})J");
        CHECK(r.ok);
        GameObject* t = Find(d, "TChair");
        CHECK(t != nullptr);
        if (t) {
            pl = d.Run("model.part.list", R"J({"object": "TChair"})J");
            CHECK(pl.ok && ParseCount(pl, "count") >= 3);
            std::string back;
            if (pl.ok) for (const Value& p : pl.data.Get("parts")->array) if (p.Get("part")->string.find("back") != std::string::npos && back.empty()) back = p.Get("part")->string;
            if (back.empty() && pl.ok) back = pl.data.Get("parts")->array.back().Get("part")->string;
            std::printf("  template part edited: %s\n", back.c_str());
            const Mesh tb = Combined(t);
            const float h0 = BoxSize(tb).y;
            r = okay::automation::Commands().Run(d.host, "model.part.edit", Value::Obj().Set("object", Value::Str("TChair")).Set("part", Value::Str(back)).Set("scale", J("[1, 1.1, 1]")).Set("about", Value::Str("bottom")));
            CHECK(r.ok);
            const Mesh ta = Combined(t);
            int others = 0;
            const float share = KeptShare(tb, ta, {back}, &others);
            std::printf("  template: %s scaled; %d other faces, %.1f%% unchanged; height %.3f -> %.3f\n", back.c_str(), others, share * 100.0, (double)h0, (double)BoxSize(ta).y);
            CHECK(share >= 0.95f);
            // Name a part on a plain box and find it.
            d.Run("model.shape", R"J({"kind": "box", "name": "PBox", "position": [0, 0, -4]})J");
            r = d.Run("model.part.name", R"J({"object": "PBox", "name": "lid", "pick": {"side": "+y"}})J");
            CHECK(r.ok && ParseCount(r, "faces") == 2);
            pl = d.Run("model.part.list", R"J({"object": "PBox"})J");
            CHECK(pl.ok && ParseCount(pl, "count") == 1 && ParseCount(pl, "unnamedFaces") == 10);
            r = d.Run("model.part.edit", R"J({"object": "PBox", "part": "lid", "move": [0, 0.2, 0]})J");
            CHECK(r.ok);
        }
    }

    RUN_SUITE("The recipe is saved with the scene; after a reload the model is still edited part by part");
    {
        const std::string text = SceneSerializer::Serialize(d.ed.scene());
        CHECK(text.find("modelrecipe") != std::string::npos);
        Driver d2;
        std::string err;
        CHECK(SceneSerializer::Deserialize(d2.ed.scene(), text, &err));
        GameObject* c2 = Find(d2, "RChair");
        CHECK(c2 != nullptr && c2 && c2->modelRecipe == chair->modelRecipe);
        if (c2) {
            const Mesh before = Combined(c2);
            r = d2.Run("model.recipe.edit", R"J({"object": "RChair", "values": {"depth": 0.5}})J");
            CHECK(r.ok && ParseCount(r, "removed") == 0);
            const float share = KeptShare(before, Combined(c2), {"seat", "leg", "back_post", "back_rail", "slat", "arm"});
            CHECK(share == 1.0f);
            CHECK_NEAR(BoxSize(Combined(c2)).z, 0.505f, 2e-3f);   // depth 0.5, and leg/0 is now a round leg 5 mm thicker
        }
    }

    RUN_SUITE("model.recipe.save / list / describe; model.build builds through the recipes");
    {
        r = okay::automation::Commands().Run(d.host, "model.recipe.save", Value::Obj().Set("recipe", Chair()).Set("name", Value::Str("my chair")));
        const bool saved = r.ok;
        if (saved) {
            automation::Result li = d.Run("model.recipe.list", R"J({"filter": "chair"})J");
            bool found = false;
            if (li.ok) for (const Value& x : li.data.Get("recipes")->array) found |= x.Get("id")->string == "my_chair" && x.Get("from")->string == "project";
            CHECK(found);
            r = d.Run("model.recipe.make", R"J({"recipe": "my chair", "name": "RSaved", "position": [0, 0, 8]})J");
            CHECK(r.ok && ParseCount(r, "parts") == 11);
        } else std::printf("  (no project folder: model.recipe.save refused as expected: %s)\n", r.error.message.c_str());
        automation::Result de = d.Run("model.recipe.describe", R"J({"recipe": "table_lamp"})J");
        CHECK(de.ok && de.data.Get("params")->array.size() == 2);
        de = d.Run("model.recipe.describe", R"J({"object": "RChair"})J");
        CHECK(de.ok && ParseCount(de, "partsBuilt") == 10 && de.data.Get("overrides"));
        // model.build with a parts list and with a built-in recipe's word.
        automation::Result b = d.Run("model.build", R"J({"name": "BLamp", "recipe": "table lamp", "position": [2, 0, 8]})J");
        CHECK(b.ok && b.data.Get("parts")->array.size() == 3 && b.data.Get("real")->Get("plausible")->boolean);
        b = d.Run("model.build", R"J({"name": "BBox", "parts": [{"name": "Top", "shape": "box", "width": 1, "height": 0.1, "depth": 1, "at": [0, 0.75, 0]},
                                                               {"shape": "cylinder", "radius": 0.05, "height": 0.7, "at": [0, 0.35, 0]}], "position": [4, 0, 8]})J");
        CHECK(b.ok && b.data.Get("parts")->array.size() == 2);
        CHECK(Find(d, "BBox") && !Find(d, "BBox")->modelRecipe.empty() && Find(d, "BBox/Part 2"));
        b = d.Run("model.recipe.edit", R"J({"object": "BBox", "node": {"Top": {"width": 1.2}}})J");
        CHECK(b.ok && ParseCount(b, "rebuilt") == 1);
        CHECK(!okay::automation::Commands().Run(d.host, "model.build", J(R"J({"recipe": "no such thing"})J")).ok);
    }
    (void)scratch;
}


void ModifierCommands(Driver& d) {
    RUN_SUITE("model.modifier.*: add, list, set, move (order matters), remove, save and load, apply bakes it");
    d.Run("model.shape", R"J({"kind": "box", "width": 1, "height": 1, "depth": 1, "name": "MBox", "position": [0, 0, 12]})J");
    GameObject* g = Find(d, "MBox");
    CHECK(g != nullptr);
    if (!g) return;
    auto* mr = g->GetComponent<MeshRenderer>();
    const int baseTris = mr->mesh.TriangleCount();
    automation::Result r = d.Run("model.modifier.add", R"J({"object": "MBox", "type": "lattice", "settings": {"offsets": [[0,0,0],[0,0,0],[0.5,0,0],[0.5,0,0],[0,0,0],[0,0,0],[0.5,0,0],[0.5,0,0]]}})J");
    CHECK(r.ok && r.data.Get("modifiers")->array.size() == 1);
    r = d.Run("model.modifier.add", R"J({"object": "MBox", "type": "mirror", "settings": {"x": true}})J");
    CHECK(r.ok && r.data.Get("modifiers")->array.size() == 2);
    // lattice then mirror: symmetric.
    auto spanX = [&]() { Vec3 lo, hi; mr->DisplayMesh().Bounds(lo, hi); return std::make_pair(lo.x, hi.x); };
    // The box sits across x = 0; mirror keeps the + side, so lean first then mirror is symmetric, the other way is not.
    auto a = spanX();
    CHECK(std::fabs(a.first + a.second) < 1e-3f);
    r = d.Run("model.modifier.move", R"J({"object": "MBox", "index": 2, "to": 1})J");
    CHECK(r.ok && r.data.Get("modifiers")->array[0].Get("type")->string == "mirror");
    auto b = spanX();
    CHECK(std::fabs(b.first + b.second) > 0.1f);
    std::printf("  stack:\n%s", r.ok ? r.data.Get("text")->string.c_str() : "");
    CHECK(mr->mesh.TriangleCount() == baseTris);   // the base is untouched
    // Settings: a bad one is refused by name; a good one changes the result.
    CHECK(!okay::automation::Commands().Run(d.host, "model.modifier.set", J(R"J({"object": "MBox", "index": 2, "settings": {"width": 1}})J")).ok);
    r = d.Run("model.modifier.set", R"J({"object": "MBox", "index": 2, "settings": {"factor": 0}})J");
    CHECK(r.ok);
    auto c = spanX();
    CHECK(std::fabs(c.first + c.second) < 1e-3f);
    r = d.Run("model.modifier.add", R"J({"object": "MBox", "type": "subdivision", "settings": {"levels": 1}})J");
    CHECK(r.ok && ParseCount(r, "resultTriangles") > baseTris * 2);
    // Saved with the scene.
    const std::string text = SceneSerializer::Serialize(d.ed.scene());
    Driver d2;
    std::string err;
    CHECK(SceneSerializer::Deserialize(d2.ed.scene(), text, &err));
    automation::Result l2 = d2.Run("model.modifier.list", R"J({"object": "MBox"})J");
    CHECK(l2.ok && l2.data.Get("modifiers")->array.size() == 3 && l2.data.Get("modifiers")->array[1].Get("type")->string == "lattice");
    // Remove one; apply the rest: the base takes the result and the stack is empty.
    r = d.Run("model.modifier.remove", R"J({"object": "MBox", "index": 1})J");
    CHECK(r.ok && r.data.Get("modifiers")->array.size() == 2);
    const int result = mr->DisplayMesh().TriangleCount();
    r = d.Run("model.modifier.apply", R"J({"object": "MBox"})J");
    CHECK(r.ok && r.data.Get("modifiers")->array.empty() && mr->mesh.TriangleCount() == result);
    CHECK(!okay::automation::Commands().Run(d.host, "model.modifier.add", J(R"J({"object": "MBox", "type": "melt"})J")).ok);
}

} // namespace

int main() {
    RUN_SUITE("model_recipe");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    std::error_code ec;
    const std::string scratch = (fs::temp_directory_path(ec) / ("okay_model_recipe_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()))).generic_string();
    fs::create_directories(fs::u8path(scratch), ec);
    Expressions();
    ExpandOnly();
    Errors();
    {
        Driver d;
        fs::create_directories(fs::u8path(scratch) / "Assets", ec);
        d.ed.setProjectDir(scratch);
        Commands(d, scratch);
        ModifierCommands(d);
    }
    fs::remove_all(fs::u8path(scratch), ec);
    TEST_MAIN_RESULT();
}
