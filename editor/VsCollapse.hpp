#pragma once
// Collapse to Function: the selected blocks become the body of a new function in the same graph, and one Call Function
// block takes their place. Values wired in from outside the selection become the function's parameters (one per
// output that fed it); values the selection gave to blocks outside become its return values. The flow that came in
// now enters the Call, and the flow that left now leaves the Call. Locals (Set / Get Local) and Return already exist
// for functions (engine/include/okay/VisualScript/NodesFunctions.hpp); this only rewires the graph.
//
// The graph must do the same thing before and after, so a selection is refused (graph unchanged, `why` says what to
// change) when that can't be promised: no step in it, an event or a function edge in it, flow entering at more than
// one block, flow leaving to more than one place, or leaving from a block that also continues inside (a Sequence's
// first output, a loop's Body). Arguments are read when the function is called, the way a call always reads them.
//
// Make Reusable Block goes one step further: the same function is also saved as a block of the project (one file, `<Name>.okayvsblock`,
// in the project's Blocks folder; the text is an ordinary graph holding the function), so every graph of the project can use it from
// the Add Block list ("My Blocks"). A graph that uses a block keeps a copy of the function in its own file, marked by a `# block` comment
// line, so the graph runs exactly as before and needs nothing else on any machine. Saving the block's file replaces the copy in every
// graph of the project (VsSyncBlock), so editing the block updates every use. Same safety rule as Collapse to Function: the same
// checks run first, and the graph does the same thing before and after, or nothing changes and the reason is given.
//
// No ImGui: tests run it. Included from inside VisualScriptModel.hpp after the graph model. Written for this project
// from its own function rules (Function / Call Function / Return, VsTypes.hpp FunctionSig).
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace okay::editor::vsed {

struct VsCollapseResult {
    bool ok = false;
    std::string why;                 // when refused: what to change, in plain words
    std::string name;                // the new function's name
    int functionNode = -1, callNode = -1, returnNode = -1;
    int params = 0, returns = 0;
};

/// A function name not used by any Function block in `g`: `base`, then base2, base3...
inline std::string VsUniqueFunctionName(const VsEditGraph& g, const std::string& base = "NewFunction") {
    auto used = [&](const std::string& n) {
        for (const auto& x : g.nodes) if (x.type == "FunctionStart" && okay::vs::FunctionNameOf(x.arg) == n) return true;
        return false;
    };
    if (!used(base)) return base;
    for (int i = 2; i < 10000; ++i) if (!used(base + std::to_string(i))) return base + std::to_string(i);
    return base + "_";
}

/// A pin label as a parameter / return name: letters, digits and _, starting with a letter, lower-case first letter.
inline std::string VsSigIdent(const std::string& label, const char* fallback) {
    std::string s;
    bool up = false;
    for (char c : label) {
        if (std::isalnum((unsigned char)c)) { s += up && !s.empty() ? (char)std::toupper((unsigned char)c) : c; up = false; }
        else up = true;
    }
    if (s.empty() || std::isdigit((unsigned char)s[0])) s = fallback + s;
    s[0] = (char)std::tolower((unsigned char)s[0]);
    return s;
}

/// True for a block that starts a chain by itself (an event, a quick block with no flow in).
inline bool VsIsStartBlock(const VsEditNode& n) {
    if (!VsEntryName(n.type, n.arg).empty() || VsStartsOnItsOwn(n.type)) return true;
    const VsDef* d = FindDef(n.type);
    return d && !d->execIn && !d->execOut.empty();
}

/// Blocks whose outputs are alternatives (only one of them runs), so leaving from two of them is still one way out.
inline bool VsOutputsAreAlternatives(const std::string& type) {
    return type == "Branch" || type == "SwitchString" || type == "SwitchCases";
}

inline VsCollapseResult VsCollapseToFunction(VsEditGraph& g, const std::set<int>& selIn, const std::string& wantName = "") {
    VsCollapseResult r;
    auto refuse = [&](const std::string& why) { r.ok = false; r.why = why; return r; };
    std::set<int> sel;
    for (int id : selIn) if (g.find(id)) sel.insert(id);
    if (sel.empty()) return refuse("Select the blocks to put in the function first.");
    bool anyStep = false;
    for (int id : sel) {
        const VsEditNode* n = g.find(id);
        const VsDef* d = VsDefFor(g, *n);
        if (!d) return refuse("Block #" + std::to_string(id) + " (" + n->type + ") is not known here, so it can't be moved.");
        if (n->type == "FunctionStart" || n->type == "Return")
            return refuse("The selection has a Function or Return block. Select the steps inside a function, not its edges.");
        if (VsIsStartBlock(*n)) return refuse("The selection has an event (" + std::string(d->title ? d->title : n->type.c_str()) +
                                              "). Select the steps after it; the event stays and calls the function.");
        if (d->execIn) anyStep = true;
    }
    if (!anyStep) return refuse("Select at least one step (a block the flow runs through). A function is called by the flow.");

    // ---- Flow: one way in, one way out ----
    int entry = -1;
    std::vector<VsExecLink> entries, exits;
    for (const VsExecLink& l : g.execLinks) {
        const bool fromIn = sel.count(l.from) > 0, toIn = sel.count(l.to) > 0;
        if (!fromIn && toIn) {
            if (entry >= 0 && entry != l.to) return refuse("The flow enters the selection at more than one block. A function has one way in.");
            entry = l.to; entries.push_back(l);
        } else if (fromIn && !toIn) exits.push_back(l);
    }
    if (entry < 0) return refuse("Nothing runs the selected steps (no flow wire comes into them from outside).");
    int after = -1;
    for (const VsExecLink& l : exits) {
        if (after >= 0 && after != l.to) return refuse("The flow leaves the selection to more than one place. A function has one way out.");
        after = l.to;
    }
    for (const VsExecLink& l : exits) {
        const VsEditNode* s = g.find(l.from);
        if (VsOutputsAreAlternatives(s->type)) continue;
        for (const VsExecLink& m : g.execLinks)
            if (m.from == l.from && m.pin != l.pin)
                return refuse("Block #" + std::to_string(l.from) + " leaves the selection from one output and goes on from another "
                              "(a Sequence, or a loop's Body). Select the whole loop or sequence, or less.");
    }
    // A Set / Get Local in the selection would read the new function's locals instead of the ones it reads now.
    for (int id : sel) {
        const std::string& t = g.find(id)->type;
        if (t == "SetLocal" || t == "GetLocal") {
            bool inFunction = false;
            for (const auto& n : g.nodes) if (n.type == "FunctionStart" && VsDownstream(g, n.id).count(entry)) inFunction = true;
            if (inFunction) return refuse("The selection uses local variables of the function it is in. Move them by hand.");
        }
    }

    // ---- Values in (parameters) and out (returns) ----
    struct Port { int node, pin; okay::vs::PinType type; std::string name; };
    std::vector<Port> params, rets;
    std::vector<VsDataLink> inLinks, outLinks;
    auto portIndex = [](std::vector<Port>& v, int node, int pin) {
        for (std::size_t i = 0; i < v.size(); ++i) if (v[i].node == node && v[i].pin == pin) return (int)i;
        return -1;
    };
    auto uniqueName = [](std::vector<Port>& v, std::string n) {
        std::string base = n; int k = 2;
        for (;;) {
            bool clash = false;
            for (const Port& p : v) if (p.name == n) clash = true;
            if (!clash) return n;
            n = base + std::to_string(k++);
        }
    };
    for (const VsDataLink& l : g.dataLinks) {
        const bool consIn = sel.count(l.consumer) > 0, prodIn = sel.count(l.producer) > 0;
        if (consIn && !prodIn) {
            inLinks.push_back(l);
            if (portIndex(params, l.producer, l.outPin) < 0) {
                const VsEditNode* c = g.find(l.consumer);
                const VsDef* cd = VsDefFor(g, *c);
                const std::string label = cd && l.inPin < (int)cd->dataIn.size() ? cd->dataIn[(std::size_t)l.inPin] : "";
                params.push_back({l.producer, l.outPin, VsOutPinType(g, l.producer, l.outPin), uniqueName(params, VsSigIdent(label, "in"))});
            }
        } else if (prodIn && !consIn) {
            outLinks.push_back(l);
            if (portIndex(rets, l.producer, l.outPin) < 0) {
                const VsEditNode* p = g.find(l.producer);
                const VsDef* pd = VsDefFor(g, *p);
                const std::string label = pd && l.outPin < (int)pd->dataOut.size() ? pd->dataOut[(std::size_t)l.outPin] : "";
                rets.push_back({l.producer, l.outPin, VsOutPinType(g, l.producer, l.outPin), uniqueName(rets, VsSigIdent(label, "out"))});
            }
        }
    }
    // Return values need a Return at the end of the flow. With no flow leaving, the end is the one step that goes nowhere.
    std::vector<std::pair<int, int>> tails;   // (node, pin) that lead to the Return
    for (const VsExecLink& l : exits) tails.push_back({l.from, l.pin});
    if (exits.empty() && !rets.empty()) {
        std::vector<int> ends;
        for (int id : sel) {
            const VsDef* d = VsDefFor(g, *g.find(id));
            if (!d || !d->execIn || d->execOut.empty()) continue;
            bool goes = false;
            for (const VsExecLink& l : g.execLinks) if (l.from == id) goes = true;
            if (!goes) ends.push_back(id);
        }
        if (ends.size() != 1) return refuse("The selection gives values to blocks outside it, but its flow has no single end to return them from.");
        tails.push_back({ends[0], 0});
    }

    // ---- Build ----
    r.name = wantName.empty() ? VsUniqueFunctionName(g) : wantName;
    if (!okay::vs::VsValidIdent(r.name)) return refuse("'" + r.name + "' isn't a valid function name.");
    for (const auto& n : g.nodes) if (n.type == "FunctionStart" && okay::vs::FunctionNameOf(n.arg) == r.name)
        return refuse("There is already a function named '" + r.name + "'.");
    std::string sig = r.name + "(";
    for (std::size_t i = 0; i < params.size(); ++i) sig += (i ? ", " : "") + params[i].name + ": " + okay::vs::PinTypeName(params[i].type);
    sig += ")";
    if (!rets.empty()) {
        sig += " -> ";
        for (std::size_t i = 0; i < rets.size(); ++i) sig += (i ? ", " : "") + rets[i].name + ": " + okay::vs::PinTypeName(rets[i].type);
    }
    // Where things go: the call where the first step was (so it lands in the flow, not on a block left outside); the body moved below everything, the Function block on its left.
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, graphMaxY = -1e9f;
    for (int id : sel) { const VsEditNode* n = g.find(id); minX = std::min(minX, n->x); minY = std::min(minY, n->y); maxX = std::max(maxX, n->x); }
    for (const auto& n : g.nodes) graphMaxY = std::max(graphMaxY, n.y);
    const float callX = g.find(entry)->x, callY = g.find(entry)->y;
    const float dy = graphMaxY + 260.0f - minY;
    for (int id : sel) g.find(id)->y += dy;

    r.functionNode = g.add("FunctionStart", minX - 280.0f, minY + dy);
    g.find(r.functionNode)->arg = sig;
    r.callNode = g.add("CallFunction", callX, callY);
    g.find(r.callNode)->arg = r.name;
    r.params = (int)params.size(); r.returns = (int)rets.size();

    // Flow in: outside -> Call; Function -> the first step.
    for (VsExecLink& l : g.execLinks) if (!sel.count(l.from) && l.to == entry) l.to = r.callNode;
    g.linkExec(r.functionNode, 0, entry);
    // Flow out: each exit goes to the Return; the Call goes on to where the flow went.
    if (!tails.empty() && (!rets.empty() || !exits.empty())) {
        r.returnNode = g.add("Return", maxX + 300.0f, minY + dy);
        g.find(r.returnNode)->arg = r.name;
        for (VsExecLink& l : g.execLinks)
            if (sel.count(l.from) && !sel.count(l.to) && l.to != r.returnNode) l.to = r.returnNode;
        if (exits.empty()) for (const auto& t : tails) g.linkExec(t.first, t.second, r.returnNode);
    }
    if (after >= 0) g.linkExec(r.callNode, 0, after);
    // Values in: the Function's parameter outputs feed what the outside fed; the outside feeds the Call.
    for (const VsDataLink& l : inLinks) {
        const int i = portIndex(params, l.producer, l.outPin);
        g.linkData(l.consumer, l.inPin, r.functionNode, i);
    }
    for (std::size_t i = 0; i < params.size(); ++i) g.linkData(r.callNode, (int)i, params[i].node, params[i].pin);
    // Values out: the Return takes them; the outside reads them from the Call.
    for (std::size_t i = 0; i < rets.size(); ++i) g.linkData(r.returnNode, (int)i, rets[i].node, rets[i].pin);
    for (const VsDataLink& l : outLinks) {
        const int i = portIndex(rets, l.producer, l.outPin);
        g.linkData(l.consumer, l.inPin, r.callNode, i);
    }
    g.dirty = true;
    r.ok = true;
    return r;
}

/// Would the selection collapse? (Tried on a copy.) `why` gets the reason when it would not.
inline bool VsCanCollapse(const VsEditGraph& g, const std::set<int>& sel, std::string* why = nullptr) {
    VsEditGraph copy = g;
    const VsCollapseResult r = VsCollapseToFunction(copy, sel);
    if (why) *why = r.why;
    return r.ok;
}

// ---- Make Reusable Block ------------------------------------------------------------------------------------------------------

inline constexpr const char* kBlockExt = ".okayvsblock";

/// A reusable block as saved: its name (the file's name and the function's name), the file and the graph text inside it.
struct VsBlockDef { std::string name, path, text; };

/// The folder a project keeps its blocks in: `<project>/Assets/Blocks`.
inline std::string VsBlockFolder(const std::string& project) {
    return project.empty() ? std::string() : (std::filesystem::u8path(project) / "Assets" / "Blocks").u8string();
}

/// Is `text` a block's graph: exactly one Function, named `name`, and no event (a block is called, it does not start by itself)?
inline bool VsBlockTextOk(const std::string& name, const std::string& text, std::string* why = nullptr) {
    VsEditGraph g;
    g.fromText(text);
    int functions = 0;
    for (const auto& n : g.nodes) {
        if (n.type == "FunctionStart") { ++functions; if (okay::vs::FunctionNameOf(n.arg) != name) { if (why) *why = "The block's function is not called " + name + "."; return false; } }
        else if (VsIsStartBlock(n)) { if (why) *why = "A block cannot have an event inside it."; return false; }
    }
    if (functions != 1) { if (why) *why = "A block holds exactly one function."; return false; }
    return true;
}

/// Every block file of a folder, by name. A file that is not a valid block is left out.
inline std::vector<VsBlockDef> VsLoadBlocks(const std::string& folder) {
    namespace fsys = std::filesystem;
    std::vector<VsBlockDef> out;
    if (folder.empty()) return out;
    std::error_code ec;
    for (const auto& e : fsys::directory_iterator(fsys::u8path(folder), ec)) {
        if (!e.is_regular_file(ec) || e.path().extension().u8string() != kBlockExt) continue;
        VsBlockDef d;
        d.name = e.path().stem().u8string();
        d.path = e.path().u8string();
        std::ifstream f(e.path(), std::ios::binary);
        std::stringstream ss; ss << f.rdbuf();
        d.text = ss.str();
        if (okay::vs::VsValidIdent(d.name) && VsBlockTextOk(d.name, d.text)) out.push_back(std::move(d));
    }
    std::sort(out.begin(), out.end(), [](const VsBlockDef& a, const VsBlockDef& b) { return a.name < b.name; });
    return out;
}

inline bool VsWriteBlockFile(const VsBlockDef& d) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(d.path).parent_path(), ec);
    std::ofstream f(std::filesystem::u8path(d.path), std::ios::binary);
    if (!f) return false;
    f << d.text;
    return (bool)f;
}

