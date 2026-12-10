// Modeling things people recognise (model.build, model.measure, and the recipes model.template.make takes), so an agent
// can make a chair, a car or a lamp from a description and check it against the real world:
//
//   model.build     a model from parts in one call and ONE undo step: each part a shape with real sizes (model.shape's
//                   shapes: box, cylinder, sphere, cone, prism, stairs, lathe profile, outline pushed into depth, pipe),
//                   placed by the middle (or the bottom) of its box, turned, coloured, smooth-shaded where it is round,
//                   and changed further with model.apply's steps; the parts go under one object. Or a recipe's parts.
//   model.measure   a model read back as a person would measure it: overall size, each part's size and place from the
//                   model's foot, parts that float or stand apart, each part's mesh check, and with `as` the sizes of
//                   the real thing (a chair's seat is about 0.45 m high) with what is out of range.
//   recipes         common words ("chair", "car", "tree", "house", "table lamp" ...): a guided template and start design
//                   that make it (Guided.hpp), or a list of parts for model.build where there is no template.
//
// Every shape, operation and check is the engine's (Mesh's shapes through modelcmd::Shape, ModelOps through
// modelcmd::Apply, MeshDescribe's CheckMesh, Mesh::ComputeAutoSmoothNormals, world::ObjectBounds); this file reads JSON,
// places parts and compares numbers. The real-world sizes are general knowledge typed here (typical ranges in metres,
// not taken from any table or product). Our own code and names.
#include "AutomationEditor.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Physics/ColliderFit.hpp"
#include "okay/Scene/WorldBuild.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace oked::automation {

using okay::automation::Arg;
using okay::automation::ArgDefault;
using okay::automation::Call;
using okay::automation::Error;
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

