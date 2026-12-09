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
/// Resolve and build in one step (what `vs.build` does).
BuildResult BuildSetup(VsEditGraph& g, const std::string& setupText, const std::set<std::string>& objectParts = {});

} // namespace okay::vs::builder
