// Automation on the editor's state (AutomationEditor.hpp). Each command calls what the editor itself does:
//   scene.new / open / save     EditorState::NewScene*, Load, Save (all or nothing, refused while playing)
//   object.*, editor.select     EditorState::Create*, DuplicateSelected, DeleteSelected, Select; Transform::SetParent
//   prefab.instantiate          SceneSerializer::InstantiateFromFile (the Project panel's drop)
//   undo.*                      EditorState::Undo / Redo and its history (okay::UndoStack under SceneDeltaCommand)
//   play.*                      EditorState::Play / Stop / PlayFrame (the editor's Play loop), input fed as PlayTest feeds it
//   model.*                     AutomationModeling.cpp
//   ui.*                        the UI widget components, GetUIRect / GetUIScreenRect (the editor's UI selection code)
// The link (View > Automation Link) runs okay::automation::McpServer on the editor's own state, between frames.
// Our own code, written on those APIs.
#include "AutomationEditor.hpp"

#include "AutomationOps.hpp"        // the menus' items as op.<id> commands
#include "ToolbarModel.hpp"          // editor.tools: the toolbar and Scene view tools' state
#include "SceneAddMenu.hpp"          // object.kinds: the Scene view's add catalogue (the shapes, lights, camera, sprites)
#include "EditorTabs.hpp"          // okay::edtabs::UserFile: the editor's per-user folder
#include "okay/Scene/WorldBuild.hpp"       // view.set (ViewFromEye), object.kinds (each shape's size)
#include "okay/Scene/SceneTemplates.hpp"   // okay::Templates::AddThirdPersonPlayer (object.create's player:controller)
#include "okay/Automation/Link.hpp"
#include "okay/Core/Jobs.hpp"            // EngineJobs: the Claude Code check runs on a worker
#include "okay/Automation/Mcp.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/UIElement.hpp"
#include "okay/Components/UIAnchor.hpp"   // UICanvas: the game screen play.test clicks on
#include "okay/Core/Log.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/EnsureCamera.hpp"   // SceneLooks2D: object.kinds offers sprites in a 2D scene

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <memory>

