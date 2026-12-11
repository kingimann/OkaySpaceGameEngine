#pragma once
// Visual Script (docs/feature_map/14-visual-scripting.md 14.1, 14.10): the editable graph, with no drawing and no editor code.
// Blocks with positions, flow and value wires, comment frames, knots, variables and record types; the .okayvs text it reads and
// writes; the pin types of a block in a graph; copy and paste of a piece of graph. The Visual Script app (the program
// okay-visual-script and the editor's Visual Script window) edits exactly this object, and OkayBuilder (docs/design/okaybuilder.md)
// writes into it. It lived in editor/VisualScriptModel.hpp until OkayBuilder Stage 2 moved it here, unchanged; the editor's
// names (okay::editor::vsed::VsEditGraph and the rest) are aliases of these.
// Written for this project.
#include "okay/VisualScript/NodeGraph.hpp"
#include "okay/VisualScript/NodeAliases.hpp"    // CanonicalNodeType: renamed blocks load as their current name
#include "okay/VisualScript/QuickBlocks.hpp"
#include "okay/VisualScript/VsArrange.hpp"
#include "okay/VisualScript/VsApi.hpp"
#include "okay/VisualScript/VsBuiltins.hpp"
#include "okay/VisualScript/VsCustomNodes.hpp"
#include "okay/VisualScript/VsNodeRegistry.hpp"
#include "okay/VisualScript/VsDecl.hpp"
#include "okay/VisualScript/VsTypes.hpp"
#include "okay/VisualScript/VsValue.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay::vs {
/// What a new Quick block fills itself in from: the last key picked, the selected object, the scene's objects.
inline okay::vs::QbContext& VsQuickContext() { static okay::vs::QbContext c; return c; }

struct VsEditNode {
    int id; std::string type; std::string arg; float x = 0, y = 0;
    /// Values typed into unconnected data inputs (pin -> text as typed).
    std::map<int, std::string> pinDefault;
};

// A typed value as it goes into the file / OkayScript: numbers and true/false
// as-is, anything else as a "quoted string".
inline bool VsIsNumberOrBool(const std::string& v) {
    if (v == "true" || v == "false") return true;
    if (v.empty()) return false;
    char* end = nullptr;
    std::strtod(v.c_str(), &end);
    return end && *end == '\0';
}
// Quoted for the .okayvs file: \" and \\ escapes (the runtime reads the same).
inline std::string VsQuoted(const std::string& v) { return okay::vs::QuoteText(v); }
// A Const's text is a literal: a number / bool stays bare, an already-"quoted"
// string keeps its text (escaped), anything else is quoted if it has to be.
inline std::string VsConstField(const std::string& a) {
    if (VsIsNumberOrBool(a)) return a;
    if (a.size() >= 2 && a.front() == '"' && a.back() == '"') return okay::vs::QuoteText(a.substr(1, a.size() - 2));
    return okay::vs::QuoteIfNeeded(a);
}
// A layout coordinate as an int for the file (NaN / huge values clamp: the cast
// would be undefined).
inline long long VsCoord(float v) {
    if (!(v == v)) return 0;
    if (v > 1.0e9f) return 1000000000;
    if (v < -1.0e9f) return -1000000000;
    return (long long)v;
}
// A layout value read from a file: any number text (1e40, nan, inf too) as a
// float in the same +-1e9 range VsCoord saves (NaN -> 0). False if unreadable.
inline bool VsReadCoord(std::istream& in, float& out) {
    std::string t;
    if (!(in >> t)) return false;
    char* end = nullptr;
    const double d = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || *end) return false;
    out = d != d ? 0.0f : (float)std::max(-1.0e9, std::min(1.0e9, d));
    return true;
}
inline std::string VsLiteral(const std::string& v) { return VsIsNumberOrBool(v) ? v : VsQuoted(v); }
struct VsExecLink { int from, pin, to; };
struct VsDataLink { int consumer, inPin, producer, outPin; };

// A comment frame: a titled, tinted box that groups nodes (moves them with it).
struct VsComment { float x = 0, y = 0, w = 300, h = 200; std::string text = "Comment"; int color = 0; };

// A knot (reroute point): a dot a wire passes through, so long wires can go around blocks. Only where the wire is drawn
// changes: the runtime ignores `knot` lines. A flow wire is named by from / pin / to, a value wire by consumer / inPin
// (an input has one wire). A wire's knots are passed in the order they are listed.
struct VsKnot { bool exec = true; int a = 0, b = 0, c = 0; float x = 0, y = 0; };

// The runtime entry name an event node registers under ("" = not an event):
// "OnStart", "OnKey:space", "OnTimer:2", "OnEvent:Hit", "OnAnimEvent:step"...
// Spaces become '_' so the name stays one token (the runtime does the same).
/// A quick block that starts on its own event (no flow input) counts as the start of a script.
inline bool VsStartsOnItsOwn(const std::string& type) {
    const okay::vs::QuickBlock* b = okay::vs::FindQuickBlock(type);
    return b && !b->flowIn;
}
inline std::string VsEntryName(const std::string& type, const std::string& arg) {
    auto tok = [](std::string v, const char* d) {
        if (v.empty()) v = d;
        for (char& c : v) if (c == ' ' || c == '\t') c = '_';
        return v;
    };
    if (type == "OnStart" || type == "OnUpdate" || type == "OnCollision" || type == "OnOverlapBegin" ||
        type == "OnClick" || type == "OnCollisionExit" || type == "OnOverlapEnd" ||
        type == "OnMouseEnter" || type == "OnMouseExit" || type == "OnMouseDown" || type == "OnMouseUp" ||
        type == "OnMouseOver" || type == "OnCollisionStay" || type == "OnLateUpdate" ||
        type == "OnOverlapContinue" ||
        type == "OnFixedUpdate" || type == "OnDestroy" || type == "OnEnable" || type == "OnDisable" ||
        type == "OnObjectPlaced" || type == "OnObjectRemoved" || type == "OnLogicSignal" ||
        type == "OnCheatDetected" || type == "OnValidateRpc" || type == "OnValidateHit" ||
        type == "OnItemAdded" || type == "OnItemRemoved" || type == "OnInventoryFull" ||
        type == "OnItemUsed" || type == "OnEquip" || type == "OnCraft" ||
        type == "OnDialogueEvent" || type == "OnDialogueEnd" || type == "OnQuestStarted" || type == "OnQuestCompleted" ||
        type == "OnQuestFailed" || type == "OnObjectiveCompleted" || type == "OnQuestEvent" ||
        type == "OnPlayerJoined" || type == "OnPlayerLeft" || type == "OnOwnershipChanged" || type == "OnHostMigrated") return type;
    if (type == "OnAnimEvent") return arg.empty() ? std::string("OnAnimEvent") : "OnAnimEvent:" + tok(arg, "");
    if (type == "OnSequenceEvent") return arg.empty() ? std::string("OnSequenceEvent") : "OnSequenceEvent:" + tok(arg, "");
    if (type == "OnKey")   return "OnKey:" + tok(arg, "space");
    if (type == "OnKeyUp") return "OnKeyUp:" + tok(arg, "space");
    if (type == "OnTimer") return "OnTimer:" + tok(arg, "1");
    if (type == "OnEvent") return "OnEvent:" + tok(arg, "Event");
    if (type == "OnNetRpc") return "OnNetRpc:" + tok(arg, "rpc");
    if (type == "OnNetworkEvent") return "OnNetworkEvent:" + tok(arg, "event");
    if (type == "OnVarChanged" || type == "OnSceneVarChanged" || type == "OnGlobalVarChanged") return type + ":" + tok(arg, "x");
    if (type == "OnApplicationPause" || type == "OnLowMemory" || type == "OnDeviceButton" || type == "OnPermissionResult" ||
        type == "OnOrientationChanged" || type == "OnSafeAreaChanged") return type;
    if (type == "OnLanguageChanged" || type == "OnInteract" || type == "OnDeath" || type == "OnHealthChanged" || type == "OnDamaged") return type;
    if (type == "OnButtonClicked") return "OnButtonClicked:" + tok(arg, "Button");
    if (type == "OnTagEnter" || type == "OnTagStay" || type == "OnTagExit" || type == "OnCollisionTag")
        return type + ":" + tok(arg, "Player");
    if (type == "OnTap" || type == "OnDoubleTap" || type == "OnLongPress" || type == "OnPinch" || type == "OnRotate")
        return type;
    if (type == "OnSwipe") return arg.empty() ? std::string("OnSwipe") : "OnSwipe:" + tok(arg, "");
    if (type == "OnAction") return "OnAction:" + tok(arg, "interact");
    if (type == "OnActionUp") return "OnActionUp:" + tok(arg, "interact");
    if (type == "OnActionHeld") return "OnActionHeld:" + tok(arg, "interact");
    return {};
}


