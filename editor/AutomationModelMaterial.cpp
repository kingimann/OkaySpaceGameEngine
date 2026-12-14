// AutomationModelMaterial.cpp: how a model looks (model.material with layered presets, bake, detail_image, uv.seams).
// Part of the modeling commands (model.*); the shared helpers are in AutomationModelKit.hpp. Our own code and names.
#include "AutomationModelKit.hpp"
#include "okay/Modeling/MaterialLayers.hpp"
#include "okay/Modeling/UVUnwrap.hpp"

namespace oked::automation {

// ---- The mesh-only halves ----

namespace modelcmd {

Result Bake(const Mesh& low, const Mesh* high, const Value& params, om::BakeResult& out) {
    unsigned what = 0;
    if (const Value* maps = params.Get("maps")) {
        static const char* kMaps = "normal, displacement, ao, curvature, thickness, ids and height";
        if (!maps->IsArray() || maps->array.empty()) return Bad(std::string("'maps' is a list of ") + kMaps + ".");
        for (const Value& v : maps->array) {
            if (!v.IsString()) return Bad(std::string("'maps' takes ") + kMaps + ".");
            if (v.string == "normal") what |= om::BakeNormal;
            else if (v.string == "displacement") what |= om::BakeDisplacement;
            else if (v.string == "ao") what |= om::BakeAO;
            else if (v.string == "curvature") what |= om::BakeCurvature;
            else if (v.string == "thickness") what |= om::BakeThickness;
            else if (v.string == "ids") what |= om::BakePartIds;
            else if (v.string == "height") what |= om::BakeHeight;
            else return Bad(std::string("'maps' takes ") + kMaps + ", not '" + v.string + "'.");
        }
    } else {
        what = high ? (om::BakeNormal | om::BakeDisplacement | om::BakeAO) : om::BakeAO;
    }
    om::BakeOptions opt;
    double n = 0;
    if (const Value* v = params.Get("size")) { if (!FiniteNumber(v, n) || n < 16 || n > 2048 || n != std::floor(n)) return Bad("'size' is a whole number of texels from 16 to 2048."); opt.size = (int)n; }
    if (const Value* v = params.Get("rays")) { if (!FiniteNumber(v, n) || n < 4 || n > 256 || n != std::floor(n)) return Bad("'rays' is a whole number from 4 to 256."); opt.aoRays = (int)n; }
    if (const Value* v = params.Get("cage")) { if (!FiniteNumber(v, n) || n <= 0) return Bad("'cage' is a distance in units above 0."); opt.cage = (float)n; }
    if (const Value* v = params.Get("aoDistance")) { if (!FiniteNumber(v, n) || n <= 0) return Bad("'aoDistance' is a distance in units above 0."); opt.aoDistance = (float)n; }
    if (const Value* v = params.Get("edgeWidth")) { if (!FiniteNumber(v, n) || n <= 0) return Bad("'edgeWidth' is a distance in units above 0."); opt.edgeWidth = (float)n; }
    if (const Value* v = params.Get("thicknessRange")) { if (!FiniteNumber(v, n) || n <= 0) return Bad("'thicknessRange' is a distance in units above 0."); opt.thicknessRange = (float)n; }
    out = om::BakeTextures(low, high, what, opt);
    if (!out.ok) return Result::Fail(code::Failed, out.error);
    Value maps = Value::Arr();
    if (out.normal.Valid()) maps.Push(Value::Str("normal"));
    if (out.displacement.Valid()) maps.Push(Value::Str("displacement"));
    if (out.ao.Valid()) maps.Push(Value::Str("ao"));
    if (out.curvature.Valid()) maps.Push(Value::Str("curvature"));
    if (out.thickness.Valid()) maps.Push(Value::Str("thickness"));
    if (out.partIds.Valid()) maps.Push(Value::Str("ids"));
    if (out.height.Valid()) maps.Push(Value::Str("height"));
    return Result::Ok(Value::Obj().Set("maps", std::move(maps)).Set("size", Value::Num(opt.size)).Set("texelsUsed", Value::Num(out.texelsUsed))
        .Set("texelsMissed", Value::Num(out.texelsMissed)).Set("displacementRange", R3(out.displacementRange)).Set("meanAO", R3(out.meanAO)));
}

// ---- Layered materials: reading a layer list ----
namespace {

// 'metallic' and 'roughness' from the call (each 0..1), into `metal` and `rough`; false with `bad` set otherwise.
bool ReadMetalRough(Call& c, float& metal, float& rough, Result& bad) {
    for (const char* key : {"metallic", "roughness"}) {
        if (!c.Has(key)) continue;
        double v = 0;
        if (!FiniteNumber(c.Get(key), v) || v < 0 || v > 1) { bad = Bad(std::string("'") + key + "' is a number from 0 to 1."); return false; }
        (std::string(key) == "metallic" ? metal : rough) = (float)v;
    }
    return true;
}

// Pictures written next to the model as <stem><suffix>.png, each path set in a Mesh Renderer field and listed.
struct PictureFiles {
    std::string folder, stem;
    Value files = Value::Arr();
    PictureFiles(Call& c, const std::string& dir, GameObject* g) : folder(dir), stem(c.Str("name", g->name.empty() ? std::string("model") : g->name)) {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(folder), ec);
    }
    /// An empty picture is skipped (true); false when it could not be written.
    bool Save(const okay::Image& img, const char* suffix, std::string& field) {
        if (!img.Valid()) return true;
        const std::string path = (std::filesystem::u8path(folder) / (stem + suffix)).generic_u8string();
        if (!img.SavePNG(path)) return false;
        field = path;
        files.Push(Value::Str(path));
        return true;
    }
};

bool ReadRamp(const Value* v, om::MaskRamp& out, const char* what, std::string& why) {
    if (!v) return true;
    double a = 0, b = 0;
    if (!v->IsArray() || v->array.size() != 2 || !FiniteNumber(&v->array[0], a) || !FiniteNumber(&v->array[1], b)) {
        why = std::string("'") + what + "' is [from, to]: 0 below 'from', 1 past 'to' (to below from turns it round).";
        return false;
    }
    out = om::MaskRamp{true, (float)a, (float)b};
    return true;
}

bool ReadColour(const Value* col, okay::Color& out, std::string& why) {
    double rr = 0, gg = 0, bb = 0;
    if (!col->IsObject() || !FiniteNumber(col->Get("r"), rr) || !FiniteNumber(col->Get("g"), gg) || !FiniteNumber(col->Get("b"), bb) ||
        rr < 0 || rr > 1 || gg < 0 || gg > 1 || bb < 0 || bb > 1) { why = "A colour is {r, g, b}, each from 0 to 1."; return false; }
    out = okay::Color{(float)rr, (float)gg, (float)bb, 1.0f};
    return true;
}

bool ReadUnit(const Value& o, const char* key, float lo, float hi, float& out, std::string& why) {
    const Value* v = o.Get(key);
    if (!v) return true;
    double n = 0;
    if (!FiniteNumber(v, n) || n < lo || n > hi) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "'%s' is a number from %g to %g.", key, (double)lo, (double)hi);
        why = buf;
        return false;
    }
    out = (float)n;
    return true;
}