struct VsMakeBlockResult : VsCollapseResult { VsBlockDef def; };

/// Make Reusable Block: collapse `selIn` to a function named `name` (the checks and the rules of VsCollapseToFunction, so the graph does
/// the same thing before and after) and save the function as a block file in `folder`. The graph gets the Call block in place of the
/// selection and a marked copy of the function. Refused (graph unchanged, `why` says what to change) when the selection cannot collapse,
/// the name is not a valid one or is used, or the file cannot be written.
inline VsMakeBlockResult VsMakeReusableBlock(VsEditGraph& g, const std::set<int>& selIn, const std::string& name, const std::string& folder) {
    namespace fsys = std::filesystem;
    VsMakeBlockResult r;
    auto refuse = [&](const std::string& why) { r.ok = false; r.why = why; return r; };
    if (!okay::vs::VsValidIdent(name)) return refuse("'" + name + "' is not a name a block can have. Use letters, digits and _, starting with a letter.");
    if (folder.empty()) return refuse("Save the project first: blocks are kept in the project's Blocks folder.");
    const fsys::path file = fsys::u8path(folder) / (name + kBlockExt);
    std::error_code ec;
    if (fsys::exists(file, ec)) return refuse("The project already has a block called " + name + ".");
    if (g.blockUse(name)) return refuse("This graph already uses a block called " + name + ".");
    VsEditGraph work = g;
    const VsCollapseResult c = VsCollapseToFunction(work, selIn, name);
    if (!c.ok) return refuse(c.why);
    std::set<int> ids;
    for (int id : selIn) if (g.find(id)) ids.insert(id);
    ids.insert(c.functionNode);
    if (c.returnNode >= 0) ids.insert(c.returnNode);
    VsBlockDef def;
    def.name = name; def.path = file.u8string();
    def.text = "# OkayVS block " + name + " (a reusable block: edit it in the Visual Script editor)\n" + VsSelectionText(work, ids);
    std::string why;
    if (!VsBlockTextOk(name, def.text, &why)) return refuse(why);
    if (!VsWriteBlockFile(def)) return refuse("The block's file could not be written (" + def.path + ").");
    VsEditGraph::BlockUse use;
    use.name = name;
    use.ids.assign(ids.begin(), ids.end());
    work.blockUses.push_back(std::move(use));
    work.dirty = true;
    g = std::move(work);
    static_cast<VsCollapseResult&>(r) = c;
    r.def = std::move(def);
    r.ok = true;
    return r;
}