namespace {

// ---- Real-world sizes --------------------------------------------------------------------------------------------------

/// A thing's usual size in metres: height, the longer and the shorter side on the ground. 0, 0 = not judged.
struct RealSize {
    const char* kind;
    float hLo, hHi, longLo, longHi, shortLo, shortHi;
    const char* note;   ///< one more thing to look at, in words
};

const std::vector<RealSize>& RealSizes() {
    static const std::vector<RealSize> k = {
        {"chair", 0.75f, 1.10f, 0.38f, 0.70f, 0.36f, 0.70f, "the seat is about 0.42 to 0.50 m from the floor"},
        {"armchair", 0.70f, 1.10f, 0.60f, 1.05f, 0.55f, 1.00f, "the seat is about 0.40 to 0.48 m from the floor"},
        {"stool", 0.40f, 0.85f, 0.25f, 0.55f, 0.25f, 0.55f, ""},
        {"bench", 0.40f, 1.00f, 0.90f, 2.50f, 0.30f, 0.80f, "the seat is about 0.42 to 0.48 m from the floor"},
        {"table", 0.65f, 0.80f, 0.60f, 2.60f, 0.50f, 1.30f, "the top is about 0.72 to 0.76 m from the floor"},
        {"desk", 0.70f, 0.80f, 0.90f, 1.90f, 0.45f, 0.90f, ""},
        {"sofa", 0.65f, 1.05f, 1.30f, 2.70f, 0.70f, 1.10f, ""},
        {"bed", 0.35f, 1.30f, 1.85f, 2.30f, 0.85f, 2.10f, ""},
        {"bookshelf", 0.90f, 2.40f, 0.50f, 1.50f, 0.20f, 0.50f, ""},
        {"wardrobe", 1.60f, 2.40f, 0.70f, 2.20f, 0.45f, 0.75f, ""},
        {"table_lamp", 0.25f, 0.85f, 0.12f, 0.60f, 0.12f, 0.60f, ""},
        {"floor_lamp", 1.30f, 2.00f, 0.20f, 0.80f, 0.20f, 0.80f, ""},
        {"street_lamp", 2.50f, 12.0f, 0.15f, 3.00f, 0.15f, 3.00f, ""},
        {"crate", 0.25f, 1.30f, 0.30f, 1.60f, 0.25f, 1.30f, ""},
        {"barrel", 0.60f, 1.20f, 0.40f, 0.90f, 0.40f, 0.90f, ""},
        {"chest", 0.30f, 0.80f, 0.45f, 1.30f, 0.30f, 0.80f, ""},
        {"bucket", 0.18f, 0.50f, 0.18f, 0.45f, 0.18f, 0.45f, ""},
        {"bottle", 0.12f, 0.45f, 0.04f, 0.14f, 0.04f, 0.14f, ""},
        {"mug", 0.07f, 0.14f, 0.07f, 0.17f, 0.06f, 0.12f, ""},
        {"vase", 0.15f, 0.70f, 0.08f, 0.40f, 0.08f, 0.40f, ""},
        {"traffic_cone", 0.28f, 1.05f, 0.22f, 0.55f, 0.22f, 0.55f, ""},
        {"car", 1.15f, 2.00f, 3.40f, 5.40f, 1.45f, 2.15f, "the wheels touch the ground"},
        {"truck", 2.20f, 4.30f, 4.80f, 13.0f, 1.90f, 2.70f, ""},
        {"bus", 2.60f, 4.40f, 6.00f, 15.0f, 2.10f, 2.70f, ""},
        {"motorcycle", 0.85f, 1.60f, 1.60f, 2.60f, 0.55f, 1.10f, ""},
        {"tree", 2.00f, 40.0f, 0.80f, 25.0f, 0.80f, 25.0f, "the trunk stands on the ground"},
        {"bush", 0.25f, 3.00f, 0.25f, 4.00f, 0.25f, 4.00f, ""},
        {"rock", 0.10f, 6.00f, 0.10f, 10.0f, 0.10f, 10.0f, ""},
        {"house", 3.50f, 15.0f, 5.00f, 25.0f, 4.00f, 18.0f, "a door is about 2 m high and 0.8 to 1 m wide"},
        {"shed", 1.80f, 4.00f, 1.20f, 6.00f, 1.00f, 5.00f, ""},
        {"person", 1.45f, 2.00f, 0.30f, 0.90f, 0.15f, 0.60f, ""},
        {"dog", 0.25f, 1.00f, 0.40f, 1.40f, 0.12f, 0.45f, ""},
        {"horse", 1.30f, 2.00f, 1.80f, 2.80f, 0.40f, 0.90f, ""},
        {"fountain", 0.80f, 5.00f, 1.00f, 8.00f, 1.00f, 8.00f, ""},
        {"statue", 0.80f, 8.00f, 0.30f, 5.00f, 0.30f, 5.00f, ""},
        {"signpost", 1.20f, 4.00f, 0.05f, 1.50f, 0.05f, 1.00f, ""},
    };
    return k;
}

const RealSize* FindRealSize(const std::string& kind) {
    for (const RealSize& r : RealSizes()) if (kind == r.kind) return &r;
    return nullptr;
}

// ---- Recipes -------------------------------------------------------------------------------------------------------

/// Parts for model.build, for common props no template makes. Sizes in metres; "at" is the middle of the part's box from
/// the model's foot (0, 0, 0 = the middle of the bottom), +y up, the front faces +z.
struct PartsRecipe { const char* id; const char* parts; };
const std::vector<PartsRecipe>& PartsRecipes() {
    static const std::vector<PartsRecipe> k = {
        {"table_lamp", R"([
            {"name":"Base","shape":"cylinder","radius":0.09,"height":0.03,"sides":24,"at":[0,0.015,0],"color":"#3b3b3b"},
            {"name":"Stem","shape":"cylinder","radius":0.012,"height":0.32,"sides":12,"at":[0,0.19,0],"color":"#b08d57"},
            {"name":"Shade","shape":"lathe","points":[[0,0],[0.16,0],[0.10,0.20],[0,0.20]],"sides":24,"at":[0,0.45,0],"color":"#f2e6c8"}])"},
        {"floor_lamp", R"([
            {"name":"Base","shape":"cylinder","radius":0.16,"height":0.04,"sides":24,"at":[0,0.02,0],"color":"#2f2f2f"},
            {"name":"Pole","shape":"cylinder","radius":0.015,"height":1.45,"sides":12,"at":[0,0.765,0],"color":"#9a9a9a"},
            {"name":"Shade","shape":"lathe","points":[[0,0],[0.24,0],[0.15,0.30],[0,0.30]],"sides":24,"at":[0,1.64,0],"color":"#efe3c6"}])"},
        {"bench", R"([
            {"name":"Seat","shape":"box","width":1.5,"height":0.05,"depth":0.4,"at":[0,0.45,0],"color":"#8b5a2b"},
            {"name":"Back","shape":"box","width":1.5,"height":0.4,"depth":0.04,"at":[0,0.675,-0.18],"color":"#8b5a2b"},
            {"name":"Leg FL","shape":"box","width":0.06,"height":0.425,"depth":0.06,"at":[0.65,0.2125,0.15],"color":"#3a3a3a"},
            {"name":"Leg FR","shape":"box","width":0.06,"height":0.425,"depth":0.06,"at":[-0.65,0.2125,0.15],"color":"#3a3a3a"},
            {"name":"Leg BL","shape":"box","width":0.06,"height":0.425,"depth":0.06,"at":[0.65,0.2125,-0.15],"color":"#3a3a3a"},
            {"name":"Leg BR","shape":"box","width":0.06,"height":0.425,"depth":0.06,"at":[-0.65,0.2125,-0.15],"color":"#3a3a3a"}])"},
        {"stool", R"([
            {"name":"Seat","shape":"cylinder","radius":0.18,"height":0.05,"sides":24,"at":[0,0.675,0],"color":"#a0703c"},
            {"name":"Leg 1","shape":"cylinder","radius":0.02,"height":0.65,"sides":10,"at":[0.11,0.325,0.11],"color":"#6b4a2a"},
            {"name":"Leg 2","shape":"cylinder","radius":0.02,"height":0.65,"sides":10,"at":[-0.11,0.325,0.11],"color":"#6b4a2a"},
            {"name":"Leg 3","shape":"cylinder","radius":0.02,"height":0.65,"sides":10,"at":[0.11,0.325,-0.11],"color":"#6b4a2a"},
            {"name":"Leg 4","shape":"cylinder","radius":0.02,"height":0.65,"sides":10,"at":[-0.11,0.325,-0.11],"color":"#6b4a2a"}])"},
        {"bottle", R"([
            {"name":"Bottle","shape":"lathe","points":[[0,0],[0.035,0],[0.035,0.18],[0.012,0.24],[0.012,0.28],[0,0.28]],"sides":20,"at":[0,0.14,0],"color":"#2e6b3a"}])"},
        {"mug", R"([
            {"name":"Body","shape":"cylinder","radius":0.045,"height":0.10,"sides":24,"at":[0,0.05,0],"color":"#e2e2e2"},
            {"name":"Handle","shape":"pipe","points":[[0.04,0.08,0],[0.072,0.077,0],[0.08,0.05,0],[0.072,0.023,0],[0.04,0.02,0]],"radius":0.008,"sides":8,"pivot":"bottom","at":[0.06,0.012,0],"color":"#e2e2e2"}])"},
        {"vase", R"([
            {"name":"Vase","shape":"lathe","points":[[0,0],[0.06,0],[0.09,0.08],[0.07,0.20],[0.05,0.26],[0.06,0.30],[0,0.30]],"sides":24,"at":[0,0.15,0],"color":"#2f5d8a"}])"},
        {"traffic_cone", R"([
            {"name":"Base","shape":"box","width":0.36,"height":0.03,"depth":0.36,"at":[0,0.015,0],"color":"#d4520c"},
            {"name":"Cone","shape":"cone","radius":0.14,"height":0.45,"sides":20,"at":[0,0.255,0],"color":"#ff6a13"}])"},
    };
    return k;
}

