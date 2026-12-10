#pragma once
// OkayBuilder (docs/design/okaybuilder.md 3.2): the one body language. A Quick block's body and an OkayBuilder rule's `graph`
// part are the same lines, read by this one parser, so a behaviour has one body and a Quick block and a generated section cannot
// drift apart. Lines (one each; local names are words):
//   N a Type args        a block with local name `a`              D a pin value      a typed value on an input
//   X a pin b            a flow wire from exit `pin` of a to b      W c inPin p outPin a value wire into c from p (reader first)
//   E entry a            a is an event entry                        IN a / OUT a pin   where flow enters / leaves as one Quick block
//   NOTE "text"          the section's frame text                   !Value line        (Quick blocks) left out when field 0 is Value
//   IF <condition> / ELSE / END                 one level, no nesting; the lines between are kept or left out
//   FN <signature> ... ENDFN                    the blocks of a graph function; the Function block's local name is the function's
//   REPEAT <list answer> AS <name> ... ENDREPEAT  the lines once per item; local names made inside get _1, _2 ...; `x@prev` is the
//                                               previous pass's x (a line naming it is left out in the first pass); after the
//                                               block `x@first` and `x@last` name the first and last pass's x
// Placeholders: {0} {v0} {q0} {r0} {g0} {b0} {p0.1} {vp0.1} {n0} {G0} {S0} {kr1:0} by field number (as Quick blocks always had);
// {name} {v:name} {q:name} {kr1:name} by answer name; {slot:capability} a shared variable, function or event; {var:local} a rule's
// private variable; {fn:Name} a function's name as written; {x} and {x.n} inside REPEAT ... AS x.
// Conditions: `name==value`, `name!=value`, `name > 3` (also <, >=, <=), `has <capability>`, `object has <Part>`, joined with
// `and` (binds first) and `or`. A name may be `<capability>.<answer>` (another section's answer).
// Pins may be labels in a rule file; the rule loader turns them into numbers once (OkayBuilder.hpp). Here they are numbers.
// Written for this project from its own Quick-block language (no outside code).
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okay::vs::builder {

/// What placeholders and conditions read.
struct BodyValues {
    std::vector<std::string> fields;                 ///< by number: a Quick block's typed fields
    std::map<std::string, std::string> answers;      ///< by name: a rule's answers (also "<capability>.<answer>" of other sections)
    std::map<std::string, std::string> slots;        ///< capability -> the shared variable's, function's or event's name
    std::map<std::string, std::string> vars;         ///< private variable local -> its name in the graph
    std::map<std::string, std::string> fns;          ///< function name in the rule -> its name in the graph
    std::set<std::string> has;                       ///< capabilities present (for `has <capability>`)
    std::set<std::string> objectParts;               ///< parts the object has (for `object has <Part>`)
};

/// One line after expansion: IF / ELSE / END, REPEAT and placeholders are gone; local names are final.
struct BodyOp {
    char kind = 0;        ///< 'N' block, 'D' value, 'X' flow wire, 'W' value wire, 'E' entry, 'I' IN, 'O' OUT, 'T' NOTE, 'F' FN, 'f' ENDFN
    std::string a, b, c, d;   ///< N: a local, b type; D: a local, b pin; X: a, b pin, c; W: a consumer, b inPin, c producer, d outPin;
                              ///< E: a entry, b local; I: a; O: a, b pin; F: a function name (also its local name)
    std::string rest;     ///< N: the block's text field as written; D: the value as written; T: the note; F: the signature
    std::string fn;       ///< the function (FN ... ENDFN) this line is inside, "" outside
    int line = 0;         ///< 1-based line in the body text it came from
};

/// Hard limits on what one body may make (Security: a rule is data, and a big answer must not make a huge graph).
constexpr int kMaxBodyOps = 4000;
constexpr int kMaxRepeatItems = 64;

/// The placeholders of `text` filled from `v`. An unknown name gives "" (the rule loader refuses unknown names first).
std::string FillPlaceholders(const std::string& text, const BodyValues& v);
/// The value of a condition. False with `error` set when it cannot be read.
bool EvalCondition(const std::string& condition, const BodyValues& v, std::string* error = nullptr);
/// The parts of a condition joined by `or` and `and`, each trimmed (the rule loader checks each one's names).
std::vector<std::string> ConditionTerms(const std::string& condition);
/// The items of a List answer: separated by ';', each trimmed, empty ones dropped.
std::vector<std::string> ListItems(const std::string& value);
/// Expand a body: IF evaluated, REPEAT unrolled, placeholders filled. False with `error` ("line N: ...") on a body that is not
/// well formed (an IF with no END, a nested IF, an ENDFN with no FN, too many lines ...).
bool ExpandBody(const std::string& body, const BodyValues& v, std::vector<BodyOp>& out, std::string* error = nullptr);

/// The body a Quick block that a rule covers expands to (3.2: "a Quick block that a rule covers loses its own body text and gets
/// a rule id"), with the slots filled by their providers' names. Empty when there is no such rule. Defined with the rule registry.
const std::string& RuleBodyForQuickBlock(const std::string& ruleId);
/// The answers a covered Quick block's fields give: field "Keys" answers question "keys"; every other question its default;
/// every slot its provider's name. False when there is no such rule.
bool QuickBlockValues(const std::string& ruleId, const std::vector<std::string>& fieldNames, const std::vector<std::string>& fieldValues,
                      BodyValues& out);

} // namespace okay::vs::builder
