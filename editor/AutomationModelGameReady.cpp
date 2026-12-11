// AutomationModelGameReady.cpp: the game copy of a model (model.to_game_ready, lod, collision).
// Part of the modeling commands (model.*); the shared helpers are in AutomationModelKit.hpp. Our own code and names.
#include "AutomationModelKit.hpp"

namespace oked::automation {

// ---- The commands ----

void modelkit::AddModelGameReadyCommands(ModelCommandAdder& r) {
    r.Add(EditorCommand("model.to_game_ready", "Bring a high-detail model (a sculpt) down to a game-ready one, as a recipe of the existing commands: a copy where it stands (object.duplicate), rebuilt with fewer faces (model.apply quad_remesh, or simplify), given a picture wrap (unwrap, pack_uvs), the sculpt's detail baked into normal, height and ambient occlusion maps (model.bake from the original), levels of detail (model.lod) and a health check (model.check). The original is kept, switched off. Every step's answer is returned.",
              {kObject, ArgDefault("faces", ParamType::Integer, "About how many faces the game model gets (quad_remesh), 8 to 100000.", Value::Num(2000)),
               ArgChoice("method", {"quad_remesh", "simplify"}, "quad_remesh: an even surface of four-sided faces. simplify: fewer triangles by edge collapse (keeps the triangle layout and picture-wrap seams).", "quad_remesh"),
               Arg("name", ParamType::String, "The game model's name (default '<object> Game')."),
               ArgDefault("size", ParamType::Integer, "Texels along each side of the baked pictures, 16 to 2048.", Value::Num(512)),
               Arg("maps", ParamType::Array, "Maps to bake: any of normal, displacement, ao (default all three)."),
               ArgDefault("lods", ParamType::Boolean, "Also make levels of detail.", Value::Boolean(true)),
               ArgDefault("keepOriginalOn", ParamType::Boolean, "Leave the high-detail original switched on.", Value::Boolean(false))},
              "{object, triangles, steps: [{command, ok, answer}], check}", flag::Mutates, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* high = nullptr;
                  okay::MeshRenderer* hmr = MeshOf(c, ed, e, &high);
                  if (!hmr) return Fail(e);
                  const long long faces = c.Int("faces", 2000), size = c.Int("size", 512);
                  if (faces < 8 || faces > 100000) return Bad("'faces' is from 8 to 100000.");
                  if (size < 16 || size > 2048) return Bad("'size' is from 16 to 2048.");
                  const std::string method = c.Str("method", "quad_remesh");
                  Value steps = Value::Arr();
                  auto& table = okay::automation::Commands();
                  auto run = [&](const char* command, Value params, Result& out) {
                      out = table.Run(c.host(), command, params);
                      steps.Push(Value::Obj().Set("command", Value::Str(command)).Set("ok", Value::Boolean(out.ok))
                                     .Set("answer", out.ok ? out.data : Value::Str(out.error.message)));
                      return out.ok;
                  };
                  auto fail = [&](const char* what, const Result& why) {
                      return Result::Fail(code::Failed, std::string(what) + " failed: " + why.error.message, Value::Obj().Set("steps", steps));
                  };
                  Result r1;
                  if (!run("object.duplicate", Value::Obj().Set("object", Value::Str(high->Guid())), r1)) return fail("Copying the model", r1);
                  const std::string lowId = r1.data.Get("id") ? r1.data.Get("id")->string : std::string();
                  GameObject* low = okay::automation::FindObject(ed.scene(), lowId, e);
                  auto* lmr = low ? low->GetComponent<okay::MeshRenderer>() : nullptr;
                  if (!lmr) return Result::Fail(code::Failed, "The copy could not be found.", Value::Obj().Set("steps", steps));
                  if (low->transform && high->transform) {   // where the original stands, so the bake lines them up
                      low->transform->localPosition = high->transform->localPosition;
                      low->transform->localRotation = high->transform->localRotation;
                      low->transform->localScale = high->transform->localScale;
                  }
                  Result rn;
                  if (!run("object.rename", Value::Obj().Set("object", Value::Str(low->Guid())).Set("name", Value::Str(c.Str("name", high->name + " Game"))), rn)) return fail("Naming the copy", rn);
                  lmr->mesh.multires.reset();
                  lmr->mesh.sculptMask.clear();
                  Value opSteps = Value::Arr();
                  if (method == "simplify") opSteps.Push(Value::Obj().Set("op", Value::Str("simplify")).Set("args", Value::Obj().Set("triangles", Value::Num((double)faces * 2))));
                  else opSteps.Push(Value::Obj().Set("op", Value::Str("quad_remesh")).Set("args", Value::Obj().Set("faces", Value::Num((double)faces))));
                  opSteps.Push(Value::Obj().Set("op", Value::Str("unwrap")));
                  opSteps.Push(Value::Obj().Set("op", Value::Str("pack_uvs")));
                  Result r2;
                  if (!run("model.apply", Value::Obj().Set("object", Value::Str(low->Guid())).Set("steps", std::move(opSteps)).Set("check", Value::Boolean(false)), r2)) return fail("Rebuilding with fewer faces", r2);
                  // Smooth facings across the new faces (edges sharper than 60 degrees stay hard) before the bake, so the
                  // normal map holds only the sculpt's detail and the game model shades round where the sculpt is round.
                  if (!lmr->mesh.HasNormals()) { lmr->mesh.ComputeAutoSmoothNormals(60.0f); lmr->modifiedMesh.reset(); }
                  Value bake = Value::Obj().Set("object", Value::Str(low->Guid())).Set("from", Value::Str(high->Guid())).Set("size", Value::Num((double)size));
                  if (const Value* maps = c.Get("maps")) bake.Set("maps", *maps);
                  Result r3;
                  if (!run("model.bake", std::move(bake), r3)) return fail("Baking the detail", r3);
                  if (c.Bool("lods", true)) { Result r4; if (!run("model.lod", Value::Obj().Set("object", Value::Str(low->Guid())), r4)) return fail("Making levels of detail", r4); }
                  Result r5;
                  run("model.check", Value::Obj().Set("object", Value::Str(low->Guid())), r5);
                  if (!c.Bool("keepOriginalOn", false)) { Result off; run("object.set_active", Value::Obj().Set("object", Value::Str(high->Guid())).Set("active", Value::Boolean(false)), off); }
                  return Result::Ok(Value::Obj().Set("object", Value::Str(low->name)).Set("id", Value::Str(low->Guid())).Set("triangles", Value::Num(lmr->mesh.TriangleCount()))
                                        .Set("steps", std::move(steps)).Set("check", r5.ok ? r5.data : Value()));
              }, {code::NotFound, code::InvalidParams, code::Failed}));

