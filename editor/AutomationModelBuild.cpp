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
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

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

// ---- Sculpt recipes ----------------------------------------------------------------------------------------------------
//
// Recognisable organic shapes made the way a sculptor makes them, through the commands an agent has: a low block
// (model.shape, then model.apply's stretch), smooth detail levels over it (model.apply multires), brush strokes in one
// model.apply (op sculpt, each stroke's points given roughly in front of the surface and snapped onto it), and the
// finish down to a game model (model.to_game_ready). The block is the multires base, so stepping down to level 0 shows
// it. Each recipe is built at a working size (1 unit = the head's height, the rock's length, the stump's height) and the
// object is scaled to its real size.
//
// The proportions are general knowledge of the human head as drawing courses teach it, in our own words: the eyes sit
// half way between chin and crown, one eye's width apart, and the head is about five eyes wide; the brow is a little
// above the eyes; the base of the nose is about a third of the way up from the chin, the mouth a third of the way from
// the nose down to the chin; the ears run from the brow line down to the base of the nose, just behind the middle of
// the head's depth; the jaw is narrower than the skull, and the skull reaches further back than the jaw. The rock has
// flat breaks and horizontal layers (strata) as sedimentary stone does; the stump has a flat cut top with growth
// rings, a bark rim, vertical bark ridges and roots that flare into the ground.
namespace sculpt {

struct Recipe {
    const char* id;
    const char* word;
    const char* about;
    float realScale;     // metres per working unit
    int gameFaces;       // model.to_game_ready faces
    const char* colour;
};
const std::vector<Recipe>& Recipes() {
    static const std::vector<Recipe> k = {
        {"sculpt_head", "head", "a stylised human head and neck: skull, brow, eye sockets and eyes, nose, cheekbones, lips, chin and ears", 0.24f, 3000, "#c99a7e"},
        {"sculpt_rock", "layered rock", "a rock with flat breaks and horizontal layers (strata)", 0.9f, 1500, "#8d867c"},
        {"sculpt_stump", "tree stump", "a tree stump: flat cut top with growth rings, bark rim and ridges, roots", 0.6f, 2000, "#7a5a3c"},
    };
    return k;
}
const Recipe* Find(const std::string& given) {
    std::string w = okay::str::LowerAscii(given);
    for (char& ch : w) if (ch == '_' || ch == '-') ch = ' ';
    for (const Recipe& r : Recipes()) {
        std::string id = r.id;
        for (char& ch : id) if (ch == '_') ch = ' ';
        if (w == id || w == r.word || ("sculpt " + w) == id) return &r;
    }
    if (w == "stump") return &Recipes()[2];
    if (w == "human head" || w == "face") return &Recipes()[0];
    return nullptr;
}

// A small fixed pseudo-random sequence for the seeded recipes (an integer hash), the same on every machine.
struct Rand {
    std::uint32_t s;
    explicit Rand(int seed) : s((std::uint32_t)seed * 2654435761u + 12345u) {}
    float Next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float)(s & 0xffffff) / 16777216.0f; }
    float Range(float a, float b) { return a + (b - a) * Next(); }
};

// The steps of one recipe.
struct Steps {
    Value shape = Value::Obj();     // model.shape
    Value block = Value::Arr();     // model.apply steps on the low block
    int levels = 5;                 // multires levels over the block
    Value strokes = Value::Arr();   // model.apply steps on the top level
    const char* snap = "along_z";   // how the next strokes' points go onto the surface (op sculpt's snap)