inline bool IsSwitchNode(const std::string& t) { return t == "SwitchString" || t == "SwitchCases"; }
/// Cases in a Switch node's text field (comma separated). Empty pieces are dropped.
inline std::vector<std::string> VsEditorSwitchCases(const std::string& arg) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        std::size_t b = 0, e = cur.size();
        while (b < e && std::isspace(static_cast<unsigned char>(cur[b]))) ++b;
        while (e > b && std::isspace(static_cast<unsigned char>(cur[e - 1]))) --e;
        if (e > b) out.push_back(cur.substr(b, e - b));
        cur.clear();
    };
    for (char c : arg) { if (c == ',') flush(); else cur.push_back(c); }
    if (!cur.empty()) flush();
    if (out.size() > 63) out.resize(63);
    return out;
}

struct VsEditGraph {
    std::vector<VsEditNode> nodes;
    std::vector<VsExecLink> execLinks;
    std::vector<VsDataLink> dataLinks;
    std::vector<VsComment> comments;
    std::vector<VsKnot> knots;       // reroute points on wires (layout only)
    // Declared variables: `decl name Type scope literal` lines (typed) and old
    // `var name value` lines (typed = false: object scope, type from the value).
    // The defaults are what the Inspector edits. Kept across save.
    struct Exposed {
        std::string name;
        std::string value;               // the default: a literal for typed rows, the old plain text otherwise
        std::string type = "Number";     // Number, Bool, Text, Vector3, Color, Object, List, List<T>, Map, Map<T>, or a struct
        std::string scope = "object";    // object (this graph's own), scene, global
        bool typed = false;
    };
    std::vector<Exposed> vars;
    /// `struct Name field:Type=literal ...` lines: record types a variable can have.
    struct StructFieldEd { std::string name, type = "Number", value; };
    struct StructEd { std::string name; std::vector<StructFieldEd> fields; };
    std::vector<StructEd> structs;
    int nextId = 1;
    /// The number the next OkayBuilder section gets (s1, s2 ...; never given twice, docs/design/okaybuilder.md 6.1). 1 = no
    /// section was ever made: the file then has no section mark.
    int nextSection = 1;
    std::string path;      // .okayvs file (empty = unsaved)
    bool dirty = false;
    /// The `nodelib` lines the file had (custom-node scripts). Saved again while a node of a missing type is in the graph;
    /// the scripts of the custom nodes it has are always saved (nodeLibText).
    std::vector<std::string> nodeLibs;
    /// Lines this editor does not maintain: '#' comment lines (OkayBuilder's `#ob ...` records are comments, docs/design/okaybuilder.md
    /// 6.1; a person's own notes too) and lines of a kind it does not know (a newer editor's, `format` / `section` / `own`). Kept as
    /// they were read and saved again unchanged after everything else, in file order, so a save does not damage a file from
    /// another version. Not kept: the editor's own first line and its `#ob ids` line, which it writes itself.
    std::vector<std::string> keptLines;
private:
    mutable std::string m_declKey, m_declError;
    mutable std::vector<okay::vs::VarDecl> m_decls;
    mutable std::vector<okay::vs::StructDef> m_structDefs;
    void refreshDecls() const {
        if (vars.empty() && structs.empty()) {   // asked for every wire's pin types every frame: no text to build for no declarations
            if (!m_declKey.empty() || !m_decls.empty() || !m_structDefs.empty() || !m_declError.empty()) {
                m_declKey.clear(); m_decls.clear(); m_structDefs.clear(); m_declError.clear();
            }
            return;
        }
        const std::string key = declText();
        if (key == m_declKey && !key.empty()) return;
        if (key.empty()) { m_declKey.clear(); m_decls.clear(); m_structDefs.clear(); m_declError.clear(); return; }
        m_declKey = key; m_decls.clear(); m_structDefs.clear(); m_declError.clear();
        std::string err;
        if (auto g = okay::vs::NodeGraph::Parse(key, &err)) { m_decls = g->Decls(); m_structDefs = g->Structs(); }
        else {
            m_declError = err;
            // Struct names alone still let a type be picked while a default is wrong.
            for (const auto& st : structs) m_structDefs.push_back({st.name, {}});
        }
    }
public:

    VsEditNode* find(int id) { for (auto& n : nodes) if (n.id == id) return &n; return nullptr; }
    const VsEditNode* find(int id) const { for (const auto& n : nodes) if (n.id == id) return &n; return nullptr; }
    /// The text a new block of these types starts with (a name or a number it needs). A hand-kept list: every type in it must
    /// be a block the editor lists (tests/test_vs_lists.cpp checks it).
    static const std::map<std::string, std::string>& StartArgs() {
        static const std::map<std::string, std::string> kArg = {
            {"Compare", ">"}, {"Timer", "1"}, {"Const", "0"}, {"OnKey", "space"}, {"OnKeyUp", "space"},
            {"OnTimer", "1"}, {"OnEvent", "Event"}, {"OnNetRpc", "rpc"}, {"SendEvent", "Event"}, {"BroadcastEvent", "Event"},
            {"NetSendEvent", "event"}, {"OnNetworkEvent", "event"},
            {"NetObjRpc", "rpc"}, {"SyncVarSet", "var"}, {"SyncVarGet", "var"},
            {"SetObjectVar", "hp"}, {"GetObjectVar", "hp"}, {"SaveValue", "score"}, {"LoadValue", "score"},
            {"Format", "Score: {0}"}, {"FindWithTag", "Player"}, {"CountWithTag", "Enemy"}, {"FindObject", "Player"},
            {"NearestWithTag", "Enemy"}, {"Teleport", "self"},
            {"ShowUI", "self"}, {"HideUI", "self"}, {"Delay", "1"}, {"Action", "log Hello"},
            {"FollowPath", "0,0,0; 2,0,0"}, {"Patrol", "0,0,0; 3,0,0; 3,0,3"},
            {"OnTagEnter", "Player"}, {"OnTagStay", "Player"}, {"OnTagExit", "Player"}, {"OnCollisionTag", "Player"},
            {"OnAction", "interact"}, {"OnActionUp", "interact"}, {"OnActionHeld", "interact"},
            {"Countdown", "5"}, {"Ammo", "6"}, {"CrossfadeClip", "Idle"}, {"TweenPosition", "inout"},
            {"TweenRotation", "inout"}, {"TweenScale", "inout"}, {"TweenColor", "inout"},
            {"Condition", "always"}, {"Actions", "log Hello"},
            {"SetBuildPalette", "Block=Assets/block.okayprefab"}, {"SaveCreation", "creation"}, {"LoadCreation", "creation"},
            {"AddItem", "item"}, {"RemoveItem", "item"}, {"HasItem", "item"}, {"ItemCount", "item"}, {"EquipItem", "item"},
            {"CraftItem", "item"}, {"LootRoll", "loot"}, {"SpawnPickup", "item"}, {"SetWeapon", "sword"}};
        return kArg;
    }
    int add(const std::string& type, float x, float y) {
        VsEditNode n; n.id = nextId++; n.type = okay::vs::CanonicalNodeType(type); n.x = x; n.y = y;   // a renamed block: its current name
        if (auto it = StartArgs().find(n.type); it != StartArgs().end()) n.arg = it->second;
        // A custom node starts with the defaults its script declares (@in Value: Number = 1), shown in its input boxes.
        if (okay::vs::IsCustomNodeType(type)) {
            okay::vs::VsNodeInfo info;
            if (okay::vs::CustomVsNodeInfo(type, info))
                for (std::size_t i = 0; i < info.ins.size(); ++i)
                    if (!info.ins[i].def.empty()) n.pinDefault[(int)i] = info.ins[i].def;
        }
        // A quick block starts with the values its fields show, so it works the moment it is dropped.
        if (const okay::vs::QuickBlock* qb = okay::vs::FindQuickBlock(type)) {
            int pin = 0;
            for (const okay::vs::QbField& f : okay::vs::QbAllFields(*qb)) n.pinDefault[pin++] = okay::vs::QbSmartDefault(f, VsQuickContext());
        }
        nodes.push_back(n); dirty = true; return n.id;
    }
    void removeNode(int id) {
        nodes.erase(std::remove_if(nodes.begin(), nodes.end(),
                    [&](const VsEditNode& n){ return n.id == id; }), nodes.end());
        execLinks.erase(std::remove_if(execLinks.begin(), execLinks.end(),
                    [&](const VsExecLink& l){ return l.from == id || l.to == id; }), execLinks.end());
        dataLinks.erase(std::remove_if(dataLinks.begin(), dataLinks.end(),
                    [&](const VsDataLink& l){ return l.consumer == id || l.producer == id; }), dataLinks.end());
        dirty = true;
    }
    /// Remove every wire on one pin (kind 0 exec / 1 data, side 0 in / 1 out). Returns how many.
    int unlinkPin(int node, int kind, int side, int pin) {
        std::size_t before = execLinks.size() + dataLinks.size();
        if (kind == 0)
            execLinks.erase(std::remove_if(execLinks.begin(), execLinks.end(), [&](const VsExecLink& l) {
                return side == 1 ? (l.from == node && l.pin == pin) : l.to == node; }), execLinks.end());
        else
            dataLinks.erase(std::remove_if(dataLinks.begin(), dataLinks.end(), [&](const VsDataLink& l) {
                return side == 1 ? (l.producer == node && l.outPin == pin) : (l.consumer == node && l.inPin == pin); }), dataLinks.end());
        int n = (int)(before - execLinks.size() - dataLinks.size());
        if (n) dirty = true;
        return n;
    }
    /// Add a flow wire. An exec output may have any number of wires: they run in the
    /// order they were added (the order of the `exec` lines in the file). The same wire
    /// twice is one wire.
    void linkExec(int from, int pin, int to) {
        for (const auto& l : execLinks) if (l.from == from && l.pin == pin && l.to == to) return;
        execLinks.push_back({from, pin, to}); dirty = true;
    }
    /// Remove one flow wire, leaving the other wires on the same pin. False if there was none.
    bool unlinkExec(int from, int pin, int to) {
        const auto it = std::find_if(execLinks.begin(), execLinks.end(),
                    [&](const VsExecLink& l){ return l.from == from && l.pin == pin && l.to == to; });
        if (it == execLinks.end()) return false;
        execLinks.erase(it); dirty = true; return true;
    }
    void linkData(int consumer, int inPin, int producer, int outPin) {
        dataLinks.erase(std::remove_if(dataLinks.begin(), dataLinks.end(),
                    [&](const VsDataLink& l){ return l.consumer == consumer && l.inPin == inPin; }), dataLinks.end());
        dataLinks.push_back({consumer, inPin, producer, outPin}); dirty = true;
    }