/// The blocks of the graph that make up a block's copy are put right of and below everything else (out of the way: the canvas does not
/// draw them).
inline std::pair<float, float> VsBlockCopyCorner(const VsEditGraph& g) {
    float x = 0, y = 0;
    for (const auto& n : g.nodes) { x = std::min(x, n.x); y = std::max(y, n.y); }
    return {x, y + 400.0f};
}

/// Puts the block's function into the graph (a fresh copy, marked), replacing the graph's older copy when it has one. Returns false when
/// the text is not a valid block. The Call blocks that use it keep their wires where the pins still exist.
inline bool VsEmbedBlock(VsEditGraph& g, const VsBlockDef& def) {
    if (!VsBlockTextOk(def.name, def.text)) return false;
    float cx = 0, cy = 0;
    bool hadOld = false;
    if (const VsEditGraph::BlockUse* old = g.blockUse(def.name)) {
        float minX = 1e9f, minY = 1e9f;
        for (int id : old->ids) if (const VsEditNode* n = g.find(id)) { minX = std::min(minX, n->x); minY = std::min(minY, n->y); hadOld = true; }
        if (hadOld) { cx = minX; cy = minY; }
        const std::set<int> gone(old->ids.begin(), old->ids.end());
        g.nodes.erase(std::remove_if(g.nodes.begin(), g.nodes.end(), [&](const VsEditNode& n) { return gone.count(n.id) > 0; }), g.nodes.end());
        g.execLinks.erase(std::remove_if(g.execLinks.begin(), g.execLinks.end(), [&](const VsExecLink& l) { return gone.count(l.from) || gone.count(l.to); }), g.execLinks.end());
        g.dataLinks.erase(std::remove_if(g.dataLinks.begin(), g.dataLinks.end(), [&](const VsDataLink& l) { return gone.count(l.consumer) || gone.count(l.producer); }), g.dataLinks.end());
        g.blockUses.erase(std::remove_if(g.blockUses.begin(), g.blockUses.end(), [&](const VsEditGraph::BlockUse& b) { return b.name == def.name; }), g.blockUses.end());
    }
    if (!hadOld) { const auto c = VsBlockCopyCorner(g); cx = c.first; cy = c.second; }
    const std::set<int> made = VsPasteText(g, def.text, cx, cy);
    VsEditGraph::BlockUse use;
    use.name = def.name;
    use.ids.assign(made.begin(), made.end());
    g.blockUses.push_back(std::move(use));
    // A Call block keeps a wire only where its pin is still there (the block's parameters may have changed).
    for (const auto& n : g.nodes) {
        if (n.type != "CallFunction" || n.arg != def.name) continue;
        const VsDef* d = VsDefFor(g, n);
        const int ins = d ? (int)d->dataIn.size() : 0, outs = d ? (int)d->dataOut.size() : 0;
        g.dataLinks.erase(std::remove_if(g.dataLinks.begin(), g.dataLinks.end(), [&](const VsDataLink& l) {
            return (l.consumer == n.id && l.inPin >= ins) || (l.producer == n.id && l.outPin >= outs); }), g.dataLinks.end());
    }
    g.dirty = true;
    return true;
}

