// AutomationModelInspect.cpp: reading a model back and judging it (model.info, check, repair, views, compare).
// Part of the modeling commands (model.*); the shared helpers are in AutomationModelKit.hpp. Our own code and names.
#include "AutomationModelKit.hpp"

namespace oked::automation {

// ---- The mesh-only halves ----

namespace modelcmd {

Result Check(const Mesh& mesh, const Value& params) {
    om::MeshCheckLimits limits;
    if (const Value* l = params.Get("limits")) {
        std::string why;
        if (!l->IsObject() || !OnlyKeys(*l, {"maxTriangles", "allowOpenEdges", "maxLooseParts", "maxDuplicateCorners", "highDetail", "thinDegrees", "spikeRatio"}, "'limits'", why))
            return Bad(why.empty() ? "'limits' is an object, such as {\"maxTriangles\": 5000}." : why);
        double n = 0;
        auto whole = [&](const char* key, int lowest, int& out) {
            const Value* v = l->Get(key);
            if (!v) return true;
            if (!FiniteNumber(v, n) || n != std::floor(n) || n < lowest) return false;
            out = HeldInt(n);
            return true;
        };
        if (!whole("maxTriangles", 1, limits.maxTriangles) || !whole("maxLooseParts", 0, limits.maxLooseParts) || !whole("maxDuplicateCorners", -1, limits.maxDuplicateCorners))
            return Bad("The limits are whole numbers (maxTriangles from 1, maxLooseParts from 0, maxDuplicateCorners from -1 for 'not judged').");
        if (const Value* v = l->Get("allowOpenEdges")) limits.allowOpenEdges = v->IsBool() && v->boolean;
        if (const Value* v = l->Get("highDetail")) limits.highDetail = v->IsBool() && v->boolean;
        if (const Value* v = l->Get("thinDegrees")) { if (!FiniteNumber(v, n) || n < 0 || n > 59) return Bad("'thinDegrees' is from 0 to 59."); limits.thinDegrees = (float)n; }
        if (const Value* v = l->Get("spikeRatio")) { if (!FiniteNumber(v, n) || n <= 0 || n > 100) return Bad("'spikeRatio' is above 0 and at most 100."); limits.spikeRatio = (float)n; }
    }
    const om::MeshCheckReport rep = om::CheckMesh(mesh, limits);
    return Result::Ok(Value::Obj().Set("ok", Value::Boolean(rep.ok)).Set("text", Value::Str(rep.Text()))
        .Set("vertices", Value::Num(rep.vertices)).Set("triangles", Value::Num(rep.triangles)).Set("faces", Value::Num(rep.faces))
        .Set("size", V3(rep.size)).Set("volume", R3(rep.volume)).Set("checks", ProblemsJson(rep, true)));
}

Value Info(const Mesh& mesh, const Vec3& scale) {
    const om::MeshSummary s = om::SummariseMesh(mesh, scale);
    Value v = MeshJson(mesh);   // vertices, triangles, openEdges, name: the older answer's fields stay
    v.Set("boundsMin", okay::automation::Vec3Json(s.boundsMin.x, s.boundsMin.y, s.boundsMin.z))
        .Set("boundsMax", okay::automation::Vec3Json(s.boundsMax.x, s.boundsMax.y, s.boundsMax.z))
        .Set("faceColors", Value::Boolean(s.hasFaceColours)).Set("text", Value::Str(s.Text()))
        .Set("faces", Value::Num(s.faces)).Set("threeSided", Value::Num(s.threeSided)).Set("fourSided", Value::Num(s.fourSided)).Set("manySided", Value::Num(s.manySided))
        .Set("size", V3(s.size)).Set("pivotFromCentre", V3(s.pivotFromCentre)).Set("pivotFromBottom", V3(s.pivotFromBottom))
        .Set("area", R3(s.area)).Set("volume", R3(s.volume))
        .Set("hasSlots", Value::Boolean(s.hasSlots)).Set("hasVertexColours", Value::Boolean(s.hasVertexColours)).Set("hasPictureWrap", Value::Boolean(s.hasPictureWrap));
    Value slots = Value::Arr();
    for (std::size_t i = 0; i < s.slots.size() && i < 32; ++i)
        slots.Push(Value::Obj().Set("slot", Value::Num(s.slots[i].slot)).Set("colour", Value::Str(Hex(s.slots[i].colour))).Set("faces", Value::Num(s.slots[i].faces)));
    v.Set("slots", std::move(slots));
    if (s.overBudget) v.Set("overBudget", Value::Boolean(true));
    return v;
}

Result Repair(Mesh& mesh, const Value& params) {
    om::MeshCheckLimits limits;
    if (const Value* v = params.Get("allowOpenEdges")) limits.allowOpenEdges = v->IsBool() && v->boolean;
    const Value* fill = params.Get("fillHoles");
    const bool fillHoles = !fill || !fill->IsBool() || fill->boolean;
    const Value* cross = params.Get("crossings");
    const bool crossings = !cross || !cross->IsBool() || cross->boolean;
    const om::MeshRepairReport rep = om::RepairMesh(mesh, fillHoles && !limits.allowOpenEdges, limits, crossings);
    Value done = Value::Arr(), left = Value::Arr();
    for (const std::string& s : rep.done) done.Push(Value::Str(s));
    for (const std::string& s : rep.left) left.Push(Value::Str(s));
    const bool changed = !rep.done.empty();
    return Result::Ok(Value::Obj().Set("changed", Value::Boolean(changed)).Set("okBefore", Value::Boolean(rep.before.ok)).Set("okAfter", Value::Boolean(rep.after.ok))
        .Set("done", std::move(done)).Set("left", std::move(left))
        .Set("problemsBefore", ProblemsJson(rep.before, false)).Set("problemsAfter", ProblemsJson(rep.after, false))
        .Set("mesh", MeshJson(mesh)));
}

namespace {

bool ReadSides(const Value& params, std::vector<om::ViewSide>& out, std::string& why) {
    const Value* s = params.Get("sides");
    if (!s) { out = {om::ViewSide::Front, om::ViewSide::Right, om::ViewSide::Top, om::ViewSide::Corner}; return true; }
    if (!s->IsArray() || s->array.empty() || s->array.size() > 7) { why = "'sides' is a list of 1 to 7 of front, back, right, left, top, bottom, corner."; return false; }
    for (const Value& v : s->array) {
        om::ViewSide side;
        if (!v.IsString() || !om::ViewSideFromName(v.string, side)) { why = "'sides' takes front, back, right, left, top, bottom or corner."; return false; }
        out.push_back(side);
    }
    return true;
}
} // namespace

Result Views(const Mesh& mesh, const Value& params, const Vec3& scale, std::vector<om::ModelView>* views) {
    std::vector<om::ViewSide> sides;
    std::string why;
    if (!ReadSides(params, sides, why)) return Bad(why);
    double cells = 32;
    if (const Value* v = params.Get("cells")) if (!FiniteNumber(v, cells) || cells < 8 || cells > 96 || cells != std::floor(cells)) return Bad("'cells' is a whole number from 8 to 96.");
    const Value* t = params.Get("text");
    const bool text = !t || !t->IsBool() || t->boolean;
    if (mesh.triangles.empty()) return Result::Fail(code::Failed, "The model has no triangles to look at.");
    Mesh scaled = mesh;
    if (!(scale.x == 1 && scale.y == 1 && scale.z == 1)) for (Vec3& p : scaled.vertices) p = Vec3{p.x * scale.x, p.y * scale.y, p.z * scale.z};
    Value list = Value::Arr();
    std::size_t chars = 0;
    for (om::ViewSide side : sides) {
        om::ModelView v = om::ViewModel(scaled, side, (int)cells);
        Value one = Value::Obj().Set("side", Value::Str(om::ViewSideName(side))).Set("width", Value::Num(v.width)).Set("height", Value::Num(v.height))
            .Set("across", R3(v.worldWidth)).Set("up", R3(v.worldHeight)).Set("cell", R3(v.cell)).Set("coverage", R3(v.Coverage()));
        if (text) {
            const std::string s = om::ViewText(v);
            if (chars + s.size() < kAnswerChars - 600) { one.Set("text", Value::Str(s)); chars += s.size(); }
            else one.Set("note", Value::Str("Picture text left out to keep the answer short: ask for fewer sides or fewer cells."));
        }
        list.Push(std::move(one));
        if (views) views->push_back(std::move(v));
    }
    return Result::Ok(Value::Obj().Set("views", std::move(list))
        .Set("key", Value::Str("Rows from top to bottom as seen from that side; ' ' is empty, '@' nearest to '.' farthest. front looks at the +z side, right at +x, top down from +y (front at the bottom), corner from front, right and above.")));
}

Result Compare(const Mesh& mesh, const Value& params, const Vec3& scale, const std::function<bool(const std::string&, okay::Image&, std::string&)>& loadImage) {
    Mesh m = mesh;
    if (!(scale.x == 1 && scale.y == 1 && scale.z == 1)) for (Vec3& p : m.vertices) p = Vec3{p.x * scale.x, p.y * scale.y, p.z * scale.z};
    if (m.triangles.empty()) return Result::Fail(code::Failed, "The model has no triangles to compare.");
    Value rows = Value::Arr();
    int passed = 0, failed = 0;
    auto row = [&](const std::string& what, Value wanted, Value measured, bool ok, const std::string& message) {
        rows.Push(Value::Obj().Set("what", Value::Str(what)).Set("wanted", std::move(wanted)).Set("measured", std::move(measured))
                      .Set("passed", Value::Boolean(ok)).Set("message", Value::Str(message)));
        (ok ? passed : failed) += 1;
    };
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    const Vec3 size = hi - lo;
    // Sizes: each given one within the tolerance (a share: 0.05 = 5%).
    if (const Value* s = params.Get("size")) {
        if (!s->IsObject()) return Bad("'size' is {width, height, depth, tolerance}: the sizes in units (any of them) and the share they may be off (default 0.05).");
        double tol = 0.05;
        if (const Value* tv = s->Get("tolerance")) if (!FiniteNumber(tv, tol) || tol < 0 || tol > 1) return Bad("'size.tolerance' is a share from 0 to 1 (0.05 = 5%).");
        const char* names[3] = {"width", "height", "depth"};
        for (int a = 0; a < 3; ++a) {
            const Value* v = s->Get(names[a]);
            if (!v) continue;
            double want = 0;
            if (!FiniteNumber(v, want) || want <= 0) return Bad(std::string("'size.") + names[a] + "' is a size in units above 0.");
            const double got = (&size.x)[a];
            const bool ok = std::fabs(got - want) <= want * tol + 1e-6;
            row(names[a], R3(want), R3(got), ok, ok ? std::string(names[a]) + " is right." : std::string(names[a]) + " is " + std::to_string(got) + ", wanted " + std::to_string(want) + ": use stretch or fit_to_size.");
        }
    }
    // Proportions: width / height and depth / height.
    if (const Value* p = params.Get("proportions")) {
        if (!p->IsObject()) return Bad("'proportions' is {widthToHeight, depthToHeight, tolerance}.");
        double tol = 0.08;
        if (const Value* tv = p->Get("tolerance")) if (!FiniteNumber(tv, tol) || tol < 0 || tol > 1) return Bad("'proportions.tolerance' is a share from 0 to 1.");
        const std::pair<const char*, double> ratios[2] = {{"widthToHeight", size.y > 0 ? size.x / size.y : 0}, {"depthToHeight", size.y > 0 ? size.z / size.y : 0}};
        for (const auto& rr : ratios) {
            const Value* v = p->Get(rr.first);
            if (!v) continue;
            double want = 0;
            if (!FiniteNumber(v, want) || want <= 0) return Bad(std::string("'proportions.") + rr.first + "' is a ratio above 0.");
            const bool ok = std::fabs(rr.second - want) <= want * tol;
            row(rr.first, R3(want), R3(rr.second), ok, ok ? "The proportion is right." : "The proportion is off: stretch the model along one direction.");
        }
    }
    if (const Value* b = params.Get("maxTriangles")) {
        double most = 0;
        if (!FiniteNumber(b, most) || most < 1) return Bad("'maxTriangles' is a whole number from 1.");
        const bool ok = m.TriangleCount() <= most;
        row("triangles", Value::Num(most), Value::Num(m.TriangleCount()), ok, ok ? "Inside the triangle budget." : "Over the triangle budget: use simplify.");
    }
    // Mirror symmetry left and right: the front outline against itself flipped.
    if (const Value* sy = params.Get("symmetric")) {
        if (!sy->IsBool()) return Bad("'symmetric' is true or false.");
        if (sy->boolean) {
            om::ModelView front = om::ViewModel(m, om::ViewSide::Front, 64);
            om::ModelView flipped = front;
            for (int y = 0; y < front.height; ++y)
                for (int x = 0; x < front.width; ++x) flipped.covered[(std::size_t)y * front.width + x] = front.covered[(std::size_t)y * front.width + (front.width - 1 - x)];
            const om::SilhouetteMatch sm = om::CompareSilhouettes(front, flipped, 64);
            const bool ok = sm.overlap >= 0.95f;
            row("symmetric", R3(0.95), R3(sm.overlap), ok, ok ? "Left and right match (seen from the front)." : "Left and right differ: use mirror, or sculpt with mirror on.");
        }
    }
    // Reference outlines: a picture file (see-through background, or a plain one) or rows of text.
    if (const Value* refs = params.Get("references")) {
        if (!refs->IsArray() || refs->array.size() > 7) return Bad("'references' is a list of up to 7 {side, image | rows, minOverlap}.");
        for (const Value& ref : refs->array) {
            if (!ref.IsObject()) return Bad("Each reference is {side, image | rows, minOverlap}.");
            om::ViewSide side;
            const Value* sv = ref.Get("side");
            if (!sv || !sv->IsString() || !om::ViewSideFromName(sv->string, side)) return Bad("A reference needs 'side': front, back, right, left, top, bottom or corner.");
            om::ModelView target;
            if (const Value* rowsV = ref.Get("rows")) {
                std::vector<std::string> lines;
                if (!rowsV->IsArray()) return Bad("'rows' is a list of text lines, '#' (any character but space and '.') where the object is.");
                for (const Value& l : rowsV->array) if (l.IsString()) lines.push_back(l.string);
                target = om::SilhouetteFromText(lines);
            } else if (const Value* img = ref.Get("image")) {
                if (!img->IsString()) return Bad("'image' is a picture file (PNG, JPG ...).");
                okay::Image picture;
                std::string err;
                if (!loadImage || !loadImage(img->string, picture, err)) return Result::Fail(code::NotFound, "The picture " + img->string + " could not be read" + (err.empty() ? "." : ": " + err));
                target = om::SilhouetteFromImage(picture);
            } else {
                return Bad("A reference needs 'image' (a picture file) or 'rows' (text lines).");
            }
            double minOverlap = 0.8;
            if (const Value* mo = ref.Get("minOverlap")) if (!FiniteNumber(mo, minOverlap) || minOverlap < 0 || minOverlap > 1) return Bad("'minOverlap' is a share from 0 to 1.");
            const om::ModelView view = om::ViewModel(m, side, 96);
            const om::SilhouetteMatch sm = om::CompareSilhouettes(view, target, 64);
            if (!sm.ok) { row(std::string("outline ") + om::ViewSideName(side), R3(minOverlap), R3(0), false, "The reference shows nothing (it is empty, or all one colour)."); continue; }
            const bool aspectOk = sm.aspectReference > 0 && std::fabs(sm.aspectModel / sm.aspectReference - 1.0f) <= 0.1f;
            const bool ok = sm.overlap >= minOverlap && aspectOk;
            std::string msg = ok ? "The outline matches the reference." : "";
            if (!ok) {
                msg = "Overlap " + std::to_string((int)std::lround(sm.overlap * 100)) + "% (wanted " + std::to_string((int)std::lround(minOverlap * 100)) + "%)";
                if (!aspectOk) msg += "; the model is " + std::to_string(sm.aspectModel).substr(0, 4) + " wide per unit high, the reference " + std::to_string(sm.aspectReference).substr(0, 4);
                msg += ". Look at model.views for this side to see where they differ.";
            }
            row(std::string("outline ") + om::ViewSideName(side), R3(minOverlap),
                Value::Obj().Set("overlap", R3(sm.overlap)).Set("aspectModel", R3(sm.aspectModel)).Set("aspectReference", R3(sm.aspectReference)), ok, msg);
        }
    }
    if (passed + failed == 0) return Bad("Nothing to compare: give size, proportions, maxTriangles, symmetric or references.");
    return Result::Ok(Value::Obj().Set("ok", Value::Boolean(failed == 0)).Set("passed", Value::Num(passed)).Set("failed", Value::Num(failed)).Set("constraints", std::move(rows)));
}

} // namespace modelcmd

// ---- The commands ----

void modelkit::AddModelInspectCommands(ModelCommandAdder& r) {
    r.Add(EditorCommand("model.info", "An object's model in short: counts, open edges, bounds and size, where its pivot sits, faces by kind, area and volume, slots and colours in use.", {kObject},
              "{vertices, triangles, openEdges, name, boundsMin, boundsMax, faceColors, text, faces, threeSided, fourSided, manySided, size, pivotFromCentre, pivotFromBottom, area, volume, hasSlots, hasVertexColours, hasPictureWrap, slots: [{slot, colour, faces}]}",
              0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  return Result::Ok(modelcmd::Info(mr->mesh));
              }, {code::NotFound}));