namespace oked::automation {

using okay::automation::Call;
using okay::automation::Command;
using okay::automation::Error;
using okay::automation::Param;
using okay::automation::ParamType;
using okay::automation::Registry;
using okay::automation::Result;
using okay::json::Value;
namespace code = okay::automation::code;
namespace flag = okay::automation::flag;
using okay::GameObject;
using okay::editor::EditorState;

// ---- EditorHost --------------------------------------------------------------------------------------------------------

void EditorHost::BeginEdit(const std::string& name) {
    if (m_depth++ > 0) return;   // a command run from inside another one is part of its step
    m_ed.PushUndo(name);
    m_revision = m_ed.undoStack().Revision();
    // A command that runs others (script.run, an op that forwards) or whose editor code opens its own steps (CreateEmpty
    // calls PushUndo) still makes ONE entry: the undo stack's group gathers every step recorded until EndEdit.
    m_group = m_ed.undoStack().BeginGroup(name);
}

void EditorHost::EndEdit(bool ok) {
    if (m_depth == 0 || --m_depth > 0) return;
    (void)ok;
    // What the command changed becomes one step even when it failed half way (so Undo can take it back); a command
    // that changed nothing records nothing (SyncHistory compares the scene text).
    m_ed.CommitUndo();
    if (m_group && m_ed.undoStack().GroupDepth() > 0) m_ed.undoStack().EndGroup();   // (a new scene inside it cleared the history and the group)
    m_group = false;
    if (m_ed.undoStack().Revision() != m_revision) m_ed.dirty = true;   // a step was recorded: the title bar and autosave see it
}

bool EditorHost::EditorView(float eye[3], float target[3], bool& orthographic, float& size) const {
    if (m_ed.view3D) {
        // The Scene view's orbit camera: yaw and pitch around camTarget at camDist (as CreateCamera places a camera).
        const float yr = m_ed.camYaw * okay::Mathf::Deg2Rad, pr = m_ed.camPitch * okay::Mathf::Deg2Rad;
        const okay::Vec3 dir{okay::Mathf::Cos(pr) * okay::Mathf::Sin(yr), okay::Mathf::Sin(pr), okay::Mathf::Cos(pr) * okay::Mathf::Cos(yr)};
        const okay::Vec3 e = m_ed.camTarget + dir * m_ed.camDist;
        eye[0] = e.x; eye[1] = e.y; eye[2] = e.z;
        target[0] = m_ed.camTarget.x; target[1] = m_ed.camTarget.y; target[2] = m_ed.camTarget.z;
        orthographic = false;
        size = 5.0f;
        return true;
    }
    eye[0] = m_ed.cameraPos.x; eye[1] = m_ed.cameraPos.y; eye[2] = 10.0f;
    target[0] = m_ed.cameraPos.x; target[1] = m_ed.cameraPos.y; target[2] = 0.0f;
    orthographic = true;
    size = m_ed.cameraZoom * 0.5f;
    return true;
}

bool EditorHost::SetEditorView(const float eye[3], const float target[3]) {
    // The orbit camera is a target, a distance and two angles (EditorView above is the way back).
    const okay::world::View v = okay::world::ViewFromEye(okay::Vec3{eye[0], eye[1], eye[2]}, okay::Vec3{target[0], target[1], target[2]});
    if (!(v.distance > 0.01f) || !std::isfinite(v.distance)) return false;
    m_ed.view3D = true;
    m_ed.camTarget = v.target;
    m_ed.camDist = v.distance;
    m_ed.camYaw = v.yawDegrees;
    m_ed.camPitch = v.pitchDegrees;
    return true;
}

bool EditorHost::ScriptsAllowed() const { return m_kind != "editor" || ScriptsFlag(); }

void EditorHost::NoteScriptRun(const std::string& language, int lines) {
    // The editor's log sink puts this in its Console, so the person sees that an agent ran code here.
    okay::Log::Info("Automation ran a script (", lines, lines == 1 ? " line, " : " lines, ", language, ").");
}

int EditorHost::UndoCount() const { return m_ed.UndoDepth(); }   // an open step not yet closed counts too (it is one Edit > Undo away)

bool EditorHost::CaptureView(const okay::testing::SceneRenderOptions& options, okay::Image& out, std::string& renderer, std::string& why) {
    if (!ViewCaptureHook()) { why = "this editor host has no renderer of its own (headless)"; return false; }
    return ViewCaptureHook()(m_ed.scene(), options, out, renderer, why);
}

void EditorHost::RecordFileEdit(const std::string& path, bool hadBefore, const std::string& before, const std::string& after) {
    EditorState::FileEdit fe;
    fe.path = path;
    fe.hadBefore = hadBefore;
    fe.before = before;
    fe.after = after;
    m_ed.AttachUndoFiles({fe});
}

using okay::automation::Arg;
using okay::automation::ArgChoice;
using okay::automation::ArgDefault;
using okay::automation::Fail;

EditorState* EditorOf(Call& c) {
    auto* h = dynamic_cast<EditorHost*>(&c.host());
    return h ? &h->ed() : nullptr;
}

Command EditorCommand(const char* name, const char* summary, std::vector<Param> params, const char* result, unsigned flags,
                      EditorHandler handler, std::vector<std::string> errors, const char* undoName) {
    Command c = okay::automation::MakeCommand(name, summary, std::move(params), result, flags | flag::NeedsEditor,
        [handler](Call& call) {
            EditorState* ed = EditorOf(call);
            if (!ed) return Result::Fail(code::Unavailable, "This host has no editor state.");
            return handler(call, *ed);
        }, std::move(errors));
    c.undoName = undoName;
    return c;
}

std::string ProjectFile(const EditorState& ed, const std::string& given, bool fallbackInAssets) {
    return okay::automation::ProjectPath(ed.projectDir(), given, fallbackInAssets);   // one copy (Automation.cpp)
}

namespace {

const Param kObject = okay::automation::Arg("object", ParamType::String, "The object: its id (GUID), a path such as Parent/Child, or a unique name.", true);

GameObject* Find(Call& c, EditorState& ed, const char* param, Error& e) { return okay::automation::FindObject(ed.scene(), c.Str(param), e); }

Value SelectionJson(EditorState& ed) {
    Value ids = Value::Arr();
    for (GameObject* g : ed.MultiSelection()) if (g) ids.Push(Value::Str(g->Guid()));
    return Value::Obj().Set("selected", std::move(ids)).Set("primary", ed.selected() ? Value::Str(ed.selected()->Guid()) : Value());
}

Value HistoryJson(EditorState& ed) {
    Value u = Value::Arr(), r = Value::Arr();
    for (const auto& n : ed.UndoNames(50)) u.Push(Value::Str(n));
    for (const auto& n : ed.RedoNames(50)) r.Push(Value::Str(n));
    return Value::Obj().Set("undo", std::move(u)).Set("redo", std::move(r)).Set("canUndo", Value::Boolean(ed.CanUndo()))
        .Set("canRedo", Value::Boolean(ed.CanRedo())).Set("unsaved", Value::Boolean(ed.dirty));
}

/// True when the open scene has changes `discard` does not allow to lose.
bool Unsaved(EditorState& ed, Call& c) { return !c.Bool("discard", false) && ed.HasUnsavedChanges(); }

// ---- scene.* -------------------------------------------------------------------------------------------------------

void AddSceneCommands(Registry& r) {
    r.Add(EditorCommand("scene.new", "Start a new scene from one of the editor's starts (empty, 2D, 3D), as File > New Scene does; the undo history starts again.",
              {ArgChoice("template", {"empty", "2d", "3d"}, "empty: nothing; 2d: an orthographic camera and a sprite; 3d: a camera, ground and a cube.", "3d"),
               ArgDefault("discard", ParamType::Boolean, "Throw away unsaved changes of the open scene (otherwise refused when there are some).", Value::Boolean(false))},
              "{scene, objects}", flag::Mutates, [](Call& c, EditorState& ed) {
                  if (Unsaved(ed, c)) return Result::Fail(code::Refused, "The open scene has unsaved changes: save it (scene.save) or pass discard true.");
                  const std::string t = c.Str("template", "3d");
                  if (t == "empty") ed.NewScene(); else if (t == "2d") ed.NewScene2D(); else ed.NewScene3D();
                  return Result::Ok(Value::Obj().Set("scene", Value::Str(ed.scene().Name())).Set("objects", Value::Num((double)ed.scene().Objects().size())));
              }));
    r.Add(EditorCommand("scene.open", "Open a scene file (all or nothing: a missing or damaged file leaves the open scene as it was); the undo history starts again.",
              {Arg("path", ParamType::String, "The .okayscene file (absolute, or inside the project).", true),
               ArgDefault("discard", ParamType::Boolean, "Throw away unsaved changes of the open scene.", Value::Boolean(false))},
              "{path, scene, objects}", flag::Mutates, [](Call& c, EditorState& ed) {
                  if (Unsaved(ed, c)) return Result::Fail(code::Refused, "The open scene has unsaved changes: save it (scene.save) or pass discard true.");
                  const std::string path = ProjectFile(ed, c.Str("path"));
                  std::string err;
                  if (!ed.Load(path, &err)) return Result::Fail(code::Failed, err.empty() ? "The scene could not be opened." : err);
                  return Result::Ok(Value::Obj().Set("path", Value::Str(ed.path())).Set("scene", Value::Str(ed.scene().Name()))
                                        .Set("objects", Value::Num((double)ed.scene().Objects().size())));
              }, {code::Failed}));
    r.Add(EditorCommand("scene.save", "Save the open scene (to its own file, or to a new path), as File > Save does; meshes edited since they were loaded are written back too.",
              {Arg("path", ParamType::String, "Save to this .okayscene file instead (the scene then uses it).")},
              "{path, saved}", flag::Mutates, [](Call& c, EditorState& ed) {
                  const std::string path = c.Has("path") ? c.Str("path") : ed.path();
                  if (path.empty()) return Result::Fail(code::InvalidParams, "The scene has no file yet: give a path.");
                  std::string err;
                  if (!ed.Save(path, &err)) return Result::Fail(code::Failed, err.empty() ? "The scene could not be saved." : err);
                  return Result::Ok(Value::Obj().Set("path", Value::Str(path)).Set("saved", Value::Boolean(true)));
              }, {code::Failed}));
    r.Add(EditorCommand("scene.state", "The editor's document: the scene's file, whether it has unsaved changes, prefab mode, and what Play would refuse.",
              {}, "{path, unsaved, prefabMode, playing, playBlocked}", 0, [](Call&, EditorState& ed) {
                  return Result::Ok(Value::Obj().Set("path", Value::Str(ed.path())).Set("unsaved", Value::Boolean(ed.HasUnsavedChanges()))
                                        .Set("prefabMode", Value::Boolean(ed.InPrefabMode())).Set("playing", Value::Boolean(ed.isPlaying()))
                                        .Set("playBlocked", Value::Str(ed.PlayBlockedReason())));
              }));
}

// ---- object.*, editor.select, prefab.instantiate --------------------------------------------------------------------

/// The kinds object.create makes: its own short names and the Scene view's add catalogue ids it has a maker for here
/// (oked::sceneadd::Catalog; the rest of the catalogue is made by editor/main.cpp's creators and is not offered yet).
bool CanCreateKind(const std::string& kind) {
    static const char* const kOwn[] = {"empty", "cube", "sphere", "plane", "cylinder", "pyramid", "camera", "sprite",
                                       "2d:sprite", "light:directional", "light:point", "light:spot", "player:controller", "terrain", "water"};
    for (const char* k : kOwn) if (kind == k) return true;
    if (kind.rfind("mesh:", 0) == 0) {
        const std::string mesh = kind.substr(5);
        auto in = [&](const auto& table) { for (const oked::sceneadd::MeshEntry& m : table) if (mesh == m.mesh) return true; return false; };
        return in(oked::sceneadd::kPrimitives) || in(oked::sceneadd::kNature) || in(oked::sceneadd::kProps) || in(oked::sceneadd::kStructures);
    }
    return false;
}
/// Make one (CanCreateKind said yes): the editor's own creators, as GameObject > Create calls them.
GameObject* CreateKind(EditorState& ed, const std::string& kind, const std::string& name) {
    static const std::map<std::string, std::string> kMesh = {{"cube", "Cube"}, {"sphere", "Sphere"}, {"plane", "Plane"}, {"cylinder", "Cylinder"}, {"pyramid", "Pyramid"}};
    if (kind == "empty") return ed.CreateEmpty(name.empty() ? "GameObject" : name);
    if (kind == "camera") return ed.CreateCamera(name.empty() ? "Camera" : name);
    if (kind == "sprite" || kind == "2d:sprite") return ed.CreateSprite(name.empty() ? "Sprite" : name);
    if (kind == "light:directional") return ed.CreateLight(0);
    if (kind == "light:point") return ed.CreateLight(1);
    if (kind == "light:spot") return ed.CreateLight(2);
    if (kind == "player:controller") {   // as GameObject > Player Controller: a third-person player on clear ground
        ed.PushUndo();
        GameObject* g = ed.SettleSpawn(okay::Templates::AddThirdPersonPlayer(ed.scene()));
        ed.view3D = true;
        ed.dirty = true;
        return g;
    }
    if (kind == "terrain" || kind == "water") {   // the engine's makers (okay::world), as world.terrain and world.water make them
        GameObject* g = nullptr;
        if (kind == "terrain") {
            okay::world::TerrainOptions o;
            o.name = name.empty() ? "Terrain" : name;
            o.size = 80.0f;
            o.resolution = 64;
            o.shape.height = 10.0f;
            g = okay::world::MakeTerrain(ed.scene(), o);
        } else {
            okay::world::WaterOptions o;
            o.name = name;
            o.size = 80.0f;
            o.depth = 6.0f;
            g = okay::world::MakeWater(ed.scene(), o);
        }
        ed.view3D = true;
        ed.dirty = true;
        return g;
    }
    const std::string mesh = kind.rfind("mesh:", 0) == 0 ? kind.substr(5) : kMesh.at(kind);
    return mesh == "Cube" ? ed.CreateCube() : mesh == "Pyramid" ? ed.CreatePyramid() : ed.CreateMesh(mesh);
}

void AddObjectCommands(Registry& r) {
    r.Add(EditorCommand("object.create", "Create an object as GameObject > Create and the Scene view's add menu do: empty, a shape (with a fitted collider), a light, a camera, a sprite, a terrain (80 m of rolling hills) or water (an 80 m lake); it is selected. object.kinds lists every kind.",
              {Arg("kind", ParamType::String, "What to make: empty, cube, sphere, plane, cylinder, pyramid, camera, sprite, terrain, water, or an id object.kinds lists (\"mesh:Torus\", \"light:point\", \"2d:sprite\"). Default empty."),
               Arg("name", ParamType::String, "Its name (default: the kind's name)."),
               Arg("parent", ParamType::String, "Put it under this object (default: at the top of the scene)."),
               Arg("position", ParamType::Vec3, "Its local position (default: where the editor places new objects).")},
              "{id, name, path, components}", flag::Undoable, [](Call& c, EditorState& ed) {
                  const std::string kind = c.Str("kind", "empty");
                  if (!CanCreateKind(kind)) return Result::Fail(code::InvalidParams, "There is no kind '" + kind + "' (object.kinds lists them).");
                  GameObject* parent = nullptr;
                  if (c.Has("parent")) {
                      Error e;
                      parent = Find(c, ed, "parent", e);
                      if (!parent) return Fail(e);
                  }
                  GameObject* go = CreateKind(ed, kind, c.Str("name", ""));
                  if (!go) return Result::Fail(code::Failed, "The object could not be made.");
                  if (c.Has("name")) go->name = c.Str("name");
                  if (parent && go->transform && parent->transform) go->transform->SetParent(parent->transform, false);
                  if (c.Has("position") && go->transform) { float f[3]; c.Vec("position", f); go->transform->localPosition = okay::Vec3{f[0], f[1], f[2]}; }
                  ed.Select(go);
                  return Result::Ok(okay::automation::ObjectSummary(*go));
              }, {code::InvalidParams, code::NotFound, code::Failed}));
    r.Add(EditorCommand("object.kinds", "What object.create and world.place can make in this scene (the Scene view's add catalogue: shapes with their size in metres, lights, the camera, sprites in a 2D scene) and the project's prefabs, grouped as the add menu groups them.",
              {}, "{is2D, kinds: [{id, label, group, size: [w, h, d], bottom}], prefabs: [{path, label}]}", 0, [](Call&, EditorState& ed) {
                  const bool is2D = okay::SceneLooks2D(ed.scene());
                  Value kinds = Value::Arr();
                  for (const oked::sceneadd::SearchItem& it : oked::sceneadd::Catalog(is2D))
                      if (CanCreateKind(it.id)) {
                          Value k = Value::Obj().Set("id", Value::Str(it.id)).Set("label", Value::Str(it.label)).Set("group", Value::Str(it.group));
                          // The shape's real size in metres at scale 1 and where its lowest point is (0 = it stands on its pivot).
                          if (const okay::world::Kind* wk = okay::world::FindKind(it.id); wk && !wk->mesh.empty()) {
                              auto r2 = [](float v) { return Value::Num(std::round((double)v * 100.0) / 100.0); };
                              Value size = Value::Arr();
                              size.Push(r2(wk->size.x)); size.Push(r2(wk->size.y)); size.Push(r2(wk->size.z));
                              k.Set("size", std::move(size)).Set("bottom", r2(wk->min.y));
                          }
                          kinds.Push(std::move(k));
                      }
                  Value prefabs = Value::Arr();
                  namespace fs = std::filesystem;
                  std::error_code ec;
                  const fs::path assets = fs::u8path(ed.projectDir()) / "Assets";
                  std::vector<std::string> found;
                  if (!ed.projectDir().empty() && fs::is_directory(assets, ec))
                      for (fs::recursive_directory_iterator it(assets, fs::directory_options::skip_permission_denied, ec), end; it != end && !ec; it.increment(ec))
                          if (it->is_regular_file(ec) && it->path().extension() == ".okayprefab") found.push_back(it->path().lexically_relative(assets).generic_u8string());
                  std::sort(found.begin(), found.end());
                  for (const std::string& p : found)
                      prefabs.Push(Value::Obj().Set("path", Value::Str("Assets/" + p)).Set("label", Value::Str(oked::sceneadd::PrefabLabel(p))));
                  return Result::Ok(Value::Obj().Set("is2D", Value::Boolean(is2D)).Set("kinds", std::move(kinds)).Set("prefabs", std::move(prefabs)));
              }));
    r.Add(EditorCommand("object.delete", "Delete objects (and what is below them), as the Hierarchy's Delete does.",
              {Arg("objects", ParamType::Array, "The objects (ids, paths or names).", true)},
              "{deleted}", flag::Undoable, [](Call& c, EditorState& ed) {
                  std::vector<GameObject*> list;
                  for (const Value& v : c.Get("objects")->array) {
                      if (!v.IsString()) return Result::Fail(code::InvalidParams, "objects holds ids, paths or names (text).");
                      Error e;
                      GameObject* g = okay::automation::FindObject(ed.scene(), v.string, e);
                      if (!g) return Fail(e);
                      list.push_back(g);
                  }
                  if (list.empty()) return Result::Fail(code::InvalidParams, "Name at least one object.");
                  ed.Select(list[0]);
                  for (std::size_t i = 1; i < list.size(); ++i) ed.ToggleSelect(list[i]);
                  ed.DeleteSelected();
                  return Result::Ok(Value::Obj().Set("deleted", Value::Num((double)list.size())));
              }, {code::NotFound}));
    r.Add(EditorCommand("object.duplicate", "Duplicate an object (with its children) as Edit > Duplicate does: the copy sits next to it with a free name and is selected.",
              {kObject}, "{id, name, path, components}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = Find(c, ed, "object", e);
                  if (!g) return Fail(e);
                  ed.Select(g);
                  GameObject* copy = ed.DuplicateSelected();
                  if (!copy) return Result::Fail(code::Failed, "The object could not be duplicated.");
                  return Result::Ok(okay::automation::ObjectSummary(*copy));
              }, {code::NotFound, code::Failed}));
    r.Add(EditorCommand("object.rename", "Rename an object.", {kObject, Arg("name", ParamType::String, "The new name.", true)},
              "{id, name, path}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = Find(c, ed, "object", e);
                  if (!g) return Fail(e);
                  if (c.Str("name").empty()) return Result::Fail(code::InvalidParams, "The name must not be empty.");
                  g->name = c.Str("name");
                  return Result::Ok(okay::automation::ObjectSummary(*g));
              }, {code::NotFound}));
    r.Add(EditorCommand("object.reparent", "Move an object under another one (or to the top of the scene), keeping where it is in the world unless keepWorld is false.",
              {kObject, Arg("parent", ParamType::String, "The new parent; leave out for the top of the scene."),
               ArgDefault("keepWorld", ParamType::Boolean, "Keep its world position, rotation and scale.", Value::Boolean(true)),
               Arg("index", ParamType::Integer, "Its place among the new parent's children (default: last).")},
              "{id, name, path, parent}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = Find(c, ed, "object", e);
                  if (!g || !g->transform) return Fail(e);
                  okay::Transform* parent = nullptr;
                  if (c.Has("parent")) {
                      GameObject* p = Find(c, ed, "parent", e);
                      if (!p || !p->transform) return Fail(e);
                      if (p->IsSelfOrDescendantOf(g)) return Result::Fail(code::Refused, "An object cannot go under itself or its own children.");
                      parent = p->transform;
                  }
                  const bool ok = c.Has("index") ? g->transform->SetParent(parent, c.Bool("keepWorld", true), (int)c.Int("index", -1))
                                                 : g->transform->SetParent(parent, c.Bool("keepWorld", true));
                  if (!ok) return Result::Fail(code::Failed, "The object could not be moved there.");
                  Value v = okay::automation::ObjectSummary(*g);
                  v.Set("parent", parent && parent->gameObject ? Value::Str(parent->gameObject->Guid()) : Value());
                  return Result::Ok(std::move(v));
              }, {code::NotFound, code::Refused}));
    r.Add(EditorCommand("object.set_active", "Switch an object on or off (with what is below it).", {kObject, Arg("active", ParamType::Boolean, "On or off.", true)},
              "{id, active}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = Find(c, ed, "object", e);
                  if (!g) return Fail(e);
                  g->active = c.Bool("active", true);
                  return Result::Ok(Value::Obj().Set("id", Value::Str(g->Guid())).Set("active", Value::Boolean((bool)g->active)));
              }, {code::NotFound}));
    r.Add(EditorCommand("editor.select", "Select objects in the editor (the Inspector shows the last one); an empty list clears the selection.",
              {Arg("objects", ParamType::Array, "The objects (ids, paths or names).", true)},
              "{selected, primary}", 0, [](Call& c, EditorState& ed) {
                  std::vector<GameObject*> list;
                  for (const Value& v : c.Get("objects")->array) {
                      if (!v.IsString()) return Result::Fail(code::InvalidParams, "objects holds ids, paths or names (text).");
                      Error e;
                      GameObject* g = okay::automation::FindObject(ed.scene(), v.string, e);
                      if (!g) return Fail(e);
                      list.push_back(g);
                  }
                  ed.Select(list.empty() ? nullptr : list[0]);
                  for (std::size_t i = 1; i < list.size(); ++i) ed.ToggleSelect(list[i]);
                  return Result::Ok(SelectionJson(ed));
              }, {code::NotFound}));
    r.Add(EditorCommand("editor.selection", "What is selected in the editor.", {}, "{selected, primary}", 0,
              [](Call&, EditorState& ed) { return Result::Ok(SelectionJson(ed)); }));
    r.Add(EditorCommand("prefab.instantiate", "Place a prefab file in the scene (as dropping it from the Project panel does), optionally under a parent and at a position (none: on clear ground where the Scene view looks, as a new shape); it is selected.",
              {Arg("path", ParamType::String, "The .okayprefab file (absolute, or inside the project).", true),
               Arg("parent", ParamType::String, "Put it under this object."), Arg("position", ParamType::Vec3, "Its local position.")},
              "{id, name, path, components, warnings}", flag::Undoable, [](Call& c, EditorState& ed) {
                  const std::string path = ProjectFile(ed, c.Str("path"));
                  GameObject* parent = nullptr;
                  if (c.Has("parent")) {
                      Error e;
                      parent = Find(c, ed, "parent", e);
                      if (!parent) return Fail(e);
                  }
                  std::string err;
                  std::vector<std::string> warn;
                  GameObject* go = okay::SceneSerializer::InstantiateFromFile(ed.scene(), path, &err, &warn);
                  if (!go) return Result::Fail(code::Failed, err.empty() ? "The prefab could not be placed." : err);
                  if (parent && go->transform) go->transform->SetParent(parent->transform, false);
                  if (c.Has("position") && go->transform) { float f[3]; c.Vec("position", f); go->transform->localPosition = okay::Vec3{f[0], f[1], f[2]}; }
                  else if (!parent) ed.SettleSpawn(go);   // no place given: on clear ground where the Scene view looks, as a new shape
                  ed.Select(go);
                  Value v = okay::automation::ObjectSummary(*go);
                  Value w = Value::Arr();
                  for (const auto& s : warn) w.Push(Value::Str(s));
                  v.Set("warnings", std::move(w));
                  return Result::Ok(std::move(v));
              }, {code::NotFound, code::Failed}, "Place Prefab"));
}