/// The block a Call block stands for: its name when the graph holds that block's copy.
inline bool VsIsBlockCall(const VsEditGraph& g, const VsEditNode& n) { return n.type == "CallFunction" && g.blockUse(n.arg) != nullptr; }

/// Adds a use of the block: a Call block at (x, y), and the block's copy when the graph has none yet. Returns the Call block's id (-1 when
/// the block is not valid).
inline int VsAddBlockUse(VsEditGraph& g, const VsBlockDef& def, float x, float y) {
    if (!g.blockUse(def.name) && !VsEmbedBlock(g, def)) return -1;
    const int id = g.add("CallFunction", x, y);
    g.find(id)->arg = def.name;
    return id;
}

/// The block's file changed: the graph's copy is replaced by the file's text. True when the graph changed (it was using the block and the
/// copy differed).
inline bool VsSyncBlock(VsEditGraph& g, const VsBlockDef& def) {
    const VsEditGraph::BlockUse* use = g.blockUse(def.name);
    if (!use) return false;
    VsEditGraph probe;
    probe.fromText(def.text);
    VsEditGraph copy;   // the copy as it stands, in the same form
    {
        std::set<int> ids(use->ids.begin(), use->ids.end());
        copy.fromText(VsSelectionText(g, ids));
    }
    auto sameShape = [](const VsEditGraph& a, const VsEditGraph& b) {
        if (a.nodes.size() != b.nodes.size() || a.execLinks.size() != b.execLinks.size() || a.dataLinks.size() != b.dataLinks.size()) return false;
        std::multiset<std::string> na, nb;
        for (const auto& n : a.nodes) na.insert(n.type + "|" + n.arg);
        for (const auto& n : b.nodes) nb.insert(n.type + "|" + n.arg);
        return na == nb;
    };
    if (sameShape(probe, copy)) return false;
    return VsEmbedBlock(g, def);
}