    /// The struct and variable lines of the file (what a Parse of just the declarations needs).
    std::string declText() const {
        std::ostringstream o;
        for (const auto& st : structs) {
            o << "struct " << st.name;
            for (const auto& f : st.fields) {
                std::string tok = f.name + ":" + f.type;
                if (!f.value.empty()) tok += "=" + f.value;
                o << ' ' << okay::vs::QuoteIfNeeded(tok);
            }
            o << "\n";
        }
        for (const auto& v : vars) {
            if (v.typed) {
                o << "decl " << v.name << ' ' << okay::vs::QuoteIfNeeded(v.type) << ' ' << v.scope;
                if (!v.value.empty()) o << ' ' << okay::vs::QuoteText(v.value);   // blank = the type's default
                o << "\n";
            }
            else o << "var " << v.name << ' ' << okay::vs::QuoteIfNeeded(v.value) << "\n";
        }
        return o.str();
    }
    /// The declarations as the runtime reads them. Empty (with `declError()` saying why) when
    /// the declaration lines don't load.
    const std::vector<okay::vs::VarDecl>& typedDecls() const { refreshDecls(); return m_decls; }
    const std::vector<okay::vs::StructDef>& structDefs() const { refreshDecls(); return m_structDefs; }
    const std::string& declError() const { refreshDecls(); return m_declError; }
    /// Add a typed variable at its type's default. False (with `err`) for a bad or repeated name or type.
    bool declare(const std::string& name, const std::string& type, const std::string& scope, std::string* err = nullptr) {
        auto bad = [&](const std::string& m) { if (err) *err = m; return false; };
        if (!okay::vs::VsValidIdent(name)) return bad("'" + name + "' isn't a valid variable name (letters, digits and _, not starting with a digit)");
        okay::vs::VarScope sc;
        if (!okay::vs::VarScopeFromName(scope, sc)) return bad("the scope must be object, scene or global");
        for (const auto& v : vars) if (v.name == name && v.scope == scope) return bad("there is already a " + scope + " variable named '" + name + "'");
        std::string terr;
        okay::vs::VarType vt;
        if (!okay::vs::ParseVarType(type, structDefs(), vt, &terr)) return bad(terr);
        Exposed e; e.name = name; e.type = okay::vs::VarTypeText(vt); e.scope = okay::vs::VarScopeName(sc); e.typed = true;
        e.value = okay::vs::VsToLiteral(okay::vs::VsDefaultFor(vt, structDefs()));
        vars.push_back(e); dirty = true; m_declKey.clear();
        return true;
    }
    /// Change a variable's type; the default is converted when it fits, else reset.
    bool setVarType(std::size_t i, const std::string& type, std::string* err = nullptr) {
        if (i >= vars.size()) return false;
        okay::vs::VarType vt;
        if (!okay::vs::ParseVarType(type, structDefs(), vt, err)) return false;
        okay::vs::VsValue cur;
        const bool had = okay::vs::VsParseTyped(vt, vars[i].value, structDefs(), cur);
        vars[i].type = okay::vs::VarTypeText(vt); vars[i].typed = true;
        vars[i].value = okay::vs::VsToLiteral(had ? cur : okay::vs::VsDefaultFor(vt, structDefs()));
        dirty = true; m_declKey.clear();
        return true;
    }
    /// Set a variable's default from literal text. False (with `err`) when it doesn't fit the type.
    bool setVarDefault(std::size_t i, const std::string& literal, std::string* err = nullptr) {
        if (i >= vars.size()) return false;
        okay::vs::VarType vt;
        if (!okay::vs::ParseVarType(vars[i].type, structDefs(), vt, err)) return false;
        okay::vs::VsValue v;
        if (!okay::vs::VsParseTyped(vt, literal, structDefs(), v, err)) return false;
        vars[i].value = okay::vs::VsToLiteral(v); vars[i].typed = true; dirty = true; m_declKey.clear();
        return true;
    }
    bool setVarScope(std::size_t i, const std::string& scope, std::string* err = nullptr) {
        if (i >= vars.size()) return false;
        okay::vs::VarScope sc;
        if (!okay::vs::VarScopeFromName(scope, sc)) { if (err) *err = "the scope must be object, scene or global"; return false; }
        const std::string name = okay::vs::VarScopeName(sc);
        for (std::size_t k = 0; k < vars.size(); ++k)
            if (k != i && vars[k].name == vars[i].name && vars[k].scope == name) { if (err) *err = "there is already a " + name + " variable named '" + vars[i].name + "'"; return false; }
        vars[i].scope = name; vars[i].typed = true; dirty = true; m_declKey.clear();
        return true;
    }
    bool renameVar(std::size_t i, const std::string& name, std::string* err = nullptr) {
        if (i >= vars.size()) return false;
        if (!okay::vs::VsValidIdent(name)) { if (err) *err = "'" + name + "' isn't a valid variable name"; return false; }
        for (std::size_t k = 0; k < vars.size(); ++k)
            if (k != i && vars[k].name == name && vars[k].scope == vars[i].scope) { if (err) *err = "there is already a variable named '" + name + "'"; return false; }
        const std::string old = vars[i].name;
        vars[i].name = name; dirty = true; m_declKey.clear();
        // Nodes naming the old variable follow the rename.
        for (auto& n : nodes)
            if (n.arg == old && VarBlockScope(n.type) == vars[i].scope) n.arg = name;
        // So does OkayBuilder's record of a shared or private variable (`#ob var <key> <scope> <name> ...`): the variable keeps its
        // identity, and the blocks that follow are not hand edits (docs/design/okaybuilder.md 6.3, 6.4).
        for (std::string& l : keptLines) {
            if (l.compare(0, 8, "#ob var ") != 0) continue;
            std::istringstream is(l.substr(8));
            std::string key, sc, nm;
            if (!(is >> key >> sc >> nm) || sc != vars[i].scope || nm != old) continue;
            l = "#ob var " + key + " " + sc + " " + name + l.substr(8 + key.size() + 1 + sc.size() + 1 + nm.size());
        }
        return true;
    }
    /// The scope of the variable a block names in its text field ("object", "scene", "global"), "" for a block that names none.
    /// A hand-kept list (renameVar follows it); tests/test_vs_types.cpp checks every type in it is a block.
    static const char* VarBlockScope(const std::string& t) {
        if (t == "GetVar" || t == "SetVar" || t == "AddVar" || t == "ToggleVar" || t == "HasVar" || t == "OnVarChanged") return "object";
        if (t == "GetSceneVar" || t == "SetSceneVar" || t == "AddSceneVar" || t == "OnSceneVarChanged") return "scene";
        if (t == "GetGlobalVar" || t == "SetGlobalVar" || t == "AddGlobalVar" || t == "OnGlobalVarChanged") return "global";
        return "";
    }
    /// Every type VarBlockScope knows (for the test of the list).
    static std::vector<std::string> VarBlockTypes() {
        return {"GetVar", "SetVar", "AddVar", "ToggleVar", "HasVar", "OnVarChanged", "GetSceneVar", "SetSceneVar", "AddSceneVar",
                "OnSceneVarChanged", "GetGlobalVar", "SetGlobalVar", "AddGlobalVar", "OnGlobalVarChanged"};
    }
    void removeVar(std::size_t i) { if (i < vars.size()) { vars.erase(vars.begin() + (long)i); dirty = true; m_declKey.clear(); } }
    bool declareStruct(const std::string& name, std::string* err = nullptr) {
        if (!okay::vs::VsValidIdent(name)) { if (err) *err = "'" + name + "' isn't a valid struct name"; return false; }
        for (const auto& st : structs) if (st.name == name) { if (err) *err = "there is already a struct named '" + name + "'"; return false; }
        structs.push_back({name, {}}); dirty = true; m_declKey.clear(); return true;
    }
    bool addStructField(std::size_t si, const std::string& name, const std::string& type, std::string* err = nullptr) {
        if (si >= structs.size()) return false;
        if (!okay::vs::VsValidIdent(name)) { if (err) *err = "'" + name + "' isn't a valid field name"; return false; }
        for (const auto& f : structs[si].fields) if (f.name == name) { if (err) *err = "the struct already has a field '" + name + "'"; return false; }
        // A field may use only structs listed before this one (a struct can't hold itself).
        std::vector<okay::vs::StructDef> before;
        for (std::size_t k = 0; k < si; ++k) before.push_back({structs[k].name, {}});
        okay::vs::VarType vt;
        if (!okay::vs::ParseVarType(type, before, vt, err)) return false;
        structs[si].fields.push_back({name, okay::vs::VarTypeText(vt), ""}); dirty = true; m_declKey.clear();
        return true;
    }
    void removeStructField(std::size_t si, std::size_t fi) {
        if (si < structs.size() && fi < structs[si].fields.size()) { structs[si].fields.erase(structs[si].fields.begin() + (long)fi); dirty = true; m_declKey.clear(); }
    }
    /// Remove a struct; variables of that type go back to Any-typed maps.
    void removeStruct(std::size_t si) {
        if (si >= structs.size()) return;
        const std::string n = structs[si].name;
        structs.erase(structs.begin() + (long)si);
        for (auto& v : vars) if (v.type == n) { v.type = "Map"; }
        dirty = true; m_declKey.clear();
    }
    /// Call after editing `vars` / `structs` fields directly.
    void declsChanged() { m_declKey.clear(); dirty = true; }

