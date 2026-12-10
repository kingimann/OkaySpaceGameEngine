// The engine registry (okay/Automation/EngineRegistry.hpp): one document built from the live tables. Every section runs
// the code that already knows the answer (the command table, component.types / component.describe, the Okay API table,
// world::Kinds, scene.environment's field table, the asset type table), so nothing is described twice. Our own code.
#include "okay/Automation/EngineRegistry.hpp"

#include "okay/Core/ImportSettings.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Physics/PhysicsMaterialAsset.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/WorldBuild.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/ScriptApiRegistry.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace okay::automation {

using json::Value;

namespace detail {
json::Value EnvironmentFieldsJson();   // WorldCommands.cpp: scene.environment's own field table
}

namespace {

/// A host with an empty scene, for the commands that describe types (they need a scene to exist, not to hold anything).
class ScratchHost : public Host {
public:
    ScratchHost() : m_scene("Registry") {}
    Scene* scene() override { return &m_scene; }
    std::string kind() const override { return "registry"; }

private:
    Scene m_scene;
};

bool IsOp(const Command& c) { return c.name.rfind("op.", 0) == 0 && c.name != "op.list" && c.name != "op.run"; }

Value Num2(float v) { return Value::Num(std::isfinite(v) ? std::round((double)v * 100.0) / 100.0 : 0.0); }
Value Size3(const Vec3& v) { Value a = Value::Arr(); a.Push(Num2(v.x)); a.Push(Num2(v.y)); a.Push(Num2(v.z)); return a; }

const char* ApiType(ScriptApiType t) {
    switch (t) {
    case ScriptApiType::Void: return "none";
    case ScriptApiType::Bool: return "bool";
    case ScriptApiType::Int: return "int";
    case ScriptApiType::Float: return "number";
    case ScriptApiType::String: return "text";
    case ScriptApiType::Vector3: return "vector";
    case ScriptApiType::Object: return "object";
    case ScriptApiType::List: return "list";
    case ScriptApiType::Any: return "any";
    }
    return "any";
}

Value About() {
    Value v = Value::Obj();
    v.Set("engine", Value::Str("OkayEngine"));
    v.Set("units", Value::Str("1 unit = 1 metre"));
    v.Set("axes", Value::Str("+Y is up; the ground is the XZ plane; a view with yaw 0 looks from +Z towards the target"));
    v.Set("rotation", Value::Str("Euler angles in degrees: [x, y, z]; y turns an object around the up axis"));
    v.Set("scale", Value::Str("1 = the shape's own size (kinds lists each shape's size in metres at scale 1)"));
    v.Set("pivot", Value::Str("ready-made nature, prop and structure shapes rest on y = 0 (pivot at the bottom); primitives such as cube and sphere have the pivot in the middle (kinds gives each one's lowest y as `bottom`)"));
    v.Set("colors", Value::Str("\"#rrggbb\", or [r, g, b] with parts from 0 to 1"));
    v.Set("objects", Value::Str("an object is named by its id (GUID), its path such as Village/House 3, or its name when only one object has it"));
    v.Set("vectors", Value::Str("[x, y, z] or {\"x\":..,\"y\":..,\"z\":..}"));
    v.Set("lookup", Value::Str("registry.get {section} lists a section; registry.get {section, name} gives one entry in full"));
    return v;
}

Value CommandsSection(const Registry& r, bool ops) {
    Value out = Value::Arr();
    for (const Command* c : r.List()) {
        if (IsOp(*c) != ops) continue;
        if (ops) {
            Value j = Value::Obj().Set("name", Value::Str(c->name)).Set("summary", Value::Str(c->summary));
            if (!c->aliasOf.empty()) j.Set("aliasOf", Value::Str(c->aliasOf));
            out.Push(std::move(j));
        } else {
            out.Push(Registry::Describe(*c));
        }
    }
    return out;
}

Value ComponentsSection(const Registry& r) {
    Value out = Value::Arr();
    ScratchHost host;
    const Result types = r.Run(host, "component.types", Value::Obj());
    const Value* list = types.ok ? types.data.Get("types") : nullptr;
    if (!list || !list->IsArray()) return out;
    for (const Value& t : list->array) {
        const Value* name = t.Get("name");
        if (!name || !name->IsString()) continue;
        const Result d = r.Run(host, "component.describe", Value::Obj().Set("type", Value::Str(name->string)));
        if (!d.ok) continue;
        Value j = d.data;
        if (const Value* add = t.Get("addable")) j.Set("addable", *add);
        out.Push(std::move(j));
    }
    return out;
}

Value ScriptApiSection() {
    Value out = Value::Arr();
    for (const ScriptApiEntry* e : okay::OkayApiEntries()) {
        if (!e) continue;
        Value j = Value::Obj().Set("name", Value::Str(e->area + "." + e->apiName)).Set("area", Value::Str(e->area));
        Value ps = Value::Arr();
        for (const ScriptApiParam& p : e->params) {
            Value pj = Value::Obj().Set("name", Value::Str(p.name)).Set("type", Value::Str(ApiType(p.type)));
            if (p.optional) pj.Set("optional", Value::Boolean(true));
            ps.Push(std::move(pj));
        }
        j.Set("params", std::move(ps)).Set("returns", Value::Str(ApiType(e->ret))).Set("doc", Value::Str(e->doc));
        out.Push(std::move(j));
    }
    // The events a script defines as functions (on_start, on_update(dt), on_click ...): the engine calls them by name.
    for (const okay::OkayApiHook& h : okay::OkayApiHooks()) {
        Value ps = Value::Arr();
        if (h.args && *h.args) ps.Push(Value::Obj().Set("name", Value::Str(h.args)).Set("type", Value::Str(std::string(h.args) == "dt" ? "number" : "object")));
        out.Push(Value::Obj().Set("name", Value::Str(std::string("hook.") + h.hook)).Set("area", Value::Str("hook")).Set("params", std::move(ps))
                     .Set("returns", Value::Str("none")).Set("doc", Value::Str(std::string("An event function the script defines: ") + h.doc)));
    }
    return out;
}

Value KindsSection() {
    Value out = Value::Arr();
    for (const world::Kind& k : world::Kinds()) {
        Value j = Value::Obj().Set("name", Value::Str(k.id)).Set("label", Value::Str(k.label)).Set("group", Value::Str(k.group));
        if (!k.mesh.empty()) j.Set("size", Size3(k.size)).Set("bottom", Num2(k.min.y));
        out.Push(std::move(j));
    }
    return out;
}

Value AssetKindsSection() {
    Value out = Value::Arr();
    for (int t = (int)AssetType::Texture; t <= (int)AssetType::Other; ++t) {
        const AssetType kind = (AssetType)t;
        Value ext = Value::Arr();
        for (const std::string& e : ExtensionsOfType(kind)) ext.Push(Value::Str(e));
        out.Push(Value::Obj().Set("name", Value::Str(AssetTypeName(kind))).Set("extensions", std::move(ext)));
    }
    return out;
}

Value MaterialsSection() {
    Value v = Value::Obj();
    v.Set("file", Value::Str(".okaymat: made and changed with material.create / material.set, given to objects with material.assign; an object without one is drawn with its Mesh Renderer colour"));
    v.Set("builtIn", Value::Arr());   // the engine ships no ready-made visual materials (see docs/design/claude_integration_audit.md)
    Value phys = Value::Arr();
    for (const std::string& n : PhysicsMaterials::PresetNames()) phys.Push(Value::Str(n));
    v.Set("physicsPresets", std::move(phys));
    return v;
}

const Value* NameOf(const Value& entry) {
    const Value* n = entry.Get("name");
    return n && n->IsString() ? n : nullptr;
}

}  // namespace