// ---- undo.* ----------------------------------------------------------------------------------------------------------

void AddUndoCommands(Registry& r) {
    r.Add(EditorCommand("undo.undo", "Undo the newest steps of the editor's history (what Edit > Undo does).",
              {ArgDefault("steps", ParamType::Integer, "How many steps.", Value::Num(1))}, "{undone, history}", flag::Mutates, [](Call& c, EditorState& ed) {
                  const long long n = std::max<long long>(1, c.Int("steps", 1));
                  int done = 0;
                  for (long long i = 0; i < n; ++i) { if (!ed.CanUndo() || !ed.Undo()) break; ++done; }
                  if (done == 0) return Result::Fail(code::Refused, ed.UndoError().empty() ? "There is nothing to undo." : ed.UndoError());
                  return Result::Ok(Value::Obj().Set("undone", Value::Num(done)).Set("history", HistoryJson(ed)));
              }, {code::Refused}));
    r.Add(EditorCommand("undo.redo", "Redo steps that were undone (Edit > Redo).",
              {ArgDefault("steps", ParamType::Integer, "How many steps.", Value::Num(1))}, "{redone, history}", flag::Mutates, [](Call& c, EditorState& ed) {
                  const long long n = std::max<long long>(1, c.Int("steps", 1));
                  int done = 0;
                  for (long long i = 0; i < n; ++i) { if (!ed.CanRedo() || !ed.Redo()) break; ++done; }
                  if (done == 0) return Result::Fail(code::Refused, ed.UndoError().empty() ? "There is nothing to redo." : ed.UndoError());
                  return Result::Ok(Value::Obj().Set("redone", Value::Num(done)).Set("history", HistoryJson(ed)));
              }, {code::Refused}));
    r.Add(EditorCommand("undo.history", "The editor's undo history: step names, newest first, and what Redo would bring back.",
              {}, "{undo: [names], redo: [names], canUndo, canRedo, unsaved}", 0, [](Call&, EditorState& ed) {
                  ed.CaptureUnannouncedEdits();
                  return Result::Ok(HistoryJson(ed));
              }));
}

// ---- Transactions and checkpoints (automation.batch, undo.checkpoint / undo.rollback) -----------------------------------

/// A named place in the undo history: how deep it was and the names of the newest steps then, so a rollback can see
/// that the history it would undo is still the one that was marked (a new scene, or steps dropped off the end, change it).
struct Checkpoint {
    int depth = 0;
    std::vector<std::string> names;
};
std::map<std::string, Checkpoint>& Checkpoints() { static std::map<std::string, Checkpoint> m; return m; }

std::vector<std::string> NewestNames(EditorState& ed, std::size_t skip, std::size_t n) {
    const std::vector<std::string> all = ed.undoStack().UndoNames(skip + n);
    return all.size() > skip ? std::vector<std::string>(all.begin() + (std::ptrdiff_t)skip, all.end()) : std::vector<std::string>();
}