    void Op(const char* op, Value args) { strokes.Push(Value::Obj().Set("op", Value::Str(op)).Set("args", std::move(args))); }
    // One stroke: a point (a == b) or a line from a to b. For the brushes that add up dab after dab (draw, crease,
    // inflate), `strength` is what the whole line leaves: about 2.5 dabs cover each point of a line at spacing 0.2 with the
    // smooth falloff, so each dab gets 0.4 of it.
    void Stroke(const char* brush, const okay::Vec3& a, const okay::Vec3& b, float radius, float strength, bool mirror = false, const char* falloff = "smooth",
                const okay::Vec3* dir = nullptr) {
        const bool line = (a - b).Magnitude() > 1e-6f;
        const std::string w = brush;
        if (line && (w == "draw" || w == "crease" || w == "inflate")) strength *= 0.4f;
        Value args = Value::Obj().Set("mode", Value::Str(brush)).Set("centre_x", Value::Num(a.x)).Set("centre_y", Value::Num(a.y)).Set("centre_z", Value::Num(a.z))
                         .Set("radius", Value::Num(radius)).Set("strength", Value::Num(strength)).Set("falloff", Value::Str(falloff)).Set("snap", Value::Str(snap));
        if (line) args.Set("stroke", Value::Str("line")).Set("end_x", Value::Num(b.x)).Set("end_y", Value::Num(b.y)).Set("end_z", Value::Num(b.z)).Set("spacing", Value::Num(0.2));
        if (mirror) args.Set("mirror", Value::Str("on")).Set("axis", Value::Str("x"));
        if (dir) args.Set("dir_x", Value::Num(dir->x)).Set("dir_y", Value::Num(dir->y)).Set("dir_z", Value::Num(dir->z));
        strokes.Push(Value::Obj().Set("op", Value::Str("sculpt")).Set("args", std::move(args)));
    }
    void Dab(const char* brush, const okay::Vec3& a, float radius, float strength, bool mirror = false, const char* falloff = "smooth") { Stroke(brush, a, a, radius, strength, mirror, falloff); }
    void Grab(const okay::Vec3& a, const okay::Vec3& dir, float radius, float amount, bool mirror = false) {
        const okay::Vec3 d = dir.Normalized();
        Stroke("grab", a, a, radius, amount, mirror, "smooth", &d);
    }
    // A stroke through several points (one line per pair).
    void Path(const char* brush, const std::vector<okay::Vec3>& pts, float radius, float strength, bool mirror = false) {
        for (std::size_t i = 0; i + 1 < pts.size(); ++i) Stroke(brush, pts[i], pts[i + 1], radius, strength, mirror);
    }
    // A loop around the up axis at height y, `reach` out from the middle.
    void Ring(const char* brush, float y, float reach, int pieces, float radius, float strength, float wobble = 0, Rand* rnd = nullptr) {
        std::vector<okay::Vec3> pts;
        for (int i = 0; i <= pieces; ++i) {
            const float a = 6.2831853f * (float)(i % pieces) / (float)pieces;
            const float dy = (rnd && wobble > 0 && i % pieces != 0) ? rnd->Range(-wobble, wobble) : 0.0f;
            pts.push_back(okay::Vec3{std::cos(a) * reach, y + dy, std::sin(a) * reach});
        }
        Path(brush, pts, radius, strength);
    }
};

okay::Vec3 V(float x, float y, float z) { return okay::Vec3{x, y, z}; }
Value Step(const char* op, Value args) { return Value::Obj().Set("op", Value::Str(op)).Set("args", std::move(args)); }