    /// The `nodelib` path a graph saved at `graphPath` uses for the script `script`: relative to the deepest folder above the
    /// graph that holds the script (so a project's Assets/ folder when both are in it), which is where ResolveCustomNodeLib
    /// looks. The script's path as given when the graph has no file yet.
    static std::string NodeLibPath(const std::string& script, const std::string& graphPath) {
        namespace fsys = std::filesystem;
        if (graphPath.empty() || script.empty()) return script;
        std::error_code ec;
        const fsys::path s = fsys::weakly_canonical(fsys::u8path(script), ec);
        fsys::path dir = fsys::weakly_canonical(fsys::u8path(graphPath), ec).parent_path();
        for (int up = 0; up < 16 && !dir.empty(); ++up) {
            const fsys::path rel = s.lexically_relative(dir);
            const std::string r = rel.generic_u8string();
            if (!r.empty() && r.rfind("..", 0) != 0 && !rel.is_absolute()) return r;
            if (dir.parent_path() == dir) break;
            dir = dir.parent_path();
        }
        return script;
    }
    /// The `nodelib` lines to save: the script of each custom node in the graph, then (while one of its custom nodes is missing)
    /// the lines the file had.
    std::string nodeLibText() const {
        std::vector<std::string> libs;
        bool missing = false;
        for (const auto& n : nodes) {
            if (!okay::vs::IsCustomNodeType(n.type)) continue;
            okay::vs::VsNodeInfo info;
            if (!okay::vs::CustomVsNodeInfo(n.type, info) || info.source.empty()) { missing = true; continue; }
            const std::string p = NodeLibPath(info.source, path);
            if (std::find(libs.begin(), libs.end(), p) == libs.end()) libs.push_back(p);
        }
        if (missing) for (const auto& l : nodeLibs) if (std::find(libs.begin(), libs.end(), l) == libs.end()) libs.push_back(l);
        std::string o;
        for (const auto& l : libs) o += "nodelib " + okay::vs::QuoteText(l) + "\n";
        return o;
    }
    /// The id the next block gets, when it is more than "the highest id + 1" (the highest blocks were deleted): the value of the
    /// `#ob ids <n>` line that keeps a deleted block's id from being given to a new one after a save and load. 0 = no line is
    /// needed. The line is a comment on purpose: a game or a player's content check from before it existed skips comments, and
    /// would warn about or refuse a line kind it does not know.
    static constexpr const char* kHeaderLine = "# OkayVS graph (edited in the Visual Script editor)";
    static constexpr const char* kIdsComment = "#ob ids ";
    /// Once OkayBuilder has written a section, the first record carries the format, the next block id and the next section
    /// number: `#ob 1 ids <n> s <k>` (docs/design/okaybuilder.md 6.1).
    static constexpr const char* kMarksComment = "#ob 1 ids ";
    int idsLineValue() const {
        int maxId = 0;
        for (const auto& n : nodes) maxId = std::max(maxId, n.id);
        return nextId > maxId + 1 ? nextId : 0;
    }
    /// A block's `node` line as the file has it: "node <id> <type> <text field>".
    static std::string NodeLine(const VsEditNode& n) {
        std::string line = "node " + std::to_string(n.id) + ' ' + n.type;
        if (!n.arg.empty()) line += ' ' + (n.type == "Const" ? VsConstField(n.arg) : okay::vs::QuoteIfNeeded(n.arg));
        return line;
    }
    std::string toText() const {
        std::ostringstream o;
        o << kHeaderLine << "\n";
        if (nextSection > 1) o << kMarksComment << std::max(nextId, 1) << " s " << nextSection << "\n";   // OkayBuilder wrote sections
        else if (const int ids = idsLineValue()) o << kIdsComment << ids << "\n";
        o << nodeLibText();
        o << declText();
        for (const auto& n : nodes) {
            o << NodeLine(n) << "\n";
            for (const auto& kv : n.pinDefault)
                if (!kv.second.empty()) o << "default " << n.id << ' ' << kv.first << ' ' << VsLiteral(kv.second) << "\n";
            o << "pos " << n.id << ' ' << VsCoord(n.x) << ' ' << VsCoord(n.y) << "\n";
            // Event nodes register their entry (an On Anim Event / Key / Timer /
            // Custom Event carries its name: "OnKey:space", "OnEvent:Hit").
            std::string en = VsEntryName(n.type, n.arg);
            if (!en.empty()) o << "entry " << okay::vs::QuoteIfNeeded(en) << ' ' << n.id << "\n";
        }
        for (const auto& l : execLinks) o << "exec " << l.from << ' ' << l.pin << ' ' << l.to << "\n";
        for (const auto& l : dataLinks) o << "data " << l.consumer << ' ' << l.inPin << ' ' << l.producer << ' ' << l.outPin << "\n";
        for (const auto& c : comments)
            o << "comment " << VsCoord(c.x) << ' ' << VsCoord(c.y) << ' ' << VsCoord(c.w) << ' ' << VsCoord(c.h) << ' ' << c.color << ' ' << VsQuoted(c.text) << "\n";
        for (const auto& k : knots)
            if (knotWireExists(k)) o << "knot " << (k.exec ? 'e' : 'd') << ' ' << k.a << ' ' << k.b << ' ' << k.c << ' ' << VsCoord(k.x) << ' ' << VsCoord(k.y) << "\n";
        for (const auto& l : keptLines) o << l << "\n";
        return o.str();
    }
    bool save(const std::string& p) {
        std::ofstream f(p, std::ios::binary);
        if (!f) return false;
        f << toText();
        path = p; dirty = false; return true;
    }
    /// True while the wire a knot sits on is still there.
    bool knotWireExists(const VsKnot& k) const {
        if (k.exec) { for (const auto& l : execLinks) if (l.from == k.a && l.pin == k.b && l.to == k.c) return true; return false; }
        for (const auto& l : dataLinks) if (l.consumer == k.a && l.inPin == k.b) return true;
        return false;
    }
    /// Forget knots whose wire is gone.
    void pruneKnots() {
        knots.erase(std::remove_if(knots.begin(), knots.end(), [&](const VsKnot& k) { return !knotWireExists(k); }), knots.end());
    }
    void clear() { nodes.clear(); execLinks.clear(); dataLinks.clear(); comments.clear(); knots.clear(); vars.clear(); structs.clear(); nodeLibs.clear(); keptLines.clear(); m_declKey.clear(); nextId = 1; nextSection = 1; path.clear(); dirty = false; }
    bool load(const std::string& p) {
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        std::stringstream ss; ss << f.rdbuf();
        path = p;   // first: the graph's custom-node scripts are found beside it
        fromText(ss.str());
        path = p; dirty = false;
        return true;
    }
    /// Replace the graph with OkayVS text (keeps the path). Used by load, undo and paste. The same three steps the loading bar's
    /// loader (VsGraphLoadJob, VisualScriptLoad.hpp) spreads over frames: beginText, textLine for each line, endText.
    void fromText(const std::string& text) {
        beginText(text);
        LoadState st;
        std::istringstream f(text);
        std::string line;
        while (std::getline(f, line)) textLine(line, st);
        endText(st);
    }
    /// What a load keeps between lines: the highest id, the `ids` line's value (the id the next block gets, when the file says),
    /// and each node's index by id (a lookup per line instead of a search).
    struct LoadState { int maxId = 0; int storedNext = 0; std::unordered_map<int, std::size_t> index; };
    void beginText(const std::string& text) {
        std::string keepPath = path;
        clear(); path = keepPath;
        // The custom-node scripts it names: loaded (once; again when they changed) so their nodes have pins.
        if (text.find("nodelib") != std::string::npos) {
            nodeLibs = okay::vs::CustomNodeLibsInGraphText(text);
            okay::vs::LoadCustomNodeLibs(text, path);
        }
    }
    /// True when an OkayVS line makes a node ("node <id> <type> ..."): the loader counts these as its "nodes".
    static bool IsNodeLine(const std::string& line) {
        const std::size_t a = line.find_first_not_of(" \t");
        return a != std::string::npos && line.compare(a, 5, "node ") == 0;
    }
    void textLine(const std::string& line, LoadState& st) {
        int& maxId = st.maxId;
        auto find = [&](int id) -> VsEditNode* {
            auto it = st.index.find(id);
            return it == st.index.end() ? nullptr : &nodes[it->second];
        };
        {
            // A '#' starts a comment line; inside quotes it's text (Format "#{0}").
            if (const std::size_t first = line.find_first_not_of(" \t"); first != std::string::npos && line[first] == '#') {
                // Our own two comment lines are written again by toText; `#ob ids <n>` is read here (the plain `ids <n>` line
                // below means the same). Every other comment is kept.
                std::string c = line.substr(first);
                while (!c.empty() && (c.back() == '\r' || c.back() == ' ' || c.back() == '\t')) c.pop_back();
                if (c == kHeaderLine) return;
                if (c.compare(0, std::strlen(kIdsComment), kIdsComment) == 0) {
                    std::istringstream is(c.substr(std::strlen(kIdsComment)));
                    int n = 0; std::string more;
                    if ((is >> n) && n > 0 && !(is >> more)) { st.storedNext = std::max(st.storedNext, n); return; }
                }
                if (c.compare(0, std::strlen(kMarksComment), kMarksComment) == 0) {   // `#ob 1 ids <n> s <k>`
                    std::istringstream is(c.substr(std::strlen(kMarksComment)));
                    int n = 0, k = 0; std::string sw, more;
                    if ((is >> n >> sw >> k) && n > 0 && sw == "s" && k > 0 && !(is >> more)) {
                        st.storedNext = std::max(st.storedNext, n);
                        nextSection = std::max(nextSection, k);
                        return;
                    }
                }
                keepLine(line);
                return;
            }
            std::istringstream ls(line); std::string kind; ls >> kind;
            auto restOf = [&](std::istringstream& is) {   // the rest of the line, unquoted
                std::string r; std::getline(is, r);
                std::size_t a = r.find_first_not_of(" \t"); if (a == std::string::npos) return std::string();
                r = r.substr(a);
                while (!r.empty() && (r.back() == ' ' || r.back() == '\t' || r.back() == '\r')) r.pop_back();
                std::string un;
                if (okay::vs::ParseQuoted(r, un)) return un;   // one "quoted" field: unescape it
                if (r.size() >= 2 && r.front() == '"' && r.back() == '"') r = r.substr(1, r.size() - 2);
                return r;
            };
            if (kind == "node") {
                VsEditNode n;
                if (!(ls >> n.id >> n.type) || n.id < 0 || n.id == std::numeric_limits<int>::max()) return;   // no id to give the next node
                n.type = okay::vs::CanonicalNodeType(n.type);   // a renamed block ("Translate") loads, and is saved, as its current name
                n.arg = restOf(ls);
                st.index.emplace(n.id, nodes.size());   // the first node with an id is the one found, as before
                nodes.push_back(n); maxId = std::max(maxId, n.id);
            } else if (kind == "default") {
                int id = 0, pin = 0; ls >> id >> pin;
                std::string v = restOf(ls);
                if (auto* n = find(id)) n->pinDefault[pin] = v;
            } else if (kind == "pos") {
                int id = 0; float x = 0, y = 0;
                if (!(ls >> id) || !VsReadCoord(ls, x) || !VsReadCoord(ls, y)) return;
                if (auto* n = find(id)) { n->x = x; n->y = y; }
            } else if (kind == "exec") {
                VsExecLink l{};
                if (ls >> l.from >> l.pin >> l.to) execLinks.push_back(l);
            } else if (kind == "data") {
                VsDataLink l{};
                if (ls >> l.consumer >> l.inPin >> l.producer >> l.outPin) dataLinks.push_back(l);
            } else if (kind == "var") {
                std::string name;
                ls >> name;
                std::string v = restOf(ls);
                if (!name.empty()) {
                    Exposed e; e.name = name; e.value = v;
                    float probe = 0;
                    e.type = (v == "true" || v == "false") ? "Bool" : okay::vs::VsParseFinite(v, probe) ? "Number" : "Text";
                    vars.push_back(e);
                }
            } else if (kind == "decl" || kind == "struct") {
                const std::vector<std::string> t = okay::vs::TokenizeLine(line);
                auto unq = [](std::string x) { if (x.size() >= 2 && x.front() == '"' && x.back() == '"') x = x.substr(1, x.size() - 2); return x; };
                if (kind == "decl" && t.size() >= 4) {
                    Exposed e; e.name = unq(t[1]); e.type = unq(t[2]); e.scope = unq(t[3]); e.typed = true;
                    e.value = t.size() > 4 ? unq(t[4]) : std::string();
                    if (!e.name.empty()) vars.push_back(e);
                } else if (kind == "struct" && t.size() >= 2) {
                    StructEd st; st.name = unq(t[1]);
                    for (std::size_t k = 2; k < t.size(); ++k) {
                        const std::string f = unq(t[k]);
                        const auto colon = f.find(':');
                        if (colon == std::string::npos) continue;
                        StructFieldEd sf; sf.name = f.substr(0, colon);
                        std::string ty = f.substr(colon + 1);
                        const auto eq = ty.find('=');
                        if (eq != std::string::npos) { sf.value = ty.substr(eq + 1); ty = ty.substr(0, eq); }
                        sf.type = ty;
                        st.fields.push_back(sf);
                    }
                    if (!st.name.empty()) structs.push_back(st);
                }
            } else if (kind == "comment") {
                VsComment c;
                if (!VsReadCoord(ls, c.x) || !VsReadCoord(ls, c.y) || !VsReadCoord(ls, c.w) || !VsReadCoord(ls, c.h)) return;
                ls >> c.color; ls.clear();
                c.text = restOf(ls);
                comments.push_back(c);
            } else if (kind == "knot") {
                VsKnot k; std::string what;
                if (!(ls >> what >> k.a >> k.b >> k.c) || (what != "e" && what != "d") || !VsReadCoord(ls, k.x) || !VsReadCoord(ls, k.y)) return;
                k.exec = what == "e";
                knots.push_back(k);
            } else if (kind == "ids") {
                // `ids <n>`: the id the next block gets (never one a deleted block had), as a line kind. Read, and saved as the
                // `#ob ids <n>` comment. Any other shape is not ours: kept as read.
                int n = 0; std::string more;
                if ((ls >> n) && n > 0 && !(ls >> more)) st.storedNext = std::max(st.storedNext, n);
                else keepLine(line);
            } else if (kind != "entry" && kind != "nodelib" && !kind.empty()) {
                // (`entry` lines are written again from the event blocks, `nodelib` lines were read in beginText.)
                keepLine(line);
            }
        }
    }
    /// Remember a line this editor does not maintain, as it was read (without the line end).
    void keepLine(std::string line) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        keptLines.push_back(std::move(line));
    }
    void endText(LoadState& st) {
        const int maxId = st.maxId;
        // Wires to nodes that weren't loaded (skipped ids, or never there) would
        // make the next save fail to load: drop them.
        auto has = [&](int id) { return st.index.count(id) != 0; };
        execLinks.erase(std::remove_if(execLinks.begin(), execLinks.end(),
                        [&](const VsExecLink& l) { return !has(l.from) || !has(l.to); }), execLinks.end());
        dataLinks.erase(std::remove_if(dataLinks.begin(), dataLinks.end(),
                        [&](const VsDataLink& l) { return !has(l.consumer) || !has(l.producer); }), dataLinks.end());
        pruneKnots();
        // Switch Default used to be pin 4. With fewer cases it is the pin after the last case.
        for (const auto& n : nodes) {
            if (!IsSwitchNode(n.type)) continue;
            const int ncases = (int)VsEditorSwitchCases(n.arg).size();
            if (ncases >= 4) continue;
            bool dest = false;
            for (const auto& l : execLinks) if (l.from == n.id && l.pin == ncases) dest = true;
            if (dest) continue;
            for (auto& l : execLinks) if (l.from == n.id && l.pin == 4) l.pin = ncases;
        }
        // Quick blocks saved by an earlier release: bring their typed values up to the current fields.
        for (auto& n : nodes) if (okay::vs::FindQuickBlock(n.type)) okay::vs::QbUpgradeFields(n.type, n.pinDefault);
        // Old Show / Hide, Move and Turn nodes with only typed values become the one merged block (nothing wired into them).
        // Not a block OkayBuilder made (a `#ob node <id> ...` record names it): its rule made exactly that block, and rules
        // never hold Quick blocks (docs/design/okaybuilder.md 2, 6.1).
        std::set<int> made;
        for (const std::string& l : keptLines)
            if (l.compare(0, 8, "#ob node") == 0) { std::istringstream is(l.substr(8)); int id = 0; if (is >> id) made.insert(id); }
        for (auto& n : nodes) {
            if (made.count(n.id)) continue;
            bool wired = false;
            for (const auto& l : dataLinks) if (l.consumer == n.id) wired = true;
            std::string newType; std::map<int, std::string> newPins;
            if (!wired && okay::vs::QbConvertOldNode(n.type, n.arg, n.pinDefault, newType, newPins)) {
                n.type = newType; n.arg.clear(); n.pinDefault = newPins;
            }
        }
        nextId = std::max(maxId + 1, st.storedNext);   // an id is never given out twice: the `ids` line wins when it is higher
    }
};