void AddTransactionCommands(Registry& r) {
    r.Add(EditorCommand("undo.checkpoint", "Mark the editor's history now under a name, so undo.rollback can take everything after it back in one call (several commands, a whole try).",
              {Arg("name", ParamType::String, "The checkpoint's name.", true)}, "{name, depth}", 0, [](Call& c, EditorState& ed) {
                  ed.CaptureUnannouncedEdits();
                  Checkpoint cp;
                  cp.depth = ed.UndoDepth();
                  cp.names = NewestNames(ed, 0, 5);
                  Checkpoints()[c.Str("name")] = cp;
                  return Result::Ok(Value::Obj().Set("name", Value::Str(c.Str("name"))).Set("depth", Value::Num(cp.depth)));
              }));
    r.Add(EditorCommand("undo.rollback", "Take back every change made since a checkpoint (undo.checkpoint), as Edit > Undo would one at a time: scene changes and the files commands wrote. Refused when the history no longer reaches it (a new scene was opened, or more steps were made than the history keeps).",
              {Arg("name", ParamType::String, "The checkpoint's name.", true)}, "{name, undone, depth}", flag::Mutates, [](Call& c, EditorState& ed) {
                  auto it = Checkpoints().find(c.Str("name"));
                  if (it == Checkpoints().end()) return Result::Fail(code::NotFound, "There is no checkpoint '" + c.Str("name") + "' (undo.checkpoint makes one).");
                  ed.CaptureUnannouncedEdits();
                  const int now = ed.UndoDepth(), steps = now - it->second.depth;
                  if (steps < 0 || (std::size_t)now >= ed.undoStack().MaxCommands() || NewestNames(ed, (std::size_t)steps, 5) != it->second.names)
                      return Result::Fail(code::Refused, "The history no longer reaches checkpoint '" + c.Str("name") + "' (a new scene, steps undone past it, or more steps than the history keeps).");
                  int done = 0;
                  for (int i = 0; i < steps; ++i) { if (!ed.CanUndo() || !ed.Undo()) break; ++done; }
                  if (done != steps) return Result::Fail(code::Failed, "Only " + std::to_string(done) + " of " + std::to_string(steps) + " steps could be undone: " + ed.UndoError());
                  return Result::Ok(Value::Obj().Set("name", Value::Str(c.Str("name"))).Set("undone", Value::Num(done)).Set("depth", Value::Num(ed.UndoDepth())));
              }, {code::NotFound, code::Refused, code::Failed}));

    r.Add(EditorCommand("automation.batch", "Run several commands in one call as ONE undo step. atomic (the default): all of them apply or none do: every step is checked first (it exists, its parameters fit, it can be taken back), and when one fails the steps before it are undone. Read-only commands may be mixed in; commands that cannot be undone (scene.save, play.*) only with atomic false.",
              {Arg("steps", ParamType::Array, "[{command, params}] in order (at most 100).", true),
               ArgDefault("atomic", ParamType::Boolean, "All or none (true), or run on and report each step (false).", Value::Boolean(true)),
               Arg("name", ParamType::String, "The undo step's name (default: Batch).")},
              "{ok, results: [{command, ok, data | error}], undoSteps} or the failure with {failedStep, results, rolledBack}", flag::Mutates, [](Call& c, EditorState& ed) {
                  const Value* list = c.Get("steps");
                  if (!list || list->array.empty() || list->array.size() > 100) return Result::Fail(code::InvalidParams, "steps holds 1 to 100 commands.");
                  const bool atomic = c.Bool("atomic", true);
                  if (atomic && ed.isPlaying()) return Result::Fail(code::Refused, "An all-or-nothing batch cannot run while the game plays (nothing it does then can be undone).");
                  Registry& table = okay::automation::Commands();
                  // Check every step before any runs.
                  for (std::size_t i = 0; i < list->array.size(); ++i) {
                      const Value& st = list->array[i];
                      const std::string which = "Step " + std::to_string(i + 1);
                      const Value* cmd = st.Get("command");
                      if (!cmd || !cmd->IsString()) return Result::Fail(code::InvalidParams, which + " names no command.");
                      const okay::automation::Command* k = table.Find(cmd->string);
                      if (!k) return Result::Fail(code::InvalidParams, which + ": there is no command '" + cmd->string + "'.");
                      const std::string target = k->aliasOf.empty() ? k->name : k->aliasOf;
                      if (target == "automation.batch" || target == "undo.rollback") return Result::Fail(code::InvalidParams, which + ": " + target + " cannot run inside a batch.");
                      if (atomic && (k->flags & flag::Mutates) && !(k->flags & flag::Undoable))
                          return Result::Fail(code::InvalidParams, which + ": " + cmd->string + " cannot be undone, so it cannot be part of an all-or-nothing batch (atomic false runs it).");
                      const Value* params = st.Get("params");
                      const std::string bad = okay::automation::Registry::Validate(*k, params ? *params : Value::Obj());
                      if (!bad.empty()) return Result::Fail(code::InvalidParams, which + " (" + cmd->string + "): " + bad);
                  }
                  const int before = ed.UndoDepth();
                  Value results = Value::Arr();
                  int failed = -1;
                  Result firstError;
                  c.host().BeginEdit(c.Str("name", "Batch"));
                  for (std::size_t i = 0; i < list->array.size(); ++i) {
                      const Value& st = list->array[i];
                      const Value* params = st.Get("params");
                      Result r = table.Run(c.host(), st.Get("command")->string, params ? *params : Value::Obj());
                      Value row = Value::Obj().Set("command", *st.Get("command")).Set("ok", Value::Boolean(r.ok));
                      if (r.ok) row.Set("data", r.data);
                      else row.Set("error", Value::Obj().Set("code", Value::Str(r.error.code)).Set("message", Value::Str(r.error.message)));
                      results.Push(std::move(row));
                      if (!r.ok && failed < 0) { failed = (int)i; firstError = r; }
                      if (!r.ok && atomic) break;
                  }
                  c.host().EndEdit(failed < 0);
                  if (failed >= 0 && atomic) {
                      // Take back what the steps before it did: they were one step of the history.
                      bool rolledBack = ed.UndoDepth() == before;
                      if (!rolledBack && ed.UndoDepth() == before + 1 && ed.CanUndo()) rolledBack = ed.Undo() && ed.UndoDepth() == before;
                      return Result::Fail(firstError.error.code, "Step " + std::to_string(failed + 1) + " failed: " + firstError.error.message + (rolledBack ? " Nothing was changed." : " The steps before it could not all be undone."),
                                          Value::Obj().Set("failedStep", Value::Num(failed + 1)).Set("results", std::move(results)).Set("rolledBack", Value::Boolean(rolledBack)));
                  }
                  return Result::Ok(Value::Obj().Set("ok", Value::Boolean(failed < 0)).Set("results", std::move(results)).Set("undoSteps", Value::Num(ed.UndoDepth() - before)));
              }, {code::InvalidParams, code::Refused}));
}

// ---- play.* (runtime testing) ----------------------------------------------------------------------------------------

/// A click play.test gives on an object: pressed on frame `frame`, let go on the next one, at the object's middle as
/// the main camera sees it on the game's screen (UICanvas), so the scene's own pointer code (Scene::DispatchPointer)
/// sends on_click as it would for a person's click.
struct PlayClick {
    std::string object;
    long long frame = 0;
    bool done = false;
    Value result;
};

/// What play.test adds to play.step: the log lines since Play started (errors, warnings, script output), objects to
/// read back at the end, and Stop.
struct PlayReport {
    bool on = false;
    bool stopAfter = true;
    std::uint64_t mark = 0;
    std::size_t maxLines = 50;
    std::vector<std::string> watch;
};

/// The newest log line's number (0 when the log keeps none).
std::uint64_t LogMark() {
    const std::vector<okay::automation::LogLine> last = okay::automation::LogSince(0, 1, 0);
    return last.empty() ? 0 : last.back().seq;
}

/// Where an object's middle is on the game's screen, from the main camera. False when it is not in front of the camera.
bool ScreenPointOf(okay::Scene& scene, GameObject& go, okay::Vec2& out) {
    if (!scene.mainCamera) return false;
    const okay::Bounds b = okay::world::ObjectBounds(go);
    const okay::Vec3 mid = b.IsEmpty() ? (go.transform ? go.transform->Position() : okay::Vec3{}) : b.center;
    float depth = 0.0f;
    if (!scene.mainCamera->WorldToScreen(mid, okay::UICanvas::Width(), okay::UICanvas::Height(), out, &depth)) return false;
    return depth > 0.0f && out.x >= 0 && out.y >= 0 && out.x <= okay::UICanvas::Width() && out.y <= okay::UICanvas::Height();
}

/// An object's state for play.test's watch list: where it is, how it is turned and its colour.
Value WatchState(okay::Scene& scene, const std::string& ref) {
    Error e;
    GameObject* g = okay::automation::FindObject(scene, ref, e);
    if (!g) return Value::Obj().Set("object", Value::Str(ref)).Set("error", Value::Str(e.message));
    Value w = Value::Obj().Set("object", Value::Str(ref)).Set("active", Value::Boolean(g->ActiveInHierarchy()));
    if (g->transform) {
        const okay::Vec3 p = g->transform->Position(), r = g->transform->LocalEulerAngles(), sc = g->transform->localScale;
        w.Set("position", okay::automation::Vec3Json(p.x, p.y, p.z)).Set("rotation", okay::automation::Vec3Json(r.x, r.y, r.z))
            .Set("scale", okay::automation::Vec3Json(sc.x, sc.y, sc.z));
    }
    if (const auto* mr = g->GetComponent<okay::MeshRenderer>())
        w.Set("color", Value::Arr().Push(Value::Num(mr->color.r)).Push(Value::Num(mr->color.g)).Push(Value::Num(mr->color.b)));
    return w;
}

/// play.step's (and play.test's) frames, run a slice at a time (about 8 ms of frames per Step) so a long run never holds
/// the editor's frame. The input is fed as PlayTest and the player feed it: every device, then the action map, then the
/// frame.
class PlayStepJob : public okay::automation::Job {
public:
    PlayStepJob(EditorState& ed, long long frames, double dt, std::vector<char> held, std::vector<char> tap, okay::Vec2 mouse, unsigned buttons,
                std::vector<PlayClick> clicks = {}, PlayReport report = {})
        : m_ed(ed), m_frames(frames), m_dt(dt), m_held(std::move(held)), m_tap(std::move(tap)), m_mouse(mouse), m_buttons(buttons),
          m_clicks(std::move(clicks)), m_report(std::move(report)) {}
    bool Step(okay::automation::Host&, okay::automation::JobInfo& info) override {
        const auto t0 = std::chrono::steady_clock::now();
        bool end = info.cancelRequested;
        while (!end && m_ran < m_frames && m_ed.isPlaying()) {
            std::vector<char> down = m_held;
            if (m_ran == 0) down.insert(down.end(), m_tap.begin(), m_tap.end());
            unsigned buttons = m_buttons;
            for (PlayClick& k : m_clicks) {
                if (m_ran == k.frame) {
                    Error e;
                    GameObject* g = okay::automation::FindObject(m_ed.scene(), k.object, e);
                    okay::Vec2 at;
                    const bool seen = g && ScreenPointOf(m_ed.scene(), *g, at);
                    k.result = Value::Obj().Set("object", Value::Str(k.object)).Set("frame", Value::Num((double)k.frame)).Set("onScreen", Value::Boolean(seen));
                    if (!g) k.result.Set("error", Value::Str(e.message));
                    else if (!seen) k.result.Set("error", Value::Str("The object is not in front of the main camera, so it cannot be clicked."));
                    if (seen) { m_mouse = at; buttons |= 1u; k.result.Set("x", Value::Num(at.x)).Set("y", Value::Num(at.y)); }
                    k.done = true;
                }
            }
            okay::Input::ClearTypedText();
            okay::Input::FeedKeys(down);
            okay::Input::FeedMouse(m_mouse, buttons);
            okay::InputActions::Tick();
            ++m_ran;
            if (!m_ed.PlayFrame(m_dt, false, 0.0f)) { m_quit = okay::Game::QuitRequested(); end = true; break; }
            if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() >= 8.0) break;
        }
        info.Report((double)m_ran, (double)m_frames, "Frame " + std::to_string(m_ran) + " of " + std::to_string(m_frames));
        if (!end && m_ran < m_frames && m_ed.isPlaying()) return false;
        okay::Input::FeedKeys({});
        okay::Input::FeedMouse(m_mouse, 0);
        Value data = Value::Obj().Set("frames", Value::Num((double)m_ran)).Set("time", Value::Num(okay::Time::ElapsedTimeD()))
                         .Set("quit", Value::Boolean(m_quit)).Set("playing", Value::Boolean(m_ed.isPlaying()));
        if (m_report.on) Finish(data);
        info.result = info.cancelRequested ? Result::Fail(code::Cancelled, "The game was stopped after " + std::to_string(m_ran) + " frames.", data)
                                           : Result::Ok(std::move(data));
        return true;
    }

