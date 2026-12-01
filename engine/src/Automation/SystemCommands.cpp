// Automation: commands for long jobs and for the scene's authoring systems (okay/Automation/Automation.hpp). Each one
// calls the system that already does the work; nothing here is a second copy of it:
//   job.*        the host's JobTable (long commands: status, progress, cancel)
//   light.*      the lighting bake (SceneLightBake: the Scene settings' Bake Lighting / Clear Bake), as a job
//   nav.*        NavMeshSurface::StartBake / PollBake / Save (the bake runs on EngineJobs, polled as a job)
//   material.*   Material (.okaymat: FromText / ToText / FromRenderer / ApplyTo)
//   terrain.*    Terrain's brushes (RaiseAt, SmoothAt, FlattenAt, NoiseAt, ErodeAt, PaintLayerAt) and Apply
//   animgraph.*  AnimStateMachine's states, transitions and parameters (what the Animator graph window edits)
//   timeline.*   Sequence (.okayseq: Parse / Write, SetKey: what the Timeline window edits)
// Asset files are written with WriteAssetText, so in the editor each edit is one undo step that puts the file back.
// Our own code, written on those APIs.
#include "okay/Automation/Automation.hpp"

#include "okay/Components/AnimStateMachine.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/NavMeshSurface.hpp"
#include "okay/Components/Sequence.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Render/Material.hpp"
#include "okay/Render/SceneLightBake.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

