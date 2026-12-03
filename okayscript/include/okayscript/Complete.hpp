#pragma once
// Autocomplete from the language itself, for the Script Editor and any other editor: the keywords, the names a script
// declares (functions, classes, events, globals, the parameters and locals of the function the caret is in) and, after
// a dot, the members of a class object, a class's statics or a value's methods. The host adds its own names (the
// engine API) with `hostNames`. Works on text that does not compile yet (it reads tokens, not a parsed program).
// Written for this project.
#include <string>
#include <vector>

namespace okayscript {

struct CompletionItem {
    enum class Kind { Keyword, Function, Variable, Parameter, Class, Field, Method, Event, Module, Host };
    std::string label;
    Kind kind = Kind::Variable;
    std::string detail;   ///< a short line: "function add(a, b)", "local", "field of Enemy", "event"
};

/// The words of the language (statements, declarations, values), for highlighting and completion.
const std::vector<std::string>& LanguageKeywords();
/// What can be written at 1-based `line` and `column` of `source` (the caret, just after what has been typed so
/// far): every item whose label starts with the word being typed (case does not matter), sorted with the closest
/// names (locals, then the file's own names) first. `hostNames` are offered too (not after a dot).
std::vector<CompletionItem> CompleteAt(const std::string& source, int line, int column,
                                       const std::vector<std::string>& hostNames = {});

} // namespace okayscript
