// AutomationModelRecipe.cpp: modeling recipes as data (model.recipe.*), the parts of a model (model.part.*) and the
// features of a recipe's parts (model.feature.*). Part of the modeling commands (model.*); the shared helpers are in
// AutomationModelKit.hpp.
//
// A recipe (okay/Modeling/Recipe.hpp) is worked out by the engine; this file builds each part's mesh with the commands'
// own readers (modelcmd::Shape for the shapes, modelcmd::Apply for the steps, modelcmd::TemplateMesh for a guided
// template), puts the parts under one object (a "use" of another recipe is an object of its own holding its parts),
// writes each part's id on its faces (Mesh::triPart) and keeps the recipe on the model's root (GameObject::modelRecipe).
// A change (new values, a seed, one part's feature) works the recipe out again and rebuilds only the parts whose
// signature changed; the others, and whatever was done to them by hand, are left as they are.
//
// model.build is this builder too: its parts list is a recipe without parameters, and its old table of parts lists is now
// the built-in recipes. Our own code and names.
#include "AutomationModelKit.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Modeling/Recipe.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/WorldBuild.hpp"

#include <map>
#include <set>

namespace oked::automation {

namespace rc = okay::modeling::recipe;

namespace {

// ---- One part's mesh ----------------------------------------------------------------------------------------------------

bool RoundShape(const std::string& shape) {
    return shape == "cylinder" || shape == "sphere" || shape == "cone" || shape == "lathe" || shape == "pipe" || modelcmd::IsCurveShape(shape);
}

/// model.shape's settings for a part, every length and point times `k`.
Value ShapeParams(const Value& spec, float k) {
    Value p = Value::Obj();
    const Value* kindOf = spec.Get("shape");
    if (kindOf && kindOf->IsString() && modelcmd::IsCurveShape(kindOf->string)) {   // taken whole; the mesh is scaled by k after
        for (const auto& kv : spec.object) p.Set(kv.first == "shape" ? "kind" : kv.first, kv.second);
        return p;
    }
    for (const auto& kv : spec.object) {
        const std::string& key = kv.first;
        if (key == "shape") p.Set("kind", kv.second);
        else if ((key == "width" || key == "height" || key == "depth" || key == "radius") && kv.second.IsNumber()) p.Set(key, Value::Num(kv.second.number * k));
        else if (key == "points" && kv.second.IsArray()) {
            Value pts = Value::Arr();
            for (const Value& row : kv.second.array) {
                Value r = Value::Arr();
                for (const Value& x : row.array) r.Push(x.IsNumber() ? Value::Num(x.number * k) : x);
                pts.Push(std::move(r));
            }
            p.Set(key, std::move(pts));
        } else if (key == "sides" || key == "rings" || key == "steps" || key == "closed" || key == "straight") p.Set(key, kv.second);
    }
    return p;
}

/// Build one part's mesh: its shape (or template), pivot, steps and shading; its faces carry its id.
Result PartMesh(const rc::Node& n, float k, Mesh& out) {
    const Value& spec = n.spec;
    Mesh m;
    const Value* pivot = spec.Get("pivot");
    const std::string pv = pivot && pivot->IsString() ? pivot->string : std::string();
    if (const Value* t = spec.Get("template")) {
        Value p = Value::Obj().Set("template", *t);
        for (const char* key : {"start", "values", "designs", "seed", "strength"}) if (const Value* v = spec.Get(key)) p.Set(key, *v);
        gd::Recipe design;
        Result r = modelcmd::TemplateDesign(p, design);
        if (!r.ok) return Result::Fail(r.error.code, "template: " + r.error.message);
        r = modelcmd::TemplateMesh(design, m);
        if (!r.ok) return Result::Fail(r.error.code, "template: " + r.error.message);
        if (k != 1.0f) for (Vec3& v : m.vertices) v = v * k;
        if (pv == "centre" || pv == "center") m.RecenterToOrigin(); else m.GroundPivot();
        // The template's own parts keep their names under this part's id ("chair/2/leg/1").
        if (m.HasParts() && !m.partNames.empty()) for (std::string& name : m.partNames) name = n.id + "/" + name;
        else m.SetWholePart(n.id);
    } else {
        Result r = modelcmd::Shape(ShapeParams(spec, k), m);
        if (!r.ok) return r;
        const Value* kindOf = spec.Get("shape");
        if (k != 1.0f && kindOf && kindOf->IsString() && modelcmd::IsCurveShape(kindOf->string)) for (Vec3& v : m.vertices) v = v * k;
        if (pv == "bottom") m.GroundPivot(); else m.RecenterToOrigin();
        m.SetWholePart(n.id);
    }
    if (const Value* ops = spec.Get("ops")) {
        const Result ar = modelcmd::Apply(m, Value::Obj().Set("steps", *ops));
        if (!ar.ok) return Result::Fail(ar.error.code, "its ops: " + ar.error.message);
    }
    const Value* sh = spec.Get("shape");
    float smooth = sh && sh->IsString() && RoundShape(sh->string) ? 40.0f : 0.0f;
    if (const Value* s = spec.Get("smooth")) {
        if (s->IsBool()) smooth = s->boolean ? 40.0f : 0.0f;
        else if (s->IsNumber() && s->number >= 0 && s->number <= 180) smooth = (float)s->number;
        else return Bad("smooth is true, false or an angle from 0 to 180 degrees.");
    }
    if (smooth > 0.0f) m.ComputeAutoSmoothNormals(smooth);
    if (!m.HasParts()) m.SetWholePart(n.id);
    out = std::move(m);
    return Result::Ok();
}

// ---- What a model keeps of its recipe -----------------------------------------------------------------------------------

struct Built { std::string guid, sig; Vec3 at, rot, lo, hi; bool group = false; std::vector<std::string> features; };

struct State {
    Value recipe;                   ///< the whole recipe (the graph), as given
    Value values = Value::Obj();    ///< the values it was asked to use
    std::uint32_t seed = 1;
    bool vary = false;
    Value overrides = Value::Obj(); ///< per part id (Recipe.hpp Options::overrides)
    double scale = 1.0;
    Value color, colors;            ///< model.build's colour for parts that give none, and colours by part name
    std::map<std::string, Built> parts;