// The head: 1 unit from chin to crown, the chin at y = 0, the face toward +z, the eyes at y = 0.5. Face strokes are
// given in front of the face (z = 1) and go straight back onto it (snap along_z); side strokes go toward the middle.
void Head(Steps& s, int) {
    s.shape = Value::Obj().Set("kind", Value::Str("lathe")).Set("sides", Value::Num(12));
    Value pts = Value::Arr();
    for (const auto& p : std::vector<std::pair<float, float>>{{0.0f, -0.24f}, {0.16f, -0.24f}, {0.16f, -0.06f}, {0.23f, 0.03f}, {0.31f, 0.16f},
                                                            {0.34f, 0.36f}, {0.37f, 0.58f}, {0.38f, 0.74f}, {0.33f, 0.88f}, {0.19f, 0.97f}, {0.0f, 1.0f}})
        pts.Push(Value::Arr().Push(Value::Num(p.first)).Push(Value::Num(p.second)));
    s.shape.Set("points", std::move(pts));
    s.block.Push(Step("stretch", Value::Obj().Set("axis", Value::Str("x")).Set("factor", Value::Num(0.84))));
    s.block.Push(Step("stretch", Value::Obj().Set("axis", Value::Str("z")).Set("factor", Value::Num(1.1))));
    s.levels = 5;
    const float F = 1.0f;
    // Big shapes: the skull reaches back, the jaw narrows and comes forward to the chin, the neck sits back under the skull.
    s.snap = "toward_axis";
    s.Grab(V(0, 0.75f, -1), V(0, 0.2f, -1), 0.35f, 0.06f);
    s.Grab(V(0, -0.15f, 1), V(0, 0, -1), 0.22f, 0.08f);
    s.Grab(V(0.5f, 0.17f, 0.15f), V(-1, 0, 0.15f), 0.18f, 0.02f, true);
    s.snap = "along_z";
    s.Dab("flatten", V(0, 0.45f, F), 0.3f, 0.3f);
    s.Grab(V(0, 0.1f, F), V(0, -0.15f, 1), 0.17f, 0.04f);
    s.Dab("draw", V(0.29f, 0.64f, F), 0.08f, -0.008f, true);                        // temples
    // Brow ridge, then the eye sockets under it, the eyeballs in them and the lids.
    s.Stroke("clay", V(0.04f, 0.6f, F), V(0.2f, 0.59f, F), 0.05f, 0.009f, true);
    s.Dab("draw", V(0.13f, 0.505f, F), 0.075f, -0.03f, true);
    s.Dab("inflate", V(0.13f, 0.5f, F), 0.045f, 0.02f, true, "sphere");
    s.Stroke("clay", V(0.09f, 0.522f, F), V(0.17f, 0.522f, F), 0.018f, 0.004f, true);      // the upper lid
    s.Dab("smooth", V(0.13f, 0.51f, F), 0.07f, 0.35f, true);
    // Nose: pulled out and down, the bridge, the round tip, the wings with nostrils under them.
    s.Grab(V(0, 0.37f, F), V(0, -0.25f, 1), 0.07f, 0.07f);
    s.Stroke("draw", V(0, 0.55f, F), V(0, 0.4f, F), 0.03f, 0.015f);
    s.Dab("inflate", V(0, 0.355f, F), 0.03f, 0.01f, false, "sphere");
    s.Dab("inflate", V(0.04f, 0.335f, F), 0.024f, 0.008f, true, "sphere");
    s.Stroke("crease", V(0.058f, 0.36f, F), V(0.052f, 0.32f, F), 0.012f, 0.005f, true);
    s.Dab("draw", V(0.024f, 0.318f, F), 0.012f, -0.008f, true);                     // nostrils
    // Cheekbones; the folds from the nose wings past the mouth.
    s.Dab("clay", V(0.19f, 0.42f, F), 0.08f, 0.012f, true);
    s.Stroke("crease", V(0.07f, 0.34f, F), V(0.105f, 0.22f, F), 0.025f, 0.008f, true);
    // Mouth: the muzzle a little forward, the upper and lower lips, the line between them, the corners, the groove
    // under the nose, the dip under the lower lip.
    s.Dab("inflate", V(0, 0.23f, F), 0.11f, 0.012f);
    s.Stroke("clay", V(0, 0.245f, F), V(0.085f, 0.232f, F), 0.022f, 0.008f, true);
    s.Stroke("clay", V(0, 0.2f, F), V(0.07f, 0.207f, F), 0.024f, 0.01f, true);
    s.Stroke("crease", V(0, 0.224f, F), V(0.092f, 0.226f, F), 0.012f, 0.012f, true);
    s.Dab("draw", V(0.095f, 0.226f, F), 0.014f, -0.006f, true);
    s.Stroke("crease", V(0, 0.32f, F), V(0, 0.26f, F), 0.012f, 0.004f);
    s.Stroke("crease", V(0, 0.165f, F), V(0.05f, 0.168f, F), 0.022f, 0.006f, true);
    // Chin.
    s.Dab("inflate", V(0, 0.07f, F), 0.09f, 0.012f);
    // Ears: from the brow line down to the base of the nose, just behind the middle of the head: an oval pulled out of
    // each side and back, its rim higher at the top, the outer face pressed flat, a bowl inside, a groove in front.
    s.snap = "toward_axis";
    for (float y : {0.57f, 0.52f, 0.47f, 0.42f, 0.37f}) s.Grab(V(0.6f, y, -0.1f - 0.1f * (y - 0.47f)), V(1, 0, -0.4f), 0.07f, 0.06f, true);
    s.Grab(V(0.6f, 0.56f, -0.13f), V(1, 0.3f, -0.5f), 0.05f, 0.03f, true);
    s.Dab("smooth", V(0.6f, 0.47f, -0.11f), 0.09f, 0.5f, true);
    s.snap = "along_x";
    s.Dab("flatten", V(0.6f, 0.47f, -0.11f), 0.09f, 0.3f, true);
    s.Stroke("draw", V(0.6f, 0.5f, -0.09f), V(0.6f, 0.43f, -0.085f), 0.03f, -0.03f, true);
    s.snap = "toward_axis";
    s.Stroke("crease", V(0.6f, 0.52f, -0.03f), V(0.6f, 0.41f, -0.035f), 0.016f, 0.01f, true);
    // Soften the strokes a little.
    s.snap = "along_z";
    s.Stroke("smooth", V(0, 0.62f, F), V(0, 0.08f, F), 0.14f, 0.2f);
}

