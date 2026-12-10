#pragma once
// OkayBuilder (docs/design/okaybuilder.md; feature map 14.10): visual scripts made from guided choices. Not an AI: rules are data
// files, and the same setup always gives the same graph, offline. Entry file of the system (rule 19e); namespace okay::vs::builder.
//   Rule     one `.okayrule` file: questions, what it provides and needs, a graph body (RuleBody.hpp), scenarios (kept, run later)
//   Setup    the chosen rules and answers as text (`okaybuilder 1 setup`)
//   Resolve  setup + rules -> a plan (sections in order, answers filled, slots, parts) or problems in plain sentences
//   Build    the plan written into a VsEditGraph through its checked edits, laid out, framed, marked with `#ob` records, and kept
//            only when it passes the gate (4.1); the person's graph is untouched otherwise
// Rules are data: nothing in a file runs; every file and answer has a size limit; a rule names only its own variables and the
// shared ones it declares. Built-in rules are compiled into the engine (engine/src/VisualScript/Builder/rules/).
// Written for this project from the design note (no outside code).
#include "okay/VisualScript/Builder/RuleBody.hpp"

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace okay::vs { struct VsEditGraph; }

namespace okay::vs::builder {

// ---- Limits (Security: a rule file is data from a person or, later, another developer)
constexpr std::size_t kMaxRuleBytes = 64 * 1024;
constexpr int kMaxRuleLines = 2000;
constexpr std::size_t kMaxLineBytes = 2000;
constexpr std::size_t kMaxSetupBytes = 64 * 1024;
constexpr int kMaxSections = 64;
constexpr std::size_t kMaxAnswerBytes = 1000;
constexpr int kMaxRules = 1000;

/// One problem, for a person ("Up is already used by Move with keys") and for tools (`code`, which never changes).
struct Problem {
    std::string code;      ///< rule.load, setup.read, answer.kind, answer.range, rule.unknown, requires.missing, slot.twice,
                           ///< footprint.undeclared, footprint.overlap, claims.clash, conflicts, parts.clash, write.*, gate.*
    std::string message;
    std::string section;   ///< the setup label it is about, "" for the whole plan
    std::string where;     ///< "file:line" for a rule's own mistake
};

struct Question {
    std::string name, kind, def, text, choices, when, defaultFrom;
    bool hasMin = false, hasMax = false;
    double min = 0, max = 0;
    int line = 0;
};
/// `slot <capability> = var <scope> <Type> <name> default <v>` / `= function <signature>` / `= event <name>`.
struct Slot {
    std::string cap, what;        ///< what: var, function, event
    std::string scope, type, name, def;   ///< var: scope, type, name, default (may hold placeholders); function: name; event: name
    std::string signature;        ///< function
};
/// `var <local> <Type> <scope> <default> "<plain name>"`: a variable only this section uses.
struct PrivateVar { std::string local, type, scope, def, plain; };
struct Requirement { std::string cap, autoRule; };
struct Conflict { std::string what, reason; };
struct CondText { std::string text, when; };   ///< a `part` or `claims` line with its optional `when`

struct Rule {
    std::string id, title, says, topic, owner, file;
    int version = 0, order = 0;
    std::vector<Question> asks;
    std::vector<std::string> provides, after, before;
    std::vector<Requirement> requirements;
    std::vector<Slot> slots;
    std::vector<PrivateVar> vars;
    std::vector<CondText> parts, claims;
    std::vector<std::string> needsOther;
    std::vector<Conflict> conflicts;
    std::string body;               ///< the graph lines, pin labels already turned into numbers
    int bodyLine = 0;               ///< the file line the body starts on (errors give file lines)
    bool hasBody = false;
    std::vector<std::string> scenarios;   ///< each scenario's text, kept for the harness (Stage 5); not run here
    std::set<std::string> footprintSlots; ///< the shared variables and events its body writes or sends (by capability)
    bool movesObject = false;             ///< its body changes where the object is
    const Question* Find(const std::string& name) const;
};

/// Read one rule file. False with `problems` (code rule.load, "file:line: ...") when it is not a rule this engine accepts.
bool LoadRule(const std::string& text, const std::string& owner, const std::string& file, Rule& out, std::vector<Problem>& problems);
/// Add a rule to the registry (built-in rules are added on first use). False, with problems, when it does not load or its id is
/// taken.
bool RegisterRuleText(const std::string& text, const std::string& owner, const std::string& file, std::vector<Problem>* problems = nullptr);
/// Every registered rule, by id.
const std::map<std::string, Rule>& Rules();
const Rule* FindRule(const std::string& id);
/// The capability names (`names.okayrule`): name -> plain label.
const std::map<std::string, std::string>& CapabilityNames();
/// Problems found while loading the built-in rules (an empty list in a correct build; a test checks it).
const std::vector<Problem>& BuiltInProblems();
/// The parts OkayBuilder knows (Trigger, Solid, Rigidbody, Text, Bar, Audio, Particles, Health) and the pairs that cannot sit on
/// one object.
bool IsKnownPart(const std::string& part);
bool PartsClash(const std::string& a, const std::string& b);
/// An answer checked against its question's kind and range: true with `normalized` (numbers trimmed, keys lower case, yes / no),
/// else false with `why` in plain words.
bool CheckAnswer(const Question& q, const std::string& value, std::string& normalized, std::string& why);
/// A private variable's name in a graph, from its plain name ("Patrol speed" -> patrol_speed).
std::string PrivateVarName(const std::string& plain);
/// Every block type a rule may not use (2): the escape hatches, the untyped Fn.* blocks and Quick blocks.
bool IsBannedBlock(const std::string& type);

// ---- Setups
struct SetupUse {
    std::string label, rule;
    int version = 0;
    std::map<std::string, std::string> answers;
};
struct Setup { std::vector<SetupUse> uses; };
/// Read setup text. False with problems (code setup.read) when it is not a setup.
bool ParseSetup(const std::string& text, Setup& out, std::vector<Problem>& problems);
/// The setup as text, in its one fixed order (the same setup always gives the same text).
std::string SetupText(const Setup& s);

// ---- Resolve
struct PlanSection {
    std::string label;                       ///< the setup's label, or "auto:<rule id>" for an added provider
    const Rule* rule = nullptr;
    std::map<std::string, std::string> answers;   ///< every shown question's answer (hidden ones dropped)
    std::string addedFor;                    ///< the label of the section that needed it ("" when chosen)
    std::vector<std::string> parts, claims;  ///< after answers
};
struct Plan {
    std::vector<PlanSection> sections;       ///< in build order
    std::vector<Problem> problems;
    std::map<std::string, std::string> slotProvider;   ///< capability -> the label of the section that provides it
    std::vector<std::string> parts;          ///< every part the object needs, sorted
    bool ok() const { return problems.empty(); }
};
/// The plan for a setup: a pure function of its input (no clock, no random; sorted containers). `objectParts` are the parts the
/// object already has (for `object has <Part>`).
Plan Resolve(const Setup& setup, const std::set<std::string>& objectParts = {});

// ---- Build
struct BuiltSection {
    std::string id, label, rule;      ///< id: s1, s2 ... in the graph (never reused)
    std::vector<int> blocks;          ///< the block ids it made
    std::string frameText;
};
struct BuildResult {
    bool ok = false;
    std::vector<Problem> problems;    ///< resolver, writer or gate problems; the graph is unchanged when there is one
    std::vector<BuiltSection> sections;
    std::vector<std::string> parts;
    std::string text;                 ///< the graph's text after the build
};
/// Build a plan into `g`: one section per plan section, each in a lane below what is there, framed, with its `#ob` records. The
/// gate (4.1) runs before anything is kept: parse, no new problem on a block OkayBuilder made, no banned block, save / load /
/// save the same, the same build twice the same, entries in plan order. On any problem `g` is left exactly as it was.
BuildResult Build(VsEditGraph& g, const Plan& plan, const std::set<std::string>& objectParts = {});
/// Resolve and build in one step (what `vs.build` does). A graph that already has sections takes part: a capability one of them
/// provides is not added again, its shared variables and functions keep their names, and its claims count.
BuildResult BuildSetup(VsEditGraph& g, const std::string& setupText, const std::set<std::string>& objectParts = {});

// ---- Records (6.1), read back. Every record is a comment line `#ob ...` that every reader skips.
struct NodeRecord {
    int id = -1;
    std::string section, local, type;
    std::string state;                  ///< live (managed), deleted (a tombstone: the person deleted it), released (theirs now)
    std::string baseArg;                ///< the text field as generated; a shared or private variable as {slot:...} / {var:...}
    std::map<int, std::string> basePins;   ///< typed values as generated, by input number
};
struct WireRecord {
    std::string section;
    char kind = 'x';                    ///< 'x' a flow wire from exit `pin` of `a` to `c`; 'w' a value wire into input `pin` of `a` from output `outPin` of `c`
    std::string a, c;                   ///< local names
    int pin = 0, outPin = 0;
    std::string state;                  ///< live, cut (the person removed it)
    std::string Key() const;            ///< "x touch 0 add", "w add 0 get 0"
};
struct VarRecord {
    std::string key, scope, name;       ///< key: the capability (shared) or the rule's local name (private); name: its name now
    std::vector<std::string> users;     ///< the sections using it
    std::string def, flag;              ///< def: the start value as generated; flag: "", adopted, private
};
struct FrameRecord {
    std::string section;
    int index = -1;                     ///< its place in the graph's frame list now (after reconciling)
    long long x = 0, y = 0, w = 0, h = 0;
    std::string text, hash;
};
struct SectionRecord {
    std::string id, rule;
    int version = 0;
    std::map<std::string, std::string> answers;
    std::vector<std::string> parts;
};
struct Records {
    std::vector<SectionRecord> sections;
    std::vector<NodeRecord> nodes;
    std::vector<WireRecord> wires;
    std::vector<VarRecord> vars;
    std::vector<FrameRecord> frames;
    std::vector<std::string> dropped;   ///< marks that did not reconcile, in plain words (they now count as the person's)
    const SectionRecord* Section(const std::string& id) const;
    const NodeRecord* Node(const std::string& section, const std::string& local) const;
    const FrameRecord* Frame(const std::string& section) const;
};
/// Read the records and reconcile them with the graph ("trust on load", 6.1): a node mark whose block is gone becomes `deleted`; a
/// mark whose block has another type (after the alias table) is dropped; a type an old name loaded under is re-based to its
/// current name; a flow or value wire whose two blocks are there but the wire is not is `cut`; a frame is found by its place and
/// hash, else by the one frame with that hash, else by its place when only its text or only its size changed, else dropped.
Records ReadRecords(const VsEditGraph& g);
/// Write the records back in their one order (sections in the graph's plan order, each: section, private variables, blocks,
/// wires, frame; then the shared variables). Every other comment line is kept.
void WriteRecords(VsEditGraph& g, const Records& r);

// ---- Regeneration (6.3 - 6.5): rebuild one section with new answers or a newer rule version, keeping the person's changes
/// One row of the preview, in plain words. `key` names the unit (stable; `choices` answers it).
struct Change {
    std::string kind;     ///< take (the rule's new value), keep (yours kept), same (both made the same change), ask (both changed:
                          ///< Keep mine / Use new), add, remove, release, skip, nosource, wire.lost, move, var, frame, problem,
                          ///< and in Analyze: edited, deleted, cut, released, hand
    std::string key;      ///< "<local>.type", "<local>.field", "<local>.pin.<Label>", "wire.<x a 0 c>", "var.<key>", "frame.text",
                          ///< "frame.size", "source:<local>"
    std::string section, local;
    int block = -1;
    std::string base, mine, now;
    std::string words;
};
struct RegenOptions {
    /// A both-changed unit: "mine" (the default) or "new". A new block whose source is gone ("source:<local>"): "skip" (the
    /// default) or "restore" (the deleted blocks that ran it come back).
    std::map<std::string, std::string> choices;
    /// "Bring back": deleted blocks (by local name) that are made again.
    std::set<std::string> bringBack;
};
struct RegenResult {
    bool ok = false;
    std::vector<Problem> problems;      ///< why nothing was changed
    std::vector<Change> rows;           ///< what changes (and what is kept), in order
    std::vector<int> made, removed, released;
    int editedUnits = 0;                ///< units the person changed that were kept
    std::vector<std::string> parts;     ///< the parts the section needs after
    std::string text;                   ///< the graph's text after
};
/// Rebuild section `section` (s1, s2 ...) with `answers` changed (questions not named keep their answers; an empty map is
/// "Rebuild"), by the merge rules of 6.3: per unit, mine against the stored base against a fresh generation. One call is one
/// change: the person's graph is changed only when `apply` is set and the gate (4.1) passes; `ok` says whether it would be.
RegenResult Regenerate(VsEditGraph& g, const std::string& section, const std::map<std::string, std::string>& answers = {},
                       const RegenOptions& options = {}, bool apply = true, const std::set<std::string>& objectParts = {});
/// "Remove": the section's untouched blocks, its wires and frame go; blocks the person edited or wired by hand stay as theirs; a
/// shared variable goes only when no other section and no block of the person's uses it, and never when adopted.
RegenResult RemoveSection(VsEditGraph& g, const std::string& section, bool apply = true);
/// "Make it mine": the section's records go; its blocks, wires, frame and variables stay as the person's.
bool MakeSectionMine(VsEditGraph& g, const std::string& section);
/// "Make this block mine": released blocks stay where they are, and OkayBuilder never makes them again. How many were released.
int ReleaseBlocks(VsEditGraph& g, const std::set<int>& ids);

/// What a graph's records say now: per section, the person's changes and what can still be changed. `problems`: a shared
/// variable whose type or scope was changed by hand, a missing variable.
struct ReadBack { std::string answer, value, local; int block = -1; };   ///< a hand value on a pin that is one answer's direct image
struct SectionState {
    std::string id, rule, title;
    int version = 0, ruleVersion = 0;
    std::map<std::string, std::string> answers;
    std::vector<std::string> parts;
    int live = 0, deleted = 0, released = 0;
    bool frame = false;
    std::vector<Change> edits;          ///< the person's changes: edited units, deleted blocks, cut wires, released blocks, frame
    std::vector<ReadBack> readBack;
};
struct Analysis {
    std::vector<SectionState> sections;
    std::vector<Problem> problems;
    std::vector<std::string> dropped;
    int EditedUnits() const;
};
Analysis Analyze(const VsEditGraph& g);
/// The section ids of a graph, in plan order.
std::vector<std::string> SectionIds(const VsEditGraph& g);
/// The width and height OkayBuilder's layout gives a block (the estimate every generated layout and regeneration uses).
std::pair<float, float> EstimatedBlockSize(const VsEditGraph& g, int id);

// ---- The page's session (7.2, 7.3, 7.5): what the person picked and answered, and what it would make. All the page's logic is
// here; the Visual Script app's "Build it for me" page (shared/VisualScriptAppBuilder.cpp) only draws it, so the same steps run
// headless and in tests. Nothing here keeps a copy of a rule or a graph: cards come from Resolve, the preview from BuildSetup on a
// scratch copy, Apply from BuildSetup on the graph.
/// One rule the person picked, as the page shows it.
struct SessionCard {
    std::string label;                          ///< its setup label
    const Rule* rule = nullptr;
    std::vector<const Question*> shown;         ///< the questions shown now, in the rule's order (a question whose condition is false is hidden)
    std::map<std::string, std::string> answers; ///< every question's answer now: given, else from its provider, else its default (normalised)
    std::vector<Problem> problems;              ///< the resolver's problems about this card, in its own sentences
    std::vector<std::string> alsoAdds;          ///< titles of the rules added because this card needs them ("Keep a score")
};
/// What Apply would do, made on a scratch copy of the graph (7.3): the person's graph is never touched by a preview.
struct SessionPreview {
    bool ok = false;
    std::vector<Problem> problems;              ///< why Apply would change nothing
    std::vector<BuiltSection> sections;         ///< the sections it makes (ids as they would be)
    std::vector<std::string> rows;              ///< what changes, in plain words
    std::vector<std::string> parts, needs;      ///< the parts the script needs; those the object lacks
    std::string text;                           ///< the graph's text after (drawn read-only by the page)
};
class Session {
public:
    std::vector<SetupUse> uses;                 ///< the picked rules, in the order they were picked (the plan's order does not depend on it)
    /// Pick a rule: its new label ("" when there is no such rule or the setup is full).
    std::string Add(const std::string& ruleId);
    bool Remove(const std::string& label);
    /// The label of the first pick of `ruleId` ("" when it is not picked).
    std::string LabelOf(const std::string& ruleId) const;
    /// Answer one question. False when there is no such label or question; a value of the wrong kind is kept and shown as a problem.
    bool Set(const std::string& label, const std::string& question, const std::string& value);
    /// The setup text of the picks (7.5: the saved setup and the test case are this text).
    std::string Text() const;
    /// Read a saved setup in place of the picks. False with `problems` when it is not one (the picks are then unchanged).
    bool Load(const std::string& text, std::vector<Problem>& problems);
    /// One card per pick, in pick order; `g` (optional) is the graph the picks go into, whose sections take part (a score it already
    /// keeps is not added again).
    std::vector<SessionCard> Cards(const VsEditGraph* g = nullptr, const std::set<std::string>& objectParts = {}) const;
    /// What Apply would make in `g`, on a scratch copy.
    SessionPreview Preview(const VsEditGraph& g, const std::set<std::string>& objectParts = {}) const;
    /// Build the picks into `g` (BuildSetup): one change, or none and the problems.
    BuildResult Apply(VsEditGraph& g, const std::set<std::string>& objectParts = {}) const;
};
/// The rules a page lists, in topic order then `order` then title: every registered rule but test rules (owner "test").
std::vector<const Rule*> PageRules();
/// A rule's answers in plain words for a section row: each answer given, a choice by its label ("All four ways, Arrow keys, 5").
std::string AnswerWords(const Rule& r, const std::map<std::string, std::string>& answers);
/// A Choice question's options as (label, value) pairs, from `choices "Label~value|..."`.
std::vector<std::pair<std::string, std::string>> ChoiceOptions(const Question& q);

// ---- Saved setups (7.5): `okaybuilder 1 setup` text in <project>/Assets/Builder/setups/ (and a per-user folder)
/// The folder a project's setups are kept in.
std::string SetupFolder(const std::string& projectDir);
/// The setups in a folder, by name (the file name without `.okayrule`), sorted. Only files whose first line says `okaybuilder 1 setup`.
std::vector<std::string> SavedSetups(const std::string& folder);
/// Write `text` as setup `name` (a plain name: letters, digits, spaces, - and _; at most 60). False with `why`.
bool SaveSetup(const std::string& folder, const std::string& name, const std::string& text, std::string& why);
/// Read setup `name`. False with `why` when it is not there or too large.
bool ReadSetup(const std::string& folder, const std::string& name, std::string& text, std::string& why);
/// The graph's own sections as a setup (the answers they were built with), for "Save this script's setup".
std::string GraphSetupText(const VsEditGraph& g);

// ---- Parts (7.4): one typed table (replaces the word matching the recipes and templates used)
/// The parts OkayBuilder knows, in the order they are added (Rigidbody, Trigger, Text, Solid, Bar, Health, Audio, Particles).
const std::vector<std::string>& PartNames();
/// The parts a text names, by word, case not minding ("Trigger,Audio", "Health bar" -> Bar, Health), in table order. Unknown
/// words are skipped.
std::vector<std::string> PartsInText(const std::string& text);

} // namespace okay::vs::builder

namespace okay { class GameObject; }
namespace okay::vs::builder {
/// The parts `go` has, in OkayBuilder's words (what `object has <Part>` reads).
std::set<std::string> PartsOn(const okay::GameObject& go);
/// Give `go` one part as the editor's recipes always did (a trigger box, a solid box, a physics body, a text, a health bar bound
/// to `health`, health that keeps the body, a short sound, particles). False for an unknown part; nothing is added twice.
bool AddPart(okay::GameObject& go, const std::string& part);
} // namespace okay::vs::builder