    static Value V(const Vec3& v) { return Value::Arr().Push(Value::Num(v.x)).Push(Value::Num(v.y)).Push(Value::Num(v.z)); }
    static Vec3 ReadV(const Value* v) {
        if (!v || !v->IsArray() || v->array.size() != 3) return Vec3{};
        return Vec3{(float)v->array[0].number, (float)v->array[1].number, (float)v->array[2].number};
    }
    std::string Text() const {
        Value ps = Value::Obj();
        for (const auto& kv : parts) {
            const Built& b = kv.second;
            Value row = Value::Obj().Set("guid", Value::Str(b.guid)).Set("at", V(b.at)).Set("rot", V(b.rot));
            if (b.group) row.Set("group", Value::Boolean(true));
            else {
                row.Set("sig", Value::Str(b.sig)).Set("lo", V(b.lo)).Set("hi", V(b.hi));
                if (!b.features.empty()) { Value f = Value::Arr(); for (const auto& x : b.features) f.Push(Value::Str(x)); row.Set("features", std::move(f)); }
            }
            ps.Set(kv.first, std::move(row));
        }
        Value o = Value::Obj().Set("recipe", recipe).Set("values", values).Set("seed", Value::Num(seed)).Set("vary", Value::Boolean(vary))
                      .Set("overrides", overrides).Set("scale", Value::Num(scale));
        if (!color.IsNull()) o.Set("color", color);
        if (!colors.IsNull()) o.Set("colors", colors);
        o.Set("parts", std::move(ps));
        return okay::json::Write(o);
    }
    bool Read(const std::string& text, std::string& why) {
        Value o;
        if (!okay::json::Parse(text, o, &why) || !o.IsObject()) { if (why.empty()) why = "not an object"; return false; }
        if (const Value* r = o.Get("recipe")) recipe = *r;
        if (const Value* v = o.Get("values")) values = *v;
        if (const Value* v = o.Get("seed")) seed = (std::uint32_t)std::max(0.0, v->number);
        if (const Value* v = o.Get("vary")) vary = v->IsBool() && v->boolean;
        if (const Value* v = o.Get("overrides")) overrides = *v;
        if (const Value* v = o.Get("scale")) scale = v->IsNumber() && v->number > 0 ? v->number : 1.0;
        if (const Value* v = o.Get("color")) color = *v;
        if (const Value* v = o.Get("colors")) colors = *v;
        parts.clear();
        if (const Value* ps = o.Get("parts"))
            for (const auto& kv : ps->object) {
                Built b;
                const Value& r = kv.second;
                if (const Value* g = r.Get("guid")) b.guid = g->string;
                if (const Value* g = r.Get("sig")) b.sig = g->string;
                if (const Value* g = r.Get("group")) b.group = g->IsBool() && g->boolean;
                b.at = ReadV(r.Get("at")); b.rot = ReadV(r.Get("rot")); b.lo = ReadV(r.Get("lo")); b.hi = ReadV(r.Get("hi"));
                if (const Value* f = r.Get("features")) for (const Value& x : f->array) b.features.push_back(x.string);
                parts[kv.first] = std::move(b);
            }
        return true;
    }
};

bool Same(const Vec3& a, const Vec3& b) { return std::fabs(a.x - b.x) < 1e-5f && std::fabs(a.y - b.y) < 1e-5f && std::fabs(a.z - b.z) < 1e-5f; }

// ---- The project's recipes (Assets/Recipes/<name>.okayrecipe) -----------------------------------------------------------

std::string RecipeFolder(const EditorState& ed) {
    const std::string f = ModelFolder(ed);
    return f.empty() ? std::string() : (std::filesystem::u8path(f) / "Recipes").generic_u8string();
}

std::string FileKey(const std::string& name) {
    std::string w = rc::WordKey(name);
    for (char& ch : w) if (ch == ' ') ch = '_';
    return w;
}

bool ProjectRecipe(const EditorState& ed, const std::string& name, Value& out) {
    const std::string dir = RecipeFolder(ed);
    if (dir.empty() || name.empty()) return false;
    const std::string path = (std::filesystem::u8path(dir) / (FileKey(name) + ".okayrecipe")).generic_u8string();
    std::string text;
    if (!okay::automation::ReadAssetText(path, text)) return false;
    std::string err;
    return okay::json::Parse(text, out, &err) && out.IsObject();
}

/// A recipe given as a graph, or by name (the project's, then the built-in ones).
bool RecipeArg(const EditorState& ed, const Value* v, Value& out, std::string& why) {
    if (!v) { why = "Give 'recipe': a recipe (an object with params and parts) or a recipe's name (model.recipe.list)."; return false; }
    if (v->IsObject()) { out = *v; return true; }
    if (v->IsString() && (ProjectRecipe(ed, v->string, out) || rc::FindBuiltin(v->string, out))) return true;
    why = "There is no recipe '" + (v->IsString() ? v->string : std::string("?")) + "' (model.recipe.list lists them).";
    return false;
}

// ---- Building a model ---------------------------------------------------------------------------------------------------

struct Report { int made = 0, rebuilt = 0, kept = 0, moved = 0, removed = 0; std::vector<std::string> rebuiltIds; };

std::string LocalName(const rc::Node& n) {
    std::string s = n.parent.empty() ? n.id : n.id.substr(n.parent.size() + 1);
    for (char& ch : s) if (ch == '/') ch = ' ';
    return s;
}

GameObject* ByGuid(EditorState& ed, const std::string& guid) {
    if (guid.empty()) return nullptr;
    Error e;
    GameObject* g = okay::automation::FindObject(ed.scene(), guid, e);
    return g && !g->IsDestroyed() ? g : nullptr;
}

/// Work `st` out and make or update the model under `root` (made when null). Nothing is changed when the recipe is wrong.
Result BuildInto(Call&, EditorState& ed, GameObject*& root, State& st, const std::string& name, Report& rep, rc::Expansion& ex) {
    const float k = (float)st.scale;
    std::map<std::string, Mesh> made;
    rc::Options opt;
    opt.values = st.values;
    opt.seed = st.seed;
    opt.vary = st.vary;
    opt.overrides = st.overrides;
    opt.library = [&ed](const std::string& n, Value& out) { return ProjectRecipe(ed, n, out); };
    opt.build = [&](const rc::Node& n, Vec3& lo, Vec3& hi, std::string& err) {
        auto it = st.parts.find(n.id);
        if (root && it != st.parts.end() && !it->second.group && it->second.sig == n.signature && ByGuid(ed, it->second.guid)) {
            lo = it->second.lo; hi = it->second.hi;
            return true;
        }
        Mesh m;
        const Result r = PartMesh(n, k, m);
        if (!r.ok) { err = r.error.message; return false; }
        m.Bounds(lo, hi);
        lo = lo * (1.0f / k); hi = hi * (1.0f / k);
        made[n.id] = std::move(m);
        return true;
    };
    ex = rc::Expand(st.recipe, opt);
    if (!ex.ok)
        return Result::Fail(code::InvalidParams, "The recipe is wrong at " + ex.problem.Text(),
                            Value::Obj().Set("path", Value::Str(ex.problem.path)).Set("problem", Value::Str(ex.problem.message)));
    okay::Color base{0.78f, 0.78f, 0.8f, 1.0f};
    if (!st.color.IsNull() && !okay::automation::ReadColor(st.color, base)) return Bad("color is \"#rrggbb\" or [r, g, b].");
    if (!root) {
        root = ed.CreateEmpty(name.empty() ? (ex.name.empty() ? std::string("Model") : ex.name) : name);
        if (!root || !root->transform) return Result::Fail(code::Failed, "The model's object could not be made.");
    }
    std::map<std::string, GameObject*> objectOf;
    std::map<std::string, Built> now;
    for (const rc::Node& n : ex.nodes) {
        GameObject* parent = n.parent.empty() ? root : objectOf[n.parent];
        if (!parent || !parent->transform) parent = root;
        auto old = st.parts.find(n.id);
        GameObject* go = old != st.parts.end() ? ByGuid(ed, old->second.guid) : nullptr;
        const Vec3 at = n.at * k;
        bool place = !go || old->second.group != n.group || !Same(old->second.at, at) || !Same(old->second.rot, n.rotation);
        Built b;
        b.group = n.group;
        b.at = at;
        b.rot = n.rotation;
        if (n.group) {
            if (go && go->GetComponent<okay::MeshRenderer>()) { go = nullptr; place = true; }   // was a part: made again as a group
            if (!go) { go = ed.CreateEmpty(LocalName(n)); ++rep.made; }
            if (!go || !go->transform) return Result::Fail(code::Failed, "The group " + n.id + " could not be made.");
        } else {
            auto mesh = made.find(n.id);
            if (mesh != made.end()) {
                okay::MeshRenderer* mr = go ? go->GetComponent<okay::MeshRenderer>() : nullptr;
                if (!mr) {
                    go = ed.CreateCube(LocalName(n));
                    mr = go ? go->GetComponent<okay::MeshRenderer>() : nullptr;
                    if (!mr || !go->transform) return Result::Fail(code::Failed, "The part " + n.id + " could not be made.");
                    ++rep.made;
                } else { ++rep.rebuilt; rep.rebuiltIds.push_back(n.id); }
                mr->mesh = std::move(mesh->second);
                mr->modifiedMesh.reset();
                okay::Color col = base;
                if (const Value* cv = n.spec.Get("color")) if (!okay::automation::ReadColor(*cv, col)) return Bad(n.path + ".color: \"#rrggbb\" or [r, g, b].");
                if (st.colors.IsObject()) {
                    const Value* oc = st.colors.Get(n.id);
                    if (!oc) oc = st.colors.Get(n.name);
                    if (oc && !okay::automation::ReadColor(*oc, col)) return Bad("colors." + n.name + " is \"#rrggbb\".");
                }
                mr->color = col;
                place = true;
            } else if (place) ++rep.moved; else ++rep.kept;
            b.sig = n.signature;
            b.lo = n.lo; b.hi = n.hi;
            b.features = n.features;
        }
        if (go->transform->Parent() != parent->transform) go->transform->SetParent(parent->transform, false);
        if (place) {
            go->transform->localPosition = at;
            go->transform->SetLocalEulerAngles(n.rotation);
            if (!n.group) okay::FitColliders(go, true);
        }
        b.guid = go->Guid();
        objectOf[n.id] = go;
        now[n.id] = std::move(b);
    }
    // Parts the recipe no longer makes.
    std::vector<GameObject*> gone;
    for (const auto& kv : st.parts)
        if (!now.count(kv.first))
            if (GameObject* g = ByGuid(ed, kv.second.guid)) {
                bool under = false;
                for (const auto& o : objectOf) if (o.second == g) under = true;
                if (!under) gone.push_back(g);
            }
    if (!gone.empty()) {
        ed.Select(gone[0]);
        for (std::size_t i = 1; i < gone.size(); ++i) ed.ToggleSelect(gone[i]);
        ed.DeleteSelected();
        rep.removed = (int)gone.size();
    }
    st.parts = std::move(now);
    root->modelRecipe = st.Text();
    ed.Select(root);
    return Result::Ok();
}

/// The model a command names, with its recipe. Null with `refused` set when it has none.
GameObject* RecipeModel(Call& c, EditorState& ed, State& st, Result& refused) {
    Error e;
    GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
    if (!g) { refused = Fail(e); return nullptr; }
    for (GameObject* r = g; r; r = r->transform && r->transform->Parent() ? r->transform->Parent()->gameObject : nullptr)
        if (!r->modelRecipe.empty()) {
            std::string why;
            if (!st.Read(r->modelRecipe, why)) { refused = Result::Fail(code::Failed, "The recipe kept on " + r->name + " could not be read: " + why); return nullptr; }
            return r;
        }
    refused = Result::Fail(code::Refused, g->name + " was not made from a recipe (model.recipe.make makes one that is). model.part.list and model.part.edit work on any model whose faces have part names.");
    return nullptr;
}

Value Round3(const Vec3& v) { return V3(v); }

/// The short answer for a built model: counts, overall size, the parts' names (repeats folded), the values used.
Value Summary(GameObject* root, const State& st, const rc::Expansion& ex, const Report& rep) {
    okay::Bounds all;
    std::vector<GameObject*> stack{root};
    int tris = 0;
    while (!stack.empty()) {
        GameObject* g = stack.back();
        stack.pop_back();
        if (auto* mr = g->GetComponent<okay::MeshRenderer>()) if (!mr->mesh.vertices.empty()) { all.Encapsulate(okay::world::ObjectBounds(*g)); tris += mr->mesh.TriangleCount(); }
        if (g->transform) for (auto* ch : g->transform->Children()) if (ch && ch->gameObject) stack.push_back(ch->gameObject);
    }
    std::map<std::string, int> names;
    std::vector<std::string> order;
    for (const rc::Node& n : ex.nodes) {
        if (!n.parent.empty()) continue;
        if (!names.count(n.name)) order.push_back(n.name);
        ++names[n.name];
    }
    std::string parts;
    for (const std::string& n : order) parts += (parts.empty() ? "" : ", ") + n + (names[n] > 1 ? " x" + std::to_string(names[n]) : std::string());
    Value out = Value::Obj().Set("id", Value::Str(root->Guid())).Set("object", Value::Str(root->Path())).Set("parts", Value::Num(ex.Parts()))
                    .Set("groups", Value::Num((double)(ex.nodes.size() - (std::size_t)ex.Parts()))).Set("triangles", Value::Num(tris))
                    .Set("size", Round3(all.Size())).Set("values", ex.values).Set("seed", Value::Num(st.seed)).Set("made", Value::Num(rep.made))
                    .Set("rebuilt", Value::Num(rep.rebuilt)).Set("kept", Value::Num(rep.kept)).Set("moved", Value::Num(rep.moved)).Set("removed", Value::Num(rep.removed))
                    .Set("text", Value::Str(parts));
    if (!rep.rebuiltIds.empty() && rep.rebuiltIds.size() <= 16) { Value r = Value::Arr(); for (const auto& x : rep.rebuiltIds) r.Push(Value::Str(x)); out.Set("rebuiltParts", std::move(r)); }
    return out;
}

/// Lay the options a make or an edit may give (values, seed, vary) over a model's state.
bool ReadMakeOptions(Call& c, State& st, bool editing, std::string& why) {
    if (const Value* v = c.Get("values")) {
        if (!v->IsObject()) { why = "'values' is an object: {\"parameter\": value}."; return false; }
        if (!editing) st.values = Value::Obj();
        for (const auto& kv : v->object) {
            if (kv.second.IsNull()) { auto& o = st.values.object; o.erase(std::remove_if(o.begin(), o.end(), [&](const std::pair<std::string, Value>& x) { return x.first == kv.first; }), o.end()); }
            else st.values.Set(kv.first, kv.second);
        }
    }
    if (c.Has("seed")) {
        const Value* s = c.Get("seed");
        if (!s->IsNumber() || s->number < 0 || s->number > 4294967295.0 || s->number != std::floor(s->number)) { why = "'seed' is a whole number from 0."; return false; }
        st.seed = (std::uint32_t)s->number;
        st.vary = true;
    }
    if (const Value* v = c.Get("vary")) { if (!v->IsBool()) { why = "'vary' is true or false."; return false; } st.vary = v->boolean; }
    return true;
}

// ---- model.recipe.* -------------------------------------------------------------------------------------------------------

Result Make(Call& c, EditorState& ed) { return MakeRecipeModel(c, ed, nullptr, nullptr); }

/// model.recipe.run: work a recipe out and build its parts' meshes without putting anything in the scene.
Result Run(Call& c, EditorState& ed) {
    Value recipe;
    std::string why;
    if (!RecipeArg(ed, c.Get("recipe"), recipe, why)) return Bad(why);
    State st;
    st.recipe = recipe;
    if (!ReadMakeOptions(c, st, false, why)) return Bad(why);
    std::map<std::string, int> tris;
    rc::Options opt;
    opt.values = st.values;
    opt.seed = st.seed;
    opt.vary = st.vary;
    opt.library = [&ed](const std::string& n, Value& out) { return ProjectRecipe(ed, n, out); };
    opt.build = [&](const rc::Node& n, Vec3& lo, Vec3& hi, std::string& err) {
        Mesh m;
        const Result r = PartMesh(n, 1.0f, m);
        if (!r.ok) { err = r.error.message; return false; }
        m.Bounds(lo, hi);
        tris[n.id] = m.TriangleCount();
        return true;
    };
    const rc::Expansion ex = rc::Expand(recipe, opt);
    if (!ex.ok) return Result::Fail(code::InvalidParams, "The recipe is wrong at " + ex.problem.Text(), Value::Obj().Set("path", Value::Str(ex.problem.path)).Set("problem", Value::Str(ex.problem.message)));
    Value parts = Value::Arr();
    int total = 0;
    const bool full = c.Bool("full", false);
    for (const rc::Node& n : ex.nodes) {
        if (!n.group) total += tris[n.id];
        if (!full && parts.array.size() >= 64) continue;
        Value row = Value::Obj().Set("id", Value::Str(n.id));
        if (n.group) row.Set("uses", Value::Str(n.recipe));
        else row.Set("size", V3(n.hi - n.lo)).Set("triangles", Value::Num(tris[n.id]));
        row.Set("at", V3(n.at));
        if (n.rotation.x != 0 || n.rotation.y != 0 || n.rotation.z != 0) row.Set("rotation", V3(n.rotation));
        if (full && !n.group) row.Set("spec", n.spec);
        parts.Push(std::move(row));
    }
    return Result::Ok(Value::Obj().Set("ok", Value::Boolean(true)).Set("name", Value::Str(ex.name)).Set("parts", Value::Num(ex.Parts()))
                          .Set("triangles", Value::Num(total)).Set("values", ex.values).Set("list", std::move(parts)));
}

Result Edit(Call& c, EditorState& ed) {
    State st;
    Result refused;
    GameObject* root = RecipeModel(c, ed, st, refused);
    if (!root) return refused;
    std::string why;
    if (c.Has("recipe")) {
        Value recipe;
        if (!RecipeArg(ed, c.Get("recipe"), recipe, why)) return Bad(why);
        st.recipe = recipe;
    }
    if (!ReadMakeOptions(c, st, true, why)) return Bad(why);
    // "node": {"seat": {fields}} lays fields over every top-level part node with that name.
    if (const Value* nodes = c.Get("node")) {
        if (!nodes->IsObject()) return Bad("'node' is {\"part name\": {fields to change}}.");
        Value* parts = nullptr;
        for (auto& kv : st.recipe.object) if (kv.first == "parts") parts = &kv.second;
        if (!parts || !parts->IsArray()) return Bad("The recipe has no parts list.");
        for (const auto& kv : nodes->object) {
            if (!kv.second.IsObject()) return Bad("node." + kv.first + " is an object of fields.");
            bool found = false;
            for (Value& n : parts->array) {
                const Value* nm = n.Get("name");
                if (!nm || nm->string != kv.first) continue;
                found = true;
                for (const auto& f : kv.second.object) {
                    if (f.second.IsNull()) { auto& o = n.object; o.erase(std::remove_if(o.begin(), o.end(), [&](const std::pair<std::string, Value>& x) { return x.first == f.first; }), o.end()); }
                    else n.Set(f.first, f.second);
                }
            }
            if (!found) return Result::Fail(code::NotFound, "The recipe has no part called '" + kv.first + "' at its top level.");
        }
    }
    const std::string busy = ShapeEditingRefusal(root);
    if (!busy.empty()) return Result::Fail(code::Refused, busy);
    Report rep;
    rc::Expansion ex;
    const Result r = BuildInto(c, ed, root, st, root->name, rep, ex);
    if (!r.ok) return r;
    return Result::Ok(Summary(root, st, ex, rep));
}

Result List(Call& c, EditorState& ed) {
    Value rows = Value::Arr();
    const std::string filter = rc::WordKey(c.Str("filter", ""));
    auto add = [&](const std::string& id, const Value& recipe, const char* from) {
        if (!filter.empty() && rc::WordKey(id).find(filter) == std::string::npos) return;
        const Value d = rc::Describe(recipe);
        std::string params;
        if (const Value* ps = d.Get("params")) for (const Value& p : ps->array) params += (params.empty() ? "" : ", ") + p.Get("id")->string;
        Value row = Value::Obj().Set("id", Value::Str(id)).Set("from", Value::Str(from)).Set("params", Value::Str(params));
        if (const Value* a = d.Get("about")) row.Set("about", *a);
        rows.Push(std::move(row));
    };
    const std::string dir = RecipeFolder(ed);
    std::error_code ec;
    if (!dir.empty() && std::filesystem::is_directory(std::filesystem::u8path(dir), ec)) {
        std::vector<std::string> files;
        for (const auto& f : std::filesystem::directory_iterator(std::filesystem::u8path(dir), ec))
            if (f.path().extension() == ".okayrecipe") files.push_back(f.path().stem().generic_u8string());
        std::sort(files.begin(), files.end());
        for (const std::string& f : files) { Value r; if (ProjectRecipe(ed, f, r)) add(f, r, "project"); }
    }
    for (const rc::Builtin& b : rc::Builtins()) { Value r; if (rc::FindBuiltin(b.id, r)) add(b.id, r, "built-in"); }
    return Result::Ok(Value::Obj().Set("recipes", std::move(rows))
                          .Set("note", Value::Str("model.recipe.describe with 'recipe' gives one recipe's parameters; model.recipe.make makes it. Guided templates (model.template.list) can be parts of a recipe: {\"template\": \"furniture\", \"start\": \"chair\"}.")));
}

Result Save(Call& c, EditorState& ed) {
    Value recipe;
    std::string why;
    std::string name = c.Str("name");
    if (c.Has("object")) {
        State st;
        Result refused;
        GameObject* root = RecipeModel(c, ed, st, refused);
        if (!root) return refused;
        recipe = st.recipe;
        if (name.empty()) name = root->name;
    } else if (!RecipeArg(ed, c.Get("recipe"), recipe, why)) return Bad(why);
    if (name.empty()) if (const Value* n = recipe.Get("name")) if (n->IsString()) name = n->string;
    if (FileKey(name).empty()) return Bad("Give the recipe a 'name'.");
    // A recipe that does not work out is not saved.
    rc::Options opt;
    opt.library = [&ed](const std::string& n, Value& out) { return ProjectRecipe(ed, n, out); };
    const rc::Expansion ex = rc::Expand(recipe, opt);
    if (!ex.ok) return Result::Fail(code::InvalidParams, "The recipe is wrong at " + ex.problem.Text(), Value::Obj().Set("path", Value::Str(ex.problem.path)).Set("problem", Value::Str(ex.problem.message)));
    const std::string dir = RecipeFolder(ed);
    if (dir.empty()) return Result::Fail(code::Unavailable, "No project or saved scene is open, so there is nowhere to save a recipe.");
    const std::string file = (std::filesystem::u8path(dir) / (FileKey(name) + ".okayrecipe")).generic_u8string();
    std::string err;
    if (!okay::automation::WriteAssetText(c, file, okay::json::Write(recipe, 1), &err)) return Result::Fail(code::Failed, err);
    return Result::Ok(Value::Obj().Set("file", Value::Str(file)).Set("name", Value::Str(FileKey(name))).Set("parts", Value::Num(ex.Parts())));
}

Result Describe(Call& c, EditorState& ed) {
    if (c.Has("object")) {
        State st;
        Result refused;
        GameObject* root = RecipeModel(c, ed, st, refused);
        if (!root) return refused;
        Value out = rc::Describe(st.recipe);
        out.Set("object", Value::Str(root->Path())).Set("values", st.values).Set("seed", Value::Num(st.seed)).Set("vary", Value::Boolean(st.vary));
        if (!st.overrides.object.empty()) out.Set("overrides", st.overrides);
        int parts = 0, features = 0;
        for (const auto& kv : st.parts) if (!kv.second.group) { ++parts; features += (int)kv.second.features.size(); }
        out.Set("partsBuilt", Value::Num(parts)).Set("features", Value::Num(features));
        if (c.Bool("full", false)) out.Set("recipe", st.recipe);
        return Result::Ok(std::move(out));
    }
    Value recipe;
    std::string why;
    if (!RecipeArg(ed, c.Get("recipe"), recipe, why)) return Bad(why);
    Value out = rc::Describe(recipe);
    if (c.Bool("full", false)) out.Set("recipe", recipe);
    return Result::Ok(std::move(out));
}

// ---- model.part.* ---------------------------------------------------------------------------------------------------------

/// The mesh objects at or under `g`.
void MeshObjects(GameObject* g, std::vector<GameObject*>& out) {
    if (!g || g->IsDestroyed()) return;
    if (auto* mr = g->GetComponent<okay::MeshRenderer>()) if (!mr->mesh.vertices.empty()) out.push_back(g);
    if (g->transform) for (auto* ch : g->transform->Children()) if (ch) MeshObjects(ch->gameObject, out);
}

/// The model's root for the part commands: the object with the recipe above it, else the object itself.
GameObject* ModelRoot(GameObject* g) {
    for (GameObject* r = g; r; r = r->transform && r->transform->Parent() ? r->transform->Parent()->gameObject : nullptr)
        if (!r->modelRecipe.empty()) return r;
    return g;
}

struct PartHit { GameObject* go; std::vector<int> tris; bool whole; };

/// Every face of part `name` (or of parts under it) on the model's mesh objects.
std::vector<PartHit> FindPart(GameObject* root, const std::string& name) {
    std::vector<GameObject*> objs;
    MeshObjects(root, objs);
    std::vector<PartHit> out;
    for (GameObject* g : objs) {
        const Mesh& m = g->GetComponent<okay::MeshRenderer>()->mesh;
        if (!m.HasParts()) continue;
        PartHit h{g, {}, false};
        for (int t = 0; t < m.TriangleCount(); ++t) if (rc::IdUnder(m.PartNameOf(t), name)) h.tris.push_back(t);
        h.whole = (int)h.tris.size() == m.TriangleCount();
        if (!h.tris.empty()) out.push_back(std::move(h));
    }
    return out;
}

Result PartList(Call& c, EditorState& ed) {
    Error e;
    GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
    if (!g) return Fail(e);
    GameObject* root = ModelRoot(g);
    std::vector<GameObject*> objs;
    MeshObjects(root, objs);
    // Per part: faces and the box in the root's space.
    struct Row { int tris = 0; okay::Bounds box; bool boxSet = false; std::string object; };
    std::map<std::string, Row> rows;
    std::vector<std::string> order;
    int unnamed = 0;
    okay::Bounds all;
    for (GameObject* o : objs) {
        const Mesh& m = o->GetComponent<okay::MeshRenderer>()->mesh;
        for (int t = 0; t < m.TriangleCount(); ++t) {
            std::string name = m.PartNameOf(t);
            if (name.empty()) { ++unnamed; continue; }
            if (!rows.count(name)) order.push_back(name);
            Row& r = rows[name];
            ++r.tris;
            r.object = o->name;
            for (int k = 0; k < 3; ++k) {
                const Vec3 w = root->transform->InverseTransformPoint(o->transform->TransformPoint(m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]]));
                if (!r.boxSet) { r.box = okay::Bounds(w, Vec3{0, 0, 0}); r.boxSet = true; } else r.box.Encapsulate(w);
                all.Encapsulate(w);
            }
        }
    }
    const Vec3 foot{all.center.x, all.Min().y, all.center.z};
    Value parts = Value::Arr();
    const std::size_t max = (std::size_t)std::max(1.0, std::min(256.0, c.Num("max", 64)));
    for (const std::string& n : order) {
        if (parts.array.size() >= max) break;
        const Row& r = rows[n];
        parts.Push(Value::Obj().Set("part", Value::Str(n)).Set("faces", Value::Num(r.tris)).Set("size", V3(r.box.Size())).Set("middle", V3(r.box.center - foot)).Set("object", Value::Str(r.object)));
    }
    Value out = Value::Obj().Set("object", Value::Str(root->Path())).Set("count", Value::Num((double)order.size())).Set("parts", std::move(parts))
                    .Set("unnamedFaces", Value::Num(unnamed)).Set("recipe", Value::Boolean(!root->modelRecipe.empty()));
    if (order.size() > max) out.Set("note", Value::Str("Only the first " + std::to_string(max) + " parts are listed; ask with a larger max."));
    return Result::Ok(std::move(out));
}

