#pragma once
// Modeling recipes as data: a JSON part graph an AI (or a person) writes in one go, that builds a whole model inside the
// engine. It is the data form of the guided modeling system (Guided.hpp makes models from templates written in C++; a
// recipe may use a template as one of its parts), and it replaced model.build's old table of parts lists.
//
//   {"name": "Chair", "kind": "chair",
//    "params": {"seat_h": {"default": 0.46, "min": 0.3, "max": 0.7, "vary": 0.03}, "arms": false, "legs": {"default": 4, "type": "int"}},
//    "vars":   {"leg_h": "seat_h - 0.03"},
//    "parts":  [{"name": "seat", "shape": "box", "size": ["width", 0.03, "depth"], "at": [0, "seat_h - 0.015", 0]},
//               {"name": "leg", "repeat": 4, "shape": "box", "size": [0.04, "leg_h", 0.04], "at": ["(i%2*2-1)*0.2", "leg_h/2", "(floor(i/2)*2-1)*0.2"],
//                "ops": [{"id": "taper", "op": "taper", "args": {"end_scale": 0.7}}]},
//               {"name": "arm", "if": "arms", "repeat": {"values": [-1, 1], "as": "s"}, ...},
//               {"name": "cushion", "use": "cushion", "with": {"w": "width"}, "on": "seat"}],
//    "recipes": {"cushion": {...}}}
//
// Numbers may be expressions over the parameters, the vars, the repeat's variables and the boxes of parts made earlier
// (seat.top, seat.x, leg.height ...): the expression language of okay/Components/UIVars.hpp plus rand(lo, hi), drawn from
// the recipe's seed and the part's id, so one part's variation never shifts another's. In a part's own number fields a
// plain string is an expression; inside "ops" (model.apply steps) and template "values", only a string that starts with
// '=' is ("=width/2"), as those also take words. Each "ops" step may have an "id": the steps are the part's features,
// which can be changed or removed later without touching the other parts.
//
// A recipe may carry "constraints" (Constraints.hpp: on_top, centred, symmetric, ranges ...) over its top-level parts:
// after every part is placed they are solved and each part's `at` moves as little as they allow, so a changed parameter
// keeps them true; a set that cannot be met fails with the path "constraints[i]".
//
// Expand() works every expression out, in order, and asks a builder for each part's mesh box (the editor builds the
// mesh there: model.shape's shapes, model.apply's steps, a guided template). The answer is the list of parts and groups
// (a "use" of another recipe is a group) with plain numbers and a signature each: two expansions that give a part the
// same signature give it the same mesh, which is how a changed recipe rebuilds only the parts it changed.
//
// Written for this engine from the general idea of parametric, feature-based modeling (a feature tree recomputed from
// its parameters) and seeded procedural generators; no code from any other project.
#include "okay/Core/Json.hpp"
#include "okay/Math/Vec3.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace okay::modeling::recipe {

/// Where a recipe is wrong ("parts[2].at[1]") and what is wrong there, in plain words.
struct Problem {
    std::string path, message;
    std::string Text() const { return path.empty() ? message : path + ": " + message; }
};

/// One parameter a recipe takes.
struct Param {
    std::string id, kind = "number", about;   ///< kind: number, int, bool or choice
    double def = 0, min = 0, max = 0;
    bool ranged = false;
    double vary = 0;                           ///< a seed moves the default by up to this much either way
    std::vector<std::string> choices;          ///< choice: the words (the default is a word)
    std::string defWord;
};

/// One thing Expand made: a part (a mesh of its own) or a group (a "use" of another recipe, holding its parts).
struct Node {
    std::string id;          ///< "seat", "leg/2", "chair/1/seat": unique in the model
    std::string name;        ///< the node's own name ("leg")
    std::string parent;      ///< the group it sits in ("" = the model itself)
    bool group = false;
    std::string recipe;      ///< group: the recipe it uses
    json::Value spec;        ///< part: what makes its mesh, every number worked out (shape and its sizes, pivot, smooth, color, ops; or template, start, values, designs)
    Vec3 at, rotation;       ///< in its group's space; rotation in degrees
    std::vector<std::string> features;   ///< part: the ids of its ops steps, in order
    std::string signature;   ///< part: everything that decides it, as text
    std::string path;        ///< where in the recipe it came from ("parts[3]", "recipes.chair.parts[0]")
    Vec3 lo, hi;             ///< part: its mesh's box before at and rotation (from the builder)
};

/// The local box of a part's mesh (after its pivot and ops, before `at` and `rotation`), from whoever builds it.
using BuildFn = std::function<bool(const Node& part, Vec3& lo, Vec3& hi, std::string& error)>;
/// Another recipe by name, for "use" (after the recipe's own "recipes"). False when it is not known.
using LibraryFn = std::function<bool(const std::string& name, json::Value& out)>;

struct Options {
    json::Value values;               ///< {param: number | true/false | word}; unset ones take their default
    std::uint32_t seed = 1;
    bool vary = false;                ///< move each parameter that has a "vary" by the seed (values given are kept)
    LibraryFn library;                ///< then the built-in recipes
    BuildFn build;                    ///< null: every part is a 1-unit box around its pivot (checking a recipe without meshes)
    /// Per part id, or per id prefix ("leg" covers leg/0 ... leg/3): {"remove": true} leaves the part out;
    /// {"features": {"taper": null | {args to lay over}}} removes or changes one of its ops steps; {"set": {fields}} lays
    /// fields over that part's node (a new shape or size for one leg), null removing a field.
    json::Value overrides;
    int maxParts = 512;
};

struct Expansion {
    bool ok = false;
    Problem problem;
    std::string name, kind, about;
    std::vector<Node> nodes;          ///< groups before their parts, in recipe order
    json::Value values;               ///< the top recipe's parameters as used: {param: value}
    json::Value constraints;          ///< the recipe's "constraints" as solved (Constraints.hpp Report::Json); null when it has none
    int Parts() const { int n = 0; for (const Node& x : nodes) n += x.group ? 0 : 1; return n; }
    const Node* Find(const std::string& id) const { for (const Node& x : nodes) if (x.id == id) return &x; return nullptr; }
};

/// Work a recipe out (see the file comment). Never throws; a wrong recipe gives ok = false and the problem's path.
Expansion Expand(const json::Value& recipe, const Options& opt);
/// A recipe's parameters (in their order). False with `problem` for a malformed "params".
bool ReadParams(const json::Value& recipe, std::vector<Param>& out, Problem* problem = nullptr);
/// A short description: {name, about, kind, params: [{id, kind, default, min, max, choices, about}], parts, uses}.
json::Value Describe(const json::Value& recipe);

/// The built-in recipes (the props model.build used to keep as parts lists, a chair, a table, a table set ...).
struct Builtin { const char* id; const char* about; const char* text; };
const std::vector<Builtin>& Builtins();
/// A built-in recipe by id or word ("table lamp", "table_lamp", "Table-Lamp"). False when there is none.
bool FindBuiltin(const std::string& name, json::Value& out);
/// "Table Lamp", "table_lamp" and "table-lamp" all read as "table lamp".
std::string WordKey(const std::string& s);

/// True when `id` is `key` or inside it ("leg/2" is inside "leg"; "chair/1/seat" is inside "chair/1").
bool IdUnder(const std::string& id, const std::string& key);

} // namespace okay::modeling::recipe