/// Common words and what makes them: a template's start design, or a parts recipe; and the real-size kind to judge it by.
struct Word { const char* word; const char* templateId; const char* start; const char* parts; const char* size; };
const std::vector<Word>& Words() {
    static const std::vector<Word> k = {
        {"chair", "furniture", "chair", nullptr, "chair"}, {"dining chair", "furniture", "chair", nullptr, "chair"},
        {"armchair", "furniture", "armchair", nullptr, "armchair"}, {"table", "furniture", "table", nullptr, "table"},
        {"dining table", "furniture", "table", nullptr, "table"}, {"round table", "furniture", "round_table", nullptr, "table"},
        {"sofa", "furniture", "sofa", nullptr, "sofa"}, {"couch", "furniture", "sofa", nullptr, "sofa"},
        {"bed", "furniture", "bed", nullptr, "bed"}, {"bookshelf", "furniture", "bookshelf", nullptr, "bookshelf"},
        {"desk", "furniture", "desk", nullptr, "desk"}, {"wardrobe", "furniture", "wardrobe", nullptr, "wardrobe"},
        {"crate", "container", "crate", nullptr, "crate"}, {"barrel", "container", "barrel", nullptr, "barrel"},
        {"chest", "container", "chest", nullptr, "chest"}, {"bucket", "container", "bucket", nullptr, "bucket"},
        {"car", "car", "sedan", nullptr, "car"}, {"sedan", "car", "sedan", nullptr, "car"}, {"hatchback", "car", "hatchback", nullptr, "car"},
        {"suv", "car", "suv", nullptr, "car"}, {"sports car", "car", "sports", nullptr, "car"}, {"van", "car", "van", nullptr, "car"},
        {"taxi", "car", "taxi", nullptr, "car"}, {"police car", "car", "police", nullptr, "car"}, {"pickup", "car", "pickup", nullptr, "car"},
        {"truck", "truck", "box_truck", nullptr, "truck"}, {"bus", "bus", "city", nullptr, "bus"},
        {"motorcycle", "motorcycle", "standard", nullptr, "motorcycle"}, {"motorbike", "motorcycle", "standard", nullptr, "motorcycle"},
        {"tree", "tree", "oak", nullptr, "tree"}, {"oak", "tree", "oak", nullptr, "tree"}, {"pine", "tree", "pine", nullptr, "tree"},
        {"palm", "tree", "palm", nullptr, "tree"}, {"birch", "tree", "birch", nullptr, "tree"}, {"willow", "tree", "willow", nullptr, "tree"},
        {"apple tree", "tree", "apple", nullptr, "tree"}, {"bush", "plant", "bush", nullptr, "bush"}, {"cactus", "plant", "cactus", nullptr, "bush"},
        {"potted plant", "plant", "potted", nullptr, "bush"}, {"rock", "rock", "boulder", nullptr, "rock"}, {"boulder", "rock", "boulder", nullptr, "rock"},
        {"house", "building", "cottage", nullptr, "house"}, {"cottage", "building", "cottage", nullptr, "house"},
        {"townhouse", "building", "townhouse", nullptr, "house"}, {"barn", "building", "barn", nullptr, "house"}, {"shed", "building", "shed", nullptr, "shed"},
        {"street lamp", "streetlamp", "victorian", nullptr, "street_lamp"}, {"lamp post", "streetlamp", "victorian", nullptr, "street_lamp"},
        {"signpost", "decoration", "signpost", nullptr, "signpost"}, {"statue", "decoration", "statue", nullptr, "statue"},
        {"fountain", "decoration", "fountain", nullptr, "fountain"}, {"person", "human", "average", nullptr, "person"},
        {"dog", "creature", "dog", nullptr, "dog"}, {"horse", "creature", "horse", nullptr, "horse"},
        {"lamp", nullptr, nullptr, "table_lamp", "table_lamp"}, {"table lamp", nullptr, nullptr, "table_lamp", "table_lamp"},
        {"floor lamp", nullptr, nullptr, "floor_lamp", "floor_lamp"}, {"bench", nullptr, nullptr, "bench", "bench"},
        {"stool", nullptr, nullptr, "stool", "stool"}, {"bottle", nullptr, nullptr, "bottle", "bottle"}, {"mug", nullptr, nullptr, "mug", "mug"},
        {"cup", nullptr, nullptr, "mug", "mug"}, {"vase", nullptr, nullptr, "vase", "vase"}, {"traffic cone", nullptr, nullptr, "traffic_cone", "traffic_cone"},
    };
    return k;
}