inline const VsEditNode* VsFind(const VsEditGraph& g, int id) {
    // Asked several times per wire per frame (pin types, wire checks): a scan of every node each time made a big graph's frame grow
    // with nodes x wires. An id -> position index, checked on every use and rebuilt when the nodes changed (added, removed, reloaded).
    static const VsEditGraph* s_graph = nullptr;
    static std::unordered_map<int, std::size_t> s_index;
    if (s_graph == &g) {
        auto it = s_index.find(id);
        if (it != s_index.end() && it->second < g.nodes.size() && g.nodes[it->second].id == id) return &g.nodes[it->second];
        if (it == s_index.end() && s_index.size() == g.nodes.size()) {   // probably an id that is gone: a plain scan, no rebuild
            bool present = false;
            for (const auto& n : g.nodes) if (n.id == id) { present = true; break; }
            if (!present) return nullptr;
        }
    }
    s_graph = &g;
    s_index.clear();
    const VsEditNode* hit = nullptr;
    for (std::size_t i = 0; i < g.nodes.size(); ++i) {
        s_index[g.nodes[i].id] = i;
        if (g.nodes[i].id == id) hit = &g.nodes[i];
    }
    return hit;
}
inline bool IsFunctionNode(const std::string& t) { return t == "FunctionStart" || t == "CallFunction" || t == "Return"; }
/// A function name no Function block in `g` has yet: `base`, else base2, base3 ... (Collapse to Function and OkayBuilder's FN use it).
inline std::string VsUniqueFunctionName(const VsEditGraph& g, const std::string& base = "NewFunction") {
    auto used = [&](const std::string& n) {
        for (const auto& x : g.nodes) if (x.type == "FunctionStart" && okay::vs::FunctionNameOf(x.arg) == n) return true;
        return false;
    };
    if (!used(base)) return base;
    for (int i = 2; i < 10000; ++i) if (!used(base + std::to_string(i))) return base + std::to_string(i);
    return base + "_";
}
/// The signature of the function `n` is (Function node) or uses (Call / Return).
inline bool VsSigFor(const VsEditGraph& g, const VsEditNode& n, okay::vs::FunctionSig& out) {
    if (n.type == "FunctionStart") return okay::vs::ParseFunctionSignature(n.arg, out);
    const std::string want = okay::vs::FunctionNameOf(n.arg);
    if (want.empty()) return false;
    for (const auto& m : g.nodes)
        if (m.type == "FunctionStart" && okay::vs::FunctionNameOf(m.arg) == want) return okay::vs::ParseFunctionSignature(m.arg, out);
    return false;
}
/// Default is the pin after the last case. Moving the list moves that wire with it.
inline void VsMoveSwitchDefault(VsEditGraph& g, int node, int oldDef, int newDef) {
    if (oldDef == newDef) return;
    for (auto& l : g.execLinks)
        if (l.from == node && l.pin == oldDef) l.pin = newDef;
}