private:
    /// play.test's answer: what the run wrote to the log, the clicks, the watched objects, and Stop.
    void Finish(Value& data) {
        Value errors = Value::Arr(), warnings = Value::Arr(), output = Value::Arr();
        std::size_t nErr = 0, nWarn = 0;
        for (const okay::automation::LogLine& l : okay::automation::LogSince(m_report.mark, 0, (int)okay::Log::Level::Info)) {
            const bool isErr = l.level >= (int)okay::Log::Level::Error, isWarn = l.level == (int)okay::Log::Level::Warning;
            if (isErr) { if (nErr++ < m_report.maxLines) errors.Push(Value::Str(l.text)); }
            else if (isWarn) { if (nWarn++ < m_report.maxLines) warnings.Push(Value::Str(l.text)); }
            else if (output.array.size() < m_report.maxLines) output.Push(Value::Str(l.text));
        }
        Value clicks = Value::Arr();
        for (const PlayClick& k : m_clicks)
            clicks.Push(k.done ? k.result : Value::Obj().Set("object", Value::Str(k.object)).Set("frame", Value::Num((double)k.frame)).Set("error", Value::Str("The run ended before this frame.")));
        Value watched = Value::Arr();
        for (const std::string& w : m_report.watch) watched.Push(WatchState(m_ed.scene(), w));
        data.Set("errors", Value::Num((double)nErr)).Set("warnings", Value::Num((double)nWarn))
            .Set("errorLines", std::move(errors)).Set("warningLines", std::move(warnings)).Set("output", std::move(output))
            .Set("clicks", std::move(clicks)).Set("watch", std::move(watched)).Set("ok", Value::Boolean(nErr == 0));
        if (m_report.stopAfter && m_ed.isPlaying()) m_ed.Stop();
        data.Set("playing", Value::Boolean(m_ed.isPlaying()));
    }

    EditorState& m_ed;
    long long m_frames, m_ran = 0;
    double m_dt;
    std::vector<char> m_held, m_tap;
    okay::Vec2 m_mouse;
    unsigned m_buttons;
    std::vector<PlayClick> m_clicks;
    PlayReport m_report;
    bool m_quit = false;
};

/// play.step's and play.test's input settings: the held and tapped keys and the mouse. "" when they are fine.
std::string ReadPlayInput(Call& c, std::vector<char>& held, std::vector<char>& tap, okay::Vec2& mouse, unsigned& buttons) {
    auto keyList = [&](const char* name, std::vector<char>& out) -> std::string {
        if (const Value* v = c.Get(name)) for (const Value& k : v->array) {
            if (!k.IsString()) return std::string(name) + " holds key names (text).";
            const char ch = okay::Input::IsKnownKeyName(k.string) ? okay::Input::KeyFromName(k.string) : 0;
            if (!ch) return "'" + k.string + "' is not a key name (a-z, 0-9, space, enter, shift, up, f1 ...).";
            out.push_back(ch);
        }
        return {};
    };
    std::string bad = keyList("keys", held);
    if (bad.empty()) bad = keyList("tap", tap);
    if (!bad.empty()) return bad;
    if (const Value* m = c.Get("mouse")) {
        if (const Value* x = m->Get("x")) if (x->IsNumber()) mouse.x = (float)x->number;
        if (const Value* y = m->Get("y")) if (y->IsNumber()) mouse.y = (float)y->number;
        if (const Value* b = m->Get("buttons")) for (const Value& k : b->array) if (k.IsNumber() && k.number >= 0 && k.number <= 2) buttons |= 1u << (int)k.number;
    }
    return {};
}

/// A play job: a few frames are answered at once, a longer run goes on between editor frames.
Result RunPlayJob(Call& c, std::unique_ptr<PlayStepJob> job, long long frames) {
    if (frames <= 30) {
        okay::automation::JobInfo info;
        while (!job->Step(c.host(), info)) {}
        return info.result;
    }
    return c.StartJob(std::move(job), Value::Obj().Set("frames", Value::Num((double)frames)));
}

void AddPlayCommands(Registry& r) {
    r.Add(EditorCommand("play.start", "Start Play as the editor's Play button does: the scene is put aside and runs as the game; play.stop brings it back unchanged.",
              {}, "{playing}", flag::Mutates, [](Call&, EditorState& ed) {
                  const std::string why = ed.PlayBlockedReason();
                  if (!why.empty()) return Result::Fail(code::Refused, why);
                  ed.Play();
                  if (!ed.isPlaying()) return Result::Fail(code::Failed, "Play did not start.");
                  return Result::Ok(Value::Obj().Set("playing", Value::Boolean(true)));
              }, {code::Refused, code::Failed}));
    r.Add(EditorCommand("play.stop", "Stop Play: the scene goes back to how it was before Play.", {}, "{playing}", flag::Mutates | flag::AllowInPlay | flag::NeedsPlay,
              [](Call&, EditorState& ed) {
                  ed.Stop();
                  return Result::Ok(Value::Obj().Set("playing", Value::Boolean(ed.isPlaying())));
              }));
    r.Add(EditorCommand("play.step", "Run frames of the playing game with scripted input held down (keys, mouse), through the editor's Play loop; then read the state with object.inspect, physics.bodies or log.read.",
              {ArgDefault("frames", ParamType::Integer, "How many frames (1 to 36000).", Value::Num(1)),
               ArgDefault("dt", ParamType::Number, "Seconds per frame.", Value::Num(1.0 / 60.0)),
               ArgDefault("keys", ParamType::Array, "Keys held for every frame: \"w\", \"space\", \"left\", \"shift\" ...", Value::Arr()),
               ArgDefault("tap", ParamType::Array, "Keys pressed for the first frame only.", Value::Arr()),
               Arg("mouse", ParamType::Object, "{\"x\":..,\"y\":..,\"buttons\":[0,1,2]}: the pointer in screen pixels and the buttons held.")},
              "{frames, time, quit, playing} (over 30 frames it runs as a job between editor frames: {job, state} while it runs)", flag::Mutates | flag::AllowInPlay | flag::NeedsPlay | flag::Slow, [](Call& c, EditorState& ed) {
                  const long long frames = c.Int("frames", 1);
                  const double dt = c.Num("dt", 1.0 / 60.0);
                  if (frames < 1 || frames > 36000) return Result::Fail(code::InvalidParams, "frames must be 1 to 36000.");
                  if (!(dt > 0.0 && dt <= 0.1)) return Result::Fail(code::InvalidParams, "dt must be above 0 and at most 0.1 seconds.");
                  std::vector<char> held, tap;
                  okay::Vec2 mouse{0, 0};
                  unsigned buttons = 0;
                  const std::string bad = ReadPlayInput(c, held, tap, mouse, buttons);
                  if (!bad.empty()) return Result::Fail(code::InvalidParams, bad);
                  return RunPlayJob(c, std::make_unique<PlayStepJob>(ed, frames, dt, std::move(held), std::move(tap), mouse, buttons), frames);
              }, {code::InvalidParams}));
    r.Add(EditorCommand("play.test", "Test the game in one call: press Play (unless it is playing), run frames with keys held, clicks on objects and the mouse, then read what happened and press Stop. The answer has every error and warning the run wrote (script errors and exceptions included, with their file and line when the language gives them), what the scripts printed, the clicks, and the watched objects' position, turn and colour at the end. Nothing the game did stays: Stop puts the scene back.",
              {ArgDefault("frames", ParamType::Integer, "How many frames (1 to 36000).", Value::Num(120)),
               Arg("seconds", ParamType::Number, "Instead of frames: how long, in game seconds (frames = seconds / dt)."),
               ArgDefault("dt", ParamType::Number, "Seconds per frame.", Value::Num(1.0 / 60.0)),
               ArgDefault("keys", ParamType::Array, "Keys held for every frame: \"w\", \"space\", \"left\", \"shift\" ...", Value::Arr()),
               ArgDefault("tap", ParamType::Array, "Keys pressed for the first frame only.", Value::Arr()),
               Arg("mouse", ParamType::Object, "{\"x\":..,\"y\":..,\"buttons\":[0,1,2]}: the pointer in screen pixels and the buttons held."),
               Arg("clicks", ParamType::Array, "Clicks on objects: [{\"object\": \"Cube\", \"frame\": 30}] (pressed on that frame, let go on the next; \"at\": seconds instead of frame)."),
               Arg("watch", ParamType::Array, "Objects whose position, turn and colour to report at the end (before Stop)."),
               ArgDefault("stop", ParamType::Boolean, "Press Stop at the end (false: the game keeps playing for play.step and play.stop).", Value::Boolean(true)),
               ArgDefault("maxLines", ParamType::Integer, "At most this many lines of each kind (errors, warnings, output).", Value::Num(50))},
              "{ok, frames, time, playing, errors, warnings, errorLines, warningLines, output, clicks: [{object, frame, x, y, onScreen}], watch: [{object, position, rotation, scale, color}]} (over 30 frames it runs as a job between editor frames: {job, state} while it runs)",
              flag::Mutates | flag::AllowInPlay | flag::Slow, [](Call& c, EditorState& ed) {
                  const double dt = c.Num("dt", 1.0 / 60.0);
                  if (!(dt > 0.0 && dt <= 0.1)) return Result::Fail(code::InvalidParams, "dt must be above 0 and at most 0.1 seconds.");
                  long long frames = c.Int("frames", 120);
                  if (c.Has("seconds")) {
                      const double sec = c.Num("seconds", 2.0);
                      if (!(sec > 0.0 && sec <= 600.0)) return Result::Fail(code::InvalidParams, "seconds must be above 0 and at most 600.");
                      frames = (long long)std::ceil(sec / dt - 1e-9);
                  }
                  if (frames < 1 || frames > 36000) return Result::Fail(code::InvalidParams, "frames must be 1 to 36000.");
                  std::vector<char> held, tap;
                  okay::Vec2 mouse{0, 0};
                  unsigned buttons = 0;
                  const std::string bad = ReadPlayInput(c, held, tap, mouse, buttons);
                  if (!bad.empty()) return Result::Fail(code::InvalidParams, bad);
                  std::vector<PlayClick> clicks;
                  if (const Value* cl = c.Get("clicks")) for (const Value& k : cl->array) {
                      const Value* o = k.Get("object");
                      if (!o || !o->IsString() || o->string.empty()) return Result::Fail(code::InvalidParams, "Each click names its object: {\"object\": \"Cube\", \"frame\": 30}.");
                      PlayClick pc;
                      pc.object = o->string;
                      if (const Value* f = k.Get("frame")) if (f->IsNumber()) pc.frame = (long long)f->number;
                      if (const Value* at = k.Get("at")) if (at->IsNumber()) pc.frame = (long long)std::floor(at->number / dt);
                      if (pc.frame < 0 || pc.frame >= frames - 1) return Result::Fail(code::InvalidParams, "A click's frame must be from 0 to " + std::to_string(frames - 2) + " (it is let go on the next frame).");
                      clicks.push_back(std::move(pc));
                  }
                  if (clicks.size() > 100) return Result::Fail(code::InvalidParams, "At most 100 clicks.");
                  PlayReport rep;
                  rep.on = true;
                  rep.stopAfter = c.Bool("stop", true);
                  rep.maxLines = (std::size_t)std::max(1LL, std::min(500LL, c.Int("maxLines", 50)));
                  if (const Value* w = c.Get("watch")) for (const Value& o : w->array) if (o.IsString()) rep.watch.push_back(o.string);
                  okay::automation::InstallLogRing();
                  rep.mark = LogMark();   // before Play: a script that does not compile says so when Play starts
                  if (!ed.isPlaying()) {
                      const std::string why = ed.PlayBlockedReason();
                      if (!why.empty()) return Result::Fail(code::Refused, why);
                      ed.Play();
                      if (!ed.isPlaying()) return Result::Fail(code::Failed, "Play did not start.");
                  }
                  return RunPlayJob(c, std::make_unique<PlayStepJob>(ed, frames, dt, std::move(held), std::move(tap), mouse, buttons, std::move(clicks), std::move(rep)), frames);
              }, {code::InvalidParams, code::Refused, code::Failed}));
    r.Add(EditorCommand("play.state", "Whether the game is playing or paused, its game time and frame count, and why Play is refused if it is.",
              {}, "{playing, paused, time, frames, playBlocked}", 0, [](Call&, EditorState& ed) {
                  return Result::Ok(Value::Obj().Set("playing", Value::Boolean(ed.isPlaying())).Set("paused", Value::Boolean(ed.isPlaying() && ed.paused()))
                                        .Set("time", Value::Num(okay::Time::ElapsedTimeD())).Set("frames", Value::Num((double)okay::Time::FrameCount()))
                                        .Set("playBlocked", Value::Str(ed.PlayBlockedReason())));
              }));
}