/// The block's file changed: every graph file under `folder` that uses it gets the new copy (a graph in `skip` is left alone: the editor
/// updates the tabs it has open itself). Returns how many files were rewritten.
inline int VsSyncBlockFiles(const std::string& folder, const VsBlockDef& def, const std::set<std::string>& skip = {}) {
    namespace fsys = std::filesystem;
    int changed = 0;
    if (folder.empty()) return 0;
    std::error_code ec;
    std::vector<fsys::path> files;
    for (fsys::recursive_directory_iterator it(fsys::u8path(folder), fsys::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && it->path().extension().u8string() == ".okayvs") files.push_back(it->path());
    for (const auto& p : files) {
        if (skip.count(p.u8string())) continue;
        std::ifstream in(p, std::ios::binary);
        std::stringstream ss; ss << in.rdbuf();
        const std::string text = ss.str();
        if (text.find("# block " + def.name) == std::string::npos) continue;
        VsEditGraph g;
        g.path = p.u8string();
        g.fromText(text);
        if (!VsSyncBlock(g, def)) continue;
        if (g.save(p.u8string())) ++changed;
    }
    return changed;
}

/// Would the selection become a block? (Tried on a copy; nothing is written.)
inline bool VsCanMakeBlock(const VsEditGraph& g, const std::set<int>& sel, std::string* why = nullptr) { return VsCanCollapse(g, sel, why); }

} // namespace okay::editor::vsed