bool ReadLayer(const Value& o, om::MaterialLayer& L, std::string& why) {
    if (!o.IsObject()) { why = "Each layer is an object: {name, colour, roughness, metallic, strength, bump, mask}."; return false; }
    if (!OnlyKeys(o, {"name", "colour", "roughness", "metallic", "strength", "bump", "mask"}, "a layer", why)) return false;
    if (const Value* v = o.Get("name")) { if (!v->IsString()) { why = "A layer's 'name' is text."; return false; } L.name = v->string; }
    if (const Value* v = o.Get("colour")) if (!ReadColour(v, L.colour, why)) return false;
    if (!ReadUnit(o, "roughness", 0, 1, L.roughness, why) || !ReadUnit(o, "metallic", 0, 1, L.metallic, why) ||
        !ReadUnit(o, "strength", 0, 1, L.strength, why) || !ReadUnit(o, "bump", -1, 1, L.bump, why)) return false;
    const Value* m = o.Get("mask");
    if (!m) return true;
    if (!m->IsObject()) { why = "A layer's 'mask' is an object of ramps: convex, cavity, height, thin, facing, parts, noise, invert."; return false; }
    if (!OnlyKeys(*m, {"convex", "cavity", "height", "thin", "facing", "parts", "noise", "invert"}, "a mask", why)) return false;
    om::LayerMask& M = L.mask;
    if (!ReadRamp(m->Get("convex"), M.convex, "convex", why) || !ReadRamp(m->Get("cavity"), M.cavity, "cavity", why) ||
        !ReadRamp(m->Get("height"), M.height, "height", why) || !ReadRamp(m->Get("thin"), M.thin, "thin", why)) return false;
    if (const Value* f = m->Get("facing")) {
        if (f->IsArray()) { if (!ReadRamp(f, M.facing, "facing", why)) return false; }
        else if (f->IsObject()) {
            if (!OnlyKeys(*f, {"direction", "from", "to"}, "'facing'", why)) return false;
            if (const Value* d = f->Get("direction")) {
                Vec3 dir;
                if (!ReadVec3(d, dir) || dir.SqrMagnitude() < 1e-12f) { why = "'facing.direction' is a direction {x, y, z} (not all zero)."; return false; }
                M.facingDir = dir;
            }
            float from = 0.5f, to = 0.9f;
            if (!ReadUnit(*f, "from", -1, 1, from, why) || !ReadUnit(*f, "to", -1, 1, to, why)) return false;
            M.facing = om::MaskRamp{true, from, to};
        } else { why = "'facing' is [from, to] (facing up) or {direction, from, to}, each from -1 (away) to 1 (towards)."; return false; }
    }
    if (const Value* p = m->Get("parts")) {
        if (!p->IsArray()) { why = "'parts' is a list of part names."; return false; }
        for (const Value& n : p->array) { if (!n.IsString()) { why = "'parts' is a list of part names."; return false; } M.parts.push_back(n.string); }
    }
    if (const Value* n = m->Get("noise")) {
        if (!n->IsObject() || !OnlyKeys(*n, {"kind", "scale", "from", "to"}, "'noise'", why)) { if (why.empty()) why = "'noise' is {kind, scale, from, to}."; return false; }
        M.noise.on = true;
        if (const Value* k = n->Get("kind")) {
            if (!k->IsString() || (k->string != "gradient" && k->string != "cellular")) { why = "'noise.kind' is gradient (smooth blotches) or cellular (cells)."; return false; }
            M.noise.cellular = k->string == "cellular";
        }
        float from = M.noise.ramp.from, to = M.noise.ramp.to;
        if (!ReadUnit(*n, "scale", 0.01f, 1000, M.noise.scale, why) || !ReadUnit(*n, "from", 0, 1, from, why) || !ReadUnit(*n, "to", 0, 1, to, why)) return false;
        M.noise.ramp = om::MaskRamp{true, from, to};
    }
    if (const Value* v = m->Get("invert")) { if (!v->IsBool()) { why = "'invert' is true or false."; return false; } M.invert = v->boolean; }
    return true;
}