// ---- ui.* --------------------------------------------------------------------------------------------------------------

void AddUiCommands(Registry& r) {
    r.Add(EditorCommand("ui.tree", "The screen-space UI widgets in the scene with the rectangle each one takes on a screen of the given size (the editor's UI selection uses the same layout).",
              {ArgDefault("width", ParamType::Number, "Screen width in pixels.", Value::Num(1920)), ArgDefault("height", ParamType::Number, "Screen height in pixels.", Value::Num(1080))},
              "{widgets: [{id, name, path, type, x, y, w, h, active}]}", 0, [](Call& c, EditorState& ed) {
                  const float w = (float)c.Num("width", 1920), h = (float)c.Num("height", 1080);
                  Value out = Value::Arr();
                  for (const auto& up : ed.scene().Objects()) {
                      GameObject* g = up.get();
                      if (!g || g->IsDestroyed() || g->transient) continue;
                      if (!okay::GetUIRect(g).valid) continue;
                      okay::Vec2 o, s;
                      if (!okay::GetUIScreenRect(g, w, h, o, s)) continue;
                      std::string type;
                      for (const auto& k : g->Components()) {
                          if (!k) continue;
                          auto info = okay::PropertyRegistry::FindFor(*k);
                          if (info && info->name.rfind("UI", 0) == 0) { type = info->name; break; }
                      }
                      out.Push(Value::Obj().Set("id", Value::Str(g->Guid())).Set("name", Value::Str(g->name)).Set("path", Value::Str(g->Path()))
                                   .Set("type", Value::Str(type)).Set("x", Value::Num(o.x)).Set("y", Value::Num(o.y)).Set("w", Value::Num(s.x)).Set("h", Value::Num(s.y))
                                   .Set("active", Value::Boolean(g->ActiveInHierarchy())));
                  }
                  return Result::Ok(Value::Obj().Set("widgets", std::move(out)));
              }));
    r.Add(EditorCommand("ui.create", "Create a UI widget object (a UI component type such as UIButton, UIPanel, UIImage, UISlider, UIToggle, UIText), optionally with its text and place, as one undo step.",
              {Arg("type", ParamType::String, "The UI component type (component.types with filter \"UI\" lists them).", true),
               Arg("name", ParamType::String, "The object's name (default: the type)."), Arg("parent", ParamType::String, "Put it under this object (a panel)."),
               Arg("text", ParamType::String, "Its text (the widget's text or label property)."),
               Arg("position", ParamType::Vec3, "Its offset in pixels (x, y)."), Arg("size", ParamType::Vec3, "Its size in pixels (x, y).")},
              "{id, name, path, components, set: [property paths written]}", flag::Undoable, [](Call& c, EditorState& ed) {
                  auto info = okay::PropertyRegistry::FindByName(c.Str("type"));
                  if (!info || !info->add) return Result::Fail(code::NotFound, "There is no UI component type '" + c.Str("type") + "' that can be added.");
                  if (info->name.rfind("UI", 0) != 0 && info->category.find("UI") == std::string::npos)
                      return Result::Fail(code::InvalidParams, info->name + " is not a UI widget type.");
                  GameObject* parent = nullptr;
                  if (c.Has("parent")) {
                      Error e;
                      parent = Find(c, ed, "parent", e);
                      if (!parent) return Fail(e);
                  }
                  GameObject* go = ed.CreateEmpty(c.Str("name", info->name));
                  if (!go || !info->add(*go)) return Result::Fail(code::Failed, info->name + " could not be added.");
                  if (parent && go->transform) go->transform->SetParent(parent->transform, false);
                  Value set = Value::Arr();
                  auto write = [&](const char* prop, const std::string& text) {
                      if (!info->Find(prop)) return;
                      const auto w = okay::PropertyRegistry::WritePropertyFromText(*go, info->name + "." + prop, text);
                      if (w.ok) set.Push(Value::Str(w.path));
                  };
                  if (c.Has("text")) for (const char* prop : {"text", "label", "placeholder"}) if (info->Find(prop)) { write(prop, c.Str("text")); break; }
                  float f[3];
                  if (c.Has("position")) { c.Vec("position", f); write("position", std::to_string(f[0]) + " " + std::to_string(f[1])); }
                  if (c.Has("size")) { c.Vec("size", f); write("size", std::to_string(f[0]) + " " + std::to_string(f[1])); }
                  ed.Select(go);
                  Value v = okay::automation::ObjectSummary(*go);
                  v.Set("set", std::move(set));
                  return Result::Ok(std::move(v));
              }, {code::NotFound, code::Failed}));
}

// ---- editor.tools (the toolbar model) ------------------------------------------------------------------------------

Value ToolsJson(EditorState& ed) {
    const toolbar::State& t = toolbar::Current();
    return Value::Obj().Set("tool", Value::Str(toolbar::ToolName(t.tool))).Set("snap", Value::Boolean(t.snap)).Set("snapSize", Value::Num(t.snapSize))
        .Set("space", Value::Str(t.gizmoLocal ? "local" : "world")).Set("playing", Value::Boolean(ed.isPlaying())).Set("paused", Value::Boolean(ed.isPlaying() && ed.paused()));
}

void AddSceneToolCommands(Registry& r) {
    r.Add(EditorCommand("editor.tools", "Read or set the Scene view's tools as the toolbar shows them: the transform tool (move, rotate, scale), snapping and its grid step, and the gizmo's axes (world or local). The op.tools.* and op.toolbar.* ops are the same buttons one by one.",
              {ArgChoice("tool", {"move", "rotate", "scale"}, "The transform tool.", nullptr), Arg("snap", ParamType::Boolean, "Snap to the grid."),
               Arg("snapSize", ParamType::Number, "The grid step (0.01 to 100)."), ArgChoice("space", {"world", "local"}, "The gizmo's axes.", nullptr)},
              "{tool, snap, snapSize, space, playing, paused}", flag::Mutates | flag::AllowInPlay, [](Call& c, EditorState& ed) {
                  toolbar::State& t = toolbar::Current();
                  if (c.Has("snapSize")) {
                      const double v = c.Num("snapSize");
                      if (!(v >= 0.01 && v <= 100.0)) return Result::Fail(code::InvalidParams, "snapSize must be 0.01 to 100.");
                      t.snapSize = (float)v;
                  }
                  if (c.Has("tool")) { const std::string k = c.Str("tool"); t.tool = k == "rotate" ? toolbar::Tool::Rotate : k == "scale" ? toolbar::Tool::Scale : toolbar::Tool::Move; }
                  if (c.Has("snap")) t.snap = c.Bool("snap");
                  if (c.Has("space")) t.gizmoLocal = c.Str("space") == "local";
                  return Result::Ok(ToolsJson(ed));
              }));
}

// ---- prefab mode ---------------------------------------------------------------------------------------------------

Value PrefabJson(EditorState& ed) {
    Value crumbs = Value::Arr();
    for (const auto& c : ed.PrefabCrumbs())
        crumbs.Push(Value::Obj().Set("label", Value::Str(c.label)).Set("path", Value::Str(c.path)).Set("unsaved", Value::Boolean(c.unsaved)));
    Value v = Value::Obj().Set("prefabMode", Value::Boolean(ed.InPrefabMode())).Set("depth", Value::Num(ed.PrefabDepth()))
                  .Set("path", Value::Str(ed.PrefabPath())).Set("levels", std::move(crumbs));
    if (GameObject* root = ed.PrefabRootObject()) v.Set("root", Value::Str(root->Guid()));
    if (!ed.PrefabNote().empty()) v.Set("note", Value::Str(ed.PrefabNote()));
    return v;
}

void AddPrefabModeCommands(Registry& r) {
    r.Add(EditorCommand("prefab.open", "Open a prefab in prefab mode (its contents become the scene being edited; the scene is put aside and comes back on prefab.close), as double-clicking it does. Name the file or an instance.",
              {Arg("path", ParamType::String, "The .okayprefab file."), Arg("object", ParamType::String, "Or: an instance in the scene; its prefab opens.")},
              "{prefabMode, depth, path, levels, root}", flag::Mutates, [](Call& c, EditorState& ed) {
                  std::string err;
                  bool ok = false;
                  if (c.Has("object")) {
                      Error e;
                      GameObject* g = Find(c, ed, "object", e);
                      if (!g) return Fail(e);
                      ok = ed.OpenPrefabOf(g, &err);
                  } else if (c.Has("path")) {
                      ok = ed.OpenPrefab(ProjectFile(ed, c.Str("path")), &err);
                  } else return Result::Fail(code::InvalidParams, "Name the prefab file (path) or an instance (object).");
                  if (!ok) return Result::Fail(code::Failed, err.empty() ? "The prefab could not be opened." : err);
                  return Result::Ok(PrefabJson(ed));
              }, {code::Failed}));
    r.Add(EditorCommand("prefab.save", "Write the open prefab to its file (prefab mode's Save); its instances update when prefab mode closes.",
              {}, "{saved, warning, ...prefab state}", flag::Mutates, [](Call&, EditorState& ed) {
                  if (!ed.InPrefabMode()) return Result::Fail(code::Refused, "No prefab is open (prefab.open).");
                  std::string err, warn;
                  if (!ed.SavePrefab(&err, &warn)) return Result::Fail(code::Failed, err.empty() ? "The prefab could not be saved." : err);
                  Value v = PrefabJson(ed).Set("saved", Value::Boolean(true));
                  if (!warn.empty()) v.Set("warning", Value::Str(warn));
                  return Result::Ok(std::move(v));
              }, {code::Refused, code::Failed}));
    r.Add(EditorCommand("prefab.revert", "Throw away the open prefab's edits and read its file again (one undo step).",
              {}, "the prefab state", flag::Mutates, [](Call&, EditorState& ed) {
                  if (!ed.InPrefabMode()) return Result::Fail(code::Refused, "No prefab is open (prefab.open).");
                  std::string err;
                  if (!ed.RevertPrefab(&err)) return Result::Fail(code::Failed, err.empty() ? "The prefab could not be read again." : err);
                  return Result::Ok(PrefabJson(ed));
              }, {code::Refused, code::Failed}));
    r.Add(EditorCommand("prefab.close", "Leave prefab mode one level (save first with save true; without it this level's unsaved edits are dropped); saved prefabs update their instances in the level below.",
              {ArgDefault("save", ParamType::Boolean, "Save the prefab first.", Value::Boolean(true)),
               ArgDefault("all", ParamType::Boolean, "Go all the way back to the scene.", Value::Boolean(false))},
              "the prefab state, note", flag::Mutates, [](Call& c, EditorState& ed) {
                  if (!ed.InPrefabMode()) return Result::Fail(code::Refused, "No prefab is open.");
                  std::string err;
                  const bool save = c.Bool("save", true);
                  const bool ok = c.Bool("all", false) ? ed.ClosePrefabTo(0, save, &err) : ed.ClosePrefab(save, &err);
                  if (!ok) return Result::Fail(code::Failed, err.empty() ? "Prefab mode could not be left." : err);
                  return Result::Ok(PrefabJson(ed));
              }, {code::Refused, code::Failed}));
    r.Add(EditorCommand("prefab.state", "Whether a prefab is open in prefab mode: its file, the levels (Scene > Enemy > Weapon) and which have unsaved changes.",
              {}, "{prefabMode, depth, path, levels, root, note}", 0, [](Call&, EditorState& ed) { return Result::Ok(PrefabJson(ed)); }));
}

