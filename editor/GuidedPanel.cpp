#include "GuidedPanel.hpp"
#include <chrono>
#include "EditorWidgets.hpp"
#include "imgui.h"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Modeling/Guided.hpp"
#include "okay/Modeling/GuidedRig.hpp"
#include "okay/Components/Character.hpp"
#include "okay/Render/ModelImport.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Modeling/MeshAsset.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>

namespace oked::guided_ui {

namespace fs = std::filesystem;
namespace gd = okay::modeling::guided;
using okay::GameObject;
using okay::MeshRenderer;
using okay::modeling::PolyMesh;

namespace {

// ---- State that lives between frames ---------------------------------------------------------------------
struct State {
    int category = 0;
    std::string templateId;             // the template whose designs are shown
    std::string startId;                // the chosen starting design ("" = the first)
    int userStart = -1;                 // index into the user templates when one is chosen
    char objName[64] = "Fence";

    // The model being customised (the selected object, when it is a guided model).
    std::string path;                   // its mesh asset path
    bool loaded = false;
    bool hasRecipe = false;
    std::string loadError;
    gd::Recipe stored;                  // what the sidecar holds
    gd::Recipe pending;                 // what the panel is editing
    std::uint64_t analysisKey = 0;
    gd::Analysis analysis;
    double keyTime = -1;                // when the mesh was last fingerprinted (it is not hashed every frame)
    // What the last change cost, shown in the panel (milliseconds).
    struct Cost { double analyse = 0, build = 0, mesh = 0, save = 0, total = 0; int triangles = 0; bool fast = false; std::string what; } cost;
    double previewMs = 0;               // the last drag preview
    // A drag preview: the model follows the slider at Medium detail; the real mesh waits here until the slider is let go.
    bool previewing = false;
    okay::Mesh previewBackup;
    MeshRenderer* previewMr = nullptr;
    gd::PreviewThrottle throttle;

    std::map<std::string, gd::GuidedHistory> history;   // per model path

    // A change waiting for the user's decision about hand-edited parts.
    bool conflictOpen = false;
    gd::RegenResult conflict;
    gd::Recipe conflictNext;

    bool confirmConvert = false;

    // User library (templates and parts) read from <Assets>/GuidedTemplates.
    std::vector<gd::UserTemplate> userTemplates;
    std::vector<gd::UserPart> userParts;
    std::string libraryDir;
    bool libraryLoaded = false;