std::string PresetNames() {
    std::string out;
    for (const om::LayeredMaterial& m : om::MaterialPresets()) out += (out.empty() ? "" : ", ") + m.name;
    return out;
}

// The model's pictures for a layered material: unwrapped by place first when it has no picture wrap.
Result ApplyLayered(Call& c, EditorState& ed, GameObject* g, okay::MeshRenderer* mr) {
    om::LayeredMaterial mat;
    if (c.Has("preset")) {
        const om::LayeredMaterial* p = om::FindMaterialPreset(c.Str("preset"));
        if (!p) return Bad("There is no preset called '" + c.Str("preset") + "'. The presets are " + PresetNames() + ".");
        mat = *p;
    } else {
        mat.name = "layers";
    }
    std::string why;
    if (const Value* col = c.Get("colour")) { if (!ReadColour(col, mat.base, why)) return Bad("'colour' is {r, g, b}, each from 0 to 1."); }
    else mat.faceColours = mr->mesh.HasFaceColors();   // the model's own paint is the base, and moves into the picture
    Result bad;
    if (!ReadMetalRough(c, mat.metallic, mat.roughness, bad)) return bad;
    if (c.Has("texture")) {
        const std::string t = c.Str("texture");
        const std::string id = t.empty() ? t : (t.rfind("proc:", 0) == 0 ? t : "proc:" + t);
        if (!id.empty() && !okay::GenerateProcTexture(id).Valid()) return Bad("With layers, 'texture' is a built-in texture name (" + std::string("checker, grid, brick, wood, stone, tiles, marble, metal, noise, grass, sand, lava") + ").");
        mat.texture = id;
        if (c.Has("tile")) { const double tile = c.Num("tile", 1.0); if (!(tile > 0 && tile <= 1000)) return Bad("'tile' is a number above 0 and at most 1000."); mat.tile = (float)tile; }
    }
    if (const Value* ls = c.Get("layers")) {
        if (!ls->IsArray()) return Bad("'layers' is a list of layers.");
        if (ls->array.size() > 16) return Bad("At most 16 layers.");
        mat.layers.clear();
        for (const Value& o : ls->array) {
            om::MaterialLayer L;
            if (!ReadLayer(o, L, why)) return Bad(why);
            mat.layers.push_back(L);
        }
    }
    if (c.Has("seed")) {
        const double sd = c.Num("seed", 1);
        if (!(sd >= 0 && sd <= 4294967295.0) || sd != std::floor(sd)) return Bad("'seed' is a whole number from 0.");
        mat.seed = (std::uint32_t)sd;
    }
    om::BakeOptions opt;
    const double size = c.Num("size", 512);
    if (!(size >= 16 && size <= 2048) || size != std::floor(size)) return Bad("'size' is a whole number of texels from 16 to 2048.");
    opt.size = (int)size;
    opt.aoRays = 16;
    std::unique_ptr<Mesh> high;
    if (c.Has("from")) {
        high = MeshWhereItStands(ed, c.Str("from"), g, why);
        if (!high) return Result::Fail(code::NotFound, why);
        high->RefreshNormals();
    }
    const std::string folder = ModelFolder(ed);
    if (folder.empty()) return Result::Fail(code::Refused, "There is no project or saved scene to put the pictures in. Open a project first.");
    bool wrapped = false;
    // A baked picture needs a wrap inside 0..1: a model with none, or with a repeating one (lofts and sweeps lay theirs
    // by length, box projections repeat), is unwrapped first.
    auto inside01 = [](const std::vector<okay::Vec2>& uv) {
        for (const okay::Vec2& t : uv) if (!(t.x >= -1e-4f && t.x <= 1.0001f && t.y >= -1e-4f && t.y <= 1.0001f)) return false;
        return true;
    };
    const bool usable = mr->mesh.HasCornerUVs() ? inside01(mr->mesh.cornerUVs) : mr->mesh.HasUVs() && inside01(mr->mesh.uvs);
    if (!usable) {
        om::PolyMesh pm = om::PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f});
        om::MarkSeamsByPlace(pm);
        if (!om::Unwrap(pm)) return Result::Fail(code::Failed, "The model could not be unwrapped for its pictures.");
        om::ReplaceWithPoly(mr->mesh, pm);
        MeshChanged(mr, g);
        wrapped = true;
    }
    mr->mesh.RefreshNormals();
    const om::LayeredResult res = om::BakeLayeredMaterial(mr->mesh, high.get(), mat, opt);
    if (!res.ok) return Result::Fail(code::Failed, res.error);
    PictureFiles pics(c, folder, g);
    if (!pics.Save(res.albedo, "_colour.png", mr->texture) || !pics.Save(res.metalRough, "_orm.png", mr->metallicRoughnessMap) ||
        !pics.Save(res.normal, "_normal.png", mr->normalMap) || !pics.Save(res.ao, "_ao.png", mr->aoMap))
        return Result::Fail(code::Failed, "A picture could not be written in " + folder + ".");
    // The pictures carry the look (the face colours too, when they were the base); the factors they are multiplied
    // with stay at one.
    if (mat.faceColours) { mr->mesh.triColors.clear(); MeshChanged(mr, g); }
    mr->color = okay::Color{1, 1, 1, 1};
    mr->metallic = 1.0f;
    mr->roughness = 1.0f;
    mr->transmission = mat.clear;
    Value layers = Value::Arr();
    for (std::size_t i = 0; i < mat.layers.size(); ++i)
        layers.Push(Value::Obj().Set("name", Value::Str(mat.layers[i].name)).Set("coverage", R3(i < res.coverage.size() ? res.coverage[i] : 0.0f)));
    return Result::Ok(Value::Obj().Set("preset", Value::Str(c.Has("preset") ? mat.name : std::string())).Set("layers", std::move(layers))
                          .Set("size", Value::Num(opt.size)).Set("texelsUsed", Value::Num(res.texelsUsed)).Set("files", std::move(pics.files))
                          .Set("wrapped", Value::Boolean(wrapped)).Set("texture", Value::Str(mr->texture)));
}

} // namespace

} // namespace modelcmd