void AddEditorCommands(Registry& r) {
    AddSceneCommands(r);
    AddObjectCommands(r);
    AddUndoCommands(r);
    AddTransactionCommands(r);
    AddPlayCommands(r);
    AddUiCommands(r);
    AddPrefabModeCommands(r);
    AddSceneToolCommands(r);
    AddVsCommands(r);
    AddModelingCommands(r);   // model.* (AutomationModeling.cpp)
    AddOpCommands(r);   // last: some ops are aliases of the commands above
}

} // namespace

void RegisterEditorCommands() { okay::automation::AddProvider("editor", &AddEditorCommands); }

// ---- The link ------------------------------------------------------------------------------------------------------

namespace {
struct Link {
    okay::automation::LinkServer server;
    std::map<int, std::unique_ptr<okay::automation::McpServer>> sessions;
    std::unique_ptr<EditorHost> host;
    okay::editor::EditorState* ed = nullptr;
    bool loaded = false;
    bool flag = false;
    bool savedFlag = false;
    bool scripts = true;        // Allow scripts from Automation
    bool savedScripts = true;
    std::string error;
    std::string lastCommand;
    std::string project;
};
Link& TheLink() { static Link l; return l; }

std::string FlagFile() { return okay::edtabs::UserFile("automation_link.txt"); }
}

bool& LinkFlag() {
    Link& l = TheLink();
    if (!l.loaded) {
        l.loaded = true;
        if (!okay::edtabs::UserFilesDir().empty()) {   // only the editor has a per-user folder; tools and tests keep nothing
            // "on" / "off", then the options: "scripts=off" (an old file has only the first word: scripts stay on).
            std::ifstream f(FlagFile());
            std::string word;
            l.flag = (f >> word) && word == "on";
            while (f >> word) if (word == "scripts=off") l.scripts = false; else if (word == "scripts=on") l.scripts = true;
        }
        l.savedFlag = l.flag;
        l.savedScripts = l.scripts;
    }
    return l.flag;
}

bool& ScriptsFlag() {
    LinkFlag();   // read the file once
    return TheLink().scripts;
}

bool& PanelFlag() { static bool open = false; return open; }   // drawn by AutomationPanel.cpp

int LinkClients() { return TheLink().server.Running() ? TheLink().server.Clients() : 0; }
std::string LinkLastCommand() { return TheLink().lastCommand; }
std::string LinkProject() { return TheLink().server.Running() ? TheLink().project : std::string(); }

void LinkFrame(EditorState& ed) {
    Link& l = TheLink();
    const bool want = LinkFlag();
    static bool openAsked = [] {   // OKAY_AI_CHAT_OPEN=1: open the Connect to Claude window at start (docs/try_it, screenshots)
        const char* v = std::getenv("OKAY_AI_CHAT_OPEN");
        return v && *v && *v != '0';
    }();
    if (openAsked) { PanelFlag() = true; openAsked = false; }
    if (want && !l.savedFlag) PanelFlag() = true;   // turned on: show what it is for and how to connect
    if (want != l.savedFlag || l.scripts != l.savedScripts) {   // remember the choices for the next start
        if (!okay::edtabs::UserFilesDir().empty())
            std::ofstream(FlagFile(), std::ios::trunc) << (want ? "on" : "off") << (l.scripts ? " scripts=on\n" : " scripts=off\n");
        l.savedFlag = want;
        l.savedScripts = l.scripts;
    }
    if (!LinkPoll(ed, want) && want && !l.error.empty()) l.flag = false;   // the menu shows it off again; the log says why
    AgentFrame(ed);
}

EditorAgent& TheEditorAgent() { static EditorAgent a; return a; }

void EditorAgent::CheckBackends(bool force) {
    if (claudeChecked && !force) return;
    const bool first = !claudeChecked;
    claudeChecked = true;
    claude = checkClaudeCode ? checkClaudeCode() : ClaudeCodeStatus();
    if (first && !backendChosen && claude.found && claude.signedIn) settings.backend = okay::automation::AgentBackend::ClaudeCode;
}