const std::vector<std::string>& EngineRegistrySections() {
    static const std::vector<std::string> k = {"about", "commands", "editorActions", "components", "scriptApi", "kinds", "environment", "assetKinds", "materials"};
    return k;
}

json::Value EngineRegistrySection(const Registry& r, const std::string& section) {
    if (section == "about") return About();
    if (section == "commands") return CommandsSection(r, false);
    if (section == "editorActions") return CommandsSection(r, true);
    if (section == "components") return ComponentsSection(r);
    if (section == "scriptApi") return ScriptApiSection();
    if (section == "kinds") return KindsSection();
    if (section == "environment") return detail::EnvironmentFieldsJson();
    if (section == "assetKinds") return AssetKindsSection();
    if (section == "materials") return MaterialsSection();
    return Value();
}

json::Value EngineRegistryJson(const Registry& r) {
    Value doc = Value::Obj();
    doc.Set("registry", Value::Num(kEngineRegistryVersion));
    doc.Set("generated", Value::Str("by tests/test_engine_registry.cpp --write from the engine's live tables; do not edit by hand"));
    Value names = Value::Arr();
    for (const std::string& s : EngineRegistrySections()) names.Push(Value::Str(s));
    doc.Set("sections", std::move(names));
    for (const std::string& s : EngineRegistrySections()) doc.Set(s, EngineRegistrySection(r, s));
    return doc;
}

