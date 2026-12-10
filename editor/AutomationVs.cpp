// Automation: the visual script graph commands (vs.*). They edit .okayvs files through the Visual Script editor's own
// model (VisualScriptModel.hpp: VsEditGraph load / add / linkExec / linkData / removeNode / toText, the node table
// Registry(), the pin types VsOutPinType / VsInPinType with PinCompatible and ConversionHint), and check them with the
// graph checker the Problems button runs (okay::vs::ValidateGraphText). Every edit is one step of the editor's undo
// history, carried as a file edit (EditorState::AttachUndoFiles), so Undo puts the file back. The phone's logic editor (the
// OkaySpace app, rust/src/launcher_app/editor/logic.rs) works only through these: vs.attach gives an object its graph,
// vs.inspect with details is what it draws (titles, plain sentences, badges, plugs, typed values, problems), vs.palette is
// the Add Block list's topics and search (the Visual Script app's rules: VsPlaceForNode, VsMatchScore, VsNodeHelp), vs.recipes
// and vs.add_recipe the one-click recipes (VsRecipes, VsInsertRecipe, VsAddTemplateComponents), vs.duplicate and
// vs.disconnect a block's menu, and vs.build OkayBuilder's guided scripts made from a setup (docs/design/okaybuilder.md). Our own code.
#include "AutomationEditor.hpp"
#include "VisualScriptModel.hpp"

#include "okay/Components/AudioSource.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Physics/Collider2D.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody2D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/VisualScript/Builder/OkayBuilder.hpp"   // vs.build: OkayBuilder's rules, resolver, writer and gate
#include "okay/VisualScript/VsNodeRegistry.hpp"   // VsNodeSuppressed: blocks the Add Block list never offers
#include "okay/VisualScript/VsTypes.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>