Result PartName(Call& c, EditorState& ed) {
    GameObject* g = nullptr;
    Result refused;
    okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
    if (!mr) return refused;
    const std::string name = c.Str("name");
    if (name.empty() || name.find_first_of(".#") != std::string::npos) return Bad("'name' is the part's name (no . or #); a / makes it a part of another (\"leg/front\").");
    std::vector<int> tris;
    std::string why;
    if (c.Has("faces")) { if (!ReadInts(c.Get("faces"), "faces", tris, why)) return Bad(why); }
    else if (const Value* p = c.Get("pick")) {
        om::FaceRule rule;
        if (!ReadRule(*p, rule, why)) return Bad(why);
        tris = om::PickFaces(mr->mesh, rule, nullptr, &why);
        if (!why.empty()) return Bad(why);
    } else for (int t = 0; t < mr->mesh.TriangleCount(); ++t) tris.push_back(t);
    if (tris.empty()) return Result::Fail(code::NotFound, "No faces were given or picked.");
    const int changed = mr->mesh.AssignPart(tris, name);
    MeshChanged(mr, g);
    return Result::Ok(Value::Obj().Set("part", Value::Str(name)).Set("faces", Value::Num((double)tris.size())).Set("changed", Value::Num(changed)));
}

Result PartSelect(Call& c, EditorState& ed) {
    Error e;
    GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
    if (!g) return Fail(e);
    const std::string part = c.Str("part");
    std::vector<PartHit> hits = FindPart(ModelRoot(g), part);
    if (hits.empty()) return Result::Fail(code::NotFound, "No faces are in a part called '" + part + "' (model.part.list lists the parts).");
    Value objs = Value::Arr();
    std::size_t total = 0;
    for (const PartHit& h : hits) {
        total += h.tris.size();
        objs.Push(Value::Obj().Set("object", Value::Str(h.go->Path())).Set("faces", IntsJson(h.tris, 400)).Set("count", Value::Num((double)h.tris.size())).Set("whole", Value::Boolean(h.whole)));
    }
    ed.Select(hits[0].go);
    return Result::Ok(Value::Obj().Set("part", Value::Str(part)).Set("objects", std::move(objs)).Set("faces", Value::Num((double)total))
                          .Set("note", Value::Str("model.apply takes these faces, or the pick rule {\"part\": \"" + part + "\"} on its object.")));
}