// The rock: about 1 unit long, its middle at 0. A rounded block, broken by flat cuts, with layers round it.
void Rock(Steps& s, int seed) {
    Rand rnd(seed);
    s.shape = Value::Obj().Set("kind", Value::Str("box")).Set("width", Value::Num(1.1)).Set("height", Value::Num(0.62)).Set("depth", Value::Num(0.85));
    s.block.Push(Step("crease", Value::Obj().Set("angle", Value::Num(30)).Set("weight", Value::Num(0.12))));
    s.levels = 6;
    s.Op("displace", Value::Obj().Set("amount", Value::Num(0.09)).Set("frequency", Value::Num(1.1)).Set("seed", Value::Num(seed)).Set("layers", Value::Num(2)));
    // Flat breaks: big flatten dabs on the corners and sides, and a flat bottom.
    s.snap = "nearest";
    for (int i = 0; i < 7; ++i) {
        const float a = rnd.Range(0, 6.2831853f), up = rnd.Range(-0.2f, 0.8f);
        const okay::Vec3 d = okay::Vec3{std::cos(a) * 0.7f, up * 0.45f, std::sin(a) * 0.55f};
        s.Dab("flatten", d * 1.4f, rnd.Range(0.28f, 0.38f), 1.0f, false, "root");
        s.Dab("flatten", d * 1.4f, rnd.Range(0.2f, 0.26f), 1.0f, false, "root");
    }
    s.snap = "along_y";
    s.Dab("flatten", V(0, -0.6f, 0), 0.6f, 1.0f, false, "root");
    // Strata: grooves round the rock at a few heights, each a little uneven, and ledges standing out between some.
    s.snap = "toward_axis";
    const float levels[] = {-0.19f, -0.1f, -0.02f, 0.07f, 0.15f};
    for (int i = 0; i < 5; ++i) {
        s.Ring("crease", levels[i], 0.9f, 16, rnd.Range(0.02f, 0.03f), rnd.Range(0.01f, 0.018f), 0.012f, &rnd);
        if (i % 2 == 1) s.Ring("clay", levels[i] + 0.04f, 0.9f, 14, 0.035f, 0.006f);
    }
    // Weathering: fine grit, softer than the breaks.
    s.Op("displace", Value::Obj().Set("amount", Value::Num(0.004)).Set("frequency", Value::Num(16)).Set("seed", Value::Num(seed + 7)).Set("layers", Value::Num(3)));
}