/// "Table Lamp", "table_lamp" and "table-lamp" all read as "table lamp".
std::string WordKey(const std::string& s) {
    std::string w = okay::str::LowerAscii(s);
    for (char& ch : w) if (ch == '_' || ch == '-') ch = ' ';
    while (!w.empty() && w.back() == ' ') w.pop_back();
    return w;
}

const Word* FindWord(const std::string& given) {
    const std::string w = WordKey(given);
    for (const Word& x : Words()) if (w == x.word) return &x;
    if (w.size() > 3 && w.back() == 's') return FindWord(w.substr(0, w.size() - 1));   // "chairs"
    return nullptr;
}

const char* PartsOf(const std::string& id) {
    for (const PartsRecipe& p : PartsRecipes()) if (id == p.id) return p.parts;
    return nullptr;
}

// ---- Reading the parameters --------------------------------------------------------------------------------------------

bool Finite(const Value* v, double& out) {
    if (!v || !v->IsNumber() || !std::isfinite(v->number)) return false;
    out = v->number;
    return true;
}

bool Vec(const Value* v, Vec3& out) {
    float f[3];
    if (!v || !okay::automation::JsonToVec3(*v, f)) return false;
    out = Vec3{f[0], f[1], f[2]};
    return true;
}

/// A part's shape settings scaled by `k` (every length and every point).
Value ScaledShape(const Value& part, float k) {
    Value p = Value::Obj();
    for (const auto& kv : part.object) {
        const std::string& key = kv.first;
        if (key == "shape") { p.Set("kind", kv.second); continue; }
        if (key == "width" || key == "height" || key == "depth" || key == "radius") {
            if (kv.second.IsNumber()) { p.Set(key, Value::Num(kv.second.number * k)); continue; }
        }
        if (key == "points" && kv.second.IsArray()) {
            Value pts = Value::Arr();
            for (const Value& row : kv.second.array) {
                Value r = Value::Arr();
                if (row.IsArray()) for (const Value& x : row.array) r.Push(x.IsNumber() ? Value::Num(x.number * k) : x);
                pts.Push(std::move(r));
            }
            p.Set(key, std::move(pts));
            continue;
        }
        if (key == "sides" || key == "rings" || key == "steps" || key == "closed" || key == "straight") p.Set(key, kv.second);
    }
    return p;
}

