#pragma once
// The type names OkayScript had before 2026-12-04 and what to write instead (owner: the C++-style names). One table for
// the script VM (okayscript/src/Parser.cpp, BytecodeFile.cpp) and the native compiler (okayscript/native/src/Check.cpp),
// defined in okayscript/src/Instantiate.cpp. scripts/okayscript_migrate_types.py rewrites source files the same way.
// Also the other names both sides read the same: the query steps (design note 231).
#include <string>

namespace okayscript {

/// What to write instead of a type name OkayScript no longer has ("i32" -> "int", "uint" -> "unsigned int",
/// "String" -> "string"), or nullptr when `word` is not one of them.
const char* RemovedTypeWord(const std::string& word);
/// The error for one (CLAUDE.md rule 19g): "`i32` is not a type in OkayScript any more: write `int`".
std::string RemovedTypeMessage(const std::string& word);

// The declarations OkayScript had before 2026-12-05 (owner: "function Name(...) -> type", "constructor and
// destructor"), refused with error OS2101 by both the VM and the native compiler (inline here, not in Instantiate.cpp).
/// A function or method written result type first (`long Add(..)`, `void Run()`): `result` is the type as written
/// ("void" for none, "ref T" for a ref result). "a function is written `function Name(parameters) -> result`: write
/// `function Add(...) -> long`". Inline: the native compiler's lexer tests link the parser without the VM.
inline std::string OldFunctionMessage(const std::string& name, const std::string& result, bool method) {
    std::string write = "function " + name + "(...)";
    if (result != "void") write += " -> " + result;
    return std::string(method ? "a method" : "a function") + " is written `function Name(parameters) -> result`: write `" +
           write + "`" + (result == "void" ? " (no result: nothing after the parameters)" : "");
}
/// An old constructor or destructor: `Init` / `Cleanup` methods (module files), or a constructor named like its class
/// (script files; `oldName` is then the class name and `className` true).
inline std::string OldConstructorMessage(const std::string& oldName, bool destructor, bool className) {
    if (destructor)
        return "a destructor is written `destructor() { ... }` (no `function`, no `this`); `" + oldName +
               "` is not a method name any more";
    if (className)
        return "a constructor is written `constructor(parameters) { ... }`: a method named like its class (`" + oldName +
               "`) is not a constructor any more";
    return "a constructor is written `constructor(parameters) { ... }` (no `function`, no `this`); `" + oldName +
           "` is not a method name any more";
}

/// The query steps (round E6; design note 231 for the script VM): a step that gives a view, and one that gives a value
/// (Count and Find are CountOf and FindFirst, the names the script VM had first). One list for the native compiler
/// (native/src/Check.cpp) and the script VM (detail/Query.ipp, the reader's OS2165 check).
inline bool QueryViewStep(const std::string& n) {
    return n == "Keep" || n == "Convert" || n == "Indexed" || n == "First" || n == "After" || n == "Reversed" || n == "Paired";
}
inline bool QueryResultStep(const std::string& n) {
    return n == "Count" || n == "Find" || n == "Total" || n == "Combine" || n == "CountOf" || n == "Any" || n == "All" ||
           n == "FindFirst" || n == "IndexOf" || n == "Smallest" || n == "Largest" || n == "SmallestBy" || n == "LargestBy" ||
           n == "ToList" || n == "Sorted" || n == "SortedBy" || n == "Unique" || n == "Grouped" || n == "Joined";
}

} // namespace okayscript