    char saveName[64] = "My fence";
    char partName[64] = "My part";
    int partSlot = 0;
    bool drawing = false;               // click-to-draw path is on
    GameObject* drawObj = nullptr;
    float snap = 0.25f;                 // path points snap to this grid (0 = off)
    bool collide = true;                // new models get an exact mesh collider
};
State& S() { static State s; return s; }

std::string AssetsDir(Host& h) {
    const auto& ed = *h.ed;
    if (!ed.projectDir().empty()) return (fs::path(ed.projectDir()) / "Assets").string();
    if (!ed.path().empty()) return fs::path(ed.path()).parent_path().string();
    return (fs::current_path() / "Assets").string();
}
std::string LibraryDir(Host& h) { return (fs::path(AssetsDir(h)) / "GuidedTemplates").string(); }

void RefreshLibrary(Host& h) {
    State& s = S();
    s.libraryDir = LibraryDir(h);
    s.userTemplates = gd::LoadUserTemplates(s.libraryDir);
    s.userParts = gd::LoadUserParts(s.libraryDir);
    s.libraryLoaded = true;
}

void Log(Host& h, const std::string& m, int level = 0) { if (h.log) h.log(m, level); }

std::string SafeName(const std::string& n) {
    std::string b;
    for (char c : n) b += (std::isalnum((unsigned char)c) || c == '-' || c == '_') ? c : '_';
    return b.empty() ? std::string("Model") : b;
}

// Where a model's mesh file really is. A scene stores the path as typed; an example scene refers to its files by name and the
// loader also looks next to the scene, so do the same here.
std::string ResolveMeshPath(Host& h, const std::string& p) {
    std::error_code ec;
    if (p.empty() || fs::exists(p, ec)) return p;
    if (!h.ed->path().empty()) {
        const fs::path beside = fs::path(h.ed->path()).parent_path() / fs::path(p).filename();
        if (fs::exists(beside, ec)) return beside.string();
    }
    return p;
}

// What the panel knows about the selected object: its mesh asset and, if there is one, its recipe.
void LoadSelected(Host& h, MeshRenderer* mr) {
    State& s = S();
    const std::string raw = mr ? mr->meshPath : std::string();
    if (s.loaded && s.path == raw) return;
    s.loaded = true;
    s.hasRecipe = false;
    s.loadError.clear();
    s.analysisKey = 0;
    s.path = raw;
    if (raw.empty()) return;
    const std::string p = ResolveMeshPath(h, raw);
    std::error_code ec;
    if (!fs::exists(gd::SidecarPath(p), ec)) return;
    std::string err;
    gd::Recipe r;
    if (gd::LoadRecipe(gd::SidecarPath(p), r, &err)) {
        s.stored = r; s.pending = r; s.hasRecipe = true;
        if (p != raw) { mr->meshPath = p; s.path = p; }   // from now on the object points at the real file
    } else s.loadError = err;
}

void Invalidate() { S().loaded = false; S().analysisKey = 0; }

double NowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// Fingerprint of the mesh as drawn plus the recipe: what the cached analysis was made for.
std::uint64_t KeyNow(MeshRenderer* mr, const gd::Recipe& r) {
    return okay::modeling::GeometryHash(mr->mesh) * 31u + std::hash<std::string>()(r.Serialize());
}

// Put the real mesh back after a drag preview (the slider was let go without a change, or the change is about to be applied).
void EndPreview(MeshRenderer* mr) {
    State& s = S();
    if (!s.previewing) return;
    if (mr && mr == s.previewMr) mr->mesh = std::move(s.previewBackup);
    s.previewBackup = okay::Mesh();
    s.previewing = false;
    s.previewMr = nullptr;
    s.throttle.Reset();
}

bool SaveFiles(Host& h, MeshRenderer* mr, const gd::Recipe& r) {
    std::string err;
    if (!okay::modeling::SaveMeshAsset(mr->meshPath, mr->mesh, &err)) { Log(h, "Couldn't save the model file: " + err, 2); return false; }
    mr->meshPathHash = okay::modeling::GeometryHash(mr->mesh);
    if (!gd::SaveRecipe(gd::SidecarPath(mr->meshPath), r, &err)) { Log(h, "Couldn't save the guided recipe: " + err, 2); return false; }
    return true;
}

void SetMesh(MeshRenderer* mr, const PolyMesh& pm, float detail, bool smoothFromMedium = false) {
    mr->mesh = pm.ToMesh();
    mr->mesh.name = "";
    if (detail >= (smoothFromMedium ? 0.9f : 1.5f)) mr->mesh.ComputeAutoSmoothNormals(40.0f);   // organic characters are smooth from Medium; other models from High
    mr->color = okay::Color{1, 1, 1, 1};   // faces carry their own colours
}

// Make a new model object from a recipe: a MeshRenderer, a .okaymesh in Assets and the recipe next to it.
bool CreateModel(Host& h, const gd::Recipe& recipe, const std::string& name) {
    std::string err;
    const PolyMesh pm = gd::Create(recipe, &err);
    if (pm.faces.empty()) { Log(h, "Couldn't create the model: " + (err.empty() ? std::string("nothing was generated") : err), 2); return false; }
    auto& ed = *h.ed;
    const fs::path dir = AssetsDir(h);
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string base = SafeName(name);
    fs::path path = dir / (base + ".okaymesh");
    for (int n = 2; fs::exists(path, ec) || fs::exists(gd::SidecarPath(path.string()), ec); ++n) path = dir / (base + "_" + std::to_string(n) + ".okaymesh");
    ed.PushUndo();
    GameObject* go = ed.scene().CreateGameObject(name);
    MeshRenderer* mr = go->AddComponent<MeshRenderer>();
    SetMesh(mr, pm, gd::DetailOf(recipe), recipe.templateId == "human" && (int)recipe.Param("style", 0) != 1);
    if (S().collide) { go->AddComponent<okay::MeshCollider3D>(); }
    mr->meshPath = path.string();
    if (!SaveFiles(h, mr, recipe)) { ed.scene().DestroyImmediate(go); return false; }
    ed.SettleSpawn(go);
    ed.Select(go);
    ed.view3D = true;
    ed.dirty = true;
    Invalidate();
    S().history[path.string()].Clear();
    Log(h, "Created " + name + " from the guided designs (" + std::to_string(pm.faces.size()) + " faces). It is an ordinary mesh: Fix the surface works on it.");
    return true;
}

// Rebuild the model from `next`, keeping everything the user did by hand (see Guided.hpp). Returns true when the mesh changed.
// A model nobody touched (the cached analysis says so for the mesh as it is now) is simply built again: no reading back of the
// mesh, no matching of faces, no analysis afterwards. Every step is timed for the line the panel shows.
bool Apply(Host& h, GameObject* go, MeshRenderer* mr, const gd::Recipe& next, const gd::RegenOptions& opt, const std::string& what) {
    State& s = S();
    EndPreview(mr);   // the real mesh first: the preview must never be mistaken for the user's edits
    if (h.leaveEditMode) h.leaveEditMode(go);
    State::Cost c; c.what = what;
    const double t0 = NowMs();
    const bool fast = s.analysis.ok && gd::IsUntouched(s.analysis) && s.analysisKey != 0 && s.analysisKey == KeyNow(mr, s.stored);
    PolyMesh cur;
    gd::RegenResult r;
    if (fast) {
        r = gd::RegenerateUntouched(s.stored, next);
        c.fast = true;
    } else {
        cur = PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f});
        r = gd::Regenerate(cur, s.stored, next, opt);
    }
    c.build = NowMs() - t0;
    if (r.needsDecision) {
        s.conflictOpen = true;
        s.conflict = r;
        s.conflictNext = next;
        return false;
    }
    if (!r.ok) { Log(h, what + ": " + r.message, 1); s.pending = s.stored; return false; }
    gd::GuidedState before;
    before.recipe = s.stored;
    if (fast) before.fromRecipe = true;   // an untouched model is its design: keep the recipe, not a copy of the mesh
    else before.mesh = cur;
    s.history[s.path].Push(before);
    h.ed->PushUndo();   // one undo step for the whole drag: a slider only gets here when it is let go
    const double t1 = NowMs();
    SetMesh(mr, r.mesh, gd::DetailOf(r.recipe), r.recipe.templateId == "human" && (int)r.recipe.Param("style", 0) != 1);
    c.mesh = NowMs() - t1;
    c.triangles = mr->mesh.TriangleCount();
    const double t2 = NowMs();
    const bool saved = SaveFiles(h, mr, r.recipe);
    c.save = NowMs() - t2;
    if (!saved) return false;
    s.stored = r.recipe; s.pending = r.recipe;
    if (fast) { s.analysis = gd::UntouchedAnalysis(r.recipe); s.analysisKey = KeyNow(mr, s.stored); }   // still untouched: no need to analyse again
    else s.analysisKey = 0;
    c.total = NowMs() - t0;
    s.cost = c;
    h.ed->dirty = true;
    Log(h, what + ": " + r.message + " (" + std::to_string((int)(c.total + 0.5)) + " ms)");
    return true;
}