Result PartEdit(Call& c, EditorState& ed) {
    Error e;
    GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
    if (!g) return Fail(e);
    GameObject* root = ModelRoot(g);
    const std::string part = c.Str("part");
    if (part.empty()) return Bad("'part' is the part's name (model.part.list).");
    const bool remove = c.Bool("remove", false);
    const Value* replace = c.Get("replace");
    // A recipe model: removing or replacing a part is kept in the recipe (a later change keeps it), and its part is rebuilt.
    if ((remove || replace) && !root->modelRecipe.empty()) {
        State st;
        std::string why;
        if (!st.Read(root->modelRecipe, why)) return Result::Fail(code::Failed, "The recipe could not be read: " + why);
        Value ov = st.overrides.Get(part) ? *st.overrides.Get(part) : Value::Obj();
        if (remove) ov.Set("remove", Value::Boolean(true));
        else {
            if (!replace->IsObject()) return Bad("'replace' is the part's new fields, as in a recipe: {\"shape\": \"cylinder\", \"radius\": 0.03}.");
            Value set = ov.Get("set") ? *ov.Get("set") : Value::Obj();
            for (const auto& kv : replace->object) set.Set(kv.first, kv.second);
            ov.Set("set", std::move(set));
        }
        st.overrides.Set(part, std::move(ov));
        Report rep;
        rc::Expansion ex;
        const Result r = BuildInto(c, ed, root, st, root->name, rep, ex);
        if (!r.ok) return r;
        return Result::Ok(Summary(root, st, ex, rep));
    }
    if (replace) return Result::Fail(code::Refused, "Replacing a part needs a model made from a recipe; on other models remove the part and make the new one.");
    std::vector<PartHit> hits = FindPart(root, part);
    if (hits.empty()) return Result::Fail(code::NotFound, "No faces are in a part called '" + part + "' (model.part.list lists the parts).");
    for (const PartHit& h : hits) { const std::string busy = ShapeEditingRefusal(h.go); if (!busy.empty()) return Result::Fail(code::Refused, busy); }
    if (remove) {
        int faces = 0;
        for (PartHit& h : hits) {
            auto* mr = h.go->GetComponent<okay::MeshRenderer>();
            faces += (int)h.tris.size();
            mr->mesh.DeleteFaces(h.tris);
            MeshChanged(mr, h.go);
        }
        return Result::Ok(Value::Obj().Set("part", Value::Str(part)).Set("removed", Value::Num(faces)));
    }
    Vec3 move{0, 0, 0}, turn{0, 0, 0}, scale{1, 1, 1};
    if (c.Has("move") && !ReadVec3(c.Get("move"), move)) return Bad("'move' is [x, y, z] in metres.");
    if (c.Has("rotate") && !ReadVec3(c.Get("rotate"), turn)) return Bad("'rotate' is [x, y, z] in degrees.");
    if (const Value* s = c.Get("scale")) {
        double k = 0;
        if (FiniteNumber(s, k)) scale = Vec3{(float)k, (float)k, (float)k};
        else if (!ReadVec3(s, scale)) return Bad("'scale' is a number or [x, y, z].");
        if (scale.x <= 0 || scale.y <= 0 || scale.z <= 0) return Bad("'scale' is above 0.");
    }
    // The part's box in the root's space: the pivot (its middle, or the middle of its bottom) and the size a "size" asks for.
    okay::Bounds box;
    bool set = false;
    for (const PartHit& h : hits) {
        const Mesh& m = h.go->GetComponent<okay::MeshRenderer>()->mesh;
        for (int t : h.tris)
            for (int k = 0; k < 3; ++k) {
                const Vec3 w = root->transform->InverseTransformPoint(h.go->transform->TransformPoint(m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]]));
                if (!set) { box = okay::Bounds(w, Vec3{0, 0, 0}); set = true; } else box.Encapsulate(w);
            }
    }
    if (const Value* sz = c.Get("size")) {
        if (!sz->IsObject()) return Bad("'size' is {\"x\": width, \"y\": height, \"z\": depth}, any of them, in metres.");
        const Vec3 now = box.Size();
        const char* axes[3] = {"x", "y", "z"};
        for (int a = 0; a < 3; ++a)
            if (const Value* v = sz->Get(axes[a])) {
                double want = 0;
                if (!FiniteNumber(v, want) || want <= 0) return Bad(std::string("size.") + axes[a] + " is a length above 0.");
                if (now[a] < 1e-6f) return Bad(std::string("The part has no size along ") + axes[a] + " to change.");
                scale[a] *= (float)(want / now[a]);
            }
    }
    const std::string about = c.Str("about", "centre");
    if (about != "centre" && about != "center" && about != "bottom" && about != "top") return Bad("'about' is centre, bottom or top.");
    Vec3 pivotRoot = box.center;
    if (about == "bottom") pivotRoot.y = box.Min().y;
    if (about == "top") pivotRoot.y = box.Max().y;
    const okay::Quat q = okay::Quat::Euler(turn).Normalized();
    int moved = 0;
    for (PartHit& h : hits) {
        auto* mr = h.go->GetComponent<okay::MeshRenderer>();
        // Work in the root's space and carry the result back into the object's own (the object may be turned or scaled).
        Mesh& m = mr->mesh;
        std::vector<char> done(m.vertices.size(), 0);
        for (int t : h.tris)
            for (int k = 0; k < 3; ++k) {
                const std::size_t v = (std::size_t)m.triangles[(std::size_t)t * 3 + k];
                if (done[v]) continue;
                done[v] = 1;
                const Vec3 w = root->transform->InverseTransformPoint(h.go->transform->TransformPoint(m.vertices[v]));
                const Vec3 d = w - pivotRoot;
                const Vec3 nw = pivotRoot + q * Vec3{d.x * scale.x, d.y * scale.y, d.z * scale.z} + move;
                m.vertices[v] = h.go->transform->InverseTransformPoint(root->transform->TransformPoint(nw));
                ++moved;
            }
        if (m.HasNormals()) m.ComputeAutoSmoothNormals(40.0f);
        MeshChanged(mr, h.go);
    }
    return Result::Ok(Value::Obj().Set("part", Value::Str(part)).Set("corners", Value::Num(moved)).Set("objects", Value::Num((double)hits.size()))
                          .Set("note", Value::Str(root->modelRecipe.empty() ? "" : "A recipe change that rebuilds this part puts it back where the recipe says.")));
}