namespace {
std::int64_t NowSeconds() {
    return (std::int64_t)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
}  // namespace

std::string EditorAgent::chatFolder() const {
    const std::string& dir = okay::edtabs::UserFilesDir();
    if (dir.empty() || !settings.chat.saveHistory) return std::string();
    return (std::filesystem::u8path(dir) / "ai_chats").u8string();
}

std::string EditorAgent::settingsFile() const {
    const std::string& dir = okay::edtabs::UserFilesDir();
    return dir.empty() ? std::string() : (std::filesystem::u8path(dir) / "ai_chat_settings.txt").u8string();
}

void EditorAgent::LoadChats() {
    if (chatsLoaded) return;
    chatsLoaded = true;
    // The settings: the chat's own options, then the agent's (model, limits, ask first), in one "key=value" file. The
    // API key is never in it (it lives in its own protected file, AgentKeyFile).
    const std::string sf = settingsFile();
    if (!sf.empty()) {
        std::ifstream f(std::filesystem::u8path(sf), std::ios::binary);
        if (f) {
            std::stringstream ss;
            ss << f.rdbuf();
            const std::string text = ss.str();
            okay::automation::chat::LoadSettingsText(text, settings.chat);
            std::istringstream in(text);
            std::string line;
            while (std::getline(in, line)) {
                const std::size_t eq = line.find('=');
                if (eq == std::string::npos) continue;
                const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
                if (k == "model" && !v.empty() && v.size() < 96) settings.model = v;
                else if (k == "ask_first") settings.askFirst = v != "0";
                else if (k == "allow_scripts") settings.allowScripts = v == "1";
                else if (k == "max_steps") settings.maxSteps = std::max(1, std::atoi(v.c_str()));
                else if (k == "max_cost") settings.maxCostUsd = std::max(0.05, std::atof(v.c_str()));
                else if (k == "max_tokens") settings.maxTokens = std::max(10000LL, std::atoll(v.c_str()));
                else if (k == "result_chars") settings.resultChars = std::min(200000, std::max(500, std::atoi(v.c_str())));
                else if (k == "max_output") settings.maxOutputTokens = std::min(128000, std::max(256, std::atoi(v.c_str())));
                else if (k == "backend" && (v == "api" || v == "claude_code")) {   // the person's own choice beats the first-found default
                    settings.backend = v == "api" ? okay::automation::AgentBackend::Api : okay::automation::AgentBackend::ClaudeCode;
                    backendChosen = true;
                }
            }
        }
    }
    chats.SetFolder(chatFolder());
    chats.Load();
}

void EditorAgent::SaveSettings() const {
    const std::string sf = settingsFile();
    if (sf.empty()) return;
    char cost[32];
    std::snprintf(cost, sizeof cost, "%.2f", settings.maxCostUsd);
    std::string text = okay::automation::chat::SaveSettingsText(settings.chat);
    text += "model=" + settings.model + "\n";
    text += std::string("ask_first=") + (settings.askFirst ? "1" : "0") + "\n";
    text += std::string("allow_scripts=") + (settings.allowScripts ? "1" : "0") + "\n";
    text += "max_steps=" + std::to_string(settings.maxSteps) + "\n";
    text += std::string("max_cost=") + cost + "\n";
    text += "max_tokens=" + std::to_string(settings.maxTokens) + "\n";
    text += "result_chars=" + std::to_string(settings.resultChars) + "\n";
    text += "max_output=" + std::to_string(settings.maxOutputTokens) + "\n";
    text += std::string("backend=") + (settings.backend == okay::automation::AgentBackend::Api ? "api" : "claude_code") + "\n";
    std::ofstream(std::filesystem::u8path(sf), std::ios::binary | std::ios::trunc) << text;
}

void EditorAgent::NewChat() {
    if (Running()) return;
    // An empty chat is reused instead of piling up.
    if (okay::automation::chat::Conversation* c = chats.Current()) if (c->messages.empty()) return;
    chats.New(NowSeconds());
}

struct EditorAgent::BackendCheck {
    std::atomic<bool> done{false};
    ClaudeCodeStatus result;
};

void EditorAgent::CheckBackendsAsync() {
    if (m_check || !checkClaudeCode) return;
    auto job = std::make_shared<BackendCheck>();
    m_check = job;
    auto check = checkClaudeCode;
    okay::EngineJobs().Submit([job, check] { job->result = check(); job->done.store(true); },
                              okay::JobOptions{okay::JobPriority::Normal, "Find Claude Code"});
}

void EditorAgent::PollBackends() {
    if (!m_check || !m_check->done.load()) return;
    const bool first = !claudeChecked;
    claude = m_check->result;
    claudeChecked = true;
    m_check.reset();
    if (first && !backendChosen && claude.found && claude.signedIn) settings.backend = okay::automation::AgentBackend::ClaudeCode;
}

bool EditorAgent::Start(EditorState& e, const std::string& task, std::string& error) {
    if (Running()) { error = "A run is going on; stop it first."; return false; }
    chats.New(NowSeconds());
    return Send(e, task, error);
}

bool EditorAgent::Send(EditorState& e, const std::string& text, std::string& error) {
    if (Running()) { error = "Claude is still answering; stop it first."; return false; }
    std::string t = text;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\n' || t.back() == '\r')) t.pop_back();
    if (t.empty()) { error = "Type a message first."; return false; }
    okay::automation::chat::Conversation* c = chats.Current();
    if (!c) c = &chats.New(NowSeconds());
    const bool rebuild = m_rebuild || agentChat != c->id;
    m_rebuild = false;
    return Launch(e, *c, t, rebuild, c->messages.size(), error);
}

bool EditorAgent::Retry(EditorState& e, std::string& error) {
    if (Running()) { error = "Claude is still answering; stop it first."; return false; }
    okay::automation::chat::Conversation* c = chats.Current();
    if (!c) { error = "There is nothing to retry."; return false; }
    const std::size_t u = c->LastUserIndex();
    if (u == static_cast<std::size_t>(-1)) { error = "There is nothing to retry."; return false; }
    const std::string before = c->SessionBefore(u);
    std::string question;
    okay::automation::chat::PrepareRetry(*c, question);
    m_pendingResume = before;
    m_forkNext = true;
    return Launch(e, *c, question, true, u, error);
}

bool EditorAgent::EditMessage(std::size_t userIndex, std::string& text) {
    if (Running()) return false;
    okay::automation::chat::Conversation* c = chats.Current();
    if (!c) return false;
    const std::string before = c->SessionBefore(userIndex);
    if (!okay::automation::chat::PrepareEdit(*c, userIndex, text)) return false;
    m_pendingResume = before;
    m_forkNext = true;
    m_rebuild = true;
    c->updated = NowSeconds();
    chats.Save(*c);
    return true;
}

bool EditorAgent::Launch(EditorState& e, okay::automation::chat::Conversation& c, const std::string& text, bool rebuild,
                         std::size_t userIndex, std::string& error) {
    using okay::automation::AgentBackend;
    namespace ch = okay::automation::chat;
    const bool plan = settings.backend == AgentBackend::ClaudeCode;
    okay::automation::AgentSettings st = settings;
    st.askFirst = settings.askFirst && !c.allowAll;
    std::string key;
    if (plan) {
        // `claude auth status` starts a program (a second or two): it ran when the window opened; it runs again here only
        // when that found no signed-in Claude Code (not on every message, which froze the window each time).
        if (!claudeChecked || !claude.found || !claude.signedIn) CheckBackends(true);
        if (!claude.found || !claude.signedIn) { error = claude.message; return false; }
        if (okayProgram.empty() && st.chat.toolMode != ch::ToolMode::ChatOnly) {
            error = "The okay program (okay.exe) was not found beside the editor or in its Tools folder; Claude Code needs it to reach this editor.";
            return false;
        }
        EnsureEditorCommands();
        if (st.chat.toolMode != ch::ToolMode::ChatOnly) {
            // Claude Code reaches this editor through okay mcp and the Automation Link: it is turned on for the run.
            if (!LinkFlag()) { LinkFlag() = true; okay::Log::Info("Automation Link turned on for the AI agent's Claude Code run."); }
            if (!LinkPoll(e, true)) { error = "The Automation Link could not start: " + LinkStatus(); return false; }
        }
        st.claudeProgram = claude.program;
        st.okayProgram = okayProgram;
    } else {
        std::string source;
        key = findKey ? findKey(&source) : std::string();
        if (key.empty()) { error = "No API key: set OKAY_AI_API_KEY (or ANTHROPIC_API_KEY), or save a key for this user in Settings."; return false; }
        EnsureEditorCommands();
    }
    if (!host || ed != &e) { host = std::make_unique<EditorHost>(e, "editor"); ed = &e; }
    // One agent per chat: a follow-up in the chat the agent already holds continues it (its exact history, or its Claude
    // Code session); any other chat gets a new agent that starts from the chat's saved messages.
    const bool sameBackend = agent && agent->onPlan() == plan;
    const bool reuse = sameBackend && !rebuild && agentChat == c.id;
    if (!reuse) {
        if (plan) agent = std::make_unique<okay::automation::Agent>(okay::automation::Commands(), *host, st, makeProcess ? makeProcess() : nullptr, &gate);
        else agent = std::make_unique<okay::automation::Agent>(okay::automation::Commands(), *host, st, makeTransport ? makeTransport() : nullptr, key);
    } else {
        okay::automation::AgentSettings& as = agent->settings();
        const auto backend = as.backend;
        as = st;
        as.backend = backend;
    }
    const bool hasEarlier = userIndex > 0;
    if (!reuse && hasEarlier) {
        if (plan) {
            // Retry / Edit: fork the session as it was before that message; a reopened chat: resume its session.
            if (m_forkNext) agent->SetResume(m_pendingResume, true);
            else agent->SetResume(c.claudeSession, false);
        } else {
            agent->SetHistory(c.TextHistory(userIndex));   // the chat's text turns up to here
        }
    }
    m_pendingResume.clear();
    m_forkNext = false;
    const bool ok = (!reuse && !hasEarlier) ? agent->Start(text) : agent->Continue(text);
    if (!ok) { error = agent->error(); return false; }
    agentChat = c.id;
    runningChat = c.id;
    // The question and an empty reply that fills in as Claude answers.
    const std::int64_t now = NowSeconds();
    ch::Message q;
    q.role = ch::Message::Role::User;
    q.text = text;
    q.time = now;
    q.revision = 1;
    if (plan) {
        c.sessionBefore.erase(std::remove_if(c.sessionBefore.begin(), c.sessionBefore.end(),
                                             [&](const std::pair<std::size_t, std::string>& b) { return b.first >= c.messages.size(); }),
                              c.sessionBefore.end());
        c.sessionBefore.emplace_back(c.messages.size(), hasEarlier ? c.claudeSession : std::string());
    }
    c.messages.push_back(std::move(q));
    ch::Message r;
    r.role = ch::Message::Role::Assistant;
    r.time = now;
    r.streaming = true;
    r.model = settings.model;
    r.onPlan = plan;
    r.revision = 1;
    c.messages.push_back(std::move(r));
    if (!c.titleSet && c.LastUserIndex() == 0) c.title = ch::TitleFrom(text);
    c.updated = now;
    syncedRevision = 0;
    syncedState = -1;
    okay::Log::Info("AI chat: message sent (", plan ? std::string("Claude Code, your Claude plan") : settings.model, ", ",
                    st.askFirst ? "asks before each change" : "auto", ").");
    return true;
}

void EditorAgent::SyncReply() {
    namespace ch = okay::automation::chat;
    using okay::automation::Agent;
    using okay::automation::AgentStep;
    if (!agent || runningChat.empty()) return;
    ch::Conversation* c = chats.Find(runningChat);
    if (!c || c->messages.empty() || c->messages.back().role != ch::Message::Role::Assistant) return;
    ch::Message& m = c->messages.back();
    const int state = (int)agent->state();
    if (agent->revision() == syncedRevision && state == syncedState) return;   // nothing new: no work this frame
    syncedRevision = agent->revision();
    syncedState = state;
    m.text = agent->replyText();
    m.steps.clear();
    for (const AgentStep& s : agent->steps()) {
        ch::StepView v;
        v.plain = s.plain;
        v.command = s.command;
        v.state = (int)s.state;
        if (s.state == AgentStep::State::Failed) v.detail = s.result.error.message;
        m.steps.push_back(std::move(v));
    }
    m.usage = agent->usage();
    if (m.usage.Total() == 0 && agent->tokensUsed() > 0) { m.usage.input = agent->inputTokens(); m.usage.output = agent->outputTokens(); }
    m.costUsd = agent->costUsd();
    m.undoSteps = agent->undoSteps();
    ++m.revision;
    if (agent->allowedAll()) c->allowAll = true;
    if (agent->Running()) return;
    // The reply ended: keep the session for the next message, note a failure or a stop, and save the chat.
    m.streaming = false;
    if (!agent->sessionId().empty()) c->claudeSession = agent->sessionId();
    if (agent->state() == Agent::State::Failed) {
        m.failed = true;
        if (m.text.empty()) m.text = agent->error();
        else {
            ch::Message n;
            n.role = ch::Message::Role::Notice;
            n.text = agent->error();
            n.time = NowSeconds();
            n.revision = 1;
            c->messages.push_back(std::move(n));
        }
    } else if (agent->state() == Agent::State::Stopped) {
        ch::Message n;
        n.role = ch::Message::Role::Notice;
        n.text = agent->error().empty() ? std::string("Stopped.") : agent->error();
        n.time = NowSeconds();
        n.revision = 1;
        c->messages.push_back(std::move(n));
    }
    c->updated = NowSeconds();
    if (settings.chat.saveHistory) {
        if (chats.folder() != chatFolder()) chats.SetFolder(chatFolder());
        chats.Save(*c);
    }
}

void AgentFrame(EditorState& ed) {
    EditorAgent& a = TheEditorAgent();
    if (!a.agent || a.ed != &ed) return;
    if (a.agent->Running()) a.agent->Tick();
    a.SyncReply();
}

void EnsureEditorCommands() {
    RegisterEditorCommands();
    if (MoreEditorCommands()) okay::automation::AddProvider("cli", MoreEditorCommands());   // the editor: the okay command line's
    okay::automation::InstallLogRing();
}

bool LinkPoll(EditorState& ed, bool on, const std::string& kind) {
    Link& l = TheLink();
    if (!on) {
        if (l.server.Running()) { l.server.Stop(); l.sessions.clear(); okay::Log::Info("Automation link off."); }
        return false;
    }
    if (!l.server.Running() || l.ed != &ed) {
        l.server.Stop();
        l.sessions.clear();
        EnsureEditorCommands();
        l.ed = &ed;
        l.host = std::make_unique<EditorHost>(ed, kind);
        l.server.onClose = [&l](int id) { l.sessions.erase(id); };
        std::string err;
        if (!l.server.Start(okay::automation::LinkInfoPath(), ed.projectDir(), &err)) {
            if (err != l.error) okay::Log::Warning("Automation link: ", err);
            l.error = err;
            return false;
        }
        l.error.clear();
        l.project = ed.projectDir();
        okay::Log::Info("Automation link on: 127.0.0.1 port ", l.server.Port(), ", details in ", l.server.InfoPath(), " (this user only).");
    }
    l.server.Poll([&l](int id, const std::string& line) {
        {   // the last command an agent ran, for the Connect to Claude panel's status line
            okay::json::Value msg;
            if (okay::json::Parse(line, msg) && msg.IsObject()) {
                const okay::json::Value* m = msg.Get("method");
                const okay::json::Value* p = msg.Get("params");
                if (m && m->IsString() && m->string == "tools/call" && p && p->Get("name") && p->Get("name")->IsString())
                    l.lastCommand = p->Get("name")->string;
            }
        }
        auto& s = l.sessions[id];
        if (!s) {
            okay::automation::McpOptions o;
            o.serverName = "okay-editor";
            s = std::make_unique<okay::automation::McpServer>(okay::automation::Commands(), *l.host, o);
            s->SetApprovalGate(&TheEditorAgent().gate);   // a Claude Code run of the AI agent asks before changes
        }
        return s->Handle(line);
    });
    // Long commands go on between frames: each session runs its jobs' slices (about 8 ms a frame in all) and sends what is
    // due (progress notifications, the answers of finished jobs). Nothing here waits.
    for (auto& kv : l.sessions) {
        if (!kv.second || !kv.second->Busy()) continue;
        for (const std::string& out : kv.second->Pump(8.0 / (double)l.sessions.size())) l.server.Send(kv.first, out);
    }
    // A job nobody waits for any more (its request was cancelled, or its client went away) still gets its slices, so it
    // sees the cancellation and finishes.
    if (l.host && l.host->jobs().Running() > 0) l.host->jobs().Pump(*l.host, 2.0);
    return true;
}

std::string LinkStatus() {
    Link& l = TheLink();
    if (!l.server.Running()) return l.error.empty() ? std::string() : "Automation link off: " + l.error;
    const int n = l.server.Clients();
    return "Automation link on (port " + std::to_string(l.server.Port()) + ", " + std::to_string(n) + (n == 1 ? " client)" : " clients)");
}

void LinkShutdown() {
    Link& l = TheLink();
    l.server.Stop();
    l.sessions.clear();
}

} // namespace oked::automation