bool RoundShape(const std::string& shape) {
    return shape == "cylinder" || shape == "sphere" || shape == "cone" || shape == "lathe" || shape == "pipe";
}

// ---- Measuring ---------------------------------------------------------------------------------------------------------

Value R(float v) { return Value::Num(std::isfinite(v) ? std::round((double)v * 1000.0) / 1000.0 : 0.0); }
Value V3(const Vec3& v) { return Value::Arr().Push(R(v.x)).Push(R(v.y)).Push(R(v.z)); }

/// The gap between two boxes (0 when they touch or overlap).
float Gap(const okay::Bounds& a, const okay::Bounds& b) {
    const Vec3 amn = a.Min(), amx = a.Max(), bmn = b.Min(), bmx = b.Max();
    const float dx = std::max(0.0f, std::max(bmn.x - amx.x, amn.x - bmx.x));
    const float dy = std::max(0.0f, std::max(bmn.y - amx.y, amn.y - bmx.y));
    const float dz = std::max(0.0f, std::max(bmn.z - amx.z, amn.z - bmx.z));
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void MeshParts(GameObject* g, std::vector<GameObject*>& out) {
    if (!g || g->IsDestroyed() || !g->ActiveInHierarchy()) return;
    if (auto* mr = g->GetComponent<okay::MeshRenderer>()) if (!mr->mesh.vertices.empty()) out.push_back(g);
    if (g->transform) for (auto* ch : g->transform->Children()) if (ch) MeshParts(ch->gameObject, out);
}

/// model.measure's answer for `root`: sizes from the model's foot, parts, gaps, checks, and the real thing's sizes.
Result Measure(GameObject* root, const std::string& as) {
    std::vector<GameObject*> parts;
    MeshParts(root, parts);
    if (parts.empty()) return Result::Fail(code::NotFound, root->name + " has no model (no Mesh Renderer on it or below it).");
    std::vector<okay::Bounds> boxes;
    okay::Bounds all;
    for (GameObject* p : parts) {
        okay::Bounds b = okay::world::ObjectBounds(*p);
        if (p->transform && p->transform->Children().size() > 0) {   // its own mesh only: the parts below are counted on their own
            auto* mr = p->GetComponent<okay::MeshRenderer>();
            Vec3 lo, hi;
            mr->mesh.Bounds(lo, hi);
            okay::Bounds own;
            const Vec3 corners[8] = {{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {lo.x, hi.y, hi.z}, {hi.x, hi.y, hi.z}};
            for (const Vec3& c : corners) own.Encapsulate(p->transform->TransformPoint(c));
            b = own;
        }
        boxes.push_back(b);
        all.Encapsulate(b);
    }
    const Vec3 mn = all.Min(), size = all.Size();
    const Vec3 foot{all.center.x, mn.y, all.center.z};
    // Groups of parts that touch (within a centimetre); a part above the foot that touches nothing floats.
    const std::size_t n = parts.size();
    std::vector<std::size_t> group(n);
    std::iota(group.begin(), group.end(), 0);
    auto top = [&](std::size_t i) { while (group[i] != i) i = group[i] = group[group[i]]; return i; };
    std::vector<float> nearest(n, std::numeric_limits<float>::max());
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 1; j < n; ++j) {
            const float gap = Gap(boxes[i], boxes[j]);
            nearest[i] = std::min(nearest[i], gap);
            nearest[j] = std::min(nearest[j], gap);
            if (gap <= 0.01f) group[top(i)] = top(j);
        }
    std::size_t groups = 0;
    for (std::size_t i = 0; i < n; ++i) if (top(i) == i) ++groups;
    Value rows = Value::Arr(), problems = Value::Arr();
    int badMeshes = 0;
    for (std::size_t i = 0; i < n && i < 64; ++i) {
        auto* mr = parts[i]->GetComponent<okay::MeshRenderer>();
        const okay::modeling::MeshCheckReport rep = okay::modeling::CheckMesh(mr->mesh, okay::modeling::MeshCheckLimits{});
        if (!rep.ok) { ++badMeshes; problems.Push(Value::Str(parts[i]->name + ": " + rep.Text())); }
        const okay::Bounds& b = boxes[i];
        Value row = Value::Obj().Set("name", Value::Str(parts[i]->name)).Set("size", V3(b.Size()))
                        .Set("middle", V3(b.center - foot)).Set("bottom", R(b.Min().y - mn.y)).Set("top", R(b.Max().y - mn.y))
                        .Set("color", okay::automation::ColorJson(mr->color)).Set("meshOk", Value::Boolean(rep.ok));
        if (n > 1 && nearest[i] > 0.01f) {
            row.Set("gap", R(nearest[i]));
            const bool floats = b.Min().y - mn.y > 0.01f;
            problems.Push(Value::Str(parts[i]->name + (floats ? " floats: " : " stands apart: ") + "the nearest other part is " + std::to_string((int)std::lround(nearest[i] * 100.0f)) + " cm away"));
        }
        rows.Push(std::move(row));
    }
    const float longSide = std::max(size.x, size.z), shortSide = std::min(size.x, size.z);
    char text[256];
    std::snprintf(text, sizeof text, "%.2f m wide (x) x %.2f m high x %.2f m deep (z); %zu part%s in %zu group%s", (double)size.x, (double)size.y, (double)size.z,
                  n, n == 1 ? "" : "s", groups, groups == 1 ? "" : "s");
    Value out = Value::Obj().Set("object", Value::Str(root->Path())).Set("size", V3(size)).Set("height", R(size.y))
                    .Set("long", R(longSide)).Set("short", R(shortSide)).Set("footAt", V3(foot))
                    .Set("parts", std::move(rows)).Set("groups", Value::Num((double)groups)).Set("text", Value::Str(text));
    bool plausible = true;
    if (!as.empty()) {
        const Word* w = FindWord(as);
        const RealSize* rs = FindRealSize(w ? w->size : WordKey(as));
        if (!rs) {
            std::string kinds;
            for (const RealSize& r : RealSizes()) kinds += (kinds.empty() ? "" : ", ") + std::string(r.kind);
            out.Set("real", Value::Str("No real-world sizes are known for '" + as + "'. Known: " + kinds + "."));
        } else {
            Value checks = Value::Arr();
            auto judge = [&](const char* what, float v, float lo, float hi) {
                const bool ok = v >= lo * 0.95f && v <= hi * 1.05f;
                plausible &= ok;
                char buf[200];
                std::snprintf(buf, sizeof buf, "%s %.2f m; a real %s is %.2f to %.2f m", what, (double)v, rs->kind, (double)lo, (double)hi);
                checks.Push(Value::Obj().Set("what", Value::Str(what)).Set("value", R(v)).Set("lowest", R(lo)).Set("highest", R(hi)).Set("ok", Value::Boolean(ok))
                                .Set("text", Value::Str(std::string(buf) + (ok ? "" : v < lo ? ": too small" : ": too big"))));
            };
            judge("height", size.y, rs->hLo, rs->hHi);
            judge("length (the longer side on the ground)", longSide, rs->longLo, rs->longHi);
            judge("width (the shorter side on the ground)", shortSide, rs->shortLo, rs->shortHi);
            out.Set("real", Value::Obj().Set("kind", Value::Str(rs->kind)).Set("checks", std::move(checks)).Set("plausible", Value::Boolean(plausible)));
            if (*rs->note) out.Set("lookAt", Value::Str(rs->note));
        }
    }
    if (badMeshes > 0) plausible = false;
    out.Set("problems", std::move(problems)).Set("ok", Value::Boolean(plausible && badMeshes == 0));
    return Result::Ok(std::move(out));
}

// ---- Building ----------------------------------------------------------------------------------------------------------

/// The parts as given, or a recipe's; `name` gets the recipe's word when none was given.
bool PartsList(Call& c, Value& parts, std::string& name, std::string& why) {
    if (c.Has("recipe")) {
        const Word* w = FindWord(c.Str("recipe"));
        const char* text = w && w->parts ? PartsOf(w->parts) : PartsOf(c.Str("recipe"));
        if (!text) {
            why = "There is no parts recipe '" + c.Str("recipe") + "'. Parts recipes:";
            for (const PartsRecipe& p : PartsRecipes()) why += std::string(" ") + p.id;
            why += (w && w->templateId) ? std::string(". '") + c.Str("recipe") + "' is made by model.template.make with template \"" + c.Str("recipe") + "\"." : std::string(".");
            return false;
        }
        std::string err;
        if (!okay::json::Parse(text, parts, &err)) { why = "The recipe is damaged: " + err; return false; }
        if (name.empty()) { name = WordKey(c.Str("recipe")); if (!name.empty()) name[0] = (char)std::toupper((unsigned char)name[0]); }
        return true;
    }
    const Value* p = c.Get("parts");
    if (!p || !p->IsArray() || p->array.empty()) { why = "Give parts (a list of shapes) or a recipe."; return false; }
    parts = *p;
    return true;
}

Result Build(Call& c, EditorState& ed) {
    std::string name = c.Str("name"), why;
    Value parts;
    if (!PartsList(c, parts, name, why)) return Result::Fail(code::InvalidParams, why);
    if (parts.array.size() > 64) return Result::Fail(code::InvalidParams, "At most 64 parts in one model.");
    if (name.empty()) name = "Model";
    double k = 1.0;
    if (c.Has("scale") && (!Finite(c.Get("scale"), k) || k < 0.01 || k > 100)) return Result::Fail(code::InvalidParams, "scale is 0.01 to 100.");
    okay::Color baseColor{0.78f, 0.78f, 0.8f, 1.0f};
    if (const Value* col = c.Get("color")) if (!okay::automation::ReadColor(*col, baseColor)) return Result::Fail(code::InvalidParams, "color is \"#rrggbb\" or [r, g, b] with parts from 0 to 1.");
    GameObject* parent = nullptr;
    if (c.Has("parent")) {
        Error e;
        parent = okay::automation::FindObject(ed.scene(), c.Str("parent"), e);
        if (!parent) return okay::automation::Fail(e);
    }
    // Every part is made and checked before anything goes into the scene: a bad part changes nothing.
    struct Made { std::string name; Mesh mesh; Vec3 at, turn; okay::Color color; };
    std::vector<Made> made;
    for (std::size_t i = 0; i < parts.array.size(); ++i) {
        const Value& p = parts.array[i];
        const std::string which = "Part " + std::to_string(i + 1);
        if (!p.IsObject()) return Result::Fail(code::InvalidParams, which + " is not an object.");
        const Value* shapeV = p.Get("shape");
        const std::string shape = shapeV && shapeV->IsString() ? shapeV->string : std::string("box");
        Made m;
        const Value* nm = p.Get("name");
        m.name = nm && nm->IsString() && !nm->string.empty() ? nm->string : which;
        Result r = modelcmd::Shape(ScaledShape(p, (float)k), m.mesh);
        if (!r.ok) return Result::Fail(r.error.code, which + " (" + m.name + "): " + r.error.message);
        // The part's own 0,0,0 is the middle of its box, or the middle of its bottom: "at" is where that goes.
        const Value* pivot = p.Get("pivot");
        if (pivot && pivot->IsString() && pivot->string == "bottom") m.mesh.GroundPivot(); else m.mesh.RecenterToOrigin();
        if (const Value* ops = p.Get("ops")) {
            Result ar = modelcmd::Apply(m.mesh, Value::Obj().Set("steps", *ops));
            if (!ar.ok) return Result::Fail(ar.error.code, which + " (" + m.name + "), its ops: " + ar.error.message);
        }
        // Smooth shading on round shapes (sharp edges stay sharp), flat on boxes; "smooth": false / true / an angle.
        float smooth = RoundShape(shape) ? 40.0f : 0.0f;
        if (const Value* s = p.Get("smooth")) {
            double a = 0;
            if (s->IsBool()) smooth = s->boolean ? 40.0f : 0.0f;
            else if (Finite(s, a) && a >= 0 && a <= 180) smooth = (float)a;
            else return Result::Fail(code::InvalidParams, which + ": smooth is true, false or an angle from 0 to 180 degrees.");
        }
        if (smooth > 0.0f) m.mesh.ComputeAutoSmoothNormals(smooth);
        m.at = Vec3{};
        if (p.Get("at") && !Vec(p.Get("at"), m.at)) return Result::Fail(code::InvalidParams, which + ": at is [x, y, z].");
        m.at = m.at * (float)k;
        if (p.Get("rotation") && !Vec(p.Get("rotation"), m.turn)) return Result::Fail(code::InvalidParams, which + ": rotation is [x, y, z] in degrees.");
        m.color = baseColor;
        if (const Value* col = p.Get("color")) if (!okay::automation::ReadColor(*col, m.color)) return Result::Fail(code::InvalidParams, which + ": color is \"#rrggbb\" or [r, g, b].");
        if (const Value* over = c.Get("colors")) if (const Value* oc = over->Get(m.name)) if (!okay::automation::ReadColor(*oc, m.color)) return Result::Fail(code::InvalidParams, "colors." + m.name + " is \"#rrggbb\".");
        made.push_back(std::move(m));
    }
    GameObject* root = ed.CreateEmpty(name);
    if (!root || !root->transform) return Result::Fail(code::Failed, "The model's object could not be made.");
    if (parent && parent->transform) root->transform->SetParent(parent->transform, false);
    for (Made& m : made) {
        GameObject* go = ed.CreateCube(m.name);
        auto* mr = go ? go->GetComponent<okay::MeshRenderer>() : nullptr;
        if (!mr || !go->transform) return Result::Fail(code::Failed, "The part " + m.name + " could not be made.");
        mr->mesh = std::move(m.mesh);
        mr->modifiedMesh.reset();
        mr->color = m.color;
        go->transform->SetParent(root->transform, false);
        go->transform->localPosition = m.at;
        go->transform->SetLocalEulerAngles(m.turn);
        okay::FitColliders(go, true);
    }
    if (c.Has("position")) { float f[3]; c.Vec("position", f); root->transform->localPosition = Vec3{f[0], f[1], f[2]}; }
    else if (!parent) ed.SettleSpawn(root);
    if (c.Has("rotation")) { float f[3]; c.Vec("rotation", f); root->transform->SetLocalEulerAngles(Vec3{f[0], f[1], f[2]}); }
    ed.Select(root);
    Result measured = Measure(root, c.Str("as", c.Has("recipe") ? c.Str("recipe") : std::string()));
    if (measured.ok) measured.data.Set("id", Value::Str(root->Guid()));
    return measured;
}

} // namespace

