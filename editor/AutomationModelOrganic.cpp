// AutomationModelOrganic.cpp: sculpt strokes, rigging and bodies (model.sculpt, model.rig, model.rig.test,
// model.character.make, model.target.make, model.target.mix, model.character.dress).
// Part of the modeling commands (model.*); the shared helpers are in AutomationModelKit.hpp. Our own code and names.
#include "AutomationModelKit.hpp"
#include "okay/Components/BlendShapes.hpp"
#include "okay/Modeling/Morph.hpp"
#include "okay/Modeling/PositionKey.hpp"
#include <chrono>
#include <map>
#include <unordered_map>

namespace oked::automation {

namespace {

namespace mo = okay::modeling::morph;

// {name: number} from an argument, every value a real number.
bool ReadNumberMap(const Value* v, const char* what, std::map<std::string, float>& out, std::string& why) {
    if (!v) return true;
    if (!v->IsObject()) { why = std::string("'") + what + "' is {name: number}."; return false; }
    for (const auto& kv : v->object) {
        double x = 0;
        if (!FiniteNumber(&kv.second, x)) { why = std::string("'") + what + "." + kv.first + "' is a number."; return false; }
        out[kv.first] = (float)x;
    }
    return true;
}

Value WeightsJson(const std::map<std::string, float>& w) {
    Value o = Value::Obj();
    for (const auto& kv : w) o.Set(kv.first, R3(kv.second));
    return o;
}

// The colour of each body part for the made characters (skin, fur, feathers, scales), as face colours.
void ColourParts(Mesh& m, const okay::Color& skin, const std::map<std::string, okay::Color>& special) {
    if (!m.HasParts()) return;
    m.triColors.assign((std::size_t)m.TriangleCount(), skin);
    for (int t = 0; t < m.TriangleCount(); ++t) {
        const std::string part = m.PartNameOf(t);
        for (const auto& kv : special) if (part.rfind(kv.first, 0) == 0) m.triColors[(std::size_t)t] = kv.second;
    }
}

} // namespace

// ---- The commands ----

void modelkit::AddModelOrganicCommands(ModelCommandAdder& r) {
    r.Add(EditorCommand("model.sculpt", "A sculpt stroke along a path on an object's model (as many points as you like; dabs every 'spacing' radii between them): brushes draw, clay, crease, smooth, flatten, pinch, grab, inflate, layer and mask, a falloff curve, strength, a mirror plane, the mask, and dynamic detail (edges split and joined under the brush). Fast on models of millions of triangles; the answer gives the time. model.apply op multires keeps detail levels; op sculpt_mask sets the mask.",
              {kObject, Arg("path", ParamType::Array, "The stroke: points [x, y, z] in the model's own units, at least one.", true),
               ArgChoice("brush", {"grab", "inflate", "smooth", "flatten", "pinch", "draw", "clay", "crease", "layer", "mask"}, "The brush (model.ops op sculpt says what each does).", "draw"),
               ArgDefault("radius", ParamType::Number, "How far the brush reaches, in units.", Value::Num(0.1)),
               ArgDefault("strength", ParamType::Number, "Per dab: units for grab, inflate, draw, clay, crease, layer; a share 0 to 1 for smooth, flatten, pinch; mask: how much to hold (minus frees).", Value::Num(0.01)),
               Arg("direction", ParamType::Array, "grab: the push direction [x, y, z] (default up)."),
               ArgChoice("falloff", {"smooth", "linear", "sharp", "root", "sphere", "constant"}, "How the brush fades to its edge.", "smooth"),
               ArgDefault("spacing", ParamType::Number, "Distance between dabs as a share of the radius, 0.01 to 4.", Value::Num(0.25)),
               ArgChoice("mirror", {"none", "x", "y", "z"}, "Also stroke the mirror image across x = 0 (or y = 0, z = 0).", "none"),
               ArgDefault("detail", ParamType::Number, "Above 0: dynamic detail, the longest edge left under the brush in units (the picture wrap is not kept). 0 = off.", Value::Num(0)),
               ArgDefault("useMask", ParamType::Boolean, "Masked corners are held.", Value::Boolean(true)),
               ArgChoice("snap", {"off", "nearest", "along_x", "along_y", "along_z", "toward_axis"}, "Put every path point on the surface first: nearest corner, straight along x, y or z (the hit nearest the point), or along the line to the up axis (rings round a trunk).", "off")},
              "{message, dabs, moved, split, collapsed, trianglesBefore, trianglesAfter, setupSeconds, dabSeconds, seconds}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  om::SculptStrokeOptions o;
                  std::vector<Vec3> path;
                  const Value* pv = c.Get("path");
                  if (!pv || !pv->IsArray() || pv->array.empty() || pv->array.size() > 100000) return Bad("'path' is a list of 1 to 100000 points, each [x, y, z].");
                  for (const Value& p : pv->array) { Vec3 v; if (!ReadVec3(&p, v)) return Bad("Each point of 'path' is [x, y, z]."); path.push_back(v); }
                  o.brush = (om::SculptBrushKind)std::max(0, om::SculptBrushFromWord(c.Str("brush", "draw")));
                  o.falloff = (om::SculptFalloff)std::max(0, om::SculptFalloffFromWord(c.Str("falloff", "smooth")));
                  o.radius = (float)c.Num("radius", 0.1); o.strength = (float)c.Num("strength", 0.01);
                  o.spacing = (float)c.Num("spacing", 0.25); o.detail = (float)c.Num("detail", 0);
                  o.useMask = c.Bool("useMask", true);
                  o.snap = (om::SculptSnap)std::max(0, om::SculptSnapFromWord(c.Str("snap", "off")));
                  if (c.Has("direction") && !ReadVec3(c.Get("direction"), o.dir)) return Bad("'direction' is [x, y, z].");
                  const std::string mirror = c.Str("mirror", "none");
                  o.symmetryAxis = mirror == "x" ? 0 : mirror == "y" ? 1 : mirror == "z" ? 2 : -1;
                  if (!(o.radius > 0) || !std::isfinite(o.radius + o.strength + o.spacing + o.detail)) return Bad("'radius' must be above 0 and the numbers real.");
                  if (o.spacing < 0.01f || o.spacing > 4.0f) return Bad("'spacing' is from 0.01 to 4.");
                  if (o.detail < 0) return Bad("'detail' is 0 (off) or a length above 0.");
                  const om::SculptStrokeReport rep = om::SculptStroke(mr->mesh, path, o);
                  if (!rep.ok) return Result::Fail(code::Failed, rep.message);
                  MeshChanged(mr, g);
                  return Result::Ok(Value::Obj().Set("message", Value::Str(rep.message)).Set("dabs", Value::Num(rep.dabs)).Set("moved", Value::Num(rep.moved))
                                        .Set("split", Value::Num(rep.split)).Set("collapsed", Value::Num(rep.collapsed))
                                        .Set("trianglesBefore", Value::Num(rep.trianglesBefore)).Set("trianglesAfter", Value::Num(rep.trianglesAfter))
                                        .Set("setupSeconds", R3(rep.setupSeconds)).Set("dabSeconds", R3(rep.dabSeconds)).Set("seconds", R3(rep.totalSeconds)));
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.rig", "Give an object's model a skeleton and skin weights so it can be animated: a chain of bones along its length (tails, ropes, plants), the 15-bone humanoid skeleton fitted to its size (stands on +y, faces +z), a quadruped, bird or fish skeleton placed from the shape (feet found near the ground, legs traced up, the spine, neck, head and tail traced along slices), a machine's parts (wheels turn on their axles, doors and lids on an edge, each part moves whole), or your own bones. Weights by heat (the default: spread over the surface from the bones each corner can see, so close parts such as the thighs do not pull on each other) or by distance to the nearest bones; the answer checks the weights (every corner moved, weights add up to 1, bones that move nothing). model.rig.test bends each joint to check the shape holds.",
              {kObject, ArgChoice("skeleton", {"chain", "humanoid", "quadruped", "bird", "fish", "parts", "custom"}, "chain, humanoid, quadruped, bird, fish (placed from the shape), parts (a machine's moving parts), or custom with 'bones'.", "chain"),
               ArgChoice("weights", {"heat", "distance", "parts"}, "heat: spread over the surface from the bones each corner sees (Baran and Popovic 2007); distance: the three nearest bones; parts: each corner follows its part's bone (the default for skeleton parts).", "heat"),
               ArgDefault("count", ParamType::Integer, "chain: how many bones, 1 to 64.", Value::Num(4)),
               ArgChoice("axis", {"x", "y", "z"}, "chain: the direction it runs, low end to high end.", "y"),
               Arg("bones", ParamType::Array, "custom: [{name, parent (an earlier bone's number, or -1), head: [x,y,z], tail: [x,y,z]}] in the model's own units.")},
              "{bones: [{name, parent, vertices}], weights, vertices, unweighted, badSums, maxInfluences, unusedBones, sound, seconds}", flag::Undoable, [](Call& c, EditorState& ed) {
                  const auto started = std::chrono::steady_clock::now();
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  std::vector<gd::RigJoint> joints;
                  const std::string kind = c.Str("skeleton", "chain");
                  if (kind == "chain") {
                      const long long n = c.Int("count", 4);
                      if (n < 1 || n > 64) return Bad("'count' is a whole number from 1 to 64.");
                      const std::string ax = c.Str("axis", "y");
                      joints = gd::ChainSkeleton(mr->mesh, (int)n, ax == "x" ? 0 : (ax == "z" ? 2 : 1));
                  } else if (kind == "humanoid") {
                      if (!gd::HumanoidSkeletonFor(mr->mesh, joints)) return Result::Fail(code::Failed, "The model has no size in one direction, so a humanoid skeleton cannot be fitted.");
                  } else if (kind == "quadruped" || kind == "bird" || kind == "fish") {
                      std::string why;
                      if (!gd::BodyPlanSkeletonFor(mr->mesh, kind, joints, &why)) return Result::Fail(code::Failed, why);
                  } else if (kind == "parts") {
                      std::string why;
                      if (!gd::PartsSkeletonFor(mr->mesh, joints, &why)) return Result::Fail(code::Failed, why);
                  } else {
                      const Value* bv = c.Get("bones");
                      if (!bv || !bv->IsArray() || bv->array.empty()) return Bad("A custom skeleton needs 'bones': [{name, parent, head, tail}].");
                      for (const Value& b : bv->array) {
                          gd::RigJoint j;
                          double parent = -1;
                          if (!b.IsObject() || !b.Get("name") || !b.Get("name")->IsString()) return Bad("Each bone is {name, parent, head, tail}.");
                          j.name = b.Get("name")->string;
                          if (const Value* pv = b.Get("parent")) if (!FiniteNumber(pv, parent) || parent != std::floor(parent)) return Bad("A bone's 'parent' is a whole number (-1 for none).");
                          j.parent = HeldInt(parent);
                          if (!ReadVec3(b.Get("head"), j.pos) || !ReadVec3(b.Get("tail"), j.tail)) return Bad("Bone '" + j.name + "' needs 'head' and 'tail' as [x, y, z].");
                          joints.push_back(j);
                      }
                  }
                  std::string why;
                  const std::string weights = c.Has("weights") ? c.Str("weights", "heat") : (kind == "parts" ? "parts" : "heat");
                  const gd::SkinWeighting how = weights == "distance" ? gd::SkinWeighting::Distance : weights == "parts" ? gd::SkinWeighting::Parts : gd::SkinWeighting::Heat;
                  if (!gd::RigObject(ed.scene(), g, joints, how, &why)) return Result::Fail(why.find("no model") != std::string::npos ? code::Failed : code::InvalidParams, why);
                  auto* sm = g->GetComponent<okay::SkinnedMesh>();
                  const gd::SkinReport rep = gd::CheckSkinWeights(sm->jointIdx, sm->jointWt, (int)joints.size());
                  Value bones = Value::Arr();
                  for (std::size_t i = 0; i < joints.size() && i < 64; ++i)
                      bones.Push(Value::Obj().Set("name", Value::Str(joints[i].name)).Set("parent", Value::Num(joints[i].parent)).Set("vertices", Value::Num(rep.perBone[i])));
                  return Result::Ok(Value::Obj().Set("bones", std::move(bones)).Set("weights", Value::Str(weights)).Set("vertices", Value::Num(rep.vertices)).Set("unweighted", Value::Num(rep.unweighted))
                      .Set("badSums", Value::Num(rep.badSums)).Set("maxInfluences", Value::Num(rep.maxInfluences)).Set("unusedBones", Value::Num(rep.unusedBones))
                      .Set("sound", Value::Boolean(rep.Sound())).Set("seconds", R3(std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count())));
              }, {code::NotFound, code::InvalidParams, code::Failed}));

    r.Add(EditorCommand("model.rig.test", "The deformation test of a rigged object: bend each joint (every bone with a parent bone) by 'degrees' one way and then the other about the bone's own x axis, deform the skin as the game would, and measure the faces that follow that bone, its children or its parent: how much of their volume is kept and how many faces newly pass through another face. A joint passes when one direction keeps the volume within 'maxVolumeChange' and adds no crossing face. The pose is put back; nothing is changed.",
              {kObject, ArgDefault("degrees", ParamType::Number, "How far each joint is bent, 1 to 180.", Value::Num(90)),
               ArgDefault("maxVolumeChange", ParamType::Number, "The most volume change a joint may have, as a share (0.1 = 10%).", Value::Num(0.1)),
               Arg("bones", ParamType::Array, "Only these bones (names); default every joint.")},
              "{passed, tested, joints: [{bone, faces, volumeChange, newCrossings, otherWay: {volumeChange, newCrossings}, passed}], worstVolumeChange, newCrossings, message, seconds}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  const double deg = c.Num("degrees", 90), maxV = c.Num("maxVolumeChange", 0.1);
                  if (!(deg >= 1 && deg <= 180)) return Bad("'degrees' is from 1 to 180.");
                  if (!(maxV >= 0 && maxV <= 1)) return Bad("'maxVolumeChange' is a share from 0 to 1.");
                  std::vector<std::string> only;
                  if (const Value* bv = c.Get("bones")) {
                      if (!bv->IsArray()) return Bad("'bones' is a list of bone names.");
                      for (const Value& b : bv->array) { if (!b.IsString()) return Bad("'bones' is a list of bone names."); only.push_back(b.string); }
                  }
                  const gd::RigTestReport rep = gd::TestRig(g, (float)deg, (float)maxV, only);
                  if (!rep.ok) return Result::Fail(code::Failed, rep.message);
                  Value joints = Value::Arr();
                  for (const gd::JointBend& j : rep.joints) {
                      const int o = 1 - j.better;
                      joints.Push(Value::Obj().Set("bone", Value::Str(j.bone)).Set("faces", Value::Num(j.regionTriangles))
                          .Set("volumeChange", R3(j.volumeChange[j.better])).Set("newCrossings", Value::Num(j.newCrossings[j.better]))
                          .Set("otherWay", Value::Obj().Set("volumeChange", R3(j.volumeChange[o])).Set("newCrossings", Value::Num(j.newCrossings[o])))
                          .Set("passed", Value::Boolean(j.passed)));
                  }
                  return Result::Ok(Value::Obj().Set("passed", Value::Boolean(rep.Passed())).Set("tested", Value::Num(rep.tested)).Set("joints", std::move(joints))
                      .Set("worstVolumeChange", R3(rep.worstVolumeChange)).Set("newCrossings", Value::Num(rep.newCrossings))
                      .Set("message", Value::Str(rep.message)).Set("seconds", R3(rep.seconds)));
              }, {code::NotFound, code::InvalidParams, code::Failed}));

