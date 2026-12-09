#pragma once
// Pin types for visual-script nodes and the graph checker that runs before
// Play and before a build. One table here describes every node type's data
// pins; the editor colours pins from it and refuses wires it says can't work.
#include "okay/VisualScript/VsPinType.hpp"
#include "okay/VisualScript/VsDecl.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace okay { class Scene; }

namespace okay::vs {

// ---- The kinds of line a .okayvs file has (its first word). One list, read by the game's parser, the checker's key in the
// editor, the editor's loader and the content check (shared/GameContentValidators.hpp), so they cannot drift apart. ----
/// Lines only an editor reads; the game skips them and no check depends on them: where things sit (`pos`, `comment`, `knot`)
/// and the records OkayBuilder keeps (`format`, `ids`, `section`, `own`; docs/design/okaybuilder.md 6.1).
inline bool IsLayoutLineKind(std::string_view kind) {
    for (const char* k : {"pos", "comment", "knot", "format", "ids", "section", "own"}) if (kind == k) return true;
    return false;
}
/// Every kind of line the game's parser (NodeGraph::Parse) reads without a warning.
inline bool IsGraphLineKind(std::string_view kind) {
    for (const char* k : {"node", "exec", "data", "entry", "default", "var", "decl", "struct", "nodelib"}) if (kind == k) return true;
    return IsLayoutLineKind(kind);
}
/// OkayBuilder's records are comment lines that start `#ob` (docs/design/okaybuilder.md 6.1): every reader skips them, and
/// they are editor records only. True for such a line (leading spaces allowed).
inline bool IsEditorRecordLine(std::string_view line) {
    std::size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (line.compare(i, 3, "#ob") != 0) return false;
    return i + 3 == line.size() || line[i + 3] == ' ' || line[i + 3] == '\t' || line[i + 3] == '\r';
}
/// The text a game ships: every `#ob` record line removed, every other byte kept (line ends included). Export uses it.
std::string StripEditorRecords(const std::string& text);


// ---- The block table: one description per block type (OkayBuilder Stage 2) ----
/// A block's topic: its colour and its place in the editor's lists.
enum VsCat { CAT_EVENT, CAT_FLOW, CAT_VAR, CAT_MATH, CAT_LOGIC, CAT_INPUT, CAT_XFORM, CAT_ACTION, CAT_DATA, CAT_NET, CAT_API, CAT_SCRIPT, CAT_COUNT };
/// One value pin of a block: the label shown on it, what it carries, and whether the block does not work without a value there.
struct BlockPin {
    std::string label;
    PinType type = PinType::Any;
    bool required = false;
};
/// One block type, as the table describes it: the editor's node list, the checker and OkayBuilder read the same row.
struct BlockInfo {
    std::string type;
    std::string title;                 ///< the table's title (the editor shows its plain-word title instead where it has one)
    int cat = CAT_ACTION;
    bool execIn = false;               ///< flow comes in
    std::vector<std::string> exits;    ///< flow exits, by label ("" = the one exit with no label)
    std::vector<BlockPin> ins, outs;   ///< value inputs (a "Target" input included where the block has one) and outputs
    int param = 0;                     ///< the text field: 0 none, 1 text, 2 a compare choice
    std::string paramHint;
    bool argRequired = false;          ///< the text field must not be empty
    bool quick = false;                ///< a Quick block (its inputs are its fields)
};
/// Every hand-described block and every Quick block, in the table's order. Engine-API blocks (`Transform.Translate/3`), the
/// text-script builtins (`Fn.print`), the nine escape-hatch blocks (Get Property ...) and custom blocks are described by their own
/// sources (VsApi.hpp, VsBuiltins.hpp, SignatureFor, VsCustomNodes.hpp) and are not in it.
const std::vector<BlockInfo>& BlockTable();
/// The table's row for `type` (an old name finds its new one); nullptr when it has none.
const BlockInfo* FindBlock(const std::string& type);
enum class PinSide { Input, Output, Exit };
/// The number of the pin or flow exit labelled `label` on `type` (labels as the table has them); -1 when there is none.
int PinIndex(const std::string& type, PinSide side, std::string_view label);

/// A node type's pins: whether it has an exec input, then one PinType letter per
/// data input / output (a "Target" input is already appended where the node has one).
struct NodeSignature {
    bool execIn = false;
    std::string ins, outs;
};
/// nullptr for an unknown type.
const NodeSignature* SignatureFor(const std::string& type);
/// Every node type in the table (the editor's palette, by type name).
std::vector<std::string> AllNodeTypes();
/// The type a Const node's typed value has ("3" number, "true" bool, else text).
PinType ConstType(const std::string& arg);
/// The output type of `type`'s pin `pin` given the node's text field (Const).
PinType OutputType(const std::string& type, int pin, const std::string& arg = "");
PinType InputType(const std::string& type, int pin);
/// A pin type from its name as a function signature or a custom node writes it ("Number", "float", "Text", "Vector3",
/// "Object", "List", "Map", "Color", "Any"; case does not matter). False for an unknown name.
bool PinTypeFromName(const std::string& name, PinType& out);

/// Pin types that come from declared variables: Get Var / Get Scene Var / Get Global Var
/// give the variable's declared type, and Set / Add Var take it. Any when `type` isn't one of
/// those or the name isn't declared with a type. `elem` gets a List / Map's element type.
PinType DeclOutType(const std::string& type, const std::string& arg, int pin, const std::vector<VarDecl>& decls, PinType* elem = nullptr);
PinType DeclInType(const std::string& type, const std::string& arg, int pin, const std::vector<VarDecl>& decls);

/// Can a value of type `from` feed an input of type `to` and mean something?
/// Number <-> Bool, Vector3 <-> Color, anything -> Text, Object <-> Text (by name),
/// Object -> Bool (still exists?) and Any either way are fine; the rest is refused.
bool PinCompatible(PinType from, PinType to);
const char* PinTypeName(PinType t);
/// What to use instead when `from` can't feed `to` ("" when there's no tip).
std::string ConversionHint(PinType from, PinType to);

/// A visual-script function's signature, written in its Function node's text
/// field: `Damage(amount: Number, who: Object) -> left: Number, dead: Bool`
/// (no parameters: `Reset()`; returns are optional; a type may be left out
/// and is then Any). Types: Number, Bool, Text, Vector3, Color, Object, List, Map, Any.
struct FunctionSig {
    std::string name;
    struct Pin { std::string name; PinType type = PinType::Any; };
    std::vector<Pin> params, returns;
};
/// False (with `error` saying what's wrong) when `text` isn't a valid signature.
bool ParseFunctionSignature(const std::string& text, FunctionSig& out, std::string* error = nullptr);
/// The function name a signature text starts with (whatever is before '('), trimmed.
std::string FunctionNameOf(const std::string& signatureText);

/// One problem found in a graph. `node` is the node's id in the file/editor
/// (-1 for the whole graph); `severity` 0 = error (it won't work), 1 = warning.
/// `pin` is the data pin the problem is about (-1 = the whole node); `pinDir`
/// 0 = an input pin, 1 = an output pin. The editor draws that pin red.
struct VsIssue {
    int severity = 0;
    int node = -1;
    std::string message;
    int pin = -1;
    int pinDir = 0;
    /// A short name for the kind of problem that never changes, for tools and tests that must not depend on the wording
    /// (`wire.input.missing`, `wire.output.missing`, `flow.exit.missing`). Empty for the checks that have no code yet.
    std::string code = {};   // (the initialiser keeps "{severity, node, message}" lists free of a compiler warning)
};
/// Check a graph (OkayVS text): wires between pins that don't fit, nodes no
/// event ever reaches, events that do nothing, variables read but never set,
/// unknown key names, prefab files that don't exist (relative to `baseDir`
/// when given), wires to a pin the block does not have (warnings with the codes
/// wire.input.missing, wire.output.missing, flow.exit.missing). Parse errors come back as an error too.
std::vector<VsIssue> ValidateGraphText(const std::string& text, const std::string& baseDir = "");

/// Every visual script in a scene, checked. `object` names the GameObject, `graph`
/// its .okayvs file ("" when embedded), `nodeType` the node an issue is about.
struct SceneGraphIssue {
    std::string object, graph, nodeType;
    VsIssue issue;
    /// "Visual Script on 'Player' (enemy.okayvs), node 'Add' (#2): <message>"
    std::string Describe() const;
};
std::vector<SceneGraphIssue> ValidateSceneGraphs(const okay::Scene& scene, const std::string& baseDir = "");

} // namespace okay::vs