json::Value EngineRegistryNames(const json::Value& doc) {
    Value out = Value::Obj();
    for (const std::string& s : EngineRegistrySections()) {
        const Value* sec = doc.Get(s);
        if (!sec || !sec->IsArray()) continue;
        Value names = Value::Arr();
        for (const Value& e : sec->array) if (const Value* n = NameOf(e)) names.Push(*n);
        out.Set(s, std::move(names));
    }
    return out;
}

std::vector<std::string> EngineRegistryMissing(const json::Value& live, const json::Value& stored) {
    std::vector<std::string> missing;
    const Value a = EngineRegistryNames(live), b = EngineRegistryNames(stored);
    for (const auto& kv : a.object) {
        const Value* have = b.Get(kv.first);
        std::vector<std::string> known;
        if (have && have->IsArray()) for (const Value& n : have->array) known.push_back(n.string);
        std::sort(known.begin(), known.end());
        for (const Value& n : kv.second.array)
            if (!std::binary_search(known.begin(), known.end(), n.string)) missing.push_back(kv.first + ": " + n.string);
    }
    return missing;
}

std::string EngineRegistrySummary(const Registry& r) {
    auto has = [&](const char* name) { return r.Find(name) != nullptr; };
    auto tool = [](const char* name) { std::string s = name; for (char& c : s) if (c == '.') c = '_'; return s; };
    std::string s;
    s += "World facts: 1 unit = 1 metre, +Y is up, the ground is the XZ plane, rotations are Euler degrees [x, y, z] (y turns around the up axis), "
         "a scale of 1 is a shape's own size, colours are \"#rrggbb\". Objects are named by id, a path such as Village/House 3, or a unique name.\n";
    // The shapes with their real sizes (width x height x depth in metres), so nothing is placed blind.
    std::string group;
    s += "Ready-made shapes (kind: w x h x d at scale 1):";
    for (const world::Kind& k : world::Kinds()) {
        if (k.mesh.empty()) continue;
        if (k.group != group) { group = k.group; s += "\n- " + group + ":"; }
        char buf[96];
        std::snprintf(buf, sizeof buf, " %s %.1fx%.1fx%.1f,", k.id.c_str(), (double)k.size.x, (double)k.size.y, (double)k.size.z);
        s += buf;
    }
    if (!s.empty() && s.back() == ',') s.pop_back();
    s += "\nNature, prop and structure shapes stand on y = 0 (pivot at the bottom); primitives have the pivot in the middle. Also: light:directional, light:point, light:spot, empty, and the project's prefab files";
    if (has("object.kinds")) s += " (" + tool("object.kinds") + " lists them)";
    s += ".\n";
    if (has("world.place")) {
        s += "Building a level: place many things per call with " + tool("world.place") + " (items with kind, name, position, rotation, scale, color; onGround rests them on the ground; group them under a parent). "
             "Do not create objects one at a time and do not leave shapes grey: give each a colour that fits it.";
        if (has("world.terrain")) s += " Make the land with " + tool("world.terrain") + " (hills, mountains, islands ... from a seed, with erosion and terraces) and water with " + tool("world.water") + ";";
        if (has("terrain.stroke")) s += " sculpt details with " + tool("terrain.stroke") + ";";
        if (has("world.road")) s += " lay roads and paths with " + tool("world.road") + " (they follow the ground), line them with houses using " + tool("world.street") + " (doors face the road) or make one building with " + tool("world.building") + ";";
        if (has("world.scatter")) s += " plant forests with " + tool("world.scatter") + " (thousands of plants in one layer, kept off roads, buildings and water);";
        if (has("world.ground")) s += " ask " + tool("world.ground") + " for heights before placing on a terrain.";
        if (has("scene.environment")) s += " Set the sky, fog and base light with " + tool("scene.environment") + "; the sun is a directional Light (turn it to move shadows).";
        if (has("world.build")) s += " Put a whole plan into one " + tool("world.build") + " call (up to 40 steps, one undo step).";
        s += "\n";
    }
    if (has("world.check")) {
        s += "Always check your work: " + tool("world.objects") + " reads the scene back as rows (use it, not " + tool("scene.hierarchy") + ", on a big scene); " + tool("world.check")
             + " finds floating, sunk and overlapping things, buildings on slopes, things under water and trees or houses on roads; " + tool("world.fix") + " settles the floating and sunk ones.";
        if (has("world.lighting")) s += " " + tool("world.lighting") + " says how the scene is lit and what to change.";
        if (has("view.set") && has("viewport.screenshot"))
            s += " Then look: " + tool("view.set") + " frames the scene or one object (side corner, top, front ...), and " + tool("viewport.screenshot")
                 + " with frame and side returns the picture to you. Look from the top and from a corner, fix what looks wrong (gaps, clutter, things that are too big or small, dull light), and look again. Stop when the check is clean and the pictures look right.";
        s += "\n";
    }
    if (has("registry.get"))
        s += "Look things up instead of guessing: " + tool("registry.get") + " with section commands, components (every property with its range and unit), kinds, environment, scriptApi, assetKinds or editorActions; add name for one entry in full.";
    if (has("script.run")) s += " For repeated or computed placement, " + tool("script.run") + " runs a script with loops and maths (automation_call reaches every command).";
    s += "\n";
    if (has("model.build") && has("model.measure")) {
        // Modeling things people recognise: block out, measure against the real thing, look, refine.
        s += "Making a thing (a chair, a car, a lamp): first try " + tool("model.template.make") + " with the plain word as template (chair, table, sofa, bed, desk, car, truck, bus, tree, bush, rock, house, barn, street lamp, crate, barrel, person, dog; table lamp, bench, stool, mug, bottle, vase are built from parts) and change its settings with " + tool("model.template.set") + ". "
             "For anything else, block it out with " + tool("model.build") + ": parts with real sizes in metres (a chair seat is about 0.45 m high, a table top 0.75 m, a door 2 m, a car 4.5 x 1.8 x 1.5 m), each placed by the middle of its box from the model's foot (+y up, the front faces +z), each part its own colour; round parts use cylinder, sphere, cone, a lathe profile (a vase, a lamp shade, a bottle) or a pipe along points (a handle), flat outlines are pushed into depth, and model.apply steps bevel, taper, bend or combine. "
             "Then check proportions with " + tool("model.measure") + " and as (the real thing's usual sizes, parts that float or stand apart), fix the numbers, and look with " + tool("viewport.screenshot") + " {frame: the model, sides: [front, right, top, corner]}: one picture from four sides. Refine until the sizes are plausible, nothing floats, and it reads as the thing from every side.\n";
    }
    if (has("script.write") && has("script.check")) {
        // Game scripts: the write - check - play - read - fix loop, and the API the scripts are written against.
        s += "Game scripts (what the objects do when the game plays): write the file with " + tool("script.write") + " (OkayScript .okay first; .lua and .js work the same way), "
             "put it on an object with " + tool("script.attach") + ", and fix every error that " + tool("script.check") + " (or the write's own answer) reports, by line and column, with " + tool("script.edit") + ". ";
        if (has("play.test")) s += "Then run it with " + tool("play.test") + " (frames or seconds, keys, clicks on objects, watch objects): read its errors, warnings and output, compare the watched objects with what should happen, fix, and run again. Stop when it compiles, runs with no errors and does what was asked. ";
        s += "An OkayScript script is top-level variables and event functions: function on_start() { }, function on_update(dt) { }, function on_click() { }; "
             "calls are Okay.<Area>.<name>(arguments, target), the target (last) left out means the script's own object, vectors are vec3(x, y, z), Okay.log(text) prints. Events:";
        for (const okay::OkayApiHook& h : okay::OkayApiHooks()) s += std::string(" ") + h.hook + (h.args && *h.args ? std::string("(") + h.args + ")" : std::string()) + ",";
        if (s.back() == ',') s.pop_back();
        s += ". Areas: ";
        std::vector<std::string> areas;
        for (const ScriptApiEntry* e : okay::OkayApiEntries())
            if (e && std::find(areas.begin(), areas.end(), e->area) == areas.end()) areas.push_back(e->area);
        for (std::size_t i = 0; i < areas.size(); ++i) s += (i ? ", " : "") + areas[i];
        s += ". Only call functions that exist: " + tool("registry.get") + " {section: scriptApi, filter: \"Transform.\"} lists an area's calls with their arguments (for example Transform.turn_by(degrees), UI.set_color(color)); never use names from other engines.\n";
    }
    return s;
}