// The stump: 1 unit high (top at y = 0.5), the ground at y = -0.5.
void Stump(Steps& s, int seed) {
    Rand rnd(seed);
    s.shape = Value::Obj().Set("kind", Value::Str("cylinder")).Set("radius", Value::Num(0.4)).Set("height", Value::Num(1.0)).Set("sides", Value::Num(16));
    s.block.Push(Step("crease", Value::Obj().Set("angle", Value::Num(40)).Set("weight", Value::Num(0.4))));
    s.levels = 5;
    // Roots pulled out along the ground from the foot, swelling into the trunk.
    s.snap = "toward_axis";
    const int roots = 5;
    for (int i = 0; i < roots; ++i) {
        const float a = 6.2831853f * ((float)i + rnd.Range(-0.2f, 0.2f)) / (float)roots;
        const okay::Vec3 out{std::cos(a), 0, std::sin(a)};
        s.Grab(out + V(0, -0.32f, 0), out + V(0, -0.4f, 0), 0.24f, 0.16f);
        s.Grab(out + V(0, -0.42f, 0), out + V(0, -0.15f, 0), 0.18f, 0.16f);
        s.Grab(out * 1.3f + V(0, -0.47f, 0), out, 0.12f, 0.12f);
        s.Dab("inflate", out * 1.2f + V(0, -0.38f, 0), 0.14f, 0.03f);
    }
    // The cut top: flat, a rim of bark, growth rings, a crack.
    s.snap = "along_y";
    s.Dab("flatten", V(0, 0.9f, 0), 0.3f, 1.0f, false, "root");
    s.Ring("crease", 0.6f, 0.34f, 20, 0.02f, 0.012f);
    for (float r : {0.07f, 0.13f, 0.19f, 0.25f, 0.3f}) s.Ring("crease", 0.6f, r, 16, 0.012f, 0.005f);
    s.Stroke("crease", V(0.02f, 0.6f, 0.01f), V(0.28f, 0.6f, 0.1f), 0.014f, 0.012f);
    // Bark: vertical grooves round the side, each wandering a little.
    s.snap = "toward_axis";
    for (int i = 0; i < 26; ++i) {
        const float a = 6.2831853f * (float)i / 26.0f + rnd.Range(-0.05f, 0.05f);
        std::vector<okay::Vec3> pts;
        for (int k = 0; k <= 2; ++k) {
            const float y = -0.25f + 0.32f * (float)k, aa = a + rnd.Range(-0.04f, 0.04f);
            pts.push_back(okay::Vec3{std::cos(aa) * 0.7f, y, std::sin(aa) * 0.7f});
        }
        s.Path("crease", pts, rnd.Range(0.018f, 0.026f), rnd.Range(0.01f, 0.018f));
    }
    s.Op("displace", Value::Obj().Set("amount", Value::Num(0.005)).Set("frequency", Value::Num(18)).Set("seed", Value::Num(seed + 3)).Set("layers", Value::Num(2)).Set("style", Value::Str("ridged")));
}

void Make(const Recipe& r, Steps& s, int seed) {
    if (std::string(r.id) == "sculpt_head") Head(s, seed);
    else if (std::string(r.id) == "sculpt_rock") Rock(s, seed);
    else Stump(s, seed);
}