// ---- What the other modeling commands share --------------------------------------------------------------------------

namespace modelcmd {

bool FindPropWord(const std::string& word, std::string& templateId, std::string& start, std::string& partsRecipe) {
    const Word* w = FindWord(word);
    if (!w) return false;
    templateId = w->templateId ? w->templateId : "";
    start = w->start ? w->start : "";
    partsRecipe = w->parts ? w->parts : "";
    return true;
}

Value PropWords() {
    Value rows = Value::Arr();
    for (const Word& w : Words())
        rows.Push(Value::Obj().Set("word", Value::Str(w.word)).Set("makes", Value::Str(w.templateId ? std::string(w.templateId) + " / " + w.start : std::string("model.build recipe ") + w.parts)));
    return rows;
}

} // namespace modelcmd

void AddModelBuildCommands(Registry& r) {
    r.Add(EditorCommand("model.build", "Build a model from parts in one call and ONE undo step: each part is a shape with real sizes in metres (box, cylinder, sphere, cone, prism, stairs, lathe profile, outline pushed into depth, pipe), placed by the middle of its box (or its bottom with pivot bottom) at a point from the model's foot, turned, coloured, smooth-shaded when round, and changed further with model.apply's steps; the parts go under one object. Or a recipe's parts (table_lamp, floor_lamp, bench, stool, bottle, mug, vase, traffic_cone). The answer is model.measure's.",
              {Arg("parts", ParamType::Array, "[{name, shape, width, height, depth, radius, sides, rings, steps, points, closed, straight, pivot (centre|bottom), at: [x,y,z], rotation: [x,y,z], color, smooth (true|false|angle), ops: [model.apply steps]}]. +y is up, the front faces +z, at is from the model's foot."),
               Arg("recipe", ParamType::String, "Instead of parts: a parts recipe or its word (\"table lamp\", \"bench\" ...)."),
               Arg("name", ParamType::String, "The model's name (default: the recipe's word, else Model)."),
               Arg("scale", ParamType::Number, "Every size and place times this (0.01 to 100). Default 1."),
               Arg("color", ParamType::Any, "The colour of parts that give none: \"#rrggbb\"."),
               Arg("colors", ParamType::Object, "Colours by part name, over the parts' own: {\"Shade\": \"#ffffff\"}."),
               Arg("as", ParamType::String, "Judge the sizes as this real thing (default: the recipe's word)."),
               Arg("parent", ParamType::String, "Put it under this object."),
               Arg("position", ParamType::Vec3, "Where its foot goes (default: on clear ground near the view)."),
               Arg("rotation", ParamType::Vec3, "Turn the whole model, degrees [x, y, z].")},
              "{id, object, size, height, long, short, parts: [{name, size, middle, bottom, top, color, meshOk, gap}], groups, problems, real: {kind, checks, plausible}, ok, text}",
              flag::Undoable, [](Call& c, EditorState& ed) { return Build(c, ed); }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}, "Build Model"));

    r.Add(EditorCommand("model.measure", "Measure a model as a person would: its overall size and each part's size and place from the model's foot, parts that float or stand apart, each part's mesh check, and with 'as' the real thing's usual sizes (a chair is 0.75 to 1.1 m high) with what is too big or too small.",
              {Arg("object", ParamType::String, "The model: its id (GUID), a path such as Parent/Child, or a unique name.", true),
               Arg("as", ParamType::String, "Judge it as this real thing: chair, table, sofa, car, tree, house, table_lamp ... (model.template.list lists the words).")},
              "{object, size, height, long, short, parts, groups, problems, real: {kind, checks: [{what, value, lowest, highest, ok, text}], plausible}, lookAt, ok, text}", 0,
              [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
                  if (!g) return okay::automation::Fail(e);
                  return Measure(g, c.Str("as"));
              }, {code::NotFound}));
}

} // namespace oked::automation