// ---- model.feature.* ------------------------------------------------------------------------------------------------------

Result FeatureList(Call& c, EditorState& ed) {
    State st;
    Result refused;
    GameObject* root = RecipeModel(c, ed, st, refused);
    if (!root) return refused;
    // Work it out (no meshes built) for each feature's op and settings.
    rc::Options opt;
    opt.values = st.values; opt.seed = st.seed; opt.vary = st.vary; opt.overrides = st.overrides;
    opt.library = [&ed](const std::string& n, Value& out) { return ProjectRecipe(ed, n, out); };
    const rc::Expansion ex = rc::Expand(st.recipe, opt);
    if (!ex.ok) return Result::Fail(code::Failed, "The recipe no longer works out: " + ex.problem.Text());
    const std::string only = c.Str("part");
    Value rows = Value::Arr();
    for (const rc::Node& n : ex.nodes) {
        if (n.group || n.features.empty() || (!only.empty() && !rc::IdUnder(n.id, only))) continue;
        const Value* ops = n.spec.Get("ops");
        for (std::size_t i = 0; i < n.features.size() && rows.array.size() < 128; ++i) {
            Value row = Value::Obj().Set("part", Value::Str(n.id)).Set("feature", Value::Str(n.features[i]));
            if (ops && i < ops->array.size()) {
                if (const Value* op = ops->array[i].Get("op")) row.Set("op", *op);
                if (const Value* a = ops->array[i].Get("args")) row.Set("args", *a);
            }
            rows.Push(std::move(row));
        }
    }
    return Result::Ok(Value::Obj().Set("object", Value::Str(root->Path())).Set("features", std::move(rows)));
}

