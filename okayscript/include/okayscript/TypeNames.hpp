#pragma once
// The type names OkayScript had before 2026-12-04 and what to write instead (owner: the C++-style names). One table for
// the script VM (okayscript/src/Parser.cpp, BytecodeFile.cpp) and the native compiler (okayscript/native/src/Check.cpp),
// defined in okayscript/src/Instantiate.cpp. scripts/okayscript_migrate_types.py rewrites source files the same way.
#include <string>

namespace okayscript {

/// What to write instead of a type name OkayScript no longer has ("i32" -> "int", "uint" -> "unsigned int",
/// "String" -> "string"), or nullptr when `word` is not one of them.
const char* RemovedTypeWord(const std::string& word);
/// The error for one (CLAUDE.md rule 19g): "`i32` is not a type in OkayScript any more: write `int`".
std::string RemovedTypeMessage(const std::string& word);

} // namespace okayscript
