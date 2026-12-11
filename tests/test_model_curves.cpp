// Curves, surfaces from curves and constraints through the command table (docs/design/automation_capabilities.md, rows
// M-36 to M-39): model.curve.make / edit / list (kept on the object, saved with the scene), model.shape's loft, sweep,
// revolve, patch and skin (from points, curve objects by name and curve definitions), the same shapes as recipe parts,
// the deform rows as recipe part steps, and model.constrain over a model's parts (solve, keep true after an edit,
// refuse a conflict). With OKAY_SHOT_DIR set it saves pictures.
#include "test_framework.hpp"

#include "automation_modeling_driver.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/Transform.hpp"

using namespace okay;
using modeltest::Driver;
using modeltest::J;
using json::Value;

namespace {

void Shot(const Mesh& m, const std::string& name) {
    const char* dir = modeltest::ShotDir();
    if (!dir) return;
    using namespace okay::modeling;
    ViewModel(m, ViewSide::Corner, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_corner.png");
    ViewModel(m, ViewSide::Front, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_front.png");
}
bool Sound(const Mesh& m) {
    const modeling::MeshCheckReport r = modeling::CheckMesh(m);
    if (!r.ok) std::printf("    check: %s\n", r.Text().c_str());
    return r.ok;
}
double Num(const Value& v, const char* k) { const Value* x = v.Get(k); return x && x->IsNumber() ? x->number : -1e9; }
// Every mesh under an object, joined in the object's space (a recipe model is a root with part objects).
Mesh Joined(GameObject* root) {
    Mesh out;
    std::vector<GameObject*> st{root};
    while (!st.empty()) {
        GameObject* g = st.back(); st.pop_back();
        if (auto* mr = g->GetComponent<MeshRenderer>()) {
            Mesh m = mr->mesh;
            for (Vec3& v : m.vertices) v = root->transform->InverseTransformPoint(g->transform->TransformPoint(v));
            out.Add(m, Vec3{0, 0, 0});
        }
        for (auto* ch : g->transform->Children()) st.push_back(ch->gameObject);
    }
    return out;
}

void CurveCommands(Driver& d) {
    RUN_SUITE("model.curve.*: make, edit, list; kept on the object and saved with the scene");
    automation::Result r = d.Run("model.curve.make", R"J({"name": "Rim", "kind": "arc", "centre": [0, 1, 0], "radius": 0.3, "plane": "xz"})J");
    CHECK(r.ok);
    CHECK(r.ok && r.data.Get("closed") && r.data.Get("closed")->boolean);
    CHECK_NEAR(Num(r.data, "length"), 32 * 2 * 0.3 * std::sin(3.14159265 / 32), 2e-3);   // 32 points on an exact circle (answers are rounded to 1 mm)
    r = d.Run("model.curve.make", R"J({"name": "Path", "kind": "polyline", "points": [[0, 0, 0], [0, 1, 0], [1, 1, 0], [1, 2, 0]], "fillets": [{"corner": 1, "radius": 0.3, "segments": 6}]})J");
    CHECK(r.ok);
    const double before = Num(r.data, "length");
    r = d.Run("model.curve.edit", R"J({"object": "Path", "fillet": {"corner": 2, "radius": 0.3, "segments": 6}})J");
    CHECK(r.ok);
    // Two rounded corners: each cuts 2r and adds a quarter circle of r (to within the 6-piece sampling).
    CHECK_NEAR(Num(r.data, "length"), before - 2 * 0.3 + 3.14159265 * 0.3 / 2 * 0.995, 0.01);
    r = d.Run("model.curve.edit", R"J({"object": "Path", "move": {"point": 3, "by": [0, 0.5, 0]}})J");
    CHECK(r.ok);
    CHECK(!d.Run("model.curve.edit", R"J({"object": "Rim", "move": {"point": 0, "by": [0, 1, 0]}})J").ok);   // an arc has no points to move
    CHECK(!d.Run("model.curve.make", R"J({"kind": "spiral"})J").ok);
    r = d.Run("model.curve.list");
    CHECK(r.ok && r.data.Get("curves") && r.data.Get("curves")->array.size() == 2);
    r = d.Run("model.curve.list", R"J({"object": "Path"})J");
    CHECK(r.ok && r.data.Get("definition") && r.data.Get("definition")->Get("fillets")->array.size() == 2);
    // The definition rides on the object through a scene save and load.
    const std::string text = SceneSerializer::Serialize(d.ed.scene());
    Scene back;
    std::string err;
    CHECK(SceneSerializer::Deserialize(back, text, &err));
    GameObject* p = back.Find("Path");
    CHECK(p && !p->modelCurve.empty() && p->modelCurve == d.ed.scene().Find("Path")->modelCurve);
}

void Surfaces(Driver& d) {
    RUN_SUITE("model.shape: loft, sweep, revolve, patch and skin");
    // A loft through two curve objects by name and a point list.
    CHECK(d.Run("model.curve.make", R"J({"name": "Base", "kind": "arc", "centre": [0, 0, 0], "radius": 0.4, "samples": 48})J").ok);
    automation::Result r = d.Run("model.shape", R"J({"kind": "loft", "name": "Bottle", "sections": ["Base", {"kind": "arc", "centre": [0, 0.8, 0], "radius": 0.42, "samples": 48},
        {"kind": "arc", "centre": [0, 1.1, 0], "radius": 0.15, "samples": 48}, {"kind": "arc", "centre": [0, 1.4, 0], "radius": 0.15, "samples": 48}], "between": 2, "position": [3, 0, 0]})J");
    CHECK(r.ok);
    Mesh* m = d.MeshOf("Bottle");
    CHECK(m && Sound(*m));
    if (m) Shot(*m, "lanec_cmd_bottle");
    r = d.Run("model.shape", R"J({"kind": "sweep", "name": "Rail", "path": "Path", "profile": [[-0.05, -0.02], [0.05, -0.02], [0.05, 0.02], [-0.05, 0.02]], "twist": 90, "scales": [1, 2], "position": [5, 0, 0]})J");
    CHECK(r.ok);
    m = d.MeshOf("Rail");
    CHECK(m && Sound(*m));
    r = d.Run("model.shape", R"J({"kind": "revolve", "name": "Bowl", "points": [[0, 0], [0.3, 0], [0.45, 0.2], [0.5, 0.25], [0.4, 0.22], [0.27, 0.05], [0, 0.05]], "to": 360, "sides": 32, "position": [7, 0, 0]})J");
    CHECK(r.ok);
    m = d.MeshOf("Bowl");
    CHECK(m && Sound(*m));
    if (m) Shot(*m, "lanec_cmd_bowl");
    r = d.Run("model.shape", R"J({"kind": "patch", "name": "Hood", "bottom": [[0, 0, 0], [0.5, 0.1, 0], [1, 0, 0]], "top": [[0, 0, 1], [0.5, 0.3, 1], [1, 0, 1]],
        "left": [[0, 0, 0], [0, 0.1, 0.5], [0, 0, 1]], "right": [[1, 0, 0], [1, 0.1, 0.5], [1, 0, 1]], "nu": 10, "nv": 10, "position": [9, 0, 0]})J");
    CHECK(r.ok);
    m = d.MeshOf("Hood");
    CHECK(m && m->TriangleCount() == 200);
    r = d.Run("model.shape", R"J({"kind": "skin", "name": "Stick", "joints": [[0, 0, 0, 0.1], [0, 0.5, 0, 0.08], [0, 1, 0.1, 0.05]], "bones": [[0, 1], [1, 2]], "position": [11, 0, 0]})J");
    CHECK(r.ok);
    m = d.MeshOf("Stick");
    CHECK(m && Sound(*m));
    CHECK(!d.Run("model.shape", R"J({"kind": "loft", "sections": ["NoSuchCurve", "Base"]})J").ok);
    CHECK(!d.Run("model.shape", R"J({"kind": "patch", "bottom": [[0, 0, 0], [1, 0, 0]], "top": [[0, 0, 1], [3, 0, 1]], "left": [[0, 0, 0], [0, 0, 1]], "right": [[1, 0, 0], [1, 0, 1]]})J").ok);
}