    r.Add(EditorCommand("model.check", "A health report for an object's model in plain words: damaged numbers, open edges, edges shared by more than two faces, faces with no area, inside-out parts, loose parts, doubled corners and the triangle budget, each with a count and sample triangles.",
              {kObject, Arg("limits", ParamType::Object, "What counts as a failure: {maxTriangles, allowOpenEdges (true for a model meant to be open, such as a flat plane), maxLooseParts (0 = any number), maxDuplicateCorners (-1 = not judged), highDetail (true for a sculpt: walked up to 4,000,000 triangles, and three more rows: self_intersections, thin_triangles, spikes), thinDegrees (default 1), spikeRatio (default 2)}.")},
              "{ok, text, vertices, triangles, faces, size, volume, checks: [{code, count, passed, message, sampleTriangles}]}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e);
                  if (!mr) return Fail(e);
                  return modelcmd::Check(mr->mesh, c.params());
              }, {code::NotFound, code::InvalidParams}));

    r.Add(EditorCommand("model.repair", "Fix an object's model in one step, as far as it safely can: join corners at one place, remove faces with no area and doubled faces, turn faces to point out, fill holes, and cut faces that pass through each other (parts pushed into each other) where they cross, removing the faces left inside. Corners are never moved. The answer says what was done and what is left, with the health check before and after.",
              {kObject, ArgDefault("fillHoles", ParamType::Boolean, "Close holes with new faces.", Value::Boolean(true)),
               ArgDefault("allowOpenEdges", ParamType::Boolean, "The model is meant to be open (a plane, a leaf card): holes are left alone.", Value::Boolean(false)),
               ArgDefault("crossings", ParamType::Boolean, "Cut faces that pass through each other and remove the faces left inside (parts keep their names).", Value::Boolean(true))},
              "{changed, okBefore, okAfter, done: [text], left: [text], problemsBefore, problemsAfter, mesh: {vertices, triangles, openEdges}, colliderRefitted}",
              flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  Result res = modelcmd::Repair(mr->mesh, c.params());
                  if (!res.ok) return res;
                  MeshChanged(mr, g);
                  res.data.Set("colliderRefitted", Value::Boolean(HasAutoFitCollider(g)));
                  return res;
              }, {code::NotFound, code::Refused}));

    r.Add(EditorCommand("model.views", "Look at an object's model from several sides without the scene: each side's outline as rows of text (near parts dark, far parts light), its size across and up, and how much of the view it fills. With 'folder', each side is also saved as a shaded PNG picture.",
              {kObject, Arg("sides", ParamType::Array, "Any of front, back, right, left, top, bottom, corner (default front, right, top, corner). front looks at the +z side."),
               ArgDefault("cells", ParamType::Integer, "Text columns across the longer side, 8 to 96.", Value::Num(32)),
               ArgDefault("text", ParamType::Boolean, "Include the outlines as text.", Value::Boolean(true)),
               Arg("folder", ParamType::String, "Save each side as <object>_<side>.png in this folder (inside the project when relative)."),
               ArgDefault("pixels", ParamType::Integer, "Picture size along the longer side when saving, 64 to 1024.", Value::Num(384)),
               ArgDefault("look", ParamType::Boolean, "Pictures as a game shows the model: smooth facings (sharp and creased edges stay sharp), the Mesh Renderer's normal map, ambient occlusion map and colour picture, three lights and smooth edges. false: flat faces and one light.", Value::Boolean(true))},
              "{views: [{side, width, height, across, up, cell, coverage, text}], key, files: [path], maps: {normal, ao, colour}}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  const Vec3 scale = g->transform ? g->transform->localScale : Vec3{1, 1, 1};
                  Result res = modelcmd::Views(mr->mesh, c.params(), scale);
                  if (!res.ok || !c.Has("folder")) return res;
                  namespace fs = std::filesystem;
                  const std::string folder = ProjectFile(ed, c.Str("folder"), true);
                  std::error_code ec;
                  fs::create_directories(fs::u8path(folder), ec);
                  const long long px = std::max(64LL, std::min(1024LL, c.Int("pixels", 384)));
                  std::vector<om::ViewSide> sides;
                  for (const Value& v : res.data.Get("views")->array) { om::ViewSide s; if (om::ViewSideFromName(v.Get("side")->string, s)) sides.push_back(s); }
                  Mesh scaled = mr->mesh;
                  for (Vec3& p : scaled.vertices) p = Vec3{p.x * scale.x, p.y * scale.y, p.z * scale.z};
                  if (!scaled.HasFaceColors() && !scaled.HasSlots() && !scaled.HasVertexColors()) scaled.triColors.assign((std::size_t)scaled.TriangleCount(), mr->color);
                  // The Mesh Renderer's pictures, read as a game would (a file that cannot be read is left out and named).
                  const bool look = c.Bool("look", true);
                  okay::Image normalMap, aoMap, colourMap;
                  Value unread = Value::Arr();
                  auto load = [&](const std::string& file, okay::Image& into) {
                      if (!look || file.empty()) return;
                      std::string why;
                      if (into.Load(file, &why)) return;
                      if (into.Load(ProjectFile(ed, file, false), &why)) return;
                      if (fs::exists(fs::u8path(file), ec) || fs::exists(fs::u8path(ProjectFile(ed, file, false)), ec)) unread.Push(Value::Str(file));
                  };
                  load(mr->normalMap, normalMap);
                  load(mr->aoMap, aoMap);
                  load(mr->texture, colourMap);
                  om::ViewLook viewLook = look ? om::ViewLook::Picture(normalMap.Valid() ? &normalMap : nullptr, aoMap.Valid() ? &aoMap : nullptr, colourMap.Valid() ? &colourMap : nullptr) : om::ViewLook();
                  if (look) viewLook.normalStrength = mr->normalStrength;
                  Value files = Value::Arr();
                  for (om::ViewSide s : sides) {
                      const om::ModelView v = look ? om::ViewModel(scaled, s, (int)px, viewLook) : om::ViewModel(scaled, s, (int)std::min(1024LL, px / 2));
                      const std::string path = (fs::u8path(folder) / (g->name + "_" + om::ViewSideName(s) + ".png")).generic_u8string();
                      if (!v.ToImage(look ? 1 : 2).SavePNG(path)) return Result::Fail(code::Failed, "The picture " + path + " could not be written.");
                      files.Push(Value::Str(path));
                  }
                  res.data.Set("files", std::move(files));
                  if (look) res.data.Set("maps", Value::Obj().Set("normal", Value::Boolean(normalMap.Valid())).Set("ao", Value::Boolean(aoMap.Valid())).Set("colour", Value::Boolean(colourMap.Valid())));
                  if (!unread.array.empty()) res.data.Set("unreadPictures", std::move(unread));
                  return res;
              }, {code::NotFound, code::InvalidParams, code::Failed}));

    r.Add(EditorCommand("model.compare", "Check an object's model against measurable goals: real sizes (width, height, depth in units), proportions, a triangle budget, left-right symmetry, and the outline seen from a side against a reference picture or text rows (overlap of the two outlines, each fitted to its own bounds, and their proportions). Each goal passes or fails with the measured number.",
              {kObject, Arg("size", ParamType::Object, "{width, height, depth, tolerance}: sizes in units (any of them) and the share they may be off (default 0.05)."),
               Arg("proportions", ParamType::Object, "{widthToHeight, depthToHeight, tolerance (default 0.08)}."),
               Arg("maxTriangles", ParamType::Integer, "The triangle budget."),
               Arg("symmetric", ParamType::Boolean, "true: left and right must match, seen from the front."),
               Arg("references", ParamType::Array, "Up to 7 {side, image: a picture file with a see-through or plain background, or rows: [\"  ##  \", ...], minOverlap (default 0.8)}.")},
              "{ok, passed, failed, constraints: [{what, wanted, measured, passed, message}]}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  const Vec3 scale = g->transform ? g->transform->localScale : Vec3{1, 1, 1};
                  auto load = [&ed](const std::string& file, okay::Image& img, std::string& why) { return img.Load(ProjectFile(ed, file), &why); };
                  return modelcmd::Compare(mr->mesh, c.params(), scale, load);
              }, {code::NotFound, code::InvalidParams, code::Failed}));
}

} // namespace oked::automation
