// The modeling commands (model.*): how an agent, a script through automation, or a person at `okay automation` models
// on purpose. Every command is a thin wrapper; the work is the engine's and runs with no Claude involved:
//   model.ops / model.apply          the table of operations and its one runner (okay/Modeling/ModelOps.hpp), with the
//                                    Modeling window's Easy ids and amounts (ModelingEasyOps.hpp) for the older ids
//   model.faces / pick               reading a model's faces back (okay/Modeling/MeshDescribe.hpp)
//   model.shape                      Mesh::Box / Cylinder / Sphere / Cone / Prism / Stairs / Lathe / Extrude, CurvePipe
//   model.template.*                 Guided creation (okay/Modeling/Guided.hpp): templates, designs, seeded variation
//   model.save / model.parts         Model Files (.okaymesh; okay/Modeling/MeshAsset.hpp, MeshLibrary.hpp)
//   model.guide                      the conventions in a few lines
// The mesh-only half of each command is in namespace modelcmd (declared in AutomationEditor.hpp), so it is tested on
// a bare Mesh; the command finds the object, calls it, then does what the editor's own buttons do afterwards (drop
// the cached drawn mesh, refit an auto-fitted collider).
// Answers are kept under the AI agent's cut-off (8,000 characters): lists are pages, and a page stops early when it
// would be too long.
//
// The other areas are in their own files (AutomationModelKit.hpp lists them); this file keeps the core.
// Written on those APIs; the only logic here is reading JSON and writing JSON. Our own code and names.
#include "AutomationModelKit.hpp"