    r.Add(EditorCommand("model.lod", "Give an object levels of detail: copies of its model with fewer triangles (each made from the full model by edge collapse that keeps the shape), switched by distance through an LOD Group. Each level is checked and its triangle count given.",
              {kObject, Arg("ratios", ParamType::Array, "The share of triangles each level keeps, best first, 2 to 6 numbers from 1 down (default [1, 0.5, 0.25, 0.1]).")},
              "{levels: [{level, ratio, triangles, distance, sound}], cullDistance}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  std::vector<float> ratios{1.0f, 0.5f, 0.25f, 0.1f};
                  if (const Value* rv = c.Get("ratios")) {
                      ratios.clear();
                      if (!rv->IsArray() || rv->array.size() < 2 || rv->array.size() > (std::size_t)okay::LODGroup::kMaxLevels) return Bad("'ratios' is a list of 2 to 6 shares, best first, such as [1, 0.5, 0.2].");
                      for (const Value& v : rv->array) {
                          double x = 0;
                          if (!FiniteNumber(&v, x) || x <= 0 || x > 1 || (!ratios.empty() && x > ratios.back())) return Bad("Each ratio is a share above 0 and at most 1, and each is at most the one before.");
                          ratios.push_back((float)x);
                      }
                  }
                  if (mr->mesh.TriangleCount() < 4) return Result::Fail(code::Failed, "The model is too small to make levels of (fewer than 4 triangles).");
                  auto* lod = g->GetComponent<okay::LODGroup>();
                  if (!lod) lod = g->AddComponent<okay::LODGroup>();
                  lod->Generate(mr->mesh, ratios);
                  const bool open = mr->mesh.Topology().boundaryEdges > 0;
                  om::MeshCheckLimits limits;
                  limits.allowOpenEdges = open;
                  Value levels = Value::Arr();
                  for (std::size_t i = 0; i < lod->levels.size(); ++i) {
                      const Mesh& m = i == 0 ? mr->mesh : lod->lodMeshes[i - 1];
                      const om::MeshCheckReport rep = om::CheckMesh(m, limits);
                      levels.Push(Value::Obj().Set("level", Value::Num((double)i)).Set("ratio", R3(lod->levels[i].ratio)).Set("triangles", Value::Num(m.TriangleCount()))
                                      .Set("distance", R3(lod->levels[i].distance)).Set("sound", Value::Boolean(rep.Find("open_edges")->passed && rep.Find("shared_edges")->passed && rep.Find("flipped_neighbours")->passed)));
                  }
                  return Result::Ok(Value::Obj().Set("levels", std::move(levels)).Set("cullDistance", R3(lod->cullDistance)));
              }, {code::NotFound, code::InvalidParams, code::Failed}));

    r.Add(EditorCommand("model.collision", "Give an object a collision shape made from its model: box, sphere, capsule, convex (a tight wrap around the model, for moving objects), mesh (the exact triangles, for things that do not move) or parts (one box per separate part, for tables and shelves). The answer says how much bigger than the model the shape is.",
              {kObject, ArgChoice("kind", {"box", "sphere", "capsule", "convex", "mesh", "parts"}, "The shape.", "convex"),
               ArgDefault("replace", ParamType::Boolean, "Remove the object's other 3D colliders first.", Value::Boolean(true)),
               ArgDefault("maxPoints", ParamType::Integer, "convex: the most corners the wrap keeps, 8 to 256.", Value::Num(64))},
              "{kind, colliders, modelVolume, shapeVolume, fit (shape volume / model volume, 1 is exact), points, parts}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  const Mesh& m = mr->mesh;
                  if (m.TriangleCount() == 0) return Result::Fail(code::Failed, "The model has no triangles.");
                  const std::string kind = c.Str("kind", "convex");
                  const long long maxPoints = c.Int("maxPoints", 64);
                  if (maxPoints < 8 || maxPoints > 256) return Bad("'maxPoints' is a whole number from 8 to 256.");
                  if (c.Bool("replace", true)) {
                      std::vector<okay::Collider3D*> old = g->GetComponents<okay::Collider3D>();
                      for (okay::Collider3D* col : old) g->RemoveComponent(col);
                  }
                  Vec3 lo, hi;
                  m.Bounds(lo, hi);
                  const Vec3 size = hi - lo, mid = (lo + hi) * 0.5f;
                  const double modelVolume = std::fabs((double)om::MeasureMesh(m).volume);
                  double shapeVolume = 0;
                  Value out = Value::Obj().Set("kind", Value::Str(kind));
                  if (kind == "box") {
                      auto* b = g->AddComponent<okay::BoxCollider3D>();
                      b->autoFit = true;
                      b->size = size; b->offset = mid;
                      shapeVolume = (double)size.x * size.y * size.z;
                  } else if (kind == "sphere") {
                      auto* s = g->AddComponent<okay::SphereCollider3D>();
                      float rad = 0;
                      for (const Vec3& p : m.vertices) rad = std::max(rad, (p - mid).Magnitude());
                      s->radius = rad; s->offset = mid;
                      shapeVolume = 4.0 / 3.0 * 3.14159265358979 * rad * rad * rad;
                  } else if (kind == "capsule") {
                      auto* cap = g->AddComponent<okay::CapsuleCollider3D>();
                      int axis = size.y >= size.x && size.y >= size.z ? 1 : (size.x >= size.z ? 0 : 2);
                      float rad = 0;
                      for (const Vec3& p : m.vertices) { Vec3 d = p - mid; (&d.x)[axis] = 0; rad = std::max(rad, d.Magnitude()); }
                      cap->axis = axis; cap->radius = rad; cap->offset = mid;
                      cap->height = std::max((&size.x)[axis], 2.0f * rad);
                      shapeVolume = 3.14159265358979 * rad * rad * (cap->height - 2.0f * rad) + 4.0 / 3.0 * 3.14159265358979 * rad * rad * rad;
                  } else if (kind == "convex") {
                      auto* h = g->AddComponent<okay::ConvexHullCollider3D>();
                      if (!h->SetFromMesh(m, (int)maxPoints)) { g->RemoveComponent(h); return Result::Fail(code::Failed, "The model is flat, so no convex shape can be wrapped around it. Use mesh or box."); }
                      const Mesh hull = Mesh::ConvexHull(h->Points());
                      shapeVolume = std::fabs((double)om::MeasureMesh(hull).volume);
                      out.Set("points", Value::Num(h->PointCount()));
                  } else if (kind == "mesh") {
                      g->AddComponent<okay::MeshCollider3D>();
                      shapeVolume = modelVolume;
                  } else {   // parts: one box around each separate part
                      auto* comp = g->AddComponent<okay::CompoundCollider3D>();
                      const std::vector<std::vector<int>> parts = om::LooseParts(m);
                      for (const std::vector<int>& part : parts) {
                          Vec3 a{1e30f, 1e30f, 1e30f}, b{-1e30f, -1e30f, -1e30f};
                          for (int t : part) for (int k = 0; k < 3; ++k) {
                              const Vec3 p = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]];
                              a = Vec3{std::min(a.x, p.x), std::min(a.y, p.y), std::min(a.z, p.z)};
                              b = Vec3{std::max(b.x, p.x), std::max(b.y, p.y), std::max(b.z, p.z)};
                          }
                          const Vec3 s = b - a;
                          comp->AddBox((a + b) * 0.5f, Vec3{std::max(s.x, 1e-3f), std::max(s.y, 1e-3f), std::max(s.z, 1e-3f)});
                          shapeVolume += (double)s.x * s.y * s.z;
                      }
                      out.Set("parts", Value::Num((double)parts.size()));
                  }
                  out.Set("colliders", Value::Num((double)g->GetComponents<okay::Collider3D>().size())).Set("modelVolume", R3(modelVolume)).Set("shapeVolume", R3(shapeVolume))
                      .Set("fit", R3(modelVolume > 1e-12 ? shapeVolume / modelVolume : 0.0));
                  return Result::Ok(std::move(out));
              }, {code::NotFound, code::InvalidParams, code::Failed}));
}

} // namespace oked::automation
