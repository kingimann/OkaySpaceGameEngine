#pragma once
// Script Editor (ScriptIdeApp.hpp): what kind of file a script is and what the `okayscript` command does with it. Pure text and
// file-system work with no UI and no engine in it, so it is unit tested on its own (tests/test_script_ide_compiled.cpp).
// OkayScript files come in two families (owner, 2026-12-08: code "both in okayscript and the okayscript in editor"):
//   * game scripts, attached to objects and run by the engine's script VM (on_start, on_update, the `Okay.` API);
//   * compiled OkayScript: programs (top-level statements, or `function main()`) and module files (`module name` with no
//     main: a library that programs import), checked, built and run by the `okayscript` command (the native compiler).
// The first family keeps the VM's checks; the second is checked by the compiler's language server (ScriptIdeLanguageServer.hpp)
// and run, checked or built by `okayscript`.
//
// Written from the okayscript command's own usage text and messages (okayscript/native/src/Driver.cpp: run, check, build,
// script, `--emit obj`; ModuleParser.cpp: a `module` line makes a file a compiler module) and general editor behaviour (a run
// button, a kind chooser per file). No code, names or look from any other editor (rule 19a).
#include <string>
#include <vector>

namespace scriptide {

/// How Run (F5, the toolbar's Run button) runs a file, and so what kind of file it is.
///   GameScript  a script for an object (on_start / on_update and the engine's API): in a sandbox scene (TestRunScript);
///   Program     an OkayScript program (top-level statements or `function main()`): `okayscript run <file>`, the native
///               compiler builds it and runs it, its output streams into the Output panel;
///   ScriptVm    the whole file on OkayScript's script VM: `okayscript script <file>`;
///   Module      an OkayScript module file (`module name` and no `main`): a library for programs. It does not run: Run checks
///               it (`okayscript check <file> --emit obj`) and Build makes its object file (`okayscript build <file> --emit obj`).
/// Auto picks GameScript, Program or Module from the text (DetectRunKind). The numbers are kept in the settings file.
enum class RunKind { Auto = 0, GameScript = 1, Program = 2, ScriptVm = 3, Module = 4 };
constexpr int kRunKindLast = 4;   ///< the highest RunKind number (the settings file keeps 1..kRunKindLast)
const char* RunKindName(RunKind kind);
/// One plain sentence on what a kind means, for the tooltips of the kind lists.
const char* RunKindHelp(RunKind kind);
/// What Auto means for a text: GameScript for every language but OkayScript. For OkayScript: a file whose first line of code is
/// `module <name>` is compiled OkayScript (the compiler's own rule), a Program when it defines a top-level `main` and a Module
/// otherwise; else GameScript for a file that defines a game callback (on_start, on_update, start, update and the like) or uses
/// the engine's API (`Okay.`); Program for one with `function main()` or statements at the top level (a program file:
/// `print("hi")`); GameScript otherwise.
RunKind DetectRunKind(const std::string& language, const std::string& text);
/// The kinds the `okayscript` compiler checks and builds (Program, Module): their errors come from its language server.
inline bool IsCompiledKind(RunKind kind) { return kind == RunKind::Program || kind == RunKind::Module; }
/// The module name of a file's `module <name>` line ("" when it has none).
std::string ModuleNameOf(const std::string& text);
/// The starter text of a new file: a game script is the language's own starter (not made here: TemplatesFor); a Program and a
/// Module are small files the compiler takes as they are, named `name` (an identifier: ClassIdentifier of the file name).
std::string CompiledStarter(RunKind kind, const std::string& name);

/// What the toolbar's Run button and Run > Build ask of the compiler for a file of a kind.
enum class CompilerAction { Run = 0, Check = 1, Build = 2 };
/// The arguments after the compiler's path: Program: run / check / build <file>; ScriptVm: script <file> (Run), check is the
/// compiler's check; Module: Run and Check are `check <file> --emit obj` (it has no main to run), Build is `build <file> --emit
/// obj` (an object file beside it). `extra` (the Run page's arguments) follow a run only. Empty for GameScript and Auto.
std::vector<std::string> CompilerArguments(RunKind kind, CompilerAction action, const std::string& file,
                                           const std::vector<std::string>& extra = {});
/// What Run does to a file of this kind, in a word for the Run button: "Check" for a Module, "Run" otherwise.
const char* RunVerb(RunKind kind);

/// Where the OkayScript compiler (`okayscript`, `okayscript.exe` on Windows) is: `setting` when it names a file, else next to
/// the running program (`exeFolder`; the Windows package has it in Tools\ beside the editor and the Script Editor), else in
/// `exeFolder`/Tools, else on PATH. `looked` lists every place tried, in order, for the message when it is found nowhere.
struct CompilerLookup { std::string path; std::vector<std::string> looked; };
CompilerLookup FindOkayScriptCompiler(const std::string& setting, const std::string& exeFolder);
/// A file and line a line of output points at: the compiler's "path:line:col: error CODE: ..." and a panic's
/// "  at main (path:line:col)" (a line with no column too). Relative paths are left as they are. False when it names none.
struct OutputPlace { std::string file; int line = 0, col = 0; };
bool ParseOutputPlace(const std::string& text, OutputPlace& out);
/// A program's argument text split as the Run page's field means it: at spaces, "double quotes" keep spaces together.
std::vector<std::string> SplitRunArguments(const std::string& text);

} // namespace scriptide