namespace oked::automation {

// ---- The helpers the mesh command files share (AutomationEditor.hpp) ---------------------------------------------------

okay::MeshRenderer* MeshOf(Call& c, EditorState& ed, Error& e, GameObject** out) {
    GameObject* g = okay::automation::FindObject(ed.scene(), c.Str("object"), e);
    if (!g) return nullptr;
    if (out) *out = g;
    auto* mr = g->GetComponent<okay::MeshRenderer>();
    if (!mr) e = {code::NotFound, g->name + " has no Mesh Renderer.", {}};
    return mr;
}

Value MeshJson(const Mesh& m) {
    const auto topo = m.Topology();
    return Value::Obj().Set("vertices", Value::Num((double)m.vertices.size())).Set("triangles", Value::Num(m.TriangleCount()))
        .Set("openEdges", Value::Num((double)topo.boundaryEdges)).Set("name", Value::Str(m.name));
}
std::vector<int> IntList(Call& c, const char* name) {
    std::vector<int> v;
    if (const Value* a = c.Get(name)) for (const Value& x : a->array) if (x.IsNumber()) v.push_back(HeldInt(x.number));
    return v;
}

// ---- The mesh-only halves ----------------------------------------------------------------------------------------------

namespace modelcmd {

Result Ops(const Value& params) {
    const Value* one = params.Get("op");
    if (one && one->IsString() && !one->string.empty()) {
        const om::ModelOpDef* d = om::FindModelOp(one->string);
        if (!d) return Result::Fail(code::NotFound, "There is no operation '" + one->string + "' (model.ops with no 'op' lists them).");
        Value settings = Value::Arr();
        for (const om::ModelOpParam& p : d->params) {
            Value s = Value::Obj().Set("id", Value::Str(p.id)).Set("label", Value::Str(p.label)).Set("unit", Value::Str(om::ModelOpUnitWord(p.unit)));
            if (p.choices.empty()) s.Set("min", Value::Num(p.min)).Set("max", Value::Num(p.max)).Set("default", Value::Num(p.def));
            else {
                Value words = Value::Arr();
                for (const char* w : p.choices) words.Push(Value::Str(w));
                const std::size_t def = (std::size_t)(p.def < 0 ? 0 : p.def);
                s.Set("choices", std::move(words)).Set("default", Value::Str(def < p.choices.size() ? p.choices[def] : ""));
            }
            if (p.sizeShare > 0) s.Set("goodStart", Value::Str("about " + okay::json::Write(R3(p.sizeShare)) + " of the model's longest side"));
            s.Set("about", Value::Str(p.tip));
            settings.Push(std::move(s));
        }
        Value older = Value::Arr();
        for (const char* a : d->aliases) older.Push(Value::Str(a));
        Value row = Value::Obj().Set("id", Value::Str(d->id)).Set("label", Value::Str(d->name)).Set("about", Value::Str(d->tip))
            .Set("needs", Value::Str(om::ModelOpNeedsWord(d->needs))).Set("alsoUses", Value::Str(om::ModelOpNeedsWord(d->alsoUses)))
            .Set("needsOther", Value::Boolean(d->needsOther)).Set("dropsSurfaceData", Value::Boolean(d->dropsSurfaceData))
            .Set("keepsFaceNumbers", Value::Boolean(d->keepsFaceNumbers)).Set("settings", std::move(settings)).Set("sameAs", std::move(older));
        return Result::Ok(Value::Obj().Set("op", std::move(row)));
    }
    // The short list: one line a row. `row` is kept for callers of the older answer (an operation is its own row).
    Value ops = Value::Arr();
    for (const om::ModelOpDef& d : om::ModelOps()) {
        std::string settings;
        for (const om::ModelOpParam& p : d.params) settings += (settings.empty() ? "" : ", ") + std::string(p.id);
        Value row = Value::Obj().Set("id", Value::Str(d.id)).Set("label", Value::Str(d.name)).Set("needs", Value::Str(om::ModelOpNeedsWord(d.needs)))
            .Set("settings", Value::Str(settings)).Set("row", Value::Str(d.id));
        if (d.dropsSurfaceData) row.Set("dropsSurfaceData", Value::Boolean(true));
        if (!d.aliases.empty()) {
            std::string same;
            for (const char* a : d.aliases) same += (same.empty() ? "" : ", ") + std::string(a);
            row.Set("sameAs", Value::Str(same));
        }
        ops.Push(std::move(row));
    }
    return Result::Ok(Value::Obj().Set("ops", std::move(ops))
        .Set("note", Value::Str("Ask again with 'op' for one operation's settings (unit, lowest, highest, default). 'sameAs' lists older ids that run "
                                "the same operation; squash, smooth, mirror, cut.half, hollow, round.it and round.corners are older ids that run it with "
                                "the Modeling window's Easy amounts unless you give the setting. dropsSurfaceData: picture wrap, slots and colours are lost.")));
}

Result Apply(Mesh& mesh, const Value& params, const OtherModel& otherModel) {
    // What to run: "steps" (a list), or one operation written at the top.
    std::vector<StepIn> steps;
    std::string why;
    const Value* list = params.Get("steps");
    if (list && !list->IsNull()) {
        if (params.Get("op")) return Bad("Give one operation in 'op' or a list in 'steps', not both.");
        if (!list->IsArray() || list->array.empty() || list->array.size() > 64) return Bad("'steps' is a list of 1 to 64 steps, each {op, args, faces or pick ...}.");
        for (std::size_t i = 0; i < list->array.size(); ++i) {
            const Value& s = list->array[i];
            const std::string where = "Step " + std::to_string(i + 1);
            StepIn in;
            if (!s.IsObject()) return Bad(where + " must be an object such as {\"op\": \"push_out\", \"args\": {\"distance\": 1}}.");
            if (!OnlyKeys(s, kStepKeys, where.c_str(), why) || !ReadStep(s, in, why)) return Bad(where + ": " + why);
            steps.push_back(std::move(in));
        }
    } else {
        StepIn in;
        if (!ReadStep(params, in, why)) return Bad(why);
        steps.push_back(std::move(in));
    }
    const bool many = list && !list->IsNull();

    Mesh before;
    try { before = mesh; } catch (...) { return Result::Fail(code::Failed, "The model is too big to change safely."); }
    auto refuse = [&](std::size_t i, const char* errorCode, const std::string& message) {
        mesh = std::move(before);   // all or nothing
        std::string m = message;
        if (many) m = "Step " + std::to_string(i + 1) + " of " + std::to_string(steps.size()) + " (" + steps[i].op + ") was refused, so none of the steps were kept. " + m;
        return Result::Fail(errorCode, m, Value::Obj().Set("step", Value::Num((double)i + 1)).Set("op", Value::Str(steps[i].op)));
    };
    Value done = Value::Arr();
    bool changed = false;
    std::string message;
    std::vector<int> lastNew;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        StepIn& s = steps[i];
        if (s.hasRule) {   // the rule reads the model as the steps before left it
            std::string err;
            s.picked.faces = om::PickFaces(mesh, s.rule, nullptr, &err);
            if (!err.empty()) return refuse(i, code::InvalidParams, err);
            if (s.picked.faces.empty()) return refuse(i, code::Failed, "The pick rule matched no face of the model.");
        }
        if (!s.other.empty()) {
            const Mesh* second = otherModel ? otherModel(s.other, why) : nullptr;
            if (!second) return refuse(i, code::NotFound, why.empty() ? "The second model '" + s.other + "' was not found." : why);
            s.args.With(*second);
        }
        const om::ModelOpResult r = om::RunModelOp(mesh, s.row, s.args, s.picked);
        if (!r.ok) return refuse(i, code::Failed, r.message);
        changed = changed || r.changed;
        message = r.message;
        lastNew = r.newFaces;
        if (many) {
            Value row = Value::Obj().Set("op", Value::Str(s.op)).Set("changed", Value::Boolean(r.changed)).Set("message", Value::Str(r.message));
            if (!r.newFaces.empty()) row.Set("newTriangles", IntsJson(r.newFaces, 16)).Set("newTriangleCount", Value::Num((double)r.newFaces.size()));
            done.Push(std::move(row));
        }
    }
    Value out = Value::Obj().Set("op", Value::Str(many ? "steps" : steps[0].op)).Set("changed", Value::Boolean(changed)).Set("message", Value::Str(message));
    if (many) out.Set("steps", std::move(done));
    else if (!lastNew.empty()) out.Set("newTriangles", IntsJson(lastNew, 32)).Set("newTriangleCount", Value::Num((double)lastNew.size()));
    out.Set("summary", Value::Str(om::SummariseMesh(mesh).Text()));
    const Value* check = params.Get("check");
    if (!check || !check->IsBool() || check->boolean) {
        const om::MeshCheckReport rep = om::CheckMesh(mesh);
        out.Set("problems", ProblemsJson(rep, false));
        out.Set("mesh", Value::Obj().Set("vertices", Value::Num(rep.vertices)).Set("triangles", Value::Num(rep.triangles)).Set("openEdges", Value::Num(rep.openEdges)));
    } else {
        out.Set("mesh", Value::Obj().Set("vertices", Value::Num((double)mesh.vertices.size())).Set("triangles", Value::Num(mesh.TriangleCount())));
    }
    return Result::Ok(std::move(out));
}

Result Faces(const Mesh& mesh, const Value& params, const Vec3& scale) {
    double first = 0, max = 50;
    if (const Value* v = params.Get("first")) if (!FiniteNumber(v, first) || first < 0 || first != std::floor(first)) return Bad("'first' is a whole number, 0 or more.");
    if (const Value* v = params.Get("max")) if (!FiniteNumber(v, max) || max < 1 || max != std::floor(max)) return Bad("'max' is a whole number, 1 or more.");
    first = std::min(first, (double)Mesh::kMaxTriangles);   // (no mesh that is walked has more faces; a huge number is simply past the end)
    const om::FaceList list = om::DescribeFaces(mesh, HeldInt(first), HeldInt(std::min(max, (double)om::kMaxFaceRows)), scale);
    if (list.overBudget) return Result::Fail(code::Refused, "The model has more triangles than the budget (" + std::to_string(Mesh::kMaxTriangles) + "), so its faces are not listed.");
    Value rows = Value::Arr();
    std::size_t used = 200;   // the fields around the rows
    int given = 0;
    for (const om::FaceInfo& f : list.faces) {
        Value row = Value::Obj().Set("face", Value::Num(f.face)).Set("triangles", IntsJson(f.triangles, 6)).Set("corners", Value::Num(f.corners))
            .Set("centre", V3(f.centre)).Set("facing", V3(f.normal)).Set("area", R3(f.area));
        if ((int)f.triangles.size() > 6) row.Set("triangleCount", Value::Num((double)f.triangles.size()));
        if (f.slot != 0) row.Set("slot", Value::Num(f.slot));
        if (f.hasColour) row.Set("colour", Value::Str(Hex(f.colour)));
        const std::size_t size = okay::json::Write(row).size() + 1;
        if (given > 0 && used + size > kAnswerChars) break;   // a page stops early instead of being cut in the middle
        used += size;
        rows.Push(std::move(row));
        ++given;
    }
    const int next = list.first + given;
    Value out = Value::Obj().Set("totalFaces", Value::Num(list.totalFaces)).Set("first", Value::Num(list.first)).Set("count", Value::Num(given));
    if (next < list.totalFaces) out.Set("next", Value::Num(next));   // ask again with first = next
    out.Set("faces", std::move(rows));
    return Result::Ok(std::move(out));
}

Result Pick(const Mesh& mesh, const Value& params) {
    om::FaceRule rule;
    std::string why;
    const Value* r = params.Get("rule");
    if (!r) return Bad("Give a 'rule', such as {\"side\": \"+y\"} for the faces that face up.");
    if (!ReadRule(*r, rule, why)) return Bad(why);
    std::vector<int> faces;
    const std::vector<int> tris = om::PickFaces(mesh, rule, &faces, &why);
    if (!why.empty()) return Bad(why);
    const std::size_t kMost = 800;   // about 5,000 characters of numbers
    Value out = Value::Obj().Set("faceCount", Value::Num((double)faces.size())).Set("triangleCount", Value::Num((double)tris.size()))
        .Set("triangles", IntsJson(tris, kMost));
    if (tris.size() > kMost) out.Set("truncated", Value::Boolean(true))
        .Set("note", Value::Str("Only the first " + std::to_string(kMost) + " triangle numbers are listed. model.apply takes the same rule in 'pick' and uses every face it matches."));
    return Result::Ok(std::move(out));
}

Result Shape(const Value& params, Mesh& out, const CurveLookup& curves) {
    const Value* k = params.Get("kind");
    const std::string kind = k && k->IsString() ? k->string : std::string("box");
    ShapeReader in{params, {}};
    Mesh m;
    if (kind == "box") {
        const float w = in.Size("width", 1), h = in.Size("height", 1), d = in.Size("depth", 1);
        if (in.why.empty()) m = Mesh::Box(w, h, d);
    } else if (kind == "cylinder") {
        const float r = in.Size("radius", 0.5), h = in.Size("height", 1);
        const int sides = in.Count("sides", 12, 3, 128);
        if (in.why.empty()) m = Mesh::Cylinder(r, h, sides);
    } else if (kind == "sphere") {
        const float r = in.Size("radius", 0.5);
        const int rings = in.Count("rings", 8, 2, 64), sides = in.Count("sides", 12, 3, 128);
        if (in.why.empty()) m = Mesh::Sphere(r, rings, sides);
    } else if (kind == "cone") {
        const float r = in.Size("radius", 0.5), h = in.Size("height", 1);
        const int sides = in.Count("sides", 16, 3, 128);
        if (in.why.empty()) m = Mesh::Cone(r, h, sides);
    } else if (kind == "prism") {
        const float r = in.Size("radius", 0.5), h = in.Size("height", 1);
        const int sides = in.Count("sides", 6, 3, 128);
        if (in.why.empty()) m = Mesh::Prism(sides, r, h);
    } else if (kind == "stairs") {
        const float w = in.Size("width", 1), h = in.Size("height", 1), d = in.Size("depth", 1);
        const int steps = in.Count("steps", 5, 1, 200);
        if (in.why.empty()) m = Mesh::Stairs(steps, w, h, d);
    } else if (kind == "lathe") {
        std::vector<std::vector<double>> pts;
        const int sides = in.Count("sides", 16, 3, 128);
        if (in.Points(2, 2, pts) && in.why.empty()) {
            std::vector<okay::Vec2> profile;
            for (const auto& p : pts) {
                if (p[0] < 0) return Bad("A lathe point is [distance from the middle, height]; the distance cannot be below 0.");
                profile.push_back(okay::Vec2{(float)p[0], (float)p[1]});
            }
            m = Mesh::Lathe(profile, sides);
        }
    } else if (kind == "outline") {
        std::vector<std::vector<double>> pts;
        const float depth = in.Size("depth", 1);
        if (in.Points(2, 3, pts) && in.why.empty()) {
            // Mesh::Extrude wants the corners counter-clockwise and the outline without dents: turn a clockwise one
            // round, refuse one with a dent (its caps would be wrong).
            double area = 0;
            const std::size_t n = pts.size();
            for (std::size_t i = 0; i < n; ++i) area += pts[i][0] * pts[(i + 1) % n][1] - pts[(i + 1) % n][0] * pts[i][1];
            if (std::fabs(area) < 1e-9) return Bad("The outline has no area.");
            if (area < 0) std::reverse(pts.begin(), pts.end());
            for (std::size_t i = 0; i < n; ++i) {
                const auto& a = pts[i]; const auto& b = pts[(i + 1) % n]; const auto& c = pts[(i + 2) % n];
                if ((b[0] - a[0]) * (c[1] - b[1]) - (b[1] - a[1]) * (c[0] - b[0]) < -1e-9)
                    return Bad("The outline has a dent at point " + std::to_string((i + 1) % n + 1) + ". An outline must bulge outward everywhere (be convex); build a dented shape from two outlines, or push faces out of a box.");
            }
            std::vector<okay::Vec2> outline;
            for (const auto& p : pts) outline.push_back(okay::Vec2{(float)p[0], (float)p[1]});
            m = Mesh::Extrude(outline, depth);
        }
    } else if (kind == "pipe") {
        std::vector<std::vector<double>> pts;
        const float r = in.Size("radius", 0.1);
        const int sides = in.Count("sides", 8, 3, 64);
        const Value* closed = params.Get("closed");
        const Value* straight = params.Get("straight");
        const bool isStraight = straight && straight->IsBool() && straight->boolean;
        if (in.Points(3, 2, pts) && in.why.empty()) {
            std::vector<Vec3> path;
            for (const auto& p : pts) path.push_back(Vec3{(float)p[0], (float)p[1], (float)p[2]});
            const bool loop = closed && closed->IsBool() && closed->boolean;
            m = om::CurvePipe(om::CurveThrough(path, loop, isStraight ? 0.0f : 0.5f), r, sides, isStraight ? 1 : 6, !loop);
        }
    } else if (IsCurveShape(kind)) {
        const Result r = CurveShape(kind, params, curves, m);
        if (!r.ok) return r;
    } else return Bad("'kind' is one of box, cylinder, sphere, cone, prism, stairs, lathe, outline, pipe, loft, sweep, revolve, patch, skin.");
    if (!in.why.empty()) return Bad(in.why);
    if (m.triangles.empty()) return Result::Fail(code::Failed, "Those sizes and points did not make a shape.");
    if (Mesh::WouldExceedBudget(m.TriangleCount())) return Result::Fail(code::Refused, "That shape would have too many triangles.");
    m.name.clear();   // its real sizes are saved, not a named shape rebuilt at the default size
    const Value* pivot = params.Get("pivot");
    if (pivot && pivot->IsString() && pivot->string == "bottom") m.GroundPivot();
    out = std::move(m);
    return Result::Ok(Value::Obj().Set("kind", Value::Str(kind)).Set("summary", Value::Str(om::SummariseMesh(out).Text())));
}

Result TemplateList(const Value& params) {
    gd::RegisterBuiltinTemplates();
    const Value* one = params.Get("template");
    if (one && one->IsString() && !one->string.empty()) {
        const gd::Template* t = gd::Registry::Instance().Find(one->string);
        if (!t) return Result::Fail(code::NotFound, "There is no template '" + one->string + "' (model.template.list with no 'template' lists them).");
        // One template in full. With the tips it can pass the answer's length for the biggest templates: then the tips go.
        for (int pass = 0; pass < 2; ++pass) {
            Value settings = Value::Arr();
            for (const gd::ParamDef& p : t->params) {
                Value s = Value::Obj().Set("id", Value::Str(p.id)).Set("label", Value::Str(p.label)).Set("kind", Value::Str(KindWord(p.kind)));
                if (p.kind == gd::ParamDef::Kind::Choice) {
                    Value words = Value::Arr();
                    for (const std::string& c : p.choices) words.Push(Value::Str(c));
                    const std::size_t def = (std::size_t)(p.def < 0 ? 0 : p.def);
                    s.Set("choices", std::move(words)).Set("default", Value::Str(def < p.choices.size() ? p.choices[def] : ""));
                } else if (p.kind == gd::ParamDef::Kind::Bool) s.Set("default", Value::Boolean(p.def != 0));
                else s.Set("min", R3(p.min)).Set("max", R3(p.max)).Set("default", R3(p.def));
                if (pass == 0 && !p.tip.empty()) s.Set("about", Value::Str(p.tip));
                settings.Push(std::move(s));
            }
            Value parts = Value::Arr();
            for (const gd::SlotDef& slot : t->slots) {
                std::string designs;
                for (const gd::DesignDef& d : slot.designs) designs += (designs.empty() ? "" : ", ") + d.id;
                parts.Push(Value::Obj().Set("id", Value::Str(slot.id)).Set("name", Value::Str(slot.name)).Set("designs", Value::Str(designs)));
            }
            Value starts = Value::Arr();
            for (const gd::StartDesign& st : t->starts) starts.Push(Value::Obj().Set("id", Value::Str(st.id)).Set("name", Value::Str(st.name)));
            Value row = Value::Obj().Set("id", Value::Str(t->id)).Set("name", Value::Str(t->name)).Set("category", Value::Str(t->category))
                .Set("about", Value::Str(t->description)).Set("followsPath", Value::Boolean(t->usesPath))
                .Set("settings", std::move(settings)).Set("parts", std::move(parts)).Set("starts", std::move(starts));
            Value out = Value::Obj().Set("template", std::move(row));
            if (pass == 1) out.Set("note", Value::Str("The settings' descriptions were left out to keep this answer short."));
            if (pass == 1 || okay::json::Write(out).size() <= kAnswerChars) return Result::Ok(std::move(out));
        }
    }
    const Value* cat = params.Get("category");
    const std::string want = cat && cat->IsString() ? okay::str::LowerAscii(cat->string) : std::string();
    Value rows = Value::Arr();
    for (const gd::Template& t : gd::Registry::Instance().All()) {
        if (!want.empty() && okay::str::LowerAscii(t.category) != want) continue;
        rows.Push(Value::Obj().Set("id", Value::Str(t.id)).Set("name", Value::Str(t.name)).Set("category", Value::Str(t.category))
                      .Set("settings", Value::Num((double)t.params.size())).Set("starts", Value::Num((double)t.starts.size())));
    }
    return Result::Ok(Value::Obj().Set("templates", std::move(rows)).Set("words", PropWords())
        .Set("note", Value::Str("Ask again with 'template' for one template's settings, parts and start designs. model.template.make also takes a word (chair, car, tree, house, table lamp ...): its template and start design, or model.build's parts recipe.")));
}

Result TemplateDesign(const Value& params, gd::Recipe& out) {
    const Value* id = params.Get("template");
    if (!id || !id->IsString()) return Bad("Name the template in 'template' (model.template.list lists them).");
    const gd::Template* t = FindTemplate(id->string);
    std::string start, wordTemplate, wordStart, wordParts;
    if (!t && FindPropWord(id->string, wordTemplate, wordStart, wordParts) && !wordTemplate.empty()) {
        t = FindTemplate(wordTemplate);   // a common word ("chair", "car"): its template and start design
        if (!params.Get("start")) start = wordStart;
    }
    if (!t && !wordParts.empty()) return Bad("'" + id->string + "' is made from parts: model.build with recipe \"" + wordParts + "\" (model.template.make does that itself).");
    if (!t) return Result::Fail(code::NotFound, "There is no template '" + id->string + "' (model.template.list lists them and the common words they make).");
    if (const Value* s = params.Get("start")) {
        bool ok = false;
        if (s->IsString()) for (const gd::StartDesign& st : t->starts) if (st.id == s->string) ok = true;
        if (!ok) {
            std::string why = t->name + " has these start designs:";
            for (const gd::StartDesign& st : t->starts) why += " " + st.id;
            return Bad(why + ".");
        }
        start = s->string;
    }
    gd::Recipe r = gd::DefaultRecipe(*t, start);
    std::string why;
    bool hasSeed = false;
    std::uint32_t seed = 0;
    float strength = 0.15f;
    if (!ReadSeed(params, hasSeed, seed, strength, why)) return Bad(why);
    if (hasSeed) r = gd::Randomise(*t, r, seed, strength);   // the variation first, so a setting that is given wins over it
    if (!ChangeDesign(*t, params, r, why)) return Bad(why);
    if (const Value* path = params.Get("path")) {
        if (!t->usesPath) return Bad(t->name + " does not follow a path.");
        if (!path->IsArray() || path->array.size() < 2 || path->array.size() > 64) return Bad("'path' is 2 to 64 points on the ground, each [x, y, z].");
        for (const Value& p : path->array) {
            Vec3 v;
            if (!ReadVec3(&p, v)) return Bad("'path' is 2 to 64 points on the ground, each [x, y, z].");
            r.path.push_back(v);
        }
    }
    out = gd::Normalize(*t, r);
    return Result::Ok();
}

Result TemplateChange(const gd::Recipe& stored, const Value& params, gd::Recipe& out) {
    const gd::Template* t = FindTemplate(stored.templateId);
    if (!t) return Result::Fail(code::NotFound, "The object's template '" + stored.templateId + "' is not one this editor has.");
    gd::Recipe r = stored;
    std::string why;
    bool hasSeed = false;
    std::uint32_t seed = 0;
    float strength = 0.15f;
    if (!ReadSeed(params, hasSeed, seed, strength, why)) return Bad(why);
    if (hasSeed) r = gd::Randomise(*t, r, seed, strength);
    if (!ChangeDesign(*t, params, r, why)) return Bad(why);
    out = gd::Normalize(*t, r);
    return Result::Ok();
}

Result TemplateMesh(const gd::Recipe& design, Mesh& out) {
    std::string err;
    const om::PolyMesh pm = gd::Create(design, &err);
    if (pm.faces.empty()) return Result::Fail(code::Failed, "The model could not be made: " + (err.empty() ? std::string("nothing was generated.") : err));
    if (Mesh::WouldExceedBudget(gd::TriangleCount(pm))) return Result::Fail(code::Refused, "That design would have too many triangles; lower its 'detail'.");
    Mesh m = pm.ToMesh();
    m.name.clear();
    // As the Step by step page shades a guided model: smooth from High detail (people from Medium, unless blocky).
    const bool person = design.templateId == "human" && (int)design.Param("style", 0) != 1;
    if (gd::DetailOf(design) >= (person ? 0.9f : 1.5f)) m.ComputeAutoSmoothNormals(40.0f);   // dup-allow: the two-line shading rule of GuidedPanel.cpp's SetMesh, which is an ImGui file the editor core cannot link
    out = std::move(m);
    return Result::Ok(Value::Obj().Set("template", Value::Str(design.templateId)).Set("faces", Value::Num((double)pm.faces.size()))
                          .Set("vertices", Value::Num((double)out.vertices.size())).Set("triangles", Value::Num(out.TriangleCount()))
                          .Set("summary", Value::Str(om::SummariseMesh(out).Text())));
}

Result TemplateCheck(const gd::Recipe& design) {
    std::string err;
    const std::vector<gd::GeneratedPart> parts = gd::Generate(design, &err);
    if (parts.empty()) return Result::Fail(code::Failed, "The design makes no parts: " + (err.empty() ? std::string("nothing was generated.") : err));
    const gd::ValidationReport rep = gd::Validate(parts, gd::DetailOf(design) < 2.5f);   // (a subdivided, Ultra model's volume is not judged)
    Value problems = Value::Arr();
    for (std::size_t i = 0; i < rep.problems.size() && i < 20; ++i) problems.Push(Value::Str(rep.problems[i]));
    return Result::Ok(Value::Obj().Set("ok", Value::Boolean(rep.Ok())).Set("template", Value::Str(design.templateId))
                          .Set("parts", Value::Num(rep.parts)).Set("groups", Value::Num(rep.components))
                          .Set("openParts", Value::Num(rep.openParts)).Set("insideOutParts", Value::Num(rep.invertedParts))
                          .Set("problems", std::move(problems)));
}

const char* Guide() {
    return "Modeling in OkayEngine, in short.\n"
           "- Directions: +x is right, +y is up, +z is forward. Sizes are in the object's own units (1 unit is 1 metre at scale 1). Angles are degrees.\n"
           "- A face is what a person sees (a square side is one face). The tools take triangle numbers: a flat four-sided face is two of them. "
           "model.faces lists each face with its triangle numbers, centre, facing and area; model.pick finds faces by rule.\n"
           "- A pick rule: {side: \"+y\"} (faces that face up), {facing: [x,y,z], within: degrees}, {boxMin, boxMax}, {slot}, {like: triangle, likeBy: facing|area|slot|plane}, "
           "{partOf: triangle}, {part: \"seat\" (a named part)}, {minArea, maxArea}. Parts of a rule narrow each other.\n"
           "- model.ops lists the operations; model.ops {op} gives one operation's settings with unit, lowest, highest and default. Good widths and distances are about a tenth of the model's longest side.\n"
           "- model.apply runs one operation, or 'steps' (up to 64) as ONE undo step: all of them or none. A step takes 'faces' or a 'pick' rule; the rule reads the model as the steps before left it. "
           "Push out and Inset keep the picked numbers valid (they are the moved or inner face). After any other operation the numbers change: read the faces again.\n"
           "- A worked order for a house: model.shape {kind: box, width: 4, height: 3, depth: 5, pivot: bottom}; model.apply steps: "
           "[{op: push_out, pick: {side: \"+y\"}, args: {distance: 1.5, end_scale: 0.05}} (a roof), {op: inset, pick: {side: \"+z\"}, args: {width: 1.2}}, "
           "{op: push_out, pick: {side: \"+z\", maxArea: 2}, args: {distance: -0.2}} (a doorway)]; then model.check.\n"
           "- Check after you change: model.apply answers with a one-line summary and any problems (open edges, faces with no area, inside-out parts, triangle budget). model.check gives the whole report.\n"
           "- Whole things (fences, buildings, vehicles, props, people): model.template.list, then model.template.make with settings and a seed; the same seed gives the same model.\n"
           "- model.save writes a Model File (.okaymesh) into the project so other objects and scenes can use it; model.parts lists them.\n"
           "- An object that is in Shape editing in the editor is not changed by these commands: the person leaves Shape editing first.\n"
           "Making a whole model in few calls (each answer short; any model.* command takes brief: true for counts instead of lists):\n"
           "1. Build it in ONE call: model.recipe.make (a part graph: parts with shape, size, at, color, repeats, params), model.template.make "
           "(fences, buildings, vehicles, furniture, trees), model.character.make (people, animals) or model.build (parts).\n"
           "2. Judge it in ONE call: model.inspect {object, as: \"chair\"} gives the score and the three worst problems, each with where (by part) "
           "and the fix. detail: normal lists them all; references: {front, side, top} rows of text compare outlines.\n"
           "3. Fix the safe ones in ONE call: model.fix (repair, shading, slot colours, picture wrap, LODs, collision, pivot; one undo step; it says "
           "what it would not change). Sizes, outlines, thin walls and tiny pieces are design choices: change them yourself.\n"
           "4. Change one feature without rebuilding: model.recipe.edit (a value, a seed, one part) or model.part.edit (move, scale, replace one "
           "part); the other parts stay as they are. Then model.inspect again.\n"
           "5. Look only when the numbers are not enough: model.views {sides: [front], cells: 24}.";
}


// ---- model.repair, model.views, model.compare, model.bake: the mesh-only halves -----------------------------------------

} // namespace modelcmd

