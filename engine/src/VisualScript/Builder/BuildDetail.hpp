#pragma once
// OkayBuilder's insides shared by the writer (Build.cpp), the records (Records.cpp) and regeneration (Regenerate.cpp): how one
// section is generated into a scratch graph (a "draft"), the frame and value text forms of the records, and the graph's own
// plan. Not part of the engine's interface. Written for this project from docs/design/okaybuilder.md.
#include "okay/VisualScript/Builder/OkayBuilder.hpp"
#include "okay/VisualScript/VsEditGraph.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace okay::vs::builder::detail {

/// The texts joined with `sep` between them.
std::string Join(const std::vector<std::string>& v, const char* sep);
/// A short hash of a text as four hex digits (the frame record's check, 6.1), from the engine's one string hash.
std::string ShortHash(const std::string& s);
/// A frame's `comment` line as the file writes it (what the frame record's hash is taken over).
std::string FrameLine(const VsComment& c);
/// The estimated size of a block on the canvas; every generated layout uses these numbers.
VsBlockSize EstSize(const VsEditGraph& g, const VsEditNode& n);
/// `key=value;...` with \ escapes for ; = and \, and back.
std::string Pairs(const std::map<std::string, std::string>& m);
std::map<std::string, std::string> ReadPairs(const std::string& s);
/// An input's label for the records ("Amount"), or its number when it has none; and back (-1 when unknown).
std::string PinLabel(const std::string& type, int pin);
int PinFromLabel(const std::string& type, const std::string& label);
/// The values a section's body is filled from (its answers, the other sections' answers, capabilities, the object's parts).
BodyValues ValuesFor(const PlanSection& ps, const Plan& plan, const std::set<std::string>& objectParts);
/// "{slot:score.total}" / "{var:total}" in a stored base value, filled with the names they have in the graph now.
std::string FillNames(const std::string& base, const std::map<std::string, std::string>& slots, const std::map<std::string, std::string>& vars);
/// A literal of a variable type in its one written form (so "1.0" and "1" are the same start value); the text itself when it does
/// not read as that type.
std::string CanonLiteral(const VsEditGraph& g, const std::string& type, const std::string& literal);

/// The setup label of an existing section in the graph's own plan ("#s000004"), and back ("" when it is not one).
std::string SectionLabel(const std::string& sid);
std::string SectionOfLabel(const std::string& label);
/// The number of a section id (s12 -> 12).
int SectionNumber(const std::string& sid);

struct DraftWire {
    char kind = 'x';
    std::string a, c;
    int pin = 0, outPin = 0;
    std::string Key() const;
};
struct DraftVar { std::string local, name, type, scope, literal; };   ///< a private variable: its name in the graph and start value
/// One section generated alone: blocks in a scratch graph (laid out from 0, framed), with what the records need.
struct Draft {
    VsEditGraph s;
    std::vector<std::string> order;                     ///< locals in the order they were made
    std::map<std::string, int> local;                   ///< local -> id in `s`
    std::map<std::string, std::string> baseArg;         ///< local -> text field as generated, with {slot:} / {var:}
    std::map<std::string, std::map<int, std::string>> basePins;
    std::vector<DraftWire> wires;
    bool hasFrame = false;
    VsComment frame;                                    ///< in `s`'s coordinates
    std::vector<DraftVar> vars;
    std::map<std::string, std::string> fns;             ///< FN name in the rule -> its name in the graph
};
/// The names a draft uses: shared slots (capability -> name), private variables (local -> name), functions (FN -> name). Names
/// not given are chosen against `g` (a private variable: its plain name, `_2` on a clash; a function: VsUniqueFunctionName).
struct DraftNames {
    std::map<std::string, std::string> slots, vars, fns;
};
bool MakeDraft(const VsEditGraph& g, const PlanSection& ps, const Plan& plan, const std::set<std::string>& objectParts,
               const DraftNames& names, Draft& out, std::vector<Problem>& problems);

/// The graph's own setup from its section records (labels from SectionLabel), with `answersFor` merged over one section's.
Setup GraphSetup(const Records& r, const std::string& section = {}, const std::map<std::string, std::string>& answersFor = {});
/// The names the shared slots have in the graph now: a variable slot from its `var` record, a function slot from its provider's
/// function block, an event slot from the rule.
std::map<std::string, std::string> SlotNamesInGraph(const VsEditGraph& g, const Records& r, const Plan& plan);
/// Put the made blocks of every section in plan order, each section's in its records' order, in the block list (on the places
/// those blocks hold; the person's blocks keep theirs), and the made flow wires of one exit before the person's on that exit, in rule order.
void CanonicalOrder(VsEditGraph& g, const Records& r, const std::vector<std::string>& sectionOrder);
/// The gate (4.1) on a result: the game reads it; no new problem on a block OkayBuilder now owns; no banned block; save, load,
/// save the same; entries in plan order. Problems are added to `out`.
void Gate(const std::string& before, const std::string& after, const std::string& path, const std::set<int>& owned,
          const std::vector<std::set<int>>& entryGroups, std::vector<Problem>& out);

} // namespace okay::vs::builder::detail