// ---- registry.get ------------------------------------------------------------------------------------------------------

namespace detail {
void RegisterRegistryCommands(Registry& r) {
    // The Agent's system prompt and the MCP server's instructions read the summary through the table (Registry::WorldNotes).
    r.SetWorldNotes(&EngineRegistrySummary);
    r.Add(MakeCommand("registry.get", "Look up what the engine can do without reading its source: the engine registry. With no section: the sections and how many entries each has. With a section: its entries' names (and a short line each). With a section and a name: that entry in full (a command's JSON Schema, a component's properties with ranges and units, a shape's size).",
              {ArgChoice("section", EngineRegistrySections(), "about, commands, editorActions, components, scriptApi, kinds, environment, assetKinds or materials.", nullptr),
               Arg("name", ParamType::String, "One entry of the section, such as \"world.place\" or \"Light\" or \"mesh:Tree\"."),
               Arg("filter", ParamType::String, "Only entries whose name contains this (any case)."),
               ArgDefault("full", ParamType::Boolean, "The section's entries in full instead of names with a short line (can be very long).", Value::Boolean(false))},
              "{registry, sections: [{name, entries}]} or {section, count, entries: [{name, about}]} (names: [text] when there are over 40) or {section, entry}", 0, [&r](Call& c) {
                  if (!c.Has("section")) {
                      Value secs = Value::Arr();
                      for (const std::string& s : EngineRegistrySections()) {
                          const Value sec = EngineRegistrySection(r, s);
                          secs.Push(Value::Obj().Set("name", Value::Str(s)).Set("entries", Value::Num(sec.IsArray() ? (double)sec.array.size() : (double)sec.object.size())));
                      }
                      return Result::Ok(Value::Obj().Set("registry", Value::Num(kEngineRegistryVersion)).Set("sections", std::move(secs)));
                  }
                  const std::string section = c.Str("section");
                  Value sec = EngineRegistrySection(r, section);
                  if (!sec.IsArray()) return Result::Ok(Value::Obj().Set("section", Value::Str(section)).Set("entry", std::move(sec)));
                  auto low = [](const std::string& t) { return str::LowerAscii(t); };
                  if (c.Has("name")) {
                      const std::string want = low(c.Str("name"));
                      std::string flat = want;
                      for (char& ch : flat) if (ch == '_') ch = '.';   // a tool name (world_place) names its command too
                      for (Value& e : sec.array)
                          if (const Value* n = NameOf(e)) if (low(n->string) == want || low(n->string) == flat) return Result::Ok(Value::Obj().Set("section", Value::Str(section)).Set("entry", std::move(e)));
                      return Result::Fail(code::NotFound, "The " + section + " section has no entry called '" + c.Str("name") + "' (leave name out to list them).");
                  }
                  const std::string filter = low(c.Str("filter"));
                  const bool full = c.Bool("full", false);
                  Value entries = Value::Arr();
                  for (Value& e : sec.array) {
                      const Value* n = NameOf(e);
                      if (!n || (!filter.empty() && low(n->string).find(filter) == std::string::npos)) continue;
                      if (full) { entries.Push(std::move(e)); continue; }
                      Value row = Value::Obj().Set("name", *n);
                      for (const char* key : {"summary", "doc", "description", "label", "category", "group"})
                          if (const Value* about = e.Get(key)) if (about->IsString() && !about->string.empty()) { row.Set("about", Value::Str(about->string.substr(0, 140))); break; }
                      if (const Value* size = e.Get("size")) row.Set("size", *size);
                      entries.Push(std::move(row));
                  }
                  const double n = (double)entries.array.size();
                  // A long list is names only (a filter narrows it to entries with their short line): it must fit in a reply.
                  if (!full && entries.array.size() > 40) {
                      Value names = Value::Arr();
                      for (const Value& e : entries.array) names.Push(*e.Get("name"));
                      return Result::Ok(Value::Obj().Set("section", Value::Str(section)).Set("count", Value::Num(n)).Set("names", std::move(names))
                                            .Set("note", Value::Str("names only: pass filter for short lines, or name for one entry in full")));
                  }
                  return Result::Ok(Value::Obj().Set("section", Value::Str(section)).Set("count", Value::Num(n)).Set("entries", std::move(entries)));
              }, {code::NotFound}));
}
} // namespace detail

} // namespace okay::automation