// ---- Pin types of a block in a graph (from the engine's table; a function block's from its signature) ----
inline okay::vs::PinType VsOutPinType(const VsEditGraph& g, int nodeId, int pin) {
    const VsEditNode* n = VsFind(g, nodeId);
    if (!n) return okay::vs::PinType::Any;
    if (n->type == "FunctionStart" || n->type == "CallFunction") {
        okay::vs::FunctionSig sig;
        if (!VsSigFor(g, *n, sig)) return okay::vs::PinType::Any;
        const auto& pins = n->type == "FunctionStart" ? sig.params : sig.returns;
        return pin >= 0 && pin < (int)pins.size() ? pins[(std::size_t)pin].type : okay::vs::PinType::Any;
    }
    if (const auto dt = okay::vs::DeclOutType(n->type, n->arg, pin, g.typedDecls()); dt != okay::vs::PinType::Any) return dt;
    return okay::vs::OutputType(n->type, pin, n->arg);
}
inline okay::vs::PinType VsInPinType(const VsEditGraph& g, int nodeId, int pin) {
    const VsEditNode* n = VsFind(g, nodeId);
    if (!n) return okay::vs::PinType::Any;
    if (n->type == "Return" || n->type == "CallFunction") {
        okay::vs::FunctionSig sig;
        if (!VsSigFor(g, *n, sig)) return okay::vs::PinType::Any;
        const auto& pins = n->type == "Return" ? sig.returns : sig.params;
        return pin >= 0 && pin < (int)pins.size() ? pins[(std::size_t)pin].type : okay::vs::PinType::Any;
    }
    if (const auto dt = okay::vs::DeclInType(n->type, n->arg, pin, g.typedDecls()); dt != okay::vs::PinType::Any) return dt;
    return okay::vs::InputType(n->type, pin);
}
inline int VsExecTarget(const VsEditGraph& g, int fromNode, int pin) {
    for (const auto& l : g.execLinks) if (l.from == fromNode && l.pin == pin) return l.to;
    return -1;
}
/// Every node an exec output leads to, in the order they run.
inline std::vector<int> VsExecTargets(const VsEditGraph& g, int fromNode, int pin) {
    std::vector<int> out;
    for (const auto& l : g.execLinks) if (l.from == fromNode && l.pin == pin) out.push_back(l.to);
    return out;
}