namespace okay::automation {

using json::Value;

namespace {

const Param kObject = Arg("object", ParamType::String, "The object: its id (GUID), a path such as Parent/Child, or a unique name.", true);

double Ms(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}

// ---- job.* -------------------------------------------------------------------------------------------------------

void AddJobs(Registry& r) {
    r.Add(MakeCommand("job.status", "How a long command (a job: build.run, a long play.step, light.bake, nav.bake) is going: its state, progress, messages and, once it has finished, its result.",
              {Arg("job", ParamType::String, "The job id a command answered with (\"job-3\").", true)},
              "{job, command, state (running, done, failed, cancelled), progress, total, message, messages, result}", flag::AllowInPlay, [](Call& c) {
                  const JobInfo* j = c.host().jobs().Find(c.Str("job"));
                  if (!j) return Result::Fail(code::NotFound, "There is no job '" + c.Str("job") + "' (job.list lists them).");
                  return Result::Ok(j->ToJson(true));
              }, {code::NotFound}));
    r.Add(MakeCommand("job.cancel", "Stop a long command that is still running; it stops at its next slice and reports cancelled.",
              {Arg("job", ParamType::String, "The job id.", true)}, "{job, state}", flag::AllowInPlay, [](Call& c) {
                  JobTable& t = c.host().jobs();
                  const JobInfo* j = t.Find(c.Str("job"));
                  if (!j) return Result::Fail(code::NotFound, "There is no job '" + c.Str("job") + "'.");
                  if (!t.Cancel(j->id)) return Result::Fail(code::Refused, "The job " + j->id + " has already finished (" + JobStateName(j->state) + ").");
                  return Result::Ok(Value::Obj().Set("job", Value::Str(j->id)).Set("state", Value::Str("cancelling")));
              }, {code::NotFound, code::Refused}));
    r.Add(MakeCommand("job.list", "The long commands of this session: running ones and the last finished ones.",
              {}, "{running, jobs: [{job, command, state, progress, total, message}]}", flag::AllowInPlay, [](Call& c) {
                  Value a = Value::Arr();
                  for (const JobInfo* j : c.host().jobs().List()) a.Push(j->ToJson(false));
                  return Result::Ok(Value::Obj().Set("running", Value::Num(c.host().jobs().Running())).Set("jobs", std::move(a)));
              }));
}

// ---- light.* -----------------------------------------------------------------------------------------------------

/// The lighting bake a few objects per slice; the scene changes only at the end, as one undo step.
class LightBakeJob : public Job {
public:
    bool Step(Host& host, JobInfo& info) override {
        Scene* scene = host.scene();
        if (!scene) { info.result = Result::Fail(code::Unavailable, "The scene is gone."); return true; }
        if (!m_begun) {
            m_begun = true;
            const int n = m_bake.Begin(*scene);
            info.Report(0, n, "Baking " + std::to_string(n) + (n == 1 ? " object" : " objects"));
            if (n == 0) { info.result = Result::Ok(Value::Obj().Set("baked", Value::Num(0))); return true; }
            return false;
        }
        if (info.cancelRequested) { info.result = Result::Fail(code::Cancelled, "The bake was stopped; nothing was changed."); return true; }
        const auto t0 = std::chrono::steady_clock::now();
        bool done = false;
        while (!done && Ms(t0) < 6.0) done = m_bake.Step(1);
        info.Report(m_bake.Done(), m_bake.Total(), "Baked " + std::to_string(m_bake.Done()) + " of " + std::to_string(m_bake.Total()));
        if (!done) return false;
        host.BeginEdit("Bake Lighting");
        const int baked = m_bake.Apply(*scene);
        host.EndEdit(true);
        info.result = Result::Ok(Value::Obj().Set("baked", Value::Num(baked)).Set("objects", Value::Num(m_bake.Total())));
        return true;
    }

private:
    SceneLightBake m_bake;
    bool m_begun = false;
};

void AddLight(Registry& r) {
    r.Add(MakeCommand("light.bake", "Bake the scene's lighting, cast shadows and ambient occlusion into every mesh's face colours (Scene settings > Bake Lighting), a few objects per slice so the editor keeps drawing; the meshes then draw unlit. One undo step at the end.",
              {}, "{baked, objects} (or {job, state} while it runs in the background)", flag::Mutates | flag::Slow, [](Call& c) {
                  return c.StartJob(std::make_unique<LightBakeJob>());
              }, {code::Cancelled}));
    r.Add(MakeCommand("light.clear_bake", "Remove baked lighting from every mesh and give them real-time lighting back (Scene settings > Clear Bake).",
              {}, "{cleared}", flag::Undoable, [](Call& c) {
                  return Result::Ok(Value::Obj().Set("cleared", Value::Num(ClearSceneLightBake(c.scene()))));
              }));
}

// ---- nav.* -------------------------------------------------------------------------------------------------------

/// NavMeshSurface's own background bake (EngineJobs), polled a slice at a time.
class NavBakeJob : public Job {
public:
    NavBakeJob(std::vector<std::string> ids, bool save) : m_ids(std::move(ids)), m_save(save) {}
    bool Step(Host& host, JobInfo& info) override {
        Scene* scene = host.scene();
        if (!scene) { info.result = Result::Fail(code::Unavailable, "The scene is gone."); return true; }
        if (!m_started) {
            m_started = true;
            for (const std::string& id : m_ids)
                if (NavMeshSurface* s = Surface(*scene, id)) { if (!s->IsBaking()) s->StartBake(*scene); }
            info.Report(0, (double)m_ids.size(), "Baking " + std::to_string(m_ids.size()) + (m_ids.size() == 1 ? " surface" : " surfaces"));
            return false;
        }
        if (info.cancelRequested) {
            for (const std::string& id : m_ids) if (NavMeshSurface* s = Surface(*scene, id)) s->CancelBake();
            info.result = Result::Fail(code::Cancelled, "The navigation bake was stopped.");
            return true;
        }
        double sum = 0.0;
        bool running = false;
        for (const std::string& id : m_ids) {
            NavMeshSurface* s = Surface(*scene, id);
            if (!s) { if (!m_done.count(id)) m_done[id] = {false, "the object was deleted"}; sum += 1.0; continue; }
            bool ok = false;
            if (s->PollBake(&ok)) m_done[id] = {ok, ok ? std::string() : "no walkable area was found"};
            if (m_done.count(id)) { sum += 1.0; continue; }
            if (s->IsBaking()) { running = true; sum += s->BakeProgress(); }
            else m_done[id] = {s->HasMesh(), s->HasMesh() ? std::string() : "the bake did not start"};
        }
        info.Report(sum, (double)m_ids.size(), "Baking navigation");
        if (running) return false;
        Value list = Value::Arr();
        int ok = 0;
        for (const std::string& id : m_ids) {
            const auto& d = m_done[id];
            Value e = Value::Obj().Set("object", Value::Str(id)).Set("ok", Value::Boolean(d.first));
            if (NavMeshSurface* s = Surface(*scene, id)) {
                const NavBakeStats& st = s->LastStats();
                e.Set("polygons", Value::Num(st.polys)).Set("seconds", Value::Num(st.seconds));
                if (!st.warning.empty()) e.Set("warning", Value::Str(st.warning));
                if (d.first && m_save && !s->navPath.empty()) e.Set("saved", Value::Boolean(s->Save()));
            }
            if (!d.second.empty()) e.Set("problem", Value::Str(d.second));
            if (d.first) ++ok;
            list.Push(std::move(e));
        }
        Value data = Value::Obj().Set("surfaces", std::move(list)).Set("baked", Value::Num(ok));
        info.result = ok > 0 || m_ids.empty() ? Result::Ok(std::move(data)) : Result::Fail(code::Failed, "No navigation mesh was made.", std::move(data));
        return true;
    }

private:
    static NavMeshSurface* Surface(Scene& scene, const std::string& id) {
        GameObject* g = scene.FindByGuid(id);
        return g && !g->IsDestroyed() ? g->GetComponent<NavMeshSurface>() : nullptr;
    }
    std::vector<std::string> m_ids;
    bool m_save = true;
    bool m_started = false;
    std::map<std::string, std::pair<bool, std::string>> m_done;
};

void AddNav(Registry& r) {
    r.Add(MakeCommand("nav.bake", "Bake the navigation mesh of one Nav Mesh Surface (or of every one in the scene) on a worker thread, as the surface's Bake button does, and save it to its .okaynav file.",
              {Arg("object", ParamType::String, "The object with the Nav Mesh Surface (left out: every surface)."),
               ArgDefault("save", ParamType::Boolean, "Write each baked mesh to the surface's navPath file.", Value::Boolean(true))},
              "{surfaces: [{object, ok, polygons, seconds, saved, warning}], baked} (or {job, state} while it runs)", flag::Mutates | flag::Slow, [](Call& c) {
                  std::vector<std::string> ids;
                  if (c.Has("object")) {
                      Error e;
                      GameObject* g = FindObject(c.scene(), c.Str("object"), e);
                      if (!g) return Fail(e);
                      if (!g->GetComponent<NavMeshSurface>()) return Result::Fail(code::NotFound, g->name + " has no Nav Mesh Surface.");
                      ids.push_back(g->Guid());
                  } else {
                      for (NavMeshSurface* s : c.scene().FindObjectsOfType<NavMeshSurface>()) if (s && s->gameObject) ids.push_back(s->gameObject->Guid());
                  }
                  if (ids.empty()) return Result::Fail(code::NotFound, "The scene has no Nav Mesh Surface (component.add one first).");
                  return c.StartJob(std::make_unique<NavBakeJob>(std::move(ids), c.Bool("save", true)));
              }, {code::NotFound, code::Failed, code::Cancelled}));
}

// ---- material.* ----------------------------------------------------------------------------------------------------

const char* const kShaders[] = {"standard", "unlit", "toon", "gradient", "fresnel", "iridescent", "hologram", "posterize", "velvet", "custom"};

Value ColorJson(const Color& c) {
    return Value::Obj().Set("r", Value::Num(c.r)).Set("g", Value::Num(c.g)).Set("b", Value::Num(c.b)).Set("a", Value::Num(c.a));
}
bool ReadColor(const Value& v, Color& c) {
    if (v.IsArray() && v.array.size() >= 3) {
        float* f[4] = {&c.r, &c.g, &c.b, &c.a};
        for (std::size_t i = 0; i < v.array.size() && i < 4; ++i) { if (!v.array[i].IsNumber()) return false; *f[i] = (float)v.array[i].number; }
        return true;
    }
    if (!v.IsObject()) return false;
    const char* k[4] = {"r", "g", "b", "a"};
    float* f[4] = {&c.r, &c.g, &c.b, &c.a};
    for (int i = 0; i < 4; ++i) if (const Value* x = v.Get(k[i])) { if (!x->IsNumber()) return false; *f[i] = (float)x->number; }
    return true;
}
bool ReadVec2(const Value& v, Vec2& out) {
    if (v.IsArray() && v.array.size() == 2 && v.array[0].IsNumber() && v.array[1].IsNumber()) { out = {(float)v.array[0].number, (float)v.array[1].number}; return true; }
    const Value* x = v.Get("x");
    const Value* y = v.Get("y");
    if (!x || !y || !x->IsNumber() || !y->IsNumber()) return false;
    out = {(float)x->number, (float)y->number};
    return true;
}

Value MaterialJson(const Material& m) {
    return Value::Obj().Set("color", ColorJson(m.color)).Set("emissive", ColorJson(m.emissive)).Set("specular", Value::Num(m.specular))
        .Set("shininess", Value::Num(m.shininess)).Set("unlit", Value::Boolean(m.unlit)).Set("doubleSided", Value::Boolean(m.doubleSided))
        .Set("texture", Value::Str(m.texture)).Set("tiling", Value::Obj().Set("x", Value::Num(m.tiling.x)).Set("y", Value::Num(m.tiling.y)))
        .Set("shader", Value::Str(kShaders[std::clamp((int)m.shader, 0, 9)])).Set("toonBands", Value::Num(m.toonBands))
        .Set("rimStrength", Value::Num(m.rimStrength)).Set("rimPower", Value::Num(m.rimPower)).Set("rimColor", ColorJson(m.rimColor))
        .Set("outline", Value::Boolean(m.outline)).Set("outlineColor", ColorJson(m.outlineColor)).Set("outlineWidth", Value::Num(m.outlineWidth))
        .Set("uvScroll", Value::Obj().Set("x", Value::Num(m.uvScroll.x)).Set("y", Value::Num(m.uvScroll.y))).Set("triplanar", Value::Boolean(m.triplanar));
}

/// Set the fields `props` names; "" when they all fit, else what is wrong.
std::string SetMaterial(Material& m, const Value& props) {
    for (const auto& kv : props.object) {
        const std::string& k = kv.first;
        const Value& v = kv.second;
        auto num = [&](float& dst) { if (!v.IsNumber() || !std::isfinite(v.number)) return false; dst = (float)v.number; return true; };
        auto boolean = [&](bool& dst) { if (!v.IsBool()) return false; dst = v.boolean; return true; };
        bool ok = true;
        if (k == "color") ok = ReadColor(v, m.color);
        else if (k == "emissive") ok = ReadColor(v, m.emissive);
        else if (k == "rimColor") ok = ReadColor(v, m.rimColor);
        else if (k == "outlineColor") ok = ReadColor(v, m.outlineColor);
        else if (k == "specular") ok = num(m.specular);
        else if (k == "shininess") ok = num(m.shininess);
        else if (k == "rimStrength") ok = num(m.rimStrength);
        else if (k == "rimPower") ok = num(m.rimPower);
        else if (k == "outlineWidth") ok = num(m.outlineWidth);
        else if (k == "unlit") ok = boolean(m.unlit);
        else if (k == "doubleSided") ok = boolean(m.doubleSided);
        else if (k == "outline") ok = boolean(m.outline);
        else if (k == "triplanar") ok = boolean(m.triplanar);
        else if (k == "texture") { ok = v.IsString(); if (ok) m.texture = v.string; }
        else if (k == "tiling") ok = ReadVec2(v, m.tiling);
        else if (k == "uvScroll") ok = ReadVec2(v, m.uvScroll);
        else if (k == "toonBands") { ok = v.IsNumber() && v.number >= 1 && v.number <= 16; if (ok) m.toonBands = (int)v.number; }
        else if (k == "shader") {
            ok = false;
            if (v.IsString()) for (int i = 0; i < 10; ++i) if (v.string == kShaders[i]) { m.shader = (MeshRenderer::Shader)i; ok = true; }
            if (!ok) return "shader must be one of: standard, unlit, toon, gradient, fresnel, iridescent, hologram, posterize, velvet, custom";
        } else return "'" + k + "' is not a material field (color, emissive, specular, shininess, unlit, doubleSided, texture, tiling, shader, toonBands, rimStrength, rimPower, rimColor, outline, outlineColor, outlineWidth, uvScroll, triplanar)";
        if (!ok) return "'" + k + "' has the wrong kind of value";
    }
    return {};
}


std::string WithExt(std::string p, const char* ext) {
    if (std::filesystem::u8path(p).extension().empty()) p += ext;
    return p;
}

void AddMaterials(Registry& r) {
    r.Add(MakeCommand("material.create", "Make a material file (.okaymat), from an object's look or from scratch, with the fields given (the Inspector's Save Material does the same).",
              {Arg("path", ParamType::String, "The new file, such as Materials/Red.okaymat (inside the project's Assets when relative).", true),
               Arg("from", ParamType::String, "Start from this object's Mesh Renderer look."),
               ArgDefault("props", ParamType::Object, "Fields to set: color {r,g,b,a}, emissive, specular, shininess, unlit, doubleSided, texture, tiling {x,y}, shader, toonBands, rim..., outline..., uvScroll, triplanar.", Value::Obj()),
               ArgDefault("overwrite", ParamType::Boolean, "Replace a file that is already there.", Value::Boolean(false))},
              "{path, material}", flag::Undoable, [](Call& c) {
                  const std::string path = ProjectPath(c.host().projectDir(), WithExt(c.Str("path"), ".okaymat"));
                  std::error_code ec;
                  if (!c.Bool("overwrite", false) && std::filesystem::exists(std::filesystem::u8path(path), ec))
                      return Result::Fail(code::Refused, path + " already exists (pass overwrite true, or material.set to change it).");
                  Material m;
                  if (c.Has("from")) {
                      Error e;
                      GameObject* g = FindObject(c.scene(), c.Str("from"), e);
                      if (!g) return Fail(e);
                      auto* mr = g->GetComponent<MeshRenderer>();
                      if (!mr) return Result::Fail(code::NotFound, g->name + " has no Mesh Renderer.");
                      m = Material::FromRenderer(*mr);
                  }
                  if (const Value* p = c.Get("props")) { const std::string bad = SetMaterial(m, *p); if (!bad.empty()) return Result::Fail(code::InvalidParams, bad + "."); }
                  std::string err;
                  if (!WriteAssetText(c, path, m.ToText(), &err)) return Result::Fail(code::Failed, err);
                  return Result::Ok(Value::Obj().Set("path", Value::Str(path)).Set("material", MaterialJson(m)));
              }, {code::Refused, code::NotFound, code::Failed}));
    r.Add(MakeCommand("material.get", "Read a material file's fields.", {Arg("path", ParamType::String, "The .okaymat file.", true)},
              "{path, material}", 0, [](Call& c) {
                  const std::string path = ProjectPath(c.host().projectDir(), c.Str("path"), false);
                  std::string text;
                  if (!ReadAssetText(path, text)) return Result::Fail(code::NotFound, "There is no material file " + path + ".");
                  return Result::Ok(Value::Obj().Set("path", Value::Str(path)).Set("material", MaterialJson(Material::FromText(text))));
              }, {code::NotFound}));
    r.Add(MakeCommand("material.set", "Change fields of a material file (its colour, texture, tiling, shader ...) and, with apply, put the new look on every object given.",
              {Arg("path", ParamType::String, "The .okaymat file.", true), Arg("props", ParamType::Object, "The fields to change (as material.create).", true),
               ArgDefault("objects", ParamType::Array, "Objects to give the new look (their Mesh Renderers).", Value::Arr())},
              "{path, material, applied}", flag::Undoable, [](Call& c) {
                  const std::string path = ProjectPath(c.host().projectDir(), c.Str("path"), false);
                  std::string text;
                  if (!ReadAssetText(path, text)) return Result::Fail(code::NotFound, "There is no material file " + path + " (material.create makes one).");
                  Material m = Material::FromText(text);
                  const std::string bad = SetMaterial(m, *c.Get("props"));
                  if (!bad.empty()) return Result::Fail(code::InvalidParams, bad + ".");
                  std::vector<MeshRenderer*> targets;
                  if (const Value* objs = c.Get("objects")) for (const Value& o : objs->array) {
                      Error e;
                      GameObject* g = o.IsString() ? FindObject(c.scene(), o.string, e) : nullptr;
                      if (!g) return o.IsString() ? Fail(e) : Result::Fail(code::InvalidParams, "objects holds object names or ids.");
                      auto* mr = g->GetComponent<MeshRenderer>();
                      if (!mr) return Result::Fail(code::NotFound, g->name + " has no Mesh Renderer.");
                      targets.push_back(mr);
                  }
                  std::string err;
                  if (!WriteAssetText(c, path, m.ToText(), &err)) return Result::Fail(code::Failed, err);
                  for (MeshRenderer* mr : targets) m.ApplyTo(*mr);
                  return Result::Ok(Value::Obj().Set("path", Value::Str(path)).Set("material", MaterialJson(m)).Set("applied", Value::Num((double)targets.size())));
              }, {code::NotFound, code::Failed}));
    r.Add(MakeCommand("material.assign", "Give objects a material file's look (Material::ApplyTo on each Mesh Renderer, as dropping a material on them does).",
              {Arg("path", ParamType::String, "The .okaymat file.", true), Arg("objects", ParamType::Array, "The objects (ids, paths or names).", true)},
              "{path, applied}", flag::Undoable, [](Call& c) {
                  const std::string path = ProjectPath(c.host().projectDir(), c.Str("path"), false);
                  Material m;
                  if (!Material::LoadFromFile(path, m)) return Result::Fail(code::NotFound, "There is no material file " + path + ".");
                  int n = 0;
                  for (const Value& o : c.Get("objects")->array) {
                      Error e;
                      GameObject* g = o.IsString() ? FindObject(c.scene(), o.string, e) : nullptr;
                      if (!g) return o.IsString() ? Fail(e) : Result::Fail(code::InvalidParams, "objects holds object names or ids.");
                      auto* mr = g->GetComponent<MeshRenderer>();
                      if (!mr) return Result::Fail(code::NotFound, g->name + " has no Mesh Renderer.");
                      m.ApplyTo(*mr);
                      ++n;
                  }
                  return Result::Ok(Value::Obj().Set("path", Value::Str(path)).Set("applied", Value::Num(n)));
              }, {code::NotFound}));
}

// ---- terrain.* -----------------------------------------------------------------------------------------------------

Terrain* TerrainOf(Call& c, Error& e, GameObject** out = nullptr) {
    GameObject* g = FindObject(c.scene(), c.Str("object"), e);
    if (!g) return nullptr;
    if (out) *out = g;
    auto* t = g->GetComponent<Terrain>();
    if (!t) e = {code::NotFound, g->name + " has no Terrain.", {}};
    return t;
}

void AddTerrain(Registry& r) {
    r.Add(MakeCommand("terrain.info", "A terrain's grid, size, height range and paint layers.", {kObject},
              "{resolution, size, lowest, highest, layers: [{name, texture}]}", 0, [](Call& c) {
                  Error e;
                  Terrain* t = TerrainOf(c, e);
                  if (!t) return Fail(e);
                  float lo = 0, hi = 0;
                  t->HeightRange(lo, hi);
                  Value layers = Value::Arr();
                  for (const TerrainLayer& l : t->layers) layers.Push(Value::Obj().Set("name", Value::Str(l.name)).Set("texture", Value::Str(l.texture)));
                  return Result::Ok(Value::Obj().Set("resolution", Value::Num(t->resolution)).Set("size", Value::Num(t->size))
                                        .Set("lowest", Value::Num(lo)).Set("highest", Value::Num(hi)).Set("layers", std::move(layers)));
              }, {code::NotFound}));
    r.Add(MakeCommand("terrain.stroke", "Sculpt or paint a terrain with a brush along points, as the Terrain tools do: raise, lower, smooth, flatten, noise, erode, or paint a layer. One undo step.",
              {kObject, ArgChoice("tool", {"raise", "lower", "smooth", "flatten", "noise", "erode", "paint"}, "The brush.", "raise"),
               Arg("points", ParamType::Array, "Where the brush touches, in world space: [{\"x\":..,\"z\":..}, ...] (y is ignored).", true),
               ArgDefault("radius", ParamType::Number, "Brush radius in world units.", Value::Num(4.0)),
               ArgDefault("amount", ParamType::Number, "Strength per point (raise/lower: height units; smooth, flatten, paint: 0 to 1).", Value::Num(0.5)),
               ArgDefault("hardness", ParamType::Number, "0 soft edge .. 1 hard edge.", Value::Num(0.4)),
               Arg("target", ParamType::Number, "flatten: the height to pull towards (default: the height under the first point)."),
               ArgDefault("layer", ParamType::Integer, "paint: the layer index.", Value::Num(0)),
               ArgDefault("seed", ParamType::Integer, "noise: the pattern.", Value::Num(1))},
              "{points, lowest, highest}", flag::Undoable, [](Call& c) {
                  Error e;
                  GameObject* g = nullptr;
                  Terrain* t = TerrainOf(c, e, &g);
                  if (!t) return Fail(e);
                  const std::string tool = c.Str("tool", "raise");
                  const float radius = (float)c.Num("radius", 4.0), amount = (float)c.Num("amount", 0.5), hard = (float)c.Num("hardness", 0.4);
                  if (!(radius > 0.0f)) return Result::Fail(code::InvalidParams, "radius must be above 0.");
                  const int layer = (int)c.Int("layer", 0);
                  if (tool == "paint" && (layer < 0 || layer >= (int)t->layers.size()))
                      return Result::Fail(code::InvalidParams, "The terrain has " + std::to_string(t->layers.size()) + " paint layers; layer " + std::to_string(layer) + " is not one.");
                  std::vector<Vec3> pts;
                  for (const Value& p : c.Get("points")->array) {
                      const Value* x = p.Get("x");
                      const Value* z = p.Get("z");
                      if (!x || !z || !x->IsNumber() || !z->IsNumber()) return Result::Fail(code::InvalidParams, "Each point is {\"x\":..,\"z\":..}.");
                      pts.push_back(g->transform->InverseTransformPoint(Vec3{(float)x->number, 0.0f, (float)z->number}));
                  }
                  if (pts.empty()) return Result::Fail(code::InvalidParams, "Give at least one point.");
                  float target = (float)c.Num("target", 0.0);
                  if (tool == "flatten" && !c.Has("target")) {
                      Vec3 hit;
                      const Vec3 w = g->transform->TransformPoint(Vec3{pts[0].x, 0.0f, pts[0].z});
                      target = t->Raycast(Vec3{w.x, 1e5f, w.z}, Vec3{0, -1, 0}, 2e5f, hit) ? g->transform->InverseTransformPoint(hit).y : 0.0f;
                  }
                  for (const Vec3& p : pts) {
                      if (tool == "raise") t->RaiseAt(p.x, p.z, radius, amount, hard);
                      else if (tool == "lower") t->RaiseAt(p.x, p.z, radius, -amount, hard);
                      else if (tool == "smooth") t->SmoothAt(p.x, p.z, radius, amount, hard);
                      else if (tool == "flatten") t->FlattenAt(p.x, p.z, radius, target, amount, hard);
                      else if (tool == "noise") t->NoiseAt(p.x, p.z, radius, amount, (unsigned)c.Int("seed", 1), hard);
                      else if (tool == "erode") t->ErodeAt(p.x, p.z, radius, amount);
                      else t->PaintLayerAt(layer, p.x, p.z, radius, amount, hard);
                  }
                  if (tool == "paint") t->BakeSplat();
                  t->Apply();
                  float lo = 0, hi = 0;
                  t->HeightRange(lo, hi);
                  return Result::Ok(Value::Obj().Set("points", Value::Num((double)pts.size())).Set("lowest", Value::Num(lo)).Set("highest", Value::Num(hi)));
              }, {code::NotFound}));
}

// ---- animgraph.* ---------------------------------------------------------------------------------------------------

const char* const kConds[] = {"clip_end", "float_greater", "float_less", "bool_true", "bool_false", "trigger", "always", "int_equals", "int_not_equals"};
const char* const kParamTypes[] = {"float", "bool", "trigger", "int"};

Value TransitionJson(const AnimStateMachine::Transition& t) {
    return Value::Obj().Set("to", Value::Str(t.to)).Set("cond", Value::Str(kConds[std::clamp((int)t.cond, 0, 8)])).Set("param", Value::Str(t.param))
        .Set("value", Value::Num(t.value)).Set("blend", Value::Num(t.blend)).Set("hasExitTime", Value::Boolean(t.hasExitTime)).Set("exitTime", Value::Num(t.exitTime));
}

Value AnimGraphJson(const AnimStateMachine& m) {
    Value states = Value::Arr(), any = Value::Arr(), params = Value::Arr();
    for (const auto& s : m.states) {
        Value tr = Value::Arr();
        for (const auto& t : s.transitions) tr.Push(TransitionJson(t));
        states.Push(Value::Obj().Set("name", Value::Str(s.name)).Set("clip", Value::Str(s.clip)).Set("speed", Value::Num(s.speed))
                        .Set("loop", Value::Boolean(s.loop)).Set("transitions", std::move(tr)));
    }
    for (const auto& t : m.anyState) any.Push(TransitionJson(t));
    for (const auto& p : m.params)
        params.Push(Value::Obj().Set("name", Value::Str(p.name)).Set("type", Value::Str(kParamTypes[std::clamp(p.type, 0, 3)])).Set("default", Value::Num(p.def)));
    Value issues = Value::Arr();
    for (const auto& i : m.Validate()) issues.Push(Value::Str(i.text));
    return Value::Obj().Set("entry", Value::Str(m.entry)).Set("states", std::move(states)).Set("anyState", std::move(any))
        .Set("params", std::move(params)).Set("issues", std::move(issues));
}

AnimStateMachine* GraphOf(Call& c, Error& e, bool add) {
    GameObject* g = FindObject(c.scene(), c.Str("object"), e);
    if (!g) return nullptr;
    auto* m = g->GetComponent<AnimStateMachine>();
    if (!m && add) m = g->AddComponent<AnimStateMachine>();
    if (!m) e = {code::NotFound, g->name + " has no Anim State Machine (animgraph.add_state adds one).", {}};
    return m;
}

int StateIndex(const AnimStateMachine& m, const std::string& name) {
    for (std::size_t i = 0; i < m.states.size(); ++i) if (m.states[i].name == name) return (int)i;
    return -1;
}

void AddAnimGraph(Registry& r) {
    r.Add(MakeCommand("animgraph.info", "An object's animation state graph as the Animator graph window shows it: states, transitions, Any State, parameters and the graph's problems.",
              {kObject}, "{entry, states: [{name, clip, speed, loop, transitions}], anyState, params, issues}", 0, [](Call& c) {
                  Error e;
                  AnimStateMachine* m = GraphOf(c, e, false);
                  if (!m) return Fail(e);
                  return Result::Ok(AnimGraphJson(*m));
              }, {code::NotFound}));
    r.Add(MakeCommand("animgraph.add_state", "Add a state to an object's animation graph (adds the Anim State Machine when it has none), or change the state of that name.",
              {kObject, Arg("name", ParamType::String, "The state's name.", true), Arg("clip", ParamType::String, "The clip it plays."),
               ArgDefault("speed", ParamType::Number, "Playback speed.", Value::Num(1.0)), ArgDefault("loop", ParamType::Boolean, "Loop while in the state.", Value::Boolean(true)),
               ArgDefault("entry", ParamType::Boolean, "Make it the starting state.", Value::Boolean(false))},
              "the graph (animgraph.info)", flag::Undoable, [](Call& c) {
                  Error e;
                  AnimStateMachine* m = GraphOf(c, e, true);
                  if (!m) return Fail(e);
                  const std::string name = c.Str("name");
                  if (name.empty()) return Result::Fail(code::InvalidParams, "The state needs a name.");
                  int i = StateIndex(*m, name);
                  if (i < 0) { m->states.emplace_back(); i = (int)m->states.size() - 1; m->states[(std::size_t)i].name = name; }
                  auto& s = m->states[(std::size_t)i];
                  if (c.Has("clip")) s.clip = c.Str("clip");
                  s.speed = (float)c.Num("speed", s.speed);
                  s.loop = c.Bool("loop", s.loop);
                  if (c.Bool("entry", false)) m->entry = name;
                  return Result::Ok(AnimGraphJson(*m));
              }, {code::NotFound}));
    r.Add(MakeCommand("animgraph.remove_state", "Remove a state and every transition into it.", {kObject, Arg("name", ParamType::String, "The state.", true)},
              "the graph", flag::Undoable, [](Call& c) {
                  Error e;
                  AnimStateMachine* m = GraphOf(c, e, false);
                  if (!m) return Fail(e);
                  const std::string name = c.Str("name");
                  const int i = StateIndex(*m, name);
                  if (i < 0) return Result::Fail(code::NotFound, "The graph has no state '" + name + "'.");
                  m->states.erase(m->states.begin() + i);
                  auto drop = [&](std::vector<AnimStateMachine::Transition>& v) {
                      v.erase(std::remove_if(v.begin(), v.end(), [&](const AnimStateMachine::Transition& t) { return t.to == name; }), v.end());
                  };
                  for (auto& s : m->states) drop(s.transitions);
                  drop(m->anyState);
                  if (m->entry == name) m->entry.clear();
                  return Result::Ok(AnimGraphJson(*m));
              }, {code::NotFound}));
    r.Add(MakeCommand("animgraph.add_transition", "Add a transition between two states (from \"any\" for Any State) with its condition, crossfade and exit time.",
              {kObject, Arg("from", ParamType::String, "The state it leaves, or \"any\".", true), Arg("to", ParamType::String, "The state it enters.", true),
               ArgChoice("cond", {"clip_end", "float_greater", "float_less", "bool_true", "bool_false", "trigger", "always", "int_equals", "int_not_equals"}, "When it fires.", "trigger"),
               Arg("param", ParamType::String, "The parameter the condition tests."), ArgDefault("value", ParamType::Number, "The number it compares with.", Value::Num(0)),
               ArgDefault("blend", ParamType::Number, "Crossfade seconds.", Value::Num(0.25)), Arg("exitTime", ParamType::Number, "Only from this normalized time of the state (0.75 = 75% through).")},
              "the graph", flag::Undoable, [](Call& c) {
                  Error e;
                  AnimStateMachine* m = GraphOf(c, e, false);
                  if (!m) return Fail(e);
                  const std::string from = c.Str("from"), to = c.Str("to");
                  if (StateIndex(*m, to) < 0) return Result::Fail(code::NotFound, "The graph has no state '" + to + "'.");
                  std::vector<AnimStateMachine::Transition>* list = nullptr;
                  if (from == "any") list = &m->anyState;
                  else if (const int i = StateIndex(*m, from); i >= 0) list = &m->states[(std::size_t)i].transitions;
                  else return Result::Fail(code::NotFound, "The graph has no state '" + from + "'.");
                  AnimStateMachine::Transition t;
                  t.to = to;
                  const std::string cond = c.Str("cond", "trigger");
                  for (int k = 0; k < 9; ++k) if (cond == kConds[k]) t.cond = (AnimStateMachine::Cond)k;
                  t.param = c.Str("param");
                  const bool needsParam = t.cond != AnimStateMachine::Cond::OnClipEnd && t.cond != AnimStateMachine::Cond::Always;
                  if (needsParam && t.param.empty()) return Result::Fail(code::InvalidParams, "The condition " + cond + " tests a parameter: give param.");
                  t.value = (float)c.Num("value", 0.0);
                  t.blend = (float)c.Num("blend", 0.25);
                  if (c.Has("exitTime")) { t.hasExitTime = true; t.exitTime = (float)c.Num("exitTime", 1.0); }
                  list->push_back(t);
                  return Result::Ok(AnimGraphJson(*m));
              }, {code::NotFound}));
    r.Add(MakeCommand("animgraph.remove_transition", "Remove the transitions from one state (or \"any\") to another.",
              {kObject, Arg("from", ParamType::String, "The state it leaves, or \"any\".", true), Arg("to", ParamType::String, "The state it enters.", true)},
              "{removed, graph}", flag::Undoable, [](Call& c) {
                  Error e;
                  AnimStateMachine* m = GraphOf(c, e, false);
                  if (!m) return Fail(e);
                  const std::string from = c.Str("from"), to = c.Str("to");
                  std::vector<AnimStateMachine::Transition>* list = nullptr;
                  if (from == "any") list = &m->anyState;
                  else if (const int i = StateIndex(*m, from); i >= 0) list = &m->states[(std::size_t)i].transitions;
                  else return Result::Fail(code::NotFound, "The graph has no state '" + from + "'.");
                  const std::size_t before = list->size();
                  list->erase(std::remove_if(list->begin(), list->end(), [&](const AnimStateMachine::Transition& t) { return t.to == to; }), list->end());
                  if (list->size() == before) return Result::Fail(code::NotFound, "There is no transition from " + from + " to " + to + ".");
                  return Result::Ok(Value::Obj().Set("removed", Value::Num((double)(before - list->size()))).Set("graph", AnimGraphJson(*m)));
              }, {code::NotFound}));
    r.Add(MakeCommand("animgraph.add_param", "Declare a parameter of the graph (float, bool, trigger or int) with its starting value, or change the one of that name.",
              {kObject, Arg("name", ParamType::String, "The parameter.", true), ArgChoice("type", {"float", "bool", "trigger", "int"}, "Its kind.", "float"),
               ArgDefault("default", ParamType::Number, "Its starting value (bool: 0 or 1).", Value::Num(0))},
              "the graph", flag::Undoable, [](Call& c) {
                  Error e;
                  AnimStateMachine* m = GraphOf(c, e, false);
                  if (!m) return Fail(e);
                  const std::string name = c.Str("name");
                  if (name.empty()) return Result::Fail(code::InvalidParams, "The parameter needs a name.");
                  int type = 0;
                  for (int k = 0; k < 4; ++k) if (c.Str("type", "float") == kParamTypes[k]) type = k;
                  AnimStateMachine::Param* p = nullptr;
                  for (auto& q : m->params) if (q.name == name) p = &q;
                  if (!p) { m->params.push_back({}); p = &m->params.back(); p->name = name; }
                  p->type = type;
                  p->def = (float)c.Num("default", 0.0);
                  return Result::Ok(AnimGraphJson(*m));
              }, {code::NotFound}));
}

// ---- timeline.* ----------------------------------------------------------------------------------------------------

Result LoadSeq(Call& c, std::string& path, Sequence& seq) {
    path = ProjectPath(c.host().projectDir(), c.Str("path"), false);
    std::string text, err;
    if (!ReadAssetText(path, text)) return Result::Fail(code::NotFound, "There is no timeline file " + path + " (timeline.create makes one).");
    if (!Sequence::Parse(text, seq, &err)) return Result::Fail(code::Failed, "The timeline " + path + " cannot be read: " + err);
    return Result::Ok();
}

Value SeqJson(const Sequence& s) {
    Value tracks = Value::Arr();
    if (s.cameraTrack || !s.shots.empty()) tracks.Push(Value::Obj().Set("kind", Value::Str("camera")).Set("entries", Value::Num((double)s.shots.size())));
    for (const auto& t : s.transforms)
        tracks.Push(Value::Obj().Set("kind", Value::Str("transform")).Set("object", Value::Str(t.object))
                        .Set("entries", Value::Num((double)(t.position.size() + t.rotation.size() + t.scale.size()))));
    for (const auto& t : s.animations) tracks.Push(Value::Obj().Set("kind", Value::Str("animation")).Set("object", Value::Str(t.object)).Set("entries", Value::Num((double)t.cues.size())));
    for (const auto& t : s.audio) tracks.Push(Value::Obj().Set("kind", Value::Str("audio")).Set("object", Value::Str(t.object)).Set("entries", Value::Num((double)t.cues.size())));
    for (const auto& t : s.events) tracks.Push(Value::Obj().Set("kind", Value::Str("events")).Set("object", Value::Str(t.name)).Set("entries", Value::Num((double)t.events.size())));
    return Value::Obj().Set("name", Value::Str(s.name)).Set("length", Value::Num(s.length)).Set("duration", Value::Num(s.Duration()))
        .Set("loop", Value::Boolean(s.loop)).Set("tracks", std::move(tracks));
}

Result SaveSeq(Call& c, const std::string& path, Sequence& seq) {
    seq.Sort();
    std::string err;
    if (!WriteAssetText(c, path, seq.Write(), &err)) return Result::Fail(code::Failed, err);
    return Result::Ok(Value::Obj().Set("path", Value::Str(path)).Set("timeline", SeqJson(seq)));
}

template <class T>
T& TrackFor(std::vector<T>& v, const std::string& object) {
    for (T& t : v) if (t.object == object) return t;
    v.emplace_back();
    v.back().object = object;
    return v.back();
}

void AddTimeline(Registry& r) {
    r.Add(MakeCommand("timeline.create", "Make a timeline (a cutscene sequence, .okayseq) that the Timeline window edits and a Sequence Player plays.",
              {Arg("path", ParamType::String, "The new file, such as Cutscenes/Intro.okayseq.", true), Arg("name", ParamType::String, "Its name (default: the file's)."),
               ArgDefault("length", ParamType::Number, "Seconds (0 = up to the last entry).", Value::Num(0)), ArgDefault("loop", ParamType::Boolean, "Play it in a loop.", Value::Boolean(false))},
              "{path, timeline}", flag::Undoable, [](Call& c) {
                  const std::string path = ProjectPath(c.host().projectDir(), WithExt(c.Str("path"), ".okayseq"));
                  std::error_code ec;
                  if (std::filesystem::exists(std::filesystem::u8path(path), ec)) return Result::Fail(code::Refused, path + " already exists.");
                  Sequence s;
                  s.name = c.Has("name") ? c.Str("name") : std::filesystem::u8path(path).stem().u8string();
                  s.length = (float)std::max(0.0, c.Num("length", 0.0));
                  s.loop = c.Bool("loop", false);
                  return SaveSeq(c, path, s);
              }, {code::Refused, code::Failed}));
    r.Add(MakeCommand("timeline.info", "A timeline's name, length and tracks.", {Arg("path", ParamType::String, "The .okayseq file.", true)},
              "{name, length, duration, loop, tracks: [{kind, object, entries}]}", 0, [](Call& c) {
                  std::string path;
                  Sequence s;
                  Result r = LoadSeq(c, path, s);
                  if (!r.ok) return r;
                  return Result::Ok(SeqJson(s).Set("path", Value::Str(path)));
              }, {code::NotFound, code::Failed}));
    r.Add(MakeCommand("timeline.add_key", "Add an entry to a timeline track (the track is made when it is not there): a transform key, a camera shot, an animation cue, an audio cue or an event. A key at the same time is replaced.",
              {Arg("path", ParamType::String, "The .okayseq file.", true),
               ArgChoice("track", {"transform", "camera", "animation", "audio", "events"}, "The kind of track.", "transform"),
               Arg("object", ParamType::String, "The object the track drives (its name or Parent/Child path); events: the track's name."),
               Arg("time", ParamType::Number, "Seconds from the start.", true),
               ArgChoice("channel", {"position", "rotation", "scale"}, "transform: which channel.", "position"),
               Arg("value", ParamType::Vec3, "transform: the key's value (rotation in degrees); camera: the inline shot position."),
               Arg("rotation", ParamType::Vec3, "camera: the inline shot's rotation in degrees."),
               Arg("camera", ParamType::String, "camera: a camera object to cut to (instead of an inline pose)."),
               ArgDefault("blend", ParamType::Number, "camera: seconds to ease in from the previous shot.", Value::Num(0)),
               ArgChoice("cue", {"play", "stop", "float", "bool", "trigger", "state"}, "animation: what the cue does.", "play"),
               Arg("name", ParamType::String, "animation: the clip, parameter or state; events: the event's name."),
               Arg("number", ParamType::Number, "animation float / bool: the value."),
               Arg("file", ParamType::String, "audio: the sound file (\"\" = the source's own clip)."),
               ArgDefault("volume", ParamType::Number, "audio: volume.", Value::Num(1.0))},
              "{path, timeline}", flag::Undoable, [](Call& c) {
                  std::string path;
                  Sequence s;
                  Result r = LoadSeq(c, path, s);
                  if (!r.ok) return r;
                  const std::string track = c.Str("track", "transform"), object = c.Str("object");
                  const float t = (float)c.Num("time", 0.0);
                  if (!(t >= 0.0f)) return Result::Fail(code::InvalidParams, "time must be 0 or more.");
                  float v[3];
                  if (track == "transform") {
                      if (object.empty()) return Result::Fail(code::InvalidParams, "A transform track needs the object.");
                      if (!c.Has("value")) return Result::Fail(code::InvalidParams, "A transform key needs a value {x,y,z}.");
                      c.Vec("value", v);
                      SeqTransformTrack& tr = TrackFor(s.transforms, object);
                      const std::string ch = c.Str("channel", "position");
                      Sequence::SetKey(ch == "rotation" ? tr.rotation : ch == "scale" ? tr.scale : tr.position, t, Vec3{v[0], v[1], v[2]});
                  } else if (track == "camera") {
                      SeqShot shot;
                      shot.time = t;
                      shot.camera = c.Str("camera");
                      c.Vec("value", v);
                      shot.position = Vec3{v[0], v[1], v[2]};
                      c.Vec("rotation", v);
                      shot.rotation = Vec3{v[0], v[1], v[2]};
                      shot.blend = (float)c.Num("blend", 0.0);
                      if (shot.camera.empty() && !c.Has("value")) return Result::Fail(code::InvalidParams, "A camera shot needs a camera object or an inline position (value).");
                      s.cameraTrack = true;
                      s.shots.erase(std::remove_if(s.shots.begin(), s.shots.end(), [&](const SeqShot& k) { return std::fabs(k.time - t) < 1e-3f; }), s.shots.end());
                      s.shots.push_back(shot);
                  } else if (track == "animation") {
                      if (object.empty()) return Result::Fail(code::InvalidParams, "An animation track needs the object.");
                      static const char* kinds[] = {"play", "stop", "float", "bool", "trigger", "state"};
                      SeqAnimCue cue;
                      cue.time = t;
                      for (int k = 0; k < 6; ++k) if (c.Str("cue", "play") == kinds[k]) cue.kind = (SeqAnimCue::Kind)k;
                      cue.name = c.Str("name");
                      cue.value = (float)c.Num("number", 0.0);
                      if (cue.kind != SeqAnimCue::Kind::Stop && cue.name.empty()) return Result::Fail(code::InvalidParams, "The cue needs a name (the clip, parameter or state).");
                      TrackFor(s.animations, object).cues.push_back(cue);
                  } else if (track == "audio") {
                      if (object.empty()) return Result::Fail(code::InvalidParams, "An audio track needs the object with the Audio Source.");
                      SeqAudioCue cue;
                      cue.time = t;
                      cue.file = c.Str("file");
                      cue.volume = (float)c.Num("volume", 1.0);
                      TrackFor(s.audio, object).cues.push_back(cue);
                  } else {
                      if (!c.Has("name")) return Result::Fail(code::InvalidParams, "An event needs its name.");
                      const std::string trackName = object.empty() ? std::string("Events") : object;
                      SeqEventTrack* et = nullptr;
                      for (auto& e : s.events) if (e.name == trackName) et = &e;
                      if (!et) { s.events.emplace_back(); et = &s.events.back(); et->name = trackName; }
                      SeqEvent ev;
                      ev.time = t;
                      ev.name = c.Str("name");
                      et->events.push_back(ev);
                  }
                  return SaveSeq(c, path, s);
              }, {code::NotFound, code::Failed}));
}

} // namespace

namespace detail {
void RegisterSystemCommands(Registry& r) {
    AddJobs(r);
    AddLight(r);
    AddNav(r);
    AddMaterials(r);
    AddTerrain(r);
    AddAnimGraph(r);
    AddTimeline(r);
}
} // namespace detail

} // namespace okay::automation