// ---- The commands ------------------------------------------------------------------------------------------------------

void AddModelingCommands(Registry& registry) {
    ModelCommandAdder r{registry};
    r.Add(EditorCommand("model.guide", "How modeling works here, in a few lines: directions, units, faces and triangle numbers, pick rules, a worked order of steps. Read it once before modeling.",
              {}, "{text}", 0, [](Call&, EditorState&) { return Result::Ok(Value::Obj().Set("text", Value::Str(modelcmd::Guide()))); }));

    r.Add(EditorCommand("model.ops", "The modeling operations model.apply runs (the engine's one table, the same one the Modeling window uses): a short list, or with 'op' one operation's settings with unit, lowest, highest and default.",
              {Arg("op", ParamType::String, "One operation's id, for its settings in full.")},
              "{ops: [{id, label, needs, settings, row, sameAs, dropsSurfaceData}], note} or {op: {id, label, about, needs, alsoUses, needsOther, dropsSurfaceData, keepsFaceNumbers, settings: [{id, label, unit, min, max, default, choices, about}], sameAs}}",
              0, [](Call& c, EditorState&) { return modelcmd::Ops(c.params()); }, {code::NotFound}));

    r.Add(EditorCommand("model.apply", "Change an object's model with real numbers: one operation, or a list of steps, as ONE undo step (all of the steps or none). Faces are given as triangle numbers or by a pick rule. Afterwards an auto-fitted collider is refitted, and the answer carries a one-line summary and any problems found. model.ops lists the operations; older ids such as push.out and shape.subdivide still work.",
              {kObject, Arg("op", ParamType::String, "The operation's id (model.ops). Leave out when 'steps' is given."),
               Arg("args", ParamType::Object, "The operation's settings by id, such as {\"distance\": 1.5, \"direction\": \"+y\"}. A setting left out takes its default."),
               Arg("faces", ParamType::Array, "Triangle numbers (model.faces and model.pick give them; a flat four-sided face is two)."),
               Arg("edges", ParamType::Array, "Edges as pairs of corner numbers: [[0,1],[2,3]]."),
               Arg("corners", ParamType::Array, "Corner (vertex) numbers."),
               Arg("pick", ParamType::Object, "A rule instead of 'faces': {side: \"+y\"}, {facing: [x,y,z], within: degrees}, {boxMin, boxMax, wholeInBox}, {slot}, {like: triangle, likeBy: facing|area|slot|plane, tolerance}, {partOf: triangle}, {part: \"seat\" (a named part)}, {minArea, maxArea}."),
               Arg("other", ParamType::String, "The second model's object, for an operation that needs one (boolean). It is used where it stands in the scene."),
               Arg("steps", ParamType::Array, "Up to 64 steps, each {op, args, faces | edges | corners | pick, other}. A step's pick rule reads the model as the steps before left it."),
               Arg("strength", ParamType::Number, "Older ids only (smooth, squash, round.it, round.corners): 0.1 to 1."),
               Arg("color", ParamType::Object, "Older ids only (paint.all, paint.faces): {r,g,b}. New: op face_colour with args red, green, blue."),
               ArgDefault("check", ParamType::Boolean, "Also run the health check and list its problems.", Value::Boolean(true))},
              "{op, changed, message, newTriangles, steps: [{op, changed, message, newTriangles}], summary, problems: [{code, count, message, sampleTriangles}], mesh: {vertices, triangles, openEdges}, colliderRefitted}",
              flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  // A second model is read where it stands: its corners are carried into this object's own space.
                  std::vector<std::unique_ptr<Mesh>> seconds;
                  auto other = [&](const std::string& name, std::string& why) -> const Mesh* {
                      std::unique_ptr<Mesh> copy = MeshWhereItStands(ed, name, g, why);
                      if (!copy) return nullptr;
                      seconds.push_back(std::move(copy));
                      return seconds.back().get();
                  };
                  Result res = modelcmd::Apply(mr->mesh, c.params(), other);
                  if (!res.ok) return res;
                  MeshChanged(mr, g);
                  res.data.Set("colliderRefitted", Value::Boolean(HasAutoFitCollider(g)));
                  return res;
              }, {code::NotFound, code::Failed, code::InvalidParams, code::Refused}));

    r.Add(EditorCommand("model.faces", "The faces of an object's model as a person sees them (a square side is one face), a page at a time: each with its triangle numbers (what model.apply takes), centre, facing, area, slot and colour. Sizes are in the model's own units.",
              {kObject, ArgDefault("first", ParamType::Integer, "The first face to list.", Value::Num(0)),
               ArgDefault("max", ParamType::Integer, "How many faces at most (a page also stops when the answer would get too long).", Value::Num(50))},
              "{totalFaces, first, count, next (ask again with first = next; absent on the last page), faces: [{face, triangles, corners, centre [x,y,z], facing [x,y,z], area, slot, colour}]}",
              0, [](Call& c, EditorState& ed) {
                  Error e;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e);
                  if (!mr) return Fail(e);
                  return modelcmd::Faces(mr->mesh, c.params());
              }, {code::NotFound, code::InvalidParams, code::Refused}));

    r.Add(EditorCommand("model.pick", "Find faces of an object's model by rule and get their triangle numbers: facing a side or a direction, inside a box, in a slot, like another face, the separate part a face belongs to, or by area. Nothing is changed; model.apply takes the same rule in 'pick'.",
              {kObject, Arg("rule", ParamType::Object, "{side: \"+y\"} (+y is up), {facing: [x,y,z], within: degrees}, {boxMin: [x,y,z], boxMax: [x,y,z], wholeInBox}, {slot}, {like: triangle, likeBy: facing|area|slot|plane, tolerance}, {partOf: triangle}, {part: \"seat\" (a named part)}, {minArea, maxArea}; parts narrow each other.", true)},
              "{faceCount, triangleCount, triangles, truncated}", 0, [](Call& c, EditorState& ed) {
                  Error e;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e);
                  if (!mr) return Fail(e);
                  return modelcmd::Pick(mr->mesh, c.params());
              }, {code::NotFound, code::InvalidParams}));

    r.Add(EditorCommand("model.shape", "Make a new object from a shape with real sizes (in units; +y is up): a box, cylinder, sphere, cone, prism, stairs, a lathe profile turned around the middle, an outline pushed into depth, a pipe along points, or a surface from curves: a loft through sections, a profile swept along a path (twist, scales), a revolve with limits, a four-curve patch, or a skin over a stick skeleton. Curves are points, a curve object's name (model.curve.make) or a curve definition. It gets a fitted collider and is selected.",
              {ArgChoice("kind", {"box", "cylinder", "sphere", "cone", "prism", "stairs", "lathe", "outline", "pipe", "loft", "sweep", "revolve", "patch", "skin"}, "The shape.", "box"),
               Arg("width", ParamType::Number, "box, stairs: the size along x. Default 1."),
               Arg("height", ParamType::Number, "box, cylinder, cone, prism, stairs: the size along y (up). Default 1."),
               Arg("depth", ParamType::Number, "box, stairs: the size along z; outline: how far it is pushed. Default 1."),
               Arg("radius", ParamType::Number, "cylinder, sphere, cone, prism: default 0.5. pipe, sweep (round profile): its thickness, default 0.1."),
               Arg("sides", ParamType::Integer, "How many sides around (cylinder 12, sphere 12, cone 16, prism 6, lathe 16, pipe 8, sweep 12, revolve 24, skin 12). Fewer is more low-poly."),
               Arg("rings", ParamType::Integer, "sphere: bands from top to bottom, 2 to 64. Default 8."),
               Arg("steps", ParamType::Integer, "stairs: how many steps, 1 to 200. Default 5."),
               Arg("points", ParamType::Array, "lathe: [[distance from the middle, height], ...] from bottom to top. outline: [[x, y], ...] around the shape, no dents. pipe: [[x, y, z], ...] along it. revolve: [[distance from the middle, height], ...]."),
               Arg("closed", ParamType::Boolean, "pipe: join the end back to the start. loft: the sections are loops (default true for loops and point lists). revolve: the profile is a loop."),
               Arg("straight", ParamType::Boolean, "pipe, sweep: straight runs between the points instead of a smooth curve."),
               Arg("sections", ParamType::Array, "loft: 2 to 256 sections in order, each a list of points [[x,y,z], ...], a curve object's name or a curve definition ({kind: arc, centre, radius ...}); a section of one point is a tip."),
               Arg("match", ParamType::Integer, "loft: bring every section to this many points, spaced evenly (default: keep them when they agree, else the most given)."),
               Arg("between", ParamType::Integer, "loft: smooth in-between rings per gap (0 = straight runs between sections)."),
               Arg("loop", ParamType::Boolean, "loft: the last section joins the first. sweep: the path is a loop."),
               Arg("caps", ParamType::Boolean, "loft, sweep, revolve: close the open ends (default true)."),
               Arg("path", ParamType::Any, "sweep: the path, as points, a curve object's name or a curve definition."),
               Arg("profile", ParamType::Array, "sweep: the shape carried along, [[across, up], ...] (default: a circle of 'radius' and 'sides')."),
               Arg("closed_profile", ParamType::Boolean, "sweep: the profile is a loop (default true)."),
               Arg("twist", ParamType::Number, "sweep: turn the profile by this many degrees from start to end."),
               Arg("scales", ParamType::Array, "sweep: size factors spread from start to end, such as [1, 0.4, 1]."),
               Arg("from", ParamType::Number, "revolve: the start angle in degrees (default 0)."),
               Arg("to", ParamType::Number, "revolve: the end angle in degrees (default 360, a full turn; less leaves the cut sides closed)."),
               Arg("bottom", ParamType::Any, "patch: the bottom curve (points, a curve object's name or a definition)."),
               Arg("top", ParamType::Any, "patch: the top curve, running the same way as the bottom."),
               Arg("left", ParamType::Any, "patch: the left curve, from the bottom's start to the top's start."),
               Arg("right", ParamType::Any, "patch: the right curve, from the bottom's end to the top's end."),
               Arg("nu", ParamType::Integer, "patch: faces across (default 12)."), Arg("nv", ParamType::Integer, "patch: faces up (default 12)."),
               Arg("both_sides", ParamType::Boolean, "patch: add the back faces too."),
               Arg("joints", ParamType::Array, "skin: [[x, y, z, radius], ...]."), Arg("bones", ParamType::Array, "skin: [[joint, joint], ...] (joints count from 0)."),
               Arg("names", ParamType::Array, "skin: a part name per joint for the chain that starts there."),
               Arg("per_bone", ParamType::Integer, "skin: rings along each bone (default 4)."),
               ArgChoice("pivot", {"centre", "bottom"}, "Where the object's own 0,0,0 sits: the shape's own (the middle for most) or the middle of its bottom, so it stands on its position.", "centre"),
               Arg("name", ParamType::String, "The object's name (default: the kind)."),
               Arg("parent", ParamType::String, "Put it under this object."),
               Arg("position", ParamType::Vec3, "Its local position (default: on clear ground near the view).")},
              "{id, name, path, components, kind, summary}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Mesh mesh;
                  Result made = modelcmd::Shape(c.params(), mesh, SceneCurves(ed));
                  if (!made.ok) return made;
                  GameObject* go = nullptr;
                  std::string name = c.Str("kind", "box");
                  if (!name.empty()) name[0] = (char)std::toupper((unsigned char)name[0]);
                  const Result placed = PlaceMadeObject(c, ed, std::move(mesh), name, &go);
                  if (!placed.ok) return placed;
                  Value out = okay::automation::ObjectSummary(*go);
                  out.Set("kind", Value::Str(c.Str("kind", "box"))).Set("summary", *made.data.Get("summary"));
                  return Result::Ok(std::move(out));
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.template.list", "The guided templates that make whole models from a few settings (fences, buildings, vehicles, props, people ...): a short list, or with 'template' one template's settings, parts with their designs, and start designs.",
              {Arg("template", ParamType::String, "One template's id, for its settings in full."), Arg("category", ParamType::String, "Only this category (Architecture, Vehicles, Characters, Environment, Props).")},
              "{templates: [{id, name, category, settings, starts}], note} or {template: {id, name, category, about, followsPath, settings: [{id, label, kind, min, max, default, choices, about}], parts: [{id, name, designs}], starts: [{id, name}]}}",
              0, [](Call& c, EditorState&) { return modelcmd::TemplateList(c.params()); }, {code::NotFound}));

    r.Add(EditorCommand("model.template.make", "Make a new object from a guided template: a start design, your settings, and a seed for a repeatable variation (the same seed gives the same model). In a project its Model File and design are saved in Assets, so model.template.set can change it later.",
              {Arg("template", ParamType::String, "The template's id (model.template.list).", true),
               Arg("start", ParamType::String, "A start design's id (default: the template's first)."),
               Arg("values", ParamType::Object, "Settings by id, such as {\"height\": 2, \"detail\": 1}. A choice takes its word."),
               Arg("designs", ParamType::Object, "A design per part, such as {\"post\": \"round\"}."),
               Arg("seed", ParamType::Integer, "Vary the design in a repeatable way. Settings you give are kept."),
               Arg("strength", ParamType::Number, "How far the variation moves each setting, 0 to 1. Default 0.15."),
               Arg("path", ParamType::Array, "For a template that follows a path (a fence, a wall): points on the ground, [[x,y,z], ...]."),
               Arg("name", ParamType::String, "The object's name (default: the template's)."),
               Arg("parent", ParamType::String, "Put it under this object."),
               Arg("position", ParamType::Vec3, "Its local position (default: on clear ground near the view).")},
              "{id, name, path, components, template, faces, vertices, triangles, summary, file, followsTemplate} (a word made from parts: model.build's answer)", flag::Undoable, [](Call& c, EditorState& ed) {
                  std::string wt, ws, wp;
                  if (!FindTemplate(c.Str("template")) && modelcmd::FindPropWord(c.Str("template"), wt, ws, wp) && wt.empty()) {
                      // A word with no template ("table lamp"): model.build makes it from its parts recipe.
                      Value p = Value::Obj().Set("recipe", Value::Str(wp));
                      for (const char* k : {"name", "parent", "position"}) if (const Value* v = c.Get(k)) p.Set(k, *v);
                      return okay::automation::Commands().Run(c.host(), "model.build", p);
                  }
                  gd::Recipe design;
                  Result r = modelcmd::TemplateDesign(c.params(), design);
                  if (!r.ok) return r;
                  Mesh mesh;
                  Result made = modelcmd::TemplateMesh(design, mesh);
                  if (!made.ok) return made;
                  const gd::Template* t = FindTemplate(design.templateId);
                  GameObject* go = nullptr;
                  std::string shown = t ? t->name : design.templateId;
                  if (!FindTemplate(c.Str("template")) && !c.Str("template").empty()) {   // a word: the object is called by it ("Chair")
                      shown = c.Str("template");
                      for (char& ch : shown) if (ch == '_') ch = ' ';
                      shown[0] = (char)std::toupper((unsigned char)shown[0]);
                  }
                  const Result placed = PlaceMadeObject(c, ed, std::move(mesh), shown, &go);
                  if (!placed.ok) return placed;
                  Value out = okay::automation::ObjectSummary(*go);
                  for (const auto& kv : made.data.object) out.Set(kv.first, kv.second);
                  const std::string folder = ModelFolder(ed);
                  if (folder.empty()) {
                      out.Set("followsTemplate", Value::Boolean(false))
                          .Set("note", Value::Str("No project or saved scene is open, so the design was not saved with the object: it is an ordinary model, and model.template.set cannot change it."));
                  } else {
                      const std::string file = om::NextFreeExportPath(std::filesystem::u8path(folder), go->name, ".okaymesh");
                      const Result saved = WriteModelFiles(c, go->GetComponent<okay::MeshRenderer>(), file, &design);
                      if (!saved.ok) return saved;
                      out.Set("followsTemplate", Value::Boolean(true)).Set("file", Value::Str(file));
                  }
                  return Result::Ok(std::move(out));
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.template.set", "Change settings or part designs of an object made from a guided template and rebuild it, keeping what was added by hand. Parts changed by hand need a choice: keep them or build them again.",
              {kObject, Arg("setting", ParamType::String, "One setting's id."), Arg("value", ParamType::Any, "What to set it to (a number, yes/no, or a choice's word)."),
               Arg("values", ParamType::Object, "Several settings at once, by id."), Arg("designs", ParamType::Object, "A design per part."),
               ArgChoice("edited", {"ask", "keep", "discard"}, "What to do with parts that were changed by hand: ask refuses and lists them.", "ask")},
              "{message, rebuilt, kept, discarded, summary}", flag::Undoable, [](Call& c, EditorState& ed) {
                  if (!c.Has("setting") && !c.Has("values") && !c.Has("designs")) return Bad("Give a 'setting' with its 'value', or 'values', or 'designs'.");
                  return Redesign(c, ed);
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.template.randomise", "Vary an object made from a guided template in a repeatable way: every setting moves a little, some parts get another design. The same seed gives the same result.",
              {kObject, Arg("seed", ParamType::Integer, "The variation's number.", true), Arg("strength", ParamType::Number, "How far each setting moves, 0 to 1. Default 0.15."),
               ArgChoice("edited", {"ask", "keep", "discard"}, "What to do with parts that were changed by hand: ask refuses and lists them.", "ask")},
              "{message, rebuilt, kept, discarded, summary}", flag::Undoable, [](Call& c, EditorState& ed) { return Redesign(c, ed); },
              {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.template.check", "Check a guided design part by part (closed, faces pointing out, real numbers, how many groups of parts touch): the design an object follows, or a design described as for model.template.make before anything is made.",
              {Arg("object", ParamType::String, "An object made from a template."), Arg("template", ParamType::String, "Or: a template's id ..."),
               Arg("start", ParamType::String, "... with a start design,"), Arg("values", ParamType::Object, "settings,"), Arg("designs", ParamType::Object, "part designs,"),
               Arg("seed", ParamType::Integer, "a seed"), Arg("strength", ParamType::Number, "and its strength.")},
              "{ok, template, parts, groups, openParts, insideOutParts, problems}", 0, [](Call& c, EditorState& ed) {
                  gd::Recipe design;
                  if (c.Has("object")) {
                      Error e;
                      GameObject* g = nullptr;
                      okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                      if (!mr) return Fail(e);
                      std::string file;
                      if (!DesignOf(ed, g, mr, design, file, e)) return Fail(e);
                  } else {
                      const Result r = modelcmd::TemplateDesign(c.params(), design);
                      if (!r.ok) return r;
                  }
                  return modelcmd::TemplateCheck(design);
              }, {code::InvalidParams, code::NotFound, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.save", "Save an object's model as a Model File (.okaymesh) in the project's Assets and make the object use it, so other objects and scenes can share the model. An object that already uses a Model File is written back to it.",
              {kObject, Arg("name", ParamType::String, "The file's name without the ending (default: the object's name). Giving one always makes a new file.")},
              "{file, faces, vertices}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  std::string file;
                  if (!c.Has("name") && om::IsOkayMeshPath(mr->meshPath)) file = ProjectFile(ed, mr->meshPath);
                  else {
                      const std::string folder = ModelFolder(ed);
                      if (folder.empty()) return Result::Fail(code::Unavailable, "No project or saved scene is open, so there is nowhere to save a Model File.");
                      file = om::NextFreeExportPath(std::filesystem::u8path(folder), c.Str("name", g->name), ".okaymesh");
                  }
                  const Result saved = WriteModelFiles(c, mr, file, nullptr);
                  if (!saved.ok) return saved;
                  return Result::Ok(Value::Obj().Set("file", Value::Str(file)).Set("vertices", Value::Num((double)mr->mesh.vertices.size()))
                                        .Set("faces", Value::Num(om::SummariseMesh(mr->mesh).faces)));
              }, {code::NotFound, code::Failed, code::Unavailable}));

    r.Add(EditorCommand("model.parts", "The Model Files (.okaymesh) saved in the project's Assets, to reuse a model: name, folder, and its counts.",
              {Arg("filter", ParamType::String, "Only names or folders that contain this."), ArgDefault("max", ParamType::Integer, "How many at most (1 to 100).", Value::Num(50))},
              "{total, parts: [{name, folder, file, vertices, faces}]}", 0, [](Call& c, EditorState& ed) {
                  const std::string folder = ModelFolder(ed);
                  Value parts = Value::Arr();
                  std::size_t total = 0;
                  if (!folder.empty()) {
                      const std::vector<om::MeshAssetInfo> all = om::FilterMeshAssets(om::ListMeshAssets(folder), c.Str("filter", ""));
                      total = all.size();
                      const long long most = std::max(1LL, std::min(100LL, c.Int("max", 50)));
                      for (std::size_t i = 0; i < all.size() && (long long)i < most; ++i)
                          parts.Push(Value::Obj().Set("name", Value::Str(all[i].name)).Set("folder", Value::Str(all[i].folder)).Set("file", Value::Str(all[i].path))
                                         .Set("vertices", Value::Num(all[i].vertices)).Set("faces", Value::Num(all[i].faces)));
                  }
                  return Result::Ok(Value::Obj().Set("total", Value::Num((double)total)).Set("parts", std::move(parts)));
              }));

    r.Add(EditorCommand("model.separate", "Split part of an object's model off into a new object of its own: the picked faces, or every separate part (loose part) into its own object. The new objects stay where they were and keep their colours and picture wrap.",
              {kObject, Arg("faces", ParamType::Array, "Triangle numbers to split off."), Arg("pick", ParamType::Object, "A pick rule instead of 'faces' (as model.pick)."),
               ArgDefault("parts", ParamType::Boolean, "Split every separate part into its own object instead.", Value::Boolean(false)),
               Arg("name", ParamType::String, "The new object's name (parts get _1, _2 ...).")},
              "{made: [{id, name, triangles}], left: {vertices, triangles, openEdges}}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  std::vector<std::vector<int>> groups;
                  if (c.Bool("parts", false)) {
                      groups = om::LooseParts(mr->mesh);
                      if (groups.size() < 2) return Result::Fail(code::Failed, "The model is one part; there is nothing to separate.");
                      groups.erase(groups.begin());   // the first part stays in this object
                  } else {
                      std::vector<int> faces;
                      std::string why;
                      if (const Value* pv = c.Get("pick")) {
                          om::FaceRule rule;
                          if (!pv->IsObject() || !ReadRule(*pv, rule, why)) return Bad(why.empty() ? "'pick' is a rule object, as model.pick takes." : why);
                          faces = om::PickFaces(mr->mesh, rule, nullptr, &why);
                          if (!why.empty()) return Bad(why);
                      } else if (!ReadInts(c.Get("faces"), "faces", faces, why)) {
                          return Bad(why);
                      }
                      std::sort(faces.begin(), faces.end());
                      faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
                      for (int f : faces) if (f < 0 || f >= mr->mesh.TriangleCount()) return Bad("Triangle " + std::to_string(f) + " does not exist (the model has " + std::to_string(mr->mesh.TriangleCount()) + ").");
                      if (faces.empty()) return Bad("Give 'faces', a 'pick' rule, or parts: true.");
                      if ((int)faces.size() == mr->mesh.TriangleCount()) return Result::Fail(code::Failed, "That is the whole model; nothing would be left.");
                      groups.push_back(std::move(faces));
                  }
                  // Every group is cut from one copy of the model taken first, so the numbers stay right; then the
                  // object keeps what no group took.
                  const Mesh whole = mr->mesh;
                  std::vector<char> taken((std::size_t)whole.TriangleCount(), 0);
                  Value made = Value::Arr();
                  const std::string base = c.Str("name", g->name);
                  for (std::size_t i = 0; i < groups.size(); ++i) {
                      Mesh copy = whole;
                      Mesh part = copy.SeparateFaces(groups[i]);
                      for (int t : groups[i]) taken[(std::size_t)t] = 1;
                      if (part.triangles.empty()) continue;
                      if (whole.HasSlots()) { part.slotColors = whole.slotColors; }
                      GameObject* go = ed.scene().CreateGameObject(groups.size() == 1 ? base : base + "_" + std::to_string(i + 1));
                      if (g->transform && go->transform) {
                          go->transform->SetParent(g->transform->Parent(), false);
                          go->transform->localPosition = g->transform->localPosition;
                          go->transform->localRotation = g->transform->localRotation;
                          go->transform->localScale = g->transform->localScale;
                      }
                      auto* nmr = go->AddComponent<okay::MeshRenderer>();
                      nmr->color = mr->color;
                      nmr->texture = mr->texture;
                      nmr->mesh = std::move(part);
                      okay::FitColliders(go, true);
                      made.Push(Value::Obj().Set("id", Value::Str(go->Guid())).Set("name", Value::Str(go->name)).Set("triangles", Value::Num(nmr->mesh.TriangleCount())));
                  }
                  std::vector<int> gone;
                  for (int t = 0; t < whole.TriangleCount(); ++t) if (taken[(std::size_t)t]) gone.push_back(t);
                  mr->mesh.DeleteFaces(gone);
                  MeshChanged(mr, g);
                  return Result::Ok(Value::Obj().Set("made", std::move(made)).Set("left", MeshJson(mr->mesh)));
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));

    AddModelInspectCommands(r);
    AddModelMaterialCommands(r);
    AddModelOrganicCommands(r);
    AddModelGameReadyCommands(r);
    AddModelRecipeCommands(r);
    AddModelModifierCommands(r);
    AddModelCurveCommands(r);
    AddModelGeometryCommands(r);
    AddModelBuildCommands(registry);
}

} // namespace oked::automation
