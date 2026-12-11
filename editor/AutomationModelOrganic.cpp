// AutomationModelOrganic.cpp: sculpt strokes and rigging (model.sculpt, model.rig).
// Part of the modeling commands (model.*); the shared helpers are in AutomationModelKit.hpp. Our own code and names.
#include "AutomationModelKit.hpp"

namespace oked::automation {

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

    r.Add(EditorCommand("model.rig", "Give an object's model a skeleton and skin weights so it can be animated: a chain of bones along its length (tails, ropes, plants), the 15-bone humanoid skeleton fitted to its size (stands on +y, faces +z), or your own bones. Each corner follows its nearest bones; the answer checks the weights (every corner moved, weights add up to 1, bones that move nothing).",
              {kObject, ArgChoice("skeleton", {"chain", "humanoid", "custom"}, "chain, humanoid, or custom with 'bones'.", "chain"),
               ArgDefault("count", ParamType::Integer, "chain: how many bones, 1 to 64.", Value::Num(4)),
               ArgChoice("axis", {"x", "y", "z"}, "chain: the direction it runs, low end to high end.", "y"),
               Arg("bones", ParamType::Array, "custom: [{name, parent (an earlier bone's number, or -1), head: [x,y,z], tail: [x,y,z]}] in the model's own units.")},
              "{bones: [{name, parent, vertices}], vertices, unweighted, badSums, maxInfluences, unusedBones, sound}", flag::Undoable, [](Call& c, EditorState& ed) {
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
                  if (!gd::RigObject(ed.scene(), g, joints, &why)) return Result::Fail(why.find("no model") != std::string::npos ? code::Failed : code::InvalidParams, why);
                  auto* sm = g->GetComponent<okay::SkinnedMesh>();
                  const gd::SkinReport rep = gd::CheckSkinWeights(sm->jointIdx, sm->jointWt, (int)joints.size());
                  Value bones = Value::Arr();
                  for (std::size_t i = 0; i < joints.size() && i < 64; ++i)
                      bones.Push(Value::Obj().Set("name", Value::Str(joints[i].name)).Set("parent", Value::Num(joints[i].parent)).Set("vertices", Value::Num(rep.perBone[i])));
                  return Result::Ok(Value::Obj().Set("bones", std::move(bones)).Set("vertices", Value::Num(rep.vertices)).Set("unweighted", Value::Num(rep.unweighted))
                      .Set("badSums", Value::Num(rep.badSums)).Set("maxInfluences", Value::Num(rep.maxInfluences)).Set("unusedBones", Value::Num(rep.unusedBones))
                      .Set("sound", Value::Boolean(rep.Sound())));
              }, {code::NotFound, code::InvalidParams, code::Failed}));
}

} // namespace oked::automation