Result FeatureChange(Call& c, EditorState& ed, bool remove) {
    State st;
    Result refused;
    GameObject* root = RecipeModel(c, ed, st, refused);
    if (!root) return refused;
    const std::string part = c.Str("part"), feature = c.Str("feature");
    if (part.empty() || feature.empty()) return Bad("Give 'part' (a part's id, or a name such as \"leg\" for every leg) and 'feature' (model.feature.list).");
    bool known = false;
    for (const auto& kv : st.parts) if (rc::IdUnder(kv.first, part)) for (const auto& f : kv.second.features) known |= f == feature;
    if (!known) return Result::Fail(code::NotFound, "No part '" + part + "' has a feature '" + feature + "' (model.feature.list lists them).");
    Value ov = st.overrides.Get(part) ? *st.overrides.Get(part) : Value::Obj();
    Value fs = ov.Get("features") ? *ov.Get("features") : Value::Obj();
    if (remove) fs.Set(feature, Value());
    else {
        const Value* args = c.Get("args");
        if (!args || !args->IsObject()) return Bad("'args' is the feature's settings to change: {\"end_scale\": 0.6}.");
        Value merged = fs.Get(feature) && fs.Get(feature)->IsObject() ? *fs.Get(feature) : Value::Obj();
        for (const auto& kv : args->object) merged.Set(kv.first, kv.second);
        fs.Set(feature, std::move(merged));
    }
    ov.Set("features", std::move(fs));
    st.overrides.Set(part, std::move(ov));
    Report rep;
    rc::Expansion ex;
    const Result r = BuildInto(c, ed, root, st, root->name, rep, ex);
    if (!r.ok) return r;
    return Result::Ok(Summary(root, st, ex, rep));
}