    r.Add(EditorCommand("model.character.make", "Make a body from a body plan and sliders as one closed model of four-sided faces with clean loops (around the joints, the eyes and the mouth): a human (sliders height in metres, age in years, weight, muscle, legLength, armLength, headSize, shoulders), a quadruped (size, legLength, neckLength, headLength, tailLength, tailUp, tailHang, bodyLength, weight), a bird or a fish; or a preset (human: average, child, heavy, elderly, athlete, tall; quadruped: dog, cat, horse, cow; bird: eagle, sparrow, heron; fish: trout, bream) with sliders laid over it. The sliders mix our own shape targets into the base (model.target.mix changes them later), the model gets the plan's skeleton with heat weights and the skin blending (linear or dual quaternion) that keeps more joints in model.rig.test (rig: false leaves it unrigged), and its faces carry part names (torso, arm_l, leg_r, head, tail ...). Answers the target weights, the size and the joints.",
              {ArgChoice("body", {"human", "quadruped", "bird", "fish"}, "The body plan.", "human"),
               Arg("preset", ParamType::String, "A preset of the plan (see above)."),
               Arg("sliders", ParamType::Object, "{slider: number}: each within its range (model.character.make with no sliders answers the ranges in 'sliders')."),
               ArgDefault("rig", ParamType::Boolean, "Give it the plan's skeleton and heat weights.", Value::Boolean(true)),
               ArgChoice("detail", {"full", "low"}, "full (about 15,000 triangles for a person), or low: one round of smoothing fewer, about a quarter (a crowd, a phone, a dressed character within its budget).", "full"),
               Arg("color", ParamType::Any, "The skin, fur or scale colour: \"#rrggbb\" or [r, g, b] (default per plan)."),
               Arg("name", ParamType::String, "The new object's name."), Arg("parent", ParamType::String, "An object to put it under."),
               Arg("position", ParamType::Array, "[x, y, z] in its parent's space (default: on clear ground).")},
              "{object, body, preset, weights, size: [x, y, z], faces, quadShare, joints, rig: {skinning, jointsKeepShape, joints, message}, sliders: [{id, min, max, default, about}]}", flag::Undoable, [](Call& c, EditorState& ed) {
                  mo::BodyPlan plan;
                  if (!mo::BodyPlanFromWord(c.Str("body", "human"), plan)) return Bad("'body' is human, quadruped, bird or fish.");
                  std::map<std::string, float> sliders;
                  std::string why;
                  const std::string preset = c.Str("preset", "");
                  if (!preset.empty()) {
                      const mo::Preset* p = nullptr;
                      for (const mo::Preset& k : mo::PresetsOf(plan)) if (k.id == preset) p = &k;
                      if (!p) {
                          std::string list;
                          for (const mo::Preset& k : mo::PresetsOf(plan)) list += (list.empty() ? "" : ", ") + k.id;
                          return Bad("A " + std::string(mo::BodyPlanWord(plan)) + " has no preset '" + preset + "' (" + list + ").");
                      }
                      sliders = p->sliders;
                  }
                  if (!ReadNumberMap(c.Get("sliders"), "sliders", sliders, why)) return Bad(why);
                  mo::Character ch;
                  const bool low = c.Str("detail", "full") == "low";
                  if (!mo::MakeCharacter(plan, sliders, ch, &why, low)) return Bad(why);
                  Mesh mesh = ch.mesh.ToMesh();
                  mesh.name = "";
                  okay::Color skin{0.86f, 0.68f, 0.56f, 1};
                  std::map<std::string, okay::Color> special;
                  if (plan == mo::BodyPlan::Human) special = {{"face", {0.8f, 0.6f, 0.5f, 1}}};
                  if (plan == mo::BodyPlan::Quadruped) { skin = {0.55f, 0.4f, 0.26f, 1}; special = {{"front_paw", {0.3f, 0.22f, 0.15f, 1}}, {"back_paw", {0.3f, 0.22f, 0.15f, 1}}}; }
                  if (plan == mo::BodyPlan::Bird) { skin = {0.45f, 0.35f, 0.25f, 1}; special = {{"beak", {0.85f, 0.7f, 0.2f, 1}}, {"foot", {0.85f, 0.7f, 0.2f, 1}}, {"leg", {0.85f, 0.7f, 0.2f, 1}}, {"wing", {0.35f, 0.26f, 0.18f, 1}}}; }
                  if (plan == mo::BodyPlan::Fish) { skin = {0.54f, 0.6f, 0.36f, 1}; special = {{"fin", {0.43f, 0.5f, 0.27f, 1}}, {"tail", {0.43f, 0.5f, 0.27f, 1}}}; }
                  if (const Value* cv = c.Get("color")) if (!okay::automation::ReadColor(*cv, skin)) return Bad("'color' is \"#rrggbb\" or [r, g, b].");
                  ColourParts(mesh, skin, special);
                  mesh.ComputeSmoothNormals();   // keeps the corners in order (the targets are per corner)
                  GameObject* g = nullptr;
                  const char* fallback = plan == mo::BodyPlan::Human ? "Character" : plan == mo::BodyPlan::Quadruped ? "Animal" : plan == mo::BodyPlan::Bird ? "Bird" : "Fish";
                  Result made = PlaceMadeObject(c, ed, mesh, fallback, &g);
                  if (!made.ok) return made;
                  auto* mr = g->GetComponent<okay::MeshRenderer>();
                  // The targets stay on the object (offsets scaled as the body was), so model.target.mix can change them.
                  const mo::BodyBase& base = mo::BaseOf(plan, low);
                  auto* bs = g->AddComponent<okay::BlendShapes>();
                  bs->base = mr->mesh;
                  for (std::size_t v = 0; v < bs->base.vertices.size(); ++v) {
                      Vec3 off{0, 0, 0};
                      for (const auto& kv : ch.weights) if (const mo::ShapeTarget* t = base.Find(kv.first)) if (v < t->offsets.size()) off = off + t->offsets[v] * (kv.second * ch.scale);
                      bs->base.vertices[v] = bs->base.vertices[v] - off;
                  }
                  for (const mo::ShapeTarget& t : base.targets) {
                      std::vector<Vec3> d(t.offsets.size());
                      for (std::size_t v = 0; v < d.size(); ++v) d[v] = t.offsets[v] * ch.scale;
                      auto it = ch.weights.find(t.name);
                      bs->AddShape(t.name, d, {}, it == ch.weights.end() ? 0.0f : it->second);
                  }
                  // The model as the blend shapes mix it (base plus each weighted target, in their order), so a later
                  // model.target.mix that changes one target leaves every corner no target of its moves bit for bit.
                  bs->Apply(true);
                  Value rigged;
                  if (c.Bool("rig", true)) {
                      if (!gd::RigObject(ed.scene(), g, ch.joints, gd::SkinWeighting::Heat, &why)) return Result::Fail(code::Failed, why);
                      // Linear or dual-quaternion blending, whichever keeps more joints in the deformation test.
                      bool dq = false;
                      const gd::RigTestReport rep = gd::ChooseSkinMethod(g, &dq);
                      g->GetComponent<okay::SkinnedMesh>()->Skin();
                      rigged = Value::Obj().Set("skinning", Value::Str(dq ? "dual_quaternion" : "linear")).Set("jointsKeepShape", Value::Num(rep.passed))
                                   .Set("joints", Value::Num(rep.tested)).Set("message", Value::Str(rep.message));
                  }
                  const okay::modeling::PolyMesh& pm = ch.mesh;
                  const float quads = pm.faces.empty() ? 0.0f : (float)pm.CountFaces(4) / (float)pm.faces.size();
                  Vec3 lo, hi;
                  mr->mesh.Bounds(lo, hi);
                  Value info = Value::Arr();
                  for (const mo::SliderInfo& si : mo::SlidersOf(plan))
                      info.Push(Value::Obj().Set("id", Value::Str(si.id)).Set("min", R3(si.min)).Set("max", R3(si.max)).Set("default", R3(si.def)).Set("about", Value::Str(si.about)));
                  return Result::Ok(Value::Obj().Set("object", Value::Str(g->Guid())).Set("name", Value::Str(g->name)).Set("body", Value::Str(mo::BodyPlanWord(plan)))
                      .Set("preset", Value::Str(preset)).Set("weights", WeightsJson(ch.weights)).Set("size", V3(hi - lo)).Set("faces", Value::Num((double)pm.faces.size()))
                      .Set("quadShare", R3(quads)).Set("joints", Value::Num((double)ch.joints.size())).Set("rig", std::move(rigged)).Set("sliders", std::move(info)));
              }, {code::InvalidParams, code::Failed, code::NotFound}));