void RecipeParts(Driver& d) {
    RUN_SUITE("recipes: curve shapes as parts, deform rows as part steps, constraints kept through an edit");
    const char* vase = R"J({"recipe": {"name": "Vase set", "params": {"h": {"default": 0.5, "min": 0.2, "max": 1.0}},
        "parts": [{"name": "table", "shape": "box", "size": [1.0, 0.7, 0.6], "at": [0, 0.35, 0]},
                  {"name": "vase", "shape": "revolve", "points": [[0, 0], [0.08, 0], [0.12, "h*0.3"], [0.06, "h*0.8"], [0.08, "h"], [0, "h"]], "sides": 24, "at": [0.2, 2, 0.1],
                   "ops": [{"id": "pinch", "op": "lattice", "args": {"top_width": 0.8, "top_depth": 0.8}}]},
                  {"name": "rail", "shape": "sweep", "path": {"kind": "arc", "centre": [0, 0, 0], "radius": 0.3, "from": 0, "to": 180, "plane": "xy"}, "radius": 0.02, "at": [-0.3, 1, 0]}],
        "constraints": [{"kind": "on_top", "a": "vase", "b": "table"}, {"kind": "on_top", "a": "rail", "b": "table"},
                        {"kind": "centred", "a": "vase", "b": "table", "axis": "z"}]},
        "name": "VaseSet", "position": [0, 0, 6]})J";
    automation::Result r = d.Run("model.recipe.make", vase);
    CHECK(r.ok);
    GameObject* root = d.ed.scene().Find("VaseSet");
    CHECK(root != nullptr);
    if (!root) return;
    Mesh all = Joined(root);
    Vec3 lo, hi;
    all.Bounds(lo, hi);
    CHECK_NEAR(hi.y, 0.7 + 0.5, 2e-3);   // the vase stands on the table, h high
    r = d.Run("model.recipe.edit", R"J({"object": "VaseSet", "values": {"h": 0.8}})J");
    CHECK(r.ok);
    all = Joined(root);
    all.Bounds(lo, hi);
    CHECK_NEAR(hi.y, 0.7 + 0.8, 2e-3);   // still on the table after the edit
    Shot(all, "lanec_recipe_vase_set");
    // A recipe whose constraints conflict is refused with the constraint's path.
    r = d.Run("model.recipe.make", R"J({"recipe": {"name": "Bad", "parts": [{"name": "a", "shape": "box"}, {"name": "b", "shape": "box"}],
        "constraints": [{"kind": "on_top", "a": "a", "b": "b"}, {"kind": "height", "a": "a", "value": 5}, {"kind": "height", "a": "b", "value": 0}]}, "name": "Bad"})J");
    CHECK(!r.ok && r.error.message.find("constraints[") != std::string::npos);
}