const okay::automation::Param kRecipeArg = Arg("recipe", ParamType::Any,
    "The recipe: {name, kind, params: {id: default | {default, min, max, type: number|int|bool|choice, choices, vary, about}}, vars: {id: expression}, "
    "parts: [{name, shape (box, cylinder, sphere, cone, prism, stairs, lathe, outline, pipe, or from curves: loft, sweep, revolve, patch, skin) with its sizes (width, height, depth, radius, sides, rings, steps, points; size: [w, h, d]; for curve shapes the fields model.shape takes: sections, path, profile, twist, scales, from, to, bottom, top, left, right, joints, bones ...) "
    "or template (a guided template, with start, values, designs), at: [x, y, z] (the middle of its box, or its bottom with pivot: bottom, from the model's foot; +y up, front +z), rotation, on (rest on an earlier part), "
    "color, smooth, ops (model.apply steps, each with an id: its features), repeat (a count, {count, as}, {values, as}, or a list of those), if (a condition), "
    "use (another recipe) with {its values}}], recipes: {name: recipe}, constraints: [{kind: distance|gap|on_top|centred|symmetric|aligned|equal|ratio|height|range, a, b, axis, value, min, max, side, measure}] (kept true over the top-level parts each time the recipe is worked out; a set that cannot be met is refused)}. Numbers may be expressions over the params, vars, the repeat's variable (i) and earlier parts (seat.top, seat.x, leg.height): "
    "+ - * / %, min, max, abs, floor, round, sqrt, sin, cos (degrees), clamp, lerp, if(c, a, b), rand(lo, hi) (from the seed and the part). In ops and template values only a string starting with = is an expression. "
    "Or a recipe's name (model.recipe.list).");

} // namespace

/// model.recipe.make, and model.build's parts list or recipe: make the model, its recipe kept on its root. `recipe` null
/// reads the call's "recipe".
Result MakeRecipeModel(Call& c, EditorState& ed, const Value* recipe, GameObject** made) {
    State st;
    std::string why;
    if (recipe) st.recipe = *recipe;
    else if (!RecipeArg(ed, c.Get("recipe"), st.recipe, why)) return Bad(why);
    if (!ReadMakeOptions(c, st, false, why)) return Bad(why);
    if (c.Has("scale")) {
        const Value* s = c.Get("scale");
        if (!s->IsNumber() || !(s->number >= 0.01 && s->number <= 100)) return Bad("scale is 0.01 to 100.");
        st.scale = s->number;
    }
    if (const Value* col = c.Get("color")) { okay::Color tmp; if (!okay::automation::ReadColor(*col, tmp)) return Bad("color is \"#rrggbb\" or [r, g, b] with parts from 0 to 1."); st.color = *col; }
    if (const Value* cs = c.Get("colors")) { if (!cs->IsObject()) return Bad("colors is {\"part name\": \"#rrggbb\"}."); st.colors = *cs; }
    GameObject* parent = nullptr;
    if (c.Has("parent")) {
        Error e;
        parent = okay::automation::FindObject(ed.scene(), c.Str("parent"), e);
        if (!parent) return Fail(e);
    }
    GameObject* root = nullptr;
    Report rep;
    rc::Expansion ex;
    Result r = BuildInto(c, ed, root, st, c.Str("name"), rep, ex);
    if (!r.ok) return r;
    if (parent && parent->transform) root->transform->SetParent(parent->transform, false);
    if (c.Has("position")) { float f[3]; c.Vec("position", f); root->transform->localPosition = Vec3{f[0], f[1], f[2]}; }
    else if (!parent) ed.SettleSpawn(root);
    if (c.Has("rotation")) { float f[3]; c.Vec("rotation", f); root->transform->SetLocalEulerAngles(Vec3{f[0], f[1], f[2]}); }
    ed.Select(root);
    if (made) *made = root;
    return Result::Ok(Summary(root, st, ex, rep));
}