// Run a recipe through the command table: the block, the levels, the strokes, the game model.
Result Run(Call& c, EditorState& ed, const Recipe& r) {
    auto& table = okay::automation::Commands();
    Value done = Value::Arr();
    auto run = [&](const char* command, const Value& params, Result& out) {
        out = table.Run(c.host(), command, params);
        Value row = Value::Obj().Set("command", Value::Str(command)).Set("ok", Value::Boolean(out.ok));
        if (!out.ok) row.Set("error", Value::Str(out.error.message));
        done.Push(std::move(row));
        return out.ok;
    };
    auto fail = [&](const std::string& what, const Result& why) { return Result::Fail(code::Failed, what + " failed: " + why.error.message, Value::Obj().Set("steps", done)); };
    double seedD = 1;
    if (c.Has("seed") && (!Finite(c.Get("seed"), seedD) || seedD < 0 || seedD > 1e6)) return Result::Fail(code::InvalidParams, "seed is a whole number from 0 to 1000000.");
    const int seed = (int)seedD;
    Steps s;
    Make(r, s, seed);
    std::string name = c.Str("name");
    if (name.empty()) { name = r.word; name[0] = (char)std::toupper((unsigned char)name[0]); }
    Value shape = s.shape;
    shape.Set("name", Value::Str(name));
    if (c.Has("position")) shape.Set("position", *c.Get("position"));
    if (c.Has("parent")) shape.Set("parent", *c.Get("parent"));
    Result r1, r2, r3, r4;
    if (!run("model.shape", shape, r1)) return fail("The block", r1);
    const std::string id = r1.data.Get("id") ? r1.data.Get("id")->string : std::string();
    Error e;
    GameObject* g = okay::automation::FindObject(ed.scene(), id, e);
    auto* mr = g ? g->GetComponent<okay::MeshRenderer>() : nullptr;
    if (!mr || !g->transform) return Result::Fail(code::Failed, "The block's object could not be found.", Value::Obj().Set("steps", done));
    okay::Color col{0.78f, 0.78f, 0.8f, 1};
    okay::automation::ReadColor(Value::Str(r.colour), col);
    if (const Value* cv = c.Get("color")) if (!okay::automation::ReadColor(*cv, col)) return Result::Fail(code::InvalidParams, "color is \"#rrggbb\" or [r, g, b].");
    mr->color = col;
    double k = 1.0;
    if (c.Has("scale") && (!Finite(c.Get("scale"), k) || k < 0.01 || k > 100)) return Result::Fail(code::InvalidParams, "scale is 0.01 to 100.");
    g->transform->localScale = okay::Vec3{1, 1, 1} * (float)(r.realScale * k);
    Value block = s.block;
    block.Push(Value::Obj().Set("op", Value::Str("multires")).Set("args", Value::Obj().Set("action", Value::Str("add")).Set("levels", Value::Num(s.levels))));
    if (!run("model.apply", Value::Obj().Set("object", Value::Str(id)).Set("steps", std::move(block)).Set("check", Value::Boolean(false)), r2)) return fail("The block and its detail levels", r2);
    const auto t0 = std::chrono::steady_clock::now();
    // The strokes go in model.apply calls of up to 64 steps each (its limit for one call).
    for (std::size_t from = 0; from < s.strokes.array.size(); from += 64) {
        Value part = Value::Arr();
        for (std::size_t i = from; i < std::min(s.strokes.array.size(), from + 64); ++i) part.Push(s.strokes.array[i]);
        if (!run("model.apply", Value::Obj().Set("object", Value::Str(id)).Set("steps", std::move(part)).Set("check", Value::Boolean(false)), r3)) return fail("The sculpt strokes", r3);
    }
    const double sculptSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    Value out = Value::Obj().Set("object", Value::Str(g->name)).Set("id", Value::Str(id)).Set("recipe", Value::Str(r.id)).Set("about", Value::Str(r.about))
                    .Set("levels", Value::Num(s.levels)).Set("strokes", Value::Num((double)s.strokes.array.size())).Set("triangles", Value::Num(mr->mesh.TriangleCount()))
                    .Set("sculptSeconds", Value::Num(std::round(sculptSeconds * 100) / 100));
    const Value* gr = c.Get("gameReady");
    const bool game = !gr || !gr->IsBool() || gr->boolean;
    if (game) {
        double faces = r.gameFaces;
        if (c.Has("faces") && (!Finite(c.Get("faces"), faces) || faces < 8 || faces > 100000)) return Result::Fail(code::InvalidParams, "faces is from 8 to 100000.");
        if (!run("model.to_game_ready", Value::Obj().Set("object", Value::Str(id)).Set("faces", Value::Num(std::floor(faces))).Set("size", Value::Num(512)), r4)) return fail("The game model", r4);
        out.Set("game", r4.data);
    }
    out.Set("steps", std::move(done)).Set("recipeSteps", Value::Obj().Set("shape", s.shape).Set("block", s.block).Set("levels", Value::Num(s.levels)).Set("strokes", Value::Num((double)s.strokes.array.size())))
        .Set("note", Value::Str("The sculpt keeps its detail levels: model.apply op multires show level 0 shows the block. The game model (when made) stands in its place; the sculpt is switched off."));
    GameObject* shown = g;
    if (game && r4.data.Get("id")) if (GameObject* low = okay::automation::FindObject(ed.scene(), r4.data.Get("id")->string, e)) shown = low;
    ed.Select(shown);
    return Result::Ok(std::move(out));
}

} // namespace sculpt