namespace oked::automation {

using okay::automation::Call;
using okay::automation::Command;
using okay::automation::Param;
using okay::automation::ParamType;
using okay::automation::Registry;
using okay::automation::Result;
using okay::json::Value;
namespace code = okay::automation::code;
namespace flag = okay::automation::flag;
using okay::editor::EditorState;
namespace vsed = okay::editor::vsed;
using vsed::VsDef;
using vsed::VsEditGraph;
using vsed::VsEditNode;
using vsed::VsExecLink;
using vsed::VsDataLink;

namespace {

namespace fs = std::filesystem;

const Param kGraph = okay::automation::Arg("graph", ParamType::String, "The .okayvs file (absolute, or inside the project or its Assets folder).", true);

/// The graph file a parameter names (a new one goes in the project's Assets).
std::string GraphPath(Call& c, EditorState& ed) { return ProjectFile(ed, c.Str("graph"), true); }

/// The graph file a command names, read and loaded. False with `fail` (not_found) when there is none.
bool ReadGraph(Call& c, EditorState& ed, std::string& path, std::string& text, VsEditGraph& g, Result& fail) {
    path = GraphPath(c, ed);
    if (!EditorState::ReadTextFile(path, text)) { fail = Result::Fail(code::NotFound, "There is no graph file " + path + "."); return false; }
    g.fromText(text);
    return true;
}

Value IssuesJson(const std::string& text, const std::string& baseDir, int* errors) {
    Value out = Value::Arr();
    int n = 0;
    for (const okay::vs::VsIssue& i : okay::vs::ValidateGraphText(text, baseDir)) {
        if (i.severity == 0) ++n;
        out.Push(Value::Obj().Set("severity", Value::Str(i.severity == 0 ? "error" : "warning")).Set("node", Value::Num(i.node))
                     .Set("pin", Value::Num(i.pin)).Set("message", Value::Str(i.message)));
    }
    if (errors) *errors = n;
    return out;
}

/// A colour (0xAABBGGRR, as the canvas packs it) as a number.
Value Colour(unsigned c) { return Value::Num((double)c); }

/// What a value field is, so a phone shows the right keyboard or picker: "number", "text", "key", "choice" (with `choices`,
/// "Label~value|..."), "object" (an object's name). A Quick block's field says it; else the plug's type.
Value FieldKind(const VsEditNode& n, int pin, okay::vs::PinType type) {
    Value k = Value::Obj();
    if (const okay::vs::QuickBlock* qb = okay::vs::FindQuickBlock(n.type)) {
        const std::vector<okay::vs::QbField> fields = okay::vs::QbAllFields(*qb);
        if (pin >= 0 && pin < (int)fields.size()) {
            const okay::vs::QbField& f = fields[(std::size_t)pin];
            const char* kind = "text";
            switch (f.kind) {
                case okay::vs::QbKind::Number: kind = "number"; break;
                case okay::vs::QbKind::Key: kind = "key"; break;
                case okay::vs::QbKind::Object: kind = "object"; break;
                case okay::vs::QbKind::Choice: case okay::vs::QbKind::Preset: kind = "choice"; break;
                default: break;
            }
            k.Set("kind", Value::Str(kind));
            if (f.choices && *f.choices) k.Set("choices", Value::Str(f.choices));
            return k;
        }
    }
    using okay::vs::PinType;
    k.Set("kind", Value::Str(type == PinType::Number ? "number" : type == PinType::Bool ? "choice" : type == PinType::Object ? "object" : "text"));
    if (type == PinType::Bool) k.Set("choices", Value::Str("yes~true|no~false"));
    return k;
}

/// What the phone's canvas draws for one block (vs.inspect with details): its title, header colour, badge (Ready, Needs input,
/// Error) with the plain sentence or what it needs, its first problem, its setting, and every plug with its label, colour and
/// typed value. The same model calls the Visual Script app's canvas makes (shared/VisualScriptAppCanvas.cpp).
void DetailsJson(const VsEditGraph& g, const std::vector<okay::vs::VsIssue>& issues, const VsEditNode& n, const VsDef& d, Value& j) {
    j.Set("title", Value::Str(vsed::VsNodeTitle(n, d))).Set("color", Colour(vsed::CatColor(d.cat)));
    std::string miss;
    const vsed::VsReady ready = vsed::VsBlockReadiness(g, issues, n, d, miss);
    j.Set("badge", Value::Str(ready == vsed::VsReady::Missing ? "Needs input" : vsed::VsReadyName(ready)));
    j.Set("sentence", Value::Str(ready == vsed::VsReady::Missing && !miss.empty() ? miss : vsed::VsPlainLineCached(d)));
    for (const okay::vs::VsIssue& is : issues)
        if (is.node == n.id && is.severity == 0) { j.Set("problem", Value::Str(is.message)); break; }
    if (d.param) {
        const char* kind = d.param == 2 ? "compare" : vsed::IsKeyNode(n.type) ? "key" : "text";
        std::string shown = (d.param >= 3 && d.param <= 5) ? vsed::VsStepLine(n) : n.arg;
        if (vsed::IsKeyNode(n.type) && !n.arg.empty()) shown = "Key: " + vsed::VsKeyLabel(n.arg);
        j.Set("setting", Value::Obj().Set("kind", Value::Str(kind)).Set("shown", Value::Str(shown))
                             .Set("hint", Value::Str(d.paramHint ? d.paramHint : "")).Set("editable", Value::Boolean(d.param <= 2)));
    }
    j.Set("execIn", Value::Boolean(d.execIn));
    Value execOut = Value::Arr(), ins = Value::Arr(), outs = Value::Arr();
    for (const char* l : d.execOut) execOut.Push(Value::Str(l ? l : ""));
    for (int i = 0; i < (int)d.dataIn.size(); ++i) {
        const okay::vs::PinType t = vsed::VsInPinType(g, n.id, i);
        const auto pd = n.pinDefault.find(i);
        Value in = Value::Obj().Set("label", Value::Str(d.dataIn[(std::size_t)i] ? d.dataIn[(std::size_t)i] : ""))
                       .Set("type", Value::Str(okay::vs::PinTypeName(t))).Set("color", Colour(vsed::VsPinColor(t)))
                       .Set("wired", Value::Boolean(vsed::VsInputWired(g, n.id, i)))
                       .Set("value", Value::Str(pd != n.pinDefault.end() ? pd->second : std::string()))
                       .Set("needed", Value::Boolean(vsed::VsPinNeedsInput(d, i) && !vsed::VsPinFilled(g, n, i)));
        const Value k = FieldKind(n, i, t);
        for (const auto& kv : k.object) in.Set(kv.first, kv.second);
        ins.Push(std::move(in));
    }
    for (int i = 0; i < (int)d.dataOut.size(); ++i) {
        const okay::vs::PinType t = vsed::VsOutPinType(g, n.id, i);
        outs.Push(Value::Obj().Set("label", Value::Str(d.dataOut[(std::size_t)i] ? d.dataOut[(std::size_t)i] : ""))
                      .Set("type", Value::Str(okay::vs::PinTypeName(t))).Set("color", Colour(vsed::VsPinColor(t))));
    }
    j.Set("execOut", std::move(execOut)).Set("inputs", std::move(ins)).Set("outputs", std::move(outs));
}

Value GraphJson(const VsEditGraph& g, const std::vector<okay::vs::VsIssue>* details = nullptr) {
    Value nodes = Value::Arr();
    for (const VsEditNode& n : g.nodes) {
        Value j = Value::Obj().Set("id", Value::Num(n.id)).Set("type", Value::Str(n.type)).Set("arg", Value::Str(n.arg))
                      .Set("x", Value::Num(n.x)).Set("y", Value::Num(n.y));
        if (const VsDef* d = vsed::VsDefFor(g, n)) {
            j.Set("title", Value::Str(d->title ? d->title : ""));
            if (details) DetailsJson(g, *details, n, *d, j);
        }
        if (!n.pinDefault.empty()) {
            Value pd = Value::Obj();
            for (const auto& kv : n.pinDefault) pd.Set(std::to_string(kv.first), Value::Str(kv.second));
            j.Set("pinDefaults", std::move(pd));
        }
        nodes.Push(std::move(j));
    }
    Value exec = Value::Arr(), data = Value::Arr(), vars = Value::Arr();
    for (const VsExecLink& l : g.execLinks) exec.Push(Value::Obj().Set("from", Value::Num(l.from)).Set("pin", Value::Num(l.pin)).Set("to", Value::Num(l.to)));
    for (const VsDataLink& l : g.dataLinks)
        data.Push(Value::Obj().Set("from", Value::Num(l.producer)).Set("pin", Value::Num(l.outPin)).Set("to", Value::Num(l.consumer)).Set("toPin", Value::Num(l.inPin)));
    for (const auto& v : g.vars)
        vars.Push(Value::Obj().Set("name", Value::Str(v.name)).Set("type", Value::Str(v.type)).Set("scope", Value::Str(v.scope)).Set("value", Value::Str(v.value)));
    return Value::Obj().Set("nodes", std::move(nodes)).Set("exec", std::move(exec)).Set("data", std::move(data)).Set("variables", std::move(vars));
}

Value DefJson(const VsDef& d) {
    auto list = [](const std::vector<const char*>& v) { Value a = Value::Arr(); for (const char* s : v) a.Push(Value::Str(s ? s : "")); return a; };
    Value j = Value::Obj().Set("type", Value::Str(d.type)).Set("title", Value::Str(d.title ? d.title : "")).Set("execIn", Value::Boolean(d.execIn))
                  .Set("execOut", list(d.execOut)).Set("dataIn", list(d.dataIn)).Set("dataOut", list(d.dataOut));
    if (d.param) j.Set("arg", Value::Str(d.paramHint ? d.paramHint : (d.param == 2 ? "comparison" : "text")));
    return j;
}

/// Load the graph, let `edit` change it, write it back as one undo step of the editor (the file's old text kept).
Result EditGraph(Call& c, EditorState& ed, bool create, const std::function<Result(VsEditGraph&)>& edit) {
    const std::string path = GraphPath(c, ed);
    std::error_code ec;
    const bool existed = fs::exists(fs::u8path(path), ec);
    if (!existed && !create) return Result::Fail(code::NotFound, "There is no graph file " + path + " (vs.create makes one).");
    if (existed && create) return Result::Fail(code::Refused, "The graph " + path + " already exists.");
    std::string before;
    if (existed && !EditorState::ReadTextFile(path, before)) return Result::Fail(code::Failed, "The graph " + path + " cannot be read.");
    VsEditGraph g;
    if (existed) g.fromText(before);
    Result r = edit(g);
    if (!r.ok) return r;
    const std::string after = g.toText();
    if (existed && after == before) { r.data.Set("changed", Value::Boolean(false)); return r; }
    fs::create_directories(fs::u8path(path).parent_path(), ec);
    if (!g.save(path)) return Result::Fail(code::Failed, "The graph could not be written to " + path + ".");
    EditorState::FileEdit fe;
    fe.path = path;
    fe.hadBefore = existed;
    fe.before = before;
    fe.after = after;
    ed.AttachUndoFiles({fe});
    // The objects that run this file run the new text, in the same undo step (the scene keeps each graph's text too, so Undo
    // puts both back, and Play runs what the file holds), as the Visual Script window's Save does (PublishOpenGraph).
    const fs::path same = fs::weakly_canonical(fs::u8path(path), ec);
    for (const auto& up : ed.scene().Objects())
        for (okay::VisualScriptComponent* vc : up->GetComponents<okay::VisualScriptComponent>()) {
            std::error_code e2;
            if (!vc->Path().empty() && fs::weakly_canonical(fs::u8path(vc->Path()), e2) == same) vc->Reload();
        }
    int errors = 0;
    r.data.Set("graph", Value::Str(path)).Set("changed", Value::Boolean(true));
    r.data.Set("issues", IssuesJson(after, ed.projectDir().empty() ? fs::u8path(path).parent_path().string() : ed.projectDir(), &errors));
    r.data.Set("errors", Value::Num(errors));
    return r;
}

/// The object an OkayBuilder command names (none when not given) and its parts in OkayBuilder's words (the one part table). False,
/// with `fail`, when the scene has no such object.
bool BuilderObject(Call& c, EditorState& ed, okay::GameObject*& go, std::set<std::string>& has, Result& fail) {
    go = nullptr;
    has.clear();
    if (!c.Has("object")) return true;
    okay::automation::Error err;
    go = okay::automation::FindObject(ed.scene(), c.Str("object"), err);
    if (!go) { fail = okay::automation::Fail(err); return false; }
    has = okay::vs::builder::PartsOn(*go);
    return true;
}
/// OkayBuilder's parts an object lacks, added to it (the one part table). Called inside the command, so the object's change is in the
/// same undo step as the graph file: Undo takes both back. The names added.
Value AddMissingParts(okay::GameObject* go, const std::vector<std::string>& parts, const std::set<std::string>& has) {
    Value added = Value::Arr();
    if (go)
        for (const std::string& p : parts)
            if (!has.count(p) && okay::vs::builder::AddPart(*go, p)) added.Push(Value::Str(p));
    return added;
}
/// An OkayBuilder refusal: nothing was changed, with every problem in plain words.
Result BuilderRefused(const std::vector<okay::vs::builder::Problem>& problems) {
    Value ps = Value::Arr();
    std::string words;
    for (const auto& p : problems) {
        ps.Push(Value::Obj().Set("code", Value::Str(p.code)).Set("message", Value::Str(p.message)).Set("section", Value::Str(p.section)));
        words += (words.empty() ? "" : " ") + p.message;
    }
    return Result::Fail(code::Refused, "Nothing was changed: " + words, Value::Obj().Set("problems", std::move(ps)));
}

/// One wire, checked as the canvas checks it: a flow wire (exec: `from`'s flow output `pin` to `to`) or a data wire (`from`'s
/// output `pin` into `to`'s input `toPin`, refused when the types cannot fit, with the conversion to use). vs.connect and
/// vs.generate both wire through here.
Result Wire(VsEditGraph& g, const std::string& kind, int from, int pin, int to, int toPin) {
    const VsEditNode* a = g.find(from);
    const VsEditNode* b = g.find(to);
    if (!a || !b) return Result::Fail(code::NotFound, "The graph has no node " + std::to_string(!a ? from : to) + ".");
    if (from == to) return Result::Fail(code::Refused, "A node cannot be wired to itself.");
    const VsDef* da = vsed::VsDefFor(g, *a);
    const VsDef* db = vsed::VsDefFor(g, *b);
    if (kind == "exec") {
        if (!da || pin < 0 || pin >= (int)da->execOut.size()) return Result::Fail(code::Refused, a->type + " has no flow output " + std::to_string(pin) + ".");
        if (!db || !db->execIn) return Result::Fail(code::Refused, b->type + " takes no flow input.");
        g.linkExec(from, pin, to);
    } else {
        if (!da || pin < 0 || pin >= (int)da->dataOut.size()) return Result::Fail(code::Refused, a->type + " has no data output " + std::to_string(pin) + ".");
        if (!db || toPin < 0 || toPin >= (int)db->dataIn.size()) return Result::Fail(code::Refused, b->type + " has no data input " + std::to_string(toPin) + ".");
        const okay::vs::PinType out = vsed::VsOutPinType(g, from, pin), in = vsed::VsInPinType(g, to, toPin);
        if (!okay::vs::PinCompatible(out, in)) {
            const std::string hint = okay::vs::ConversionHint(out, in);
            return Result::Fail(code::Refused, std::string("A ") + okay::vs::PinTypeName(out) + " cannot go into a " + okay::vs::PinTypeName(in) + " input." + (hint.empty() ? "" : " " + hint));
        }
        g.linkData(to, toPin, from, pin);
    }
    return Result::Ok();
}

/// A pin named by its number or by its label on the block (any letter case): its index in `labels`, -1 when none fits.
int PinIndex(const std::vector<const char*>& labels, const Value& v) {
    if (v.IsNumber()) return v.number >= 0 && v.number < (double)labels.size() ? (int)v.number : -1;
    if (!v.IsString()) return -1;
    auto low = [](std::string s) { for (char& ch : s) ch = (char)std::tolower((unsigned char)ch); return s; };
    for (std::size_t i = 0; i < labels.size(); ++i) if (labels[i] && low(labels[i]) == low(v.string)) return (int)i;
    return -1;
}

/// Lay out blocks in columns along the flow (the editor's Arrange, VsArrangeBlocks) with OkayBuilder's estimate of each
/// block's size, so no window is needed. How many blocks moved.
int ArrangeHeadless(VsEditGraph& g, const std::set<int>& ids) {
    return okay::vs::VsArrangeBlocks(g, ids, [&](const VsEditNode& n) {
        const auto wh = okay::vs::builder::EstimatedBlockSize(g, n.id);
        return okay::vs::VsBlockSize{wh.first, wh.second};
    });
}

/// vs.generate: a whole graph (or a part beside what is there) from a list of blocks with local names and the wires
/// between them, all checked before anything is written.
Result Generate(Call& c, VsEditGraph& g, const std::string& base) {
    if (c.Bool("replace", false)) g = VsEditGraph();
    float y0 = 40.0f;
    for (const VsEditNode& n : g.nodes) y0 = std::max(y0, n.y + 160.0f);
    std::map<std::string, int> local;
    std::set<int> made;
    const Value* nodes = c.Get("nodes");
    int k = 0;
    for (const Value& spec : nodes->array) {
        const std::string where = "nodes[" + std::to_string(k++) + "]";
        const Value* id = spec.Get("id");
        const Value* type = spec.Get("type");
        if (!id || !id->IsString() || id->string.empty()) return Result::Fail(code::InvalidParams, where + " needs an id (a name for it in this call).");
        if (!type || !type->IsString()) return Result::Fail(code::InvalidParams, where + " needs a type (vs.node_types lists them).");
        if (local.count(id->string)) return Result::Fail(code::InvalidParams, "Two blocks are called '" + id->string + "'.");
        if (!vsed::FindDef(type->string)) return Result::Fail(code::NotFound, where + ": there is no block type '" + type->string + "' (vs.node_types lists them).");
        const int nid = g.add(type->string, 40.0f + 260.0f * (float)(made.size() % 6), y0 + 140.0f * (float)(made.size() / 6));
        local[id->string] = nid;
        made.insert(nid);
        VsEditNode* n = g.find(nid);
        if (const Value* arg = spec.Get("arg")) n->arg = arg->IsString() ? arg->string : okay::json::Write(*arg);
        if (const Value* vals = spec.Get("values")) {
            const VsDef* d = vsed::VsDefFor(g, *n);
            for (const auto& kv : vals->object) {
                const Value key = !kv.first.empty() && std::isdigit((unsigned char)kv.first[0]) ? Value::Num(std::atof(kv.first.c_str())) : Value::Str(kv.first);
                const int pin = d ? PinIndex(d->dataIn, key) : -1;
                if (pin < 0) return Result::Fail(code::InvalidParams, "Block '" + id->string + "' (" + type->string + ") has no input '" + kv.first + "'.");
                n->pinDefault[pin] = kv.second.IsString() ? kv.second.string : okay::json::Write(kv.second);
            }
        }
    }
    auto nodeOf = [&](const Value* v, int& out) {
        if (!v) return false;
        if (v->IsString()) { auto it = local.find(v->string); if (it == local.end()) return false; out = it->second; return true; }
        if (v->IsNumber() && g.find((int)v->number)) { out = (int)v->number; return true; }
        return false;
    };
    int wires = 0;
    k = 0;
    if (const Value* ws = c.Get("wires"))
        for (const Value& w : ws->array) {
            const std::string where = "wires[" + std::to_string(k++) + "]";
            int from = -1, to = -1;
            if (!nodeOf(w.Get("from"), from) || !nodeOf(w.Get("to"), to))
                return Result::Fail(code::InvalidParams, where + ": from and to must name blocks of this call (their id) or of the graph (their number).");
            const VsDef* da = vsed::VsDefFor(g, *g.find(from));
            const VsDef* db = vsed::VsDefFor(g, *g.find(to));
            const std::string kind = w.Get("kind") && w.Get("kind")->IsString() ? w.Get("kind")->string : w.Get("toPin") ? "data" : "exec";
            if (kind != "exec" && kind != "data") return Result::Fail(code::InvalidParams, where + ": kind must be exec or data.");
            const Value pinV = w.Get("pin") ? *w.Get("pin") : Value::Num(0);
            const Value toPinV = w.Get("toPin") ? *w.Get("toPin") : Value::Num(0);
            const int pin = da ? PinIndex(kind == "exec" ? da->execOut : da->dataOut, pinV) : -1;
            const int toPin = kind == "data" && db ? PinIndex(db->dataIn, toPinV) : 0;
            if (pin < 0 || toPin < 0)
                return Result::Fail(code::Refused, where + ": " + (pin < 0 ? g.find(from)->type + " has no " + (kind == "exec" ? "flow" : "data") + " output " + okay::json::Write(pinV)
                                                                     : g.find(to)->type + " has no data input " + okay::json::Write(toPinV)) + ".");
            Result r = Wire(g, kind, from, pin, to, toPin);
            if (!r.ok) { r.error.message = where + ": " + r.error.message; return r; }
            ++wires;
        }
    if (c.Bool("layout", true)) ArrangeHeadless(g, made);
    // The graph checker on the result: errors on the new blocks refuse the whole call (nothing is written).
    Value problems = Value::Arr();
    int errors = 0;
    for (const okay::vs::VsIssue& i : okay::vs::ValidateGraphText(g.toText(), base)) {
        if (i.severity != 0 || !made.count(i.node)) continue;
        ++errors;
        std::string who;
        for (const auto& kv : local) if (kv.second == i.node) who = kv.first;
        problems.Push(Value::Obj().Set("block", Value::Str(who)).Set("node", Value::Num(i.node)).Set("pin", Value::Num(i.pin)).Set("message", Value::Str(i.message)));
    }
    if (errors && c.Bool("strict", true))
        return Result::Fail(code::Refused, "Nothing was written: the graph checker found " + std::to_string(errors) + " error(s) on the new blocks.",
                            Value::Obj().Set("problems", std::move(problems)));
    Value ids = Value::Obj();
    for (const auto& kv : local) ids.Set(kv.first, Value::Num(kv.second));
    return Result::Ok(Value::Obj().Set("nodes", std::move(ids)).Set("made", Value::Num((double)made.size())).Set("wires", Value::Num(wires)));
}

} // namespace

void AddVsCommands(Registry& reg) {
    struct Named {   // every graph edit is the undo step "Edit Visual Script" (it carries only a file edit)
        Registry& r;
        bool Add(Command c) { c.undoName = "Edit Visual Script"; return r.Add(std::move(c)); }
    } r{reg};
    r.Add(EditorCommand("vs.node_types", "List the visual script node types (the Visual Script editor's Add Block table) with their pins.",
              {okay::automation::Arg("filter", ParamType::String, "Only types whose name or title contains this.")},
              "{count, types: [{type, title, execIn, execOut, dataIn, dataOut, arg}]}", 0, [](Call& c, EditorState&) {
                  const std::string f = c.Str("filter");
                  auto low = [](std::string s) { for (char& ch : s) ch = (char)std::tolower((unsigned char)ch); return s; };
                  Value out = Value::Arr();
                  for (const VsDef& d : vsed::Registry()) {
                      if (!f.empty() && low(d.type).find(low(f)) == std::string::npos && low(d.title ? d.title : "").find(low(f)) == std::string::npos) continue;
                      out.Push(DefJson(d));
                  }
                  const double n = (double)out.array.size();
                  return Result::Ok(Value::Obj().Set("count", Value::Num(n)).Set("types", std::move(out)));
              }));
    r.Add(EditorCommand("vs.inspect", "Read a visual script graph: its nodes, flow and data wires, variables, and the checker's problems. With details: what the canvas draws for each block (title, colour, badge, plain sentence, problem, setting, plugs with their typed values).",
              {kGraph, okay::automation::Arg("details", ParamType::Boolean, "Also each block's drawing details (a phone's canvas draws from them).")},
              "{graph, nodes, exec, data, variables, issues, errors}", 0, [](Call& c, EditorState& ed) {
                  std::string path, text;
                  VsEditGraph g;
                  if (Result fail; !ReadGraph(c, ed, path, text, g, fail)) return fail;
                  const std::string base = ed.projectDir().empty() ? fs::u8path(path).parent_path().string() : ed.projectDir();
                  std::vector<okay::vs::VsIssue> found;
                  if (c.Bool("details", false)) found = okay::vs::ValidateGraphText(text, base);
                  Value v = GraphJson(g, c.Bool("details", false) ? &found : nullptr);
                  int errors = 0;
                  v.Set("graph", Value::Str(path));
                  v.Set("issues", IssuesJson(text, base, &errors));
                  v.Set("errors", Value::Num(errors));
                  return Result::Ok(std::move(v));
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.create", "Make a new visual script graph file: empty, or the editor's starter graph (move with WASD).",
              {kGraph, okay::automation::Arg("starter", ParamType::Boolean, "Start from the editor's starter graph instead of an empty one.")},
              "{graph, nodes, issues}", flag::Undoable, [](Call& c, EditorState& ed) {
                  return EditGraph(c, ed, true, [&](VsEditGraph& g) {
                      if (c.Bool("starter", false)) vsed::SeedStarterGraph(g);
                      return Result::Ok(Value::Obj().Set("nodes", Value::Num((double)g.nodes.size())));
                  });
              }, {code::Refused, code::Failed}));
    r.Add(EditorCommand("vs.add_node", "Add a node to a graph (vs.node_types lists the types), with its text field and where it sits.",
              {kGraph, okay::automation::Arg("type", ParamType::String, "The node type (\"OnStart\", \"Print\", \"MoveByXYZ\" ...).", true),
               okay::automation::Arg("arg", ParamType::String, "Its text field (a key name, a number, an event name ...)."),
               okay::automation::Arg("x", ParamType::Number, "Where it sits on the canvas."), okay::automation::Arg("y", ParamType::Number, "Where it sits on the canvas."),
               okay::automation::Arg("after", ParamType::Integer, "A block to join it to, as the Add Block list does with the selected block: placed beside it and wired when a plug fits.")},
              "{node, graph, wired, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  if (!vsed::FindDef(c.Str("type"))) return Result::Fail(code::NotFound, "There is no node type '" + c.Str("type") + "' (vs.node_types lists them).");
                  return EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      float y = 40.0f;
                      for (const VsEditNode& n : g.nodes) y = std::max(y, n.y + 120.0f);
                      const int after = c.Has("after") ? (int)c.Int("after", -1) : -1;
                      if (after >= 0 && !g.find(after)) return Result::Fail(code::NotFound, "The graph has no node " + std::to_string(after) + ".");
                      float x = (float)c.Num("x", 40.0), yy = (float)c.Num("y", y);
                      if (after >= 0 && !c.Has("x") && !c.Has("y")) { const auto at = vsed::VsPlaceBeside(g, after, c.Str("type").c_str()); x = at.first; yy = at.second; }
                      const int id = g.add(c.Str("type"), x, yy);
                      if (c.Has("arg")) if (VsEditNode* n = g.find(id)) n->arg = c.Str("arg");
                      const bool wired = after >= 0 && vsed::VsAutoWire(g, after, id).any();
                      return Result::Ok(Value::Obj().Set("node", Value::Num(id)).Set("wired", Value::Boolean(wired)));
                  });
              }, {code::NotFound, code::Failed}));
    r.Add(EditorCommand("vs.connect", "Wire two nodes: a flow wire (exec: from's output pin to the next node) or a data wire (from's output pin into to's input pin; refused when the types cannot fit, with the conversion to use).",
              {kGraph, okay::automation::Arg("kind", ParamType::String, "exec or data.", true), okay::automation::Arg("from", ParamType::Integer, "The node the wire leaves.", true),
               okay::automation::Arg("pin", ParamType::Integer, "Its output pin (0 = the first).", true), okay::automation::Arg("to", ParamType::Integer, "The node the wire goes into.", true),
               okay::automation::Arg("toPin", ParamType::Integer, "data: the input pin of `to` (0 = the first).")},
              "{graph, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  const std::string kind = c.Str("kind");
                  if (kind != "exec" && kind != "data") return Result::Fail(code::InvalidParams, "kind must be exec or data.");
                  return EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      const int from = (int)c.Int("from", -1), pin = (int)c.Int("pin", 0), to = (int)c.Int("to", -1), toPin = (int)c.Int("toPin", 0);
                      return Wire(g, kind, from, pin, to, toPin);
                  });
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.set_node", "Change a node's text field, a typed value on one of its unwired inputs, or where it sits.",
              {kGraph, okay::automation::Arg("node", ParamType::Integer, "The node.", true), okay::automation::Arg("arg", ParamType::String, "Its new text field."),
               okay::automation::Arg("input", ParamType::Integer, "The input pin whose typed value `value` sets."), okay::automation::Arg("value", ParamType::String, "That value, as typed in the editor."),
               okay::automation::Arg("x", ParamType::Number, "New canvas x."), okay::automation::Arg("y", ParamType::Number, "New canvas y.")},
              "{graph, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  return EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      VsEditNode* n = g.find((int)c.Int("node", -1));
                      if (!n) return Result::Fail(code::NotFound, "The graph has no node " + std::to_string(c.Int("node", -1)) + ".");
                      if (c.Has("arg")) n->arg = c.Str("arg");
                      if (c.Has("input")) n->pinDefault[(int)c.Int("input", 0)] = c.Str("value");
                      if (c.Has("x")) n->x = (float)c.Num("x", n->x);
                      if (c.Has("y")) n->y = (float)c.Num("y", n->y);
                      return Result::Ok();
                  });
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.remove_node", "Remove a node and every wire on it.", {kGraph, okay::automation::Arg("node", ParamType::Integer, "The node.", true)},
              "{graph, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  return EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      const int id = (int)c.Int("node", -1);
                      if (!g.find(id)) return Result::Fail(code::NotFound, "The graph has no node " + std::to_string(id) + ".");
                      g.removeNode(id);
                      return Result::Ok();
                  });
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.disconnect", "Take wires away: a flow wire (exec: from, pin, to), the data wire into an input (data: to, toPin), or every wire of a block (all: node).",
              {kGraph, okay::automation::Arg("kind", ParamType::String, "exec, data or all.", true), okay::automation::Arg("from", ParamType::Integer, "exec: the node the wire leaves."),
               okay::automation::Arg("pin", ParamType::Integer, "exec: its output pin."), okay::automation::Arg("to", ParamType::Integer, "exec and data: the node the wire goes into."),
               okay::automation::Arg("toPin", ParamType::Integer, "data: the input pin of `to`."), okay::automation::Arg("node", ParamType::Integer, "all: the block whose wires all go.")},
              "{graph, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  const std::string kind = c.Str("kind");
                  if (kind != "exec" && kind != "data" && kind != "all") return Result::Fail(code::InvalidParams, "kind must be exec, data or all.");
                  return EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      const int to = (int)c.Int("to", -1);
                      bool gone = false;
                      if (kind == "all") {
                          const int id = (int)c.Int("node", -1);
                          const std::size_t before = g.execLinks.size() + g.dataLinks.size();
                          g.execLinks.erase(std::remove_if(g.execLinks.begin(), g.execLinks.end(), [&](const VsExecLink& l) { return l.from == id || l.to == id; }), g.execLinks.end());
                          g.dataLinks.erase(std::remove_if(g.dataLinks.begin(), g.dataLinks.end(), [&](const VsDataLink& l) { return l.producer == id || l.consumer == id; }), g.dataLinks.end());
                          gone = g.execLinks.size() + g.dataLinks.size() < before;
                          if (gone) g.dirty = true;
                      } else {
                          gone = kind == "exec" ? g.unlinkExec((int)c.Int("from", -1), (int)c.Int("pin", 0), to) : g.unlinkPin(to, 1, 0, (int)c.Int("toPin", 0)) > 0;
                      }
                      if (!gone) return Result::Fail(code::NotFound, "There is no such wire.");
                      return Result::Ok();
                  });
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.duplicate", "Copy a block beside itself, with its setting and typed values (its wires stay on the original).",
              {kGraph, okay::automation::Arg("node", ParamType::Integer, "The node.", true)}, "{node, graph, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  return EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      const VsEditNode* n = g.find((int)c.Int("node", -1));
                      if (!n) return Result::Fail(code::NotFound, "The graph has no node " + std::to_string(c.Int("node", -1)) + ".");
                      const std::set<int> made = vsed::VsPasteText(g, vsed::VsSelectionText(g, {n->id}), n->x + 30.0f, n->y + 30.0f);
                      return Result::Ok(Value::Obj().Set("node", Value::Num(made.empty() ? -1 : *made.begin())));
                  });
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.attach", "Give an object logic: the Visual Script graph file it runs. An object that already runs a graph file gets that one back; otherwise a new empty graph is made in Assets/Logic (named after the object) and a Visual Script part that runs it is added, as one undo step.",
              {okay::automation::Arg("object", ParamType::String, "The object (id, path or name).", true),
               okay::automation::Arg("graph", ParamType::String, "The graph file to use instead of a new one in Assets/Logic.")},
              "{graph, created, attached}", flag::Undoable, [](Call& c, EditorState& ed) {
                  okay::automation::Error err;
                  okay::GameObject* go = okay::automation::FindObject(ed.scene(), c.Str("object"), err);
                  if (!go) return okay::automation::Fail(err);
                  for (okay::VisualScriptComponent* vc : go->GetComponents<okay::VisualScriptComponent>())
                      if (!vc->Path().empty() && !c.Has("graph"))
                          return Result::Ok(Value::Obj().Set("graph", Value::Str(vc->Path())).Set("created", Value::Boolean(false)).Set("attached", Value::Boolean(false)));
                  if (ed.isPlaying()) return Result::Fail(code::Refused, "Stop the game first.");
                  std::string path;
                  if (c.Has("graph")) path = ProjectFile(ed, c.Str("graph"), true);
                  else {
                      std::string stem;   // the object's name as a file name: letters, digits, spaces, - and _
                      for (char ch : go->name) stem += (std::isalnum((unsigned char)ch) || ch == ' ' || ch == '-' || ch == '_') ? ch : '_';
                      if (stem.find_first_not_of(" _") == std::string::npos) stem = "Logic";
                      const fs::path dir = fs::u8path(ed.projectDir().empty() ? fs::current_path().u8string() : ed.projectDir()) / "Assets" / "Logic";
                      std::error_code ec;
                      for (int i = 1; i < 1000; ++i) {
                          const fs::path p = dir / (stem + (i > 1 ? " " + std::to_string(i) : std::string()) + ".okayvs");
                          if (!fs::exists(p, ec)) { path = p.u8string(); break; }
                      }
                      if (path.empty()) return Result::Fail(code::Failed, "No free file name in " + dir.u8string() + ".");
                  }
                  std::error_code ec;
                  const bool existed = fs::exists(fs::u8path(path), ec);
                  if (!existed) {
                      fs::create_directories(fs::u8path(path).parent_path(), ec);
                      std::string why;
                      if (!okay::automation::WriteAssetText(c, path, VsEditGraph().toText(), &why)) return Result::Fail(code::Failed, why);
                  }
                  auto* vc = go->AddComponent<okay::VisualScriptComponent>();
                  std::string lerr;
                  if (!vc->LoadFromFile(path, &lerr)) return Result::Fail(code::Failed, "The graph " + path + " could not be loaded: " + lerr);
                  return Result::Ok(Value::Obj().Set("graph", Value::Str(path)).Set("created", Value::Boolean(!existed)).Set("attached", Value::Boolean(true)));
              }, {code::NotFound, code::Refused, code::Failed}));
    r.Add(EditorCommand("vs.palette", "The Add Block list: its topics (with how many blocks each has), and the blocks of one topic or those matching a search, each with a short plain description. With neither: the starter blocks and the Quick blocks.",
              {okay::automation::Arg("query", ParamType::String, "Words to search for (names, other names and descriptions)."),
               okay::automation::Arg("topic", ParamType::String, "A topic's name (from topics)."),
               okay::automation::Arg("max", ParamType::Integer, "At most this many blocks (default 80).")},
              "{topics: [{name, blurb, count}], blocks: [{type, title, help, topic}]}", 0, [](Call& c, EditorState&) {
                  const std::string q = c.Str("query"), topic = c.Str("topic");
                  const int topicIndex = topic.empty() ? -1 : vsed::VsPaletteCategoryIndex(topic.c_str());
                  if (!topic.empty() && topicIndex < 0) return Result::Fail(code::NotFound, "There is no topic '" + topic + "'.");
                  const std::size_t most = (std::size_t)std::max<long long>(1, std::min<long long>(500, c.Int("max", 80)));
                  struct Row { const VsDef* d; std::string help; int cat; int score; bool starter; };
                  std::vector<Row> rows;
                  std::vector<int> counts((std::size_t)vsed::VsPaletteCategoryCount(), 0);
                  for (const VsDef& d : vsed::Registry()) {   // the Visual Script app's buildPaletteAll rules, without the Actions steps
                      if (!d.type || okay::vs::VsNodeSuppressed(d.type) || vsed::VsPaletteHidden(d)) continue;
                      if (std::strcmp(d.type, "Action") == 0 || std::strcmp(d.type, "Condition") == 0) continue;
                      const okay::vs::VsApiEntry* api = okay::vs::VsApiFind(d.type);
                      const vsed::VsPlace place = api ? vsed::VsPlaceForApi(api->apiType.c_str(), api->member.c_str()) : vsed::VsPlaceForNode(d.type);
                      const int cat = vsed::VsPaletteCategoryIndex(place.category);
                      if (cat >= 0 && place.browse) ++counts[(std::size_t)cat];
                      const char* help = vsed::VsNodeHelp(d.type);
                      const bool starter = vsed::VsIsStarter(d.type) || okay::vs::FindQuickBlock(d.type) != nullptr;
                      int score = 1;
                      if (!q.empty()) {
                          score = vsed::VsMatchScore(q, d.title ? d.title : d.type, vsed::VsPaletteKeywords(d), help ? help : "");
                          if (score <= 0) continue;
                          score = vsed::VsStarterBoost(score, starter, std::strncmp(d.type, "Fn.", 3) == 0);
                      } else if (topicIndex >= 0) {
                          if (cat != topicIndex || !place.browse) continue;
                      } else if (!starter) continue;
                      rows.push_back({&d, help ? help : "", cat, score, starter});
                  }
                  std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
                      if (a.score != b.score) return a.score > b.score;
                      if (a.starter != b.starter) return a.starter;
                      return std::strcmp(a.d->title ? a.d->title : a.d->type, b.d->title ? b.d->title : b.d->type) < 0;
                  });
                  Value topics = Value::Arr(), blocks = Value::Arr();
                  for (int i = 0; i < vsed::VsPaletteCategoryCount(); ++i)
                      if (counts[(std::size_t)i] > 0)
                          topics.Push(Value::Obj().Set("name", Value::Str(vsed::kPaletteCategories[i].name)).Set("blurb", Value::Str(vsed::kPaletteCategories[i].blurb))
                                          .Set("count", Value::Num(counts[(std::size_t)i])));
                  for (std::size_t i = 0; i < rows.size() && i < most; ++i) {
                      const Row& r = rows[i];
                      blocks.Push(Value::Obj().Set("type", Value::Str(r.d->type)).Set("title", Value::Str(r.d->title ? r.d->title : r.d->type))
                                      .Set("help", Value::Str(r.help)).Set("topic", Value::Str(r.cat >= 0 ? vsed::kPaletteCategories[r.cat].name : "")));
                  }
                  return Result::Ok(Value::Obj().Set("topics", std::move(topics)).Set("blocks", std::move(blocks)).Set("more", Value::Boolean(rows.size() > most)));
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.recipes", "The one-click recipes (the Visual Script editor's Pick a Recipe): small ready graphs for a whole job, with a plain sentence each and what the object needs.",
              {}, "{recipes: [{index, name, blurb, needs, blocks}]}", 0, [](Call&, EditorState&) {
                  Value out = Value::Arr();
                  int i = 0;
                  for (const vsed::VsRecipe& rc : vsed::VsRecipes())
                      out.Push(Value::Obj().Set("index", Value::Num(i++)).Set("name", Value::Str(rc.name)).Set("blurb", Value::Str(rc.blurb))
                                   .Set("needs", Value::Str(rc.needs)).Set("blocks", Value::Num(vsed::VsGraphNodeCount(rc.graph))));
                  return Result::Ok(Value::Obj().Set("recipes", std::move(out)));
              }));
    r.Add(EditorCommand("vs.add_recipe", "Put a recipe on a graph, beside what is there, wired and ready; with an object, that object also gets the parts the recipe needs (a physics body, a touch zone ...). One undo step.",
              {kGraph, okay::automation::Arg("recipe", ParamType::String, "The recipe's name or index (vs.recipes).", true),
               okay::automation::Arg("object", ParamType::String, "The object that runs the graph: it gets the parts the recipe needs."),
               okay::automation::Arg("x", ParamType::Number, "Where its top-left goes (with y); without them it goes beside what is there."),
               okay::automation::Arg("y", ParamType::Number, "Where its top-left goes (with x).")},
              "{nodes: [ids], graph, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  const std::string want = c.Str("recipe");
                  const vsed::VsRecipe* rc = nullptr;
                  int k = 0;
                  for (const vsed::VsRecipe& x : vsed::VsRecipes()) { if (want == x.name || want == std::to_string(k)) rc = &x; ++k; }
                  if (!rc) return Result::Fail(code::NotFound, "There is no recipe '" + want + "' (vs.recipes lists them).");
                  okay::GameObject* go = nullptr;
                  if (c.Has("object")) {
                      okay::automation::Error err;
                      go = okay::automation::FindObject(ed.scene(), c.Str("object"), err);
                      if (!go) return okay::automation::Fail(err);
                  }
                  Result r = EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      Value ids = Value::Arr();
                      std::string why;
                      // a recipe an OkayBuilder rule covers is built there (below what is there; x and y are not used)
                      const std::set<int> made = rc->setup[0] ? vsed::VsPlaceRecipe(g, *rc, &why)
                                                 : c.Has("x") && c.Has("y") ? vsed::VsPasteText(g, rc->graph, (float)c.Num("x", 40.0), (float)c.Num("y", 40.0))
                                                                            : vsed::VsInsertRecipe(g, rc->graph);
                      if (made.empty() && !why.empty()) return Result::Fail(code::Refused, "The recipe could not be built here: " + why);
                      for (int id : made) ids.Push(Value::Num(id));
                      return Result::Ok(Value::Obj().Set("nodes", std::move(ids)));
                  });
                  if (r.ok && go) vsed::VsAddTemplateComponents(go, rc->add);
                  return r;
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.build", "OkayBuilder: make a visual script from a setup (rules and answers, the text form `okaybuilder 1 setup` / `use <label> <rule id>` / `set <label> <question> <value>`). Each rule becomes one framed part below what is there, with records that let it be changed later (vs.build_section); a part the graph already has is used, not made twice. A setup with a problem, or a result that fails OkayBuilder's checks, changes nothing and says why. With an object: `object has` questions read its parts, and the parts it lacks are added to it in the same undo step as the graph. One undo step.",
              {kGraph, okay::automation::Arg("setup", ParamType::String, "The setup text.", true),
               okay::automation::Arg("object", ParamType::String, "The object that runs the graph: its parts are read, and the ones the setup needs are added.")},
              "{sections: [{id, label, rule, blocks: [ids], frame}], parts: [names], needs: [names it lacked], added: [names], problems: [{code, message, section}], graph, issues, errors}",
              flag::Undoable, [](Call& c, EditorState& ed) {
                  okay::GameObject* go = nullptr;
                  std::set<std::string> has;
                  if (Result fail; !BuilderObject(c, ed, go, has, fail)) return fail;
                  const std::string setup = c.Str("setup");
                  okay::vs::builder::BuildResult built;
                  Result r = EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      built = okay::vs::builder::BuildSetup(g, setup, has);
                      if (!built.ok) return BuilderRefused(built.problems);
                      Value secs = Value::Arr(), parts = Value::Arr(), needs = Value::Arr();
                      for (const auto& s : built.sections) {
                          Value ids = Value::Arr();
                          for (int id : s.blocks) ids.Push(Value::Num(id));
                          secs.Push(Value::Obj().Set("id", Value::Str(s.id)).Set("label", Value::Str(s.label)).Set("rule", Value::Str(s.rule))
                                        .Set("blocks", std::move(ids)).Set("frame", Value::Str(s.frameText)));
                      }
                      for (const std::string& p : built.parts) { parts.Push(Value::Str(p)); if (!has.count(p)) needs.Push(Value::Str(p)); }
                      return Result::Ok(Value::Obj().Set("sections", std::move(secs)).Set("parts", std::move(parts)).Set("needs", std::move(needs))
                                            .Set("problems", Value::Arr()));
                  });
                  if (r.ok) r.data.Set("added", AddMissingParts(go, built.parts, has));
                  return r;
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.build_section", "OkayBuilder: change one part a setup made (vs.build), keeping what the person changed by hand: `change` rebuilds it with new answers (the rest keep theirs) or a newer rule; `rebuild` with the same answers; `preview` says what either would do and changes nothing; `remove` takes the part out (blocks the person edited or wired stay, as theirs); `mine` makes the whole part the person's; `release` makes some blocks the person's; `list` says what each part is and what was changed by hand. A both-changed value keeps the person's unless `choices` says new. With an object, parts the change needs are added in the same undo step. One undo step.",
              {kGraph, okay::automation::Arg("action", ParamType::String, "list, preview, change, rebuild, remove, mine or release.", true),
               okay::automation::Arg("section", ParamType::String, "The part: s1, s2 ... (list gives them)."),
               okay::automation::Arg("answers", ParamType::Object, "change / preview: the answers that change, {question: value}."),
               okay::automation::Arg("choices", ParamType::Object, "Both-changed units {key: \"mine\"|\"new\"}, new blocks with nothing to run them {\"source:<local>\": \"skip\"|\"restore\"} (keys from preview)."),
               okay::automation::Arg("bring_back", ParamType::Array, "change / rebuild: deleted blocks (their local names) to make again."),
               okay::automation::Arg("blocks", ParamType::Array, "release: the block ids."),
               okay::automation::Arg("object", ParamType::String, "The object that runs the graph: its parts are read, and the ones the part now needs are added.")},
              "{sections, rows: [{kind, key, section, local, block, words}], made, removed, released, edited, parts, added, problems, graph, issues, errors}",
              flag::Undoable, [](Call& c, EditorState& ed) {
                  namespace ob = okay::vs::builder;
                  const std::string action = c.Str("action"), sid = c.Str("section");
                  okay::GameObject* go = nullptr;
                  std::set<std::string> has;
                  if (Result fail; !BuilderObject(c, ed, go, has, fail)) return fail;
                  auto strMap = [&](const char* name) {
                      std::map<std::string, std::string> m;
                      if (const Value* v = c.Get(name); v && v->IsObject())
                          for (const auto& kv : v->object) m[kv.first] = kv.second.IsString() ? kv.second.string : kv.second.IsBool() ? (kv.second.boolean ? "yes" : "no")
                                                                                                                         : okay::vs::VsValue::FormatNumber((float)kv.second.number);
                      return m;
                  };
                  auto rowsJson = [](const std::vector<ob::Change>& rows) {
                      Value out = Value::Arr();
                      for (const ob::Change& x : rows)
                          out.Push(Value::Obj().Set("kind", Value::Str(x.kind)).Set("key", Value::Str(x.key)).Set("section", Value::Str(x.section))
                                       .Set("local", Value::Str(x.local)).Set("block", Value::Num(x.block)).Set("words", Value::Str(x.words)));
                      return out;
                  };
                  if (action == "list") {
                      const std::string path = GraphPath(c, ed);
                      std::string text;
                      if (!EditorState::ReadTextFile(path, text)) return Result::Fail(code::NotFound, "There is no graph file " + path + ".");
                      VsEditGraph g;
                      g.path = path;
                      g.fromText(text);
                      const ob::Analysis a = ob::Analyze(g);
                      Value secs = Value::Arr();
                      for (const ob::SectionState& s : a.sections) {
                          Value answers = Value::Obj();
                          for (const auto& kv : s.answers) answers.Set(kv.first, Value::Str(kv.second));
                          Value back = Value::Arr();
                          for (const ob::ReadBack& rb : s.readBack)
                              back.Push(Value::Obj().Set("answer", Value::Str(rb.answer)).Set("value", Value::Str(rb.value)).Set("block", Value::Num(rb.block)));
                          secs.Push(Value::Obj().Set("id", Value::Str(s.id)).Set("rule", Value::Str(s.rule)).Set("title", Value::Str(s.title))
                                        .Set("version", Value::Num(s.version)).Set("ruleVersion", Value::Num(s.ruleVersion)).Set("answers", std::move(answers))
                                        .Set("blocks", Value::Num(s.live)).Set("deleted", Value::Num(s.deleted)).Set("released", Value::Num(s.released))
                                        .Set("edits", rowsJson(s.edits)).Set("answersOnBlocks", std::move(back)));
                      }
                      Value ps = Value::Arr();
                      for (const ob::Problem& p : a.problems) ps.Push(Value::Obj().Set("code", Value::Str(p.code)).Set("message", Value::Str(p.message)).Set("section", Value::Str(p.section)));
                      Value dropped = Value::Arr();
                      for (const std::string& d : a.dropped) dropped.Push(Value::Str(d));
                      return Result::Ok(Value::Obj().Set("sections", std::move(secs)).Set("problems", std::move(ps)).Set("dropped", std::move(dropped)));
                  }
                  if (sid.empty()) return Result::Fail(code::Refused, "Say which part: section s1, s2 ... (action list gives them).");
                  ob::RegenOptions opt;
                  opt.choices = strMap("choices");
                  if (const Value* v = c.Get("bring_back"); v && v->IsArray()) for (const Value& x : v->array) if (x.IsString()) opt.bringBack.insert(x.string);
                  ob::RegenResult res;
                  const bool preview = action == "preview";
                  if (action != "preview" && action != "change" && action != "rebuild" && action != "remove" && action != "mine" && action != "release")
                      return Result::Fail(code::Refused, "The action is list, preview, change, rebuild, remove, mine or release.");
                  Result r = EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      if (action == "mine") {
                          if (!ob::MakeSectionMine(g, sid)) return Result::Fail(code::Refused, "The part " + sid + " cannot be made yours: it is not in this script, or other parts need it.");
                          return Result::Ok(Value::Obj());
                      }
                      if (action == "release") {
                          std::set<int> ids;
                          if (const Value* v = c.Get("blocks"); v && v->IsArray()) for (const Value& x : v->array) if (x.IsNumber()) ids.insert((int)x.number);
                          const int n = ob::ReleaseBlocks(g, ids);
                          return Result::Ok(Value::Obj().Set("released", Value::Num(n)));
                      }
                      res = action == "remove" ? ob::RemoveSection(g, sid, !preview)
                                               : ob::Regenerate(g, sid, action == "rebuild" ? std::map<std::string, std::string>{} : strMap("answers"), opt, !preview, has);
                      if (!res.ok) return BuilderRefused(res.problems);
                      Value made = Value::Arr(), removed = Value::Arr(), released = Value::Arr(), parts = Value::Arr();
                      for (int id : res.made) made.Push(Value::Num(id));
                      for (int id : res.removed) removed.Push(Value::Num(id));
                      for (int id : res.released) released.Push(Value::Num(id));
                      for (const std::string& p : res.parts) parts.Push(Value::Str(p));
                      return Result::Ok(Value::Obj().Set("rows", rowsJson(res.rows)).Set("made", std::move(made)).Set("removed", std::move(removed))
                                            .Set("released", std::move(released)).Set("edited", Value::Num(res.editedUnits)).Set("parts", std::move(parts))
                                            .Set("preview", Value::Boolean(preview)));
                  });
                  if (r.ok) r.data.Set("added", AddMissingParts(preview ? nullptr : go, res.parts, has));
                  return r;
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.generate", "Make a whole visual script in one call: blocks with names of your own, their settings and typed input values, and the wires between them (by pin number or label), laid out in columns along the flow. Every block type and wire is checked as the canvas checks it, and then the graph checker runs on the result: any problem refuses the whole call and nothing is written. Adds beside what is there, or replaces the graph. A new file is made when there is none. One undo step.",
              {kGraph,
               okay::automation::Arg("nodes", ParamType::Array, "[{id: a name of your own, type: a block type (vs.node_types), arg: its text field, values: {input number or label: value}}].", true),
               okay::automation::Arg("wires", ParamType::Array, "[{from, pin, to, toPin, kind: exec|data}]: from and to are ids from nodes (or block numbers already in the graph); pins by number or label; kind defaults to data when toPin is given, else exec."),
               okay::automation::Arg("replace", ParamType::Boolean, "Replace the whole graph instead of adding beside what is there."),
               okay::automation::ArgDefault("layout", ParamType::Boolean, "Lay the new blocks out along the flow.", Value::Boolean(true)),
               okay::automation::ArgDefault("strict", ParamType::Boolean, "Refuse when the graph checker finds an error on the new blocks.", Value::Boolean(true))},
              "{nodes: {id: block number}, made, wires, graph, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  std::error_code ec;
                  const bool exists = fs::exists(fs::u8path(GraphPath(c, ed)), ec);
                  const std::string base = ed.projectDir().empty() ? fs::u8path(GraphPath(c, ed)).parent_path().u8string() : ed.projectDir();
                  return EditGraph(c, ed, !exists, [&](VsEditGraph& g) { return Generate(c, g, base); });
              }, {code::NotFound, code::Refused}));
    r.Add(EditorCommand("vs.arrange", "Lay a graph's blocks out in columns along the flow, as the editor's Arrange does (all blocks, or the ones given). One undo step.",
              {kGraph, okay::automation::Arg("nodes", ParamType::Array, "Only these block numbers (default: every block).")},
              "{moved, graph, issues, errors}", flag::Undoable, [](Call& c, EditorState& ed) {
                  return EditGraph(c, ed, false, [&](VsEditGraph& g) {
                      std::set<int> ids;
                      if (const Value* n = c.Get("nodes")) { for (const Value& v : n->array) if (v.IsNumber() && g.find((int)v.number)) ids.insert((int)v.number); }
                      else for (const VsEditNode& n : g.nodes) ids.insert(n.id);
                      return Result::Ok(Value::Obj().Set("moved", Value::Num(ArrangeHeadless(g, ids))));
                  });
              }, {code::NotFound}));
    r.Add(EditorCommand("vs.to_script", "Turn a visual script into OkayScript text, the way the Visual Script editor exports it (CompileToOkayScript), with the blocks it could not turn into text, and the text's own check (api.check). Nothing is written.",
              {kGraph},
              "{source, lines, exportIssues: [{node, message}], check}", 0, [](Call& c, EditorState& ed) {
                  std::string path, text;
                  VsEditGraph g;
                  if (Result fail; !ReadGraph(c, ed, path, text, g, fail)) return fail;
                  std::vector<okay::vs::VsIssue> exportIssues;
                  const std::string source = vsed::CompileToOkayScript(g, &exportIssues);
                  Value issues = Value::Arr();
                  for (const okay::vs::VsIssue& i : exportIssues)
                      issues.Push(Value::Obj().Set("node", Value::Num(i.node)).Set("severity", Value::Str(i.severity == 0 ? "error" : "warning")).Set("message", Value::Str(i.message)));
                  int lines = source.empty() ? 0 : 1;
                  for (char ch : source) if (ch == '\n') ++lines;
                  const Result check = okay::automation::Commands().Run(c.host(), "api.check", Value::Obj().Set("source", Value::Str(source)).Set("language", Value::Str("okayscript")));
                  return Result::Ok(Value::Obj().Set("graph", Value::Str(path)).Set("source", Value::Str(source)).Set("lines", Value::Num(lines))
                                        .Set("exportIssues", std::move(issues)).Set("check", check.ok ? check.data : Value()));
              }, {code::NotFound}));
}

} // namespace oked::automation