void Constrain(Driver& d) {
    RUN_SUITE("model.constrain: add (solved at once), list, solve again after an edit, refuse a conflict");
    automation::Result r = d.Run("model.recipe.make", R"J({"recipe": {"name": "Shelf", "parts": [{"name": "board", "repeat": 3, "shape": "box", "size": [1, 0.03, 0.3], "at": [0, "i*0.5 + 0.2", 0]},
        {"name": "side", "repeat": {"values": [-1, 1], "as": "s"}, "shape": "box", "size": [0.03, 1.4, 0.3], "at": ["s*0.6", 0.7, 0]}]}, "name": "Shelf", "position": [0, 0, -6]})J");
    CHECK(r.ok);
    r = d.Run("model.constrain", R"J({"object": "Shelf", "action": "add", "constraints": [
        {"kind": "gap", "a": "side/0", "b": "board/0", "axis": "x", "value": 0}, {"kind": "gap", "a": "board/0", "b": "side/1", "axis": "x", "value": 0},
        {"kind": "aligned", "a": "board/1", "b": "board/0", "axis": "x", "side": "centre"}, {"kind": "aligned", "a": "board/2", "b": "board/0", "axis": "x", "side": "centre"},
        {"kind": "height", "a": "board/0", "value": 0.1}, {"kind": "height", "a": "side/0", "value": 0}, {"kind": "height", "a": "side/1", "value": 0},
        {"kind": "distance", "a": "board/0", "b": "board/1", "axis": "y", "value": 0.45}, {"kind": "distance", "a": "board/1", "b": "board/2", "axis": "y", "value": 0.45}]})J");
    CHECK(r.ok);
    if (r.ok) std::printf("  solved: worst %.2e, %d free directions, %zu parts moved\n", Num(r.data, "worst"), (int)Num(r.data, "freeDirections"), r.data.Get("moved")->array.size());
    CHECK(r.ok && Num(r.data, "worst") < 1e-4);
    r = d.Run("model.constrain", R"J({"object": "Shelf", "action": "list"})J");
    CHECK(r.ok && r.data.Get("constraints")->array.size() == 9);
    // An edit by hand: a side slides out; solving again brings the boards along (the side is held where it was put).
    CHECK(d.Run("model.part.edit", R"J({"object": "Shelf", "part": "side/1", "move": [0.2, 0, 0]})J").ok);
    r = d.Run("model.constrain", R"J({"object": "Shelf", "fixed": ["side/1"]})J");
    CHECK(r.ok && Num(r.data, "worst") < 1e-4);
    // A conflict: the top board above the sides' top is impossible with "height" on the sides and the gap rule... refused, nothing moved.
    Mesh before = Joined(d.ed.scene().Find("Shelf"));
    r = d.Run("model.constrain", R"J({"object": "Shelf", "action": "add", "fixed": ["side/0", "side/1"], "constraints": [{"kind": "equal", "a": "board/0", "b": "side/0", "axis": "x"}]})J");
    CHECK(!r.ok && r.error.code == automation::code::Refused);
    CHECK(r.error.details.Get("unmet") && !r.error.details.Get("unmet")->array.empty());
    Mesh after = Joined(d.ed.scene().Find("Shelf"));
    CHECK(before.vertices.size() == after.vertices.size());
    float moved = 0;
    for (std::size_t i = 0; i < std::min(before.vertices.size(), after.vertices.size()); ++i) moved = std::max(moved, (before.vertices[i] - after.vertices[i]).Magnitude());
    CHECK(moved < 1e-6f);
    r = d.Run("model.constrain", R"J({"object": "Shelf", "action": "list"})J");
    CHECK(r.ok && r.data.Get("constraints")->array.size() == 9);   // the refused one was not kept
    Shot(Joined(d.ed.scene().Find("Shelf")), "lanec_constrained_shelf");
}

} // namespace

int main() {
    RUN_SUITE("model_curves");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    {
        Driver d;
        CurveCommands(d);
        Surfaces(d);
        RecipeParts(d);
        Constrain(d);
    }
    TEST_MAIN_RESULT();
}