// ---- Building ----------------------------------------------------------------------------------------------------------

/// The parts as given, or a recipe's; `name` gets the recipe's word when none was given.
bool PartsList(Call& c, Value& parts, std::string& name, std::string& why) {
    if (c.Has("recipe")) {
        const Word* w = FindWord(c.Str("recipe"));
        const char* text = w && w->parts ? PartsOf(w->parts) : PartsOf(c.Str("recipe"));
        if (!text) {
            why = "There is no parts recipe '" + c.Str("recipe") + "'. Parts recipes:";
            for (const PartsRecipe& p : PartsRecipes()) why += std::string(" ") + p.id;
            why += ". Sculpt recipes:";
            for (const sculpt::Recipe& p : sculpt::Recipes()) why += std::string(" ") + p.id;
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
    if (c.Has("recipe") && !FindWord(c.Str("recipe")))
        if (const sculpt::Recipe* r = sculpt::Find(c.Str("recipe"))) return sculpt::Run(c, ed, *r);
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
        m.mesh.SetWholePart(m.name);   // the part's faces carry its name (Mesh::triPart), so it is still found once joined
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
    r.Add(EditorCommand("model.build", "Build a model from parts in one call and ONE undo step: each part is a shape with real sizes in metres (box, cylinder, sphere, cone, prism, stairs, lathe profile, outline pushed into depth, pipe), placed by the middle of its box (or its bottom with pivot bottom) at a point from the model's foot, turned, coloured, smooth-shaded when round, and changed further with model.apply's steps; the parts go under one object. Or a recipe's parts (table_lamp, floor_lamp, bench, stool, bottle, mug, vase, traffic_cone), whose answer is model.measure's. Or a sculpt recipe (sculpt_head, sculpt_rock, sculpt_stump: a low block, detail levels, brush strokes through model.apply, then model.to_game_ready), whose answer lists the steps run and the game model.",
              {Arg("parts", ParamType::Array, "[{name, shape, width, height, depth, radius, sides, rings, steps, points, closed, straight, pivot (centre|bottom), at: [x,y,z], rotation: [x,y,z], color, smooth (true|false|angle), ops: [model.apply steps]}]. +y is up, the front faces +z, at is from the model's foot."),
               Arg("recipe", ParamType::String, "Instead of parts: a parts recipe or its word (\"table lamp\", \"bench\" ...), or a sculpt recipe (sculpt_head or \"head\", sculpt_rock or \"layered rock\", sculpt_stump or \"tree stump\")."),
               Arg("seed", ParamType::Integer, "Sculpt recipes: another number gives another rock or stump (the same number, the same model). Default 1."),
               Arg("gameReady", ParamType::Boolean, "Sculpt recipes: finish with model.to_game_ready (default true)."),
               Arg("faces", ParamType::Integer, "Sculpt recipes: faces of the game model (default: the recipe's)."),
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