// ---- Layout of blocks in a graph, with no drawing (OkayBuilder Stage 2: lifted out of the editor's Arrange command and its
// "frame the selection") ----
/// A block's size on the canvas in stored units; the caller measures it (the editor from what it drew).
struct VsBlockSize { float w = 0, h = 0; };
using VsBlockSizer = std::function<VsBlockSize(const VsEditNode&)>;
/// Arrange blocks `ids` of `g` in columns by flow (VsAutoArrange), the wires between them deciding the columns; the group keeps
/// its top-left corner. Fewer than two blocks: nothing moves. Returns the number of blocks placed.
inline int VsArrangeBlocks(VsEditGraph& g, const std::set<int>& ids, const VsBlockSizer& size, float gapX = 60.0f, float gapY = 24.0f) {
    std::vector<int> order; std::vector<float> xs, ys, ws, hs;
    for (const auto& n : g.nodes) if (ids.count(n.id)) {
        const VsBlockSize b = size(n);
        order.push_back(n.id); xs.push_back(n.x); ys.push_back(n.y); ws.push_back(b.w); hs.push_back(b.h);
    }
    if (order.size() < 2) return 0;
    std::vector<VsArrangeEdge> edges;
    for (const auto& l : g.execLinks) if (ids.count(l.from) && ids.count(l.to)) edges.push_back({l.from, l.to});
    for (const auto& l : g.dataLinks) if (ids.count(l.producer) && ids.count(l.consumer)) edges.push_back({l.producer, l.consumer});
    const auto pos = VsAutoArrange(order, xs, ys, ws, hs, edges, gapX, gapY);
    for (std::size_t i = 0; i < order.size(); ++i) if (VsEditNode* n = g.find(order[i])) { n->x = pos[i].first; n->y = pos[i].second; }
    g.dirty = true;
    return (int)order.size();
}
/// The comment frame around blocks `ids` with room for its title: each block taken as `blockW` x `blockH` (the editor's
/// "frame the selection" sizes), 24 units of margin at the sides, 42 above and 22 below. `ok` false when no block is in `ids`.
inline VsComment VsFrameAround(const VsEditGraph& g, const std::set<int>& ids, bool* ok = nullptr, float blockW = 230.0f, float blockH = 140.0f) {
    VsComment c;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    bool any = false;
    for (const auto& n : g.nodes) if (ids.count(n.id)) {
        any = true;
        x0 = std::min(x0, n.x); y0 = std::min(y0, n.y);
        x1 = std::max(x1, n.x + blockW); y1 = std::max(y1, n.y + blockH);
    }
    if (ok) *ok = any;
    if (any) { c.x = x0 - 24.0f; c.y = y0 - 42.0f; c.w = (x1 - x0) + 48.0f; c.h = (y1 - y0) + 64.0f; }
    return c;
}

// ---- Checked edits (OkayBuilder Stage 2): the same edits as add / linkExec / linkData, but a call that would make a block or a wire
// the game cannot use is refused and says why, with a code that never changes, instead of being made. Nothing is changed when one
// is refused. The plain calls stay as they were (the canvas and old callers use them). ----
/// What a checked edit says: `ok()`, or a code (block.unknown, block.missing, flow.exit.missing, flow.input.missing,
/// wire.input.missing, wire.output.missing, wire.type.mismatch, wire.loop) and words for a person. `id` is the new block's id.
struct VsEditResult {
    std::string code, message;
    int id = -1;
    bool ok() const { return code.empty(); }
};
inline VsEditResult VsEditRefused(std::string code, std::string message) { VsEditResult r; r.code = std::move(code); r.message = std::move(message); return r; }

/// True when the game can build a block of `type`: a block in the table, a Quick block, an engine-API block, a text-script builtin,
/// an escape-hatch block, an old name of one of those, or a custom block whose script is loaded.
inline bool VsKnownBlockType(const std::string& type) {
    if (type.empty()) return false;
    if (okay::vs::IsCustomNodeType(type)) { okay::vs::VsNodeInfo info; return okay::vs::CustomVsNodeInfo(type, info); }
    return okay::vs::SignatureFor(type) != nullptr;
}
/// How many flow exits block `n` has: the game builds the block from its own line and says (the checker counts them the same
/// way, so a Sequence of 5 has 5 and a Switch has one per case and a Default). -1 when the game cannot build it.
inline int VsExitCount(const VsEditNode& n) {
    std::string err;
    const auto g = okay::vs::NodeGraph::Parse(VsEditGraph::NodeLine(n) + "\n", &err);
    if (!g) return -1;
    for (int i = 0; i < g->NodeCount(); ++i)
        if (const okay::vs::VsNode* b = g->Node(i); b && !b->internal && b->fileId == n.id) return b->ExecOutCount();
    return -1;
}
/// How many value inputs (`outputs` false) or outputs a block in graph `g` has: a function block's from its signature, a custom
/// block's from its script, any other from the pin table. -1 when that is not known.
inline int VsValuePinCount(const VsEditGraph& g, const VsEditNode& n, bool outputs) {
    if (IsFunctionNode(n.type)) {
        okay::vs::FunctionSig sig;
        if (!VsSigFor(g, n, sig)) return 0;
        if (n.type == "FunctionStart") return outputs ? (int)sig.params.size() : 0;
        if (n.type == "Return") return outputs ? 0 : (int)sig.returns.size();
        return outputs ? (int)sig.returns.size() : (int)sig.params.size();
    }
    if (okay::vs::IsCustomNodeType(n.type)) {
        okay::vs::VsNodeInfo info;
        if (!okay::vs::CustomVsNodeInfo(n.type, info)) return -1;
        return outputs ? (int)info.outs.size() : (int)info.ins.size();
    }
    const okay::vs::NodeSignature* sig = okay::vs::SignatureFor(n.type);
    if (!sig) return -1;
    return outputs ? (int)sig->outs.size() : (int)sig->ins.size();
}
inline bool VsHasFlowIn(const VsEditNode& n) {
    if (okay::vs::IsCustomNodeType(n.type)) { okay::vs::VsNodeInfo info; return okay::vs::CustomVsNodeInfo(n.type, info) && info.execIn; }
    const okay::vs::NodeSignature* sig = okay::vs::SignatureFor(n.type);
    return sig && sig->execIn;
}