// ---- Parameter widgets ------------------------------------------------------------------------------------
// Returns true when the user finished a change (released a slider, toggled, chose).
bool ParamWidget(const gd::ParamDef& p, gd::Recipe& r, bool* dragged = nullptr) {
    ImGui::PushID(p.id.c_str());
    bool done = false;
    double& v = r.params[p.id];
    // in a form's label column (UI round 18) the box fills the value column, as in the Inspector; else 220 px with its label after it
    if (!(OkayUI::LabelColumnWidth() > 0.0f)) ImGui::SetNextItemWidth(oked::UiPx(220));
    switch (p.kind) {
        case gd::ParamDef::Kind::Float: {
            float f = (float)v;
            if (ImGui::SliderFloat(p.label.c_str(), &f, (float)p.min, (float)p.max, "%.3f")) { v = f; if (dragged) *dragged = true; }
            done = ImGui::IsItemDeactivatedAfterEdit();
            break;
        }
        case gd::ParamDef::Kind::Int: {
            int i = (int)v;
            if (ImGui::SliderInt(p.label.c_str(), &i, (int)p.min, (int)p.max)) { v = i; if (dragged) *dragged = true; }
            done = ImGui::IsItemDeactivatedAfterEdit();
            break;
        }
        case gd::ParamDef::Kind::Bool: {
            bool b = v >= 0.5;
            if (ImGui::Checkbox(p.label.c_str(), &b)) { v = b ? 1 : 0; done = true; }
            break;
        }
        case gd::ParamDef::Kind::Choice: {
            int i = (int)v;
            if (ImGui::BeginCombo(p.label.c_str(), i >= 0 && i < (int)p.choices.size() ? p.choices[i].c_str() : "")) {
                for (int k = 0; k < (int)p.choices.size(); ++k)
                    if (ImGui::Selectable(p.choices[k].c_str(), k == i)) { v = k; done = true; }
                ImGui::EndCombo();
            }
            break;
        }
    }
    if (!p.tip.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", p.tip.c_str());
    ImGui::PopID();
    return done;
}

// Detail: one slider from blocky low poly (0%) to finest (100%), four presets, the live triangle count, and a question
// before anything above ~250,000 triangles is built.
constexpr int kBigTriangles = 250000;
int TrianglesFor(const gd::Recipe& base, float detail) {
    gd::Recipe r = base; r.params[gd::kDetailParam] = detail;
    return gd::TriangleCount(gd::Create(r));
}
bool DetailWidget(const gd::Template& t, gd::Recipe& pending, const gd::Recipe& stored, int trianglesNow) {
    // (The triangle count used to be rebuilt from the recipe every time a setting changed, which built the whole model on every
    // slider tick. The model on screen already has it, and a level that is about to be built is counted once, when chosen.)
    static float s_ask = -1.0f;   // a value waiting for the "this is big" answer
    static int s_askTris = 0;
    float cur = std::min(std::max((float)pending.Param(gd::kDetailParam, 1), 0.0f), 3.0f);
    bool done = false;
    auto choose = [&](float v) {
        const int n = TrianglesFor(pending, v);
        if (n > kBigTriangles && v > cur) { s_ask = v; s_askTris = n; ImGui::OpenPopup("Very detailed model##big"); }
        else { pending.params[gd::kDetailParam] = v; done = true; }
    };
    float pct = cur * 100.0f / 3.0f;
    if (!(OkayUI::LabelColumnWidth() > 0.0f)) ImGui::SetNextItemWidth(oked::UiPx(220));   // (as ParamWidget)
    if (ImGui::SliderFloat("Detail##slider", &pct, 0.0f, 100.0f, "%.0f%%")) pending.params[gd::kDetailParam] = pct * 3.0f / 100.0f;   // preview number only
    if (ImGui::IsItemDeactivatedAfterEdit()) { const float v = (float)pending.Param(gd::kDetailParam, 1); pending.params[gd::kDetailParam] = cur; choose(v); }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("0%% is simple blocky low poly, 100%% is the finest detail (smooth curves, trim, bolts, tread, window frames, fingers). The model is rebuilt when you let go.");
    const char* names[4] = {"Low", "Medium", "High", "Ultra"};
    for (int lv = 0; lv < 4; ++lv) {
        if (lv) ImGui::SameLine();
        if (ImGui::SmallButton((std::string(names[lv]) + "##detailpreset").c_str())) choose((float)lv);
    }
    ImGui::TextDisabled("%d triangles now", trianglesNow);
    if (ImGui::BeginPopupModal("Very detailed model##big", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("This detail level makes about %d triangles.", s_askTris);
        ImGui::TextWrapped("That can make the editor and the game slower. You can go back to a lower level at any time.");
        if (ImGui::Button("Build it")) { pending.params[gd::kDetailParam] = s_ask; done = true; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##big")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    (void)t; (void)stored;
    return done;
}

// The designs a slot can take: the template's own plus user parts made for that slot.
struct DesignChoice { std::string id, name; };
std::vector<DesignChoice> DesignsFor(const gd::Template& t, const gd::SlotDef& slot, const gd::Recipe& r) {
    State& s = S();
    std::vector<DesignChoice> v;
    for (const auto& d : slot.designs) v.push_back({d.id, d.name});
    std::set<std::string> seen;
    for (const auto& up : s.userParts) if (up.slot == slot.id) { v.push_back({"user:" + up.id, "My part: " + up.name}); seen.insert(up.id); }
    for (const auto& kv : r.userParts) if (kv.second.slot == slot.id && !seen.count(kv.first)) v.push_back({"user:" + kv.first, "My part: " + kv.second.name});
    (void)t;
    return v;
}
std::string DesignName(const std::vector<DesignChoice>& v, const std::string& id) {
    for (const auto& d : v) if (d.id == id) return d.name;
    return id;
}
// Make sure a chosen user part travels with the recipe.
void Embed(gd::Recipe& r, const std::string& design) {
    if (design.rfind("user:", 0) != 0) return;
    const std::string id = design.substr(5);
    if (r.userParts.count(id)) return;
    for (const auto& up : S().userParts) if (up.id == id) { r.userParts[id] = up; return; }
}

// ---- The decision window --------------------------------------------------------------------------------
void DrawConflict(Host& h, GameObject* go, MeshRenderer* mr) {
    State& s = S();
    if (s.conflictOpen) { ImGui::OpenPopup("Parts you edited by hand##guided"); s.conflictOpen = false; }
    if (!ImGui::BeginPopupModal("Parts you edited by hand##guided", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("This change would rebuild parts you edited by hand. Nothing has been changed yet. What should happen to them?");
    ImGui::Separator();
    int shown = 0;
    for (const auto& c : s.conflict.conflicts) {
        if (shown++ >= 12) { ImGui::TextDisabled("... and %d more", (int)s.conflict.conflicts.size() - 12); break; }
        ImGui::BulletText("%s: %s", c.id.c_str(), c.why.c_str());
    }
    ImGui::Separator();
    gd::RegenOptions opt;
    bool go2 = false;
    if (ImGui::Button("Keep my edits")) { opt.all = gd::Decision::Keep; go2 = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("These parts stop following the design and stay exactly as you made them. Everything else is rebuilt.");
    ImGui::SameLine();
    if (ImGui::Button("Discard my edits")) { opt.all = gd::Decision::Discard; go2 = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("These parts (and anything you attached to them) are rebuilt from the design. Undo brings your edits back.");
    ImGui::SameLine();
    if (ImGui::Button("Convert to regular mesh")) {
        std::string err;
        if (gd::ConvertToRegular(mr->meshPath, &err)) { Log(h, "Converted to a regular mesh: it no longer follows the guided design."); Invalidate(); }
        else Log(h, err, 1);
        ImGui::CloseCurrentPopup();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Forget the design. The mesh stays exactly as it is and you edit it by hand from now on.");
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) { s.pending = s.stored; ImGui::CloseCurrentPopup(); }
    if (go2) {
        ImGui::CloseCurrentPopup();
        const gd::Recipe next = s.conflictNext;
        Apply(h, go, mr, next, opt, "Rebuilt");
    }
    ImGui::EndPopup();
}

// ---- One part's controls ------------------------------------------------------------------------------------
void DrawPartRow(Host& h, GameObject* go, MeshRenderer* mr, const gd::Template& t, const gd::PartInfo& p, bool compact) {
    State& s = S();
    ImGui::PushID(p.id.c_str());
    const char* tag = p.state == gd::PartState::Edited ? "  [edited by you]" : p.state == gd::PartState::Deleted ? "  [removed by you]" : "";
    if (compact) ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(p.id.c_str());
    if (*tag) { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.93f, 0.78f, 0.45f, 1.0f), "%s", tag); if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", p.why.c_str()); }
    ImGui::SameLine();
    if (ImGui::SmallButton("Select") && h.selectFaces) {
        std::vector<int> faces;
        for (int i = 0; i < (int)s.analysis.faceOwner.size(); ++i) if (s.analysis.faceOwner[i] == p.id) faces.push_back(i);
        if (faces.empty()) Log(h, p.id + " has no faces left to select.", 1);
        else h.selectFaces(go, faces);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select this part's faces in Fix the surface so you can reshape it by hand.");
    const gd::SlotDef* slot = nullptr;
    for (const auto& sd : t.slots) if (sd.id == p.slot) slot = &sd;
    if (slot) {
        const std::vector<DesignChoice> choices = DesignsFor(t, *slot, s.stored);
        const std::string cur = s.stored.DesignFor(slot->id, p.id);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(oked::UiPx(150));
        if (ImGui::BeginCombo("##design", DesignName(choices, cur).c_str())) {
            for (const auto& d : choices)
                if (ImGui::Selectable(d.name.c_str(), d.id == cur)) {
                    gd::Recipe next = s.stored;
                    next.partDesign[p.id] = d.id;
                    Embed(next, d.id);
                    Apply(h, go, mr, next, {}, "Changed " + p.id + " to " + d.name);
                }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Choose another design for just this part.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Remove")) {
        gd::Recipe next = s.stored;
        next.partDesign[p.id] = "none";
        Apply(h, go, mr, next, {}, "Removed " + p.id);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Take this part off the model. It shows in 'Removed parts' below, where you can add it back.");
    ImGui::SameLine();
    if (ImGui::SmallButton("Detach")) {
        gd::Recipe next = s.stored;
        if (gd::DetachPart(next, p.id)) {
            gd::GuidedState before; before.mesh = PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f}); before.recipe = s.stored;
            s.history[s.path].Push(before);
            s.stored = next; s.pending = next; s.analysisKey = 0;
            gd::SaveRecipe(gd::SidecarPath(mr->meshPath), next);
            Log(h, p.id + " is now a regular part: changing the settings will not touch it.");
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("This part becomes plain mesh. The design no longer builds or changes it; the geometry stays.");
    ImGui::PopID();
}

// ---- The picker: category, design cards -----------------------------------------------------------------------
void DrawCreate(Host& h) {
    State& s = S();
    gd::RegisterBuiltinTemplates();
    auto& reg = gd::Registry::Instance();
    if (!s.libraryLoaded) RefreshLibrary(h);
    const auto& cats = gd::Registry::Categories();
    ImGui::SeparatorText("1. What do you want to make?");
    for (int i = 0; i < (int)cats.size(); ++i) {
        if (i) ImGui::SameLine();
        const int n = (int)reg.InCategory(cats[i]).size();
        const std::string label = cats[i] + (n ? " (" + std::to_string(n) + ")" : "");
        if (AccentToggleButton((label + "##cat" + std::to_string(i)).c_str(), s.category == i)) { s.category = i; s.templateId.clear(); s.startId.clear(); s.userStart = -1; }
    }
    const auto tpls = reg.InCategory(cats[s.category]);
    if (tpls.empty()) {
        ImGui::TextDisabled("No designs here yet. %s has none built so far; the Architecture category has the fence.", cats[s.category].c_str());
        return;
    }
    if (s.templateId.empty() || !reg.Find(s.templateId) || reg.Find(s.templateId)->category != cats[s.category]) s.templateId = tpls.front()->id;
    ImGui::SeparatorText("2. Pick a thing");
    for (size_t i = 0; i < tpls.size(); ++i) {
        if (i) {
            const float w = ImGui::CalcTextSize((tpls[i]->name).c_str()).x + 30.0f;
            if (ImGui::GetContentRegionAvail().x > w + ImGui::GetStyle().ItemSpacing.x + 8) ImGui::SameLine();
        }
        if (AccentToggleButton((tpls[i]->name + "##tpl" + tpls[i]->id).c_str(), s.templateId == tpls[i]->id)) { s.templateId = tpls[i]->id; s.startId.clear(); s.userStart = -1; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tpls[i]->description.c_str());
    }
    const gd::Template& t = *reg.Find(s.templateId);
    ImGui::TextDisabled("%s", t.description.c_str());
    ImGui::SeparatorText("3. Pick a starting design");
    if (s.startId.empty() && s.userStart < 0 && !t.starts.empty()) s.startId = t.starts.front().id;

    struct Card { std::string key, name, desc; gd::Recipe recipe; bool user = false; int userIndex = -1; };
    std::vector<Card> cards;
    for (const auto& st : t.starts) {
        Card c; c.key = t.id + ":" + st.id; c.name = st.name; c.desc = st.description;
        c.recipe = gd::DefaultRecipe(t, st.id);
        c.recipe.params["length"] = std::min(c.recipe.Param("length", 4), 4.0);
        cards.push_back(c);
    }
    for (int i = 0; i < (int)s.userTemplates.size(); ++i) {
        const auto& ut = s.userTemplates[i];
        if (ut.recipe.templateId != t.id) continue;
        Card c; c.key = t.id + ":user:" + std::to_string(i) + ":" + std::to_string(std::hash<std::string>()(ut.recipe.Serialize()) & 0xffffff);
        c.name = ut.name; c.desc = ut.description.empty() ? "Your own saved template." : ut.description; c.recipe = ut.recipe; c.user = true; c.userIndex = i;
        cards.push_back(c);
    }
    const float cardW = 148;
    const int perRow = std::max(1, (int)(ImGui::GetContentRegionAvail().x / (cardW + 10)));
    int idx = 0;
    for (const Card& c : cards) {
        if (idx++ % perRow != 0) ImGui::SameLine();
        const bool sel = c.user ? s.userStart == c.userIndex : (s.userStart < 0 && s.startId == c.key.substr(t.id.size() + 1));
        ImGui::PushID(c.key.c_str());
        ImGui::BeginGroup();
        if (ImGui::Selectable("##card", sel, 0, ImVec2(cardW, 118))) {
            if (c.user) { s.userStart = c.userIndex; s.startId.clear(); } else { s.startId = c.key.substr(t.id.size() + 1); s.userStart = -1; }
        }
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        void* tex = nullptr;
        if (h.thumb) tex = h.thumb(c.key, [&] { return gd::Create(c.recipe).ToMesh(); });
        if (tex) dl->AddImage((ImTextureID)tex, ImVec2(mn.x + 10, mn.y + 2), ImVec2(mn.x + cardW - 10, mn.y + 2 + (cardW - 20) * 0.62f));
        else dl->AddText(ImVec2(mn.x + 10, mn.y + 30), ImGui::GetColorU32(ImGuiCol_TextDisabled), "drawing...");
        dl->PushClipRect(mn, mx, true);
        dl->AddText(ImVec2(mn.x + 6, mx.y - ImGui::GetTextLineHeight() - 4), ImGui::GetColorU32(ImGuiCol_Text), c.name.c_str());
        dl->PopClipRect();
        ImGui::EndGroup();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", c.desc.c_str());
        ImGui::PopID();
    }
    ImGui::Spacing();
    ImGui::Checkbox("Solid (exact collider)##guidedcol", &s.collide);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add a Mesh Collider so the new model blocks and can be walked on. You can change it later on this page.");
    ImGui::SetNextItemWidth(oked::UiPx(180));
    ImGui::InputText("Name##objname", s.objName, sizeof(s.objName));
    ImGui::SameLine();
    if (ImGui::Button("Create##guided", ImVec2(oked::UiPx(110), 0))) {
        gd::Recipe r;
        if (s.userStart >= 0 && s.userStart < (int)s.userTemplates.size()) r = s.userTemplates[s.userStart].recipe;
        else r = gd::DefaultRecipe(t, s.startId);
        CreateModel(h, r, s.objName[0] ? s.objName : t.name);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Make this in the scene as a normal editable mesh (saved in Assets). You can then change its settings here or edit it with the usual tools.");
    if (ImGui::SmallButton("Reload my templates##guided")) RefreshLibrary(h);
    ImGui::SameLine();
    ImGui::TextDisabled("Your templates and parts live in %s", s.libraryDir.c_str());
}

// ---- The customise panel for a guided model -----------------------------------------------------------------
void DrawCustomise(Host& h, GameObject* go, MeshRenderer* mr) {
    State& s = S();
    gd::RegisterBuiltinTemplates();
    const gd::Template* tp = gd::Registry::Instance().Find(s.stored.templateId);
    if (!tp) { ImGui::TextWrapped("This model was made with the '%s' guided template, which this editor does not have. It is still an ordinary mesh.", s.stored.templateId.c_str()); return; }
    const gd::Template& t = *tp;
    ImGui::SeparatorText(("Customise: " + go->name).c_str());
    if (s.stored.templateVersion != t.version) {
        ImGui::TextColored(ImVec4(0.93f, 0.78f, 0.45f, 1.0f), "Made with version %d of %s; this editor has version %d.", s.stored.templateVersion, t.name.c_str(), t.version);
        ImGui::TextWrapped("Its parts cannot be checked against the new version, so settings are locked. Convert it to a regular mesh to keep working.");
    }
    const bool locked = s.stored.templateVersion != t.version;

    // Undo / redo of guided steps (the scene's Ctrl+Z also restores the mesh).
    {
        gd::GuidedHistory& hist = s.history[s.path];
        auto step = [&](bool undo) {
            EndPreview(mr);
            gd::GuidedState cur; cur.recipe = s.stored;
            const bool untouched = s.analysis.ok && gd::IsUntouched(s.analysis) && s.analysisKey != 0 && s.analysisKey == KeyNow(mr, s.stored);
            if (untouched) cur.fromRecipe = true; else cur.mesh = PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f});
            if (h.leaveEditMode) h.leaveEditMode(go);
            if (!(undo ? hist.Undo(cur) : hist.Redo(cur))) return;
            h.ed->PushUndo();
            SetMesh(mr, gd::StateMesh(cur), gd::DetailOf(cur.recipe), cur.recipe.templateId == "human" && (int)cur.recipe.Param("style", 0) != 1);
            s.stored = cur.recipe; s.pending = cur.recipe;
            SaveFiles(h, mr, cur.recipe);
            if (cur.fromRecipe) { s.analysis = gd::UntouchedAnalysis(cur.recipe); s.analysisKey = KeyNow(mr, s.stored); } else s.analysisKey = 0;
            h.ed->dirty = true;
        };
        ImGui::BeginDisabled(!hist.CanUndo());
        if (ImGui::Button("Undo guided step")) step(true);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!hist.CanRedo());
        if (ImGui::Button("Redo guided step")) step(false);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Convert to regular mesh")) s.confirmConvert = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Forget the design. The mesh stays exactly as it is; you edit it by hand from now on.");
    }
    {   // what the last change cost, so a slow model is visible, not a feeling
        const State::Cost& c = s.cost;
        if (c.total > 0)
            ImGui::TextDisabled("Last change: %.0f ms (build %.0f, mesh %.0f, save %.0f)%s, %d triangles. %s", c.total, c.build, c.mesh, c.save,
                                c.fast ? ", untouched model: no analysis" : "", c.triangles, c.what.c_str());
        else ImGui::TextDisabled("Last change: none yet. %d triangles.", mr->mesh.TriangleCount());
        if (s.previewMs > 0) { ImGui::SameLine(); ImGui::TextDisabled("Drag preview: %.1f ms.", s.previewMs); }
        if (s.cost.analyse > 0 && ImGui::IsItemHovered()) ImGui::SetTooltip("Reading the mesh back and checking it against the design took %.0f ms (only when the mesh or settings changed).", s.cost.analyse);
    }
    if (s.confirmConvert) { ImGui::OpenPopup("Convert to regular mesh?##guided"); s.confirmConvert = false; }
    if (ImGui::BeginPopupModal("Convert to regular mesh?##guided", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("The model keeps every face exactly as it is now. It stops following the design: the settings and part designs on this page go away for this model.");
        if (ImGui::Button("Convert")) {
            std::string err;
            if (gd::ConvertToRegular(mr->meshPath, &err)) { Log(h, go->name + " is now a regular mesh."); Invalidate(); }
            else Log(h, err, 1);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!s.hasRecipe) return;

    {   // Collision: the model is an ordinary mesh, so it can have the usual colliders.
        bool hasMesh = go->GetComponent<okay::MeshCollider3D>() != nullptr;
        bool any = go->GetComponent<okay::Collider3D>() != nullptr;
        ImGui::Text("Collision:"); ImGui::SameLine();
        if (AccentToggleButton("Exact (mesh)##guidedcol", hasMesh)) {
            h.ed->PushUndo();
            for (auto* c : go->GetComponents<okay::Collider3D>()) go->RemoveComponent(c);
            go->AddComponent<okay::MeshCollider3D>();
            h.ed->dirty = true;
        }
        ImGui::SameLine();
        if (AccentToggleButton("None##guidedcol", !any)) {
            h.ed->PushUndo();
            for (auto* c : go->GetComponents<okay::Collider3D>()) go->RemoveComponent(c);
            h.ed->dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("An exact collider follows the model's triangles and stays up to date when the model is rebuilt.");
    }
    // What is intact, edited, custom. Cached: the mesh is fingerprinted at most four times a second, never while a slider is
    // held (an O(n) hash of a 100,000 triangle model every frame was part of the lag), and the analysis only runs when the
    // fingerprint changed. After a rebuild of an untouched model it is known without running.
    {
        const double now = ImGui::GetTime();
        if (s.analysisKey == 0 || (!ImGui::IsAnyItemActive() && now - s.keyTime > 0.25)) {
            s.keyTime = now;
            const std::uint64_t key = KeyNow(mr, s.stored);
            if (key != s.analysisKey) {
                const double t0 = NowMs();
                s.analysisKey = key;
                s.analysis = gd::Analyze(PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f}), s.stored);
                s.cost.analyse = NowMs() - t0;
            }
        }
    }
    if (s.analysis.ok) {
        const int ed2 = s.analysis.Count(gd::PartState::Edited), del = s.analysis.Count(gd::PartState::Deleted);
        ImGui::TextDisabled("%d parts follow the design, %d edited by you, %d removed by you, %d faces of your own.",
                            s.analysis.Count(gd::PartState::Intact), ed2, del, s.analysis.customFaces);
    } else ImGui::TextWrapped("%s", s.analysis.error.c_str());

    ImGui::BeginDisabled(locked);
    // The part you have selected in Edit Mesh.
    if (h.selectedFaces && s.analysis.ok) {
        const std::vector<int> sel = h.selectedFaces(go);
        std::set<std::string> owners;
        int custom = 0;
        for (int f : sel) if (f >= 0 && f < (int)s.analysis.faceOwner.size()) { if (s.analysis.faceOwner[f].empty()) ++custom; else owners.insert(s.analysis.faceOwner[f]); }
        if (!sel.empty()) {
            ImGui::SeparatorText("Selected in Fix the surface");
            if (owners.empty()) ImGui::TextDisabled("%d face(s) of your own (not part of the design).", custom);
            for (const std::string& id : owners)
                for (const auto& p : s.analysis.parts) if (p.id == id) DrawPartRow(h, go, mr, t, p, true);
        }
    }

    // Settings by group.
    std::vector<std::string> groups;
    for (const auto& p : t.params) if (std::find(groups.begin(), groups.end(), p.group) == groups.end()) groups.push_back(p.group);
    bool commit = false, dragged = false;
    for (const std::string& g : groups) {
        if (!ImGui::CollapsingHeader((g + "##grp").c_str(), (g == "Size" || g == "Detail") ? ImGuiTreeNodeFlags_DefaultOpen : 0)) continue;
        // UI round 18 (audit item 70): the settings in the Inspector's look, labels in a column on the left and every box starting at
        // the same place (before, each label came after its 220 px box)
        oked::PushInspectorForm();
        for (const auto& p : t.params) {
            if (p.group != g) continue;
            if (p.id == gd::kDetailParam) { if (DetailWidget(t, s.pending, s.stored, mr->mesh.TriangleCount())) commit = true; continue; }
            if (ParamWidget(p, s.pending, &dragged)) commit = true;
        }
        if (g == "Size" && t.usesPath) {
            // The drawn path: a list of points the fence follows (height included, so it follows the ground).
            ImGui::TextDisabled("Path");
            if (s.drawing && s.drawObj == go) {
                ImGui::TextWrapped("Drawing: click on the ground in the Scene view to add points. Esc or Finish ends.");
                if (ImGui::SmallButton("Finish##pathdraw")) s.drawing = false;
            } else {
                if (ImGui::SmallButton("Draw in the Scene view##pathdraw")) {
                    s.drawing = true; s.drawObj = go;
                    s.pending.path.clear();
                    commit = false;
                    Log(h, "Click on the ground in the Scene view to place the first point. Esc ends.");
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clear the path and click points on the ground. Each click rebuilds the model.");
            }
            ImGui::SetNextItemWidth(oked::UiPx(80));
            ImGui::DragFloat("Snap to grid##pathsnap", &s.snap, 0.05f, 0.0f, 2.0f, "%.2f");
            if (s.pending.path.size() < 2) {
                if (ImGui::SmallButton("Draw a path instead of a straight run##path")) {
                    const float len = (float)s.pending.Param("length", 6);
                    s.pending.path = {{0, 0, 0}, {len, 0, 0}};
                    commit = true;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Start a list of points the fence follows. Edit the numbers; posts always stand at the corners.");
            } else {
                int remove = -1;
                for (int i = 0; i < (int)s.pending.path.size(); ++i) {
                    ImGui::PushID(i);
                    float xyz[3] = {s.pending.path[i].x, s.pending.path[i].y, s.pending.path[i].z};
                    ImGui::SetNextItemWidth(oked::UiPx(260));
                    if (ImGui::DragFloat3("##pt", xyz, 0.05f)) { s.pending.path[i] = {xyz[0], xyz[1], xyz[2]}; dragged = true; }
                    if (ImGui::IsItemDeactivatedAfterEdit()) commit = true;
                    ImGui::SameLine();
                    ImGui::BeginDisabled(s.pending.path.size() <= 2);
                    if (ImGui::SmallButton("Remove")) remove = i;
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                if (remove >= 0) { s.pending.path.erase(s.pending.path.begin() + remove); commit = true; }
                if (ImGui::SmallButton("Add a point##path")) {
                    const okay::Vec3 last = s.pending.path.back();
                    s.pending.path.push_back({last.x + 2.0f, last.y, last.z});
                    commit = true;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Back to a straight run##path")) { s.pending.path.clear(); commit = true; }
            }
        }
        oked::PopInspectorForm();   // (the path's Snap to grid in the column too; its point rows have no label)
    }
    if (ImGui::CollapsingHeader("Parts and materials##grp", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextDisabled("Pick a design for every part of a kind. Colours are drawn now; the material slot number is stored for per-face materials.");
        for (const auto& slot : t.slots) {
            ImGui::PushID(slot.id.c_str());
            const std::vector<DesignChoice> choices = DesignsFor(t, slot, s.pending);
            const std::string cur = s.pending.slotDesign.count(slot.id) ? s.pending.slotDesign.at(slot.id) : slot.designs.front().id;
            ImGui::SetNextItemWidth(oked::UiPx(180));
            if (ImGui::BeginCombo(slot.name.c_str(), DesignName(choices, cur).c_str())) {
                for (const auto& d : choices)
                    if (ImGui::Selectable(d.name.c_str(), d.id == cur)) {
                        s.pending.slotDesign[slot.id] = d.id;
                        // a new design for the kind replaces the per-part choices for that kind
                        for (auto it = s.pending.partDesign.begin(); it != s.pending.partDesign.end();)
                            it = it->first.compare(0, slot.id.size() + 1, slot.id + "/") == 0 ? s.pending.partDesign.erase(it) : std::next(it);
                        Embed(s.pending, d.id);
                        commit = true;
                    }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            okay::Color& c = s.pending.colors[slot.id];
            float rgb[3] = {c.r, c.g, c.b};
            if (ImGui::ColorEdit3("##col", rgb, ImGuiColorEditFlags_NoInputs)) { c = okay::Color{rgb[0], rgb[1], rgb[2], 1}; dragged = true; }
            if (ImGui::IsItemDeactivatedAfterEdit()) commit = true;
            ImGui::SameLine();
            ImGui::TextDisabled("material slot %d", s.pending.materials.count(slot.id) ? s.pending.materials.at(slot.id) : slot.defaultMaterial);
            ImGui::PopID();
        }
    }
    if (commit) Apply(h, go, mr, s.pending, {}, "Updated " + go->name);
    else if (dragged && !locked && s.analysis.ok && gd::IsUntouched(s.analysis)) {
        // While a slider is held the model follows it at Medium detail, rebuilt at most as often as it can be afforded; nothing is
        // saved and no undo step is made. Letting go rebuilds it at its real detail (one step). A model with hand edits waits for
        // the release, since a preview cannot keep them.
        const double now = ImGui::GetTime();
        if (s.throttle.Ready(now)) {
            if (!s.previewing) { s.previewBackup = mr->mesh; s.previewing = true; s.previewMr = mr; }
            gd::Recipe pv = s.pending;
            const float dv = gd::PreviewDetail((float)pv.Param(gd::kDetailParam, 1));
            pv.params[gd::kDetailParam] = dv;
            const double t0 = NowMs();
            const PolyMesh pm = gd::Create(pv);
            if (!pm.faces.empty()) SetMesh(mr, pm, dv, pv.templateId == "human" && (int)pv.Param("style", 0) != 1);
            s.previewMs = NowMs() - t0;
            s.throttle.Done(now, s.previewMs);
        }
    } else if (s.previewing && !ImGui::IsAnyItemActive()) {
        EndPreview(mr);   // the slider was let go on the value it started from, or the model changed under it
        s.pending = s.stored;
    }

    // Variation: a repeatable random model inside this style, and the validator's verdict on the model.
    if (ImGui::CollapsingHeader("Variation and check##grp")) {
        static int s_seed = 1;
        static float s_strength = 0.15f;
        oked::PushInspectorForm();   // UI round 18: the two settings in the label column too (number boxes keep their short widths)
        ImGui::SetNextItemWidth(oked::UiPx(110));
        ImGui::InputInt("Seed##rand", &s_seed);
        ImGui::SetNextItemWidth(oked::UiPx(160));
        ImGui::SliderFloat("How different##rand", &s_strength, 0.02f, 0.6f, "%.2f");
        oked::PopInspectorForm();
        if (ImGui::Button("Randomise within style")) {
            gd::Recipe next = gd::Randomise(t, s.stored, (uint32_t)s_seed, s_strength);
            Apply(h, go, mr, next, {}, "Randomised (seed " + std::to_string(s_seed) + ")");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Moves the sizes and picks other designs inside the ranges that suit this style. The same seed and the same starting model always give the same result. Undo guided step goes back.");
        ImGui::SameLine();
        if (ImGui::Button("Next seed##rand")) {
            ++s_seed;
            gd::Recipe next = gd::Randomise(t, s.stored, (uint32_t)s_seed, s_strength);
            Apply(h, go, mr, next, {}, "Randomised (seed " + std::to_string(s_seed) + ")");
        }
        static std::string s_vkey; static gd::ValidationReport s_rep;
        const std::string vk = s.stored.Serialize();
        if (vk != s_vkey) { s_vkey = vk; s_rep = gd::Validate(gd::Generate(s.stored), gd::DetailOf(s.stored) < 2.5f); }
        if (s_rep.Ok() && s_rep.components == 1) ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.55f, 1), "Check: %d parts, one connected model, no bad faces.", s_rep.parts);
        else ImGui::TextColored(ImVec4(0.93f, 0.78f, 0.45f, 1), "Check: %d parts in %d separate group(s), %d problem(s).", s_rep.parts, s_rep.components, (int)s_rep.problems.size());
        for (size_t i = 0; i < s_rep.problems.size() && i < 4; ++i) ImGui::BulletText("%s", s_rep.problems[i].c_str());
        ImGui::TextDisabled("The check is of the generated design, not of your hand edits.");
        {   // what building costs: the model is one mesh (one draw call per material in the renderer), built once per setting
            const gd::GenStats& gs = gd::Stats();
            ImGui::TextDisabled("Build: %ld built, %ld answered from the cache, %ld repeated parts reused, last build %.1f ms. The model is drawn as 1 mesh (%d parts inside it).", gs.misses, gs.hits, gs.instanced, gs.lastBuildMs, s_rep.parts);
        }
    }
    // Animation: a human gets a skeleton and skin weights, and the engine's own idle, walk and run play on it.
    if (t.id == "human" && ImGui::CollapsingHeader("Animation (skeleton)##grp")) {
        ImGui::TextWrapped("Makes a copy of this human with a skeleton (15 bones) and skin weights, as objects in the scene. The engine's built-in humanoid animations (idle, walk, run, jump, gestures) play on it through the same Humanoid Retarget that imported characters use.");
        if (ImGui::Button("Make animated copy")) {
            std::string why;
            h.ed->PushUndo();
            GameObject* rig = gd::BuildRiggedHuman(h.ed->scene(), s.stored, go->name + " (animated)", &why);
            if (!rig) Log(h, "Couldn't make the skeleton: " + why, 2);
            else {
                rig->transform->localPosition = go->transform->localPosition + okay::Vec3{1.2f, 0, 0};
                h.ed->Select(rig);
                h.ed->dirty = true;
                Log(h, "Made " + rig->name + ": a skinned human with 15 bones. Select a player and press 'Use as the player's character' to see it walk, or add a Humanoid Retarget to a Character.");
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The copy is not kept in step with this model: change the settings first, then make the copy.");
        ImGui::SameLine();
        if (ImGui::Button("Use as the player's character")) {
            GameObject* player = nullptr;
            for (const auto& up : h.ed->scene().Objects()) if (up && up.get() != go && up->GetComponent<okay::Character>() && !up->GetComponent<okay::MeshRenderer>()) { player = up.get(); break; }
            if (!player) Log(h, "No player found in the scene. Add one first (GameObject > 3D > Third Person Player).", 1);
            else {
                std::string why, log;
                h.ed->PushUndo();
                GameObject* rig = gd::BuildRiggedHuman(h.ed->scene(), s.stored, go->name + " (animated)", &why);
                if (!rig) Log(h, "Couldn't make the skeleton: " + why, 2);
                else if (!okay::AttachCharacterModelRoot(h.ed->scene(), player, rig, &log)) { h.ed->scene().Destroy(rig); Log(h, "Couldn't attach the model to " + player->name + ".", 2); }
                else { h.ed->Select(player); h.ed->dirty = true; Log(h, "The player " + player->name + " is now this human. " + log); }
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Builds the skeleton and puts the model on the first player object in the scene (it replaces that player's body). Press Play to see it idle and walk.");
    }
    // Parts you removed can be added back.
    {
        std::vector<std::string> gone;
        for (const auto& kv : s.stored.partDesign) if (kv.second == "none") gone.push_back(kv.first);
        if (!gone.empty() && ImGui::CollapsingHeader("Removed parts##grp", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (const std::string& id : gone) {
                ImGui::PushID(id.c_str());
                ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(id.c_str()); ImGui::SameLine();
                if (ImGui::SmallButton("Add back")) { gd::Recipe next = s.stored; next.partDesign.erase(id); Apply(h, go, mr, next, {}, "Added back " + id); }
                ImGui::PopID();
            }
        }
    }
    // Individual parts.
    if (s.analysis.ok && ImGui::CollapsingHeader("Each part##grp")) {
        for (const auto& slot : t.slots) {
            std::vector<const gd::PartInfo*> mine;
            for (const auto& p : s.analysis.parts) if (p.slot == slot.id) mine.push_back(&p);
            if (mine.empty()) continue;
            if (ImGui::TreeNode((slot.name + " (" + std::to_string(mine.size()) + ")##parts" + slot.id).c_str()))
                { for (const auto* p : mine) DrawPartRow(h, go, mr, t, *p, false); ImGui::TreePop(); }
        }
    }

    // Reusable parts and templates.
    if (ImGui::CollapsingHeader("My parts and templates##grp")) {
        ImGui::TextWrapped("Make your own part from faces you selected in Fix the surface (a post you reshaped, a new picket) and use it as a design for a kind of part. Or save this whole setup as a template.");
        const std::vector<int> sel = h.selectedFaces ? h.selectedFaces(go) : std::vector<int>();
        ImGui::SetNextItemWidth(oked::UiPx(160));
        ImGui::InputText("Part name##pn", S().partName, sizeof(S().partName));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(oked::UiPx(140));
        const char* slotName = t.slots[std::min<int>(S().partSlot, (int)t.slots.size() - 1)].name.c_str();
        if (ImGui::BeginCombo("Fits##ps", slotName)) {
            for (int i = 0; i < (int)t.slots.size(); ++i) if (ImGui::Selectable(t.slots[i].name.c_str(), i == S().partSlot)) S().partSlot = i;
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Which kind of part this can replace. It is stretched to fit that part's box.");
        ImGui::BeginDisabled(sel.empty());
        if (ImGui::Button("Save selection as part")) {
            gd::UserPart up; std::string err;
            if (!gd::MakeUserPart(PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f}), sel, S().partName, t.slots[S().partSlot].id, up, &err)) Log(h, "Couldn't make the part: " + err, 1);
            else {
                std::error_code ec; fs::create_directories(LibraryDir(h), ec);
                const std::string f = (fs::path(LibraryDir(h)) / (up.id + ".okaypart")).string();
                if (gd::SaveUserPart(f, up, &err)) { Log(h, "Saved part '" + up.name + "' to " + f + ". It is now a design for " + t.slots[S().partSlot].name + "."); RefreshLibrary(h); }
                else Log(h, err, 2);
            }
        }
        ImGui::EndDisabled();
        if (sel.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Select faces first: Fix the surface page, Edit mode (Tab), Face mode, click faces.");
        ImGui::SetNextItemWidth(oked::UiPx(160));
        ImGui::InputText("Template name##tn", S().saveName, sizeof(S().saveName));
        ImGui::SameLine();
        if (ImGui::Button("Save as template")) {
            gd::UserTemplate ut; ut.name = S().saveName; ut.description = "Saved from " + go->name; ut.recipe = s.stored;
            ut.recipe.detached.clear();   // a template is the design, not this model's hand-made parts
            std::error_code ec; fs::create_directories(LibraryDir(h), ec);
            const std::string f = (fs::path(LibraryDir(h)) / (SafeName(ut.name) + ".okaytemplate")).string();
            std::string err;
            if (gd::SaveUserTemplate(f, ut, &err)) { Log(h, "Saved template '" + ut.name + "' to " + f + ". It shows up with the starting designs."); RefreshLibrary(h); }
            else Log(h, err, 2);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keep this model's settings and designs as a starting design you can create again.");
    }
    ImGui::EndDisabled();
    DrawConflict(h, go, mr);
}

} // namespace

static Host s_lastHost;

void DrawGuidedPage(Host& h) {
    s_lastHost = h;   // the click-to-draw path handler runs from the Scene view and needs the same lenders
    State& s = S();
    GameObject* go = h.ed->selected();
    MeshRenderer* mr = go ? go->GetComponent<MeshRenderer>() : nullptr;
    LoadSelected(h, mr);
    const bool guided = mr && s.hasRecipe;
    if (guided) {
        DrawCustomise(h, go, mr);
        ImGui::Spacing();
        if (!ImGui::CollapsingHeader("Make another one")) return;
    } else if (mr && !s.loadError.empty()) {
        ImGui::TextColored(ImVec4(0.93f, 0.78f, 0.45f, 1.0f), "%s", s.loadError.c_str());
        ImGui::TextWrapped("The model is still an ordinary mesh; it just cannot be customised here.");
    } else {
        ImGui::TextDisabled("Pick something below to get an editable model. Select a model made here to customise it.");
    }
    DrawCreate(h);
}

bool PathDrawing(GameObject* selected) { return S().drawing && selected && S().drawObj == selected; }
void PathDrawStop() { S().drawing = false; }
void PathDrawClick(const okay::Vec3& world) {
    State& s = S();
    Host& h = s_lastHost;
    if (!s.drawing || !s.drawObj || !h.ed) return;
    GameObject* go = s.drawObj;
    MeshRenderer* mr = go->GetComponent<MeshRenderer>();
    if (!mr || !s.hasRecipe) { s.drawing = false; return; }
    okay::Vec3 p = go->transform->InverseTransformPoint(world);
    if (s.snap > 0.0f) { p.x = std::round(p.x / s.snap) * s.snap; p.z = std::round(p.z / s.snap) * s.snap; }
    gd::Recipe next = s.stored;
    next.path.push_back(p);
    if (next.path.size() < 2) { s.stored.path = next.path; s.pending.path = next.path; Log(h, "First point placed. Click the next one."); return; }
    Apply(h, go, mr, next, {}, "Added a path point");
}

} // namespace oked::guided_ui