    r.Add(EditorCommand("model.target.mix", "Set how much of each shape target is mixed into an object's model (a body from model.character.make, or targets added with model.target.make): {target: weight}, 0 = none, 1 = all of it (below 0 or above 1 goes past it). Targets not named keep their weight. A rigged model's skin is bound again to the new shape (the bones stay where they are). Answers every target's weight.",
              {kObject, Arg("weights", ParamType::Object, "{target: weight}.", true)},
              "{weights, moved}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  auto* bs = g->GetComponent<okay::BlendShapes>();
                  if (!bs || bs->shapes.empty()) return Result::Fail(code::Failed, g->name + " has no shape targets (make it with model.character.make, or add one with model.target.make).");
                  std::map<std::string, float> w;
                  std::string why;
                  if (!ReadNumberMap(c.Get("weights"), "weights", w, why)) return Bad(why);
                  for (const auto& kv : w) {
                      if (bs->Find(kv.first) < 0) {
                          std::string list;
                          for (const auto& sh : bs->shapes) list += (list.empty() ? "" : ", ") + sh.name;
                          return Bad(g->name + " has no target '" + kv.first + "' (" + list + ").");
                      }
                      if (!(kv.second >= -2.0f && kv.second <= 3.0f)) return Bad("A weight is from -2 to 3.");
                  }
                  const std::vector<Vec3> before = mr->mesh.vertices;
                  auto* sm = g->GetComponent<okay::SkinnedMesh>();
                  const std::vector<Vec3> bindBefore = sm ? sm->bind.vertices : std::vector<Vec3>{};
                  for (const auto& kv : w) bs->SetWeight(kv.first, kv.second);
                  bs->Apply(true);
                  // A skinned model whose drawn mesh was changed since it was bound (a picture wrap splits or renumbers
                  // corners): its corners follow the bind corners at the same place, so its wrap and faces are kept.
                  const bool split = sm && (mr->mesh.vertices.size() != sm->bind.vertices.size() || mr->mesh.triangles != sm->bind.triangles);
                  if (split) {
                      std::unordered_map<okay::modeling::PositionKey, Vec3, okay::modeling::PositionKeyHash> moveOf;
                      for (std::size_t v = 0; v < bindBefore.size() && v < sm->bind.vertices.size(); ++v)
                          moveOf.emplace(okay::modeling::KeyOfPosition(bindBefore[v], 1e4), sm->bind.vertices[v] - bindBefore[v]);
                      for (Vec3& p : mr->mesh.vertices) { auto it = moveOf.find(okay::modeling::KeyOfPosition(p, 1e4)); if (it != moveOf.end()) p = p + it->second; }
                  }
                  if (sm) {
                      // Bind again: weights by heat on the new shape, the bones as they are.
                      std::vector<gd::RigJoint> joints;
                      for (std::size_t j = 0; j < sm->joints.size(); ++j) {
                          gd::RigJoint rj;
                          rj.name = j < sm->jointNames.size() ? sm->jointNames[j] : "bone";
                          rj.pos = g->transform->InverseTransformPoint(sm->joints[j]->Position());
                          Vec3 tail = rj.pos + Vec3{0, 0.05f, 0};
                          for (std::size_t k = 0; k < sm->joints.size(); ++k) if (sm->joints[k]->Parent() == sm->joints[j]) { tail = g->transform->InverseTransformPoint(sm->joints[k]->Position()); break; }
                          rj.tail = tail;
                          for (std::size_t k = 0; k < sm->joints.size(); ++k) if (sm->joints[j]->Parent() == sm->joints[k]) rj.parent = (int)k;
                          joints.push_back(rj);
                      }
                      if (!gd::HeatSkinWeights(sm->bind, joints, sm->jointIdx, sm->jointWt)) gd::SkinVertices(sm->bind.vertices, joints, sm->jointIdx, sm->jointWt);
                      sm->BindChanged();
                      if (!split) sm->Skin();
                  }
                  MeshChanged(mr, g);
                  int moved = 0;
                  for (std::size_t v = 0; v < before.size() && v < mr->mesh.vertices.size(); ++v) if ((before[v] - mr->mesh.vertices[v]).SqrMagnitude() > 1e-12f) ++moved;
                  std::map<std::string, float> all;
                  for (const auto& sh : bs->shapes) all[sh.name] = sh.weight;
                  return Result::Ok(Value::Obj().Set("weights", WeightsJson(all)).Set("moved", Value::Num(moved)));
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.target.make", "Add a shape target to an object: the difference between its model and another object's model with the same corners (a copy you sculpted or moved), kept as a named target that model.target.mix mixes in by a weight. The object's model itself does not change (the new target starts at weight 0).",
              {kObject, Arg("name", ParamType::String, "The target's name.", true), Arg("from", ParamType::String, "The object whose model is the target shape (the same number of corners).", true)},
              "{target, moved, targets}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  const std::string name = c.Str("name");
                  if (name.empty()) return Bad("'name' is the target's name.");
                  Error oe;
                  GameObject* og = okay::automation::FindObject(ed.scene(), c.Str("from"), oe);
                  auto* omr = og ? og->GetComponent<okay::MeshRenderer>() : nullptr;
                  if (!omr) return Result::Fail(code::NotFound, og ? og->name + " has no model." : oe.message);
                  auto* bs = g->GetComponent<okay::BlendShapes>();
                  const Mesh& base = bs && !bs->base.vertices.empty() ? bs->base : (g->GetComponent<okay::SkinnedMesh>() ? g->GetComponent<okay::SkinnedMesh>()->bind : mr->mesh);
                  if (omr->mesh.vertices.size() != base.vertices.size())
                      return Bad(og->name + " has " + std::to_string(omr->mesh.vertices.size()) + " corners and " + g->name + " has " + std::to_string(base.vertices.size()) + ": a target needs the same corners.");
                  std::vector<Vec3> d(base.vertices.size());
                  int moved = 0;
                  for (std::size_t v = 0; v < d.size(); ++v) { d[v] = omr->mesh.vertices[v] - base.vertices[v]; if (d[v].SqrMagnitude() > 1e-12f) ++moved; }
                  if (!bs) { bs = g->AddComponent<okay::BlendShapes>(); bs->base = base; }
                  const int existing = bs->Find(name);
                  if (existing >= 0) bs->shapes.erase(bs->shapes.begin() + existing);
                  bs->AddShape(name, d);
                  Value names = Value::Arr();
                  for (const auto& sh : bs->shapes) names.Push(Value::Str(sh.name));
                  return Result::Ok(Value::Obj().Set("target", Value::Str(name)).Set("moved", Value::Num(moved)).Set("targets", std::move(names)));
              }, {code::NotFound, code::InvalidParams, code::Refused}));

    r.Add(EditorCommand("model.character.dress", "Fit a garment to a body made by model.character.make: the faces of the parts it covers, stood off the skin by 'ease', given a thickness, and every open edge finished with a hem, as a closed shell under the body object; on a rigged body it takes the skin weights of the body corners under it, so it follows the same skeleton. Garments: shirt, longsleeve, jacket, trousers, shorts, boots, hat.",
              {kObject, ArgChoice("garment", {"shirt", "longsleeve", "jacket", "trousers", "shorts", "boots", "hat"}, "What to make.", "shirt"),
               ArgDefault("ease", ParamType::Number, "How far it stands off the skin, in units (0.002 to 0.2).", Value::Num(0.012)),
               ArgDefault("thickness", ParamType::Number, "The cloth's thickness in units (0.001 to 0.05).", Value::Num(0.004)),
               Arg("color", ParamType::Any, "The cloth's colour: \"#rrggbb\" or [r, g, b]."), Arg("name", ParamType::String, "The garment object's name.")},
              "{object, garment, faces, rigged, size: [x, y, z]}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* body = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &body);
                  if (!mr) return Fail(e);
                  auto* sm = body->GetComponent<okay::SkinnedMesh>();
                  const Mesh& src = sm ? sm->bind : mr->mesh;
                  if (!src.HasParts()) return Result::Fail(code::Failed, body->name + " has no body parts on its faces (make it with model.character.make).");
                  mo::ClothingOptions opt;
                  opt.ease = (float)c.Num("ease", 0.012);
                  opt.thickness = (float)c.Num("thickness", 0.004);
                  if (!(opt.ease >= 0.002f && opt.ease <= 0.2f)) return Bad("'ease' is from 0.002 to 0.2.");
                  if (!(opt.thickness >= 0.001f && opt.thickness <= 0.05f)) return Bad("'thickness' is from 0.001 to 0.05.");
                  okay::modeling::PolyFromMeshOptions po;
                  po.weld = false;
                  const okay::modeling::PolyMesh pm = okay::modeling::PolyMesh::FromMesh(src, po);
                  okay::modeling::PolyMesh cloth;
                  std::vector<int> from;
                  std::string why;
                  const std::string garment = c.Str("garment", "shirt");
                  if (!mo::FitClothing(pm, garment, opt, cloth, &from, &why)) return Result::Fail(code::Failed, why);
                  okay::Color col{0.25f, 0.4f, 0.62f, 1};
                  if (garment == "trousers" || garment == "shorts") col = {0.18f, 0.22f, 0.32f, 1};
                  if (garment == "boots") col = {0.28f, 0.18f, 0.1f, 1};
                  if (garment == "jacket") col = {0.36f, 0.3f, 0.2f, 1};
                  if (garment == "hat") col = {0.6f, 0.15f, 0.15f, 1};
                  if (const Value* cv = c.Get("color")) if (!okay::automation::ReadColor(*cv, col)) return Bad("'color' is \"#rrggbb\" or [r, g, b].");
                  Mesh mesh = cloth.ToMesh();
                  mesh.name = "";
                  mesh.ComputeSmoothNormals();   // keeps the corners in order (the targets are per corner)
                  GameObject* g = ed.scene().CreateGameObject(c.Str("name", body->name + " " + garment));
                  g->transform->SetParent(body->transform, false);
                  auto* gmr = g->AddComponent<okay::MeshRenderer>();
                  gmr->mesh = mesh;
                  gmr->color = col;
                  bool rigged = false;
                  if (sm && pm.verts.size() == sm->jointIdx.size()) {
                      // The same bones; each garment corner takes the weights of the body corner it was made from.
                      auto* gs = g->AddComponent<okay::SkinnedMesh>();
                      gs->bind = gmr->mesh;
                      gs->joints = sm->joints;
                      gs->jointNames = sm->jointNames;
                      gs->method = sm->method;
                      gs->inverseBind = sm->inverseBind;   // the garment sits in the body's own space (no offset)
                      gs->jointIdx.resize(gs->bind.vertices.size());
                      gs->jointWt.resize(gs->bind.vertices.size());
                      for (std::size_t v = 0; v < gs->bind.vertices.size(); ++v) {
                          const int b = v < from.size() ? from[v] : 0;
                          gs->jointIdx[v] = sm->jointIdx[(std::size_t)b];
                          gs->jointWt[v] = sm->jointWt[(std::size_t)b];
                      }
                      rigged = true;
                  }
                  ed.Select(g);
                  Vec3 lo, hi;
                  gmr->mesh.Bounds(lo, hi);
                  return Result::Ok(Value::Obj().Set("object", Value::Str(g->Guid())).Set("name", Value::Str(g->name)).Set("garment", Value::Str(garment))
                      .Set("faces", Value::Num((double)cloth.faces.size())).Set("rigged", Value::Boolean(rigged)).Set("size", V3(hi - lo)));
              }, {code::NotFound, code::InvalidParams, code::Failed}));
}

} // namespace oked::automation