/// add(), refused for a type the game cannot build.
inline VsEditResult VsAddChecked(VsEditGraph& g, const std::string& type, float x, float y) {
    if (!VsKnownBlockType(type)) return VsEditRefused("block.unknown", "there is no block called '" + type + "'");
    VsEditResult r;
    r.id = g.add(type, x, y);
    return r;
}
/// linkExec(), refused when a block is not in the graph, `pin` is not one of `from`'s flow exits, or `to` takes no flow.
inline VsEditResult VsLinkExecChecked(VsEditGraph& g, int from, int pin, int to) {
    const VsEditNode* a = g.find(from);
    const VsEditNode* b = g.find(to);
    if (!a || !b) return VsEditRefused("block.missing", "block #" + std::to_string(a ? to : from) + " is not in the graph");
    const int exits = VsExitCount(*a);
    if (pin < 0 || pin >= exits)
        return VsEditRefused("flow.exit.missing", "'" + a->type + "' (#" + std::to_string(from) + ") has no flow exit #" + std::to_string(pin + 1) +
                                                  " (it has " + std::to_string(exits < 0 ? 0 : exits) + ")");
    if (!VsHasFlowIn(*b))
        return VsEditRefused("flow.input.missing", "'" + b->type + "' (#" + std::to_string(to) + ") gives a value; flow does not go into it");
    g.linkExec(from, pin, to);
    return {};
}
/// linkData(), refused when a block is not in the graph, a pin number is not one the block has, the value cannot mean what the
/// input expects (the same rule the canvas uses, PinCompatible), or a block would read its own output.
inline VsEditResult VsLinkDataChecked(VsEditGraph& g, int consumer, int inPin, int producer, int outPin) {
    const VsEditNode* c = g.find(consumer);
    const VsEditNode* p = g.find(producer);
    if (!c || !p) return VsEditRefused("block.missing", "block #" + std::to_string(c ? producer : consumer) + " is not in the graph");
    if (consumer == producer) return VsEditRefused("wire.loop", "'" + c->type + "' (#" + std::to_string(consumer) + ") cannot read its own output");
    const int ins = VsValuePinCount(g, *c, false), outs = VsValuePinCount(g, *p, true);
    if (inPin < 0 || (ins >= 0 && inPin >= ins))
        return VsEditRefused("wire.input.missing", "'" + c->type + "' (#" + std::to_string(consumer) + ") has no input #" + std::to_string(inPin + 1));
    if (outPin < 0 || (outs >= 0 && outPin >= outs))
        return VsEditRefused("wire.output.missing", "'" + p->type + "' (#" + std::to_string(producer) + ") has no output #" + std::to_string(outPin + 1));
    const okay::vs::PinType from = VsOutPinType(g, producer, outPin), to = VsInPinType(g, consumer, inPin);
    if (!okay::vs::PinCompatible(from, to))
        return VsEditRefused("wire.type.mismatch", std::string("a ") + okay::vs::PinTypeName(from) + " value cannot go into a " +
                                                   okay::vs::PinTypeName(to) + " input");
    g.linkData(consumer, inPin, producer, outPin);
    return {};
}

// ---- Copy and paste ----
// The selected nodes (plus the wires between them) as OkayVS text: what Copy puts
// on the clipboard and Duplicate re-pastes.
inline std::string VsSelectionText(const VsEditGraph& g, const std::set<int>& sel) {
    VsEditGraph part;
    for (const auto& n : g.nodes) if (sel.count(n.id)) part.nodes.push_back(n);
    for (const auto& l : g.execLinks) if (sel.count(l.from) && sel.count(l.to)) part.execLinks.push_back(l);
    for (const auto& l : g.dataLinks) if (sel.count(l.consumer) && sel.count(l.producer)) part.dataLinks.push_back(l);
    // The variables these nodes name (Get Var total, Set Var boss ...) and the record types those variables use go
    // along, so the pasted nodes still know their variable in another graph.
    std::set<std::string> names;
    for (const auto& n : part.nodes) if (!n.arg.empty()) names.insert(n.arg);
    std::set<std::string> types;
    for (const auto& v : g.vars) if (names.count(v.name)) { part.vars.push_back(v); types.insert(v.type); }
    for (const auto& st : g.structs) {
        bool used = types.count(st.name) > 0;
        for (const auto& t : types) if (t.find("<" + st.name + ">") != std::string::npos) used = true;
        if (used) part.structs.push_back(st);
    }
    return "# OkayVS clipboard\n" + part.toText();
}
/// What VsMergeFragment did: each fragment block's new id, and the variables and record types the graph already had under the
/// same name (the graph's own is kept) where the fragment's differs, so a caller can tell the person instead of hiding it.
struct VsMergeResult {
    std::map<int, int> ids;                    ///< fragment block id -> its id in the graph
    std::vector<std::string> varClashes;       ///< "name": the graph has a variable of that name that differs from the fragment's
    std::vector<std::string> structClashes;    ///< "Name": the same for record types
    int frames = 0;                            ///< comment frames copied
};
/// Merge a piece of graph into `g` (OkayBuilder Stage 2; paste is built on it): every block with a fresh id, moved so that the
/// fragment's point (fromX, fromY) lands on (toX, toY);
/// the wires whose both ends came along (an end that did not would be a wire to nothing); its variables and record types that
/// `g` has no variable or type of that name for; its comment frames, moved; with `knots`, the knots on wires that came along.
/// A variable or type `g` already has keeps `g`'s version and is listed in the result when the fragment's is different.
inline VsMergeResult VsMergeFragment(VsEditGraph& g, const VsEditGraph& part, float fromX, float fromY, float toX, float toY,
                                     bool knots = true) {
    VsMergeResult r;
    for (auto n : part.nodes) {
        const int nid = g.nextId++;
        r.ids[n.id] = nid;
        n.id = nid; n.x = n.x - fromX + toX; n.y = n.y - fromY + toY;
        g.nodes.push_back(n);
    }
    auto has = [&](int id) { return r.ids.count(id) != 0; };
    for (const auto& l : part.execLinks)
        if (has(l.from) && has(l.to)) g.execLinks.push_back({r.ids[l.from], l.pin, r.ids[l.to]});
    for (const auto& l : part.dataLinks)
        if (has(l.consumer) && has(l.producer)) g.dataLinks.push_back({r.ids[l.consumer], l.inPin, r.ids[l.producer], l.outPin});
    for (const auto& v : part.vars) {
        const VsEditGraph::Exposed* have = nullptr;
        for (const auto& e : g.vars) if (e.name == v.name) { have = &e; break; }
        if (!have) { g.vars.push_back(v); continue; }
        if (have->type != v.type || have->scope != v.scope || have->value != v.value || have->typed != v.typed) r.varClashes.push_back(v.name);
    }
    for (const auto& st : part.structs) {
        const VsEditGraph::StructEd* have = nullptr;
        for (const auto& e : g.structs) if (e.name == st.name) { have = &e; break; }
        if (!have) { g.structs.push_back(st); continue; }
        bool same = have->fields.size() == st.fields.size();
        for (std::size_t i = 0; same && i < st.fields.size(); ++i)
            same = have->fields[i].name == st.fields[i].name && have->fields[i].type == st.fields[i].type && have->fields[i].value == st.fields[i].value;
        if (!same) r.structClashes.push_back(st.name);
    }
    if (!part.vars.empty() || !part.structs.empty()) g.declsChanged();
    for (auto c : part.comments) { c.x = c.x - fromX + toX; c.y = c.y - fromY + toY; g.comments.push_back(c); ++r.frames; }
    if (knots)
        for (auto k : part.knots) {
            if (k.exec ? !(has(k.a) && has(k.c)) : !has(k.a)) continue;
            if (k.exec) { k.a = r.ids[k.a]; k.c = r.ids[k.c]; } else k.a = r.ids[k.a];
            k.x = k.x - fromX + toX; k.y = k.y - fromY + toY;
            if (g.knotWireExists(k)) g.knots.push_back(k);
        }
    g.dirty = true;
    return r;
}

/// Paste OkayVS text with fresh ids, its top-left block at (wx, wy). Returns the new block ids. Variables and record types the
/// graph already has keep the graph's version; knots are not pasted (as before VsMergeFragment).
inline std::set<int> VsPasteText(VsEditGraph& g, const std::string& text, float wx, float wy) {
    VsEditGraph part; part.fromText(text);
    std::set<int> made;
    if (part.nodes.empty()) return made;
    float minX = 1e9f, minY = 1e9f;
    for (const auto& n : part.nodes) { minX = std::min(minX, n.x); minY = std::min(minY, n.y); }
    for (const auto& kv : VsMergeFragment(g, part, minX, minY, wx, wy, false).ids) made.insert(kv.second);
    return made;
}

}  // namespace okay::vs