void modelkit::AddModelRecipeCommands(ModelCommandAdder& r) {
    const auto valuesArg = Arg("values", ParamType::Object, "The recipe's parameters: {\"seat_h\": 0.5, \"arms\": true, \"legs\": \"round\"} (model.recipe.describe lists them).");
    const auto seedArg = Arg("seed", ParamType::Integer, "Vary it: each parameter with a 'vary' moves within it, and rand() draws, from this number and each part's id (the same seed, the same model).");
    r.Add(EditorCommand("model.recipe.make", "Make a whole model from a recipe in ONE call and one undo step: a part graph with parameters, expressions, repeats, conditions, other recipes as parts and seeded variation (or a recipe's name). Each part is its own object with its id on its faces; the recipe stays on the model, so model.recipe.edit changes it later and rebuilds only the parts that change. The answer is short: counts, size, the values used.",
              {kRecipeArg, valuesArg, seedArg,
               Arg("vary", ParamType::Boolean, "Move the parameters that have a 'vary' even without a seed (seed 1). A seed turns it on."),
               Arg("name", ParamType::String, "What to call the model's object (default: the recipe's name)."),
               Arg("position", ParamType::Vec3, "Where the model's foot goes; default: on clear ground near the view."),
               Arg("rotation", ParamType::Vec3, "Turn the model as a whole: [x, y, z] in degrees."),
               Arg("parent", ParamType::String, "An object to put the model under."),
               Arg("scale", ParamType::Number, "Sizes and places multiplied by this, from 0.01 to 100 (default 1)."),
               Arg("color", ParamType::Any, "A colour (\"#rrggbb\") for every part whose node has none."),
               Arg("colors", ParamType::Object, "Colours by a part's name or id, laid over the recipe's: {\"seat\": \"#aa3333\"}.")},
              "{id, object, parts, groups, triangles, size, values, seed, made, text}", flag::Undoable,
              [](Call& c, EditorState& ed) { return Make(c, ed); }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}, "Make From Recipe"));

    r.Add(EditorCommand("model.recipe.run", "Work a recipe out and build its parts without putting anything in the scene: each part's id, size, place and triangles, or where the recipe is wrong (the path to the bad field). Check a recipe before model.recipe.make.",
              {kRecipeArg, valuesArg, seedArg, Arg("vary", ParamType::Boolean, "As model.recipe.make."),
               Arg("full", ParamType::Boolean, "Every part (not only the first 64) with its worked-out fields.")},
              "{ok, name, parts, triangles, values, list: [{id, size, at, rotation, triangles, uses}]}", 0,
              [](Call& c, EditorState& ed) { return Run(c, ed); }, {code::InvalidParams, code::NotFound, code::Failed}));

    r.Add(EditorCommand("model.recipe.edit", "Change a model made from a recipe and rebuild only the parts that change (the others, and what was done to them by hand, stay): new values, a new seed, one part node's fields, or a whole new recipe. One undo step; nothing changes when the change is wrong.",
              {kObject, valuesArg, seedArg, Arg("vary", ParamType::Boolean, "Turn the seeded variation on or off."),
               Arg("node", ParamType::Object, "Fields to change on part nodes by name: {\"seat\": {\"color\": \"#aa3333\", \"size\": [0.5, 0.04, 0.45]}}; null removes a field."),
               Arg("recipe", ParamType::Any, "A whole new recipe (or a name) in place of the stored one.")},
              "{id, object, parts, rebuilt, kept, moved, removed, rebuiltParts, size, values, text}", flag::Undoable,
              [](Call& c, EditorState& ed) { return Edit(c, ed); }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}, "Edit Recipe"));

    r.Add(EditorCommand("model.recipe.list", "The recipes there are: the project's (Assets/Recipes) and the built-in ones, each with its parameters in a line.",
              {Arg("filter", ParamType::String, "Only ids that contain this.")},
              "{recipes: [{id, from, about, params}], note}", 0, [](Call& c, EditorState& ed) { return List(c, ed); }, {code::NotFound}));

    r.Add(EditorCommand("model.recipe.save", "Save a recipe in the project (Assets/Recipes/<name>.okayrecipe) so it can be made again by name and used inside other recipes: a recipe given, or the one a model was made from. A recipe that does not work out is not saved.",
              {Arg("object", ParamType::String, "A model made from a recipe."), Arg("recipe", ParamType::Any, "Or the recipe itself."),
               Arg("name", ParamType::String, "Its name (default: the recipe's or the model's).")},
              "{file, name, parts}", flag::Undoable, [](Call& c, EditorState& ed) { return Save(c, ed); }, {code::InvalidParams, code::NotFound, code::Failed, code::Unavailable}));

    r.Add(EditorCommand("model.recipe.describe", "A recipe in short: its parameters (kind, default, range, choices), its parts and the recipes it uses; for a model, also the values and seed it was made with and its edits.",
              {Arg("object", ParamType::String, "A model made from a recipe."), Arg("recipe", ParamType::Any, "Or a recipe, or a recipe's name."),
               Arg("full", ParamType::Boolean, "Also the whole recipe.")},
              "{name, about, kind, params: [{id, kind, default, min, max, choices, vary, about}], parts, uses, values, seed}", 0,
              [](Call& c, EditorState& ed) { return Describe(c, ed); }, {code::InvalidParams, code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.part.list", "The named parts of a model (each face's part, Mesh::triPart): name, faces, size and middle from the model's foot, and which object holds it. Works on any model whose faces have part names (recipes, guided templates, model.part.name).",
              {kObject, ArgDefault("max", ParamType::Integer, "How many parts at most (1 to 256).", Value::Num(64))},
              "{object, count, parts: [{part, faces, size, middle, object}], unnamedFaces, recipe}", 0,
              [](Call& c, EditorState& ed) { return PartList(c, ed); }, {code::NotFound}));

    r.Add(EditorCommand("model.part.name", "Name a part: put faces (given, picked by a rule, or the whole object) in a named part, so the part commands, pick rules and model.measure find it.",
              {kObject, Arg("name", ParamType::String, "The part's name, such as \"handle\" or \"leg/front\".", true),
               Arg("faces", ParamType::Array, "Triangle numbers (model.faces)."), Arg("pick", ParamType::Object, "Or a pick rule (as model.apply's).")},
              "{part, faces, changed}", flag::Undoable, [](Call& c, EditorState& ed) { return PartName(c, ed); }, {code::InvalidParams, code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.part.select", "The faces of one named part (or of the parts under a name: \"leg\" is every leg), per object, to give to model.apply; the object holding it is selected.",
              {kObject, Arg("part", ParamType::String, "The part's name or id.", true)},
              "{part, objects: [{object, faces, count, whole}], faces, note}", 0, [](Call& c, EditorState& ed) { return PartSelect(c, ed); }, {code::NotFound}));

    r.Add(EditorCommand("model.part.edit", "Change one named part and nothing else: move, turn or scale it (about its middle, bottom or top), set its size, remove it, or (on a recipe model) replace its shape or settings. On a recipe model removing and replacing are kept in the recipe and only that part is rebuilt.",
              {kObject, Arg("part", ParamType::String, "The part's name or id (\"backrest\", \"leg/2\", \"leg\" for every leg).", true),
               Arg("move", ParamType::Vec3, "Move it by [x, y, z] metres."), Arg("rotate", ParamType::Vec3, "Turn it by [x, y, z] degrees about its pivot."),
               Arg("scale", ParamType::Any, "Scale it: a number or [x, y, z]."),
               Arg("size", ParamType::Object, "Make it this size: {\"y\": 0.5} (any of x, y, z, in metres)."),
               ArgChoice("about", {"centre", "bottom", "top"}, "The pivot for turning and scaling: the middle of its box, or the middle of its bottom or top.", "centre"),
               Arg("remove", ParamType::Boolean, "Remove the part."),
               Arg("replace", ParamType::Object, "Recipe models: new fields for this one part, as in a recipe ({\"shape\": \"cylinder\", \"radius\": 0.02}).")},
              "{part, corners, objects} or the recipe answer", flag::Undoable, [](Call& c, EditorState& ed) { return PartEdit(c, ed); },
              {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.feature.list", "The features of a recipe model: each part's ops steps by id (a taper, a hole, a bevel), with their settings.",
              {kObject, Arg("part", ParamType::String, "Only this part (or the parts under this name).")},
              "{object, features: [{part, feature, op, args}]}", 0, [](Call& c, EditorState& ed) { return FeatureList(c, ed); }, {code::NotFound, code::Refused, code::Failed}));

    r.Add(EditorCommand("model.feature.set", "Change one feature's settings on a recipe model and rebuild only the parts it is on (\"leg\" for every leg, \"leg/2\" for one).",
              {kObject, Arg("part", ParamType::String, "The part's id or a name for every part under it.", true), Arg("feature", ParamType::String, "The feature's id.", true),
               Arg("args", ParamType::Object, "The settings to change, as the op's: {\"end_scale\": 0.6}.", true)},
              "{id, object, parts, rebuilt, kept, rebuiltParts, ...}", flag::Undoable, [](Call& c, EditorState& ed) { return FeatureChange(c, ed, false); },
              {code::InvalidParams, code::NotFound, code::Refused, code::Failed}));

    r.Add(EditorCommand("model.feature.remove", "Remove one feature from a recipe model's part (or every part under a name) and rebuild only those parts: the part is as it was before the feature.",
              {kObject, Arg("part", ParamType::String, "The part's id or a name for every part under it.", true), Arg("feature", ParamType::String, "The feature's id.", true)},
              "{id, object, parts, rebuilt, kept, rebuiltParts, ...}", flag::Undoable, [](Call& c, EditorState& ed) { return FeatureChange(c, ed, true); },
              {code::InvalidParams, code::NotFound, code::Refused, code::Failed}));
}

} // namespace oked::automation
