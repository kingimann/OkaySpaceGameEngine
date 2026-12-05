#pragma once
// `okayscript lsp`: the language server for editors such as VS Code (design note 31, the tools table of section 10).
// Written from the public Language Server Protocol specification (version 3.17): JSON-RPC 2.0 messages on standard
// input and output, each after a "Content-Length: N" header and an empty line. Our own code; no code from any other
// language server or LSP library.
//
// What it does (all over the compiler's own front end, Frontend.hpp, so the editor shows exactly what
// `okayscript check` says):
//   initialize, initialized, shutdown, exit
//   textDocument/didOpen, didChange (whole text each time), didClose, didSave
//   textDocument/publishDiagnostics   the checker's error: code, message and the range of the word it points at.
//                                     The checker stops at the first mistake, so there is at most one per check; a
//                                     mistake in an imported file is shown in that file and at the import.
//   textDocument/hover                the type of a variable, field or expression name, a function's signature, a
//                                     struct's fields, a constant's value
//   textDocument/definition           where a variable, function, struct, enum, case, field, constant or module is
//                                     declared (standard library files when the okay/ folder is found, see StdDir)
//   textDocument/completion           names in scope (locals, parameters, the file's names, the prelude's public
//                                     names, keywords and types), after `alias.` a module's public names, after
//                                     `value.` a struct's fields and methods, after `Enum.` its cases; after `import`
//                                     the standard library's modules
//   textDocument/documentSymbol       the file's structs (with fields and methods), enums (with cases), functions,
//                                     constants and module variables
// Script files (no `module` line) get the script language's own checks (okayscript::ValidateSource) and its
// completion (okayscript::CompleteAt, Complete.hpp).
// While the file has a mistake, hover, definition and completion use the last version of it that checked cleanly.

namespace okayscript {
namespace native {

// Serve one editor on standard input and output until `exit`. Returns 0 after shutdown then exit, 1 for an exit
// without shutdown or the end of input (as the specification asks).
int RunLanguageServer();

}  // namespace native
}  // namespace okayscript