// ---- The commands ----

void modelkit::AddModelMaterialCommands(ModelCommandAdder& r) {
    r.Add(EditorCommand("model.bake", "Bake detail into an object's model: with 'from' (a detailed model where it stands), a normal map, a displacement (height) map and an ambient occlusion map in this model's picture wrap, saved as PNGs in the project's Assets and set on its Mesh Renderer; with target vertex_colours, ambient occlusion into the vertex colours (no picture wrap needed). Masks for painting layers can be baked too: curvature (grey 0.5 flat, lighter on edges that stick out, darker in hollows), thickness (black thin), ids (each part in its own colour) and height (black at the bottom, white at the top); they are saved but not set on the Mesh Renderer. Software only, the same every time.",
              {kObject, Arg("from", ParamType::String, "The detailed object to take the surface from (used where it stands). Without it the maps come from this model itself (normal and displacement are then flat)."),
               Arg("maps", ParamType::Array, "Any of normal, displacement, ao, curvature, thickness, ids, height (default: normal, displacement and ao with 'from', else ao)."),
               Arg("edgeWidth", ParamType::Number, "Curvature: how wide the band along a hard edge is, in units (default 2% of the size)."),
               Arg("thicknessRange", ParamType::Number, "Thickness: the distance through the model that is white, in units (default a quarter of the size)."),
               ArgChoice("target", {"textures", "vertex_colours"}, "textures: PNG maps on the Mesh Renderer. vertex_colours: ao into the vertex colours.", "textures"),
               ArgDefault("size", ParamType::Integer, "Texels along each side of the pictures, 16 to 2048.", Value::Num(256)),
               ArgDefault("rays", ParamType::Integer, "Rays per texel or corner for ao, 4 to 256.", Value::Num(32)),
               Arg("cage", ParamType::Number, "How far outside this model the detail rays start, in units (default 3% of the size)."),
               Arg("aoDistance", ParamType::Number, "How far ao looks for something in the way, in units (default a quarter of the size)."),
               Arg("name", ParamType::String, "File name start (default the object's name): <name>_normal.png, _height.png, _ao.png, _curvature.png, _thickness.png, _ids.png, _gradient.png.")},
              "{maps, size, texelsUsed, texelsMissed, displacementRange, meanAO, files: [path]} or {meanAO, vertices}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  std::unique_ptr<Mesh> high;
                  if (c.Has("from")) {
                      std::string why;
                      high = MeshWhereItStands(ed, c.Str("from"), g, why);
                      if (!high) return Result::Fail(code::NotFound, why);
                      high->RefreshNormals();
                  }
                  if (c.Str("target", "textures") == "vertex_colours") {
                      const double rays = c.Num("rays", 32);
                      if (!(rays >= 4 && rays <= 256)) return Bad("'rays' is a whole number from 4 to 256.");
                      std::vector<const Mesh*> occ;
                      if (high) occ.push_back(high.get());
                      const float mean = om::BakeVertexAO(mr->mesh, (int)rays, (float)c.Num("aoDistance", 0.0), occ);
                      MeshChanged(mr, g);
                      return Result::Ok(Value::Obj().Set("meanAO", R3(mean)).Set("vertices", Value::Num((double)mr->mesh.vertices.size())));
                  }
                  om::BakeResult baked;
                  Result res = modelcmd::Bake(mr->mesh, high.get(), c.params(), baked);
                  if (!res.ok) return res;
                  const std::string folder = ModelFolder(ed);
                  if (folder.empty()) return Result::Fail(code::Refused, "There is no project or saved scene to put the pictures in. Open a project first, or use target vertex_colours.");
                  modelcmd::PictureFiles pics(c, folder, g);
                  auto save = [&](const okay::Image& img, const char* suffix, std::string& field) { return pics.Save(img, suffix, field); };
                  std::string unused;
                  if (!save(baked.normal, "_normal.png", mr->normalMap) || !save(baked.displacement, "_height.png", mr->heightMap) || !save(baked.ao, "_ao.png", mr->aoMap) ||
                      !save(baked.curvature, "_curvature.png", unused) || !save(baked.thickness, "_thickness.png", unused) || !save(baked.partIds, "_ids.png", unused) ||
                      !save(baked.height, "_gradient.png", unused))
                      return Result::Fail(code::Failed, "A picture could not be written in " + folder + ".");
                  res.data.Set("files", std::move(pics.files));
                  return res;
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.detail_image", "Add detail to an object's model from a height picture: every corner moves along its facing by amount x (grey - mid), the grey read at its picture-wrap position. Needs a picture wrap (op unwrap or project_wrap) and enough corners to hold the picture (op subdivide_surface first).",
              {kObject, Arg("image", ParamType::String, "The height picture (a PNG or other picture file; inside the project when relative): white is high, black low.", true),
               ArgDefault("amount", ParamType::Number, "How far from black to white, in units (minus presses white in).", Value::Num(0.02)),
               ArgDefault("mid", ParamType::Number, "The grey that stays where it is, 0 to 1.", Value::Num(0.5))},
              "{moved, message}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  const double amount = c.Num("amount", 0.02), mid = c.Num("mid", 0.5);
                  if (!std::isfinite(amount) || !std::isfinite(mid) || mid < 0 || mid > 1) return Bad("'amount' is a number and 'mid' is from 0 to 1.");
                  okay::Image img;
                  std::string why;
                  if (!img.Load(ProjectFile(ed, c.Str("image")), &why)) return Result::Fail(code::NotFound, "The picture could not be read: " + why);
                  if (!mr->mesh.HasUVs()) return Result::Fail(code::Failed, "The model has no picture wrap; run model.apply op unwrap (or project_wrap) first.");
                  const int moved = om::SculptDisplaceImage(mr->mesh, img, (float)amount, (float)mid);
                  MeshChanged(mr, g);
                  return Result::Ok(Value::Obj().Set("moved", Value::Num(moved)).Set("message", Value::Str(std::to_string(moved) + " corners moved by the picture.")));
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.material", "Set how an object's model looks: its colour, a picture (one of the built-in made-in-code textures such as wood, brick, stone, metal, marble, grass, or a picture file), metal and roughness, and how often the picture repeats. A model with no picture wrap gets one laid on from six sides first. With a 'preset' (painted_metal, worn_wood, stone, leather, cloth, plastic, rubber, glass_like) or 'layers', a layered material is baked into the model's own pictures instead: a base (colour, roughness, metal, a built-in texture) and layers on top, each laid where its mask says (edges that stick out, hollows, faces turned a way, low or high places, some parts, noise laid in space), saved as PNGs (colour, metal-roughness, normal, ao) in the project's Assets and set on the Mesh Renderer. A model with no picture wrap is unwrapped first (cut between parts, at sharp edges and on the hidden sides).",
              {kObject, Arg("colour", ParamType::Object, "{r, g, b} from 0 to 1, multiplied with the picture (with a preset or layers: the base colour; without it a model painted in face colours keeps its paint as the base)."),
               Arg("texture", ParamType::String, "A built-in texture name (checker, grid, brick, wood, stone, tiles, marble, metal, noise, grass, sand, lava) or a picture file. \"\" removes it."),
               Arg("metallic", ParamType::Number, "0 (not metal) to 1 (metal)."),
               Arg("roughness", ParamType::Number, "0 (mirror smooth) to 1 (matt)."),
               Arg("tile", ParamType::Number, "How many times the picture repeats across the model, when a wrap is laid on (default 1)."),
               Arg("preset", ParamType::String, "A layered material to start from: painted_metal, worn_wood, stone, leather, cloth, plastic, rubber, glass_like."),
               Arg("layers", ParamType::Array, "Layers over the base (replace the preset's): each {name, colour {r,g,b}, roughness, metallic, strength 0..1, bump -1..1, mask {convex [from,to], cavity [from,to], height [from,to] (0 bottom, 1 top), thin [from,to], facing [from,to] or {direction, from, to} (-1 away .. 1 towards; default up), parts [names], noise {kind gradient|cellular, scale (cycles across the model), from, to}, invert}}. Every mask given is multiplied."),
               ArgDefault("size", ParamType::Integer, "With a preset or layers: texels along each side of the pictures, 16 to 2048.", Value::Num(512)),
               Arg("from", ParamType::String, "With a preset or layers: a detailed object to take the surface (normal map) from, used where it stands."),
               Arg("seed", ParamType::Integer, "With a preset or layers: another seed gives the same material with other noise."),
               Arg("name", ParamType::String, "With a preset or layers: file name start (default the object's name): <name>_colour.png, _orm.png, _normal.png, _ao.png.")},
              "{texture, colour, metallic, roughness, wrapped} or, layered, {preset, layers: [{name, coverage}], size, texelsUsed, files, wrapped, texture}", flag::Undoable, [](Call& c, EditorState& ed) {
                  Error e;
                  GameObject* g = nullptr;
                  okay::MeshRenderer* mr = MeshOf(c, ed, e, &g);
                  if (!mr) return Fail(e);
                  if (c.Has("preset") || c.Has("layers")) {
                      const std::string busy = ShapeEditingRefusal(g);
                      if (!busy.empty()) return Result::Fail(code::Refused, busy);
                      return modelcmd::ApplyLayered(c, ed, g, mr);
                  }
                  bool wrapped = false;
                  if (const Value* col = c.Get("colour")) {
                      okay::Color rgb;
                      std::string why;
                      if (!modelcmd::ReadColour(col, rgb, why)) return Bad("'colour' is {r, g, b}, each from 0 to 1.");
                      mr->color = okay::Color{rgb.r, rgb.g, rgb.b, mr->color.a};
                  }
                  Result bad;
                  if (!modelcmd::ReadMetalRough(c, mr->metallic, mr->roughness, bad)) return bad;
                  if (c.Has("texture")) {
                      const std::string t = c.Str("texture");
                      const auto& names = okay::ProcTextureNames();
                      if (t.empty()) mr->texture.clear();
                      else if (std::find(names.begin(), names.end(), t) != names.end() || t.rfind("proc:", 0) == 0) {
                          const std::string id = t.rfind("proc:", 0) == 0 ? t : "proc:" + t;
                          if (!okay::GenerateProcTexture(id).Valid()) return Bad("There is no built-in texture called '" + t + "'.");
                          mr->texture = id;
                      } else {
                          const std::string path = ProjectFile(ed, t);
                          okay::Image probe;
                          std::string why;
                          if (!probe.Load(path, &why)) return Result::Fail(code::NotFound, "The picture " + t + " could not be read" + (why.empty() ? "." : ": " + why));
                          mr->texture = path;
                      }
                      if (!mr->texture.empty() && !mr->mesh.HasUVs() && !mr->mesh.HasCornerUVs()) {
                          const double tile = c.Num("tile", 1.0);
                          if (!(tile > 0 && tile <= 1000)) return Bad("'tile' is a number above 0 and at most 1000.");
                          mr->mesh.ProjectUVBox((float)tile);
                          MeshChanged(mr, g);
                          wrapped = true;
                      }
                  }
                  return Result::Ok(Value::Obj().Set("texture", Value::Str(mr->texture)).Set("colour", Value::Str(Hex(mr->color))).Set("metallic", R3(mr->metallic))
                                        .Set("roughness", R3(mr->roughness)).Set("wrapped", Value::Boolean(wrapped)));
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));

    r.Add(EditorCommand("model.uv.seams", "Place an object's picture-wrap cuts (UV seams) where a person rarely looks and where the surface changes anyway: between parts and material slots, along sharp and creased edges; then (by default) flatten and pack it again, with the cuts the unwrapper adds itself laid on the hidden sides (under and behind), each part's pieces packed together and uneven pieces split by facing. Answers how even the wrap is before and after: the share of stretched triangles and the spread of texel density.",
              {kObject, ArgDefault("parts", ParamType::Boolean, "Cut between parts.", Value::Boolean(true)),
               ArgDefault("slots", ParamType::Boolean, "Cut between material slots.", Value::Boolean(true)),
               ArgDefault("sharp", ParamType::Number, "Cut along edges whose faces meet at this many degrees or sharper (0 = no).", Value::Num(60)),
               ArgDefault("creased", ParamType::Boolean, "Cut along creased edges.", Value::Boolean(true)),
               ArgDefault("clear", ParamType::Boolean, "Remove the cuts already marked first.", Value::Boolean(false)),
               ArgDefault("unwrap", ParamType::Boolean, "Flatten and pack the model again with the new cuts.", Value::Boolean(true)),
               ArgDefault("margin", ParamType::Number, "The gap between packed pieces, as a share of the picture (0 to 0.2).", Value::Num(0.02))},
              "{seams: {parts, slots, sharp, creased, total}, islands, split, turned, before: {stretched, densitySpread} | null, after: {stretched, densitySpread}}", flag::Undoable, [](Call& c, EditorState& ed) {
                  GameObject* g = nullptr;
                  Result refused;
                  okay::MeshRenderer* mr = EditableMesh(c, ed, g, refused);
                  if (!mr) return refused;
                  const double sharp = c.Num("sharp", 60), margin = c.Num("margin", 0.02);
                  if (!(sharp >= 0 && sharp <= 180)) return Bad("'sharp' is an angle in degrees from 0 to 180 (0 = no cuts by angle).");
                  if (!(margin >= 0 && margin <= 0.2)) return Bad("'margin' is from 0 to 0.2.");
                  if (mr->mesh.triangles.empty()) return Result::Fail(code::Failed, g->name + " has no faces to cut.");
                  om::PolyMesh pm = om::PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f});
                  auto quality = [&](const om::PolyMesh& p) {
                      const om::UVQuality q = om::MeasureUVQuality(p);
                      return Value::Obj().Set("stretched", R3(q.StretchShare())).Set("densitySpread", R3(q.densitySpread));
                  };
                  const bool hadWrap = mr->mesh.HasUVs() || mr->mesh.HasCornerUVs();
                  Value before = hadWrap ? quality(pm) : Value();
                  if (c.Bool("clear", false)) pm.seams.clear();
                  om::SeamOptions so;
                  so.byPart = c.Bool("parts", true);
                  so.bySlot = c.Bool("slots", true);
                  so.sharpDegrees = (float)sharp;
                  so.creased = c.Bool("creased", true);
                  const om::SeamReport seams = om::MarkSeamsByPlace(pm, so);
                  om::UnwrapReport rep;
                  const bool unwrap = c.Bool("unwrap", true);
                  if (unwrap) {
                      om::UnwrapOptions opt;
                      opt.margin = (float)margin;
                      if (g->transform) {   // down and back of the world, in the object's own axes
                          opt.hiddenDown = g->transform->InverseTransformDirection(Vec3{0, -1, 0});
                          opt.hiddenBack = g->transform->InverseTransformDirection(Vec3{0, 0, -1});
                      }
                      if (!om::Unwrap(pm, {}, opt, &rep)) return Result::Fail(code::Failed, "There was nothing to flatten.");
                  }
                  om::ReplaceWithPoly(mr->mesh, pm);
                  MeshChanged(mr, g);
                  Value out = Value::Obj().Set("seams", Value::Obj().Set("parts", Value::Num(seams.part)).Set("slots", Value::Num(seams.slot))
                                                         .Set("sharp", Value::Num(seams.sharp)).Set("creased", Value::Num(seams.creased)).Set("total", Value::Num(seams.Total())));
                  out.Set("islands", Value::Num(rep.islands)).Set("split", Value::Num(rep.split)).Set("turned", Value::Num(rep.rotated)).Set("before", std::move(before));
                  out.Set("after", unwrap || hadWrap ? quality(pm) : Value());
                  return Result::Ok(std::move(out));
              }, {code::NotFound, code::InvalidParams, code::Failed, code::Refused}));
}

} // namespace oked::automation
